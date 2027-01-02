/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2027 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
//  except in compliance with the License. You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
//  Unless required by applicable law or agreed to in writing, software distributed under the
//  License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. See the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#import <TargetConditionals.h>
#import <UIKit/UIKit.h>
#include <cstring>
#include <vector>
#include "base/PAGTest.h"
#include "pag/pag.h"
#import "platform/cocoa/PAGFile.h"
#include "platform/cocoa/private/PixelBufferUtil.h"
#import "platform/ios/PAGDecoder.h"
#import "platform/ios/PAGImageView.h"
#import "platform/ios/PAGSurface.h"
#import "platform/ios/PAGView.h"
#import "platform/ios/private/PAGSurface+Internal.h"
#import "platform/ios/private/PAGSurfaceImpl+Internal.h"
#include "rendering/video/VideoDecoderFactory.h"
#include "tgfx/core/Canvas.h"
#include "tgfx/core/Surface.h"
#include "tgfx/platform/HardwareBuffer.h"
#include "utils/ProjectPath.h"

#if !TARGET_OS_MACCATALYST
#error "This file must be built for Mac Catalyst."
#endif

namespace pag {

static constexpr int SURFACE_SIZE = 16;
static constexpr int VIDEO_SIZE = 360;
static const char* const VIDEO_PATH = "assets/RootLayerVideo.pag";

/**
 * Renders one frame of the video file with its own player, so no decoded frame is shared between
 * calls. Returns an empty vector if any step fails.
 */
static std::vector<uint8_t> RenderVideoFrame(double progress) {
  auto file = PAGFile::Load(ProjectPath::Absolute(VIDEO_PATH));
  auto surface = PAGSurface::MakeOffscreen(VIDEO_SIZE, VIDEO_SIZE);
  if (file == nullptr || surface == nullptr) {
    return {};
  }
  auto player = std::make_shared<PAGPlayer>();
  player->setUseDiskCache(false);
  player->setSurface(surface);
  player->setComposition(file);
  player->setProgress(progress);
  if (!player->flush()) {
    return {};
  }
  std::vector<uint8_t> pixels(VIDEO_SIZE * VIDEO_SIZE * 4);
  if (!surface->readPixels(ColorType::BGRA_8888, AlphaType::Premultiplied, pixels.data(),
                           VIDEO_SIZE * 4)) {
    return {};
  }
  return pixels;
}

static bool HasVisibleContent(const std::vector<uint8_t>& pixels) {
  for (auto value : pixels) {
    if (value != 0) {
      return true;
    }
  }
  return false;
}

/**
 * Posts an application lifecycle notification and gives observers running on background queues time
 * to handle it.
 */
static void PostLifecycleNotification(NSNotificationName name) {
  [[NSNotificationCenter defaultCenter] postNotificationName:name object:nil];
  [NSThread sleepForTimeInterval:0.3];
}

/**
 * Verifies that VideoToolbox decodes video sequences. No software decoder is built for Mac
 * Catalyst, so visible and changing content can only come from the hardware decoder.
 */
PAG_TEST(PAGCatalystTest, HardwareDecoderRendersVideo) {
  @autoreleasepool {
    EXPECT_FALSE(VideoDecoderFactory::HasExternalSoftwareDecoder());
    auto first = RenderVideoFrame(0.2);
    auto second = RenderVideoFrame(0.6);
    ASSERT_FALSE(first.empty());
    EXPECT_TRUE(HasVisibleContent(first));
    EXPECT_TRUE(HasVisibleContent(second));
    EXPECT_NE(first, second);
  }
}

/**
 * Verifies that video sequences keep decoding after the app resigns active, which happens on macOS
 * whenever another app takes focus while the windows of this app are still visible.
 */
PAG_TEST(PAGCatalystTest, VideoKeepsDecodingWhileInactive) {
  @autoreleasepool {
    auto expected = RenderVideoFrame(0.6);
    ASSERT_TRUE(HasVisibleContent(expected));
    PostLifecycleNotification(UIApplicationWillResignActiveNotification);
    auto inactive = RenderVideoFrame(0.6);
    PostLifecycleNotification(UIApplicationDidBecomeActiveNotification);
    EXPECT_EQ(inactive, expected);
  }
}

/**
 * Verifies that rendering into a CVPixelBuffer backed surface is visible to the CPU without a copy.
 */
PAG_TEST(PAGCatalystTest, PixelBufferSurfaceSharesMemory) {
  @autoreleasepool {
    auto pixelBuffer = PixelBufferUtil::Make(SURFACE_SIZE, SURFACE_SIZE);
    ASSERT_TRUE(pixelBuffer != nil);
    auto surface = [::PAGSurface FromCVPixelBuffer:pixelBuffer];
    ASSERT_TRUE(surface != nil);
    EXPECT_EQ([surface getCVPixelBuffer], pixelBuffer);
    auto composition = PAGComposition::Make(SURFACE_SIZE, SURFACE_SIZE);
    auto solid = PAGSolidLayer::Make(1000000, SURFACE_SIZE, SURFACE_SIZE, Red);
    ASSERT_TRUE(composition->addLayer(solid));
    PAGPlayer player = {};
    player.setSurface([surface.surface pagSurface]);
    player.setComposition(composition);
    ASSERT_TRUE(player.flush());
    std::vector<uint8_t> pixels(SURFACE_SIZE * SURFACE_SIZE * 4);
    ASSERT_TRUE([surface copyPixelsTo:pixels.data() rowBytes:SURFACE_SIZE * 4]);
    CVPixelBufferLockBaseAddress(pixelBuffer, kCVPixelBufferLock_ReadOnly);
    auto base = static_cast<const uint8_t*>(CVPixelBufferGetBaseAddress(pixelBuffer));
    auto rowBytes = CVPixelBufferGetBytesPerRow(pixelBuffer);
    const uint8_t expected[] = {0, 0, 255, 255};
    for (int y = 0; y < SURFACE_SIZE; y++) {
      for (int x = 0; x < SURFACE_SIZE; x++) {
        EXPECT_EQ(memcmp(base + y * rowBytes + x * 4, expected, 4), 0);
        EXPECT_EQ(memcmp(pixels.data() + (y * SURFACE_SIZE + x) * 4, expected, 4), 0);
      }
    }
    CVPixelBufferUnlockBaseAddress(pixelBuffer, kCVPixelBufferLock_ReadOnly);
  }
}

/**
 * Verifies that alpha-only hardware buffers, which Mac Catalyst enables like iOS but macOS does
 * not, share memory between the GPU and the CPU.
 */
PAG_TEST(PAGCatalystTest, AlphaOnlyHardwareBufferSharesMemory) {
  auto buffer = tgfx::HardwareBufferAllocate(SURFACE_SIZE, SURFACE_SIZE, true);
  ASSERT_TRUE(buffer != nullptr);
  EXPECT_TRUE(tgfx::HardwareBufferCheck(buffer));
  {
    DeviceLockScope scope;
    ASSERT_TRUE(static_cast<bool>(scope));
    auto context = scope.context();
    auto surface = tgfx::Surface::MakeFrom(context, buffer);
    ASSERT_TRUE(surface != nullptr);
    surface->getCanvas()->clear(tgfx::Color::White());
    context->flushAndSubmit(true);
  }
  auto info = tgfx::HardwareBufferGetInfo(buffer);
  auto pixels = static_cast<const uint8_t*>(tgfx::HardwareBufferLock(buffer));
  ASSERT_TRUE(pixels != nullptr);
  for (int y = 0; y < SURFACE_SIZE; y++) {
    for (int x = 0; x < SURFACE_SIZE; x++) {
      EXPECT_EQ(pixels[static_cast<size_t>(y) * info.rowBytes + static_cast<size_t>(x)], 255);
    }
  }
  tgfx::HardwareBufferUnlock(buffer);
  tgfx::HardwareBufferRelease(buffer);
}

/**
 * Verifies that PAGDecoder, which backs PAGImageView, produces UIKit images and rejects frames out
 * of range.
 */
PAG_TEST(PAGCatalystTest, DecoderProducesImages) {
  @autoreleasepool {
    auto path = ProjectPath::Absolute("assets/like.pag");
    ::PAGFile* file = [::PAGFile Load:[NSString stringWithUTF8String:path.c_str()]];
    ASSERT_TRUE(file != nil);
    ::PAGDecoder* decoder = [::PAGDecoder Make:file];
    ASSERT_TRUE(decoder != nil);
    auto image = [decoder frameAtIndex:[decoder numFrames] / 2];
    ASSERT_TRUE(image != nil);
    EXPECT_EQ(static_cast<NSInteger>(image.size.width), [decoder width]);
    EXPECT_EQ(static_cast<NSInteger>(image.size.height), [decoder height]);
    EXPECT_TRUE([decoder frameAtIndex:[decoder numFrames]] == nil);
    EXPECT_TRUE([::PAGDecoder Make:nil] == nil);
  }
}

/**
 * Verifies that both animation views are driven by the display link and make progress while they
 * are attached to a window of a connected scene.
 */
PAG_TEST(PAGCatalystTest, ViewsPlayInWindow) {
  @autoreleasepool {
    UIWindowScene* scene = nil;
    for (UIScene* connectedScene in [UIApplication sharedApplication].connectedScenes) {
      if ([connectedScene isKindOfClass:[UIWindowScene class]]) {
        scene = (UIWindowScene*)connectedScene;
      }
    }
    ASSERT_TRUE(scene != nil);
    auto window = [[[UIWindow alloc] initWithWindowScene:scene] autorelease];
    window.rootViewController = [[[UIViewController alloc] init] autorelease];
    window.hidden = NO;
    auto path = [NSString stringWithUTF8String:ProjectPath::Absolute("assets/like.pag").c_str()];
    auto view = [[[::PAGView alloc] initWithFrame:CGRectMake(0, 0, 64, 64)] autorelease];
    auto imageView = [[[::PAGImageView alloc] initWithFrame:CGRectMake(64, 0, 64, 64)] autorelease];
    ASSERT_TRUE([view setPath:path]);
    ASSERT_TRUE([imageView setPath:path]);
    [view setRepeatCount:-1];
    [imageView setRepeatCount:-1];
    [window.rootViewController.view addSubview:view];
    [window.rootViewController.view addSubview:imageView];
    [view play];
    [imageView play];
    bool viewAdvanced = false;
    bool imageViewAdvanced = false;
    NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
    while (!(viewAdvanced && imageViewAdvanced) && [deadline timeIntervalSinceNow] > 0) {
      [[NSRunLoop mainRunLoop] runMode:NSDefaultRunLoopMode
                            beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
      viewAdvanced = viewAdvanced || [view currentFrame] > 0;
      imageViewAdvanced =
          imageViewAdvanced || ([imageView currentFrame] > 0 && [imageView currentImage] != nil);
    }
    EXPECT_TRUE(viewAdvanced);
    EXPECT_TRUE(imageViewAdvanced);
    [view stop];
    [imageView pause];
    [view removeFromSuperview];
    [imageView removeFromSuperview];
    window.hidden = YES;
  }
}

}  // namespace pag
