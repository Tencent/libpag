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

#include "../JNIHelper.h"
#include "../JStringUtil.h"
#include "base/utils/Log.h"
#include "pagx/PAGFont.h"
#include "pagx/SystemFonts.h"

extern "C" {

PAG_API jboolean JNICALL Java_org_libpag_pagx_PAGXFonts_nativeRegisterPath(
    JNIEnv* env, jclass, jstring path, jint ttcIndex, jstring family, jstring style) {
  if (path == nullptr || family == nullptr || style == nullptr) {
    return JNI_FALSE;
  }
  auto result = pagx::PAGFont::RegisterFont(pag::SafeConvertToStdString(env, path), ttcIndex,
                                            pag::SafeConvertToStdString(env, family),
                                            pag::SafeConvertToStdString(env, style));
  return result ? JNI_TRUE : JNI_FALSE;
}

PAG_API jboolean JNICALL Java_org_libpag_pagx_PAGXFonts_nativeRegisterBytes(
    JNIEnv* env, jclass, jbyteArray data, jint ttcIndex, jstring family, jstring style) {
  if (data == nullptr || family == nullptr || style == nullptr) {
    return JNI_FALSE;
  }
  auto length = env->GetArrayLength(data);
  if (length <= 0) {
    return JNI_FALSE;
  }
  auto bytes = env->GetByteArrayElements(data, nullptr);
  if (env->ExceptionCheck() || bytes == nullptr) {
    env->ExceptionClear();
    return JNI_FALSE;
  }
  auto result = pagx::PAGFont::RegisterFont(bytes, static_cast<size_t>(length), ttcIndex,
                                            pag::SafeConvertToStdString(env, family),
                                            pag::SafeConvertToStdString(env, style));
  env->ReleaseByteArrayElements(data, bytes, JNI_ABORT);
  return result ? JNI_TRUE : JNI_FALSE;
}

PAG_API jboolean JNICALL Java_org_libpag_pagx_PAGXFonts_nativeRegisterAsset(
    JNIEnv* env, jclass, jobject manager, jstring path, jint ttcIndex, jstring family,
    jstring style) {
  if (manager == nullptr || path == nullptr || family == nullptr || style == nullptr) {
    return JNI_FALSE;
  }
  auto bytes = pag::ReadBytesFromAssets(env, manager, path);
  if (bytes == nullptr) {
    return JNI_FALSE;
  }
  auto result = pagx::PAGFont::RegisterFont(bytes->data(), bytes->length(), ttcIndex,
                                            pag::SafeConvertToStdString(env, family),
                                            pag::SafeConvertToStdString(env, style));
  return result ? JNI_TRUE : JNI_FALSE;
}

PAG_API jboolean JNICALL Java_org_libpag_pagx_PAGXFonts_nativeRegisterSystem(JNIEnv* env, jclass,
                                                                             jstring family,
                                                                             jstring style) {
  if (family == nullptr || style == nullptr) {
    return JNI_FALSE;
  }
  auto familyName = pag::SafeConvertToStdString(env, family);
  auto styleName = pag::SafeConvertToStdString(env, style);
  auto location = pagx::SystemFonts::FindFont(familyName, styleName);
  if (location.path.empty()) {
    LOGE("PAGXFonts.registerSystem() No system font matches %s %s.", familyName.c_str(),
         styleName.c_str());
    return JNI_FALSE;
  }
  auto result =
      pagx::PAGFont::RegisterFont(location.path, location.ttcIndex, familyName, styleName);
  return result ? JNI_TRUE : JNI_FALSE;
}

}  // extern "C"
