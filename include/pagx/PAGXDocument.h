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
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "pagx/FontConfig.h"
#include "pagx/PAGFont.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Node.h"
#include "pagx/types/Data.h"
#include "pagx/types/Rect.h"

namespace pagx {

class DataBind;
class PAGImage;
class LayoutContext;
class PAGScene;
class ViewModel;
class Image;
class ImagePattern;

/**
 * One structured parse diagnostic. `line` is the 1-based source line the error refers to, or -1
 * when the error is document-wide (e.g. a duplicate id with no owning element).
 */
struct PAGXDiagnostic {
  int line = -1;
  std::string message = {};
};

/**
 * PAGXDocument is the root container for a PAGX document. It owns the resources, layers, and font
 * configuration of a parsed/authored document, and tracks the live PAGScene instances created from
 * it so post-build edits issued through notifyChange() can be broadcast to each scene. Use
 * PAGXImporter to load documents and PAGXExporter to save documents.
 */
namespace detail {

// Defined in src/pagx/DocumentAccess.h. Importers register addressable nodes while building a
// document; the definition stays out of the public surface so nothing else can reach for it.
struct DocumentAccess;

// Defined in src/pagx/SpringEasingRawMetadata.h. Invalid spring declarations keep their authored
// attributes in a document-owned side table so public keyframe and transition models stay free of
// import/export bookkeeping.
class SpringRawMetadataAccess;
struct SpringRawMetadataStore;

}  // namespace detail

/**
 * A non-owning view of an Image node and its owning document. Keep the root document and its
 * resolved external document chain alive, and do not mutate the document concurrently while using
 * this view. Destroying the owner, removing or transferring the Image node, or detaching or
 * replacing an external document invalidates the view; re-enumerate after any such operation.
 * Calling loadImages() does not invalidate the view.
 */
struct ImageNodeRef {
  /**
   * The document that owns `image`.
   */
  PAGXDocument* owner = nullptr;

  /**
   * The referenced Image node.
   */
  Image* image = nullptr;
};

/**
 * A runtime image to install on one Image node, for PAGXDocument::loadImages().
 */
struct ImageRuntimePayload {
  /**
   * The document that owns `image`. It must be this document or a document in the resolved
   * external composition chain; do not pass an unrelated document. loadImages() validates only
   * that this owner actually owns `image`.
   */
  PAGXDocument* owner = nullptr;

  /**
   * The Image node to update.
   */
  Image* image = nullptr;

  /**
   * The image the node renders with, or an empty pointer to clear its runtime image.
   */
  std::shared_ptr<PAGImage> runtimeImage = nullptr;
};

class PAGXDocument : public Node {
 public:
  /**
   * Creates an empty document with the specified size.
   * @param width the canvas width in pixels
   * @param height the canvas height in pixels
   */
  static std::shared_ptr<PAGXDocument> Make(float width, float height);

  /**
   * Canvas width.
   */
  float width = 0;

  /**
   * Canvas height.
   */
  float height = 0;

  /**
   * The id (without the leading '@') of the Layer that the document renders as its default static
   * output, or empty when the document renders the whole canvas. Declared by the `targetLayer`
   * root attribute, which must be paired with `outputBounds`.
   *
   * This field is public for inspection. To change the declaration, prefer setOutputView(), which
   * updates both fields and notifies scenes rooted in this document. When assigning the field
   * directly, update both fields as a pair and call notifyChange({this}, false) afterwards.
   */
  std::string targetLayerId = {};

  /**
   * The output rectangle in document-root coordinates used when `targetLayerId` is set. Declared by
   * the `outputBounds` root attribute. std::nullopt when the document renders the whole canvas.
   *
   * This field is public for inspection. To change the declaration, prefer setOutputView(), which
   * updates both fields and notifies scenes rooted in this document. When assigning the field
   * directly, update both fields as a pair and call notifyChange({this}, false) afterwards.
   */
  std::optional<Rect> outputBounds = std::nullopt;

