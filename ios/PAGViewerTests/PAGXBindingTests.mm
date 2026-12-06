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
//  License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <XCTest/XCTest.h>

#import "PAGXFonts.h"
#import "PAGXRenderTarget.h"
#import "PAGXScene.h"

namespace {

constexpr int TestWidth = 160;
constexpr int TestHeight = 160;

int ChannelDiff(const uint8_t* first, const uint8_t* second) {
  int result = 0;
  for (int i = 0; i < 4; i++) {
    result = MAX(result, abs(static_cast<int>(first[i]) - static_cast<int>(second[i])));
  }
  return result;
}

}  // namespace

/**
 * A CAMetalLayer that keeps the last drawable handed to tgfx so the test can read it back after
 * presentation.
 */
@interface PAGXTestMetalLayer : CAMetalLayer
@property(strong) id<CAMetalDrawable> lastDrawable;
@end

@implementation PAGXTestMetalLayer

- (id<CAMetalDrawable>)nextDrawable {
  id<CAMetalDrawable> drawable = [super nextDrawable];
  self.lastDrawable = drawable;
  return drawable;
}

@end

@interface PAGXBindingTests : XCTestCase
@end

@implementation PAGXBindingTests

+ (void)setUp {
  [super setUp];
  [PAGXFonts registerSystemFamily:@"PingFang SC" style:@"Regular"];
}

- (void)setUp {
  [super setUp];
  self.continueAfterFailure = NO;
}

- (PAGXScene*)loadScene {
  NSURL* url = [[NSBundle bundleForClass:[PAGXBindingTests class]] URLForResource:@"binding"
                                                                    withExtension:@"pagx"];
  XCTAssertNotNil(url);
  auto scene = [PAGXScene sceneWithPath:url.path];
  XCTAssertNotNil(scene);
  XCTAssertEqualWithAccuracy(scene.width, TestWidth, 0.5);
  XCTAssertEqualWithAccuracy(scene.height, TestHeight, 0.5);
  return scene;
}

- (PAGXTestMetalLayer*)makeLayer:(CGSize)size {
  auto device = MTLCreateSystemDefaultDevice();
  XCTAssertNotNil(device);
  PAGXTestMetalLayer* layer = [[PAGXTestMetalLayer alloc] init];
  layer.device = device;
  layer.pixelFormat = MTLPixelFormatRGBA8Unorm;
  layer.framebufferOnly = NO;
  layer.drawableSize = size;
  return layer;
}

- (NSData*)readPixels:(PAGXTestMetalLayer*)layer {
  id<CAMetalDrawable> drawable = layer.lastDrawable;
  if (drawable == nil) {
    return nil;
  }
  id<MTLTexture> texture = drawable.texture;
  NSUInteger width = texture.width;
  NSUInteger height = texture.height;
  if (width == 0 || height == 0) {
    return nil;
  }
  id<MTLDevice> device = texture.device;
  id<MTLCommandQueue> queue = [device newCommandQueue];
  auto buffer = [device newBufferWithLength:width * height * 4
                                    options:MTLResourceStorageModeShared];
  id<MTLCommandBuffer> commandBuffer = [queue commandBuffer];
  id<MTLBlitCommandEncoder> blit = [commandBuffer blitCommandEncoder];
  [blit copyFromTexture:texture
            sourceSlice:0
            sourceLevel:0
           sourceOrigin:MTLOriginMake(0, 0, 0)
             sourceSize:MTLSizeMake(width, height, 1)
               toBuffer:buffer
      destinationOffset:0
 destinationBytesPerRow:width * 4
destinationBytesPerImage:width * height * 4];
  [blit endEncoding];
  [commandBuffer commit];
  [commandBuffer waitUntilCompleted];
  if (commandBuffer.status != MTLCommandBufferStatusCompleted) {
    return nil;
  }
  return [NSData dataWithBytes:buffer.contents length:width * height * 4];
}

