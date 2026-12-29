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

#import <UIKit/UIKit.h>
#import "PAGXSpec.h"

@class PAGXImage;
@class PAGXTheme;

NS_ASSUME_NONNULL_BEGIN

/**
 * Displays one PAGX island: a .pag asset, its first-frame image and the native views placed in its
 * slots. The view scales the island by its width, writes ViewModel values, reports hotspot taps
 * and switches colors with the host theme.
 */
PAG_API
NS_SWIFT_NAME(PAGXUIView)
@interface PAGXView : UIView

/**
 * The island to display. Loading happens in the background; the first-frame image stays visible
 * until the scene has been drawn.
 */
@property(nonatomic, strong, nullable) PAGXSpec* spec;

/**
 * Sets a string value. Nil restores the value declared by the asset. Returns NO if the field is
 * known not to exist or to have another type.
 */
- (BOOL)setString:(nullable NSString*)value
         forField:(NSString*)name NS_SWIFT_NAME(setString(_:forField:));

/**
 * Sets a number value. Returns NO if the field is known not to exist or to have another type.
 */
- (BOOL)setNumber:(double)value forField:(NSString*)name NS_SWIFT_NAME(setNumber(_:forField:));

/**
 * Sets a boolean value. Returns NO if the field is known not to exist or to have another type.
 */
- (BOOL)setBoolean:(BOOL)value forField:(NSString*)name NS_SWIFT_NAME(setBoolean(_:forField:));

/**
 * Sets a color value from an ARGB color. Returns NO if the field is known not to exist or to have
 * another type.
 */
- (BOOL)setColorARGB:(uint32_t)argb
            forField:(NSString*)name NS_SWIFT_NAME(setColorARGB(_:forField:));

/**
 * Sets an image value. Nil restores the image declared by the asset. Returns NO if the field is
 * known not to exist or to have another type.
 */
- (BOOL)setImage:(nullable PAGXImage*)image
        forField:(NSString*)name NS_SWIFT_NAME(setImage(_:forField:));

/**
 * Restores the value declared by the asset for the named field of any type. The field counts as
 * written by the host from then on, so a theme no longer writes it.
 */
- (void)resetField:(NSString*)name;

/**
 * Called on the main thread when a hotspot is clicked.
 */
@property(nonatomic, copy, nullable) void (^onHotspot)(NSString* hotspotId);

/**
 * Called on the main thread when a hotspot is pressed or released.
 */
@property(nonatomic, copy, nullable) void (^onHotspotPressed)(NSString* hotspotId, BOOL pressed);

/**
 * Overrides the accessibility label of a hotspot.
 */
- (void)setLabel:(NSString*)label forHotspot:(NSString*)hotspotId;

/**
 * Places a native view in the named slot. Passing nil removes the view.
 */
- (void)setSlotView:(nullable UIView*)view forName:(NSString*)name;

/**
 * Plays the default timeline.
 */
- (void)play;

/**
 * Pauses the default timeline.
 */
- (void)pause;

/**
 * Default-timeline progress, from 0 to 1.
 */
@property(nonatomic) double progress;

/**
 * Zero follows the loop setting of the asset; a positive value overrides it.
 */
@property(nonatomic) NSInteger repeatCount;

/**
 * Whether the default timeline starts playing once the asset has loaded. The default is YES. When
 * NO the island stays on its first frame until play is called. The value is read when the asset
 * finishes loading, so a change only affects the next load; a play or pause made before that wins.
 */
@property(nonatomic) BOOL autoPlay;

/**
 * Called when the first frame has been drawn and the fallback image has been hidden.
 */
@property(nonatomic, copy, nullable) void (^onFirstFrame)(void);

/**
 * Called when the island cannot be displayed or a required font is missing.
 */
@property(nonatomic, copy, nullable) void (^onError)(NSInteger code, NSString* message);

/**
 * Called when a non-looping default timeline reaches its end.
 */
@property(nonatomic, copy, nullable) void (^onPlaybackEnd)(void);

/**
 * Renders the island offscreen and draws the slot views on top. Scroll islands capture the
 * visible area, or the full content when full is YES.
 */
- (UIImage*)snapshotFull:(BOOL)full;

/**
 * Capability strings understood by this SDK.
 */
@property(class, nonatomic, readonly) NSSet<NSString*>* supportedFeatures;

/**
 * Overrides the theme used for theme fields. Nil falls back to the view provider of PAGXTheme.
 */
@property(nonatomic, strong, nullable) PAGXTheme* theme;

/**
 * The scroll container of a scroll island, or nil for other islands.
 */
@property(nonatomic, readonly, nullable) UIScrollView* scrollView;

/**
 * Blank space above and below the content of a scroll island, in points.
 */
@property(nonatomic) UIEdgeInsets contentInsets;

/**
 * Freezes every view loaded afterwards at the given default-timeline progress. Only for
 * verification.
 */
@property(class, nonatomic, strong, nullable) NSNumber* testFreezeProgress;

/**
 * Makes the first frame of every view drawn afterwards take the given number of seconds to draw.
 * Zero draws at the usual speed. Only for verification.
 */
@property(class, nonatomic) NSTimeInterval testFirstFrameDelay;

/**
 * Returns the default-timeline progress of the first frame the view drew, or -1 when no frame has
 * been drawn yet. Only for verification.
 */
@property(nonatomic, readonly) double testFirstFrameProgress;

/**
 * Returns the default-timeline progress right after the first advance that followed the first
 * frame, or -1 when that advance has not been made yet. Only for verification.
 */
@property(nonatomic, readonly) double testFirstAdvanceProgress;

@end

NS_ASSUME_NONNULL_END
