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
#import "PAGXView.h"

NS_ASSUME_NONNULL_BEGIN

/**
 * Test-only access to the last drawable handed to the renderer and to the touch handling of the
 * view, which cannot be driven with synthetic UITouch objects. Not part of the framework API.
 */
@interface PAGXView (Testing)

- (nullable id<CAMetalDrawable>)testLastDrawable;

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
 * Returns the accessibility elements that expose the hotspots of the view, in drawing order.
 */
- (NSArray<id>*)testHotspotElements;

@end

NS_ASSUME_NONNULL_END