  /**
   * Replaces the document's output view declaration with the given target layer and bounds.
   * The id is the Layer id itself, without the leading '@'. Both fields are written before scenes
   * rooted in this document are notified. Repeated calls with unchanged values still notify.
   * Invalid declarations are not rejected here. They keep the document in an Invalid output view
   * state that live scenes report through PAGScene::getOutputViewInfo(), and PAGScene::Make()
   * rejects newly created scenes until the declaration is fixed or cleared.
   * @param layerId the id (without the leading '@') of the target Layer.
   * @param bounds the output rectangle in document-root coordinates.
   */
  void setOutputView(const std::string& layerId, const Rect& bounds);

  /**
   * Removes the document's output view declaration, including authored attribute text that failed
   * to parse. Scenes rooted in this document are notified automatically and render the whole canvas
   * again.
   */
  void clearOutputView();

  /**
   * Top-level layers (raw pointers, owned by nodes).
   */
  std::vector<Layer*> layers = {};

  /**
   * Top-level animation and state-machine definitions from the document's &lt;Animations&gt; block,
   * in declaration order. Each entry is either an Animation or a StateMachine; check nodeType() to
   * dispatch.
   */
  std::vector<Node*> animations = {};

  /**
   * The ViewModel schema bound to this document (raw pointer, owned by nodes).
   */
  ViewModel* viewModel = nullptr;
  /**
   * DataBind nodes that bind ViewModel properties to this document's layers (raw pointers, owned
   * by nodes).
   */
  std::vector<DataBind*> dataBinds = {};

  /**
   * Creates a node of the specified type and adds it to the document management.
   * If an ID is provided, the node will be indexed for lookup.
   * If the ID already exists, an error will be logged and the new node will replace the old one in
   * the index.
   *
   * Binary compatibility: T is constructed here, in the caller's translation unit, so the caller's
   * view of T decides both the allocation size and which fields are initialized. A caller built
   * against older headers allocates the older sizeof(T), and a library that writes a field added
   * since then writes past the end of that object. Appending new fields at the end of a node class
   * keeps the existing offsets stable and may happen to fit in the trailing padding, but that
   * depends on the layout of each class rather than being a guarantee. Adding or changing fields in
   * a node class is therefore an ABI break: rebuild callers against the headers of the library they
   * link.
   *
   * @param id an optional unique identifier for the node, used for lookup via findNode(). If empty,
   * the node is not indexed.
   */
  template <typename T>
  T* makeNode(const std::string& id = "") {
    auto node = std::unique_ptr<T>(new T());
    auto* result = node.get();
    registerNode(result, id);
    nodeSet.insert(result);
    nodes.push_back(std::move(node));
    return result;
  }

  /**
   * Finds a node by ID within this document's own node index.
   * Returns nullptr if not found, or if the node belongs to an external composition document.
   * @param id The unique identifier of the node.
   * @return A pointer to the node, or nullptr if not found in this document.
   */
  Node* findNode(const std::string& id) const;

  /**
   * Finds a node of the specified type by ID within this document's own node index.
   * The caller must ensure T matches the actual node type, otherwise behavior is undefined.
   * Returns nullptr if not found, or if the node belongs to an external composition document.
   * @param id The unique identifier of the node.
   * @return A pointer to the node cast to type T, or nullptr if not found in this document.
   */
  template <typename T>
  T* findNode(const std::string& id) const {
    return static_cast<T*>(findNode(id));
  }

  /**
   * All nodes in the document (owned by the document). Do not push into this vector directly:
   * use makeNode() for new nodes and adoptNodes() to take over nodes from another document — a
   * direct push leaves the node's index stale and invisible to ownsNode().
   *
   * Some entries are synthesized wrappers for mounted imports (see isMountedComposition()):
   * they are runtime adapters, not authored resources, and must be skipped when enumerating
   * or serializing resources.
   */
  std::vector<std::unique_ptr<Node>> nodes = {};

