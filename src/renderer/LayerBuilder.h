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
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include "base/utils/Log.h"
#include "pagx/PAGImage.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Channel.h"
#include "tgfx/layers/Layer.h"
#include "tgfx/layers/VectorLayer.h"

namespace tgfx {
class Gradient;
}  // namespace tgfx

namespace pagx {

class ColorSource;
class ImagePattern;
class Layer;
class LayoutContext;
class LayoutNode;
class LayoutRuntime;
class Text;
class TextHolder;
struct LayoutResult;
struct TextGlyphParams;

// Returns true when the (node, channel) pair addresses one of the two runtime layout size inputs.
bool IsLayerLayoutSizeChannel(const Node* node, const std::string& channel);

/**
 * Runtime color stop binding keeps the parent gradient and stop index for a ColorStop node.
 */
struct RuntimeColorStop {
  std::shared_ptr<tgfx::Gradient> gradient = nullptr;
  size_t index = 0;
};

/**
 * Runtime binding maps PAGX document nodes to the tgfx runtime objects created for one concrete
 * layer tree instance. Animation channel writers use it to update the right runtime object without
 * storing runtime state on document nodes.
 */
using RuntimeWriter = void (*)(void* object, const KeyValue& value, float mix);

// Reads the current value of a channel back from a runtime object into *out. Returns false when the
// channel currently has no value to sync back (e.g. an unset optional property), in which case the
// channel is skipped by DataBind syncBack. Symmetric to RuntimeWriter; used to flow target changes
// back into ViewModel properties.
using RuntimeReader = bool (*)(const void* object, KeyValue* out);

struct RuntimeTarget;

// Writes the layout-derived geometry of one bound target. The same function is used for the initial
// static build and for every subsequent runtime reflow; *context is null for static builds.
using LayoutGeometryWriter = void (*)(RuntimeTarget* target, const LayoutContext* context,
                                      const LayoutResult& result);

struct RuntimeTarget {
  virtual ~RuntimeTarget() = default;

  void setObject(std::shared_ptr<void> object) {
    this->object = std::move(object);
  }

  template <typename T>
  std::shared_ptr<T> getObject() const {
    return std::static_pointer_cast<T>(object);
  }

  // Raw bound object pointer for reverse lookup, without changing ownership.
  const void* rawObject() const {
    return object.get();
  }

  void setWriter(const std::string& channel, RuntimeWriter writer) {
    if (!channel.empty() && writer != nullptr) {
      writers[channel] = writer;
    }
  }

  void setReader(const std::string& channel, RuntimeReader reader) {
    if (!channel.empty() && reader != nullptr) {
      readers[channel] = reader;
    }
  }

  // Returns true if this target can apply the given channel. Virtual so a subclass that intercepts
  // channels in apply() (LayerRuntimeTarget's transform channels) reports them as handled even
  // though they are not in the writers map.
  virtual bool hasWriter(const std::string& channel) const {
    return writers.find(channel) != writers.end();
  }

  // Applies an evaluated channel value. Virtual so a subclass (LayerRuntimeTarget) can intercept
  // channels that need shared state across writers (the Layer transform: x / y / z, the rotation /
  // scale / skew / perspective components, matrix and matrix3D).
  virtual bool apply(const std::string& channel, const KeyValue& value, float mix) {
    auto it = writers.find(channel);
    if (it == writers.end() || object == nullptr) {
      return false;
    }
    it->second(object.get(), value, mix);
    return true;
  }

  // Reads the current value of a channel back from the bound object. Virtual so a subclass
  // (LayerRuntimeTarget) can intercept channels that hold shared transform state (x / y / z and the
  // rotation / scale / skew / perspective components). Returns false if no reader is registered for
  // the channel, the object is null, or the reader reports the channel currently has no value to
  // sync back.
  virtual bool read(const std::string& channel, KeyValue* out) const {
    auto it = readers.find(channel);
    if (it == readers.end() || object == nullptr || out == nullptr) {
      return false;
    }
    return it->second(object.get(), out);
  }

  void addChannelSource(const std::string& channel, const void* source) {
    channelSources[channel].insert(source);
  }

  // Removes one writer from the channel's source set. Returns true when the last writer is gone.
  bool removeChannelSource(const std::string& channel, const void* source) {
    auto it = channelSources.find(channel);
    if (it == channelSources.end()) {
      return false;
    }
    if (it->second.erase(source) == 0) {
      return false;
    }
    if (!it->second.empty()) {
      return false;
    }
    channelSources.erase(it);
    return true;
  }

