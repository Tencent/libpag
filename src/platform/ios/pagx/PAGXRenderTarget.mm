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

#import "platform/ios/pagx/PAGXRenderTarget.h"

#ifdef PAG_BUILD_PAGX

#import <TargetConditionals.h>
#if TARGET_OS_IOS
#import <UIKit/UIKit.h>
#endif

#include <atomic>
#include <memory>
#include "PAGXInternal.h"
#include "PAGXRuntime.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGDisplayOptions.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGTimeline.h"
#include "pagx/runtime/Drawable.h"

#ifdef TGFX_USE_METAL
#include "platform/cocoa/pagx/MetalLayerDrawable.h"
#include "tgfx/gpu/metal/MetalDevice.h"
#endif

namespace {

constexpr int64_t QueryTimeoutMilliseconds = 50;
constexpr int64_t SnapshotTimeoutMilliseconds = 5000;

pagx::PAGRenderMode ToRenderMode(int renderMode) {
  switch (renderMode) {
    case 0:
      return pagx::PAGRenderMode::Direct;
    case 2:
      return pagx::PAGRenderMode::Tiled;
    default:
      return pagx::PAGRenderMode::Partial;
  }
}

BOOL RunOnRenderQueueWithTimeout(dispatch_block_t block,
                                 int64_t timeoutMilliseconds = QueryTimeoutMilliseconds) {
  auto& runtime = pagx::PAGXRuntime::Get();
  if (runtime.isRenderQueue()) {
    block();
    return YES;
  }
  dispatch_semaphore_t semaphore = dispatch_semaphore_create(0);
  dispatch_async(runtime.renderQueue(), ^{
    block();
    dispatch_semaphore_signal(semaphore);
  });
  auto timeout = dispatch_time(DISPATCH_TIME_NOW, timeoutMilliseconds * NSEC_PER_MSEC);
  return dispatch_semaphore_wait(semaphore, timeout) == 0;
}

}  // namespace

@class PAGXRenderTarget;

@interface PAGXDisplayLinkProxy : NSObject
@property(nonatomic, weak) PAGXRenderTarget* target;
- (void)onDisplayLink:(CADisplayLink*)link;
@end

@interface PAGXRenderTarget ()
- (void)drawIfNeeded;
- (void)handleDidEnterBackground:(NSNotification*)notification;
- (void)handleDisplayLink:(CADisplayLink*)link;
- (void)handleWillEnterForeground:(NSNotification*)notification;
- (void)startDisplayLink;
- (void)stopDisplayLink;
- (void)asyncDraw;
- (void)releaseWindowSurface;
- (void)attachWindowSurface;
@end

@implementation PAGXRenderTarget {
  std::shared_ptr<pagx::PAGScene> _scene;
  std::shared_ptr<pagx::PAGSurface> _surface;
  std::shared_ptr<pagx::Drawable> _drawable;
  __weak PAGXScene* _sceneWrapper;
  CAMetalLayer* _metalLayer;
  CADisplayLink* _displayLink;
  PAGXDisplayLinkProxy* _displayLinkProxy;
  void (^_firstFrameHandler)(void);
  std::atomic<NSInteger> _drawCount;
  BOOL _playing;
  BOOL _needsDraw;
  BOOL _firstFrameDelivered;
}

- (nullable instancetype)initWithScene:(PAGXScene*)scene {
  self = [super init];
  if (self != nil) {
    auto pagScene = [scene pagScene];
    if (pagScene == nullptr) {
      return nil;
    }
    _scene = pagScene;
    _sceneWrapper = scene;
    _drawCount.store(0);
    [scene addRenderTarget:self];
    _needsDraw = YES;
    // An asset that declares a default timeline plays on its own; a static asset never asks for
    // frames. The view overrides this once the host calls play or pause.
    _playing = pagScene->getDefaultTimeline() != nullptr;
#if TARGET_OS_IOS
    [[NSNotificationCenter defaultCenter] addObserver:self
                                             selector:@selector(handleDidEnterBackground:)
                                                 name:UIApplicationDidEnterBackgroundNotification
                                               object:nil];
    [[NSNotificationCenter defaultCenter] addObserver:self
                                             selector:@selector(handleWillEnterForeground:)
                                                 name:UIApplicationWillEnterForegroundNotification
                                               object:nil];
#endif
  }
  return self;
}