  /**
   * Transfers ownership of all nodes from another document. Conflicting non-empty ids are renamed
   * to unique values before transfer. Afterwards, ownsNode() recognizes the adopted nodes, and
   * findNode() and data-bind "@id" targets resolve every adopted non-empty id without replacing
   * existing host references.
   *
   * On success, `other` is drained: node ownership, id and image-path indexes, root layer and
   * animation lists, ViewModel/DataBind references, font configuration and layout state are cleared.
   * Root lists are not merged into this document; callers attach the adopted nodes before notifying
   * changes. A source with live scenes is refused and an error is appended to this document without
   * changing the source. Passing *this is a no-op.
   * @param other the source document; drained only after a successful transfer.
   */
  void adoptNodes(PAGXDocument& other);

  /**
   * Parse diagnostics collected by importers. Entries prefixed with `warning:` are recoverable and
   * describe normalized or unsupported input. Unprefixed entries are error-level diagnostics and
   * are not guaranteed to indicate structural failures. Importers may still return a usable
   * document when the list contains only warnings.
   */
  std::vector<std::string> errors = {};

  /**
   * Structured parse diagnostics, parallel to errors. Importers record entries here with their
   * 1-based source line (or -1 when document-wide) so editors can place markers without parsing
   * the error strings.
   */
  std::vector<PAGXDiagnostic> diagnostics = {};

  /**
   * Returns true if any active import directive has not been resolved or mounted. This query does
   * not parse content. Inline SVG is mounted lazily on first applyLayout() or scene creation, when
   * the SVG importer is linked (PAG_BUILD_SVG), and then no longer counts as unresolved. A failed or
   * unsupported inline import and a file import that still needs `pagx resolve` do count. Inline
   * content ignored in favor of an explicit composition declaration does not count.
   * @return true if an active import still prevents rendering without resolution or layout.
   */
  bool hasUnresolvedImports() const;

  /**
   * Returns true if the node is a synthesized wrapper for mounted inline or external-file content.
   * Such wrappers are runtime adapters, not editable resources. Their content belongs to a separate
   * document; flatten imports before editing it. The answer does not depend on the wrapper's id.
   * @param node the node to inspect; null and nodes not owned by this document return false.
   * @return true for a mounted composition wrapper owned by this document.
   */
  bool isMountedComposition(const Node* node) const;

  /**
   * Detaches the inline-import sub-document mounted on the given layer (the inverse of the mount
   * applyLayout performs), clearing the composition reference and removing the wrapper node from
   * the document. Returns true when the layer had a mounted inline import; a no-op otherwise —
   * in particular for external-file compositions, which a layer may carry alongside leftover
   * inline content (those wrappers are not ours to remove). Call before flattening an import
   * through resolve so the layer renders the flattened contents instead of the composition
   * reference.
   *
   * Safe to call while PAGScene instances built from this document are still alive: every live
   * scene rebuilds its runtime tree before the sub-document is released, so no runtime PAGLayer is
   * left pointing at the freed nodes (PAGLayer::node, PAGComposition::document). Runtime handles
   * cached by the host before this call are replaced by the rebuild, so re-query them afterwards
   * instead of reusing the old ones.
   * @param layer the layer whose inline import should be detached.
   */
  bool detachInlineImport(Layer* layer);

  /**
   * Returns a list of external file paths referenced by Image nodes or external composition layers
   * that have no embedded data. Data URIs (a `data:` scheme, case-insensitive) are excluded. The
   * caller is responsible for skipping paths it has already supplied (e.g. via
   * PAGXDocument::loadFileData).
   */
  std::vector<std::string> getExternalFilePaths() const;

  /**
   * Returns a list of local file paths referenced by Image nodes that have no embedded data and
   * can be read via local I/O. Data URIs and any other URI-scheme paths (http/https/file/ftp/etc.)
   * are excluded, as are external composition layer paths. Use this instead of
   * getExternalFilePaths() when the consumer performs direct local file reads (e.g. ImageEmbedder);
   * URI-form resources are left untouched for the host to resolve.
   */
  std::vector<std::string> getExternalImagePaths() const;

  /**
   * Returns every Image node of this document and of its resolved external composition documents,
   * each with the document that owns it. Entries follow document order and a document reached
   * through several layers is enumerated once. Nodes synthesized for mounted imports are not Image
   * nodes themselves; the images they reference are owned by the sub-document that is enumerated.
   */
  std::vector<ImageNodeRef> getImageNodes();

