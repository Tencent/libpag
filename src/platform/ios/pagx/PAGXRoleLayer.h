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

#pragma once

#import <Foundation/Foundation.h>
#import "PAGXTypes.h"

NS_ASSUME_NONNULL_BEGIN

/**
 * A handle to a layer that declares an interaction role in a PAGX document.
 */
PAG_API @interface PAGXRoleLayer : NSObject

/**
 * The layer id declared in the document.
 */
@property(nonatomic, readonly, copy) NSString* layerId;

/**
 * The interaction role of the layer.
 */
@property(nonatomic, readonly) PAGXLayerRole role;

@end

NS_ASSUME_NONNULL_END
