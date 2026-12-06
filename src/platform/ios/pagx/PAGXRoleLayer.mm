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

#import "platform/ios/pagx/PAGXRoleLayer.h"

#ifdef PAG_BUILD_PAGX

#include "PAGXInternal.h"
#include "pagx/PAGLayer.h"

@interface PAGXRoleLayer ()
- (instancetype)initWithPagLayer:(std::shared_ptr<pagx::PAGLayer>)layer role:(PAGXLayerRole)role;
@end

@implementation PAGXRoleLayer {
  std::shared_ptr<pagx::PAGLayer> _layer;
  NSString* _layerId;
  PAGXLayerRole _role;
}

@synthesize layerId = _layerId;
@synthesize role = _role;

- (instancetype)initWithPagLayer:(std::shared_ptr<pagx::PAGLayer>)layer role:(PAGXLayerRole)role {
  self = [super init];
  if (self != nil) {
    _layer = std::move(layer);
    _role = role;
    _layerId = _layer != nullptr ? [NSString stringWithUTF8String:_layer->id().c_str()] : @"";
  }
  return self;
}

+ (instancetype)layerWithPagLayer:(std::shared_ptr<pagx::PAGLayer>)layer role:(PAGXLayerRole)role {
  if (layer == nullptr) {
    return nil;
  }
  return [[PAGXRoleLayer alloc] initWithPagLayer:std::move(layer) role:role];
}

- (std::shared_ptr<pagx::PAGLayer>)pagLayer {
  return _layer;
}

@end

#endif  // PAG_BUILD_PAGX
