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

#include <android/bitmap.h>
#include <android/native_window_jni.h>
#include <atomic>
#include <chrono>
#include <thread>
#include "../JNIHelper.h"
#include "PAGXJNI.h"
#include "PAGXRuntime.h"
#include "WindowDrawable.h"
#include "base/utils/Log.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGDisplayOptions.h"
#include "pagx/runtime/OffscreenDrawable.h"
#include "rendering/gpu/Devices.h"
#include "tgfx/gpu/Context.h"
#include "tgfx/gpu/GPU.h"
#include "tgfx/gpu/opengl/egl/EGLDevice.h"

namespace {
std::atomic<bool> testForceTargetCreationFailure{false};
std::atomic<int64_t> testFirstFrameDelayMs{0};
// The longest step the clock of the default timeline takes on its first advance, so that a slow
// first draw never skips the opening frames of the timeline.
constexpr int64_t FIRST_ADVANCE_LIMIT_US = 16667;
}  // namespace

namespace pagx {

double TimelineProgress(const pagx::PAGXRenderTargetHandle* handle) {
  if (handle == nullptr || handle->scene == nullptr) {
    return 0;
  }
  auto timeline = handle->scene->getDefaultTimeline();
  if (timeline == nullptr || timeline->type() != pagx::TimelineType::Animation) {
    return 0;
  }
  auto animation = std::static_pointer_cast<pagx::PAGAnimation>(timeline);
  auto duration = animation->duration();
  if (duration <= 0) {
    return 0;
  }
  return static_cast<double>(animation->currentTime()) / static_cast<double>(duration);
}

namespace {

jobject MakeBitmapObject(JNIEnv* env, int width, int height) {
  static pag::Global<jclass> BitmapClass = env->FindClass("android/graphics/Bitmap");
  static pag::Global<jclass> ConfigClass = env->FindClass("android/graphics/Bitmap$Config");
  if (BitmapClass.get() == nullptr || ConfigClass.get() == nullptr) {
    env->ExceptionClear();
    return nullptr;
  }
  static auto CreateBitmap =
      env->GetStaticMethodID(BitmapClass.get(), "createBitmap",
                             "(IILandroid/graphics/Bitmap$Config;)Landroid/graphics/Bitmap;");
  static auto Argb8888 =
      env->GetStaticFieldID(ConfigClass.get(), "ARGB_8888", "Landroid/graphics/Bitmap$Config;");
  auto config = env->GetStaticObjectField(ConfigClass.get(), Argb8888);
  auto bitmap = env->CallStaticObjectMethod(BitmapClass.get(), CreateBitmap, width, height, config);
  env->DeleteLocalRef(config);
  return bitmap;
}

PAGRenderMode ToRenderMode(int renderMode) {
  switch (renderMode) {
    case 0:
      return PAGRenderMode::Direct;
    case 2:
      return PAGRenderMode::Tiled;
    default:
      return PAGRenderMode::Partial;
  }
}

/**
 * Creates the window drawable and the window surface of the target from the given Android surface.
 * Returns false after releasing everything it acquired when any step fails.
 */
bool AttachWindowSurface(JNIEnv* env, pagx::PAGXRenderTargetHandle* handle,
                         jobject androidSurface) {
  if (handle->drawable != nullptr) {
    // A window surface that is still attached would leak its reference to the shared device.
    handle->surface = nullptr;
    handle->drawable = nullptr;
    pagx::PAGXRuntime::Get().releaseDevice();
  }
  auto nativeWindow = ANativeWindow_fromSurface(env, androidSurface);
  if (nativeWindow == nullptr) {
    return false;
  }
  auto device = pagx::PAGXRuntime::Get().acquireDevice();
  if (device == nullptr) {
    ANativeWindow_release(nativeWindow);
    LOGE("PAGXRenderTarget: failed to create the shared EGL device.");
    return false;
  }
  auto drawable = pagx::WindowDrawable::MakeFrom(nativeWindow, device);
  ANativeWindow_release(nativeWindow);
  if (drawable == nullptr) {
    pagx::PAGXRuntime::Get().releaseDevice();
    LOGE("PAGXRenderTarget: failed to create the window drawable.");
    return false;
  }
  drawable->updateSize();
  auto surface = pagx::PAGSurface::MakeFrom(drawable);
  if (surface == nullptr) {
    pagx::PAGXRuntime::Get().releaseDevice();
    LOGE("PAGXRenderTarget: failed to create the window surface.");
    return false;
  }
  handle->surface = surface;
  handle->drawable = drawable;
  handle->needsDraw = true;
  handle->drawPending = true;
  return true;
}

/**
 * Writes the display state of the target into the scene. Several targets may draw the same scene
 * into different windows, so every draw and every query applies its own state first instead of
 * relying on whatever another target left behind.
 */
void ApplyDisplay(pagx::PAGXRenderTargetHandle* handle) {
  if (handle == nullptr || handle->scene == nullptr || !handle->hasDisplay) {
    return;
  }
  auto options = handle->scene->getDisplayOptions();
  if (options == nullptr) {
    return;
  }
  options->setZoomScale(handle->zoom);
  options->setContentOffset(handle->offsetX, handle->offsetY);
  options->setRenderMode(pagx::ToRenderMode(handle->renderMode));
}

/**
 * Renders the scene into an offscreen surface of the given size and returns the pixels as an
 * android.graphics.Bitmap, or nullptr when rendering fails. The offscreen surface is kept on the
 * target, because building one per snapshot creates a new GPU device and context each time, which
 * leaves the caches of the scene pointing at a context that no longer exists.
 */
jobject SnapshotScene(JNIEnv* env, PAGXRenderTargetHandle* handle, int width, int height) {
  auto scene = handle->scene;
  if (handle->snapshotDevice == nullptr) {
    handle->snapshotDevice = pag::Devices::MakeDefault();
  }
  auto surface =
      PAGSurface::MakeFrom(OffscreenDrawable::Make(handle->snapshotDevice, width, height));
  if (surface == nullptr) {
    return nullptr;
  }
  if (!scene->draw(surface)) {
    return nullptr;
  }
  auto bitmap = MakeBitmapObject(env, width, height);
  if (bitmap == nullptr) {
    return nullptr;
  }
  void* pixels = nullptr;
  if (AndroidBitmap_lockPixels(env, bitmap, &pixels) != 0 || pixels == nullptr) {
    return nullptr;
  }
  auto rowBytes = static_cast<size_t>(width) * 4;
  auto success = surface->readPixels(pixels, rowBytes);
  AndroidBitmap_unlockPixels(env, bitmap);
  if (!success) {
    return nullptr;
  }
  return bitmap;
}

}  // namespace

}  // namespace pagx

