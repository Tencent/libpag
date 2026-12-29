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

/**
 * Tells the target whether the view that owns it is visible. A memory warning releases the window
 * surface of a target that is not visible and keeps its scene; the surface is rebuilt when the
 * target becomes visible again, without reporting a second first frame.
 */
- (void)setVisible:(BOOL)visible;

- (void)setDisplayZoom:(float)zoom
               offsetX:(float)offsetX
               offsetY:(float)offsetY
            renderMode:(int)renderMode;

/**
 * Decides whether this target advances the scene it draws. Several targets may draw one scene into
 * different windows; only one of them may advance its timelines, the others follow the frames it
 * drives.
 */
- (void)setAdvancesScene:(BOOL)advances;

/**
 * Tells the target which other targets draw the same scene, so that one frame draws all of them
 * from a single content change. Only meaningful on the target that advances the scene.
 */
- (void)setSiblingTargets:(NSArray<PAGXRenderTarget*>*)targets;

- (void)setPlaying:(BOOL)playing;

/**
 * Sets how many times the default timeline plays before it stops. Zero follows the loop setting of
 * the asset. Playing a timeline that already reached its end starts it over.
 */
- (void)setRepeatCount:(NSInteger)repeatCount;

- (void)setProgress:(double)progress;

/**
 * Makes the first frame of every target created afterwards take the given number of seconds to
 * draw. Zero draws at the usual speed. Only for verification.
 */
+ (void)testSetFirstFrameDelay:(NSTimeInterval)delay;

/**
 * Makes the first frame of every target created afterwards take the given delay. Only for
 * verification.
 */
+ (NSTimeInterval)testFirstFrameDelay;

/**
 * Returns the default-timeline progress of the first frame the target drew, or -1 when no frame
 * has been drawn yet. Only for verification.
 */
- (double)testFirstFrameProgress;

/**
 * Returns the default-timeline progress right after the first advance that followed the first
 * frame, or -1 when that advance has not been made yet. Only for verification.
 */
- (double)testFirstAdvanceProgress;

/**
 * Returns the layer's layout rectangle mapped into surface coordinates, or CGRectNull if the
 * query could not be completed.
 */
- (CGRect)globalLayoutBoundsOfLayer:(PAGXRoleLayer*)layer;

/**
 * Returns the layer's layout rectangle as it appears with the given display transform, without
 * changing the transform of the window this target draws into.
 */
- (CGRect)globalLayoutBoundsOfLayer:(PAGXRoleLayer*)layer
                               zoom:(float)zoom
                            offsetX:(float)offsetX
                            offsetY:(float)offsetY;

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

/**
 * Renders the scene offscreen at the given size with the given display transform, without changing
 * the transform of the window this target draws into.
 */
- (nullable UIImage*)snapshotWithSize:(CGSize)size
                                 zoom:(float)zoom
                              offsetX:(float)offsetX
                              offsetY:(float)offsetY;

- (void)setFirstFrameHandler:(nullable void (^)(void))handler;

/**
 * Called on the main queue when the shared GPU device, the window drawable or the window surface
 * of this target could not be created.
 */
- (void)setWindowFailureHandler:(nullable void (^)(void))handler;

/**
 * Called on the main queue after a frame changed the visibility of a slot layer. The dictionary
 * maps the layer id to an NSNumber that holds YES or NO. Only the target that advances the scene
 * reports changes.
 */
- (void)setSlotVisibilityHandler:
    (nullable void (^)(NSDictionary<NSString*, NSNumber*>* changes))handler;

/**
 * Called on the main queue after the target has drawn the window it was asked to redraw, for
 * example after its display transform changed.
 */
- (void)setDrawHandler:(nullable void (^)(void))handler;

/**
 * Called on the main queue once when a playback that does not loop reaches its end.
 */
- (void)setPlaybackEndHandler:(nullable void (^)(void))handler;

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
