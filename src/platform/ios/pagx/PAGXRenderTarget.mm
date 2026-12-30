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
#include <chrono>
#include <memory>
#include <thread>
#include "PAGXInternal.h"
#include "PAGXRuntime.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGDisplayOptions.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGTimeline.h"
#include "pagx/runtime/Drawable.h"
#include "pagx/runtime/PlaybackController.h"
#include "pagx/runtime/SlotVisibilityTracker.h"

static std::atomic<bool> testForceTargetCreationFailure{false};
static std::atomic<int64_t> testFirstFrameDelayMs{0};
static std::atomic<int64_t> testDisplayLinkDurationUs{0};

#ifdef TGFX_USE_METAL
#include "platform/cocoa/pagx/MetalLayerDrawable.h"
#include "tgfx/gpu/metal/MetalDevice.h"
#endif

@class PAGXRenderTarget;

namespace {

constexpr int64_t QueryTimeoutMilliseconds = 50;
constexpr int64_t SnapshotTimeoutMilliseconds = 5000;

// The progress of the default timeline when the target last read it. Must run on the render queue.
double TimelineProgress(const std::shared_ptr<pagx::PAGScene>& scene) {
  if (scene == nullptr) {
    return 0;
  }
  auto timeline = scene->getDefaultTimeline();
  if (timeline == nullptr || timeline->type() != pagx::TimelineType::Animation) {
    return 0;
  }
  auto animation = std::static_pointer_cast<pagx::PAGAnimation>(timeline);
  auto duration = animation->duration();
  if (duration <= 0) {
    return 0;
  }
  return static_cast<double>(animation->currentTime()) / static_cast<double>(duration);
}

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

NSHashTable<PAGXRenderTarget*>* AllTargets() {
  static NSHashTable<PAGXRenderTarget*>* targets = nil;
  static dispatch_once_t onceToken;
  dispatch_once(&onceToken, ^{
    targets = [NSHashTable weakObjectsHashTable];
  });
  return targets;
}

void RegisterTarget(PAGXRenderTarget* target) {
  if (target == nil) {
    return;
  }
  @synchronized(AllTargets()) {
    [AllTargets() addObject:target];
  }
}

void UnregisterTarget(PAGXRenderTarget* target) {
  if (target == nil) {
    return;
  }
  @synchronized(AllTargets()) {
    [AllTargets() removeObject:target];
  }
}

NSArray<PAGXRenderTarget*>* AllTargetsSnapshot() {
  @synchronized(AllTargets()) {
    return AllTargets().allObjects;
  }
}

}  // namespace

@interface PAGXDisplayLinkProxy : NSObject
@property(nonatomic, weak) PAGXRenderTarget* target;
- (void)onDisplayLink:(CADisplayLink*)link;
@end

@interface PAGXRenderTarget ()
- (void)applyDisplay;
- (void)drawIfNeeded;
- (void)drawWithContentChanged:(BOOL)contentChanged;
- (void)handleDidEnterBackground:(NSNotification*)notification;
- (void)handleDisplayLink:(CADisplayLink*)link;
- (void)handleWillEnterForeground:(NSNotification*)notification;
- (void)startDisplayLink;
- (void)stopDisplayLink;
- (void)asyncDraw;
- (void)releaseWindowSurface;
- (void)attachWindowSurface;
- (void)releaseWindowSurfaceIfInvisible;
- (void)notifyWindowFailure;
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
  void (^_windowFailureHandler)(void);
  void (^_drawHandler)(void);
  void (^_playbackEndHandler)(void);
  void (^_slotVisibilityHandler)(NSDictionary<NSString*, NSNumber*>*);
  pagx::PlaybackController _playback;
  pagx::SlotVisibilityTracker _slotVisibility;
  NSHashTable<PAGXRenderTarget*>* _siblingTargets;
  __weak PAGXRenderTarget* _driver;
  std::atomic<NSInteger> _drawCount;
  float _zoom;
  float _offsetX;
  float _offsetY;
  int _renderMode;
  BOOL _hasDisplay;
  BOOL _advances;
  BOOL _playing;
  BOOL _needsDraw;
  BOOL _drawPending;
  BOOL _firstFrameDelivered;
  double _firstFrameProgress;
  double _firstAdvanceProgress;
  BOOL _advancedSinceFirstFrame;
  // The timestamp of the previous display link tick, or 0 when the link has just started. Only
  // touched on the main thread.
  CFTimeInterval _lastTickTimestamp;
  // Whether the view that owns this target is visible. A target that is not visible neither
  // advances nor draws, and a memory warning releases its window surface and keeps its scene. The
  // flag is written as soon as the view reports it, so frames that are already queued on the render
  // queue see it without waiting for their turn.
  std::atomic<bool> _visible;
  // Set while the window surface is released by a memory warning and waits to be rebuilt.
  BOOL _windowReleased;
}