extern "C" {

PAG_API jlong JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeCreate(JNIEnv*, jclass,
                                                                         jlong sceneContext) {
  if (testForceTargetCreationFailure.load()) {
    return 0;
  }
  auto sceneHandle = reinterpret_cast<pagx::PAGXSceneHandle*>(sceneContext);
  if (sceneHandle == nullptr || sceneHandle->scene == nullptr) {
    return 0;
  }
  auto handle = new pagx::PAGXRenderTargetHandle();
  handle->scene = sceneHandle->scene;
  // An asset that declares a default timeline plays on its own; a static asset never requests
  // frames. The view overrides this once the host calls play() or pause().
  handle->playing = sceneHandle->scene->getDefaultTimeline() != nullptr;
  return reinterpret_cast<jlong>(handle);
}

PAG_API jboolean JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeAttachSurface(
    JNIEnv* env, jclass, jlong nativeContext, jobject androidSurface, jint width, jint height) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr || handle->scene == nullptr || androidSurface == nullptr) {
    return JNI_FALSE;
  }
  if (width <= 0 || height <= 0) {
    return JNI_FALSE;
  }
  if (!pagx::AttachWindowSurface(env, handle, androidSurface)) {
    return JNI_FALSE;
  }
  handle->firstFrameDelivered = false;
  handle->firstAdvancePending = false;
  handle->firstFrameProgress = -1;
  handle->firstAdvanceProgress = -1;
  return JNI_TRUE;
}

