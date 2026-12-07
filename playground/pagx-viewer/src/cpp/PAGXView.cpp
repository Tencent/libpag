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

#include "PAGXView.h"
#include <GLES3/gl3.h>
#include <emscripten/html5.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "PAGXDiagnostics.h"
#include "PAGXSelectionResolver.h"
#include "base/utils/Log.h"
#include "imagecorrection/ImageColorCorrectionParser.h"
#include "imagecorrection/ImageCorrectionInjector.h"
#include "pagx/PAGComposition.h"
#include "pagx/PAGLayer.h"
#include "pagx/PAGXImporter.h"
#include "pagx/PAGXNodeChannel.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Element.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/tgfx.h"
#include "pagx/types/Data.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/Canvas.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/Surface.h"
#include "tgfx/core/Typeface.h"
#include "tgfx/gpu/opengl/webgl/WebGLWindow.h"

using namespace emscripten;

namespace pagx {

// The frame duration threshold in milliseconds above which a frame is considered slow.
static constexpr double SlowFrameThresholdMs = 32.0;
// The time window in milliseconds for averaging frame durations to detect performance recovery.
static constexpr double RecoveryWindowMs = 2000.0;
// The timeout in milliseconds to detect the end of a zoom-in gesture.
static constexpr double ZoomInEndTimeoutMs = 300.0;
// The timeout in milliseconds to detect the end of a zoom-out gesture.
static constexpr double ZoomOutEndTimeoutMs = 800.0;
// The delay in milliseconds before retrying a tile refinement upgrade after zoom ends.
static constexpr double UpgradeRetryDelayMs = 300.0;
// The initial delay in milliseconds before upgrading tile refinement after zoom ends.
static constexpr double InitialUpgradeDelayMs = 200.0;
// The minimum number of normal frames required to recover from slow state in static mode.
static constexpr size_t MinRecoveryFramesStatic = 20;
// The minimum number of normal frames required to recover from slow state after zoom ends.
static constexpr size_t MinRecoveryFramesZoomEnd = 10;

static uint8_t* CopyFromEmscripten(const val& emscriptenData, unsigned int* outLength) {
  if (emscriptenData.isUndefined()) {
    return nullptr;
  }
  unsigned int length = emscriptenData["length"].as<unsigned int>();
  if (length == 0) {
    return nullptr;
  }
  auto buffer = new (std::nothrow) uint8_t[length];
  if (!buffer) {
    return nullptr;
  }
  auto memory = val::module_property("HEAPU8")["buffer"];
  auto memoryView = emscriptenData["constructor"].new_(
      memory, static_cast<unsigned int>(reinterpret_cast<uintptr_t>(buffer)), length);
  memoryView.call<void>("set", emscriptenData);
  *outLength = length;
  return buffer;
}

static std::shared_ptr<tgfx::Data> GetTGFXDataFromEmscripten(const val& emscriptenData) {
  unsigned int length = 0;
  auto buffer = CopyFromEmscripten(emscriptenData, &length);
  if (!buffer) {
    return nullptr;
  }
  return tgfx::Data::MakeAdopted(buffer, length, tgfx::Data::DeleteProc);
}

static std::shared_ptr<Data> GetPagxDataFromEmscripten(const val& emscriptenData) {
  unsigned int length = 0;
  auto buffer = CopyFromEmscripten(emscriptenData, &length);
  if (!buffer) {
    return nullptr;
  }
  return Data::MakeAdopt(buffer, length);
}

PAGXView::PAGXView(const std::string& canvasID) : canvasID(canvasID) {
}

void PAGXView::registerFonts(const val& fontVal, const val& emojiFontVal) {
  auto fontData = GetTGFXDataFromEmscripten(fontVal);
  if (fontData) {
    fontConfig.addFallbackFont(fontData->data(), fontData->size(), 0);
  }
  auto emojiFontData = GetTGFXDataFromEmscripten(emojiFontVal);
  if (emojiFontData) {
    fontConfig.addFallbackFont(emojiFontData->data(), emojiFontData->size(), 0);
  }
}

bool PAGXView::loadPAGX(const val& pagxData) {
  parsePAGX(pagxData);
  return buildLayers();
}

void PAGXView::resetScene() {
  scene = nullptr;
  playbackClock.reset(nullptr);
  hasOutputView = false;
  outputSurface = nullptr;
  pagxWidth = 0.0f;
  pagxHeight = 0.0f;
  lastRecording = nullptr;
  lastAnimationTimeMs = -1.0;
  presentImmediately = true;
}

void PAGXView::parsePAGX(const val& pagxData) {
  invalidateLayerInstances();
  document = nullptr;
  resetScene();
  auto data = GetPagxDataFromEmscripten(pagxData);
  if (!data) {
    return;
  }
  document = PAGXImporter::FromXML(data->bytes(), data->size());
}

emscripten::val PAGXView::validatePAGX(const val& pagxData) const {
  auto diagnostics = val::array();
  auto data = GetPagxDataFromEmscripten(pagxData);
  if (!data) {
    return diagnostics;
  }
  auto validationDocument = PAGXImporter::FromXMLWithDiagnostics(data->bytes(), data->size());
  if (!validationDocument) {
    // Only a DOM parse failure or a non-pagx root reaches here; schema/reference errors stay on the
    // returned document as structured {line, message} diagnostics with their exact lines.
    auto diagnostic = val::object();
    diagnostic.set("message", "Unable to parse document.");
    diagnostic.set("line", -1);
    diagnostics.call<void>("push", diagnostic);
    return diagnostics;
  }
  for (const auto& diagnostic : CollapseDiagnostics(validationDocument->diagnostics)) {
    auto item = val::object();
    item.set("message", diagnostic.message);
    item.set("line", diagnostic.line);
    diagnostics.call<void>("push", item);
  }
  return diagnostics;
}

std::vector<std::string> PAGXView::getExternalFilePaths() const {
  if (!document) {
    return {};
  }
  return document->getExternalFilePaths();
}

emscripten::val PAGXView::hitTest(float surfaceX, float surfaceY) {
  auto target = ResolveSelectionTarget(scene, document.get(), surfaceX, surfaceY);
  if (target == nullptr) {
    return emscripten::val::null();
  }
  // The host owns the source document, so the source-side fields come from the node the runtime
  // layer points at. Only the reference node's index and start line are needed for editor
  // highlighting; bounds come from getNodeBounds() and the end line from the source map.
  const auto* node = target->getNode();
  auto obj = emscripten::val::object();
  obj.set("index", document != nullptr ? document->indexOf(node) : -1);
  obj.set("startLine", node->sourceLine);
  return obj;
}

emscripten::val PAGXView::getNodeSourceMap() const {
  auto array = emscripten::val::array();
  if (document == nullptr) {
    return array;
  }
  for (size_t i = 0; i < document->nodes.size(); i++) {
    const auto* node = document->nodes[i].get();
    if (document->isMountedComposition(node)) {
      continue;
    }
    auto entry = emscripten::val::object();
    entry.set("index", static_cast<int>(i));
    entry.set("startLine", node->sourceLine);
    entry.set("endLine", node->endLine);
    entry.set("nodeType", static_cast<int>(node->nodeType()));
    auto channels = emscripten::val::array();
    for (const auto& channel : ListChannels(node->nodeType())) {
      channels.call<void>("push", channel);
    }
    entry.set("channels", channels);
    array.call<void>("push", entry);
  }
  return array;
}

// Collects every runtime layer instance built from the given source node by walking the runtime
// tree in pre-order. The core runtime intentionally does not maintain a source-node -> instance
// map, so the host (which holds the source document) owns the node-to-runtime correspondence.
// A pre-order walk matches the tree's construction order, so instances come back in the same
// order the runtime tree declares them.
static void CollectLayerInstances(
    const std::shared_ptr<PAGLayer>& layer,
    std::unordered_map<const Node*, std::vector<std::shared_ptr<PAGLayer>>>& out) {
  if (layer == nullptr) {
    return;
  }
  const auto* node = layer->getNode();
  if (node != nullptr && node->nodeType() == NodeType::Layer) {
    out[node].push_back(layer);
  }
  for (const auto& child : layer->getChildren()) {
    CollectLayerInstances(child, out);
  }
}

void PAGXView::invalidateLayerInstances() {
  layerInstances.clear();
  layerInstancesCached = false;
}

emscripten::val PAGXView::getNodeBounds(int index) {
  if (document == nullptr || index < 0 || index >= static_cast<int>(document->nodes.size())) {
    return emscripten::val::null();
  }
  Node* n = document->nodes[index].get();
  // hitTest granularity is Layer-level, so bounds are only meaningful for Layer nodes.
  if (n->nodeType() != NodeType::Layer) {
    return emscripten::val::null();
  }
  if (scene == nullptr) {
    return emscripten::val::null();
  }
  auto root = scene->rootComposition();
  if (root == nullptr) {
    return emscripten::val::null();
  }
  auto* layerNode = static_cast<Layer*>(n);
  if (!layerInstancesCached) {
    layerInstances.clear();
    CollectLayerInstances(root, layerInstances);
    layerInstancesCached = true;
  }
  const std::vector<std::shared_ptr<PAGLayer>> emptyInstances = {};
  const auto& instances =
      layerInstances.count(layerNode) > 0 ? layerInstances.at(layerNode) : emptyInstances;
  // Report the text element's own laid-out height (surface pixels) alongside the pure tight
  // bounds. Selection-outline slack is an editor-overlay policy, so the host decides whether to
  // expand the box; keeping it out of this generic bounds query avoids imposing the magic number on
  // other callers and avoids over-expanding mixed-content layers.
  auto textBox = TextBoxOf(layerNode);
  float zoom = contentScale * userZoom;
  float textHeight = textBox.isEmpty() ? 0.0f : textBox.height * zoom;
  auto array = emscripten::val::array();
  size_t visibleCount = 0;
  for (const auto& layer : instances) {
    auto rect = scene->getTightGlobalBounds(layer);
    if (rect.isEmpty()) {
      continue;
    }
    auto obj = emscripten::val::object();
    obj.set("x", rect.x);
    obj.set("y", rect.y);
    obj.set("w", rect.width);
    obj.set("h", rect.height);
    obj.set("textHeight", textHeight);
    array.call<void>("push", obj);
    ++visibleCount;
  }
  if (visibleCount == 0) {
    return emscripten::val::null();
  }
  return array;
}

bool PAGXView::setNodeChannel(int index, const std::string& channel, const std::string& value) {
  if (document == nullptr || index < 0 || index >= static_cast<int>(document->nodes.size())) {
    return false;
  }
  Node* node = document->nodes[index].get();
  if (node == nullptr || document->isMountedComposition(node) ||
      !ChannelExists(node->nodeType(), channel)) {
    return false;
  }
  if (!SetNodeChannelFromString(node, channel, value)) {
    return false;
  }
  // RequiresLayout tells whether the edit only shows up after a layout pass; a render-only refresh
  // (layoutChanged=false) is the cheap path for edits that cannot move geometry (alpha/color/...).
  // notifyChange resolves content nodes to their owning Layers internally.
  bool layoutChanged = RequiresLayout(node->nodeType(), channel);
  document->notifyChange({node}, layoutChanged);
  invalidateLayerInstances();
  // A channel edit can add or remove timeline drivers, which rebuilds the runtime tree.
  playbackClock.refreshSpawnedTimelines();
  presentImmediately = true;
  return true;
}

bool PAGXView::loadFileData(const std::string& filePath, const val& fileData) {
  if (!document) {
    return false;
  }
  auto data = GetPagxDataFromEmscripten(fileData);
  if (!data) {
    return false;
  }
  // The core entry keeps its semantics: the original bytes land in the matching Image nodes, and
  // the correction below overwrites the runtime image of those that carry parameters.
  auto loaded = document->loadFileData(filePath, data);
  // A structural load mounts external compositions and rebuilds the runtime tree.
  invalidateLayerInstances();
  auto refs = document->getImageNodesByFilePath(filePath);
  if (refs.empty()) {
    return loaded;
  }
  // Nothing to correct on this path means the batch must not reach the injector at all: it carries
  // a null original, which would clear runtime images the host already attached and contradict the
  // "leaves an existing runtime image untouched" contract of loadFileData().
  if (!HasActiveColorCorrection(refs)) {
    return loaded;
  }
  // At most one decode for the whole path: every node of it shares this source.
  auto decoded = tgfx::Image::MakeFromEncoded(ToTGFXData(data));
  InjectDecodedCorrection(refs, decoded, "loadFileData", filePath);
  return loaded;
}

bool PAGXView::buildLayers() {
  resetScene();
  if (!document) {
    return false;
  }
  invalidateLayerInstances();
  document->applyLayout(&fontConfig);
  scene = PAGScene::Make(document);
  if (scene == nullptr) {
    return false;
  }
  playbackClock.reset(scene);
  playbackClock.play();
  lastAnimationTimeMs = -1.0;
  // PAGScene already compensates for the output origin; use only its size to frame the view so
  // the origin offset is not applied twice.
  auto outputBounds = scene->getOutputBounds();
  hasOutputView = outputBounds.has_value();
  pagxWidth = hasOutputView ? outputBounds->width : scene->width();
  pagxHeight = hasOutputView ? outputBounds->height : scene->height();
  applySceneDisplayOptions();
  updateContentTransform();
  presentImmediately = true;
  return true;
}

void PAGXView::advanceTimelines(double frameStartMs) {
  int64_t deltaUs = 0;
  if (lastAnimationTimeMs >= 0.0) {
    deltaUs = static_cast<int64_t>(std::max(0.0, frameStartMs - lastAnimationTimeMs) * 1000.0);
  }
  lastAnimationTimeMs = frameStartMs;
  playbackClock.advance(deltaUs);
}

void PAGXView::updateSize() {
  if (!ensureWindow()) {
    return;
  }
  int canvasWidth = 0;
  int canvasHeight = 0;
  emscripten_get_canvas_element_size(canvasID.c_str(), &canvasWidth, &canvasHeight);
  syncSurfaceSize(canvasWidth, canvasHeight);
}

bool PAGXView::ensureWindow() {
  if (window == nullptr) {
    window = tgfx::WebGLWindow::MakeFrom(canvasID);
  }
  return window != nullptr && window->getDevice() != nullptr;
}

void PAGXView::syncSurfaceSize(int canvasWidth, int canvasHeight) {
  if (!ensureWindow() || canvasWidth <= 0 || canvasHeight <= 0) {
    return;
  }
  if (tgfxSurface != nullptr && lastSurfaceWidth == canvasWidth &&
      lastSurfaceHeight == canvasHeight) {
    return;
  }
  auto device = window->getDevice();
  auto context = device->lockContext();
  if (context == nullptr) {
    return;
  }
  tgfxSurface = tgfx::Surface::MakeFrom(context, window);
  outputSurface = nullptr;
  device->unlock();
  if (tgfxSurface == nullptr) {
    return;
  }
  pagSurface = pagx::MakeFrom(device, tgfxSurface);
  lastSurfaceWidth = canvasWidth;
  lastSurfaceHeight = canvasHeight;
  updateContentTransform();
  presentImmediately = true;
}

void PAGXView::updateContentTransform() {
  if (lastSurfaceWidth <= 0 || lastSurfaceHeight <= 0) {
    return;
  }
  if (pagxWidth <= 0 || pagxHeight <= 0) {
    return;
  }
  float scaleX = static_cast<float>(lastSurfaceWidth) / pagxWidth;
  float scaleY = static_cast<float>(lastSurfaceHeight) / pagxHeight;
  contentScale = std::min(scaleX, scaleY);
  contentOffsetX = (static_cast<float>(lastSurfaceWidth) - pagxWidth * contentScale) * 0.5f;
  contentOffsetY = (static_cast<float>(lastSurfaceHeight) - pagxHeight * contentScale) * 0.5f;
  applyDisplayTransform();
}

void PAGXView::applyDisplayTransform() {
  if (scene == nullptr) {
    return;
  }
  scene->getDisplayOptions()->setZoomScale(contentScale * userZoom);
  scene->getDisplayOptions()->setContentOffset(contentOffsetX * userZoom + userOffsetX,
                                               contentOffsetY * userZoom + userOffsetY);
}

void PAGXView::applySceneDisplayOptions() {
  if (scene == nullptr) {
    return;
  }
  auto options = scene->getDisplayOptions();
  if (hasOutputView) {
    options->setRenderMode(PAGRenderMode::Direct);
    options->setBackgroundColor({0, 0, 0, 0});
    return;
  }
  if (playbackClock.hasDefaultTimeline()) {
    // Tiled caches are invalidated on every animated frame, so tiling only adds overhead during
    // playback. Partial mode redraws just the dirty regions and keeps animated frames smooth.
    options->setRenderMode(PAGRenderMode::Partial);
    return;
  }
  options->setRenderMode(PAGRenderMode::Tiled);
  options->setTileUpdateMode(PAGTileUpdateMode::Smooth);
  options->setMaxTileCount(512);
  options->setMaxTilesRefinedPerFrame(currentMaxTilesRefinedPerFrame);
}

void PAGXView::updateZoomScaleAndOffset(float zoom, float offsetX, float offsetY) {
  if (hasOutputView) {
    userZoom = zoom;
    userOffsetX = offsetX;
    userOffsetY = offsetY;
    applyDisplayTransform();
    presentImmediately = true;
    return;
  }
  if (scene != nullptr) {
    if (zoom <= 1.0f) {
      scene->getDisplayOptions()->setSubtreeCacheMaxSize(1024);
    } else {
      scene->getDisplayOptions()->setSubtreeCacheMaxSize(0);
    }
  }

  bool zoomChanged = (std::abs(zoom - lastZoom) > 0.001f);
  if (zoomChanged) {
    if (!isZooming) {
      isZooming = true;
      accumulatedZoomChange = 0.0f;
      updateAdaptiveTileRefinement();
    }
    float currentChange = zoom - lastZoom;
    accumulatedZoomChange += currentChange;
    if (std::abs(accumulatedZoomChange) > 0.01f) {
      isZoomingIn = (accumulatedZoomChange > 0.0f);
    }
    lastZoomUpdateTimestampMs = emscripten_get_now();
  }

  userZoom = zoom;
  userOffsetX = offsetX;
  userOffsetY = offsetY;
  applyDisplayTransform();
  presentImmediately = true;
  lastZoom = zoom;
}

void PAGXView::setBackgroundColor(float red, float green, float blue, float alpha) {
  useCustomBackgroundColor = true;
  customBackgroundColor = {std::clamp(red, 0.0f, 1.0f), std::clamp(green, 0.0f, 1.0f),
                           std::clamp(blue, 0.0f, 1.0f), std::clamp(alpha, 0.0f, 1.0f)};
  if (scene != nullptr && !hasOutputView) {
    scene->getDisplayOptions()->setBackgroundColor(customBackgroundColor);
  }
  presentImmediately = true;
}

void PAGXView::clearBackgroundColor() {
  useCustomBackgroundColor = false;
  customBackgroundColor = {};
  if (scene != nullptr && !hasOutputView) {
    scene->getDisplayOptions()->setBackgroundColor(customBackgroundColor);
  }
  presentImmediately = true;
}

// Clip the output window after sampling to preserve the backdrop input for Glass/BackgroundBlur.
// Size the intermediate surface to the viewport to avoid allocating huge textures for the full
// document or the scaled output window when zooming.
bool PAGXView::drawOutputView(tgfx::Context* context) {
  if (outputSurface == nullptr) {
    outputSurface =
        tgfx::Surface::Make(context, lastSurfaceWidth, lastSurfaceHeight,
                            tgfx::ColorType::RGBA_8888, 1, false, 0, tgfxSurface->colorSpace());
  }
  if (outputSurface == nullptr) {
    return false;
  }
  auto surface = pagx::MakeFrom(window->getDevice(), outputSurface);
  // PAGScene::renderTo() scopes its canvas transform with AutoCanvasRestore, so the shared
  // outputSurface canvas needs no extra save/restore here.
  auto recording = pagx::Record(context, scene, surface, true);
  if (recording == nullptr) {
    return false;
  }
  context->submit(std::move(recording));
  auto image = outputSurface->makeImageSnapshot();
  if (image == nullptr) {
    return false;
  }
  auto canvas = tgfxSurface->getCanvas();
  auto saveCount = canvas->save();
  canvas->resetMatrix();
  canvas->clear(useCustomBackgroundColor ? ToTGFX(customBackgroundColor)
                                         : tgfx::Color::Transparent());
  auto options = scene->getDisplayOptions();
  auto offset = options->getContentOffset();
  auto scale = options->getZoomScale();
  canvas->clipRect(tgfx::Rect::MakeXYWH(offset.x, offset.y, std::ceil(pagxWidth * scale),
                                        std::ceil(pagxHeight * scale)),
                   false);
  canvas->drawImage(image);
  canvas->restoreToCount(saveCount);
  recording = context->flush();
  if (recording == nullptr) {
    return false;
  }
  context->submit(std::move(recording));
  return true;
}

void PAGXView::drawStaticFrame() {
  updateSize();
  if (tgfxSurface == nullptr) {
    return;
  }
  // A loaded or edited output view is dirty even when no host action set presentImmediately:
  // loadFileData() notifies the document and the scene marks itself dirty. A scene-less canvas
  // still needs the explicit flag because there is no content to query.
  bool hasPendingContent = scene != nullptr && scene->hasContentChanged();
  if (!presentImmediately && !hasPendingContent) {
    return;
  }
  auto device = window->getDevice();
  auto context = device->lockContext();
  if (context == nullptr) {
    return;
  }
  // Mark the frame pending before the first Record. Record consumes the scene's dirty flag, so a
  // later snapshot or flush failure must still leave the host a reason to retry this frame.
  presentImmediately = true;
  bool drawn = false;
  if (scene == nullptr) {
    tgfxSurface->getCanvas()->clear(useCustomBackgroundColor ? ToTGFX(customBackgroundColor)
                                                             : tgfx::Color::Transparent());
    auto recording = context->flush();
    if (recording != nullptr) {
      context->submit(std::move(recording));
      drawn = true;
    }
  } else {
    drawn = drawOutputView(context);
  }
  if (drawn) {
    presentImmediately = false;
    lastRecording = nullptr;
  }
  device->unlock();
}

void PAGXView::updateFrameScheduling(double frameStartMs) {
  double frameEndMs = emscripten_get_now();
  double frameDurationMs = frameEndMs - frameStartMs;
  updatePerformanceState(frameDurationMs);

  if (isZooming && lastZoomUpdateTimestampMs > 0.0) {
    double currentTimeoutMs = isZoomingIn ? ZoomInEndTimeoutMs : ZoomOutEndTimeoutMs;
    double timeSinceLastUpdate = frameStartMs - lastZoomUpdateTimestampMs;
    if (timeSinceLastUpdate >= currentTimeoutMs) {
      onZoomEnd();
    }
  }

  if (!isZooming && tryUpgradeTimestampMs > 0.0) {
    if (frameStartMs >= tryUpgradeTimestampMs) {
      if (!lastFrameSlow) {
        int targetCount = calculateTargetTileRefinement(lastZoom);
        currentMaxTilesRefinedPerFrame = targetCount;
        if (scene != nullptr) {
          scene->getDisplayOptions()->setMaxTilesRefinedPerFrame(targetCount);
        }
        tryUpgradeTimestampMs = 0.0;
      } else {
        tryUpgradeTimestampMs = frameStartMs + UpgradeRetryDelayMs;
      }
    }
  } else if (!isZooming) {
    updateAdaptiveTileRefinement();
  }
}

void PAGXView::draw() {
  if (!ensureWindow()) {
    return;
  }
  if (scene == nullptr || hasOutputView) {
    drawStaticFrame();
    return;
  }
  double frameStartMs = emscripten_get_now();
  advanceTimelines(frameStartMs);
  int currentCanvasWidth = 0;
  int currentCanvasHeight = 0;
  emscripten_get_canvas_element_size(canvasID.c_str(), &currentCanvasWidth, &currentCanvasHeight);
  syncSurfaceSize(currentCanvasWidth, currentCanvasHeight);
  if (tgfxSurface == nullptr) {
    return;
  }
  // Dirty gate: skip the Record()/submit pass on idle frames. advanceTimelines() above already
  // refreshed the scene's content-changed flag, so hasContentChanged() reflects the latest state
  // (a running animation or in-progress tile refinement keeps it true). presentImmediately forces a
  // render after loads/resizes/zoom/background changes; lastRecording must still be flushed when
  // present, otherwise the double-buffered frame it holds would be dropped.
  if (!presentImmediately && lastRecording == nullptr && !scene->hasContentChanged()) {
    return;
  }
  if (useCustomBackgroundColor) {
    scene->getDisplayOptions()->setBackgroundColor(customBackgroundColor);
  } else {
    scene->getDisplayOptions()->setBackgroundColor({});
  }
  auto device = window->getDevice();
  auto context = device->lockContext();
  if (context != nullptr) {
    auto recording = pagx::Record(context, scene, pagSurface, true);
    if (presentImmediately) {
      // Force the freshest frame on screen right now. Drop whatever frame is still parked in
      // lastRecording so the deferred (older) content cannot resurface one frame later.
      presentImmediately = false;
      lastRecording = nullptr;
      if (recording) {
        context->submit(std::move(recording));
      }
    } else {
      // Double buffer: park this frame's recording and submit the one deferred from the previous
      // frame, giving the GPU an extra frame to finish. When the scene content is unchanged,
      // Record() returns null; swapping that null into lastRecording lets the dirty gate resume
      // skipping idle frames once the last deferred frame has been flushed out.
      std::swap(lastRecording, recording);
      if (recording) {
        context->submit(std::move(recording));
      }
    }
    device->unlock();
  }
  updateFrameScheduling(frameStartMs);
}

void PAGXView::onZoomEnd() {
  if (!isZooming) {
    return;
  }
  isZooming = false;
  currentMaxTilesRefinedPerFrame = 1;
  if (scene != nullptr) {
    scene->getDisplayOptions()->setMaxTilesRefinedPerFrame(currentMaxTilesRefinedPerFrame);
  }
  tryUpgradeTimestampMs = emscripten_get_now() + InitialUpgradeDelayMs;
}

void PAGXView::updatePerformanceState(double frameDurationMs) {
  double now = emscripten_get_now();
  if (frameDurationMs > SlowFrameThresholdMs) {
    if (!lastFrameSlow) {
      frameHistory.clear();
      frameHistoryTotalTime = 0.0;
    }
    lastFrameSlow = true;
  }
  frameHistory.push_back({now, frameDurationMs});
  frameHistoryTotalTime += frameDurationMs;
  double windowStart = now - RecoveryWindowMs;
  while (!frameHistory.empty() && frameHistory.front().timestampMs < windowStart) {
    frameHistoryTotalTime -= frameHistory.front().durationMs;
    frameHistory.pop_front();
  }
  if (lastFrameSlow && !frameHistory.empty()) {
    double avgTime = frameHistoryTotalTime / static_cast<double>(frameHistory.size());
    size_t minFrames = isZooming ? MinRecoveryFramesZoomEnd : MinRecoveryFramesStatic;
    if (avgTime <= SlowFrameThresholdMs && frameHistory.size() >= minFrames) {
      lastFrameSlow = false;
    }
  }
}

int PAGXView::calculateTargetTileRefinement(float zoom) const {
  if (isZooming) {
    return 0;
  }
  if (lastFrameSlow) {
    return 1;
  }
  if (zoom < 1.0f) {
    int count = static_cast<int>(zoom / 0.33f) + 1;
    return std::clamp(count, 1, 3);
  }
  return 3;
}

void PAGXView::updateAdaptiveTileRefinement() {
  int targetCount = calculateTargetTileRefinement(lastZoom);
  if (targetCount != currentMaxTilesRefinedPerFrame) {
    currentMaxTilesRefinedPerFrame = targetCount;
    if (scene != nullptr) {
      scene->getDisplayOptions()->setMaxTilesRefinedPerFrame(targetCount);
    }
  }
}

void PAGXView::play() {
  playbackClock.play();
}

void PAGXView::pause() {
  playbackClock.pause();
}

bool PAGXView::isPlaying() const {
  return playbackClock.isPlaying();
}

int64_t PAGXView::currentTimeMicros() const {
  return playbackClock.currentTimeMicros();
}

int64_t PAGXView::durationMicros() const {
  return playbackClock.durationMicros();
}

float PAGXView::frameRate() const {
  return playbackClock.frameRate();
}

bool PAGXView::hasTimeline() const {
  return playbackClock.hasTimeline();
}

// Known limitation: seek only repositions the default (top-level) animation. Nested
// auto-playing compositions are delta-driven and have no absolute-time entry point, so their frame
// lags behind the main timeline after a scrub. A future fix needs per-scene seek support.
void PAGXView::setCurrentTimeMicros(int64_t micros) {
  if (playbackClock.setCurrentTimeMicros(micros)) {
    lastAnimationTimeMs = -1.0;
    presentImmediately = true;
  }
}

void PAGXView::setLoop(bool loop) {
  playbackClock.setLoop(loop);
}

bool PAGXView::isLoop() const {
  return playbackClock.isLoop();
}

}  // namespace pagx
