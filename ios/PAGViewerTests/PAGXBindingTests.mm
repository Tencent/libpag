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
#import <UIKit/UIKit.h>
#import <XCTest/XCTest.h>
#import <mach/mach.h>

#import "PAGXFonts.h"
#import "PAGXImage.h"
#import "PAGXRenderTarget.h"
#import "PAGXScene.h"
#import "PAGXViewInternal.h"
#import "PAGXViewModel.h"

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

const uint8_t* PixelAt(NSData* data, int width, int x, int y) {
  return static_cast<const uint8_t*>(data.bytes) + (static_cast<size_t>(y) * width + x) * 4;
}

UIImage* MakeSolidImage(UIColor* color) {
  UIGraphicsImageRendererFormat* format = [UIGraphicsImageRendererFormat defaultFormat];
  format.scale = 1;
  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(4, 4) format:format];
  return [renderer imageWithActions:^(UIGraphicsImageRendererContext* context) {
    [color setFill];
    [context fillRect:CGRectMake(0, 0, 4, 4)];
  }];
}

uint64_t CurrentFootprint() {
  task_vm_info_data_t info = {};
  mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
  if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) !=
      KERN_SUCCESS) {
    return 0;
  }
  return info.phys_footprint;
}

}  // namespace

/**
 * A CAMetalLayer that keeps the last drawable handed to tgfx so the test can read it back after
 * presentation. It also counts the drawables requested, which tells the background test whether
 * the render queue submitted anything.
 */
@interface PAGXTestMetalLayer : CAMetalLayer
@property(strong) id<CAMetalDrawable> lastDrawable;
@property(assign) NSInteger drawableCount;
@end

@implementation PAGXTestMetalLayer

- (id<CAMetalDrawable>)nextDrawable {
  id<CAMetalDrawable> drawable = [super nextDrawable];
  self.lastDrawable = drawable;
  self.drawableCount += 1;
  return drawable;
}

@end

@interface PAGXBindingTests : XCTestCase
@end

@implementation PAGXBindingTests

+ (void)setUp {
  [super setUp];
  NSURL* fontURL = [[NSBundle bundleForClass:[PAGXBindingTests class]]
      URLForResource:@"NotoSansSC-Regular"
       withExtension:@"otf"];
  XCTAssertNotNil(fontURL);
  if (fontURL != nil) {
    XCTAssertTrue([PAGXFonts registerPath:fontURL.path
                                 ttcIndex:0
                                   family:@"Noto Sans CJK SC"
                                    style:@"Regular"]);
  }
}

- (void)setUp {
  [super setUp];
  self.continueAfterFailure = NO;
}

- (PAGXScene*)loadSceneNamed:(NSString*)name width:(CGFloat)width height:(CGFloat)height {
  NSURL* url = [[NSBundle bundleForClass:[PAGXBindingTests class]] URLForResource:name
                                                                    withExtension:@"pagx"];
  XCTAssertNotNil(url);
  auto scene = [PAGXScene sceneWithPath:url.path];
  XCTAssertNotNil(scene);
  XCTAssertEqualWithAccuracy(scene.width, width, 0.5);
  XCTAssertEqualWithAccuracy(scene.height, height, 0.5);
  return scene;
}