PAG_API jboolean JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeReattachSurface(
    JNIEnv* env, jclass, jlong nativeContext, jobject androidSurface, jint width, jint height) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr || handle->scene == nullptr || androidSurface == nullptr) {
    return JNI_FALSE;
  }
  if (width <= 0 || height <= 0) {
    return JNI_FALSE;
  }
  // The window surface was released by a memory warning, so the first frame stays delivered and
  // the rebuilt surface does not report a second one.
  return pagx::AttachWindowSurface(env, handle, androidSurface) ? JNI_TRUE : JNI_FALSE;
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeSetTestForceDeviceFailure(
    JNIEnv*, jclass, jboolean force) {
  pagx::PAGXRuntime::Get().setTestForceDeviceFailure(force == JNI_TRUE);
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeSetTestForceTargetCreationFailure(
    JNIEnv*, jclass, jboolean force) {
  testForceTargetCreationFailure.store(force == JNI_TRUE);
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeReleaseWindowSurface(
    JNIEnv*, jclass, jlong nativeContext) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr || handle->drawable == nullptr) {
    return;
  }
  // The scene and its values stay loaded, and the first frame stays delivered.
  handle->surface = nullptr;
  handle->drawable = nullptr;
  handle->needsDraw = true;
  pagx::PAGXRuntime::Get().releaseDevice();
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeResize(JNIEnv*, jclass,
                                                                        jlong nativeContext,
                                                                        jint width, jint height) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr || handle->drawable == nullptr || width <= 0 || height <= 0) {
    return;
  }
  auto windowDrawable = std::static_pointer_cast<pagx::WindowDrawable>(handle->drawable);
  windowDrawable->resize(width, height);
  handle->needsDraw = true;
  handle->drawPending = true;
}

PAG_API void JNICALL
Java_org_libpag_pagx_PAGXRenderTarget_nativeDetachSurface(JNIEnv*, jclass, jlong nativeContext) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr) {
    return;
  }
  if (handle->drawable == nullptr) {
    return;
  }
  handle->surface = nullptr;
  handle->drawable = nullptr;
  handle->needsDraw = true;
  handle->firstFrameDelivered = false;
  handle->firstAdvancePending = false;
  handle->firstFrameProgress = -1;
  handle->firstAdvanceProgress = -1;
  pagx::PAGXRuntime::Get().releaseDevice();
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeTrimMemory(JNIEnv*, jclass) {
  pagx::PAGXRuntime::Get().trimMemory();
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeReleaseIdleDevice(JNIEnv*,
                                                                                   jclass) {
  pagx::PAGXRuntime::Get().releaseIdleDevice();
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeSetDisplay(
    JNIEnv*, jclass, jlong nativeContext, jfloat zoom, jfloat offsetX, jfloat offsetY,
    jint renderMode) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr || handle->scene == nullptr) {
    return;
  }
  handle->zoom = zoom;
  handle->offsetX = offsetX;
  handle->offsetY = offsetY;
  handle->renderMode = renderMode;
  handle->hasDisplay = true;
  pagx::ApplyDisplay(handle);
  handle->needsDraw = true;
  handle->drawPending = true;
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeSetAdvancesScene(
    JNIEnv*, jclass, jlong nativeContext, jboolean advances) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr) {
    return;
  }
  handle->advances = advances == JNI_TRUE;
  if (!handle->advances) {
    // Only the target that advances the scene owns its clock; the others follow the frames the
    // render thread runs for it.
    handle->playing = false;
  }
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeSetPlaying(JNIEnv*, jclass,
                                                                            jlong nativeContext,
                                                                            jboolean playing) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr) {
    return;
  }
  handle->playing = playing == JNI_TRUE;
  if (handle->playing && handle->playback.ended()) {
    // Playing a timeline that already reached its end starts it over from the first frame.
    handle->playback.restart(handle->scene);
    handle->needsDraw = true;
  }
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeSetRepeatCount(JNIEnv*, jclass,
                                                                                jlong nativeContext,
                                                                                jint repeatCount) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr) {
    return;
  }
  handle->playback.setRepeatCount(repeatCount);
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeSetProgress(JNIEnv*, jclass,
                                                                             jlong nativeContext,
                                                                             jdouble progress) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr || handle->scene == nullptr) {
    return;
  }
  auto timeline = handle->scene->getDefaultTimeline();
  if (timeline == nullptr || timeline->type() != pagx::TimelineType::Animation) {
    return;
  }
  auto animation = std::static_pointer_cast<pagx::PAGAnimation>(timeline);
  double clamped = progress < 0 ? 0 : (progress > 1 ? 1 : progress);
  animation->setCurrentTime(
      static_cast<int64_t>(static_cast<double>(animation->duration()) * clamped));
  animation->apply();
}

