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
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#import "platform/ios/pagx/PAGXViewModel.h"

#ifdef PAG_BUILD_PAGX

#include <string>
#include <unordered_map>
#include "PAGXInternal.h"
#include "PAGXRuntime.h"
#include "pagx/PAGViewModel.h"
#include "pagx/PAGViewModelValueBoolean.h"
#include "pagx/PAGViewModelValueColor.h"
#include "pagx/PAGViewModelValueImage.h"
#include "pagx/PAGViewModelValueNumber.h"
#include "pagx/PAGViewModelValueString.h"
#include "pagx/PAGViewModelValueTrigger.h"
#include "pagx/ViewModelUtils.h"

namespace {

constexpr int64_t QueryTimeoutMilliseconds = 50;

int ToPAGXType(pagx::ViewModelPropertyType type) {
  switch (type) {
    case pagx::ViewModelPropertyType::String:
      return PAGXValueTypeString;
    case pagx::ViewModelPropertyType::Number:
      return PAGXValueTypeNumber;
    case pagx::ViewModelPropertyType::Boolean:
      return PAGXValueTypeBoolean;
    case pagx::ViewModelPropertyType::Color:
      return PAGXValueTypeColor;
    case pagx::ViewModelPropertyType::Image:
      return PAGXValueTypeImage;
    case pagx::ViewModelPropertyType::Trigger:
      return PAGXValueTypeTrigger;
    default:
      return 0;
  }
}

BOOL RunOnRenderQueueWithTimeout(dispatch_block_t block) {
  auto& runtime = pagx::PAGXRuntime::Get();
  if (runtime.isRenderQueue()) {
    block();
    return YES;
  }
  dispatch_semaphore_t semaphore = dispatch_semaphore_create(0);
  dispatch_async(runtime.renderQueue(), ^{
    block();
    dispatch_semaphore_signal(semaphore);
  });
  auto timeout = dispatch_time(DISPATCH_TIME_NOW, QueryTimeoutMilliseconds * NSEC_PER_MSEC);
  return dispatch_semaphore_wait(semaphore, timeout) == 0;
}

}  // namespace

@interface PAGXViewModel ()
- (instancetype)initWithViewModel:(std::shared_ptr<pagx::PAGViewModel>)viewModel;
- (BOOL)hasType:(PAGXValueType)type forName:(NSString*)name;
@end

@implementation PAGXViewModel {
  std::shared_ptr<pagx::PAGViewModel> _viewModel;
  NSArray<NSString*>* _propertyNames;
  std::unordered_map<std::string, int> _types;
  __weak PAGXScene* _scene;
}

- (instancetype)initWithViewModel:(std::shared_ptr<pagx::PAGViewModel>)viewModel {
  self = [super init];
  if (self != nil) {
    _viewModel = std::move(viewModel);
    NSMutableArray<NSString*>* names = [NSMutableArray array];
    if (_viewModel != nullptr) {
      for (const auto& property : _viewModel->properties()) {
        if (property == nullptr) {
          continue;
        }
        auto name = property->name();
        [names addObject:[NSString stringWithUTF8String:name.c_str()]];
        _types[name] = ToPAGXType(property->valueType());
      }
    }
    _propertyNames = [names copy];
  }
  return self;
}

- (void)attachScene:(PAGXScene*)scene {
  _scene = scene;
}

- (NSArray<NSString*>*)propertyNames {
  return _propertyNames;
}

- (nullable NSString*)stringForName:(NSString*)name {
  if (![self hasType:PAGXValueTypeString forName:name]) {
    return nil;
  }
  auto viewModel = _viewModel;
  auto propertyName = std::string(name.UTF8String);
  __block NSString* result = nil;
  auto completed = RunOnRenderQueueWithTimeout(^{
    auto property = viewModel->propertyString(propertyName);
    if (property != nullptr) {
      result = [NSString stringWithUTF8String:property->value().c_str()];
    }
  });
  return completed ? result : nil;
}

- (PAGXValueType)propertyTypeForName:(NSString*)name {
  if (name.length == 0) {
    return static_cast<PAGXValueType>(0);
  }
  auto result = _types.find(name.UTF8String);
  return result != _types.end() ? static_cast<PAGXValueType>(result->second)
                                : static_cast<PAGXValueType>(0);
}

- (BOOL)hasType:(PAGXValueType)type forName:(NSString*)name {
  return [self propertyTypeForName:name] == type;
}