  virtual void releaseChannel(const std::string&) {
  }

  virtual bool derivedClipEmpty() const {
    return false;
  }

  virtual void updateMaskState(bool, bool) {
  }

  const LayoutNode* layoutNode = nullptr;
  LayoutGeometryWriter applyLayoutGeometry = nullptr;
  bool textShapingTarget = false;
  std::unordered_set<std::string> visualOverrides = {};
  std::unordered_map<std::string, std::unordered_set<const void*>> channelSources = {};

 protected:
  std::shared_ptr<void> object = nullptr;
  std::unordered_map<std::string, RuntimeWriter> writers = {};
  std::unordered_map<std::string, RuntimeReader> readers = {};
};

struct RuntimeBinding {
  template <typename T>
  void set(const Node* node, std::shared_ptr<T> object) {
    if (node == nullptr || object == nullptr) {
      return;
    }
    ensureTarget(node)->setObject(std::move(object));
  }

  // Registers a writer and its symmetric reader for a channel in one call, declaring the channel as
  // two-way capable (ViewModel -> target via the writer, target -> ViewModel via the reader).
  void setAccessor(const Node* node, const std::string& channel, RuntimeWriter writer,
                   RuntimeReader reader) {
    if (node == nullptr) {
      return;
    }
    auto* target = ensureTarget(node);
    target->setWriter(channel, std::move(writer));
    target->setReader(channel, std::move(reader));
  }

  template <typename T>
  std::shared_ptr<T> get(const Node* node) const {
    auto it = targets.find(node);
    if (it == targets.end()) {
      return nullptr;
    }
    return it->second->getObject<T>();
  }

  // Drops the mapping for the given node, including its tgfx object and channel writers. Used when
  // a node is removed from the document so the binding does not keep a stale entry alive. Also
  // cleans up TextHolder entries for the node to prevent use-after-free when targets are
  // deleted before a subsequent flush.
  void remove(const Node* node);

  // Returns the node whose bound tgfx object is the given pointer, or nullptr if none. Linear scan;
  // used by in-place refresh to map a tgfx child layer back to its source node when reconciling
  // child lists.
  const Node* findNode(const void* object) const {
    auto placeholder = nodeByPlaceholder.find(object);
    if (placeholder != nodeByPlaceholder.end()) {
      return placeholder->second;
    }
    for (const auto& entry : targets) {
      if (entry.second->rawObject() == object) {
        return entry.first;
      }
    }
    return nullptr;
  }

  // Registers the empty placeholder element standing in for a Text node without glyphs so
  // reverse lookups and refresh cleanups can still map it back to its source node.
  void trackPlaceholder(const Node* node, const void* placeholder) {
    if (node == nullptr || placeholder == nullptr) {
      return;
    }
    untrackPlaceholder(node);
    placeholderByNode[node] = placeholder;
    nodeByPlaceholder[placeholder] = node;
  }

  void untrackPlaceholder(const Node* node) {
    auto it = placeholderByNode.find(node);
    if (it == placeholderByNode.end()) {
      return;
    }
    nodeByPlaceholder.erase(it->second);
    placeholderByNode.erase(it);
  }

  // Returns true if the node currently has a binding entry.
  bool contains(const Node* node) const {
    return targets.find(node) != targets.end();
  }

  // Tracks a Fill/Stroke in the reverse index for its color source. Called by LayerBuilder after
  // an element (Fill or Stroke) is bound to a tgfx object during tree construction.
  void trackColorSource(const Node* colorSource, const Node* element) {
    if (colorSource == nullptr || element == nullptr) {
      return;
    }
    colorSourceUsers[colorSource].push_back(element);
  }

  // Tracks an ImagePattern in the reverse index for its image. Called by LayerBuilder after an
  // ImagePattern is bound to a tgfx object during tree construction.
  void trackImage(const Node* image, const Node* pattern) {
    if (image == nullptr || pattern == nullptr) {
      return;
    }
    imageUsers[image].push_back(pattern);
  }

