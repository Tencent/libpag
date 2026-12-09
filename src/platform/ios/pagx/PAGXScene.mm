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
#include "pagx/GlobalFontRegistry.h"
#include "pagx/PAGImporter.h"
#include "pagx/PAGLayer.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGViewModel.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXImporter.h"
#include "pagx/types/LayerRole.h"

namespace {

constexpr NSUInteger ByteCacheLimit = 8 * 1024 * 1024;

NSMutableArray<NSString*>* ByteCacheOrder() {
  static NSMutableArray<NSString*>* order = nil;
  static dispatch_once_t onceToken;
  dispatch_once(&onceToken, ^{
    order = [NSMutableArray array];
  });
  return order;
}

NSMutableDictionary<NSString*, NSData*>* ByteCache() {
  static NSMutableDictionary<NSString*, NSData*>* cache = nil;
  static dispatch_once_t onceToken;
  dispatch_once(&onceToken, ^{
    cache = [NSMutableDictionary dictionary];
  });
  return cache;
}

NSInteger gAssetReads = 0;

// Keeps the bytes of bundle resources in a process-wide cache in least recently used order, so
// rebuilding a view does not read the file again. The scenes themselves are never shared.
NSData* ReadResourceData(NSURL* url) {
  NSString* key = url.path;
  if (key == nil) {
    return nil;
  }
  @synchronized(ByteCache()) {
    NSData* cached = ByteCache()[key];
    if (cached != nil) {
      [ByteCacheOrder() removeObject:key];
      [ByteCacheOrder() addObject:key];
      return cached;
    }
  }
  NSData* data = [NSData dataWithContentsOfURL:url];
  if (data == nil) {
    return nil;
  }
  @synchronized(ByteCache()) {
    gAssetReads++;
    if (data.length <= ByteCacheLimit) {
      ByteCache()[key] = data;
      [ByteCacheOrder() addObject:key];
      NSUInteger total = 0;
      for (NSString* path in ByteCacheOrder()) {
        total += ByteCache()[path].length;
      }
      while (total > ByteCacheLimit && ByteCacheOrder().count > 0) {
        NSString* eldest = ByteCacheOrder().firstObject;
        total -= ByteCache()[eldest].length;
        [ByteCache() removeObjectForKey:eldest];
        [ByteCacheOrder() removeObjectAtIndex:0];
      }
    }
  }
  return data;
}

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
  NSArray<PAGXFontRequirement*>* _missingFonts;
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
  auto data = ReadResourceData(url);
  return [self sceneWithData:data];
}

+ (NSInteger)testAssetReadCount {
  @synchronized(ByteCache()) {
    return gAssetReads;
  }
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
    NSMutableArray<PAGXFontRequirement*>* missing = [NSMutableArray array];
    for (const auto& font : _document->getRequiredFonts()) {
      if (pagx::GlobalFontRegistry::IsRegistered(font.fontFamily, font.fontStyle)) {
        continue;
      }
      [missing
          addObject:[[PAGXFontRequirement alloc]
                        initWithFamily:[NSString stringWithUTF8String:font.fontFamily.c_str()]
                                 style:[NSString stringWithUTF8String:font.fontStyle.c_str()]]];
    }
    _missingFonts = [missing copy];
  }
  return self;
}

- (NSArray<PAGXFontRequirement*>*)missingFonts {
  return _missingFonts;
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
