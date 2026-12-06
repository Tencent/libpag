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

#import "platform/ios/pagx/PAGXFonts.h"

#ifdef PAG_BUILD_PAGX

#import <CoreText/CoreText.h>

#include "base/utils/Log.h"
#include "pagx/PAGFont.h"

namespace {

// CoreText exposes the weight trait as a normalized CGFloat but does not export the named
// constants in its public headers.
constexpr CGFloat WeightUltraLight = -0.8;
constexpr CGFloat WeightThin = -0.6;
constexpr CGFloat WeightLight = -0.4;
constexpr CGFloat WeightRegular = 0.0;
constexpr CGFloat WeightMedium = 0.23;
constexpr CGFloat WeightSemibold = 0.3;
constexpr CGFloat WeightBold = 0.4;
constexpr CGFloat WeightHeavy = 0.56;
constexpr CGFloat WeightBlack = 0.62;

CGFloat WeightForStyle(NSString* style) {
  auto lower = style.lowercaseString;
  if ([lower containsString:@"ultralight"] || [lower containsString:@"ultra light"]) {
    return WeightUltraLight;
  }
  if ([lower containsString:@"thin"]) {
    return WeightThin;
  }
  if ([lower containsString:@"light"]) {
    return WeightLight;
  }
  if ([lower containsString:@"medium"]) {
    return WeightMedium;
  }
  if ([lower containsString:@"semibold"] || [lower containsString:@"semi bold"] ||
      [lower containsString:@"demibold"]) {
    return WeightSemibold;
  }
  if ([lower containsString:@"bold"]) {
    return WeightBold;
  }
  if ([lower containsString:@"heavy"]) {
    return WeightHeavy;
  }
  if ([lower containsString:@"black"]) {
    return WeightBlack;
  }
  return WeightRegular;
}

bool IsItalicStyle(NSString* style) {
  auto lower = style.lowercaseString;
  return [lower containsString:@"italic"] || [lower containsString:@"oblique"];
}

void LogAvailableFamilies() {
  auto families = CTFontManagerCopyAvailableFontFamilyNames();
  if (families == nullptr) {
    return;
  }
  for (CFIndex i = 0; i < CFArrayGetCount(families); i++) {
    auto family = (CFStringRef)CFArrayGetValueAtIndex(families, i);
    char buffer[256] = {};
    if (CFStringGetCString(family, buffer, sizeof(buffer), kCFStringEncodingUTF8)) {
      LOGE("PAGXFonts: available family: %s", buffer);
    }
  }
  CFRelease(families);
}

NSString* FindSystemFontPath(NSString* family, NSString* style, int* ttcIndex) {
  NSMutableDictionary* attributes = [NSMutableDictionary dictionary];
  attributes[(__bridge NSString*)kCTFontFamilyNameAttribute] = family;
  NSMutableDictionary* traits = [NSMutableDictionary dictionary];
  auto weight = WeightForStyle(style);
  if (weight != WeightRegular) {
    traits[(__bridge NSString*)kCTFontWeightTrait] = @(weight);
  }
  if (IsItalicStyle(style)) {
    traits[(__bridge NSString*)kCTFontSymbolicTrait] = @(kCTFontItalicTrait);
  }
  if (traits.count > 0) {
    attributes[(__bridge NSString*)kCTFontTraitsAttribute] = traits;
  }
  auto descriptor = CTFontDescriptorCreateWithAttributes((__bridge CFDictionaryRef)attributes);
  auto font = CTFontCreateWithFontDescriptor(descriptor, 0, nullptr);
  CFRelease(descriptor);
  if (font == nullptr) {
    return nil;
  }
  auto matchedFamily = (NSString*)CFBridgingRelease(CTFontCopyFamilyName(font));
  auto url = (NSURL*)CFBridgingRelease(CTFontCopyAttribute(font, kCTFontURLAttribute));
  auto postScriptName = (NSString*)CFBridgingRelease(CTFontCopyPostScriptName(font));
  CFRelease(font);
  if (url == nil || ![matchedFamily isEqualToString:family]) {
    LogAvailableFamilies();
    return nil;
  }
  *ttcIndex = 0;
  auto descriptors = CTFontManagerCreateFontDescriptorsFromURL((__bridge CFURLRef)url);
  if (descriptors != nullptr) {
    auto count = CFArrayGetCount(descriptors);
    for (CFIndex i = 0; i < count; i++) {
      auto face = (CTFontDescriptorRef)CFArrayGetValueAtIndex(descriptors, i);
      auto faceFont = CTFontCreateWithFontDescriptor(face, 0, nullptr);
      if (faceFont == nullptr) {
        continue;
      }
      auto faceName = (NSString*)CFBridgingRelease(CTFontCopyPostScriptName(faceFont));
      CFRelease(faceFont);
      if (faceName != nil && [faceName isEqualToString:postScriptName]) {
        *ttcIndex = static_cast<int>(i);
        break;
      }
    }
    CFRelease(descriptors);
  }
  return url.path;
}

}  // namespace

@implementation PAGXFonts

+ (BOOL)registerPath:(NSString*)path
            ttcIndex:(NSInteger)ttcIndex
              family:(NSString*)family
               style:(NSString*)style {
  if (path.length == 0 || family.length == 0 || style.length == 0 || ttcIndex < 0) {
    return NO;
  }
  return pagx::PAGFont::RegisterFont(path.UTF8String, static_cast<int>(ttcIndex), family.UTF8String,
                                     style.UTF8String)
             ? YES
             : NO;
}

+ (BOOL)registerData:(NSData*)data
            ttcIndex:(NSInteger)ttcIndex
              family:(NSString*)family
               style:(NSString*)style {
  if (data.length == 0 || family.length == 0 || style.length == 0 || ttcIndex < 0) {
    return NO;
  }
  return pagx::PAGFont::RegisterFont(data.bytes, data.length, static_cast<int>(ttcIndex),
                                     family.UTF8String, style.UTF8String)
             ? YES
             : NO;
}

+ (BOOL)registerSystemFamily:(NSString*)family style:(NSString*)style {
  if (family.length == 0) {
    return NO;
  }
  auto requestedStyle = style.length == 0 ? @"Regular" : style;
  int ttcIndex = 0;
  auto path = FindSystemFontPath(family, requestedStyle, &ttcIndex);
  if (path.length == 0) {
    LOGE("PAGXFonts: no system font matches family '%s' style '%s'.", family.UTF8String,
         requestedStyle.UTF8String);
    return NO;
  }
  return [self registerPath:path ttcIndex:ttcIndex family:family style:requestedStyle];
}

@end

#endif  // PAG_BUILD_PAGX
