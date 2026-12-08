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

#include <emscripten/bind.h>
#include <deque>
#include <unordered_map>
#include "PAGXPlaybackClock.h"
#include "pag/gpu.h"
#include "pagx/FontConfig.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGTimeline.h"
#include "pagx/PAGXDocument.h"
#include "pagx/types/Color.h"
#include "tgfx/core/Surface.h"
#include "tgfx/gpu/Recording.h"
#include "tgfx/gpu/opengl/webgl/WebGLWindow.h"

namespace pagx {

class PAGXView {
 public:
  explicit PAGXView(const std::string& canvasID);

  void registerFonts(const emscripten::val& fontVal, const emscripten::val& emojiFontVal);

  /**
   * Returns false if parsing or scene creation fails.
   */
  bool loadPAGX(const emscripten::val& pagxData);

  void parsePAGX(const emscripten::val& pagxData);

  std::vector<std::string> getExternalFilePaths() const;

  bool loadFileData(const std::string& filePath, const emscripten::val& fileData);

  /**
   * Returns false if no document is loaded or the scene cannot be created.
   */
  bool buildLayers();

  void updateSize();

  void updateZoomScaleAndOffset(float zoom, float offsetX, float offsetY);

  /**
   * Sets a solid background color. When set, the solid color will be used instead of the default
   * checkerboard pattern.
   * @param red Red component (0.0 - 1.0).
   * @param green Green component (0.0 - 1.0).
   * @param blue Blue component (0.0 - 1.0).
   * @param alpha Alpha component (0.0 - 1.0).
   */
  void setBackgroundColor(float red, float green, float blue, float alpha);

  /**
   * Clears the custom background color and reverts to the default checkerboard pattern.
   */
  void clearBackgroundColor();

  void draw();

  float contentWidth() const {
    return pagxWidth;
  }

  float contentHeight() const {
    return pagxHeight;
  }

  // Playback control methods
  void play();
  void pause();
  bool isPlaying() const;
  int64_t currentTimeMicros() const;
  int64_t durationMicros() const;
  float frameRate() const;
  // Returns true when the document has any animated content: a default timeline (even one without
  // a queryable duration, e.g. a state machine) or any spawned timeline on a composition in the
  // runtime tree. The playback bar uses this to stay visible in a greyed-out fallback mode rather
  // than hiding on documents whose animations are all nested.
  bool hasTimeline() const;
  void setCurrentTimeMicros(int64_t micros);
  void setLoop(bool loop);
  bool isLoop() const;

  // --- Selection (phase 1, read-only canvas<->editor queries) ---

  // Returns the hit-test result for the top-most layer under the surface point, or a null val if
  // none. The result carries the index and 1-based start line of the *reference* node — i.e. when
  // the click lands inside a <Layer composition="@X"> instance, they point at that <Layer>
  // reference rather than at the internal definition node inside <Composition id>. On-screen bounds
  // come from getNodeBounds() and the end line from getNodeSourceMap().
  emscripten::val hitTest(float surfaceX, float surfaceY);

  // One-shot export of every node's source span and incrementable channel list, for the editor
  // to map lines<->index and (phase 2) decide which attr edits can go incremental. Call after
  // buildLayers(); rebuild on full reload.
  emscripten::val getNodeSourceMap() const;

  // Returns the current-frame surface bounds {x,y,w,h} of every runtime layer instance built from
  // nodes[index] — one array entry per instance when the node is referenced by several composition
  // layers — plus textHeight (the layer's own text layout height in surface pixels, 0 without own
  // text) so the host overlay can add selection slack without imposing it on every bounds caller.
  // Returns null if index is out of range or has no runtime layer.
  emscripten::val getNodeBounds(int index);

  // --- Source-editor validation and incremental edit ---

  /**
   * Validates a PAGX XML byte buffer without modifying the view's loaded document or scene.
   *
   * The browser-side XML parser reports well-formedness. This method reports importer/schema
   * errors (unknown elements, invalid attribute values, unresolved references, etc.) as an array
   * of {message, line} objects for Monaco diagnostics.
   * @param pagxData UTF-8 encoded PAGX XML bytes.
   * @return JavaScript array of schema diagnostic objects.
   */
  emscripten::val validatePAGX(const emscripten::val& pagxData) const;