PAG_API jdouble JNICALL
Java_org_libpag_pagx_PAGXRenderTarget_nativeGetProgress(JNIEnv*, jclass, jlong nativeContext) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr) {
    return 0;
  }
  return pagx::TimelineProgress(handle);
}

PAG_API jdouble JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeGetFirstFrameProgress(
    JNIEnv*, jclass, jlong nativeContext) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr) {
    return -1;
  }
  return handle->firstFrameProgress;
}

PAG_API jdouble JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeGetFirstAdvanceProgress(
    JNIEnv*, jclass, jlong nativeContext) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr) {
    return -1;
  }
  return handle->firstAdvanceProgress;
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeSetTestFirstFrameDelay(
    JNIEnv*, jclass, jlong milliseconds) {
  testFirstFrameDelayMs.store(milliseconds > 0 ? milliseconds : 0);
}

PAG_API jboolean JNICALL
Java_org_libpag_pagx_PAGXRenderTarget_nativeIsPlaying(JNIEnv*, jclass, jlong nativeContext) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  return handle != nullptr && handle->playing ? JNI_TRUE : JNI_FALSE;
}

PAG_API jint JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeMaxTextureSize(JNIEnv*, jclass) {
  auto device = pagx::PAGXRuntime::Get().currentDevice();
  if (device == nullptr) {
    return 0;
  }
  auto context = device->lockContext();
  if (context == nullptr) {
    return 0;
  }
  auto limits = context->gpu()->limits();
  int size = limits != nullptr ? limits->maxTextureDimension2D : 0;
  device->unlock();
  return size;
}

PAG_API jobject JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeGlobalLayoutBounds(
    JNIEnv* env, jclass, jlong nativeContext, jlong layerContext) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  auto layerHandle = reinterpret_cast<pagx::PAGXRoleLayerHandle*>(layerContext);
  if (handle == nullptr || handle->scene == nullptr || layerHandle == nullptr ||
      layerHandle->layer == nullptr) {
    return nullptr;
  }
  pagx::ApplyDisplay(handle);
  auto rect = handle->scene->getGlobalLayoutBounds(layerHandle->layer);
  return pag::MakeRectFObject(env, rect.x, rect.y, rect.width, rect.height);
}

PAG_API jobject JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeGlobalLayoutBoundsWithDisplay(
    JNIEnv* env, jclass, jlong nativeContext, jlong layerContext, jfloat zoom, jfloat offsetX,
    jfloat offsetY) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  auto layerHandle = reinterpret_cast<pagx::PAGXRoleLayerHandle*>(layerContext);
  if (handle == nullptr || handle->scene == nullptr || layerHandle == nullptr ||
      layerHandle->layer == nullptr) {
    return nullptr;
  }
  auto options = handle->scene->getDisplayOptions();
  if (options == nullptr) {
    return nullptr;
  }
  auto previousZoom = options->getZoomScale();
  auto previousOffset = options->getContentOffset();
  auto previousMode = options->getRenderMode();
  options->setZoomScale(zoom);
  options->setContentOffset(offsetX, offsetY);
  auto rect = handle->scene->getGlobalLayoutBounds(layerHandle->layer);
  options->setZoomScale(previousZoom);
  options->setContentOffset(previousOffset.x, previousOffset.y);
  options->setRenderMode(previousMode);
  return pag::MakeRectFObject(env, rect.x, rect.y, rect.width, rect.height);
}