  /**
   * Same as getImageNodes(), restricted to Image nodes whose filePath equals the given path
   * exactly. One path may be referenced by several Image nodes, so the result can hold more than
   * one entry; they all share the same bytes but may differ in other fields.
   * @param filePath the exact file path to match against Image nodes.
   */
  std::vector<ImageNodeRef> getImageNodesByFilePath(const std::string& filePath);

  /**
   * Loads external file data matching the given file path. Image data is embedded into matching
   * Image nodes, while PAGX data is parsed and attached to matching external composition layers.
   * For performance, load all external file data before creating any PAGScene from this document.
   * If called after a PAGScene exists, changes are reflected in existing scenes via notifyChange.
   * When structural nodes (e.g. composition layers) are loaded, applyLayout() is triggered as part
   * of the propagation, so the document is laid out even if no scene exists yet.
   *
   * Every Image node sharing the path receives the same payload, which is what makes one call
   * enough when several nodes are variants of one resource. Injected per-node products that must
   * differ between those nodes belong to loadImages() instead.
   *
   * This method only writes Image::data and leaves an existing runtime image untouched, so a node
   * that already renders a host-supplied image keeps it. Call loadImages() when the runtime image
   * must be replaced or cleared.
   * @param filePath the external file path to match against Image nodes or composition layers
   * @param data the file content to embed or parse
   * @return true if a matching node was found and its data was loaded successfully
   */
  bool loadFileData(const std::string& filePath, std::shared_ptr<Data> data);

  /**
   * Batch version of loadFileData. Loads file data for all Image nodes whose filePath matches
   * a key in the map in a single pass over the nodes. More efficient than calling loadFileData
   * individually for each file when embedding multiple images.
   * @param fileDataMap a map from file path to the file content to embed
   */
  void loadFileDataMap(const std::unordered_map<std::string, std::shared_ptr<Data>>& fileDataMap);

  /**
   * Returns the document's font configuration. Importers populate fallback fonts here
   * (e.g. the HTML importer registers every concrete name from CSS `font-family` stacks
   * so glyph-level fallback can pick them up at layout time). Callers may also register
   * additional typefaces or fallbacks directly before invoking `applyLayout`.
   */
  FontConfig& fontConfig() {
    return _fontConfig;
  }
  const FontConfig& fontConfig() const {
    return _fontConfig;
  }

  /**
   * Supplies a host-decoded image for the given external file path. Image nodes whose filePath
   * matches (in this document and its resolved external documents) render with this image instead
   * of decoding from their own data or file path; passing an empty shared_ptr clears a previous
   * one. The image is runtime-only state and is not serialized. Use this for resources the host
   * loads itself (e.g. asynchronously, or from a GPU texture via PAGImage::MakeFromTexture).
   * Existing scenes refresh the affected layers in place.
   *
   * Note: this affects ImagePattern rendering only. ViewModel image-valued properties resolve
   * images through their own decode chain (data → dataURI → filePath) and do not consult the
   * runtime image set here.
   * @param filePath the external file path as declared in the document's Image nodes
   * @param image the decoded image to use, or an empty shared_ptr to clear it
   * @return true if a matching Image node was found
   */
  bool loadFileData(const std::string& filePath, std::shared_ptr<PAGImage> image);

  /**
   * Sets the runtime image of several Image nodes in a single call, which is the only entry that
   * can give nodes sharing one filePath different images. Payloads are grouped by owning document
   * and each document is notified once; a document may belong to this document's resolved external
   * composition chain.
   *
   * Each owner must own its image and must be this document or one from its resolved external
   * composition chain. The caller is responsible for that chain relationship; this method
   * validates only ownership and the Image node type, not chain membership. Passing an unrelated
   * document is an API misuse.
   *
   * The image is runtime-only state and is not serialized. The call is atomic: if any payload has
   * a null owner or image, an owner that does not own the node, or a node that is not an Image,
   * nothing is modified and false is returned, so a caller never has to reason about a partially
   * applied batch. An empty list returns true without notifying anything, which distinguishes
   * "nothing to do" from "rejected".
   * @param payloads the nodes to update and the image each one renders with; an empty image
   * pointer clears that node's runtime image.
   * @return true if every payload was applied.
   */
  bool loadImages(const std::vector<ImageRuntimePayload>& payloads);