- (PAGXScene*)loadScene {
  return [self loadSceneNamed:@"binding" width:TestWidth height:TestHeight];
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

- (void)waitForDrawableCount:(PAGXTestMetalLayer*)layer
                     minimum:(NSInteger)minimum
                     timeout:(NSTimeInterval)timeout {
  NSTimeInterval deadline = [NSDate date].timeIntervalSinceNow + timeout;
  while ([NSDate date].timeIntervalSinceNow < deadline) {
    if (layer.drawableCount >= minimum) {
      return;
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  XCTFail(@"Timed out waiting for %ld drawables.", static_cast<long>(minimum));
}

- (BOOL)awaitDrawCountAbove:(PAGXRenderTarget*)target
                            minimum:(NSInteger)minimum
                            timeout:(NSTimeInterval)timeout {
  NSTimeInterval deadline = [NSDate date].timeIntervalSinceNow + timeout;
  while ([NSDate date].timeIntervalSinceNow < deadline) {
    if (target.drawCount > minimum) {
      return YES;
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  return target.drawCount > minimum;
}

- (void)assertPixels:(NSData*)data
               width:(int)width
                   x:(int)x
                   y:(int)y
                   r:(int)r
                   g:(int)g
                   b:(int)b
                   a:(int)a {
  XCTAssertNotNil(data);
  auto pixel = PixelAt(data, width, x, y);
  XCTAssertEqualWithAccuracy(pixel[0], r, 1, @"Red at (%d, %d).", x, y);
  XCTAssertEqualWithAccuracy(pixel[1], g, 1, @"Green at (%d, %d).", x, y);
  XCTAssertEqualWithAccuracy(pixel[2], b, 1, @"Blue at (%d, %d).", x, y);
  XCTAssertEqualWithAccuracy(pixel[3], a, 1, @"Alpha at (%d, %d).", x, y);
}

- (BOOL)textRegionDiffers:(NSData*)first second:(NSData*)second width:(int)width {
  int firstVisible = 0;
  int secondVisible = 0;
  BOOL differs = NO;
  for (int y = 80; y < 120; y++) {
    for (int x = 0; x < width; x++) {
      auto firstPixel = PixelAt(first, width, x, y);
      auto secondPixel = PixelAt(second, width, x, y);
      if (firstPixel[3] != 0) {
        firstVisible++;
      }
      if (secondPixel[3] != 0) {
        secondVisible++;
      }
      if (ChannelDiff(firstPixel, secondPixel) > 0) {
        differs = YES;
      }
    }
  }
  return firstVisible > 0 && secondVisible > 0 && differs;
}

- (void)assertAlpha:(NSData*)data width:(int)width x:(int)x y:(int)y alpha:(int)alpha {
  XCTAssertNotNil(data);
  auto pixel = PixelAt(data, width, x, y);
  XCTAssertEqualWithAccuracy(pixel[3], alpha, 1, @"Alpha at (%d, %d).", x, y);
}

- (void)testValues {
  // Start from a clean GPU state: the simulator's Metal backend fails to build the offscreen
  // compositing pipeline while a shared window device from an earlier test is still alive.
  [PAGXRenderTarget trimMemory];
  auto scene = [self loadScene];
  auto target = [[PAGXRenderTarget alloc] initWithScene:scene];
  XCTAssertNotNil(target);
  auto initial =
      [self snapshotPixels:[target snapshotWithSize:CGSizeMake(TestWidth, TestHeight)]];
  XCTAssertNotNil(initial);
  [self assertPixels:initial width:TestWidth x:20 y:20 r:255 g:0 b:0 a:255];
  [self assertPixels:initial width:TestWidth x:60 y:20 r:0 g:255 b:0 a:255];
  [self assertPixels:initial width:TestWidth x:100 y:20 r:0 g:0 b:255 a:255];
  [self assertAlpha:initial width:TestWidth x:140 y:20 alpha:0];
  [self assertPixels:initial width:TestWidth x:20 y:60 r:0 g:0 b:255 a:255];

  PAGXViewModel* viewModel = scene.viewModel;
  XCTAssertNotNil(viewModel);
  XCTAssertEqual(viewModel.propertyNames.count, static_cast<NSUInteger>(6));
  XCTAssertEqual([viewModel propertyTypeForName:@"tint"], PAGXValueTypeColor);
  XCTAssertEqual([viewModel propertyTypeForName:@"opacity"], PAGXValueTypeNumber);
  XCTAssertEqual([viewModel propertyTypeForName:@"visible"], PAGXValueTypeBoolean);
  XCTAssertEqual([viewModel propertyTypeForName:@"fired"], PAGXValueTypeTrigger);
  XCTAssertEqual([viewModel propertyTypeForName:@"photo"], PAGXValueTypeImage);
  XCTAssertEqual([viewModel propertyTypeForName:@"title"], PAGXValueTypeString);
  XCTAssertEqual([viewModel propertyTypeForName:@"missing"], static_cast<PAGXValueType>(0));

  XCTAssertFalse([viewModel setString:@"nope" forName:@"tint"]);
  XCTAssertFalse([viewModel setNumber:1 forName:@"missing"]);

  auto redPhoto = [PAGXImage imageWithUIImage:MakeSolidImage(UIColor.redColor)];
  XCTAssertNotNil(redPhoto);
  XCTAssertTrue([viewModel setColorARGB:0xFF00FF00 forName:@"tint"]);
  XCTAssertTrue([viewModel setNumber:0 forName:@"opacity"]);
  XCTAssertTrue([viewModel setBoolean:NO forName:@"visible"]);
  XCTAssertTrue([viewModel setImage:redPhoto forName:@"photo"]);
  XCTAssertTrue([viewModel setString:@"Hello PAGX" forName:@"title"]);
  XCTAssertTrue([viewModel fireTrigger:@"fired"]);

  auto updated =
      [self snapshotPixels:[target snapshotWithSize:CGSizeMake(TestWidth, TestHeight)]];
  XCTAssertNotNil(updated);
  [self assertPixels:updated width:TestWidth x:20 y:20 r:0 g:255 b:0 a:255];
  [self assertAlpha:updated width:TestWidth x:60 y:20 alpha:0];
  [self assertAlpha:updated width:TestWidth x:100 y:20 alpha:0];
  [self assertPixels:updated width:TestWidth x:140 y:20 r:255 g:255 b:0 a:255];
  [self assertPixels:updated width:TestWidth x:20 y:60 r:255 g:0 b:0 a:255];
  XCTAssertTrue([self textRegionDiffers:initial second:updated width:TestWidth]);

  XCTAssertTrue([viewModel resetName:@"tint"]);
  XCTAssertTrue([viewModel resetName:@"opacity"]);
  XCTAssertTrue([viewModel resetName:@"visible"]);
  XCTAssertTrue([viewModel resetName:@"photo"]);
  XCTAssertTrue([viewModel resetName:@"title"]);
  auto reset = [self snapshotPixels:[target snapshotWithSize:CGSizeMake(TestWidth, TestHeight)]];
  XCTAssertNotNil(reset);
  [self assertPixels:reset width:TestWidth x:20 y:20 r:255 g:0 b:0 a:255];
  [self assertPixels:reset width:TestWidth x:60 y:20 r:0 g:255 b:0 a:255];
  [self assertPixels:reset width:TestWidth x:100 y:20 r:0 g:0 b:255 a:255];
  [self assertPixels:reset width:TestWidth x:20 y:60 r:0 g:0 b:255 a:255];
  [target releaseTarget];
}

/**
 * Animated channels written into the exported PAG binary drive the default timeline on the device:
 * a layer moves, turns with rotation.z, fades, and a fill color and a rectangle width change
 * between the start, the middle and the end of the timeline.
 */
- (void)testAnimationChannels {
  NSURL* url = [[NSBundle bundleForClass:[PAGXBindingTests class]] URLForResource:@"channels"
                                                                    withExtension:@"pag"];
  XCTAssertNotNil(url);
  auto scene = [PAGXScene sceneWithPath:url.path];
  XCTAssertNotNil(scene);
  auto target = [[PAGXRenderTarget alloc] initWithScene:scene];
  XCTAssertNotNil(target);
  auto size = CGSizeMake(TestWidth, TestHeight);
  [target setProgress:0];
  auto start = [self snapshotPixels:[target snapshotWithSize:size]];
  [target setProgress:0.5];
  auto middle = [self snapshotPixels:[target snapshotWithSize:size]];
  [target setProgress:1];
  auto end = [self snapshotPixels:[target snapshotWithSize:size]];
  XCTAssertNotNil(start);
  XCTAssertNotNil(middle);
  XCTAssertNotNil(end);

  [self assertPixels:start width:TestWidth x:10 y:10 r:255 g:0 b:0 a:255];
  [self assertAlpha:middle width:TestWidth x:10 y:10 alpha:0];
  [self assertPixels:middle width:TestWidth x:60 y:10 r:255 g:0 b:0 a:255];
  [self assertPixels:end width:TestWidth x:110 y:10 r:255 g:0 b:0 a:255];
  [self assertAlpha:end width:TestWidth x:10 y:10 alpha:0];

  [self assertPixels:start width:TestWidth x:15 y:60 r:0 g:255 b:0 a:255];
  [self assertAlpha:start width:TestWidth x:40 y:35 alpha:0];
  [self assertAlpha:middle width:TestWidth x:15 y:60 alpha:0];
  [self assertAlpha:end width:TestWidth x:15 y:60 alpha:0];
  [self assertPixels:end width:TestWidth x:40 y:35 r:0 g:255 b:0 a:255];

  [self assertPixels:start width:TestWidth x:110 y:50 r:0 g:0 b:255 a:255];
  auto fading = PixelAt(middle, TestWidth, 110, 50)[3];
  XCTAssertTrue(fading > 100 && fading < 160, @"Alpha %d.", fading);
  [self assertAlpha:end width:TestWidth x:110 y:50 alpha:0];

  [self assertPixels:start width:TestWidth x:10 y:120 r:255 g:0 b:0 a:255];
  auto mixed = PixelAt(middle, TestWidth, 10, 120);
  XCTAssertTrue(mixed[0] > 60 && mixed[0] < 200 && mixed[1] > 60 && mixed[1] < 200,
                @"Color %02x%02x%02x.", mixed[0], mixed[1], mixed[2]);
  [self assertPixels:end width:TestWidth x:10 y:120 r:0 g:255 b:0 a:255];

  [self assertAlpha:start width:TestWidth x:90 y:120 alpha:0];
  [self assertPixels:middle width:TestWidth x:90 y:120 r:0 g:0 b:0 a:255];
  [self assertAlpha:middle width:TestWidth x:130 y:120 alpha:0];
  [self assertPixels:end width:TestWidth x:130 y:120 r:0 g:0 b:0 a:255];
  [target releaseTarget];
}

- (void)testHitTest {
  auto scene = [self loadScene];
  auto target = [[PAGXRenderTarget alloc] initWithScene:scene];
  XCTAssertNotNil(target);

  NSArray<PAGXRoleLayer*>* hotspots = [scene layersWithRole:PAGXLayerRoleHotspot];
  XCTAssertEqual(hotspots.count, static_cast<NSUInteger>(1));
  XCTAssertEqualObjects(hotspots[0].layerId, @"buttonHotspot");
  XCTAssertEqual(hotspots[0].role, PAGXLayerRoleHotspot);

  NSArray<PAGXRoleLayer*>* slots = [scene layersWithRole:PAGXLayerRoleSlot];
  XCTAssertEqual(slots.count, static_cast<NSUInteger>(1));
  XCTAssertEqualObjects(slots[0].layerId, @"slotLayer");
  XCTAssertEqual(slots[0].role, PAGXLayerRoleSlot);

  auto hit = [target hitTestHotspotAtPoint:CGPointMake(20, 140)];
  XCTAssertNotNil(hit);
  XCTAssertEqualObjects(hit.layerId, @"buttonHotspot");
  XCTAssertEqual(hit.role, PAGXLayerRoleHotspot);
  XCTAssertNil([target hitTestHotspotAtPoint:CGPointMake(100, 20)]);

  auto bounds = [target globalLayoutBoundsOfLayer:hit];
  XCTAssertEqualWithAccuracy(bounds.origin.x, 0, 0.5);
  XCTAssertEqualWithAccuracy(bounds.origin.y, 120, 0.5);
  XCTAssertEqualWithAccuracy(bounds.size.width, 40, 0.5);
  XCTAssertEqualWithAccuracy(bounds.size.height, 40, 0.5);
  [target releaseTarget];
}

- (void)testSnapshot {
  auto scene = [self loadScene];
  auto target = [[PAGXRenderTarget alloc] initWithScene:scene];
  XCTAssertNotNil(target);
  auto first = [self snapshotPixels:[target snapshotWithSize:CGSizeMake(TestWidth, TestHeight)]];
  auto second = [self snapshotPixels:[target snapshotWithSize:CGSizeMake(TestWidth, TestHeight)]];
  XCTAssertNotNil(first);
  XCTAssertNotNil(second);
  XCTAssertEqualObjects(first, second);
  [self assertPixels:first width:TestWidth x:20 y:140 r:128 g:128 b:128 a:255];
  [self assertPixels:first width:TestWidth x:60 y:140 r:0 g:0 b:0 a:0];

  auto layer = [self makeLayer:CGSizeMake(TestWidth, TestHeight)];
  auto firstFrame = [self expectationWithDescription:@"first frame"];
  [target setFirstFrameHandler:^{
    [firstFrame fulfill];
  }];
  [target attachMetalLayer:layer];
  [self waitForExpectations:@[firstFrame] timeout:5];
  [self waitForDrawable:layer width:TestWidth];
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
  auto windowPixels = [self readPixels:layer];
  XCTAssertNotNil(windowPixels);
  auto expected =
      [self snapshotPixels:[target snapshotWithSize:CGSizeMake(TestWidth, TestHeight)]];
  XCTAssertNotNil(expected);
  [self assertPixels:expected actual:windowPixels width:TestWidth height:TestHeight];
  [target releaseTarget];
}

/**
 * A snapshot taken before the target has a window builds and drops a GPU device of its own. The
 * scene must not keep caches that belong to that device once it renders into another one, or the
 * window and the snapshots after it come out empty.
 */
- (void)testSnapshotAfterDeviceChange {
  // The first target runs a whole window cycle, so the second one reuses the allocations the
  // first one left behind. Without it the second cycle keeps a cache that belongs to a device
  // that is already gone only now and then.
  [PAGXRenderTarget trimMemory];
  auto warmUpScene = [self loadScene];
  auto warmUpTarget = [[PAGXRenderTarget alloc] initWithScene:warmUpScene];
  XCTAssertNotNil(warmUpTarget);
  auto warmUpLayer = [self makeLayer:CGSizeMake(TestWidth, TestHeight)];
  auto warmUpFrame = [self expectationWithDescription:@"warm up first frame"];
  [warmUpTarget setFirstFrameHandler:^{
    [warmUpFrame fulfill];
  }];
  [warmUpTarget attachMetalLayer:warmUpLayer];
  [self waitForExpectations:@[warmUpFrame] timeout:5];
  [self waitForDrawable:warmUpLayer width:TestWidth];
  [warmUpTarget releaseTarget];

  [PAGXRenderTarget trimMemory];
  auto scene = [self loadScene];
  auto target = [[PAGXRenderTarget alloc] initWithScene:scene];
  XCTAssertNotNil(target);
  for (int i = 0; i < 6; i++) {
    auto offscreen =
        [self snapshotPixels:[target snapshotWithSize:CGSizeMake(TestWidth, TestHeight)]];
    XCTAssertNotNil(offscreen);
    [self assertPixels:offscreen width:TestWidth x:20 y:140 r:128 g:128 b:128 a:255];
  }

  auto layer = [self makeLayer:CGSizeMake(TestWidth, TestHeight)];
  auto firstFrame = [self expectationWithDescription:@"first frame"];
  [target setFirstFrameHandler:^{
    [firstFrame fulfill];
  }];
  [target attachMetalLayer:layer];
  [self waitForExpectations:@[firstFrame] timeout:5];
  [self waitForDrawable:layer width:TestWidth];
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
  auto windowPixels = [self readPixels:layer];
  XCTAssertNotNil(windowPixels);
  [self assertPixels:windowPixels width:TestWidth x:20 y:140 r:128 g:128 b:128 a:255];

  auto afterWindow =
      [self snapshotPixels:[target snapshotWithSize:CGSizeMake(TestWidth, TestHeight)]];
  XCTAssertNotNil(afterWindow);
  [self assertPixels:afterWindow width:TestWidth x:20 y:140 r:128 g:128 b:128 a:255];
  [self assertPixels:afterWindow actual:windowPixels width:TestWidth height:TestHeight];
  [target releaseTarget];
}

- (void)testSystemFont {
  XCTAssertTrue([PAGXFonts registerSystemFamily:@"PingFang SC" style:@"Regular"]);
  XCTAssertFalse([PAGXFonts registerSystemFamily:@"No Such PAGX Family" style:@"Regular"]);
}

- (void)testBackground {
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

  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationDidEnterBackgroundNotification
                    object:nil];
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.2]];
  layer.drawableCount = 0;
  [target setDisplayZoom:1.0f offsetX:4 offsetY:0 renderMode:0];
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.5]];
  XCTAssertEqual(layer.drawableCount, static_cast<NSInteger>(0),
                 @"The render queue submitted Metal commands in the background.");

  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationWillEnterForegroundNotification
                    object:nil];
  [self waitForDrawableCount:layer minimum:1 timeout:5];
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
  auto pixels = [self readPixels:layer];
  XCTAssertNotNil(pixels);
  [self assertPixels:pixels width:TestWidth x:20 y:20 r:255 g:0 b:0 a:255];
  [target releaseTarget];
}

