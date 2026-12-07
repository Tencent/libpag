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

@class PAGXImage;

/**
 * Provides typed, name-based access to the ViewModel properties of a PAGX scene. Values set here
 * are recorded immediately and applied on the render queue at the next frame; the return value of
 * a setter only reports whether the scene has a property of that name and type.
 */
PAG_API @interface PAGXViewModel : NSObject

/**
 * Sets a string property. Passing nil restores the value declared by the document.
 */
- (BOOL)setString:(nullable NSString*)value
          forName:(NSString*)name NS_SWIFT_NAME(setString(_:forName:));

/**
 * Sets a number property.
 */
- (BOOL)setNumber:(double)value forName:(NSString*)name NS_SWIFT_NAME(setNumber(_:forName:));

/**
 * Sets a boolean property.
 */
- (BOOL)setBoolean:(BOOL)value forName:(NSString*)name NS_SWIFT_NAME(setBoolean(_:forName:));

/**
 * Sets a color property from a 32-bit ARGB value.
 */
- (BOOL)setColorARGB:(uint32_t)argb forName:(NSString*)name NS_SWIFT_NAME(setColorARGB(_:forName:));

/**
 * Sets an image property. Passing nil restores the value declared by the document.
 */
- (BOOL)setImage:(nullable PAGXImage*)image
         forName:(NSString*)name NS_SWIFT_NAME(setImage(_:forName:));

/**
 * Restores the value declared by the document for any property type.
 */
- (BOOL)resetName:(NSString*)name NS_SWIFT_NAME(reset(_:));

/**
 * Fires a trigger property.
 */
- (BOOL)fireTrigger:(NSString*)name;

/**
 * Returns the current value of a string property, or nil if the property does not exist or is not
 * a string. The value is read on the render queue, so it reflects the values written before this
 * call.
 */
- (nullable NSString*)stringForName:(NSString*)name NS_SWIFT_NAME(string(forName:));

/**
 * The names of all properties in declaration order.
 */
@property(nonatomic, readonly, copy) NSArray<NSString*>* propertyNames;

/**
 * Returns the type of the named property, or 0 if the property does not exist.
 */
- (PAGXValueType)propertyTypeForName:(NSString*)name;

@end

NS_ASSUME_NONNULL_END
