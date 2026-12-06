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
#import "PAGXRoleLayer.h"
#import "PAGXTypes.h"

NS_ASSUME_NONNULL_BEGIN

@class PAGXViewModel;

/**
 * A loaded PAGX document ready for rendering. A scene owns the runtime state of the document:
 * ViewModel values, animations, and the layers with interaction roles. Loading happens on the
 * calling thread; after that, all scene access is serialized on the PAGX render queue.
 */
PAG_API @interface PAGXScene : NSObject

/**
 * Loads a document from memory. The content may be a PAG v4 binary or PAGX XML.
 * @return nil if the bytes cannot be parsed.
 */
+ (nullable instancetype)sceneWithData:(NSData*)data NS_SWIFT_NAME(init(data:));

/**
 * Loads a document from a file. The content is detected from the file contents.
 * @return nil if the file cannot be read or parsed.
 */
+ (nullable instancetype)sceneWithPath:(NSString*)path NS_SWIFT_NAME(init(path:));

/**
 * Loads a document from a bundle resource.
 * @return nil if the resource cannot be found or parsed.
 */
+ (nullable instancetype)sceneNamed:(NSString*)name
                       subdirectory:(nullable NSString*)subdirectory
                           inBundle:(nullable NSBundle*)bundle
    NS_SWIFT_NAME(init(named:subdirectory:bundle:));

/**
 * The document canvas width.
 */
@property(nonatomic, readonly) CGFloat width;

/**
 * The document canvas height.
 */
@property(nonatomic, readonly) CGFloat height;

/**
 * The root ViewModel of the scene, or nil if the document declares none.
 */
@property(nonatomic, readonly, nullable) PAGXViewModel* viewModel;

/**
 * Returns the layers with the given role in drawing order (bottom-most first). The result
 * reflects the document at the time of the call.
 */
- (NSArray<PAGXRoleLayer*>*)layersWithRole:(PAGXLayerRole)role NS_SWIFT_NAME(layers(role:));

/**
 * Releases the native scene early. Render targets that still reference the scene keep it alive;
 * calls made after release return empty results.
 */
- (void)releaseScene;

@end

NS_ASSUME_NONNULL_END
