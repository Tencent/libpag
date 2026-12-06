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

#import <Metal/Metal.h>
#import <XCTest/XCTest.h>

#import "PAGXFonts.h"
#import "PAGXImage.h"
#import "PAGXSpec.h"
#import "PAGXView.h"
#import "PAGXViewInternal.h"

namespace {

constexpr int BasicWidth = 375;
constexpr int BasicHeight = 200;
constexpr int ValuesSize = 160;

int MaxChannelDiff(const uint8_t* first, const uint8_t* second) {
  int result = 0;
  for (int i = 0; i < 4; i++) {
    result = MAX(result, abs(static_cast<int>(first[i]) - static_cast<int>(second[i])));
  }
  return result;
}

}  // namespace

@interface PAGXViewTests : XCTestCase
@property(nonatomic, strong) UIWindow* window;
@property(nonatomic, strong) UIView* hostView;
@end

@implementation PAGXViewTests

+ (void)setUp {
  [super setUp];
  NSURL* fontURL = [[NSBundle bundleForClass:[PAGXViewTests class]] URLForResource:@"NotoSansSC-Regular"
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
  self.window = [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 414, 400)];
  self.window.rootViewController = [[UIViewController alloc] init];
  [self.window makeKeyAndVisible];
  self.hostView = [[UIView alloc] initWithFrame:self.window.bounds];
  [self.window.rootViewController.view addSubview:self.hostView];
}

- (void)tearDown {
  [self.hostView.subviews makeObjectsPerformSelector:@selector(removeFromSuperview)];
  self.window.hidden = YES;
  self.window = nil;
  self.hostView = nil;
  [super tearDown];
}

- (void)testFallbackThenFirstFrame {
  UIImage* fallback = [self imageNamed:@"basic"];
  XCTAssertNotNil(fallback);
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, BasicWidth, BasicHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self basicSpec];
  [view layoutIfNeeded];

  NSData* expected = [self rgbaFromImage:fallback size:CGSizeMake(BasicWidth, BasicHeight)];
  XCTAssertNotNil(expected);
  BOOL sawFallback = NO;
  for (UIView* subview in view.subviews) {
    if ([subview isKindOfClass:[UIImageView class]]) {
      sawFallback = YES;
      XCTAssertFalse(subview.hidden, @"The fallback image is not visible before the first frame.");
      XCTAssertEqualWithAccuracy(subview.frame.size.width, BasicWidth, 0.5);
      XCTAssertEqualWithAccuracy(subview.frame.size.height, BasicHeight, 0.5);
    }
  }
  XCTAssertTrue(sawFallback, @"The view has no fallback image.");

  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  NSData* after = [self awaitDrawable:view];
  XCTAssertNotNil(after);
  [self assertPixels:expected closeTo:after];
  for (UIView* subview in view.subviews) {
    if ([subview isKindOfClass:[UIImageView class]]) {
      XCTAssertTrue(subview.hidden, @"The fallback image is still visible.");
    }
  }
}

- (void)testScaleByWidth {
  for (NSNumber* width in @[ @375, @414, @360 ]) {
    PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, width.doubleValue, 0)];
    view.spec = [self basicSpec];
    CGSize size = [view sizeThatFits:CGSizeMake(width.doubleValue, CGFLOAT_MAX)];
    XCTAssertEqualWithAccuracy(size.height, BasicHeight * width.doubleValue / BasicWidth, 1.0,
                               @"Unexpected height for width %@.", width);
  }
}

- (void)testValuesAllTypes {
  UIImage* fallback = [self imageNamed:@"values"];
  XCTAssertNotNil(fallback);
  UIGraphicsImageRendererFormat* format = [UIGraphicsImageRendererFormat defaultFormat];
  format.scale = 1;
  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(4, 4) format:format];
  UIImage* redImage = [renderer imageWithActions:^(UIGraphicsImageRendererContext* context) {
    [[UIColor redColor] setFill];
    [context fillRect:CGRectMake(0, 0, 4, 4)];
  }];

  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ValuesSize, ValuesSize)];
  view.contentScaleFactor = 1;
  XCTAssertTrue([view setColorARGB:0xFF00FF00 forField:@"tint"]);
  XCTAssertTrue([view setNumber:0 forField:@"opacity"]);
  XCTAssertTrue([view setBoolean:NO forField:@"visible"]);
  XCTAssertTrue([view setImage:[PAGXImage imageWithUIImage:redImage] forField:@"photo"]);
  XCTAssertTrue([view setString:@"Hello PAGX" forField:@"title"]);
  view.spec = [self valuesSpec];

  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  NSData* rendered = [self awaitDrawable:view];
  XCTAssertNotNil(rendered);
  const uint8_t* pixels = static_cast<const uint8_t*>(rendered.bytes);
  [self assertPixel:pixels x:20 y:20 red:0 green:255 blue:0];
  [self assertPixel:pixels x:60 y:20 red:0 green:0 blue:0];
  [self assertPixel:pixels x:100 y:20 red:0 green:0 blue:0];
  [self assertPixel:pixels x:20 y:60 red:255 green:0 blue:0];

  NSData* defaultImage = [self rgbaFromImage:fallback size:CGSizeMake(ValuesSize, ValuesSize)];
  XCTAssertTrue([self visibleCount:rendered top:80 bottom:120] >
                    [self visibleCount:defaultImage top:80 bottom:120],
                @"The string field did not update the text.");
}