PAG_API jobject JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeHitTestHotspot(
    JNIEnv* env, jclass, jlong nativeContext, jfloat x, jfloat y) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr || handle->scene == nullptr) {
    return nullptr;
  }
  pagx::ApplyDisplay(handle);
  auto layer = handle->scene->hitTestHotspot(x, y);
  return pagx::MakePAGXRoleLayerObject(env, layer);
}

PAG_API jboolean JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeIsLayerVisible(
    JNIEnv*, jclass, jlong nativeContext, jlong layerContext) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  auto layerHandle = reinterpret_cast<pagx::PAGXRoleLayerHandle*>(layerContext);
  if (handle == nullptr || handle->scene == nullptr || layerHandle == nullptr ||
      layerHandle->layer == nullptr) {
    return JNI_FALSE;
  }
  return handle->scene->isLayerVisible(layerHandle->layer) ? JNI_TRUE : JNI_FALSE;
}

PAG_API jobject JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeSnapshot(JNIEnv* env, jclass,
                                                                             jlong nativeContext,
                                                                             jint width,
                                                                             jint height) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr || handle->scene == nullptr || width <= 0 || height <= 0) {
    return nullptr;
  }
  pagx::ApplyDisplay(handle);
  return pagx::SnapshotScene(env, handle, width, height);
}

PAG_API jobject JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeSnapshotWithDisplay(
    JNIEnv* env, jclass, jlong nativeContext, jint width, jint height, jfloat zoom, jfloat offsetX,
    jfloat offsetY) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr || handle->scene == nullptr || width <= 0 || height <= 0) {
    return nullptr;
  }
  auto options = handle->scene->getDisplayOptions();
  if (options == nullptr) {
    return nullptr;
  }
  auto previousZoom = options->getZoomScale();
  auto previousOffset = options->getContentOffset();
  auto previousMode = options->getRenderMode();
  options->setZoomScale(zoom);
  options->setContentOffset(offsetX, offsetY);
  auto bitmap = pagx::SnapshotScene(env, handle, width, height);
  options->setZoomScale(previousZoom);
  options->setContentOffset(previousOffset.x, previousOffset.y);
  options->setRenderMode(previousMode);
  return bitmap;
}

PAG_API jint JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeBeginFrame(
    JNIEnv*, jclass, jlong nativeContext, jlong deltaMicroseconds) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr || handle->scene == nullptr) {
    return 0;
  }
  // Without a window surface the target is not visible: it neither advances nor asks for more
  // frames, so a timeline resumes from where it stopped once the window comes back.
  if (handle->surface == nullptr) {
    return 0;
  }
  int result = 0;
  // The clock of the default timeline starts at the first frame: nothing advances before that
  // frame has been drawn, and its first step is capped at one frame interval so that a slow
  // first draw does not skip the opening of the animation.
  if (handle->advances && handle->playing && !handle->firstFrameDelivered) {
    // The first frame shows the start of the timeline; the clock starts once it has been drawn.
    result |= 2;
  } else if (handle->advances && handle->playing) {
    if (handle->firstAdvancePending) {
      handle->firstAdvancePending = false;
      if (deltaMicroseconds > FIRST_ADVANCE_LIMIT_US) {
        deltaMicroseconds = FIRST_ADVANCE_LIMIT_US;
      }
    }
    // PAGScene::advanceAndApply() only drives the animations that play automatically inside
    // compositions; the top-level default timeline has to be advanced by its host. It runs first
    // because the scene derives its time-locked mounts from the default timeline's clock.
    auto scaled = static_cast<int64_t>(static_cast<double>(deltaMicroseconds) *
                                       handle->scene->timeStretchRate());
    auto ended = handle->playback.advanceTimeline(handle->scene, scaled);
    handle->scene->advanceAndApply(deltaMicroseconds);
    if (handle->firstAdvanceProgress < 0) {
      handle->firstAdvanceProgress = pagx::TimelineProgress(handle);
    }
    if (ended) {
      // The timeline holds its last frame, so no further frame is needed until the host plays it
      // again.
      handle->playing = false;
      result |= 16;
    } else {
      result |= 2;
    }
  }
  // The change flag is sampled before any target draws, so every window of the same scene sees the
  // same content change even though the first draw clears it.
  handle->frameContentChanged = handle->scene->hasContentChanged();
  return result;
}

