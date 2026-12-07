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
#include "../JNIHelper.h"
#include "PAGXJNI.h"
#include "PAGXRuntime.h"
#include "WindowDrawable.h"
#include "base/utils/Log.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGDisplayOptions.h"

namespace pagx {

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

}  // namespace

}  // namespace pagx

extern "C" {

PAG_API jlong JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeCreate(JNIEnv*, jclass,
                                                                         jlong sceneContext) {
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

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeAttachSurface(
    JNIEnv* env, jclass, jlong nativeContext, jobject androidSurface, jint width, jint height) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr || handle->scene == nullptr || androidSurface == nullptr) {
    return;
  }
  if (width <= 0 || height <= 0) {
    return;
  }
  auto nativeWindow = ANativeWindow_fromSurface(env, androidSurface);
  if (nativeWindow == nullptr) {
    return;
  }
  auto device = pagx::PAGXRuntime::Get().acquireDevice();
  if (device == nullptr) {
    ANativeWindow_release(nativeWindow);
    LOGE("PAGXRenderTarget: failed to create the shared EGL device.");
    return;
  }
  auto drawable = pagx::WindowDrawable::MakeFrom(nativeWindow, device);
  ANativeWindow_release(nativeWindow);
  if (drawable == nullptr) {
    pagx::PAGXRuntime::Get().releaseDevice();
    LOGE("PAGXRenderTarget: failed to create the window drawable.");
    return;
  }
  drawable->updateSize();
  auto surface = pagx::PAGSurface::MakeFrom(drawable);
  if (surface == nullptr) {
    pagx::PAGXRuntime::Get().releaseDevice();
    LOGE("PAGXRenderTarget: failed to create the window surface.");
    return;
  }
  handle->surface = surface;
  handle->drawable = drawable;
  handle->needsDraw = true;
  handle->firstFrameDelivered = false;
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
  auto options = handle->scene->getDisplayOptions();
  if (options == nullptr) {
    return;
  }
  options->setZoomScale(zoom);
  options->setContentOffset(offsetX, offsetY);
  options->setRenderMode(pagx::ToRenderMode(renderMode));
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeSetPlaying(JNIEnv*, jclass,
                                                                            jlong nativeContext,
                                                                            jboolean playing) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr) {
    return;
  }
  handle->playing = playing == JNI_TRUE;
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

PAG_API jobject JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeGlobalLayoutBounds(
    JNIEnv* env, jclass, jlong nativeContext, jlong layerContext) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  auto layerHandle = reinterpret_cast<pagx::PAGXRoleLayerHandle*>(layerContext);
  if (handle == nullptr || handle->scene == nullptr || layerHandle == nullptr ||
      layerHandle->layer == nullptr) {
    return nullptr;
  }
  auto rect = handle->scene->getGlobalLayoutBounds(layerHandle->layer);
  return pag::MakeRectFObject(env, rect.x, rect.y, rect.width, rect.height);
}

PAG_API jobject JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeHitTestHotspot(
    JNIEnv* env, jclass, jlong nativeContext, jfloat x, jfloat y) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr || handle->scene == nullptr) {
    return nullptr;
  }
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
  auto surface = pagx::PAGSurface::MakeOffscreen(width, height);
  if (surface == nullptr) {
    return nullptr;
  }
  if (!handle->scene->draw(surface)) {
    return nullptr;
  }
  auto bitmap = pagx::MakeBitmapObject(env, width, height);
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

PAG_API jint JNICALL Java_org_libpag_pagx_PAGXRenderTarget_nativeOnFrame(JNIEnv*, jclass,
                                                                         jlong nativeContext,
                                                                         jlong deltaMicroseconds) {
  auto handle = reinterpret_cast<pagx::PAGXRenderTargetHandle*>(nativeContext);
  if (handle == nullptr || handle->scene == nullptr) {
    return 0;
  }
  // Without a window surface the target is not visible: it neither advances nor asks for more
  // frames, so a timeline resumes from where it stopped once the window comes back.
  if (handle->surface == nullptr) {
    return 0;
  }
  if (handle->playing) {
    // PAGScene::advanceAndApply() only drives the animations that play automatically inside
    // compositions; the top-level default timeline has to be advanced by its host. It runs first
    // because the scene derives its time-locked mounts from the default timeline's clock.
    auto timeline = handle->scene->getDefaultTimeline();
    if (timeline != nullptr) {
      auto scaled = static_cast<int64_t>(static_cast<double>(deltaMicroseconds) *
                                         handle->scene->timeStretchRate());
      timeline->advanceAndApply(scaled);
    }
    handle->scene->advanceAndApply(deltaMicroseconds);
  }
  int result = 0;
  auto windowDrawable = std::static_pointer_cast<pagx::WindowDrawable>(handle->drawable);
  auto needsRedraw = windowDrawable != nullptr && windowDrawable->consumeRedraw();
  if (handle->needsDraw || needsRedraw || handle->scene->hasContentChanged()) {
    if (handle->scene->draw(handle->surface)) {
      handle->needsDraw = false;
      handle->drawCount++;
      if (!handle->firstFrameDelivered) {
        handle->firstFrameDelivered = true;
        result |= 1;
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
  if (handle->playing) {
    result |= 2;
  }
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
