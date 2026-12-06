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

#import "platform/ios/pagx/PAGXImage.h"

#ifdef PAG_BUILD_PAGX

#include <vector>
#include "PAGXInternal.h"
#include "pagx/PAGImage.h"
#include "pagx/tgfx.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/Image.h"
#include "tgfx/core/ImageInfo.h"

namespace {

std::shared_ptr<pagx::PAGImage> MakeImageFromUIImage(UIImage* image) {
  CGImageRef cgImage = image.CGImage;
  if (cgImage == nil) {
    return nullptr;
  }
  auto width = CGImageGetWidth(cgImage);
  auto height = CGImageGetHeight(cgImage);
  if (width == 0 || height == 0) {
    return nullptr;
  }
  auto rowBytes = width * 4;
  std::vector<uint8_t> pixels(rowBytes * height);
  auto colorSpace = CGColorSpaceCreateDeviceRGB();
  auto context = CGBitmapContextCreate(pixels.data(), width, height, 8, rowBytes, colorSpace,
                                       kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
  CGColorSpaceRelease(colorSpace);
  if (context == nullptr) {
    return nullptr;
  }
  CGContextDrawImage(context,
                     CGRectMake(0, 0, static_cast<CGFloat>(width), static_cast<CGFloat>(height)),
                     cgImage);
  CGContextRelease(context);
  auto info = tgfx::ImageInfo::Make(static_cast<int>(width), static_cast<int>(height),
                                    tgfx::ColorType::RGBA_8888, tgfx::AlphaType::Premultiplied);
  auto data = tgfx::Data::MakeWithCopy(pixels.data(), pixels.size());
  auto tgfxImage = tgfx::Image::MakeFrom(info, data);
  return pagx::MakeFrom(tgfxImage);
}

}  // namespace

@interface PAGXImage ()
- (instancetype)initWithImage:(std::shared_ptr<pagx::PAGImage>)image;
@end

@implementation PAGXImage {
  std::shared_ptr<pagx::PAGImage> _image;
}

+ (nullable instancetype)imageWithUIImage:(UIImage*)image {
  auto pagImage = MakeImageFromUIImage(image);
  if (pagImage == nullptr) {
    return nil;
  }
  return [[PAGXImage alloc] initWithImage:std::move(pagImage)];
}

+ (nullable instancetype)imageWithData:(NSData*)encoded {
  if (encoded.length == 0) {
    return nil;
  }
  auto data = pagx::Data::MakeWithCopy(encoded.bytes, encoded.length);
  auto pagImage = pagx::PAGImage::MakeFromData(data);
  if (pagImage == nullptr) {
    return nil;
  }
  return [[PAGXImage alloc] initWithImage:std::move(pagImage)];
}

+ (nullable instancetype)imageWithPath:(NSString*)path {
  if (path.length == 0) {
    return nil;
  }
  auto pagImage = pagx::PAGImage::MakeFromPath(path.UTF8String);
  if (pagImage == nullptr) {
    return nil;
  }
  return [[PAGXImage alloc] initWithImage:std::move(pagImage)];
}

- (instancetype)initWithImage:(std::shared_ptr<pagx::PAGImage>)image {
  self = [super init];
  if (self != nil) {
    _image = std::move(image);
  }
  return self;
}

- (std::shared_ptr<pagx::PAGImage>)pagImage {
  return _image;
}

@end

#endif  // PAG_BUILD_PAGX