- (NSInteger)drawCount {
  return _drawCount.load();
}

+ (NSInteger)createdDeviceCount {
  return pagx::PAGXRuntime::Get().createdDeviceCount();
}

+ (NSInteger)attachedWindowCount {
  return pagx::PAGXRuntime::Get().attachedWindowCount();
}

+ (void)trimMemory {
  auto queue = pagx::PAGXRuntime::Get().renderQueue();
  auto trim = ^{
    pagx::PAGXRuntime::Get().trimMemory();
  };
  if (pagx::PAGXRuntime::Get().isRenderQueue()) {
    trim();
  } else {
    dispatch_sync(queue, trim);
  }
}

- (void)requestDraw {
  dispatch_async(pagx::PAGXRuntime::Get().renderQueue(), ^{
    _needsDraw = YES;
    [self drawIfNeeded];
  });
}

// Releases the window surface on the render queue. The scene and its values stay loaded, and the
// first frame stays delivered so a rebuilt surface does not report a second first frame.
- (void)releaseWindowSurface {
  auto queue = pagx::PAGXRuntime::Get().renderQueue();
  auto release = ^{
    if (_drawable == nullptr) {
      return;
    }
    _surface = nullptr;
    _drawable = nullptr;
    _needsDraw = YES;
    pagx::PAGXRuntime::Get().releaseDevice();
  };
  if (pagx::PAGXRuntime::Get().isRenderQueue()) {
    release();
  } else {
    dispatch_sync(queue, release);
  }
}

// Rebuilds the window surface for the attached layer and draws the current state into it.
- (void)attachWindowSurface {
#ifdef TGFX_USE_METAL
  CAMetalLayer* layer = _metalLayer;
  if (layer == nil) {
    return;
  }
  auto queue = pagx::PAGXRuntime::Get().renderQueue();
  dispatch_async(queue, ^{
    if (_drawable != nullptr) {
      return;
    }
    auto device = pagx::PAGXRuntime::Get().acquireDevice();
    if (device == nullptr) {
      return;
    }
    auto drawable = pagx::MetalLayerDrawable::MakeFrom(layer, device);
    if (drawable == nullptr) {
      pagx::PAGXRuntime::Get().releaseDevice();
      return;
    }
    drawable->updateSize();
    auto surface = pagx::PAGSurface::MakeFrom(drawable);
    if (surface == nullptr) {
      pagx::PAGXRuntime::Get().releaseDevice();
      return;
    }
    _drawable = drawable;
    _surface = surface;
    _needsDraw = YES;
    [self drawIfNeeded];
    if (_playing) {
      [self startDisplayLink];
    }
  });
#endif
}

// The app leaves the foreground: stop driving frames and give the window surface back, because
// the system kills processes that submit Metal commands in the background.
- (void)handleDidEnterBackground:(NSNotification*)notification {
  (void)notification;
  pagx::PAGXRuntime::Get().setBackgrounded(true);
  [self stopDisplayLink];
  [self releaseWindowSurface];
}

// The app returns to the foreground: rebuild the window surface and redraw the current state.
- (void)handleWillEnterForeground:(NSNotification*)notification {
  (void)notification;
  pagx::PAGXRuntime::Get().setBackgrounded(false);
  [self attachWindowSurface];
  if (_playing) {
    [self startDisplayLink];
  }
  [self requestDraw];
}