- (nullable instancetype)initWithScene:(PAGXScene*)scene {
  self = [super init];
  if (self != nil) {
    if (testForceTargetCreationFailure.load()) {
      return nil;
    }
    auto pagScene = [scene pagScene];
    if (pagScene == nullptr) {
      return nil;
    }
    _scene = pagScene;
    _sceneWrapper = scene;
    _drawCount.store(0);
    [scene addRenderTarget:self];
    _needsDraw = YES;
    _drawPending = YES;
    _advances = YES;
    _zoom = 1;
    _renderMode = 1;
    _siblingTargets = [NSHashTable weakObjectsHashTable];
    _visible.store(true);
    _windowReleased = NO;
    _firstFrameProgress = -1;
    _firstAdvanceProgress = -1;
    RegisterTarget(self);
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
    for (PAGXRenderTarget* target in AllTargetsSnapshot()) {
      [target releaseWindowSurfaceIfInvisible];
    }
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
    self->_needsDraw = YES;
    [self drawIfNeeded];
  });
}

// Writes the display state of the target into the scene. Several targets may draw the same scene
// into different windows, so every draw and every query applies its own state first instead of
// relying on whatever another target left behind. A target that was never given a display state
// leaves the options of the scene alone.
- (void)applyDisplay {
  if (_scene == nullptr || !_hasDisplay) {
    return;
  }
  auto options = _scene->getDisplayOptions();
  if (options == nullptr) {
    return;
  }
  options->setZoomScale(_zoom);
  options->setContentOffset(_offsetX, _offsetY);
  options->setRenderMode(ToRenderMode(_renderMode));
}

// Releases the window surface on the render queue. The scene and its values stay loaded, and the
// first frame stays delivered so a rebuilt surface does not report a second first frame.
- (void)releaseWindowSurface {
  auto queue = pagx::PAGXRuntime::Get().renderQueue();
  auto release = ^{
    if (self->_drawable == nullptr) {
      return;
    }
    self->_surface = nullptr;
    self->_drawable = nullptr;
    self->_needsDraw = YES;
    self->_drawPending = YES;
    pagx::PAGXRuntime::Get().releaseDevice();
  };
  if (pagx::PAGXRuntime::Get().isRenderQueue()) {
    release();
  } else {
    dispatch_sync(queue, release);
  }
}

// Releases the window surface of a target that is not visible, keeping the scene and its values.
// Must be called on the render queue.
- (void)releaseWindowSurfaceIfInvisible {
  if (_visible || _windowReleased || _drawable == nullptr) {
    return;
  }
  _windowReleased = YES;
  [self releaseWindowSurface];
}

