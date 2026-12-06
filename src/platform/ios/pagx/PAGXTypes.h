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
#import "PAG.h"

NS_ASSUME_NONNULL_BEGIN

/**
 * The type of a PAGX ViewModel property. The values match the type constants used by the other
 * platform bindings.
 */
typedef NS_ENUM(NSInteger, PAGXValueType) {
  PAGXValueTypeString = 1,
  PAGXValueTypeNumber = 2,
  PAGXValueTypeBoolean = 3,
  PAGXValueTypeColor = 4,
  PAGXValueTypeImage = 5,
  PAGXValueTypeTrigger = 6,
};

/**
 * The interaction role of a layer, as declared in the PAGX document.
 */
typedef NS_ENUM(NSInteger, PAGXLayerRole) {
  PAGXLayerRoleSlot = 1,
  PAGXLayerRoleHotspot = 2,
};

NS_ASSUME_NONNULL_END