- (void)testSharedDeviceManyViews {
  const int smallCount = 50;
  const int wideCount = 5;
  const int total = smallCount + wideCount;
  auto smallScene = [self loadSceneNamed:@"icon_island" width:22 height:22];
  auto wideScene = [self loadSceneNamed:@"wide_island" width:375 height:200];
  NSMutableArray<PAGXRenderTarget*>* targets = [NSMutableArray arrayWithCapacity:total];
  NSMutableArray<PAGXTestMetalLayer*>* layers = [NSMutableArray arrayWithCapacity:total];
  NSMutableArray<XCTestExpectation*>* expectations = [NSMutableArray arrayWithCapacity:total];
  uint64_t before = CurrentFootprint();
  // Earlier cases in this class may have replaced the shared device, so compare against the counts
  // this case starts with instead of the totals of the process.
  NSInteger createdBefore = [PAGXRenderTarget createdDeviceCount];
  NSInteger attachedBefore = [PAGXRenderTarget attachedWindowCount];
  CFTimeInterval start = CACurrentMediaTime();
  for (int i = 0; i < total; i++) {
    BOOL small = i < smallCount;
    auto layer = [self makeLayer:small ? CGSizeMake(22, 22) : CGSizeMake(375, 200)];
    auto target = [[PAGXRenderTarget alloc] initWithScene:small ? smallScene : wideScene];
    XCTAssertNotNil(target);
    auto firstFrame = [self expectationWithDescription:@"first frame"];
    [target setFirstFrameHandler:^{
      [firstFrame fulfill];
    }];
    [target attachMetalLayer:layer];
    [targets addObject:target];
    [layers addObject:layer];
    [expectations addObject:firstFrame];
  }
  [self waitForExpectations:expectations timeout:30];
  NSLog(@"PAGX shared device: every window drew its first frame after %.1f ms.",
        (CACurrentMediaTime() - start) * 1000);
  XCTAssertLessThanOrEqual([PAGXRenderTarget createdDeviceCount] - createdBefore,
                            static_cast<NSInteger>(1), @"More than one shared device was created.");
  XCTAssertEqual([PAGXRenderTarget attachedWindowCount] - attachedBefore,
                 static_cast<NSInteger>(total), @"Not every window is attached.");

  uint64_t after = CurrentFootprint();
  auto delta = after > before ? after - before : 0;
  NSLog(@"PAGX shared device: %d windows, footprint grew by %llu bytes in total, "
        @"%llu bytes per window.",
        total, delta, delta / static_cast<uint64_t>(total));

  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
  auto icon = [self readPixels:layers[0]];
  XCTAssertNotNil(icon);
  [self assertPixels:icon width:22 x:2 y:2 r:255 g:59 b:48 a:255];
  auto wide = [self readPixels:layers[smallCount]];
  XCTAssertNotNil(wide);
  [self assertPixels:wide width:375 x:100 y:80 r:45 g:108 b:223 a:255];
  [self assertPixels:wide width:375 x:10 y:190 r:255 g:255 b:255 a:255];

  for (PAGXRenderTarget* target in targets) {
    [target releaseTarget];
  }
  [PAGXRenderTarget trimMemory];
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.2]];
}