// Tells the target whether the view that owns it is visible. A target that is not visible neither
// advances nor draws, and a memory warning also releases its window surface and keeps its scene.
// The surface is rebuilt when the target becomes visible again, without reporting a second first
// frame.
- (void)setVisible:(BOOL)visible {
  // Frames that are already queued on the render queue must see the new state, so the flag is
  // written before the work is posted.
  _visible.store(visible);
  if (!visible) {
    // A target that is not visible needs no frames at all, so it stops asking the system for
    // them instead of waking up on every refresh.
    [self stopDisplayLink];
  }
  auto queue = pagx::PAGXRuntime::Get().renderQueue();
  dispatch_async(queue, ^{
    if (!visible) {
      return;
    }
    if (self->_windowReleased) {
      self->_windowReleased = NO;
      [self attachWindowSurface];
      return;
    }
    // The target stopped asking for frames while it was hidden, so the first frame after it comes
    // back has to be requested here.
    self->_needsDraw = YES;
    [self drawIfNeeded];
    if (self->_advances && self->_playing) {
      [self startDisplayLink];
    }
  });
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
      [self notifyWindowFailure];
      return;
    }
    auto drawable = pagx::MetalLayerDrawable::MakeFrom(layer, device);
    if (drawable == nullptr) {
      pagx::PAGXRuntime::Get().releaseDevice();
      [self notifyWindowFailure];
      return;
    }
    drawable->updateSize();
    auto surface = pagx::PAGSurface::MakeFrom(drawable);
    if (surface == nullptr) {
      pagx::PAGXRuntime::Get().releaseDevice();
      [self notifyWindowFailure];
      return;
    }
    self->_drawable = drawable;
    self->_surface = surface;
    self->_needsDraw = YES;
    self->_drawPending = YES;
    [self drawIfNeeded];
    if (self->_playing) {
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
      [self notifyWindowFailure];
      return;
    }
    auto drawable = pagx::MetalLayerDrawable::MakeFrom(layer, device);
    if (drawable == nullptr) {
      pagx::PAGXRuntime::Get().releaseDevice();
      [self notifyWindowFailure];
      return;
    }
    drawable->updateSize();
    auto surface = pagx::PAGSurface::MakeFrom(drawable);
    if (surface == nullptr) {
      pagx::PAGXRuntime::Get().releaseDevice();
      [self notifyWindowFailure];
      return;
    }
    self->_drawable = drawable;
    self->_surface = surface;
    self->_needsDraw = YES;
    self->_drawPending = YES;
    self->_firstFrameDelivered = NO;
    self->_firstFrameProgress = -1;
    self->_firstAdvanceProgress = -1;
    self->_advancedSinceFirstFrame = NO;
    [self drawIfNeeded];
    if (self->_playing) {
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
    if (self->_drawable == nullptr) {
      return;
    }
    self->_drawable->updateSize();
    self->_needsDraw = YES;
    self->_drawPending = YES;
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
    if (self->_scene == nullptr) {
      return;
    }
    self->_zoom = zoom;
    self->_offsetX = offsetX;
    self->_offsetY = offsetY;
    self->_renderMode = renderMode;
    self->_hasDisplay = YES;
    [self applyDisplay];
    self->_needsDraw = YES;
    self->_drawPending = YES;
    [self drawIfNeeded];
  });
}

- (void)setAdvancesScene:(BOOL)advances {
  auto queue = pagx::PAGXRuntime::Get().renderQueue();
  dispatch_async(queue, ^{
    self->_advances = advances;
    if (!advances) {
      // Only the target that advances the scene owns its clock; the others follow the frames it
      // drives.
      self->_playing = NO;
      [self stopDisplayLink];
    }
  });
}

- (void)setSiblingTargets:(NSArray<PAGXRenderTarget*>*)targets {
  auto queue = pagx::PAGXRuntime::Get().renderQueue();
  dispatch_async(queue, ^{
    [self->_siblingTargets removeAllObjects];
    for (PAGXRenderTarget* target in targets) {
      if (target == self) {
        continue;
      }
      [self->_siblingTargets addObject:target];
      target->_driver = self;
    }
  });
}

- (void)setPlaying:(BOOL)playing {
  if (!_advances || _playing == playing) {
    return;
  }
  _playing = playing;
  if (playing) {
    [self startDisplayLink];
  } else {
    [self stopDisplayLink];
    [self asyncDraw];
  }
  if (playing) {
    auto queue = pagx::PAGXRuntime::Get().renderQueue();
    dispatch_async(queue, ^{
      if (!self->_playback.ended()) {
        return;
      }
      // Playing a timeline that already reached its end starts it over from the first frame.
      self->_playback.restart(self->_scene);
      self->_needsDraw = YES;
      [self drawIfNeeded];
    });
  }
}

- (void)setRepeatCount:(NSInteger)repeatCount {
  auto queue = pagx::PAGXRuntime::Get().renderQueue();
  dispatch_async(queue, ^{
    self->_playback.setRepeatCount(static_cast<int>(repeatCount));
    [self drawIfNeeded];
  });
}

- (void)setPlaybackEndHandler:(nullable void (^)(void))handler {
  _playbackEndHandler = [handler copy];
}

- (void)setProgress:(double)progress {
  auto queue = pagx::PAGXRuntime::Get().renderQueue();
  dispatch_async(queue, ^{
    if (self->_scene == nullptr) {
      return;
    }
    auto timeline = self->_scene->getDefaultTimeline();
    if (timeline == nullptr || timeline->type() != pagx::TimelineType::Animation) {
      return;
    }
    auto animation = std::static_pointer_cast<pagx::PAGAnimation>(timeline);
    double clamped = progress < 0 ? 0 : (progress > 1 ? 1 : progress);
    animation->setCurrentTime(
        static_cast<int64_t>(static_cast<double>(animation->duration()) * clamped));
    animation->apply();
    self->_needsDraw = YES;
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
    [self applyDisplay];
    auto bounds = scene->getGlobalLayoutBounds(pagLayer);
    if (bounds.isEmpty()) {
      return;
    }
    rect = CGRectMake(bounds.x, bounds.y, bounds.width, bounds.height);
  });
  return completed ? rect : CGRectNull;
}

