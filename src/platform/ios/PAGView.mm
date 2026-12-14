/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2021 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
//  except in compliance with the License. You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
//  unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef GLES_SILENCE_DEPRECATION
#define GLES_SILENCE_DEPRECATION 1
#endif
#import "PAGView.h"

#include <atomic>
#include <mutex>

#import "PAGPlayer.h"
#import "PAGSurface.h"
#import "platform/cocoa/private/PAGAnimator.h"
#import "platform/cocoa/private/PAGAnimatorListenerProxy.h"
#include "platform/cocoa/private/PAGViewSurface.h"

@interface PAGView () <PAGAnimatorUpdater, PAGViewAnimatorForwarder>
@end

@implementation PAGView {
  PAGPlayer* pagPlayer;
  PAGSurface* pagSurface;
  NSString* filePath;
  PAGAnimator* animator;
  PAGAnimatorListenerProxy* animatorListenerProxy;
  BOOL _isVisible;
  std::mutex lock;
  NSHashTable* listeners;
  std::mutex listenerLock;
  std::atomic<int64_t> _cachedDuration;
  BOOL _windowSizeUpdateScheduled;
}

- (instancetype)initWithFrame:(CGRect)frame {
  if (self = [super initWithFrame:frame]) {
    [self initPAG];
  }
  return self;
}

- (void)initPAG {
  _isVisible = FALSE;
  _cachedDuration.store(0);
  _windowSizeUpdateScheduled = NO;
  filePath = nil;
  self.contentScaleFactor = [UIScreen mainScreen].scale;
  self.backgroundColor = [UIColor clearColor];
  pagPlayer = [[PAGPlayer alloc] init];
  animator = [[PAGAnimator alloc] initWithUpdater:(id<PAGAnimatorUpdater>)self];
  listeners = [[NSHashTable weakObjectsHashTable] retain];
  animatorListenerProxy = [[PAGAnimatorListenerProxy alloc] initWithForwarder:self];
  [animator addListener:animatorListenerProxy];
  [[NSNotificationCenter defaultCenter] addObserver:self
                                           selector:@selector(applicationDidBecomeActive:)
                                               name:UIApplicationDidBecomeActiveNotification
                                             object:nil];
  [[NSNotificationCenter defaultCenter] addObserver:self
                                           selector:@selector(applicationDidReceiveMemoryWarning:)
                                               name:UIApplicationDidReceiveMemoryWarningNotification
                                             object:nil];
  pag::cocoa::PAGViewSurface::ObserveSurfacePrepared(self, @selector(onAsyncSurfacePrepared:));
}

- (void)dealloc {
  [animator cancel];
  {
    auto autoLock = pag::cocoa::PAGViewSurface::Lock(lock);
    [pagPlayer release];
    pagPlayer = nil;
    [pagSurface release];
    pagSurface = nil;
  }
  [animator release];
  [animatorListenerProxy release];
  [filePath release];
  [listeners release];
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  [super dealloc];
}

+ (Class)layerClass {
  return pag::cocoa::PAGViewSurface::LayerClass();
}

- (void)refreshSurfaceSize {
  if (pagSurface == nil) {
    return;
  }
  auto autoLock = pag::cocoa::PAGViewSurface::Lock(lock);
  pag::cocoa::PAGViewSurface::UpdateSize(self, pagSurface);
}

- (void)setBounds:(CGRect)bounds {
  CGRect oldBounds = self.bounds;
  [super setBounds:bounds];
  // UIView updates its bounds from within setFrame:, so frame, autoresizing and Auto Layout
  // driven resizes all land here. Overriding setFrame: as well would run the whole update — and
  // take the lock — twice for a single resize.
  if (pagSurface != nil &&
      (oldBounds.size.width != bounds.size.width || oldBounds.size.height != bounds.size.height)) {
    bool fromZero = (oldBounds.size.width == 0 || oldBounds.size.height == 0);
    [self refreshSurfaceSize];
    // [animator update] must stay outside the lock refreshSurfaceSize takes: in sync mode it
    // re-enters onAnimationFlush: on the same thread, which acquires the same non-recursive
    // mutex and would deadlock.
    if (fromZero) {
      [animator update];
    }
  }
}

- (void)setContentScaleFactor:(CGFloat)scaleFactor {
  CGFloat oldScaleFactor = self.contentScaleFactor;
  [super setContentScaleFactor:scaleFactor];
  if (oldScaleFactor != scaleFactor) {
    [self refreshSurfaceSize];
  }
}