  /**
   * Executes auto layout on the document, positioning layers according to their layout
   * constraints. Must be called before rendering or font embedding. Re-running layout on an
   * already-laid-out document is supported (notifyChange relies on this to reflect edits): the
   * reset branch discards the cached layout outputs first so nodes are re-measured from their
   * current fields. Before re-embedding a document that already has embedded fonts, call
   * clearEmbed() so layout uses fresh shaping data.
   * @param fontConfig Optional font config for text measurement and rendering. When provided,
   *                   updates the internal config before layout. Pass nullptr to use the
   *                   previously set config (or no config).
   */
  void applyLayout(const FontConfig* fontConfig = nullptr);

  /**
   * Lays out only the layers an actual instance can reach: root layers, their children, mask
   * owners and the compositions those layers reference. Definitions that nothing mounted is not
   * measured, so an unmounted composition cannot activate its own cyclic content during export.
   * Local external documents are laid out with the host font config like applyLayout.
   * @param fontConfig optional font config for text measurement; nullptr keeps the current one.
   * @param snapLayoutPositions rounds layout-generated positions to whole pixels; disable it for
   *        vector output that must preserve sub-pixel centering (e.g. a 13px item in a 16px box).
   */
  void applyReachableLayout(const FontConfig* fontConfig = nullptr,
                            bool snapLayoutPositions = true);

  /**
   * Returns true if applyLayout() has been called at least once.
   */
  bool isLayoutApplied() const {
    return layoutApplied;
  }

  /**
   * Marks whether this document's own nodes carry layout products. A consumer that keeps the
   * products in its own storage clears the flag so a later consumer re-measures instead of reading
   * unset values.
   */
  void setLayoutApplied(bool value) {
    layoutApplied = value;
  }

  /**
   * Embeds font data from Text nodes owned by this document after applyLayout(). Mounted
   * composition domains are left unchanged; flatten imports with `pagx resolve` before embedding
   * their fonts.
   * @return true if embedding succeeded, false if layout has not been applied.
   */
  bool embed();

  /**
   * Clears all embedded GlyphRuns from Text nodes in the document. Typically called before a
   * subsequent applyLayout() when re-embedding a file that already has embedded fonts, so that
   * layout performs runtime shaping instead of reusing stale embedded data.
   */
  void clearEmbed();

  /**
   * Returns the set of unique (fontFamily, fontStyle) pairs required by Text nodes in this
   * document and all loaded external composition documents (externalDoc). Call after all
   * external file data has been loaded via loadFileData() to get complete results. The caller
   * can use this list to register fonts with FontConfig before applyLayout() or embed().
   * Empty fontFamily entries are skipped.
   * @return deduplicated list of PAGFont. Results are sorted.
   */
  std::vector<PAGFont> getRequiredFonts() const;

  /**
   * Reflects post-build edits to the given nodes in every scene created from this document, reusing
   * Layer handles where possible. Accepts Layer, timeline (Animation / AnimationObject / Channel),
   * and content nodes; a content node refreshes its owning Layer. GlyphRun, Font, and Glyph are not
   * supported — edit the Text node with layoutChanged = true instead.
   *
   * Channel and AnimationObject edits refresh driven data without rebuilding timelines, so the
   * current playback time and pause state are preserved. Animation and state-machine structural
   * edits still rebuild the timeline tree. The next apply() (for example advanceAndApply(0))
   * evaluates the edited channels at the preserved time.
   *
   * When layoutChanged is true, only list nodes directly edited or whose child list changed: the
   * whole chain for an "@id" reference change, or the container Layer for a structural child-list
   * edit. Any other Layer that auto layout repositions as a side effect is refreshed automatically,
   * so callers do not need to list such siblings. For external compositions, notify the document
   * that owns the nodes; foreign nodes are skipped (see ownsNode()).
   *
   * @param dirtyNodes nodes whose fields or child lists changed. Must be owned by this document;
   * null and foreign entries are skipped; an empty list is a no-op.
   * @param layoutChanged true if any edit affects layout (size, fonts, text, geometry) or changes a
   * child list, which re-runs layout before refreshing; false skips layout for a cheaper
   * render-only refresh (safe only for edits that cannot move geometry, e.g. alpha, color). Adding
   * or removing content always requires true. SetNodeChannel callers can derive it from
   * RequiresLayout(NodeType, channel).
   *
   * Prefer passing the owning Layer when known: resolving a content node to its Layer scans all
   * nodes (O(N)).
   */
  void notifyChange(const std::vector<Node*>& dirtyNodes, bool layoutChanged);

