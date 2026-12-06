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
 * Registers fonts for PAGX documents. Registration is process-wide and must happen before a
 * document is loaded; existing scenes are not re-laid out.
 */
PAG_API @interface PAGXFonts : NSObject

/**
 * Registers one face of a font file under an explicit key. Use this for TTC collections (system
 * CJK fonts) or when the file's own names differ from the names used in documents.
 * @return YES if the font was parsed and registered.
 */
+ (BOOL)registerPath:(NSString*)path
            ttcIndex:(NSInteger)ttcIndex
              family:(NSString*)family
               style:(NSString*)style NS_SWIFT_NAME(register(path:ttcIndex:family:style:));

/**
 * Registers one face of an in-memory font file under an explicit key. The buffer is copied.
 * @return YES if the font was parsed and registered.
 */
+ (BOOL)registerData:(NSData*)data
            ttcIndex:(NSInteger)ttcIndex
              family:(NSString*)family
               style:(NSString*)style NS_SWIFT_NAME(register(data:ttcIndex:family:style:));

/**
 * Finds the system font file that provides the given family and style and registers it.
 * @return NO if no matching system font was found.
 */
+ (BOOL)registerSystemFamily:(NSString*)family
                       style:(NSString*)style NS_SWIFT_NAME(registerSystem(family:style:));

@end

NS_ASSUME_NONNULL_END
