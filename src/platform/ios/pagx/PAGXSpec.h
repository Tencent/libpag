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
#import "PAG.h"

NS_ASSUME_NONNULL_BEGIN

/**
 * Whether an island scrolls vertically inside the view or is shown as a whole.
 */
typedef NS_ENUM(NSInteger, PAGXScroll) {
  PAGXScrollNone NS_SWIFT_NAME(disabled) = 0, PAGXScrollVertical = 1,
};

/**
 * Error codes reported through the onError callback of a PAGXView.
 */
typedef NS_ENUM(NSInteger, PAGXErrorCode) {
  PAGXErrorCodeLoadFailed = 1,
  PAGXErrorCodeUnsupportedFeature = 2,
  PAGXErrorCodeGPUUnavailable = 3,
  PAGXErrorCodeFontMissing = 4,
  PAGXErrorCodeContextLost = 5,
};

/**
 * One slice of the first-frame image. The rectangle is in island design pixels.
 */
PAG_API @interface PAGXFallbackSlice : NSObject

- (instancetype)initWithResource:(NSString*)resource rect:(CGRect)rect NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

@property(nonatomic, readonly, copy) NSString* resource;
@property(nonatomic, readonly) CGRect rect;

@end

/**
 * The rectangle of a hotspot in island design pixels. The rectangle is only used in degraded mode;
 * the label is always used for accessibility. A nil label means that the action name is read.
 */
PAG_API @interface PAGXHotspotRect : NSObject

- (instancetype)initWithId:(NSString*)hotspotId
                      rect:(CGRect)rect
                     label:(nullable NSString*)label NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

@property(nonatomic, readonly, copy) NSString* hotspotId;
@property(nonatomic, readonly) CGRect rect;
@property(nonatomic, readonly, copy, nullable) NSString* label;

@end

/**
 * The rectangle of a slot in island design pixels. The slot id is the role layer id and the name
 * is the public slot name.
 */
PAG_API @interface PAGXSlotRect : NSObject

- (instancetype)initWithId:(NSString*)slotId
                      name:(NSString*)name
                      rect:(CGRect)rect NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

@property(nonatomic, readonly, copy) NSString* slotId;
@property(nonatomic, readonly, copy) NSString* name;
@property(nonatomic, readonly) CGRect rect;

@end

/**
 * Everything a PAGXView needs to display one island.
 */
PAG_API @interface PAGXSpec : NSObject

/**
 * Creates a spec. Resources are resolved with
 * [bundle ?: NSBundle.mainBundle URLForResource:name withExtension:nil subdirectory:subdirectory].
 *
 * @param asset path of the .pag file
 * @param subdirectory optional subdirectory of the bundle
 * @param bundle optional bundle, defaults to the main bundle
 * @param fallback first-frame image slices, at least one
 * @param size island design size
 * @param scroll whether the island scrolls vertically
 * @param requires capability strings the asset depends on
 * @param hotspots hotspot rectangles used in degraded mode
 * @param slots slot rectangles used before the scene is loaded and in degraded mode
 * @param themeFields field name to token mapping for fields driven by the host theme
 */
- (instancetype)initWithAsset:(NSString*)asset
                 subdirectory:(nullable NSString*)subdirectory
                       bundle:(nullable NSBundle*)bundle
                     fallback:(NSArray<PAGXFallbackSlice*>*)fallback
                         size:(CGSize)size
                       scroll:(PAGXScroll)scroll
                     requires:(NSSet<NSString*>*)requires
                     hotspots:(NSArray<PAGXHotspotRect*>*)hotspots
                        slots:(NSArray<PAGXSlotRect*>*)slots
                  themeFields:(NSDictionary<NSString*, NSString*>*)themeFields
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

@property(nonatomic, readonly, copy) NSString* asset;
@property(nonatomic, readonly, copy, nullable) NSString* subdirectory;
@property(nonatomic, readonly, nullable) NSBundle* bundle;
@property(nonatomic, readonly, copy) NSArray<PAGXFallbackSlice*>* fallback;
@property(nonatomic, readonly) CGSize size;
@property(nonatomic, readonly) PAGXScroll scroll;
@property(nonatomic, readonly, copy) NSSet<NSString*>* requires;
@property(nonatomic, readonly, copy) NSArray<PAGXHotspotRect*>* hotspots;
@property(nonatomic, readonly, copy) NSArray<PAGXSlotRect*>* slots;
@property(nonatomic, readonly, copy) NSDictionary<NSString*, NSString*>* themeFields;

@end

/**
 * Colors supplied by the host theme. Keys are token ids and values are ARGB colors.
 */
PAG_API @interface PAGXTheme : NSObject

- (instancetype)initWithColorsARGB:(NSDictionary<NSString*, NSNumber*>*)colorsARGB
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

@property(nonatomic, readonly, copy) NSDictionary<NSString*, NSNumber*>* colorsARGB;

/**
 * Source used when neither the view nor the SwiftUI environment provides a theme.
 */
@property(class, nonatomic, copy, nullable) PAGXTheme* _Nullable (^viewProvider)
    (UITraitCollection* traits);

@end

/**
 * A font family and style required by an island.
 */
PAG_API @interface PAGXFontRequirement : NSObject

- (instancetype)initWithFamily:(NSString*)family style:(NSString*)style NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

@property(nonatomic, readonly, copy) NSString* family;
@property(nonatomic, readonly, copy) NSString* style;

@end

NS_ASSUME_NONNULL_END
