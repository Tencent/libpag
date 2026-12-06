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
#include "PAGXJNI.h"
#include "pagx/PAGImporter.h"
#include "pagx/PAGViewModelValueEnum.h"
#include "pagx/PAGXImporter.h"
#include "pagx/PropertyData.h"

namespace pagx {

namespace {

constexpr int JavaTypeString = 1;
constexpr int JavaTypeNumber = 2;
constexpr int JavaTypeBoolean = 3;
constexpr int JavaTypeColor = 4;
constexpr int JavaTypeImage = 5;
constexpr int JavaTypeTrigger = 6;

int ToJavaType(ViewModelPropertyType type) {
  switch (type) {
    case ViewModelPropertyType::String:
      return JavaTypeString;
    case ViewModelPropertyType::Number:
      return JavaTypeNumber;
    case ViewModelPropertyType::Boolean:
      return JavaTypeBoolean;
    case ViewModelPropertyType::Color:
      return JavaTypeColor;
    case ViewModelPropertyType::Image:
      return JavaTypeImage;
    case ViewModelPropertyType::Trigger:
      return JavaTypeTrigger;
    default:
      return 0;
  }
}

std::shared_ptr<PAGXDocument> LoadDocument(const void* bytes, size_t length) {
  auto format = PAGImporter::DetectFormat(bytes, length);
  if (format == PAGFormat::PAGv4) {
    return PAGImporter::LoadFromPAG(bytes, length);
  }
  if (format == PAGFormat::PAGX) {
    return PAGXImporter::FromXML(static_cast<const uint8_t*>(bytes), length);
  }
  return nullptr;
}

std::shared_ptr<PAGXDocument> LoadDocumentFile(const std::string& path) {
  auto format = PAGImporter::DetectFormat(path);
  if (format == PAGFormat::PAGv4) {
    return PAGImporter::LoadFromPAG(path);
  }
  if (format == PAGFormat::PAGX) {
    return PAGXImporter::FromFile(path);
  }
  return nullptr;
}

jlong MakeSceneHandle(const std::shared_ptr<PAGXDocument>& document) {
  if (document == nullptr) {
    return 0;
  }
  auto scene = PAGScene::Make(document);
  if (scene == nullptr) {
    return 0;
  }
  auto handle = new PAGXSceneHandle();
  handle->document = document;
  handle->scene = scene;
  return reinterpret_cast<jlong>(handle);
}

Color ToColor(jint argb) {
  auto value = static_cast<uint32_t>(argb);
  Color color = {};
  color.alpha = static_cast<float>((value >> 24) & 0xFF) / 255.0f;
  color.red = static_cast<float>((value >> 16) & 0xFF) / 255.0f;
  color.green = static_cast<float>((value >> 8) & 0xFF) / 255.0f;
  color.blue = static_cast<float>(value & 0xFF) / 255.0f;
  return color;
}

bool ResetProperty(const std::shared_ptr<PAGViewModel>& viewModel, const std::string& name) {
  if (viewModel == nullptr) {
    return false;
  }
  for (const auto& value : viewModel->properties()) {
    if (value->name() != name) {
      continue;
    }
    auto data = value->propertyData();
    switch (value->valueType()) {
      case ViewModelPropertyType::Number: {
        auto property = viewModel->propertyNumber(name);
        auto propertyData = std::static_pointer_cast<NumberPropertyData>(data);
        if (property != nullptr) {
          property->value(propertyData != nullptr && propertyData->defaultValue.has_value()
                              ? *propertyData->defaultValue
                              : 0.0f);
        }
        return true;
      }
      case ViewModelPropertyType::String: {
        auto property = viewModel->propertyString(name);
        auto propertyData = std::static_pointer_cast<StringPropertyData>(data);
        if (property != nullptr) {
          property->value(propertyData != nullptr && propertyData->defaultValue.has_value()
                              ? *propertyData->defaultValue
                              : std::string());
        }
        return true;
      }
      case ViewModelPropertyType::Boolean: {
        auto property = viewModel->propertyBoolean(name);
        auto propertyData = std::static_pointer_cast<BooleanPropertyData>(data);
        if (property != nullptr) {
          property->value(propertyData != nullptr && propertyData->defaultValue.has_value()
                              ? *propertyData->defaultValue
                              : false);
        }
        return true;
      }
      case ViewModelPropertyType::Color: {
        auto property = viewModel->propertyColor(name);
        auto propertyData = std::static_pointer_cast<ColorPropertyData>(data);
        if (property != nullptr) {
          property->value(propertyData != nullptr && propertyData->defaultValue.has_value()
                              ? *propertyData->defaultValue
                              : Color());
        }
        return true;
      }
      case ViewModelPropertyType::Image: {
        auto property = viewModel->propertyImage(name);
        if (property != nullptr) {
          property->resetToDefault();
        }
        return true;
      }
      case ViewModelPropertyType::Enum: {
        auto property = viewModel->propertyEnum(name);
        if (property != nullptr) {
          property->value(0);
        }
        return true;
      }
      default:
        return true;
    }
  }
  return false;
}

}  // namespace

jobject MakePAGXRoleLayerObject(JNIEnv* env, const std::shared_ptr<PAGLayer>& layer) {
  if (layer == nullptr) {
    return nullptr;
  }
  static pag::Global<jclass> RoleLayerClass = env->FindClass("org/libpag/pagx/PAGXRoleLayer");
  if (RoleLayerClass.get() == nullptr) {
    env->ExceptionClear();
    return nullptr;
  }
  static auto Constructor =
      env->GetMethodID(RoleLayerClass.get(), "<init>", "(JLjava/lang/String;I)V");
  auto handle = new PAGXRoleLayerHandle();
  handle->layer = layer;
  int role = 0;
  if (layer->role() == LayerRole::Slot) {
    role = 1;
  } else if (layer->role() == LayerRole::Hotspot) {
    role = 2;
  }
  auto id = pag::SafeConvertToJString(env, layer->id());
  auto object =
      env->NewObject(RoleLayerClass.get(), Constructor, reinterpret_cast<jlong>(handle), id, role);
  env->DeleteLocalRef(id);
  return object;
}

}  // namespace pagx