- (void)attachMetalLayer:(CAMetalLayer*)layer {
  if (layer == nil) {
    return;
  }
#ifdef TGFX_USE_METAL
  _metalLayer = layer;
  auto queue = pagx::PAGXRuntime::Get().renderQueue();
  dispatch_async(queue, ^{
    if (_drawable != nullptr) {
      _surface = nullptr;
      _drawable = nullptr;
      pagx::PAGXRuntime::Get().releaseDevice();
    }
    auto device = pagx::PAGXRuntime::Get().acquireDevice();
    if (device == nullptr) {
      return;
    }
    auto drawable = pagx::MetalLayerDrawable::MakeFrom(layer, device);
    if (drawable == nullptr) {
      pagx::PAGXRuntime::Get().releaseDevice();
      return;
    }
    drawable->updateSize();
    auto surface = pagx::PAGSurface::MakeFrom(drawable);
    if (surface == nullptr) {
      pagx::PAGXRuntime::Get().releaseDevice();
      return;
    }
    _drawable = drawable;
    _surface = surface;
    _needsDraw = YES;
    _firstFrameDelivered = NO;
    [self drawIfNeeded];
    if (_playing) {
      [self startDisplayLink];
    }
  });
#endif
}

- (void)resize:(CGSize)size {
  if (size.width <= 0 || size.height <= 0) {
    return;
  }
  _metalLayer.drawableSize = size;
  auto queue = pagx::PAGXRuntime::Get().renderQueue();
  dispatch_async(queue, ^{
    if (_drawable == nullptr) {
      return;
    }
    _drawable->updateSize();
    _needsDraw = YES;
    [self drawIfNeeded];
  });
}

- (void)detach {
  [self stopDisplayLink];
  [self releaseWindowSurface];
  _metalLayer = nil;
}

- (void)setDisplayZoom:(float)zoom
               offsetX:(float)offsetX
               offsetY:(float)offsetY
            renderMode:(int)renderMode {
  auto queue = pagx::PAGXRuntime::Get().renderQueue();
  dispatch_async(queue, ^{
    if (_scene == nullptr) {
      return;
    }
    auto options = _scene->getDisplayOptions();
    if (options == nullptr) {
      return;
    }
    options->setZoomScale(zoom);
    options->setContentOffset(offsetX, offsetY);
    options->setRenderMode(ToRenderMode(renderMode));
    _needsDraw = YES;
    [self drawIfNeeded];
  });
}

- (void)setPlaying:(BOOL)playing {
  if (_playing == playing) {
    return;
  }
  _playing = playing;
  if (playing) {
    [self startDisplayLink];
  } else {
    [self stopDisplayLink];
    [self asyncDraw];
  }
}

- (void)setProgress:(double)progress {
  auto queue = pagx::PAGXRuntime::Get().renderQueue();
  dispatch_async(queue, ^{
    if (_scene == nullptr) {
      return;
    }
    auto timeline = _scene->getDefaultTimeline();
    if (timeline == nullptr || timeline->type() != pagx::TimelineType::Animation) {
      return;
    }
    auto animation = std::static_pointer_cast<pagx::PAGAnimation>(timeline);
    double clamped = progress < 0 ? 0 : (progress > 1 ? 1 : progress);
    animation->setCurrentTime(
        static_cast<int64_t>(static_cast<double>(animation->duration()) * clamped));
    animation->apply();
    _needsDraw = YES;
    [self drawIfNeeded];
  });
}

- (CGRect)globalLayoutBoundsOfLayer:(PAGXRoleLayer*)layer {
  if (layer == nil) {
    return CGRectNull;
  }
  auto scene = _scene;
  auto pagLayer = layer.pagLayer;
  __block CGRect rect = CGRectNull;
  auto completed = RunOnRenderQueueWithTimeout(^{
    if (scene == nullptr || pagLayer == nullptr) {
      return;
    }
    auto bounds = scene->getGlobalLayoutBounds(pagLayer);
    if (bounds.isEmpty()) {
      return;
    }
    rect = CGRectMake(bounds.x, bounds.y, bounds.width, bounds.height);
  });
  return completed ? rect : CGRectNull;
}

