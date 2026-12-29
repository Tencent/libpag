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
//  license is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <jni.h>
#include <atomic>
#include <memory>
#include <string>
#include <vector>
#include "pagx/PAGFont.h"
#include "pagx/PAGImage.h"
#include "pagx/PAGLayer.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGViewModel.h"
#include "pagx/PAGXDocument.h"
#include "pagx/runtime/Drawable.h"
#include "pagx/runtime/PlaybackController.h"
#include "pagx/runtime/SlotVisibilityTracker.h"

namespace pagx {

class Drawable;

struct PAGXSceneHandle {
  std::shared_ptr<PAGXDocument> document = nullptr;
  std::shared_ptr<PAGScene> scene = nullptr;
  // The fonts the document needs that the process-wide registry does not resolve.
  std::vector<PAGFont> missingFonts = {};
};

struct PAGXViewModelHandle {
  std::shared_ptr<PAGViewModel> viewModel = nullptr;
};

struct PAGXImageHandle {
  std::shared_ptr<PAGImage> image = nullptr;
};

struct PAGXRoleLayerHandle {
  std::shared_ptr<PAGLayer> layer = nullptr;
};

struct PAGXRenderTargetHandle {
  std::shared_ptr<PAGScene> scene = nullptr;
  std::shared_ptr<PAGSurface> surface = nullptr;
  std::shared_ptr<Drawable> drawable = nullptr;
  // The device that snapshots render on. It is kept across snapshots, because every new device
  // builds a new GPU context and the caches of the scene would then point at a context that no
  // longer exists. The surface itself is still built per snapshot, so a partial redraw never
  // reads pixels of the previous one.
  std::shared_ptr<tgfx::Device> snapshotDevice = nullptr;
  PlaybackController playback = {};
  SlotVisibilityTracker slotVisibility = {};
  // The slot layers whose visibility changed in the last frame, until the host takes them.
  std::vector<SlotVisibilityChange> slotChanges = {};
  std::atomic<int> drawCount = {0};
  float zoom = 1;
  float offsetX = 0;
  float offsetY = 0;
  int renderMode = 1;
  bool hasDisplay = false;
  bool advances = true;
  bool playing = false;
  bool needsDraw = true;
  bool drawPending = false;
  bool frameContentChanged = false;
  bool firstFrameDelivered = false;
  bool firstAdvancePending = false;
  double firstFrameProgress = -1;
  double firstAdvanceProgress = -1;
};

/**
 * Builds an org.libpag.pagx.PAGXRoleLayer wrapping the given layer. The Java object takes ownership
 * of the native handle.
 */
jobject MakePAGXRoleLayerObject(JNIEnv* env, const std::shared_ptr<PAGLayer>& layer);

}  // namespace pagx