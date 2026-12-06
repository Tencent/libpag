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
#import <UIKit/UIKit.h>
#import "PAG.h"

NS_ASSUME_NONNULL_BEGIN

/**
 * An image value assigned to an image-typed ViewModel property. The pixels are copied or decoded
 * on creation.
 */
PAG_API @interface PAGXImage : NSObject

/**
 * Creates a PAGXImage by copying the pixels of the given image.
 */
+ (nullable instancetype)imageWithUIImage:(UIImage*)image NS_SWIFT_NAME(init(uiImage:));

/**
 * Creates a PAGXImage from encoded image data (PNG, JPEG, WebP, etc.).
 */
+ (nullable instancetype)imageWithData:(NSData*)encoded NS_SWIFT_NAME(init(data:));

/**
 * Creates a PAGXImage from an image file.
 */
+ (nullable instancetype)imageWithPath:(NSString*)path NS_SWIFT_NAME(init(path:));

@end

NS_ASSUME_NONNULL_END