- (nullable PAGXRoleLayer*)hitTestHotspotAtPoint:(CGPoint)point {
  auto scene = _scene;
  __block PAGXRoleLayer* result = nil;
  auto completed = RunOnRenderQueueWithTimeout(^{
    if (scene == nullptr) {
      return;
    }
    auto layer = scene->hitTestHotspot(static_cast<float>(point.x), static_cast<float>(point.y));
    if (layer != nullptr) {
      result = [PAGXRoleLayer layerWithPagLayer:layer role:PAGXLayerRoleHotspot];
    }
  });
  return completed ? result : nil;
}

- (BOOL)isLayerVisible:(PAGXRoleLayer*)layer {
  if (layer == nil) {
    return NO;
  }
  auto scene = _scene;
  auto pagLayer = layer.pagLayer;
  __block BOOL visible = NO;
  auto completed = RunOnRenderQueueWithTimeout(^{
    if (scene == nullptr || pagLayer == nullptr) {
      return;
    }
    visible = scene->isLayerVisible(pagLayer) ? YES : NO;
  });
  return completed && visible;
}

- (nullable UIImage*)snapshotWithSize:(CGSize)size {
  if (size.width <= 0 || size.height <= 0) {
    return nil;
  }
  if (pagx::PAGXRuntime::Get().isBackgrounded()) {
    return nil;
  }
  auto width = static_cast<int>(size.width);
  auto height = static_cast<int>(size.height);
  auto scene = _scene;
  __block UIImage* image = nil;
  auto completed = RunOnRenderQueueWithTimeout(
      ^{
        if (scene == nullptr) {
          return;
        }
        auto surface = pagx::PAGSurface::MakeOffscreen(width, height);
        if (surface == nullptr) {
          return;
        }
        if (!scene->draw(surface)) {
          return;
        }
        auto rowBytes = static_cast<size_t>(width) * 4;
        auto data = [NSMutableData dataWithLength:rowBytes * static_cast<size_t>(height)];
        if (!surface->readPixels(data.mutableBytes, rowBytes)) {
          return;
        }
        auto colorSpace = CGColorSpaceCreateDeviceRGB();
        auto provider = CGDataProviderCreateWithCFData((__bridge CFDataRef)data);
        if (provider == nullptr) {
          CGColorSpaceRelease(colorSpace);
          return;
        }
        auto cgImage =
            CGImageCreate(static_cast<size_t>(width), static_cast<size_t>(height), 8, 32, rowBytes,
                          colorSpace, kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big,
                          provider, nullptr, false, kCGRenderingIntentDefault);
        CGDataProviderRelease(provider);
        CGColorSpaceRelease(colorSpace);
        if (cgImage == nullptr) {
          return;
        }
        image = [UIImage imageWithCGImage:cgImage];
        CGImageRelease(cgImage);
      },
      SnapshotTimeoutMilliseconds);
  return completed ? image : nil;
}

- (void)setFirstFrameHandler:(nullable void (^)(void))handler {
  _firstFrameHandler = [handler copy];
}

- (void)releaseTarget {
  [self detach];
  PAGXScene* sceneWrapper = _sceneWrapper;
  _sceneWrapper = nil;
  [sceneWrapper removeRenderTarget:self];
  auto queue = pagx::PAGXRuntime::Get().renderQueue();
  auto release = ^{
    _scene = nullptr;
    _firstFrameHandler = nil;
  };
  if (pagx::PAGXRuntime::Get().isRenderQueue()) {
    release();
  } else {
    dispatch_sync(queue, release);
  }
}