  /**
   * Returns true if the node belongs to this document. A node belongs to exactly one document;
   * passing a node owned by a different document to notifyChange has no effect on this document's
   * scenes. Use this to dispatch a multi-document edit to the right owners, or to validate a node's
   * origin before notifying. Also returns true when the node is this document itself (used to
   * support notifyChange({doc}) for document-level changes such as width/height).
   * @param node the node to check; null returns false.
   */
  bool ownsNode(const Node* node) const;

  /**
   * Returns the position of a node in this document's node list, or -1 when the node is not owned
   * by this document. The index is positional and changes when the node list changes, so callers
   * must resolve it again after any structural edit instead of caching it.
   * @param node the node to look up; null returns -1.
   */
  int indexOf(const Node* node) const;

  NodeType nodeType() const override {
    return NodeType::Document;
  }

 private:
  PAGXDocument() = default;

  const std::vector<const Layer*>& findLayersByImageFilePath(const std::string& imageFilePath);
  void invalidateImageFilePathIndex();
  void loadFileDataMapInChain(
      const std::unordered_map<std::string, std::shared_ptr<Data>>& fileDataMap,
      std::unordered_set<const PAGXDocument*>& visited,
      std::unordered_map<PAGXDocument*, std::vector<Node*>>& dirtyImages);
  void appendExternalFilePaths(std::vector<std::string>* paths,
                               std::unordered_set<const PAGXDocument*>& visited,
                               std::unordered_set<std::string>& chain) const;

  // Sets runtimeImage on every Image node matching filePath in this document and its resolved
  // external documents, collecting the touched Image nodes per owning document.
  static void LoadImageInChain(
      PAGXDocument* document, const std::string& filePath, const std::shared_ptr<PAGImage>& image,
      std::unordered_map<PAGXDocument*, std::vector<Node*>>& docDirtyImages,
      std::unordered_set<const PAGXDocument*>& visited);

  // Recursive layout worker. visited holds the documents on the current ancestor path so an
  // externalDoc cycle built directly through the API (bypassing loadFileData's own chain guard)
  // is detected and stops the recursion instead of overflowing the stack. When changedOut is not
  // null and the document was already laid out, every Layer whose layoutBounds differ from before
  // the re-layout is appended to it, so notifyChange can auto-refresh siblings that auto layout
  // repositioned without the caller having to list them.
  void applyLayout(const FontConfig* config, std::unordered_set<const PAGXDocument*>& visited,
                   std::vector<Layer*>* changedOut, bool mountImports, bool reachableOnly = false,
                   bool snapLayoutPositions = true);
  static void layoutLayers(const std::vector<Layer*>& layers, float containerW, float containerH,
                           LayoutContext* context);

  void registerNode(Node* node, const std::string& id);

  // Renames ids in `other` that collide with ids already used by this document (or repeat within
  // `other` itself) to fresh unique ones, so adoptNodes() can register them without duplicates.
  // Importer auto-generated ids (image1, path1, ...) collide as a matter of course when several
  // inline SVGs merge into one document. Only adoptNodes() should call this: renaming on its own
  // changes ids on nodes the other document still owns, so call rename through adoptNodes().
  void renameCollidingIds(PAGXDocument* other);