- (BOOL)setString:(nullable NSString*)value forName:(NSString*)name {
  if (![self hasType:PAGXValueTypeString forName:name]) {
    return NO;
  }
  auto viewModel = _viewModel;
  auto propertyName = std::string(name.UTF8String);
  if (value == nil) {
    dispatch_async(pagx::PAGXRuntime::Get().renderQueue(), ^{
      pagx::ResetViewModelProperty(viewModel, propertyName);
    });
    [_scene requestDraw];
    return YES;
  }
  auto data = std::string(value.UTF8String);
  dispatch_async(pagx::PAGXRuntime::Get().renderQueue(), ^{
    auto property = viewModel->propertyString(propertyName);
    if (property != nullptr) {
      property->value(data);
    }
  });
  [_scene requestDraw];
  return YES;
}

- (BOOL)setNumber:(double)value forName:(NSString*)name {
  if (![self hasType:PAGXValueTypeNumber forName:name]) {
    return NO;
  }
  auto viewModel = _viewModel;
  auto propertyName = std::string(name.UTF8String);
  auto data = static_cast<float>(value);
  dispatch_async(pagx::PAGXRuntime::Get().renderQueue(), ^{
    auto property = viewModel->propertyNumber(propertyName);
    if (property != nullptr) {
      property->value(data);
    }
  });
  [_scene requestDraw];
  return YES;
}

- (BOOL)setBoolean:(BOOL)value forName:(NSString*)name {
  if (![self hasType:PAGXValueTypeBoolean forName:name]) {
    return NO;
  }
  auto viewModel = _viewModel;
  auto propertyName = std::string(name.UTF8String);
  auto data = value == YES;
  dispatch_async(pagx::PAGXRuntime::Get().renderQueue(), ^{
    auto property = viewModel->propertyBoolean(propertyName);
    if (property != nullptr) {
      property->value(data);
    }
  });
  [_scene requestDraw];
  return YES;
}

- (BOOL)setColorARGB:(uint32_t)argb forName:(NSString*)name {
  if (![self hasType:PAGXValueTypeColor forName:name]) {
    return NO;
  }
  auto viewModel = _viewModel;
  auto propertyName = std::string(name.UTF8String);
  pagx::Color color = {};
  color.alpha = static_cast<float>((argb >> 24) & 0xFF) / 255.0f;
  color.red = static_cast<float>((argb >> 16) & 0xFF) / 255.0f;
  color.green = static_cast<float>((argb >> 8) & 0xFF) / 255.0f;
  color.blue = static_cast<float>(argb & 0xFF) / 255.0f;
  dispatch_async(pagx::PAGXRuntime::Get().renderQueue(), ^{
    auto property = viewModel->propertyColor(propertyName);
    if (property != nullptr) {
      property->value(color);
    }
  });
  [_scene requestDraw];
  return YES;
}

- (BOOL)setImage:(nullable PAGXImage*)image forName:(NSString*)name {
  if (![self hasType:PAGXValueTypeImage forName:name]) {
    return NO;
  }
  auto viewModel = _viewModel;
  auto propertyName = std::string(name.UTF8String);
  auto data = image != nil ? [image pagImage] : nullptr;
  dispatch_async(pagx::PAGXRuntime::Get().renderQueue(), ^{
    auto property = viewModel->propertyImage(propertyName);
    if (property == nullptr) {
      return;
    }
    if (data != nullptr) {
      property->value(data);
    } else {
      property->resetToDefault();
    }
  });
  [_scene requestDraw];
  return YES;
}

- (BOOL)resetName:(NSString*)name {
  if (name.length == 0 || [self propertyTypeForName:name] == 0) {
    return NO;
  }
  auto viewModel = _viewModel;
  auto propertyName = std::string(name.UTF8String);
  dispatch_async(pagx::PAGXRuntime::Get().renderQueue(), ^{
    pagx::ResetViewModelProperty(viewModel, propertyName);
  });
  [_scene requestDraw];
  return YES;
}

- (BOOL)fireTrigger:(NSString*)name {
  if (![self hasType:PAGXValueTypeTrigger forName:name]) {
    return NO;
  }
  auto viewModel = _viewModel;
  auto propertyName = std::string(name.UTF8String);
  dispatch_async(pagx::PAGXRuntime::Get().renderQueue(), ^{
    auto property = viewModel->propertyTrigger(propertyName);
    if (property != nullptr) {
      property->fire();
    }
  });
  [_scene requestDraw];
  return YES;
}

@end

#endif  // PAG_BUILD_PAGX