- (CGRect)globalLayoutBoundsOfLayer:(PAGXRoleLayer*)layer
                               zoom:(float)zoom
                            offsetX:(float)offsetX
                            offsetY:(float)offsetY {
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
    auto options = scene->getDisplayOptions();
    if (options == nullptr) {
      return;
    }
    auto previousZoom = options->getZoomScale();
    auto previousOffset = options->getContentOffset();
    auto previousMode = options->getRenderMode();
    options->setZoomScale(zoom);
    options->setContentOffset(offsetX, offsetY);
    auto bounds = scene->getGlobalLayoutBounds(pagLayer);
    options->setZoomScale(previousZoom);
    options->setContentOffset(previousOffset.x, previousOffset.y);
    options->setRenderMode(previousMode);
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
    [self applyDisplay];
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
        [self applyDisplay];
        image = [self renderSceneToImage:scene width:width height:height];
      },
      SnapshotTimeoutMilliseconds);
  return completed ? image : nil;
}

- (nullable UIImage*)snapshotWithSize:(CGSize)size
                                 zoom:(float)zoom
                              offsetX:(float)offsetX
                              offsetY:(float)offsetY {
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
        auto options = scene->getDisplayOptions();
        if (options == nullptr) {
          return;
        }
        auto previousZoom = options->getZoomScale();
        auto previousOffset = options->getContentOffset();
        auto previousMode = options->getRenderMode();
        options->setZoomScale(zoom);
        options->setContentOffset(offsetX, offsetY);
        image = [self renderSceneToImage:scene width:width height:height];
        options->setZoomScale(previousZoom);
        options->setContentOffset(previousOffset.x, previousOffset.y);
        options->setRenderMode(previousMode);
      },
      SnapshotTimeoutMilliseconds);
  return completed ? image : nil;
}

- (nullable UIImage*)renderSceneToImage:(std::shared_ptr<pagx::PAGScene>)scene
                                  width:(int)width
                                 height:(int)height {
  auto surface = pagx::PAGSurface::MakeOffscreen(width, height);
  if (surface == nullptr) {
    return nil;
  }
  if (!scene->draw(surface)) {
    return nil;
  }
  auto rowBytes = static_cast<size_t>(width) * 4;
  auto data = [NSMutableData dataWithLength:rowBytes * static_cast<size_t>(height)];
  if (!surface->readPixels(data.mutableBytes, rowBytes)) {
    return nil;
  }
  auto colorSpace = CGColorSpaceCreateDeviceRGB();
  auto provider = CGDataProviderCreateWithCFData((__bridge CFDataRef)data);
  if (provider == nullptr) {
    CGColorSpaceRelease(colorSpace);
    return nil;
  }
  auto cgImage =
      CGImageCreate(static_cast<size_t>(width), static_cast<size_t>(height), 8, 32, rowBytes,
                    colorSpace, kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big, provider,
                    nullptr, false, kCGRenderingIntentDefault);
  CGDataProviderRelease(provider);
  CGColorSpaceRelease(colorSpace);
  if (cgImage == nullptr) {
    return nil;
  }
  UIImage* image = [UIImage imageWithCGImage:cgImage];
  CGImageRelease(cgImage);
  return image;
}

- (void)setFirstFrameHandler:(nullable void (^)(void))handler {
  _firstFrameHandler = [handler copy];
}

- (void)setWindowFailureHandler:(nullable void (^)(void))handler {
  _windowFailureHandler = [handler copy];
}

- (void)notifyWindowFailure {
  auto handler = _windowFailureHandler;
  if (handler == nil) {
    return;
  }
  dispatch_async(dispatch_get_main_queue(), handler);
}

+ (void)testSetForceGPUUnavailable:(BOOL)force {
  pagx::PAGXRuntime::Get().setTestForceDeviceFailure(force);
}

+ (void)testSetForceTargetCreationFailure:(BOOL)force {
  testForceTargetCreationFailure.store(force);
}

