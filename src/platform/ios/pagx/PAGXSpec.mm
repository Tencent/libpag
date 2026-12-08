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

#import "PAGXSpec.h"

@implementation PAGXFallbackSlice

- (instancetype)initWithResource:(NSString*)resource rect:(CGRect)rect {
  self = [super init];
  if (self) {
    _resource = [resource copy];
    _rect = rect;
  }
  return self;
}

- (BOOL)isEqual:(id)object {
  if (self == object) {
    return YES;
  }
  if (![object isKindOfClass:[PAGXFallbackSlice class]]) {
    return NO;
  }
  PAGXFallbackSlice* other = (PAGXFallbackSlice*)object;
  return [self.resource isEqualToString:other.resource] && CGRectEqualToRect(self.rect, other.rect);
}

- (NSUInteger)hash {
  return self.resource.hash ^ (NSUInteger)self.rect.size.width;
}

@end

@implementation PAGXHotspotRect

- (instancetype)initWithId:(NSString*)hotspotId rect:(CGRect)rect label:(nullable NSString*)label {
  self = [super init];
  if (self) {
    _hotspotId = [hotspotId copy];
    _rect = rect;
    _label = [label copy];
  }
  return self;
}

- (BOOL)isEqual:(id)object {
  if (self == object) {
    return YES;
  }
  if (![object isKindOfClass:[PAGXHotspotRect class]]) {
    return NO;
  }
  PAGXHotspotRect* other = (PAGXHotspotRect*)object;
  BOOL sameLabel =
      self.label == nil ? other.label == nil : [self.label isEqualToString:other.label];
  return [self.hotspotId isEqualToString:other.hotspotId] &&
         CGRectEqualToRect(self.rect, other.rect) && sameLabel;
}

- (NSUInteger)hash {
  return self.hotspotId.hash ^ (NSUInteger)self.rect.size.width;
}

@end

@implementation PAGXSlotRect

- (instancetype)initWithId:(NSString*)slotId name:(NSString*)name rect:(CGRect)rect {
  self = [super init];
  if (self) {
    _slotId = [slotId copy];
    _name = [name copy];
    _rect = rect;
  }
  return self;
}

- (BOOL)isEqual:(id)object {
  if (self == object) {
    return YES;
  }
  if (![object isKindOfClass:[PAGXSlotRect class]]) {
    return NO;
  }
  PAGXSlotRect* other = (PAGXSlotRect*)object;
  return [self.slotId isEqualToString:other.slotId] && [self.name isEqualToString:other.name] &&
         CGRectEqualToRect(self.rect, other.rect);
}

- (NSUInteger)hash {
  return self.slotId.hash ^ self.name.hash;
}

@end

@implementation PAGXSpec

- (instancetype)initWithAsset:(NSString*)asset
                 subdirectory:(nullable NSString*)subdirectory
                       bundle:(nullable NSBundle*)bundle
                     fallback:(NSArray<PAGXFallbackSlice*>*)fallback
                         size:(CGSize)size
                       scroll:(PAGXScroll)scroll
                     requires:(NSSet<NSString*>*)requires
                     hotspots:(NSArray<PAGXHotspotRect*>*)hotspots
                        slots:(NSArray<PAGXSlotRect*>*)slots
                  themeFields:(NSDictionary<NSString*, NSString*>*)themeFields {
  self = [super init];
  if (self) {
    _asset = [asset copy];
    _subdirectory = [subdirectory copy];
    _bundle = bundle;
    _fallback = [fallback copy];
    _size = size;
    _scroll = scroll;
    _requires = [requires copy];
    _hotspots = [hotspots copy];
    _slots = [slots copy];
    _themeFields = [themeFields copy];
  }
  return self;
}

- (BOOL)isEqual:(id)object {
  if (self == object) {
    return YES;
  }
  if (![object isKindOfClass:[PAGXSpec class]]) {
    return NO;
  }
  PAGXSpec* other = (PAGXSpec*)object;
  BOOL sameSubdirectory = self.subdirectory == nil
                              ? other.subdirectory == nil
                              : [self.subdirectory isEqualToString:other.subdirectory];
  return [self.asset isEqualToString:other.asset] && sameSubdirectory &&
         self.bundle == other.bundle && [self.fallback isEqualToArray:other.fallback] &&
         CGSizeEqualToSize(self.size, other.size) && self.scroll == other.scroll &&
         [self.requires isEqualToSet:other.requires] &&
         [self.hotspots isEqualToArray:other.hotspots] && [self.slots isEqualToArray:other.slots] &&
         [self.themeFields isEqualToDictionary:other.themeFields];
}

- (NSUInteger)hash {
  return self.asset.hash ^ (NSUInteger)self.size.width;
}

@end

static PAGXTheme* _Nullable (^PAGXThemeViewProvider)(UITraitCollection*) = nil;

@implementation PAGXTheme

- (instancetype)initWithColorsARGB:(NSDictionary<NSString*, NSNumber*>*)colorsARGB {
  self = [super init];
  if (self) {
    _colorsARGB = [colorsARGB copy];
  }
  return self;
}

+ (PAGXTheme* _Nullable (^)(UITraitCollection*))viewProvider {
  return PAGXThemeViewProvider;
}

+ (void)setViewProvider:(PAGXTheme* _Nullable (^)(UITraitCollection*))viewProvider {
  PAGXThemeViewProvider = [viewProvider copy];
}

@end

@implementation PAGXFontRequirement

- (instancetype)initWithFamily:(NSString*)family style:(NSString*)style {
  self = [super init];
  if (self) {
    _family = [family copy];
    _style = [style copy];
  }
  return self;
}

@end