  // Untrack an element from its color source's reverse index. Called when a Fill/Stroke is
  // about to be removed from the binding.
  void untrackColorSource(const Node* colorSource, const Node* element) {
    if (colorSource == nullptr || element == nullptr) {
      return;
    }
    auto it = colorSourceUsers.find(colorSource);
    if (it != colorSourceUsers.end()) {
      auto& vec = it->second;
      vec.erase(std::remove(vec.begin(), vec.end(), element), vec.end());
      if (vec.empty()) {
        colorSourceUsers.erase(it);
      }
    }
  }

  // Untrack an ImagePattern from its image's reverse index. Called when an ImagePattern is
  // about to be removed from the binding.
  void untrackImage(const Node* image, const Node* pattern) {
    if (image == nullptr || pattern == nullptr) {
      return;
    }
    auto it = imageUsers.find(image);
    if (it != imageUsers.end()) {
      auto& vec = it->second;
      vec.erase(std::remove(vec.begin(), vec.end(), pattern), vec.end());
      if (vec.empty()) {
        imageUsers.erase(it);
      }
    }
  }

  // Returns true if any element other than excludedOwner references the given color source. O(1)
  // via the reverse index maintained during build.
  bool isColorSourceShared(const Node* colorSource, const Node* excludedOwner) const {
    auto it = colorSourceUsers.find(colorSource);
    if (it == colorSourceUsers.end()) {
      return false;
    }
    for (const auto* painter : it->second) {
      if (painter != excludedOwner && targets.find(painter) != targets.end()) {
        return true;
      }
    }
    return false;
  }

  // Returns true if any ImagePattern other than excludedPattern references the given image. O(1)
  // via the reverse index maintained during build.
  bool isImageShared(const Node* image, const Node* excludedPattern) const {
    auto it = imageUsers.find(image);
    if (it == imageUsers.end()) {
      return false;
    }
    for (const auto* pattern : it->second) {
      if (pattern != excludedPattern && targets.find(pattern) != targets.end()) {
        return true;
      }
    }
    return false;
  }

  // Registers the single geometry writer for a layout node. `node` is the binding key (a Node
  // subobject), `layoutNode` is the LayoutNode subobject used to address the solve result.
  void bindLayoutGeometry(const Node* node, const LayoutNode* layoutNode,
                          LayoutGeometryWriter writer);

  void bindAndApplyLayoutGeometry(const Node* node, const LayoutNode* layoutNode,
                                  LayoutGeometryWriter writer, const LayoutResult& result) {
    bindLayoutGeometry(node, layoutNode, writer);
    auto* target = getTarget(node);
    if (target != nullptr) {
      writer(target, nullptr, result);
    }
  }

  // Applies the solved layout results to every registered target in this binding and resyncs
  // mask attachments whose derived clips may have changed.
  void commitLayout(const LayoutContext& context,
                    const std::unordered_map<const LayoutNode*, LayoutResult>& results);

  // Removes `source` from the layout size input or visual override it wrote. The last writer of a
  // channel clears the override and requests the restored geometry be published.
  void releaseSource(const void* source, const Node* node, const std::string& channel);

  void addMaskLink(const Layer* owner, const Layer* mask, tgfx::LayerMaskType type);
  void removeMaskLinksForOwner(const Node* owner);
  void removeMaskLinksForNode(const Node* node);
  void syncMaskVisibility();

  // Connects this binding to the owning composition's layout runtime once the binding has reached
  // its final location. Must outlive this binding.
  void setLayoutRuntime(LayoutRuntime* runtime) {
    layoutRuntime = runtime;
  }

  bool apply(const Node* node, const std::string& channel, const KeyValue& value, float mix,
             const void* source = nullptr) const;

  // Reads the current value of a node's channel back into out. Returns false if the node has no
  // target or no reader for the channel. Used by DataBind syncBack.
  bool read(const Node* node, const std::string& channel, KeyValue* out) const {
    auto it = targets.find(node);
    if (it == targets.end()) {
      return false;
    }
    return it->second->read(channel, out);
  }

  // Returns true if the node has a target that can apply the given channel. Used by tests to verify
  // every Animatable channel in the reflection registry has a matching runtime writer.
  bool hasWriter(const Node* node, const std::string& channel) const {
    auto it = targets.find(node);
    if (it == targets.end()) {
      return false;
    }
    if (layoutRuntime != nullptr && IsLayerLayoutSizeChannel(node, channel)) {
      return true;
    }
    return it->second->hasWriter(channel);
  }