/**
 * Records how long one full-screen scene takes from creating its render target and attaching the
 * window to the first frame. The scene is loaded before the measurement starts, and the first run
 * includes creating the shared device.
 */
- (void)testPerfFirstFrame {
  auto scene = [self loadSceneNamed:@"full_screen" width:375 height:667];
  XCTAssertNotNil(scene);
  const int runs = 5;
  NSMutableArray<NSNumber*>* durations = [NSMutableArray arrayWithCapacity:runs];
  for (int i = 0; i < runs; i++) {
    auto layer = [self makeLayer:CGSizeMake(375, 667)];
    auto firstFrame = [self expectationWithDescription:@"first frame"];
    CFTimeInterval start = CACurrentMediaTime();
    auto target = [[PAGXRenderTarget alloc] initWithScene:scene];
    XCTAssertNotNil(target);
    [target setFirstFrameHandler:^{
      [firstFrame fulfill];
    }];
    [target attachMetalLayer:layer];
    [self waitForExpectations:@[firstFrame] timeout:10];
    [durations addObject:@((CACurrentMediaTime() - start) * 1000)];
    [target releaseTarget];
  }
  NSArray<NSNumber*>* sorted = [durations sortedArrayUsingSelector:@selector(compare:)];
  NSMutableString* message =
      [NSMutableString stringWithString:@"PAGX perf: first frame of a 375x667 scene took"];
  for (NSNumber* duration in durations) {
    [message appendFormat:@" %.2f ms", duration.doubleValue];
  }
  [message appendFormat:@", median %.2f ms.", sorted[runs / 2].doubleValue];
  NSLog(@"%@", message);
}