  // PAGScene lifecycle hooks (called from PAGScene::Make / ~PAGScene).
  void registerLiveScene(const std::shared_ptr<PAGScene>& scene);
  void unregisterLiveScene(PAGScene* scene);
  // True while at least one PAGScene is still rendering from this document. adoptNodes() refuses to
  // drain such a document: the scene would keep rebuilding its runtime tree from an emptied model
  // and silently stop drawing, with no error to point at the cause.
  bool hasLiveScenes() const;

  // Rebuilds the runtime tree of every live scene built from this document. Called by operations
  // that remove nodes an existing runtime tree may still reference: the tree is regenerated from
  // the node list while those nodes are still alive, so nothing reads freed memory on the way out.
  void rebuildLiveScenes();
  void notifyOutputViewChanged();

  FontConfig _fontConfig;
  std::string sourceDirectory = {};
  bool layoutApplied = false;
  std::unordered_map<std::string, Node*> nodeMap = {};
  // O(1) containment check for ownsNode(), maintained alongside nodes.
  std::unordered_set<const Node*> nodeSet = {};

  void removeNodes(const std::unordered_set<Node*>& nodesToRemove);
  void setNodeId(Node* node, const std::string& id);
  void resetLayoutState();

  void attachInlineImportDocuments();

  // Layers whose inline import content failed to parse; they are reported once and skipped by
  // later attach passes so repeated layouts (notifyChange re-runs applyLayout) do not re-append
  // the same error. Cleared by detachInlineImport so a re-parse after a content fix retries.
  std::unordered_set<const Layer*> inlineImportMountFailures = {};

  // Synthesized adapters for inline imports and external composition files. They are not authored
  // resources and must not be edited or serialized into the owner's resource domain.
  enum class MountType { InlineImport, ExternalFile };
  std::unordered_map<const Node*, MountType> mountedCompositions = {};

  // How many setLayoutSize calls the last layout pass skipped through the layout memo. Read by
  // tests only: without it a memo regression is invisible, because skipping less still produces the
  // same geometry.
  int lastLayoutMemoHits = 0;

  // Live PAGScene instances created from this document. Stored as weak_ptr so that the document
  // does not keep PAGScene alive; expired entries are pruned during notifyChange.
  std::vector<std::weak_ptr<PAGScene>> liveScenes = {};

  friend class FontEmbedder;
  friend class ModifierResolver;

  // Lazily built index of Image node filePath -> pagx Layer list, used by
  // findLayersByImageFilePath(). Built on first query; invalidated by notifyChange() since edits
  // may alter the tree topology or Image node filePath values. Also freed when the document is
  // destroyed (on the next parsePAGX() call).
  std::unordered_map<std::string, std::vector<const Layer*>> layersByImageFilePath = {};
  bool layersByImageFilePathBuilt = false;

  // Raw text of the `targetLayer`/`outputBounds` root attributes that could not be parsed into
  // targetLayerId/outputBounds. The exporter replays them verbatim so an invalid declaration keeps
  // failing on reload instead of degrading into a whole-canvas document. std::nullopt means the
  // attribute was absent or parsed successfully; an empty string means it was present but empty.
  std::optional<std::string> declaredTargetLayer = std::nullopt;
  std::optional<std::string> declaredOutputBounds = std::nullopt;

  // Incremented whenever the node registry changes shape: a node is created, actually removed, or
  // re-indexed under a new id. PAGScene compares it with its output view validation snapshot to
  // prove that a notification cannot have changed which ids exist in this document.
  uint64_t nodeRegistryVersion = 0;

  std::shared_ptr<detail::SpringRawMetadataStore> springRawMetadata = nullptr;

  friend class OutputViewDeclarationAccess;
  friend class OutputViewValidationAccess;
  friend class detail::SpringRawMetadataAccess;
  friend class PAGXImporter;
  friend class PAGXExporter;
  friend class TextLayoutContext;
  friend class PAGScene;
  friend class PAGComposition;
  friend class LayerBuilderContext;
  friend class LayerBuilderSession;
  friend struct detail::DocumentAccess;
};

}  // namespace pagx
