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
//  either express or implied. see the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#import "platform/ios/pagx/PAGXScene.h"

#ifdef PAG_BUILD_PAGX

#include <vector>
#include "PAGXInternal.h"
#include "PAGXRenderTarget.h"
#include "PAGXRuntime.h"
#include "pagx/PAGImporter.h"
#include "pagx/PAGLayer.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGViewModel.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXImporter.h"
#include "pagx/types/LayerRole.h"

namespace {

void RunOnRenderQueue(dispatch_block_t block) {
  auto& runtime = pagx::PAGXRuntime::Get();
  if (runtime.isRenderQueue()) {
    block();
  } else {
    dispatch_sync(runtime.renderQueue(), block);
  }
}

pagx::LayerRole ToLayerRole(PAGXLayerRole role) {
  switch (role) {
    case PAGXLayerRoleSlot:
      return pagx::LayerRole::Slot;
    case PAGXLayerRoleHotspot:
      return pagx::LayerRole::Hotspot;
    default:
      return pagx::LayerRole::None;
  }
}

}  // namespace

@interface PAGXScene ()
- (instancetype)initWithDocument:(std::shared_ptr<pagx::PAGXDocument>)document;
@end

@implementation PAGXScene {
  std::shared_ptr<pagx::PAGXDocument> _document;
  std::shared_ptr<pagx::PAGScene> _scene;
  std::shared_ptr<pagx::PAGViewModel> _viewModel;
  PAGXViewModel* _viewModelWrapper;
  NSMutableArray<PAGXRenderTarget*>* _renderTargets;
  CGFloat _width;
  CGFloat _height;
}

+ (nullable instancetype)sceneWithData:(NSData*)data {
  if (data.length == 0) {
    return nil;
  }
  auto bytes = data.bytes;
  auto length = data.length;
  auto format = pagx::PAGImporter::DetectFormat(bytes, length);
  std::shared_ptr<pagx::PAGXDocument> document = nullptr;
  if (format == pagx::PAGFormat::PAGv4) {
    document = pagx::PAGImporter::LoadFromPAG(bytes, length);
  } else if (format == pagx::PAGFormat::PAGX) {
    document = pagx::PAGXImporter::FromXML(static_cast<const uint8_t*>(bytes), length);
  }
  if (document == nullptr) {
    return nil;
  }
  return [[PAGXScene alloc] initWithDocument:std::move(document)];
}

+ (nullable instancetype)sceneWithPath:(NSString*)path {
  if (path.length == 0) {
    return nil;
  }
  auto filePath = std::string(path.UTF8String);
  auto format = pagx::PAGImporter::DetectFormat(filePath);
  std::shared_ptr<pagx::PAGXDocument> document = nullptr;
  if (format == pagx::PAGFormat::PAGv4) {
    document = pagx::PAGImporter::LoadFromPAG(filePath);
  } else if (format == pagx::PAGFormat::PAGX) {
    document = pagx::PAGXImporter::FromFile(filePath);
  }
  if (document == nullptr) {
    return nil;
  }
  return [[PAGXScene alloc] initWithDocument:std::move(document)];
}

+ (nullable instancetype)sceneNamed:(NSString*)name
                       subdirectory:(nullable NSString*)subdirectory
                           inBundle:(nullable NSBundle*)bundle {
  if (name.length == 0) {
    return nil;
  }
  auto resolvedBundle = bundle != nil ? bundle : [NSBundle mainBundle];
  auto baseName = name;
  NSString* extension = nil;
  auto pathExtension = [name pathExtension];
  if (pathExtension.length > 0) {
    baseName = [name stringByDeletingPathExtension];
    extension = pathExtension;
  }
  auto url = [resolvedBundle URLForResource:baseName
                              withExtension:extension
                               subdirectory:subdirectory];
  if (url == nil) {
    url = [resolvedBundle URLForResource:baseName withExtension:extension];
  }
  if (url == nil) {
    return nil;
  }
  auto data = [NSData dataWithContentsOfURL:url];
  return [self sceneWithData:data];
}

- (instancetype)initWithDocument:(std::shared_ptr<pagx::PAGXDocument>)document {
  self = [super init];
  if (self != nil) {
    _document = std::move(document);
    _renderTargets = [NSMutableArray array];
    _scene = pagx::PAGScene::Make(_document);
    if (_scene == nullptr) {
      return nil;
    }
    _width = _scene->width();
    _height = _scene->height();
    _viewModel = _scene->viewModel();
    if (_viewModel != nullptr) {
      _viewModelWrapper = [[PAGXViewModel alloc] initWithViewModel:_viewModel];
      [_viewModelWrapper attachScene:self];
    }
  }
  return self;
}

- (CGFloat)width {
  return _width;
}

- (CGFloat)height {
  return _height;
}

- (nullable PAGXViewModel*)viewModel {
  return _viewModelWrapper;
}

- (NSArray<PAGXRoleLayer*>*)layersWithRole:(PAGXLayerRole)role {
  auto scene = _scene;
  if (scene == nullptr || role == 0) {
    return @[];
  }
  auto layerRole = ToLayerRole(role);
  __block NSArray<PAGXRoleLayer*>* result = @[];
  RunOnRenderQueue(^{
    auto layers = scene->getLayersByRole(layerRole);
    NSMutableArray<PAGXRoleLayer*>* wrappers = [NSMutableArray arrayWithCapacity:layers.size()];
    for (const auto& layer : layers) {
      auto wrapper = [PAGXRoleLayer layerWithPagLayer:layer role:role];
      if (wrapper != nil) {
        [wrappers addObject:wrapper];
      }
    }
    result = [wrappers copy];
  });
  return result;
}

- (void)releaseScene {
  auto release = ^{
    _scene = nullptr;
    _document = nullptr;
    _viewModel = nullptr;
  };
  RunOnRenderQueue(release);
}

- (std::shared_ptr<pagx::PAGScene>)pagScene {
  return _scene;
}

- (std::shared_ptr<pagx::PAGViewModel>)pagViewModel {
  return _viewModel;
}

- (void)addRenderTarget:(PAGXRenderTarget*)target {
  if (target == nil) {
    return;
  }
  @synchronized(self) {
    if (![_renderTargets containsObject:target]) {
      [_renderTargets addObject:target];
    }
  }
}

- (void)removeRenderTarget:(PAGXRenderTarget*)target {
  if (target == nil) {
    return;
  }
  @synchronized(self) {
    [_renderTargets removeObject:target];
  }
}

- (void)requestDraw {
  NSArray<PAGXRenderTarget*>* targets = nil;
  @synchronized(self) {
    targets = [_renderTargets copy];
  }
  for (PAGXRenderTarget* target in targets) {
    [target requestDraw];
  }
}

@end

#endif  // PAG_BUILD_PAGX
