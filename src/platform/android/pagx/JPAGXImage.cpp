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
#include "../JNIHelper.h"
#include "../JStringUtil.h"
#include "PAGXJNI.h"
#include "pagx/tgfx.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/Image.h"
#include "tgfx/platform/android/AndroidBitmap.h"

namespace pagx {

namespace {

jlong MakeImageHandle(std::shared_ptr<PAGImage> image) {
  if (image == nullptr) {
    return 0;
  }
  auto handle = new PAGXImageHandle();
  handle->image = std::move(image);
  return reinterpret_cast<jlong>(handle);
}

std::shared_ptr<tgfx::Image> CopyBitmap(JNIEnv* env, jobject bitmap) {
  auto info = tgfx::AndroidBitmap::GetInfo(env, bitmap);
  if (info.isEmpty()) {
    return nullptr;
  }
  void* pixels = nullptr;
  if (AndroidBitmap_lockPixels(env, bitmap, &pixels) != 0 || pixels == nullptr) {
    return nullptr;
  }
  auto data = tgfx::Data::MakeWithCopy(pixels, info.byteSize());
  AndroidBitmap_unlockPixels(env, bitmap);
  return tgfx::Image::MakeFrom(info, data);
}

}  // namespace

}  // namespace pagx

extern "C" {

PAG_API jlong JNICALL Java_org_libpag_pagx_PAGXImage_nativeFromBitmap(JNIEnv* env, jclass,
                                                                      jobject bitmap) {
  auto image = pagx::CopyBitmap(env, bitmap);
  if (image == nullptr) {
    return 0;
  }
  return pagx::MakeImageHandle(pagx::MakeFrom(image));
}

PAG_API jlong JNICALL Java_org_libpag_pagx_PAGXImage_nativeFromBytes(JNIEnv* env, jclass,
                                                                     jbyteArray data) {
  if (data == nullptr) {
    return 0;
  }
  auto length = env->GetArrayLength(data);
  if (length <= 0) {
    return 0;
  }
  auto bytes = env->GetByteArrayElements(data, nullptr);
  if (env->ExceptionCheck() || bytes == nullptr) {
    env->ExceptionClear();
    return 0;
  }
  auto image =
      pagx::PAGImage::MakeFromData(pagx::Data::MakeWithCopy(bytes, static_cast<size_t>(length)));
  env->ReleaseByteArrayElements(data, bytes, JNI_ABORT);
  return pagx::MakeImageHandle(image);
}

PAG_API jlong JNICALL Java_org_libpag_pagx_PAGXImage_nativeFromFile(JNIEnv* env, jclass,
                                                                    jstring path) {
  if (path == nullptr) {
    return 0;
  }
  return pagx::MakeImageHandle(
      pagx::PAGImage::MakeFromPath(pag::SafeConvertToStdString(env, path)));
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXImage_nativeRelease(JNIEnv*, jclass,
                                                                  jlong nativeContext) {
  delete reinterpret_cast<pagx::PAGXImageHandle*>(nativeContext);
}

}  // extern "C"