/**
 * Records the frame time of one full-screen scene that keeps playing: the frames drawn into the
 * window during two seconds after a half-second warm-up.
 */
- (void)testPerfSteadyFrame {
  auto scene = [self loadSceneNamed:@"full_screen" width:375 height:667];
  XCTAssertNotNil(scene);
  auto layer = [self makeLayer:CGSizeMake(375, 667)];
  auto firstFrame = [self expectationWithDescription:@"first frame"];
  auto target = [[PAGXRenderTarget alloc] initWithScene:scene];
  XCTAssertNotNil(target);
  [target setFirstFrameHandler:^{
    [firstFrame fulfill];
  }];
  [target attachMetalLayer:layer];
  [self waitForExpectations:@[firstFrame] timeout:10];
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.5]];
  NSInteger startCount = target.drawCount;
  CFTimeInterval start = CACurrentMediaTime();
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:2.0]];
  CFTimeInterval elapsedMs = (CACurrentMediaTime() - start) * 1000;
  NSInteger frames = target.drawCount - startCount;
  XCTAssertGreaterThan(frames, 0, @"The target stopped drawing frames.");
  NSLog(@"PAGX perf: %ld frames in %.1f ms, %.2f ms per frame.", static_cast<long>(frames),
        elapsedMs, elapsedMs / frames);
  [self waitForDrawable:layer width:375];
  [self assertPixels:[self readPixels:layer] width:375 x:100 y:80 r:45 g:108 b:223 a:255];
  [target releaseTarget];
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