+ (void)testSetFirstFrameDelay:(NSTimeInterval)seconds {
  auto milliseconds = static_cast<int64_t>(seconds * 1000);
  testFirstFrameDelayMs.store(milliseconds > 0 ? milliseconds : 0);
}

+ (void)testSetDisplayLinkDuration:(NSTimeInterval)seconds {
  auto microseconds = static_cast<int64_t>(seconds * 1000000.0);
  testDisplayLinkDurationUs.store(microseconds > 0 ? microseconds : 0);
}

+ (NSTimeInterval)testFirstFrameDelay {
  return static_cast<NSTimeInterval>(testFirstFrameDelayMs.load()) / 1000.0;
}

- (double)testFirstFrameProgress {
  __block double progress = -1;
  auto scene = _scene;
  RunOnRenderQueueWithTimeout(^{
    progress = TimelineProgress(scene);
  });
  if (_firstFrameDelivered) {
    progress = _firstFrameProgress;
  }
  return progress;
}

- (double)testFirstAdvanceProgress {
  return _firstAdvanceProgress;
}

- (void)setDrawHandler:(nullable void (^)(void))handler {
  _drawHandler = [handler copy];
}

- (void)setSlotVisibilityHandler:
    (nullable void (^)(NSDictionary<NSString*, NSNumber*>* changes))handler {
  _slotVisibilityHandler = [handler copy];
}

- (void)releaseTarget {
  [self detach];
  UnregisterTarget(self);
  PAGXScene* sceneWrapper = _sceneWrapper;
  _sceneWrapper = nil;
  [sceneWrapper removeRenderTarget:self];
  auto queue = pagx::PAGXRuntime::Get().renderQueue();
  auto release = ^{
    self->_scene = nullptr;
    self->_firstFrameHandler = nil;
    self->_drawHandler = nil;
    self->_slotVisibilityHandler = nil;
    [self->_siblingTargets removeAllObjects];
  };
  if (pagx::PAGXRuntime::Get().isRenderQueue()) {
    release();
  } else {
    dispatch_sync(queue, release);
  }
}

- (void)dealloc {
  UnregisterTarget(self);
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

// Draws every window of the scene this target belongs to. The content change is sampled once
// before the first draw, so a window that draws after another one still sees the change.
- (void)drawIfNeeded {
  PAGXRenderTarget* driver = _driver;
  if (driver != nil && driver != self) {
    [driver drawIfNeeded];
    return;
  }
  BOOL contentChanged = _scene != nullptr && _scene->hasContentChanged();
  [self drawWithContentChanged:contentChanged];
  for (PAGXRenderTarget* sibling in _siblingTargets) {
    [sibling drawWithContentChanged:contentChanged];
  }
}

- (void)drawWithContentChanged:(BOOL)contentChanged {
  if (_scene == nullptr || _surface == nullptr) {
    return;
  }
  if (pagx::PAGXRuntime::Get().isBackgrounded() || !_visible) {
    return;
  }
  if (!_needsDraw && !_drawPending && !contentChanged) {
    return;
  }
  [self applyDisplay];
  if (!_firstFrameDelivered) {
    auto delay = testFirstFrameDelayMs.load();
    if (delay > 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(delay));
    }
  }
  if (!_scene->draw(_surface)) {
    return;
  }
  _drawCount++;
  _needsDraw = NO;
  if (_drawPending) {
    _drawPending = NO;
    auto handler = _drawHandler;
    if (handler != nil) {
      dispatch_async(dispatch_get_main_queue(), handler);
    }
  }
  if (!_firstFrameDelivered) {
    _firstFrameDelivered = YES;
    _firstFrameProgress = TimelineProgress(_scene);
    auto handler = _firstFrameHandler;
    if (handler != nil) {
      dispatch_async(dispatch_get_main_queue(), handler);
    }
  }
  // Only the target that advances the scene samples the slot layers, so that several windows of
  // one scene report a change once.
  if (_advances) {
    std::vector<pagx::SlotVisibilityChange> changes = {};
    if (_slotVisibility.collectChanges(_scene.get(), &changes)) {
      auto handler = _slotVisibilityHandler;
      if (handler != nil) {
        NSMutableDictionary<NSString*, NSNumber*>* result = [NSMutableDictionary dictionary];
        for (const auto& change : changes) {
          NSString* layerId = [NSString stringWithUTF8String:change.layerId.c_str()];
          if (layerId != nil) {
            result[layerId] = @(change.visible);
          }
        }
        dispatch_async(dispatch_get_main_queue(), ^{
          handler(result);
        });
      }
    }
  }
}