- (void)didMoveToWindow {
  [super didMoveToWindow];
  if (self.window != nil) {
    auto autoLock = pag::cocoa::PAGViewSurface::TryLock(lock);
    if (autoLock.owns_lock()) {
      pag::cocoa::PAGViewSurface::UpdateWindowSize(self, pagSurface);
    } else {
      [self scheduleWindowSizeUpdate];
    }
  }
  [self checkVisible];
}

- (void)applyWindowSizeUpdate {
  _windowSizeUpdateScheduled = NO;
  if (self.window == nil) {
    return;
  }
  auto autoLock = pag::cocoa::PAGViewSurface::TryLock(lock);
  if (autoLock.owns_lock()) {
    pag::cocoa::PAGViewSurface::UpdateWindowSize(self, pagSurface);
  } else {
    [self scheduleWindowSizeUpdate];
  }
}

- (void)scheduleWindowSizeUpdate {
  if (_windowSizeUpdateScheduled) {
    return;
  }
  _windowSizeUpdateScheduled = YES;
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.01 * NSEC_PER_SEC)),
                 dispatch_get_main_queue(), ^{
                   [self applyWindowSizeUpdate];
                 });
}

- (void)setAlpha:(CGFloat)alpha {
  [super setAlpha:alpha];
  [self checkVisible];
}

- (void)setHidden:(BOOL)hidden {
  [super setHidden:hidden];
  [self checkVisible];
}

- (void)checkVisible {
  BOOL visible = self.window && !self.isHidden && self.alpha > 0.0;
  if (_isVisible == visible) {
    return;
  }
  _isVisible = visible;
  if (_isVisible) {
    [animator setDuration:_cachedDuration.load()];
    if (pagSurface == nil) {
      [self initPAGSurface];
    }
  } else {
    [animator setDuration:0];
  }
}

- (void)initPAGSurface {
  pagSurface = [pag::cocoa::PAGViewSurface::CreateSurface(self) retain];
  [pagPlayer setSurface:pagSurface];
  [animator update];
}

- (void)addListener:(id<PAGViewListener>)listener {
  if (listener == nil) {
    return;
  }
  std::lock_guard<std::mutex> autoLock(listenerLock);
  [listeners addObject:listener];
}

- (void)removeListener:(id<PAGViewListener>)listener {
  if (listener == nil) {
    return;
  }
  std::lock_guard<std::mutex> autoLock(listenerLock);
  [listeners removeObject:listener];
}

#pragma mark - Listener dispatch

- (void)dispatchListenerEvent:(SEL)selector {
  if ([NSThread isMainThread]) {
    [self performListenerEventOnMainThread:selector];
    return;
  }
  // Retain self before crossing threads to keep the receiver alive until the
  // dispatched block finishes notifying listeners on the main thread.
  [self retain];
  dispatch_async(dispatch_get_main_queue(), ^{
    [self performListenerEventOnMainThread:selector];
    [self release];
  });
}

- (void)performListenerEventOnMainThread:(SEL)selector {
  NSArray* copiedListeners = nil;
  {
    std::lock_guard<std::mutex> autoLock(listenerLock);
    copiedListeners = [[listeners allObjects] retain];
  }
  for (id<PAGViewListener> listener in copiedListeners) {
    if ([listener respondsToSelector:selector]) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Warc-performSelector-leaks"
      [listener performSelector:selector withObject:self];
#pragma clang diagnostic pop
    }
  }
  [copiedListeners release];
}

- (void)onAnimationFlush:(double)progress {
  auto autoLock = pag::cocoa::PAGViewSurface::Lock(lock);
  if (pagPlayer == nil) {
    return;
  }
  [pagPlayer setProgress:progress];
  auto duration = [pagPlayer duration];
  _cachedDuration.store(duration);
  if (_isVisible) {
    [animator setDuration:duration];
  }
  [pagPlayer flush];
}

- (BOOL)sync {
  return [animator isSync];
}

- (void)setSync:(BOOL)value {
  [animator setSync:value];
}

- (int)repeatCount {
  return [animator repeatCount];
}

- (void)setRepeatCount:(int)repeatCount {
  [animator setRepeatCount:repeatCount];
}

- (BOOL)isPlaying {
  return [animator isRunning];
}

- (void)play {
  [pagPlayer prepare];
  [animator start];
}

- (void)pause {
  [animator cancel];
}

- (void)stop {
  [animator cancel];
}