  // Sets the given channel on nodes[index] from its raw PAGX attribute string and refreshes the
  // scene in place (reusing Layer handles; layout re-run only when the channel requires it). This
  // is the fast path for a pure attribute-value edit; structural edits fall back to a full reload.
  // Returns false when the index is invalid or names a synthesized mount wrapper, the channel is
  // unknown for the node type, or the string cannot be parsed into the channel's type (caller
  // should then do a full reparse).
  bool setNodeChannel(int index, const std::string& channel, const std::string& value);

 private:
  void updateContentTransform();
  void applyDisplayTransform();
  void applySceneDisplayOptions();
  void advanceTimelines(double frameStartMs);
  bool ensureWindow();
  void resetScene();
  // Draws the static paths: a cleared canvas before any scene exists, or the default output view
  // through its intermediate surface.
  void drawStaticFrame();
  bool drawOutputView(tgfx::Context* context);
  void updateFrameScheduling(double frameStartMs);
  void syncSurfaceSize(int canvasWidth, int canvasHeight);
  void invalidateLayerInstances();
  void onZoomEnd();
  void updatePerformanceState(double frameDurationMs);
  void updateAdaptiveTileRefinement();
  int calculateTargetTileRefinement(float zoom) const;

  std::string canvasID = {};
  std::shared_ptr<tgfx::WebGLWindow> window = nullptr;
  std::shared_ptr<tgfx::Surface> tgfxSurface = nullptr;
  std::shared_ptr<tgfx::Surface> outputSurface = nullptr;
  std::shared_ptr<PAGSurface> pagSurface = nullptr;
  std::shared_ptr<PAGScene> scene = nullptr;
  // All playback state (default timeline, fallback clock, play/pause, loop) lives in the clock.
  PAGXPlaybackClock playbackClock = {};
  std::unique_ptr<tgfx::Recording> lastRecording = nullptr;
  double lastAnimationTimeMs = -1.0;
  int lastSurfaceWidth = 0;
  int lastSurfaceHeight = 0;
  bool presentImmediately = true;
  float pagxWidth = 0.0f;
  float pagxHeight = 0.0f;
  // Enabled only after PAGScene validates the paired fields. Documents without them use the full
  // document for framing and rendering.
  bool hasOutputView = false;
  float contentScale = 1.0f;
  float contentOffsetX = 0.0f;
  float contentOffsetY = 0.0f;
  float userZoom = 1.0f;
  float userOffsetX = 0.0f;
  float userOffsetY = 0.0f;
  FontConfig fontConfig = {};
  std::shared_ptr<PAGXDocument> document = nullptr;
  // Runtime layer instances grouped by their source Layer node. Rebuilt lazily by getNodeBounds()
  // instead of walking the whole runtime tree once per hover rAF; invalidated whenever the tree may
  // have been rebuilt or the document replaced. Bounds are still queried per frame, so animation
  // and zoom remain live.
  std::unordered_map<const Node*, std::vector<std::shared_ptr<PAGLayer>>> layerInstances = {};
  bool layerInstancesCached = false;
  bool useCustomBackgroundColor = false;
  Color customBackgroundColor = {};

  // Performance monitoring
  struct FrameRecord {
    double timestampMs = 0.0;
    double durationMs = 0.0;
  };
  std::deque<FrameRecord> frameHistory = {};
  double frameHistoryTotalTime = 0.0;
  bool lastFrameSlow = false;

  // Zoom state tracking
  float lastZoom = 1.0f;
  float accumulatedZoomChange = 0.0f;
  bool isZooming = false;
  bool isZoomingIn = false;
  int currentMaxTilesRefinedPerFrame = 1;
  double tryUpgradeTimestampMs = 0.0;
  double lastZoomUpdateTimestampMs = 0.0;
};

}  // namespace pagx