/**
 * Covers a memory warning on a target that is not visible: the window surface is released while the
 * scene stays loaded, and the surface is rebuilt once the target is visible again without
 * reporting a second first frame.
 */
- (void)testMemoryWarningInvisibleTarget {
  auto scene = [self loadScene];
  auto layer = [self makeLayer:CGSizeMake(TestWidth, TestHeight)];
  auto target = [[PAGXRenderTarget alloc] initWithScene:scene];
  XCTAssertNotNil(target);

  __block NSInteger firstFrames = 0;
  auto firstFrame = [self expectationWithDescription:@"first frame"];
  [target setFirstFrameHandler:^{
    firstFrames++;
    [firstFrame fulfill];
  }];
  [target attachMetalLayer:layer];
  [self waitForExpectations:@[firstFrame] timeout:5];
  [self waitForDrawable:layer width:TestWidth];

  NSInteger attachedBefore = [PAGXRenderTarget attachedWindowCount];
  NSInteger drawsBefore = target.drawCount;

  [target setVisible:NO];
  [PAGXRenderTarget trimMemory];
  XCTAssertEqual([PAGXRenderTarget attachedWindowCount], attachedBefore - 1,
                 @"The window surface of the invisible target was not released.");

  // The scene stays loaded: offscreen rendering and the blocking queries still work.
  auto kept = [self snapshotPixels:[target snapshotWithSize:CGSizeMake(TestWidth, TestHeight)]];
  XCTAssertNotNil(kept);
  [self assertPixels:kept width:TestWidth x:20 y:20 r:255 g:0 b:0 a:255];
  auto hit = [target hitTestHotspotAtPoint:CGPointMake(20, 140)];
  XCTAssertNotNil(hit);
  XCTAssertEqualObjects(hit.layerId, @"buttonHotspot");
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
  XCTAssertEqual(target.drawCount, drawsBefore, @"The released target kept drawing.");

  layer.drawableCount = 0;
  [target setVisible:YES];
  [self waitForDrawableCount:layer minimum:1 timeout:5];
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
  XCTAssertEqual([PAGXRenderTarget attachedWindowCount], attachedBefore,
                 @"The window surface was not rebuilt.");
  XCTAssertGreaterThan(target.drawCount, drawsBefore, @"The rebuilt window did not draw.");
  XCTAssertEqual(firstFrames, static_cast<NSInteger>(1), @"The first frame was reported twice.");

  auto expected = [self snapshotPixels:[target snapshotWithSize:CGSizeMake(TestWidth, TestHeight)]];
  XCTAssertNotNil(expected);
  auto windowPixels = [self readPixels:layer];
  XCTAssertNotNil(windowPixels);
  [self assertPixels:expected actual:windowPixels width:TestWidth height:TestHeight];
  [target releaseTarget];
}