- (void)handleDisplayLink:(CADisplayLink*)link {
  if (pagx::PAGXRuntime::Get().isBackgrounded()) {
    _lastTickTimestamp = 0;
    return;
  }
  // A render-queue task that saw the target playing can start the link after the host paused it,
  // because the start hops back to the main thread. The link only exists to play, so a link that
  // ticks while the target is paused stops itself instead of advancing the timeline.
  if (!_playing) {
    [self stopDisplayLink];
    return;
  }
  auto frameDuration = static_cast<int64_t>(link.duration * 1000000.0);
  auto testDuration = testDisplayLinkDurationUs.load();
  if (testDuration > 0) {
    frameDuration = testDuration;
  }
  // The timeline follows the real time between ticks rather than link.duration: on a ProMotion
  // display the link can report the duration of a faster refresh rate than the one it actually
  // ticks at (1/120 s while it ticks at 60 Hz right after launch), which would play at half speed.
  auto delta = frameDuration;
  if (_lastTickTimestamp > 0 && link.timestamp > _lastTickTimestamp) {
    delta = static_cast<int64_t>((link.timestamp - _lastTickTimestamp) * 1000000.0);
  }
  _lastTickTimestamp = link.timestamp;
  dispatch_async(pagx::PAGXRuntime::Get().renderQueue(), ^{
    if (pagx::PAGXRuntime::Get().isBackgrounded() || !self->_visible) {
      return;
    }
    // The clock of the default timeline starts at the first frame: ticks that arrive before that
    // frame has been drawn do not advance the timeline.
    if (self->_advances && self->_scene != nullptr && self->_surface != nullptr &&
        self->_firstFrameDelivered) {
      // The first advance after the first frame is at most one frame interval, so the time the
      // first draw took is not counted as animation time.
      auto advance = delta;
      if (!self->_advancedSinceFirstFrame) {
        self->_advancedSinceFirstFrame = YES;
        if (advance > frameDuration) {
          advance = frameDuration;
        }
      }
      // PAGScene::advanceAndApply() only drives the animations that play automatically inside
      // compositions; the top-level default timeline has to be advanced by its host. It runs first
      // because the scene derives its time-locked mounts from the default timeline's clock.
      auto scaled =
          static_cast<int64_t>(static_cast<double>(advance) * self->_scene->timeStretchRate());
      auto ended = self->_playback.advanceTimeline(self->_scene, scaled);
      self->_scene->advanceAndApply(advance);
      if (self->_firstAdvanceProgress < 0) {
        self->_firstAdvanceProgress = TimelineProgress(self->_scene);
      }
      if (ended) {
        // The timeline holds its last frame, so no further frame is needed until the host plays it
        // again.
        self->_playing = NO;
        [self drawIfNeeded];
        [self stopDisplayLink];
        [self notifyPlaybackEnd];
        return;
      }
    }
    [self drawIfNeeded];
  });
}

- (void)notifyPlaybackEnd {
  void (^handler)(void) = _playbackEndHandler;
  if (handler == nil) {
    return;
  }
  dispatch_async(dispatch_get_main_queue(), ^{
    handler();
  });
}

- (void)startDisplayLink {
  if (!_advances) {
    return;
  }
  if (![NSThread isMainThread]) {
    dispatch_async(dispatch_get_main_queue(), ^{
      [self startDisplayLink];
    });
    return;
  }
  if (_displayLink != nil) {
    if (_displayLink.paused) {
      _lastTickTimestamp = 0;
      _displayLink.paused = NO;
    }
    return;
  }
  _lastTickTimestamp = 0;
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
    _lastTickTimestamp = 0;
  } else {
    dispatch_async(dispatch_get_main_queue(), ^{
      self->_lastTickTimestamp = 0;
      [self->_displayLink invalidate];
      self->_displayLink = nil;
      self->_displayLinkProxy = nil;
    });
  }
}

// The display link only lives on the main thread, so the answer is read there as well.
- (BOOL)testDisplayLinkRunning {
  if ([NSThread isMainThread]) {
    return _displayLink != nil;
  }
  __block BOOL running = NO;
  dispatch_sync(dispatch_get_main_queue(), ^{
    running = self->_displayLink != nil;
  });
  return running;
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