- (NSData*)snapshotPixels:(UIImage*)image {
  CGImageRef cgImage = image.CGImage;
  if (cgImage == nil) {
    return nil;
  }
  size_t width = CGImageGetWidth(cgImage);
  size_t height = CGImageGetHeight(cgImage);
  auto data = [NSMutableData dataWithLength:width * height * 4];
  auto colorSpace = CGColorSpaceCreateDeviceRGB();
  auto context = CGBitmapContextCreate(data.mutableBytes, width, height, 8, width * 4, colorSpace,
                                       kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
  CGColorSpaceRelease(colorSpace);
  if (context == nullptr) {
    return nil;
  }
  CGContextDrawImage(context,
                     CGRectMake(0, 0, static_cast<CGFloat>(width), static_cast<CGFloat>(height)),
                     cgImage);
  CGContextRelease(context);
  return data;
}

- (void)assertPixels:(NSData*)expected
              actual:(NSData*)actual
               width:(int)width
              height:(int)height {
  XCTAssertNotNil(expected);
  XCTAssertNotNil(actual);
  XCTAssertEqual(expected.length, static_cast<NSUInteger>(width * height * 4));
  XCTAssertEqual(actual.length, static_cast<NSUInteger>(width * height * 4));
  auto expectedBytes = static_cast<const uint8_t*>(expected.bytes);
  auto actualBytes = static_cast<const uint8_t*>(actual.bytes);
  int total = width * height;
  int differing = 0;
  int firstIndex = -1;
  for (int i = 0; i < total; i++) {
    if (ChannelDiff(expectedBytes + i * 4, actualBytes + i * 4) > 40) {
      differing++;
      if (firstIndex < 0) {
        firstIndex = i;
      }
    }
  }
  auto first = firstIndex >= 0 ? firstIndex : 0;
  XCTAssertLessThanOrEqual(differing, static_cast<int>(total * 0.002),
                           @"The window output differs from the offscreen render in %d of %d "
                           @"pixels. First at (%d, %d): expected %02x%02x%02x%02x actual "
                           @"%02x%02x%02x%02x.",
                           differing, total, first % width, first / width,
                           expectedBytes[first * 4], expectedBytes[first * 4 + 1],
                           expectedBytes[first * 4 + 2], expectedBytes[first * 4 + 3],
                           actualBytes[first * 4], actualBytes[first * 4 + 1],
                           actualBytes[first * 4 + 2], actualBytes[first * 4 + 3]);
}

- (void)waitForDrawable:(PAGXTestMetalLayer*)layer width:(int)width {
  NSTimeInterval deadline = [NSDate date].timeIntervalSinceNow + 5;
  while ([NSDate date].timeIntervalSinceNow < deadline) {
    if (layer.lastDrawable.texture.width == static_cast<NSUInteger>(width)) {
      return;
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  XCTFail(@"Timed out waiting for a %dpx drawable.", width);
}

- (void)testWindowDraw {
  auto scene = [self loadScene];
  auto layer = [self makeLayer:CGSizeMake(TestWidth, TestHeight)];
  auto target = [[PAGXRenderTarget alloc] initWithScene:scene];
  XCTAssertNotNil(target);

  auto firstFrame = [self expectationWithDescription:@"first frame"];
  [target setFirstFrameHandler:^{
    [firstFrame fulfill];
  }];
  [target attachMetalLayer:layer];
  [self waitForExpectations:@[firstFrame] timeout:5];

  [self waitForDrawable:layer width:TestWidth];
  // Let the presentation command buffer complete before reading the drawable back.
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
  auto windowPixels = [self readPixels:layer];
  XCTAssertNotNil(windowPixels);
  auto expectedPixels = [self snapshotPixels:[target snapshotWithSize:CGSizeMake(TestWidth,
                                                                                 TestHeight)]];
  XCTAssertNotNil(expectedPixels);
  auto bytes = static_cast<const uint8_t*>(windowPixels.bytes);
  auto pixel = bytes + (20 * TestWidth + 20) * 4;
  XCTAssertEqualWithAccuracy(pixel[0], 255, 1);
  XCTAssertEqualWithAccuracy(pixel[1], 0, 1);
  XCTAssertEqualWithAccuracy(pixel[2], 0, 1);
  XCTAssertEqualWithAccuracy(pixel[3], 255, 1);
  [self assertPixels:expectedPixels
              actual:windowPixels
               width:TestWidth
              height:TestHeight];
  [target releaseTarget];
}

- (void)testResize {
  auto scene = [self loadScene];
  auto layer = [self makeLayer:CGSizeMake(TestWidth, TestHeight)];
  auto target = [[PAGXRenderTarget alloc] initWithScene:scene];
  XCTAssertNotNil(target);

  auto firstFrame = [self expectationWithDescription:@"first frame"];
  [target setFirstFrameHandler:^{
    [firstFrame fulfill];
  }];
  [target attachMetalLayer:layer];
  [self waitForExpectations:@[firstFrame] timeout:5];
  [self waitForDrawable:layer width:TestWidth];

  [target resize:CGSizeMake(100, 120)];
  [self waitForDrawable:layer width:100];
  XCTAssertEqual(layer.lastDrawable.texture.height, static_cast<NSUInteger>(120));
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
  auto windowPixels = [self readPixels:layer];
  XCTAssertNotNil(windowPixels);
  auto expectedPixels = [self snapshotPixels:[target snapshotWithSize:CGSizeMake(100, 120)]];
  XCTAssertNotNil(expectedPixels);
  auto bytes = static_cast<const uint8_t*>(windowPixels.bytes);
  auto pixel = bytes + (20 * 100 + 20) * 4;
  XCTAssertEqualWithAccuracy(pixel[0], 255, 1);
  XCTAssertEqualWithAccuracy(pixel[1], 0, 1);
  XCTAssertEqualWithAccuracy(pixel[2], 0, 1);
  XCTAssertEqualWithAccuracy(pixel[3], 255, 1);
  [self assertPixels:expectedPixels actual:windowPixels width:100 height:120];
  [target releaseTarget];
}

@end