/**
 * Covers a memory warning on a target that is visible: its window surface stays attached and it
 * keeps drawing.
 */
- (void)testMemoryWarningVisibleTarget {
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

  NSInteger attachedBefore = [PAGXRenderTarget attachedWindowCount];
  [PAGXRenderTarget trimMemory];
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.2]];
  XCTAssertEqual([PAGXRenderTarget attachedWindowCount], attachedBefore,
                 @"The window surface of a visible target was released.");

  layer.drawableCount = 0;
  [target setDisplayZoom:1.0f offsetX:0 offsetY:0 renderMode:0];
  [self waitForDrawableCount:layer minimum:1 timeout:5];
  [target releaseTarget];
}

/**
 * Covers a target whose view is not visible: it must stop asking for frames, so its timeline
 * holds the position it stopped at and it draws nothing until the view is visible again.
 */
- (void)testHiddenTargetStopsFrames {
  auto scene = [self loadSceneNamed:@"hidden_frames" width:TestWidth height:TestHeight];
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
  XCTAssertTrue([self awaitDrawCountAbove:target minimum:2 timeout:5],
                @"The timeline never advanced.");
  XCTAssertTrue([target testDisplayLinkRunning], @"The target never asked for frames.");

  [target setVisible:NO];
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.2]];
  XCTAssertFalse([target testDisplayLinkRunning],
                 @"The hidden target still asks the system for frames.");
  NSInteger drawsBefore = target.drawCount;
  // The scene state itself has to hold still, so the snapshot is taken offscreen: the window is
  // not drawn while the target is hidden, but a timeline that kept advancing would still move the
  // square in the scene.
  auto stopped = [self snapshotPixels:[target snapshotWithSize:CGSizeMake(TestWidth, TestHeight)]];
  XCTAssertNotNil(stopped);
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:1.0]];
  XCTAssertEqual(target.drawCount, drawsBefore, @"The hidden target kept drawing.");
  auto later = [self snapshotPixels:[target snapshotWithSize:CGSizeMake(TestWidth, TestHeight)]];
  XCTAssertNotNil(later);
  XCTAssertEqualObjects(stopped, later, @"The hidden target kept advancing its timeline.");

  [target setVisible:YES];
  XCTAssertTrue([self awaitDrawCountAbove:target minimum:drawsBefore + 1 timeout:5],
                @"The target did not resume once it was visible again.");
  XCTAssertTrue([target testDisplayLinkRunning],
                @"The visible target does not ask for frames again.");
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