- (void)dealloc {
#if TARGET_OS_IOS
  [[NSNotificationCenter defaultCenter] removeObserver:self];
#endif
  PAGXScene* sceneWrapper = _sceneWrapper;
  _sceneWrapper = nil;
  [sceneWrapper removeRenderTarget:self];
  [_displayLink invalidate];
  __block std::shared_ptr<pagx::PAGScene> scene = _scene;
  __block std::shared_ptr<pagx::PAGSurface> surface = _surface;
  __block std::shared_ptr<pagx::Drawable> drawable = _drawable;
  if (scene != nullptr || drawable != nullptr) {
    dispatch_async(pagx::PAGXRuntime::Get().renderQueue(), ^{
      surface.reset();
#ifdef TGFX_USE_METAL
      bool hasDrawable = drawable != nullptr;
#endif
      drawable.reset();
#ifdef TGFX_USE_METAL
      if (hasDrawable) {
        pagx::PAGXRuntime::Get().releaseDevice();
      }
#endif
      scene.reset();
    });
  }
}

- (void)asyncDraw {
  dispatch_async(pagx::PAGXRuntime::Get().renderQueue(), ^{
    [self drawIfNeeded];
  });
}

- (void)drawIfNeeded {
  if (_scene == nullptr || _surface == nullptr) {
    return;
  }
  if (pagx::PAGXRuntime::Get().isBackgrounded()) {
    return;
  }
  if (!_needsDraw && !_scene->hasContentChanged()) {
    return;
  }
  if (!_scene->draw(_surface)) {
    return;
  }
  _drawCount++;
  _needsDraw = NO;
  if (!_firstFrameDelivered) {
    _firstFrameDelivered = YES;
    auto handler = _firstFrameHandler;
    if (handler != nil) {
      dispatch_async(dispatch_get_main_queue(), handler);
    }
  }
}

- (void)handleDisplayLink:(CADisplayLink*)link {
  if (pagx::PAGXRuntime::Get().isBackgrounded()) {
    return;
  }
  auto delta = static_cast<int64_t>(link.duration * 1000000.0);
  dispatch_async(pagx::PAGXRuntime::Get().renderQueue(), ^{
    if (pagx::PAGXRuntime::Get().isBackgrounded()) {
      return;
    }
    if (_scene != nullptr && _surface != nullptr) {
      // PAGScene::advanceAndApply() only drives the animations that play automatically inside
      // compositions; the top-level default timeline has to be advanced by its host. It runs first
      // because the scene derives its time-locked mounts from the default timeline's clock.
      auto timeline = _scene->getDefaultTimeline();
      if (timeline != nullptr) {
        auto scaled = static_cast<int64_t>(static_cast<double>(delta) * _scene->timeStretchRate());
        timeline->advanceAndApply(scaled);
      }
      _scene->advanceAndApply(delta);
    }
    [self drawIfNeeded];
  });
}

- (void)startDisplayLink {
  if (![NSThread isMainThread]) {
    dispatch_async(dispatch_get_main_queue(), ^{
      [self startDisplayLink];
    });
    return;
  }
  if (_displayLink != nil) {
    _displayLink.paused = NO;
    return;
  }
  _displayLinkProxy = [[PAGXDisplayLinkProxy alloc] init];
  _displayLinkProxy.target = self;
  _displayLink = [CADisplayLink displayLinkWithTarget:_displayLinkProxy
                                             selector:@selector(onDisplayLink:)];
  [_displayLink addToRunLoop:[NSRunLoop mainRunLoop] forMode:NSRunLoopCommonModes];
}

- (void)stopDisplayLink {
  if (_displayLink == nil) {
    return;
  }
  if ([NSThread isMainThread]) {
    [_displayLink invalidate];
    _displayLink = nil;
    _displayLinkProxy = nil;
  } else {
    dispatch_async(dispatch_get_main_queue(), ^{
      [self->_displayLink invalidate];
      self->_displayLink = nil;
      self->_displayLinkProxy = nil;
    });
  }
}

@end

@implementation PAGXDisplayLinkProxy

- (void)onDisplayLink:(CADisplayLink*)link {
  auto target = self.target;
  if (target != nil) {
    [target handleDisplayLink:link];
  }
}

@end

#endif  // PAG_BUILD_PAGX