extern "C" {

PAG_API jlong JNICALL Java_org_libpag_pagx_PAGXScene_nativeLoadAsset(JNIEnv* env, jclass,
                                                                     jobject manager,
                                                                     jstring path) {
  auto bytes = pag::ReadBytesFromAssets(env, manager, path);
  if (bytes == nullptr) {
    return 0;
  }
  return pagx::MakeSceneHandle(pagx::LoadDocument(bytes->data(), bytes->length()));
}

PAG_API jlong JNICALL Java_org_libpag_pagx_PAGXScene_nativeLoadBytes(JNIEnv* env, jclass,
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
  auto handle = pagx::MakeSceneHandle(pagx::LoadDocument(bytes, static_cast<size_t>(length)));
  env->ReleaseByteArrayElements(data, bytes, JNI_ABORT);
  return handle;
}

PAG_API jlong JNICALL Java_org_libpag_pagx_PAGXScene_nativeLoadFile(JNIEnv* env, jclass,
                                                                    jstring path) {
  if (path == nullptr) {
    return 0;
  }
  return pagx::MakeSceneHandle(pagx::LoadDocumentFile(pag::SafeConvertToStdString(env, path)));
}

PAG_API jlong JNICALL Java_org_libpag_pagx_PAGXScene_nativeViewModel(JNIEnv*, jclass,
                                                                     jlong nativeContext) {
  auto handle = reinterpret_cast<pagx::PAGXSceneHandle*>(nativeContext);
  if (handle == nullptr || handle->scene == nullptr) {
    return 0;
  }
  auto viewModel = handle->scene->viewModel();
  if (viewModel == nullptr) {
    return 0;
  }
  auto viewModelHandle = new pagx::PAGXViewModelHandle();
  viewModelHandle->viewModel = viewModel;
  return reinterpret_cast<jlong>(viewModelHandle);
}

PAG_API jobjectArray JNICALL
Java_org_libpag_pagx_PAGXScene_nativePropertyNames(JNIEnv* env, jclass, jlong nativeContext) {
  auto handle = reinterpret_cast<pagx::PAGXViewModelHandle*>(nativeContext);
  if (handle == nullptr || handle->viewModel == nullptr) {
    return nullptr;
  }
  auto properties = handle->viewModel->properties();
  auto names = env->NewObjectArray(static_cast<jsize>(properties.size()),
                                   env->FindClass("java/lang/String"), nullptr);
  if (names == nullptr) {
    return nullptr;
  }
  for (size_t i = 0; i < properties.size(); i++) {
    auto name = pag::SafeConvertToJString(env, properties[i]->name());
    env->SetObjectArrayElement(names, static_cast<jsize>(i), name);
    env->DeleteLocalRef(name);
  }
  return names;
}

PAG_API jintArray JNICALL Java_org_libpag_pagx_PAGXScene_nativePropertyTypes(JNIEnv* env, jclass,
                                                                             jlong nativeContext) {
  auto handle = reinterpret_cast<pagx::PAGXViewModelHandle*>(nativeContext);
  if (handle == nullptr || handle->viewModel == nullptr) {
    return nullptr;
  }
  auto properties = handle->viewModel->properties();
  auto types = env->NewIntArray(static_cast<jsize>(properties.size()));
  if (types == nullptr) {
    return nullptr;
  }
  std::vector<jint> values(properties.size());
  for (size_t i = 0; i < properties.size(); i++) {
    values[i] = pagx::ToJavaType(properties[i]->valueType());
  }
  env->SetIntArrayRegion(types, 0, static_cast<jsize>(values.size()), values.data());
  return types;
}

PAG_API jfloat JNICALL Java_org_libpag_pagx_PAGXScene_nativeWidth(JNIEnv*, jclass,
                                                                  jlong nativeContext) {
  auto handle = reinterpret_cast<pagx::PAGXSceneHandle*>(nativeContext);
  return handle != nullptr && handle->scene != nullptr ? handle->scene->width() : 0;
}

PAG_API jfloat JNICALL Java_org_libpag_pagx_PAGXScene_nativeHeight(JNIEnv*, jclass,
                                                                   jlong nativeContext) {
  auto handle = reinterpret_cast<pagx::PAGXSceneHandle*>(nativeContext);
  return handle != nullptr && handle->scene != nullptr ? handle->scene->height() : 0;
}

PAG_API jobjectArray JNICALL Java_org_libpag_pagx_PAGXScene_nativeLayersByRole(JNIEnv* env, jclass,
                                                                               jlong nativeContext,
                                                                               jint role) {
  auto handle = reinterpret_cast<pagx::PAGXSceneHandle*>(nativeContext);
  if (handle == nullptr || handle->scene == nullptr) {
    return nullptr;
  }
  auto layerRole = role == 1 ? pagx::LayerRole::Slot : pagx::LayerRole::Hotspot;
  auto layers = handle->scene->getLayersByRole(layerRole);
  auto result = env->NewObjectArray(static_cast<jsize>(layers.size()),
                                    env->FindClass("org/libpag/pagx/PAGXRoleLayer"), nullptr);
  if (result == nullptr) {
    return nullptr;
  }
  for (size_t i = 0; i < layers.size(); i++) {
    auto object = pagx::MakePAGXRoleLayerObject(env, layers[i]);
    env->SetObjectArrayElement(result, static_cast<jsize>(i), object);
    env->DeleteLocalRef(object);
  }
  return result;
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXScene_nativeRelease(JNIEnv*, jclass,
                                                                  jlong nativeContext) {
  delete reinterpret_cast<pagx::PAGXSceneHandle*>(nativeContext);
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXViewModel_nativeRelease(JNIEnv*, jclass,
                                                                      jlong nativeContext) {
  delete reinterpret_cast<pagx::PAGXViewModelHandle*>(nativeContext);
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXViewModel_nativeSetString(JNIEnv* env, jclass,
                                                                        jlong nativeContext,
                                                                        jstring name,
                                                                        jstring value) {
  auto handle = reinterpret_cast<pagx::PAGXViewModelHandle*>(nativeContext);
  if (handle == nullptr || handle->viewModel == nullptr || name == nullptr) {
    return;
  }
  auto propertyName = pag::SafeConvertToStdString(env, name);
  if (value == nullptr) {
    pagx::ResetProperty(handle->viewModel, propertyName);
    return;
  }
  auto property = handle->viewModel->propertyString(propertyName);
  if (property != nullptr) {
    property->value(pag::SafeConvertToStdString(env, value));
  }
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXViewModel_nativeSetNumber(JNIEnv* env, jclass,
                                                                        jlong nativeContext,
                                                                        jstring name,
                                                                        jdouble value) {
  auto handle = reinterpret_cast<pagx::PAGXViewModelHandle*>(nativeContext);
  if (handle == nullptr || handle->viewModel == nullptr || name == nullptr) {
    return;
  }
  auto property = handle->viewModel->propertyNumber(pag::SafeConvertToStdString(env, name));
  if (property != nullptr) {
    property->value(static_cast<float>(value));
  }
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXViewModel_nativeSetBoolean(JNIEnv* env, jclass,
                                                                         jlong nativeContext,
                                                                         jstring name,
                                                                         jboolean value) {
  auto handle = reinterpret_cast<pagx::PAGXViewModelHandle*>(nativeContext);
  if (handle == nullptr || handle->viewModel == nullptr || name == nullptr) {
    return;
  }
  auto property = handle->viewModel->propertyBoolean(pag::SafeConvertToStdString(env, name));
  if (property != nullptr) {
    property->value(value == JNI_TRUE);
  }
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXViewModel_nativeSetColor(JNIEnv* env, jclass,
                                                                       jlong nativeContext,
                                                                       jstring name, jint argb) {
  auto handle = reinterpret_cast<pagx::PAGXViewModelHandle*>(nativeContext);
  if (handle == nullptr || handle->viewModel == nullptr || name == nullptr) {
    return;
  }
  auto property = handle->viewModel->propertyColor(pag::SafeConvertToStdString(env, name));
  if (property != nullptr) {
    property->value(pagx::ToColor(argb));
  }
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXViewModel_nativeSetImage(JNIEnv* env, jclass,
                                                                       jlong nativeContext,
                                                                       jstring name,
                                                                       jlong imageContext) {
  auto handle = reinterpret_cast<pagx::PAGXViewModelHandle*>(nativeContext);
  if (handle == nullptr || handle->viewModel == nullptr || name == nullptr) {
    return;
  }
  auto property = handle->viewModel->propertyImage(pag::SafeConvertToStdString(env, name));
  if (property == nullptr) {
    return;
  }
  if (imageContext == 0) {
    property->resetToDefault();
    return;
  }
  auto imageHandle = reinterpret_cast<pagx::PAGXImageHandle*>(imageContext);
  property->value(imageHandle != nullptr ? imageHandle->image : nullptr);
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXViewModel_nativeReset(JNIEnv* env, jclass,
                                                                    jlong nativeContext,
                                                                    jstring name) {
  auto handle = reinterpret_cast<pagx::PAGXViewModelHandle*>(nativeContext);
  if (handle == nullptr || handle->viewModel == nullptr || name == nullptr) {
    return;
  }
  pagx::ResetProperty(handle->viewModel, pag::SafeConvertToStdString(env, name));
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXViewModel_nativeFireTrigger(JNIEnv* env, jclass,
                                                                          jlong nativeContext,
                                                                          jstring name) {
  auto handle = reinterpret_cast<pagx::PAGXViewModelHandle*>(nativeContext);
  if (handle == nullptr || handle->viewModel == nullptr || name == nullptr) {
    return;
  }
  auto property = handle->viewModel->propertyTrigger(pag::SafeConvertToStdString(env, name));
  if (property != nullptr) {
    property->fire();
  }
}

PAG_API void JNICALL Java_org_libpag_pagx_PAGXRoleLayer_nativeRelease(JNIEnv*, jclass,
                                                                      jlong nativeContext) {
  delete reinterpret_cast<pagx::PAGXRoleLayerHandle*>(nativeContext);
}

}  // extern "C"
