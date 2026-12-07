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

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>
#import "PAG.h"
#import "PAGXRoleLayer.h"

NS_ASSUME_NONNULL_BEGIN

@class PAGXScene;

/**
 * Drives one scene on the render queue and draws it into a CAMetalLayer. Owned by a PAGXView;
 * not part of the public framework API.
 */
PAG_API @interface PAGXRenderTarget : NSObject

- (nullable instancetype)initWithScene:(PAGXScene*)scene;

/**
 * Attaches a CAMetalLayer as the window the target draws into.
 */
- (void)attachMetalLayer:(CAMetalLayer*)layer;

/**
 * Changes the size of the attached layer. The next frame is drawn at the new size; content is
 * not scaled.
 */
- (void)resize:(CGSize)size;

/**
 * Detaches the layer and blocks until the render queue has released the surface.
 */
- (void)detach;

- (void)setDisplayZoom:(float)zoom
               offsetX:(float)offsetX
               offsetY:(float)offsetY
            renderMode:(int)renderMode;

- (void)setPlaying:(BOOL)playing;

- (void)setProgress:(double)progress;

/**
 * Returns the layer's layout rectangle mapped into surface coordinates, or CGRectNull if the
 * query could not be completed.
 */
- (CGRect)globalLayoutBoundsOfLayer:(PAGXRoleLayer*)layer;

/**
 * Returns the top-most hotspot layer under the given surface point, or nil if there is none or
 * the query could not be completed.
 */
- (nullable PAGXRoleLayer*)hitTestHotspotAtPoint:(CGPoint)point;

/**
 * Returns whether the given role layer is visible: the layer and all its ancestors up to the
 * scene root are visible. Returns NO if the query could not be completed.
 */
- (BOOL)isLayerVisible:(PAGXRoleLayer*)layer;

/**
 * Renders the scene offscreen at the given size and returns the result.
 */
- (nullable UIImage*)snapshotWithSize:(CGSize)size;

- (void)setFirstFrameHandler:(nullable void (^)(void))handler;

- (void)releaseTarget;

/**
 * Returns how many frames this target has drawn into its window.
 */
@property(nonatomic, readonly) NSInteger drawCount;

/**
 * Returns the number of shared devices created since the process started.
 */
+ (NSInteger)createdDeviceCount;

/**
 * Returns the number of windows currently attached to the shared device.
 */
+ (NSInteger)attachedWindowCount;

/**
 * Drops cached GPU resources and releases the shared device when no window is attached. Called
 * when the application receives a memory warning.
 */
+ (void)trimMemory;

@end

NS_ASSUME_NONNULL_END