  // Installs a specific RuntimeTarget subclass for a node (e.g. LayerRuntimeTarget). Replaces any
  // existing target for the node after unregistering the old one. Returns the installed target.
  RuntimeTarget* setTarget(const Node* node, std::unique_ptr<RuntimeTarget> target);

  // Returns the node's installed RuntimeTarget, or nullptr if none. Used to re-seed a layer's
  // transform baseline on an in-place refresh.
  RuntimeTarget* getTarget(const Node* node) const {
    auto it = targets.find(node);
    return it != targets.end() ? it->second.get() : nullptr;
  }

  // Registers a TextHolder that owns the runtime text objects for a text layout source. Holders
  // are flushed once per draw so ViewModel/Animation-driven text-shaping changes reshape at most
  // once per frame instead of on every channel write.
  void registerTextHolder(std::shared_ptr<TextHolder> holder) {
    if (holder != nullptr) {
      textHolders.push_back(std::move(holder));
    }
  }

  // Appends every TextHolder registered on this binding to `out`. Used by PAGScene to collect a
  // flat list of all holders across the composition tree so per-frame flush / dirty checks can
  // skip the tree walk entirely.
  void collectTextHolders(std::vector<std::shared_ptr<TextHolder>>& out) const {
    for (const auto& holder : textHolders) {
      if (holder != nullptr) {
        out.push_back(holder);
      }
    }
  }

  // Returns the active runtime glyph override for a Text node, if any.
  bool effectiveGlyph(const Text* node, TextGlyphParams* out) const;

  // Consumes the text results of a runtime layout solve, or reshapes dirty holders on a local
  // text-only refresh when context is null.
  void flushTextHolders(FontConfig* fontConfig, const LayoutContext* context);

 private:
  // Returns the existing target for the node, creating a plain RuntimeTarget if none exists yet.
  RuntimeTarget* ensureTarget(const Node* node) {
    auto it = targets.find(node);
    if (it != targets.end()) {
      return it->second.get();
    }
    auto target = std::unique_ptr<RuntimeTarget>(new RuntimeTarget());
    auto* raw = target.get();
    targets[node] = std::move(target);
    return raw;
  }

  void unregisterTarget(RuntimeTarget* target);

  struct MaskLink {
    const Layer* owner = nullptr;
    const Layer* mask = nullptr;
    tgfx::LayerMaskType type = tgfx::LayerMaskType::Alpha;
    bool detached = false;
  };

  std::unordered_map<const Node*, std::unique_ptr<RuntimeTarget>> targets = {};
  std::vector<RuntimeTarget*> layoutTargets = {};
  std::vector<MaskLink> maskLinks = {};
  std::unordered_map<const Node*, const void*> placeholderByNode = {};
  std::unordered_map<const void*, const Node*> nodeByPlaceholder = {};
  LayoutRuntime* layoutRuntime = nullptr;

  // Reverse index: for each ColorSource bound to any Fill/Stroke, the set of Elements
  // (Fill/Stroke) that reference it. Maintained incrementally by set/remove so
  // unbindColorSourceIfUnreferenced can check for surviving references in O(1) instead of
  // scanning all bound nodes.
  std::unordered_map<const Node*, std::vector<const Node*>> colorSourceUsers = {};

  // Reverse index: for each Image bound to any ImagePattern, the set of ImagePattern nodes that
  // reference it. Maintained incrementally so unbindImageIfUnreferenced can check for surviving
  // references in O(1).
  std::unordered_map<const Node*, std::vector<const Node*>> imageUsers = {};

  // TextHolders owning runtime text objects for this layer tree. shared_ptr so the
  // TextRuntimeTarget can co-own its holder via its holder member. TextHolder entries are cleaned
  // up when their RuntimeTargets are removed via remove(node) to prevent use-after-free on
  // subsequent flush.
  std::vector<std::shared_ptr<TextHolder>> textHolders = {};
};

/**
 * Result of building PAGX nodes into a tgfx layer tree.
 */
struct LayerBuildResult {
  std::shared_ptr<tgfx::Layer> root = nullptr;
  RuntimeBinding binding = {};
  // 1:1 pagx Layer -> tgfx Layer map, exposing only the first copy when a Composition is
  // referenced by multiple Layers. Runtime code that needs every copy uses RuntimeBinding.
  std::unordered_map<const Layer*, std::shared_ptr<tgfx::Layer>> layerMap = {};