- (PAGXSpec*)basicSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"basic.png"
                                             rect:CGRectMake(0, 0, BasicWidth, BasicHeight)];
  return [[PAGXSpec alloc] initWithAsset:@"basic.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(BasicWidth, BasicHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[]
                                   slots:@[]
                             themeFields:@{}
  ];
}

- (PAGXSpec*)valuesSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"values.png"
                                             rect:CGRectMake(0, 0, ValuesSize, ValuesSize)];
  return [[PAGXSpec alloc] initWithAsset:@"values.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(ValuesSize, ValuesSize)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[]
                                   slots:@[]
                             themeFields:@{}
  ];
}

- (UIImage*)imageNamed:(NSString*)name {
  NSURL* url = [[NSBundle bundleForClass:[PAGXViewTests class]] URLForResource:name
                                                                    withExtension:@"png"];
  XCTAssertNotNil(url);
  return [UIImage imageWithContentsOfFile:url.path];
}

- (NSData*)awaitDrawable:(PAGXView*)view {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  NSData* result = nil;
  while ([deadline timeIntervalSinceNow] > 0) {
    result = [self rgbaFromDrawable:[view testLastDrawable]];
    if (result.length >= 4) {
      const uint8_t* pixels = static_cast<const uint8_t*>(result.bytes);
      if (pixels[0] != 0 || pixels[1] != 0 || pixels[2] != 0 || pixels[3] != 0) {
        return result;
      }
    }
    [NSThread sleepForTimeInterval:0.05];
  }
  return result;
}

- (NSData*)rgbaFromDrawable:(id<CAMetalDrawable>)drawable {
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
  id<MTLBuffer> buffer = [device newBufferWithLength:width * height * 4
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
  const uint8_t* source = static_cast<const uint8_t*>(buffer.contents);
  NSMutableData* data = [NSMutableData dataWithLength:width * height * 4];
  uint8_t* target = static_cast<uint8_t*>(data.mutableBytes);
  for (NSUInteger i = 0; i < width * height; i++) {
    target[i * 4] = source[i * 4 + 2];
    target[i * 4 + 1] = source[i * 4 + 1];
    target[i * 4 + 2] = source[i * 4];
    target[i * 4 + 3] = source[i * 4 + 3];
  }
  return data;
}

- (NSData*)rgbaFromImage:(UIImage*)image size:(CGSize)size {
  if (image == nil) {
    return nil;
  }
  NSUInteger width = static_cast<NSUInteger>(size.width);
  NSUInteger height = static_cast<NSUInteger>(size.height);
  NSMutableData* data = [NSMutableData dataWithLength:width * height * 4];
  CGColorSpaceRef colorSpace = CGColorSpaceCreateDeviceRGB();
  CGContextRef context = CGBitmapContextCreate(data.mutableBytes, width, height, 8,
                                               width * 4, colorSpace,
                                               kCGImageAlphaPremultipliedLast |
                                                   kCGBitmapByteOrder32Big);
  CGColorSpaceRelease(colorSpace);
  if (context == nil) {
    return nil;
  }
  UIGraphicsPushContext(context);
  CGContextTranslateCTM(context, 0, size.height);
  CGContextScaleCTM(context, 1, -1);
  [image drawInRect:CGRectMake(0, 0, size.width, size.height)];
  UIGraphicsPopContext();
  CGContextRelease(context);
  return data;
}

- (void)assertPixels:(NSData*)expected closeTo:(NSData*)actual {
  XCTAssertEqual(expected.length, actual.length);
  NSUInteger count = expected.length / 4;
  const uint8_t* first = static_cast<const uint8_t*>(expected.bytes);
  const uint8_t* second = static_cast<const uint8_t*>(actual.bytes);
  NSUInteger differing = 0;
  NSUInteger firstIndex = 0;
  for (NSUInteger i = 0; i < count; i++) {
    if (MaxChannelDiff(first + i * 4, second + i * 4) > 40) {
      if (differing == 0) {
        firstIndex = i;
      }
      differing++;
    }
  }
  XCTAssertTrue(differing <= count * 0.002,
                @"The images differ in %lu of %lu pixels, first at index %lu.", (unsigned long)differing,
                (unsigned long)count, (unsigned long)firstIndex);
}

- (void)assertPixel:(const uint8_t*)pixels
                  x:(int)x
                  y:(int)y
                red:(int)red
              green:(int)green
               blue:(int)blue {
  const uint8_t* pixel = pixels + (static_cast<size_t>(y) * ValuesSize + x) * 4;
  XCTAssertEqualWithAccuracy(pixel[0], red, 2, @"Unexpected red at (%d, %d).", x, y);
  XCTAssertEqualWithAccuracy(pixel[1], green, 2, @"Unexpected green at (%d, %d).", x, y);
  XCTAssertEqualWithAccuracy(pixel[2], blue, 2, @"Unexpected blue at (%d, %d).", x, y);
}

- (NSUInteger)visibleCount:(NSData*)data top:(int)top bottom:(int)bottom {
  const uint8_t* pixels = static_cast<const uint8_t*>(data.bytes);
  NSUInteger count = 0;
  for (int y = top; y < bottom; y++) {
    for (int x = 0; x < ValuesSize; x++) {
      if (pixels[(static_cast<size_t>(y) * ValuesSize + x) * 4 + 3] != 0) {
        count++;
      }
    }
  }
  return count;
}

@end