PAG_API jint JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeDrawFrame(JNIEnv*, jclass,
                                                                           jlong nativeContext) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr || handle->scene == nullptr || handle->surface == nullptr) {
    return 0;
  }
  int result = 0;
  auto windowDrawable = std::static_pointer_cast<pagx::WindowDrawable>(handle->drawable);
  auto needsRedraw = windowDrawable != nullptr && windowDrawable->consumeRedraw();
  if (handle->needsDraw || needsRedraw || handle->frameContentChanged) {
    pagx::ApplyDisplay(handle);
    if (!handle->firstFrameDelivered) {
      auto delay = testFirstFrameDelayMs.load();
      if (delay > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(delay));
      }
    }
    if (handle->scene->draw(handle->surface)) {
      handle->needsDraw = false;
      handle->drawCount++;
      if (handle->drawPending) {
        handle->drawPending = false;
        result |= 8;
      }
      if (!handle->firstFrameDelivered) {
        handle->firstFrameDelivered = true;
        handle->firstAdvancePending = true;
        handle->firstFrameProgress = pagx::TimelineProgress(handle);
        result |= 1;
      }
      // Only the target that owns the clock samples the slot layers, so that several windows of
      // one scene report a change once.
      if (handle->advances) {
        handle->slotChanges.clear();
        if (handle->slotVisibility.collectChanges(handle->scene.get(), &handle->slotChanges)) {
          result |= 32;
        }
      }
    } else {
      handle->needsDraw = true;
      if (pagx::PAGXRuntime::Get().recoverLostDevice()) {
        // The shared device was replaced; ask for another frame so the new window surface is
        // created and drawn immediately.
        result |= 4;
      }
    }
  }
  handle->frameContentChanged = false;
  return result;
}

PAG_API jobjectArray JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeTakeSlotVisibility(
    JNIEnv* env, jclass, jlong nativeContext) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr) {
    return nullptr;
  }
  // The layer id and "1" or "0" for its visibility follow each other in the array.
  auto result = env->NewObjectArray(static_cast<jsize>(handle->slotChanges.size() * 2),
                                    env->FindClass("java/lang/String"), nullptr);
  if (result == nullptr) {
    return nullptr;
  }
  for (size_t i = 0; i < handle->slotChanges.size(); i++) {
    auto id = pag::SafeConvertToJString(env, handle->slotChanges[i].layerId);
    auto visible = pag::SafeConvertToJString(env, handle->slotChanges[i].visible ? "1" : "0");
    env->SetObjectArrayElement(result, static_cast<jsize>(i * 2), id);
    env->SetObjectArrayElement(result, static_cast<jsize>(i * 2 + 1), visible);
    env->DeleteLocalRef(id);
    env->DeleteLocalRef(visible);
  }
  handle->slotChanges.clear();
  return result;
}

PAG_API jobject JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeDeviceStats(JNIEnv* env,
                                                                                jclass) {
  auto& runtime = pagx::PAGXRuntime::Get();
  jint values[2] = {runtime.createdDeviceCount(), runtime.attachedWindowCount()};
  jintArray result = env->NewIntArray(2);
  if (result == nullptr) {
    return nullptr;
  }
  env->SetIntArrayRegion(result, 0, 2, values);
  return result;
}

PAG_API jint JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeDrawCount(JNIEnv*, jclass,
                                                                           jlong nativeContext) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  return handle != nullptr ? handle->drawCount.load() : 0;
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeSimulateContextLost(JNIEnv*,
                                                                                     jclass) {
  pagx::PAGXRuntime::Get().handleContextLost();
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeRelease(JNIEnv*, jclass,
                                                                         jlong nativeContext) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr) {
    return;
  }
  if (handle->drawable != nullptr) {
    pagx::PAGXRuntime::Get().releaseDevice();
    handle->surface = nullptr;
    handle->drawable = nullptr;
  }
  delete handle;
}

}  // extern "C"