  /**
   * Returns the tgfx layer corresponding to the specified PAGX Layer node, or nullptr if the node
   * was not rendered into this build result.
   */
  std::shared_ptr<tgfx::Layer> getLayer(const Layer* layer) const {
    return binding.get<tgfx::Layer>(layer);
  }
};

/**
 * LayerBuilder converts PAGXDocument to tgfx::Layer tree for rendering.
 * The document must have applyLayout() called before building.
 *
 * Thread safety: not safe to call Build / BuildWithMap concurrently on the same PAGXDocument.
 * The renderer lazily caches a built tgfx::Typeface on each Font node referenced by the document
 * on the first call, and the cache is updated without synchronization. Callers that share a
 * PAGXDocument across threads must serialize Build / BuildWithMap calls themselves (e.g. by
 * mutex or by rendering on a single dedicated thread).
 */
class LayerBuilder {
 public:
  static std::shared_ptr<PAGImage> GetNodeRuntimeImage(const Image* node);
  static std::shared_ptr<tgfx::Image> GetTGFXImage(const std::shared_ptr<PAGImage>& image);

  /**
   * Builds a layer tree from a PAGXDocument.
   * @param document The document to build from. Must have had applyLayout() called.
   * @return The root layer of the built layer tree, or nullptr if document is null or layout was
   *         not applied.
   */
  static std::shared_ptr<tgfx::Layer> Build(PAGXDocument* document);

  /**
   * Builds a layer tree and returns a mapping from PAGX Layer nodes to tgfx::Layer objects. This
   * mapping allows callers to look up the rendered layer for any PAGX Layer node.
   * @param document The document to build from. Must have had applyLayout() called.
   * @return A LayerBuildResult containing the root layer and runtime binding maps. Returns empty
   *         result if document is null or
   *         layout was not applied.
   */
  static LayerBuildResult BuildWithMap(PAGXDocument* document);

  /**
   * Builds a top-level layer tree for runtime use, stopping at Composition slot boundaries —
   * Layers whose `composition` field is non-null produce empty container tgfx layers without
   * recursing into Composition.layers. The runtime PAGFile uses this entry point and then
   * populates each slot with an independent PAGComposition build via BuildCompositionSubtree(),
   * keeping per-slot layerMaps isolated.
   * @param document The document to build from. Must have had applyLayout() called.
   */
  static LayerBuildResult BuildForRuntime(PAGXDocument* document);

  /**
   * Builds a Composition's child layer subtree into a fresh LayerBuildResult. Used by the runtime
   * PAGComposition slot to obtain its own per-slot binding, masks, and tgfx layer instances.
   * @param composition The Composition to build. Must reference layers from a document that has
   *                    had applyLayout() called.
   */
  static LayerBuildResult BuildCompositionSubtree(const Composition* composition);

  /**
   * Re-applies the current state of a single Layer node onto its existing tgfx::Layer in place,
   * reusing the supplied binding. The tgfx::Layer object identity is preserved so handles that
   * hold it stay valid; only its vector contents, transform/render attributes, styles and filters
   * are regenerated from the node's current fields. The document must have had applyLayout() called
   * (re-run it first when layout-affecting fields changed). Used by PAGScene to reflect post-build
   * edits without rebuilding the layer tree.
   * @param node The Layer node to refresh.
   * @param binding The runtime binding that maps the node to its tgfx::Layer.
   * @param document The owning document, used to decode image resources.
   * @return true if the node had a tgfx::Layer in the binding and was refreshed, false otherwise.
   */
  static bool RefreshLayerInPlace(const Layer* node, RuntimeBinding* binding,
                                  const PAGXDocument* document);

  /**
   * Builds a single Layer node (and its vector contents and recursive sub-layers) into the supplied
   * existing binding, returning the new tgfx::Layer. Layers referencing a composition produce an
   * empty container layer (the runtime PAGComposition slot is populated separately), matching the
   * runtime build path. Used to add a newly inserted child layer to a live scene without rebuilding
   * the whole tree.
   * @param node The Layer node to build.
   * @param binding The runtime binding to populate with the node's mapping.
   * @param document The owning document, used to decode image resources.
   * @return The new tgfx::Layer for the node, or nullptr if node or binding is null.
   */
  static std::shared_ptr<tgfx::Layer> BuildLayerInto(const Layer* node, RuntimeBinding* binding,
                                                     const PAGXDocument* document);
};

}  // namespace pagx
