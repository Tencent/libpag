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
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#import <QuartzCore/QuartzCore.h>
#import "PAGXRenderTarget.h"
#import "PAGXScene.h"
#import "PAGXView.h"

NS_ASSUME_NONNULL_BEGIN

/**
 * Describes one strip render surface of a scroll island. Not part of the framework API.
 */
@interface PAGXStripInfo : NSObject
/// The position of the strip in the list of strips of the view.
@property(nonatomic) NSInteger slot;
/// The window of the content the strip covers, or -1 while the strip is not assigned.
@property(nonatomic) NSInteger index;
/// The frame of the strip inside the content view, in points.
@property(nonatomic) CGRect frame;
/// YES once the strip has been drawn at its current window.
@property(nonatomic) BOOL ready;
/// YES while the fallback image covers the strip because its redraw is still pending.
@property(nonatomic) BOOL covered;
/// YES while the strip gave up its render surface under memory pressure.
@property(nonatomic) BOOL released;
/// The last drawable handed to the renderer for this strip.
@property(nonatomic, strong, nullable) id<CAMetalDrawable> drawable;
@end

/**
 * Test-only access to the last drawable handed to the renderer and to the touch handling of the
 * view, which cannot be driven with synthetic UITouch objects. Not part of the framework API.
 */
@interface PAGXView (Testing)

- (nullable id<CAMetalDrawable>)testLastDrawable;

/**
 * Returns the strips of a scroll island, or an empty array for other islands.
 */
- (NSArray<PAGXStripInfo*>*)testStrips;

/**
 * Returns the sizes in points of every render surface of the view, including the single surface of
 * an island that is not drawn with strips.
 */
- (NSArray<NSValue*>*)testSurfaceSizes;

/**
 * Feeds one touch down at the given point in the view's coordinates. Returns YES when the touch
 * belongs to a hotspot.
 */
- (BOOL)testTouchBeganAtPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp;

- (void)testTouchMovedToPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp;

/**
 * Feeds one touch up at the given point in the view's coordinates. Returns YES when the touch
 * belongs to a hotspot.
 */
- (BOOL)testTouchEndedAtPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp;

- (void)testTouchCancelled;

/**
 * Feeds touch events at points in the content coordinates of the scroll container, the space a
 * touch in the scroll view reports before it is turned into the coordinates of the view.
 */
- (BOOL)testScrollTouchBeganAtContentPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp;

- (void)testScrollTouchMovedAtContentPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp;

- (BOOL)testScrollTouchEndedAtContentPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp;

/**
 * Returns the accessibility elements that expose the hotspots of the view, in drawing order.
 */
- (NSArray<id>*)testHotspotElements;

@end

/**
 * Test-only access to the frame signal of a render target. Not part of the framework API.
 */
@interface PAGXRenderTarget (Testing)

/**
 * Returns whether the target is currently asking the system for frames.
 */
- (BOOL)testDisplayLinkRunning;

/**
 * Makes every target fail to create its shared GPU device from now on, so that a test can check
 * how a view reports a GPU that is not available.
 */
+ (void)testSetForceGPUUnavailable:(BOOL)force;

/**
 * Makes every target fail to be created from now on, so that a test can check how a view reports
 * a render target that could not be created.
 */
+ (void)testSetForceTargetCreationFailure:(BOOL)force;

/**
 * Makes every display link report the given frame duration from now on (0 = the duration the link
 * reports), so that a test can check that the default timeline does not advance by it.
 */
+ (void)testSetDisplayLinkDuration:(NSTimeInterval)seconds;

@end

/**
 * Test-only access to the byte cache of the scene loader. Not part of the framework API.
 */
@interface PAGXScene (Testing)

/**
 * Returns how many times asset bytes were read from a file since the process started.
 */
+ (NSInteger)testAssetReadCount;

@end

NS_ASSUME_NONNULL_END