- (NSString*)getPath {
  auto autoLock = pag::cocoa::PAGViewSurface::Lock(lock);
  return filePath == nil ? nil : [[filePath retain] autorelease];
}

- (BOOL)setPath:(NSString*)path {
  auto autoLock = pag::cocoa::PAGViewSurface::Lock(lock);
  if (filePath != nil) {
    [filePath release];
    filePath = nil;
  }
  filePath = [path retain];
  PAGFile* file = [PAGFile Load:path];
  [self setCompositionInternal:file];
  return file != nil;
}

- (void)setPathAsync:(NSString*)path completionBlock:(void (^)(PAGFile*))callback {
  auto autoLock = pag::cocoa::PAGViewSurface::Lock(lock);
  if (filePath != nil) {
    [filePath release];
    filePath = nil;
  }
  filePath = [path retain];
  [self retain];
  [PAGFile LoadAsync:path
      completionBlock:^(PAGFile* file) {
        [self setCompositionInternal:file];
        callback(file);
        [self release];
      }];
}

- (PAGComposition*)getComposition {
  return [pagPlayer getComposition];
}

- (void)setComposition:(PAGComposition*)newComposition {
  auto autoLock = pag::cocoa::PAGViewSurface::Lock(lock);
  if (filePath != nil) {
    [filePath release];
    filePath = nil;
  }
  [self setCompositionInternal:newComposition];
}

- (void)setCompositionInternal:(PAGComposition*)newComposition {
  [pagPlayer setComposition:newComposition];
  [animator setProgress:[pagPlayer getProgress]];
  _cachedDuration.store([pagPlayer duration]);
  if (_isVisible) {
    [animator setDuration:_cachedDuration.load()];
  }
}

- (BOOL)videoEnabled {
  return [pagPlayer videoEnabled];
}

- (void)setVideoEnabled:(BOOL)enable {
  [pagPlayer setVideoEnabled:enable];
}

- (BOOL)cacheEnabled {
  return [pagPlayer cacheEnabled];
}

- (void)setCacheEnabled:(BOOL)value {
  [pagPlayer setCacheEnabled:value];
}

- (BOOL)useDiskCache {
  return [pagPlayer useDiskCache];
}

- (void)setUseDiskCache:(BOOL)value {
  [pagPlayer setUseDiskCache:value];
}

- (float)cacheScale {
  return [pagPlayer cacheScale];
}

- (void)setCacheScale:(float)value {
  [pagPlayer setCacheScale:value];
}

- (float)maxFrameRate {
  return [pagPlayer maxFrameRate];
}

- (void)setMaxFrameRate:(float)value {
  [pagPlayer setMaxFrameRate:value];
}

- (PAGScaleMode)scaleMode {
  return [pagPlayer scaleMode];
}

- (void)setScaleMode:(PAGScaleMode)value {
  [pagPlayer setScaleMode:value];
}

- (CGAffineTransform)matrix {
  return [pagPlayer matrix];
}

- (void)setMatrix:(CGAffineTransform)value {
  [pagPlayer setMatrix:value];
}

- (int64_t)duration {
  return _cachedDuration.load();
}

- (double)getProgress {
  return [animator progress];
}

- (void)setProgress:(double)value {
  [pagPlayer setProgress:value];
  [animator setProgress:[pagPlayer getProgress]];
  // TODO(domchen): Remove the next line. All pending changes should be applied in flush().
  [animator update];
}

- (int64_t)currentFrame {
  return [pagPlayer currentFrame];
}

- (BOOL)flush {
  return [pagPlayer flush];
}

- (NSArray<PAGLayer*>*)getLayersUnderPoint:(CGPoint)point {
  return [pagPlayer getLayersUnderPoint:point];
}

- (void)freeCache {
  if (pagSurface != nil) {
    [pagSurface freeCache];
  }
}

- (void)applicationDidBecomeActive:(NSNotification*)notification {
  if (_isVisible) {
    [animator update];
  }
}

- (void)applicationDidReceiveMemoryWarning:(NSNotification*)notification {
  [self freeCache];
}

- (CVPixelBufferRef)makeSnapshot {
  if (pagSurface != nil) {
    return [pagSurface makeSnapshot];
  }
  return nil;
}

- (CGRect)getBounds:(PAGLayer*)pagLayer {
  if (pagLayer != nil) {
    return [pagPlayer getBounds:pagLayer];
  }
  return CGRectNull;
}

- (void)onAsyncSurfacePrepared:(NSNotification*)notification {
  [animator update];
}
@end
