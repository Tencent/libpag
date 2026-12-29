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

#import "PAGXView.h"

#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#import "PAGXImage.h"
#import "PAGXInternal.h"
#import "PAGXRenderTarget.h"
#import "PAGXScene.h"
#import "PAGXViewInternal.h"
#import "PAGXViewModel.h"

namespace {

constexpr int RenderModePartial = 1;
constexpr int RenderModeDirect = 0;
// Metal supports textures of this size on every device the SDK runs on.
constexpr CGFloat MaxTextureSize = 16384;
static void* TallScrollObservationContext = &TallScrollObservationContext;

NSURL* ResolveResource(NSString* name, NSString* subdirectory, NSBundle* bundle) {
  NSBundle* resolved = bundle != nil ? bundle : [NSBundle mainBundle];
  return [resolved URLForResource:name withExtension:nil subdirectory:subdirectory];
}

// UIKit exposes no touch slop and no long-press timeout, so the platform defaults of
// UILongPressGestureRecognizer are used for both.
CGFloat TouchSlopPoints() {
  static CGFloat slop = 0;
  static dispatch_once_t onceToken;
  dispatch_once(&onceToken, ^{
    slop = [[UILongPressGestureRecognizer alloc] init].allowableMovement;
  });
  return slop;
}

NSTimeInterval LongPressTimeout() {
  static NSTimeInterval timeout = 0;
  static dispatch_once_t onceToken;
  dispatch_once(&onceToken, ^{
    timeout = [[UILongPressGestureRecognizer alloc] init].minimumPressDuration;
  });
  return timeout;
}

// The hotspot id is hs_<action> or hs_<action>_<param>, where the action is lowerCamel and never
// contains an underscore, so everything after the first underscore is the parameter.
NSString* ActionNameOf(NSString* hotspotId) {
  NSString* withoutPrefix =
      [hotspotId hasPrefix:@"hs_"] ? [hotspotId substringFromIndex:3] : hotspotId;
  NSRange separator = [withoutPrefix rangeOfString:@"_"];
  NSString* action = separator.location != NSNotFound
                         ? [withoutPrefix substringToIndex:separator.location]
                         : withoutPrefix;
  return action.length > 0 ? action : hotspotId;
}

}  // namespace

/**
 * A CAMetalLayer that keeps the last drawable handed to tgfx so the tests can read the presented
 * frame back.
 */
@implementation PAGXStripInfo
@end

@interface PAGXViewMetalLayer : CAMetalLayer
@property(nonatomic, strong) id<CAMetalDrawable> lastDrawable;
@end
@implementation PAGXViewMetalLayer

- (id<CAMetalDrawable>)nextDrawable {
  id<CAMetalDrawable> drawable = [super nextDrawable];
  self.lastDrawable = drawable;
  return drawable;
}

@end

@interface PAGXViewRenderView : UIView
@end

@implementation PAGXViewRenderView

+ (Class)layerClass {
  return [PAGXViewMetalLayer class];
}

@end

/**
 * Draws the part of the fallback image that belongs to one strip while the strip waits for its
 * redraw.
 */
@interface PAGXFallbackCoverView : UIView
@property(nonatomic, strong) NSArray<PAGXFallbackSlice*>* slices;
@property(nonatomic, strong) NSArray* images;
@property(nonatomic) CGFloat pointScale;
@property(nonatomic) CGFloat contentTop;
@property(nonatomic) CGFloat contentLeft;
@end

@implementation PAGXFallbackCoverView

- (void)drawRect:(CGRect)rect {
  CGContextRef context = UIGraphicsGetCurrentContext();
  CGContextSaveGState(context);
  CGContextClipToRect(context, self.bounds);
  for (NSUInteger index = 0; index < self.slices.count && index < self.images.count; index++) {
    id image = self.images[index];
    if (image == [NSNull null]) {
      continue;
    }
    CGRect slice = self.slices[index].rect;
    CGRect destination =
        CGRectMake(slice.origin.x * self.pointScale - self.contentLeft,
                   slice.origin.y * self.pointScale - self.contentTop,
                   slice.size.width * self.pointScale, slice.size.height * self.pointScale);
    [(UIImage*)image drawInRect:destination];
  }
  CGContextRestoreGState(context);
}

@end

/**
 * One strip render surface of a scroll island or of a static island that is taller than two window
 * heights. The strip draws the window of the content its index stands for and is covered by the
 * fallback image until that window has been drawn.
 */
@interface PAGXStrip : NSObject
@property(nonatomic, strong) PAGXViewRenderView* renderView;
@property(nonatomic, strong) PAGXFallbackCoverView* coverView;
@property(nonatomic, strong, nullable) PAGXRenderTarget* target;
@property(nonatomic) NSInteger index;
@property(nonatomic) NSInteger column;
@property(nonatomic) BOOL ready;
@property(nonatomic) BOOL attached;
// Set while the strip gave up its render surface under memory pressure and waits for its window
// to become visible again.
@property(nonatomic) BOOL released;
@property(nonatomic) float offsetX;
@property(nonatomic) float offsetY;
@end

@implementation PAGXStrip
@end

/**
 * The platform scroll container of a scroll island. Its content view holds the strips, the slot
 * views and the fallback image, so they all move with the same frame. Touches are reported to the
 * owner for hotspot recognition and then handed to UIKit so the container keeps scrolling.
 */
@interface PAGXScrollView : UIScrollView
@property(nonatomic, weak) PAGXView* owner;
- (BOOL)forwardTouchBeganAtContentPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp;
- (void)forwardTouchMovedAtContentPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp;
- (BOOL)forwardTouchEndedAtContentPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp;
@end

@implementation PAGXScrollView

- (CGPoint)ownerPointForContentPoint:(CGPoint)point {
  return [self convertPoint:point toView:self.owner];
}

- (BOOL)forwardTouchBeganAtContentPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp {
  return [self.owner testTouchBeganAtPoint:[self ownerPointForContentPoint:point]
                                 timestamp:timestamp];
}

- (void)forwardTouchMovedAtContentPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp {
  [self.owner testTouchMovedToPoint:[self ownerPointForContentPoint:point] timestamp:timestamp];
}

- (BOOL)forwardTouchEndedAtContentPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp {
  return [self.owner testTouchEndedAtPoint:[self ownerPointForContentPoint:point]
                                 timestamp:timestamp];
}

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
  UITouch* touch = [touches anyObject];
  if (touch != nil) {
    [self forwardTouchBeganAtContentPoint:[touch locationInView:self] timestamp:touch.timestamp];
  }
  [super touchesBegan:touches withEvent:event];
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
  UITouch* touch = [touches anyObject];
  if (touch != nil) {
    [self forwardTouchMovedAtContentPoint:[touch locationInView:self] timestamp:touch.timestamp];
  }
  [super touchesMoved:touches withEvent:event];
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
  UITouch* touch = [touches anyObject];
  if (touch != nil) {
    [self forwardTouchEndedAtContentPoint:[touch locationInView:self] timestamp:touch.timestamp];
  }
  [super touchesEnded:touches withEvent:event];
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
  [self.owner testTouchCancelled];
  [super touchesCancelled:touches withEvent:event];
}

@end

@interface PAGXViewPendingValue : NSObject
@property(nonatomic) PAGXValueType type;
@property(nonatomic, strong) id value;
@end

@implementation PAGXViewPendingValue
@end

/**
 * Exposes one hotspot as an accessibility button.
 */
@interface PAGXHotspotAccessibilityElement : UIAccessibilityElement
@property(nonatomic, copy) NSString* hotspotId;
@property(nonatomic, copy, nullable) void (^activateHandler)(NSString* hotspotId);
@end

@implementation PAGXHotspotAccessibilityElement

- (BOOL)accessibilityActivate {
  if (self.activateHandler == nil) {
    return NO;
  }
  self.activateHandler(self.hotspotId);
  return YES;
}

@end

@interface PAGXView () {
  NSInteger _loadGeneration;
  BOOL _degraded;
  BOOL _firstFrameDelivered;
  BOOL _attached;
  // The last degrading error, so that a listener attached after it was delivered is called at
  // once. Zero while no degrading error was delivered.
  NSInteger _lastDegradingErrorCode;
  NSString* _lastDegradingErrorMessage;
  // Nil until the host calls play or pause; the asset then decides for itself.
  NSNumber* _playbackRequested;
  BOOL _sceneLoaded;
  CGSize _lastDrawableSize;
  float _displayZoom;
  float _displayOffsetX;
  float _displayOffsetY;
  NSString* _downHotspot;
  BOOL _pressedReported;
  BOOL _gestureCancelled;
  CGPoint _downPoint;
  NSTimeInterval _downTimestamp;
  PAGXScrollView* _scrollView;
  UIView* _contentView;
  NSMutableArray<PAGXStrip*>* _strips;
  NSMutableArray* _fallbackImages;
  NSInteger _scrollDirection;
  CGFloat _lastContentOffsetY;
  // The view height the strips were assigned for. A new height moves every window, so all of them
  // are recycled and covered by the fallback image until they have been drawn again.
  CGFloat _assignedStripHeight;
  // The scale the scroll offset was last laid out with, used to keep the reading position in
  // design coordinates when the width changes.
  CGFloat _lastScale;
  CGFloat _lastLayoutWidth;
  // A static island that is taller than two window heights is drawn with strips of the window
  // height that are subviews of this view, so they move with the outer native scroll container.
  BOOL _tallMode;
  CGFloat _tallStripHeight;
  NSInteger _tallColumnCount;
  CGFloat _tallColumnWidth;
  CGFloat _tallVisibleTop;
  CGFloat _tallVisibleBottom;
  NSInteger _tallScrollDirection;
  CGFloat _lastTallVisibleTop;
  __weak UIScrollView* _observedScrollView;
}

@property(nonatomic, strong, nullable) PAGXScene* scene;
@property(nonatomic, strong, nullable) PAGXRenderTarget* target;
@property(nonatomic, strong) PAGXViewRenderView* renderView;
@property(nonatomic, strong) NSMutableArray<UIImageView*>* fallbackViews;
@property(nonatomic, strong) NSMutableDictionary<NSString*, UIView*>* slotViews;
@property(nonatomic, strong) NSMutableDictionary<NSString*, NSValue*>* resolvedSlotRects;
// Whether the layer of a declared slot is visible, keyed by the public slot name.
@property(nonatomic, strong) NSMutableDictionary<NSString*, NSNumber*>* slotVisibility;
@property(nonatomic, strong) NSMutableSet<NSString*>* warnedSlots;
@property(nonatomic, strong) NSMutableSet<NSString*>* warnedThemeTokens;
@property(nonatomic, strong) NSMutableDictionary<NSString*, PAGXViewPendingValue*>* pendingValues;
@property(nonatomic, strong) NSMutableSet<NSString*>* explicitFields;
@property(nonatomic, strong) NSMutableDictionary<NSString*, NSString*>* hotspotLabels;
@property(nonatomic, strong) NSArray<id>* hotspotElements;

@end

@implementation PAGXView

static NSNumber* _testFreezeProgress = nil;

+ (NSSet<NSString*>*)supportedFeatures {
  static NSSet<NSString*>* features = nil;
  static dispatch_once_t onceToken;
  dispatch_once(&onceToken, ^{
    features = [NSSet setWithArray:@[
      @"viewModel", @"animation", @"stateMachine", @"slot", @"hotspot", @"textEllipsis", @"backdrop"
    ]];
  });
  return features;
}

+ (NSNumber*)testFreezeProgress {
  return _testFreezeProgress;
}

+ (void)setTestFreezeProgress:(NSNumber*)testFreezeProgress {
  _testFreezeProgress = testFreezeProgress;
}

+ (NSTimeInterval)testFirstFrameDelay {
  return [PAGXRenderTarget testFirstFrameDelay];
}

+ (void)setTestFirstFrameDelay:(NSTimeInterval)delay {
  [PAGXRenderTarget testSetFirstFrameDelay:delay];
}

- (double)testFirstFrameProgress {
  return [[self queryTarget] testFirstFrameProgress];
}

- (double)testFirstAdvanceProgress {
  return [[self queryTarget] testFirstAdvanceProgress];
}

- (instancetype)initWithFrame:(CGRect)frame {
  self = [super initWithFrame:frame];
  if (self) {
    [self commonInit];
  }
  return self;
}

- (instancetype)initWithCoder:(NSCoder*)coder {
  self = [super initWithCoder:coder];
  if (self) {
    [self commonInit];
  }
  return self;
}

- (void)commonInit {
  _fallbackViews = [NSMutableArray array];
  _fallbackImages = [NSMutableArray array];
  _strips = [NSMutableArray array];
  _slotViews = [NSMutableDictionary dictionary];
  _resolvedSlotRects = [NSMutableDictionary dictionary];
  _slotVisibility = [NSMutableDictionary dictionary];
  _warnedSlots = [NSMutableSet set];
  _warnedThemeTokens = [NSMutableSet set];
  _pendingValues = [NSMutableDictionary dictionary];
  _explicitFields = [NSMutableSet set];
  _hotspotLabels = [NSMutableDictionary dictionary];
  _hotspotElements = @[];
  _contentInsets = UIEdgeInsetsZero;
  _displayZoom = 1;
  _autoPlay = YES;
  self.clipsToBounds = YES;

  _renderView = [[PAGXViewRenderView alloc] initWithFrame:self.bounds];
  _renderView.userInteractionEnabled = NO;
  PAGXViewMetalLayer* layer = (PAGXViewMetalLayer*)_renderView.layer;
  layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
  layer.framebufferOnly = NO;
  layer.opaque = NO;
  [self addSubview:_renderView];

  [[NSNotificationCenter defaultCenter] addObserver:self
                                           selector:@selector(applicationDidReceiveMemoryWarning:)
                                               name:UIApplicationDidReceiveMemoryWarningNotification
                                             object:nil];
}

- (void)dealloc {
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  [self stopObservingScrollView];
  for (PAGXStrip* strip in _strips) {
    [strip.target detach];
    [strip.target releaseTarget];
  }
  [_target detach];
  [_target releaseTarget];
  [_scene releaseScene];
}

/**
 * Builds the view tree the island needs. A scroll island gets a platform scroll container with a
 * content view that holds the strips, the slot views and the fallback image, so all of them move
 * with the same frame; every other island keeps a single render surface on the view.
 */
- (void)setupStructureForSpec:(PAGXSpec*)spec {
  BOOL wantsScroll = spec != nil && spec.scroll == PAGXScrollVertical;
  if (_tallMode) {
    [self leaveTallMode];
  }
  if (wantsScroll && _scrollView == nil) {
    PAGXScrollView* scroll = [[PAGXScrollView alloc] initWithFrame:self.bounds];
    scroll.owner = self;
    scroll.delegate = (id<UIScrollViewDelegate>)self;
    scroll.delaysContentTouches = NO;
    scroll.showsVerticalScrollIndicator = YES;
    scroll.backgroundColor = [UIColor clearColor];
    // The host owns the blank space around the content through contentInsets, so UIKit must not
    // add the safe area on top of it.
    scroll.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
    scroll.contentInset = _contentInsets;
    UIView* content = [[UIView alloc] initWithFrame:CGRectZero];
    [scroll addSubview:content];
    [self addSubview:scroll];
    _scrollView = scroll;
    _contentView = content;
    for (NSInteger slot = 0; slot < 3; slot++) {
      PAGXViewRenderView* renderView = [[PAGXViewRenderView alloc] initWithFrame:CGRectZero];
      renderView.userInteractionEnabled = NO;
      PAGXViewMetalLayer* stripLayer = (PAGXViewMetalLayer*)renderView.layer;
      stripLayer.pixelFormat = MTLPixelFormatBGRA8Unorm;
      stripLayer.framebufferOnly = NO;
      stripLayer.opaque = NO;
      PAGXFallbackCoverView* cover = [[PAGXFallbackCoverView alloc] initWithFrame:CGRectZero];
      cover.userInteractionEnabled = NO;
      cover.backgroundColor = [UIColor clearColor];
      cover.hidden = YES;
      PAGXStrip* strip = [[PAGXStrip alloc] init];
      strip.renderView = renderView;
      strip.coverView = cover;
      strip.index = -1;
      renderView.hidden = YES;
      [content addSubview:renderView];
      [content addSubview:cover];
      [_strips addObject:strip];
    }
  } else if (!wantsScroll && _scrollView != nil) {
    for (PAGXStrip* strip in _strips) {
      [strip.target detach];
      [strip.target releaseTarget];
      strip.target = nil;
    }
    [_strips removeAllObjects];
    [_scrollView removeFromSuperview];
    _scrollView = nil;
    _contentView = nil;
  }
  if (!wantsScroll && _renderView.superview == nil) {
    [self addSubview:_renderView];
  }
  _renderView.hidden = wantsScroll;
  // A slot view placed before the spec was set was added to the view itself, because the scroll
  // container did not exist yet. It has to follow the container the island ended up with,
  // otherwise it never scrolls with the content.
  UIView* slotParent = _contentView != nil ? _contentView : self;
  for (NSString* name in self.slotViews) {
    UIView* view = self.slotViews[name];
    if (view.superview != slotParent) {
      [view removeFromSuperview];
      [slotParent addSubview:view];
    }
  }
}

- (void)setSpec:(PAGXSpec*)spec {
  if ([_spec isEqual:spec]) {
    return;
  }
  _spec = spec;
  _loadGeneration++;
  [self releaseLoadedScene];
  _firstFrameDelivered = NO;
  _degraded = NO;
  _lastDegradingErrorCode = 0;
  _lastDegradingErrorMessage = nil;
  [self setupStructureForSpec:spec];
  if (spec == nil) {
    [self buildFallback:spec];
    [self invalidateIntrinsicContentSize];
    [self setNeedsLayout];
    return;
  }
  [self buildFallback:spec];

  NSMutableSet<NSString*>* unsupported = [NSMutableSet setWithSet:spec.requires];
  [unsupported minusSet:[PAGXView supportedFeatures]];
  if (unsupported.count > 0) {
    NSString* message =
        [NSString stringWithFormat:@"Unsupported features: %@",
                                   [[unsupported allObjects] componentsJoinedByString:@", "]];
    [self degradeWithCode:PAGXErrorCodeUnsupportedFeature message:message];
    [self setNeedsLayout];
    return;
  }
  [self loadScene:spec];
  [self refreshAccessibility];
  [self invalidateIntrinsicContentSize];
  [self setNeedsLayout];
}

- (void)loadScene:(PAGXSpec*)spec {
  NSInteger generation = _loadGeneration;
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    PAGXScene* scene = [PAGXScene sceneNamed:spec.asset
                                subdirectory:spec.subdirectory
                                    inBundle:spec.bundle];
    dispatch_async(dispatch_get_main_queue(), ^{
      if (generation != self->_loadGeneration || ![self.spec isEqual:spec]) {
        [scene releaseScene];
        return;
      }
      if (scene == nil) {
        [self degradeWithCode:PAGXErrorCodeLoadFailed
                      message:[NSString stringWithFormat:@"Failed to load %@", spec.asset]];
        return;
      }
      [self didLoadScene:scene];
    });
  });
}

- (void)didLoadScene:(PAGXScene*)scene {
  self.scene = scene;
  _sceneLoaded = YES;
  [self reportMissingFonts:scene];
  PAGXViewModel* viewModel = scene.viewModel;
  if (viewModel != nil) {
    for (NSString* name in self.pendingValues) {
      [self applyValue:self.pendingValues[name] forField:name viewModel:viewModel];
    }
  }
  [self applyTheme];

  if (_scrollView != nil || _tallMode) {
    [self createStripTargets:scene];
  } else {
    PAGXRenderTarget* target = [self makeTargetForScene:scene];
    if (target == nil) {
      return;
    }
    self.target = target;
    __weak PAGXView* weakSelf = self;
    [target setFirstFrameHandler:^{
      [weakSelf handleFirstFrame];
    }];
    [target setPlaybackEndHandler:^{
      [weakSelf handlePlaybackEnd];
    }];
    [target setSlotVisibilityHandler:^(NSDictionary<NSString*, NSNumber*>* changes) {
      [weakSelf applySlotVisibilityChanges:changes];
    }];
  }
  [self updateTargetVisibility];
  [self resolveSlotRects];
  [self refreshAccessibility];
  PAGXRenderTarget* driver = [self queryTarget];
  [driver setRepeatCount:_repeatCount];
  NSNumber* freeze = [PAGXView testFreezeProgress];
  if (freeze != nil) {
    [driver setPlaying:NO];
    [driver setProgress:freeze.doubleValue];
  } else {
    // The render target starts playing on its own when the asset declares a default timeline;
    // an explicit play or pause, or autoPlay turned off, overrides that.
    if (_playbackRequested != nil) {
      [driver setPlaying:_playbackRequested.boolValue];
    } else if (!_autoPlay) {
      [driver setPlaying:NO];
    }
    [driver setProgress:self.progress];
  }
  [self setNeedsLayout];
  [self layoutIfNeeded];
  [self updateStrips];
  [self updateTallStrips];
}

/**
 * Creates one render target per strip. The first strip owns the clock of the scene and drives the
 * frames; the others follow those frames and draw the same content into their own windows.
 */
- (void)createStripTargets:(PAGXScene*)scene {
  NSMutableArray<PAGXRenderTarget*>* targets = [NSMutableArray array];
  for (NSUInteger slot = 0; slot < _strips.count; slot++) {
    PAGXStrip* strip = _strips[slot];
    PAGXRenderTarget* target = [self makeTargetForScene:scene];
    if (target == nil) {
      return;
    }
    strip.target = target;
    __weak PAGXView* weakSelf = self;
    [target setFirstFrameHandler:^{
      [weakSelf handleFirstFrame];
    }];
    if (slot != 0) {
      [target setAdvancesScene:NO];
    } else {
      [target setPlaybackEndHandler:^{
        [weakSelf handlePlaybackEnd];
      }];
      [target setSlotVisibilityHandler:^(NSDictionary<NSString*, NSNumber*>* changes) {
        [weakSelf applySlotVisibilityChanges:changes];
      }];
    }
    [targets addObject:target];
  }
  [targets.firstObject setSiblingTargets:targets];
  [self updateTargetVisibility];
  // Every strip is assigned again now that its target exists, so it shows the fallback image until
  // it has been drawn.
  for (PAGXStrip* strip in _strips) {
    strip.index = -1;
    strip.ready = NO;
    strip.coverView.hidden = YES;
  }
}

/**
 * The target that owns the clock of the scene: the single render surface of a non-scrolling island,
 * or the first strip of a scroll island.
 */
- (PAGXRenderTarget*)queryTarget {
  if (self.target != nil) {
    return self.target;
  }
  return _strips.firstObject.target;
}

/**
 * The content offset that sits at the top of the view, in points. Zero for other islands. UIKit
 * does not add the safe area to the insets of this scroll view, so the scroll offset is the
 * content offset at the top of the view.
 */
- (CGFloat)contentTop {
  return _scrollView != nil ? _scrollView.contentOffset.y : 0;
}

- (void)layoutSubviews {
  [super layoutSubviews];
  PAGXSpec* spec = self.spec;
  if (spec == nil || spec.size.width <= 0) {
    return;
  }
  CGFloat scale = self.bounds.size.width / spec.size.width;
  if (_scrollView != nil) {
    CGFloat contentHeight = spec.size.height * scale;
    _scrollView.frame = self.bounds;
    _scrollView.contentSize = CGSizeMake(self.bounds.size.width, contentHeight);
    _contentView.frame = CGRectMake(0, 0, self.bounds.size.width, contentHeight);
    [self applyReadingPositionWithScale:scale contentHeight:contentHeight];
    for (NSUInteger index = 0; index < self.fallbackViews.count && index < spec.fallback.count;
         index++) {
      PAGXFallbackSlice* slice = spec.fallback[index];
      UIImageView* view = self.fallbackViews[index];
      view.frame = CGRectMake(slice.rect.origin.x * scale, slice.rect.origin.y * scale,
                              slice.rect.size.width * scale, slice.rect.size.height * scale);
    }
    for (NSString* name in self.slotViews) {
      UIView* view = self.slotViews[name];
      CGRect rect = [self slotIslandRectNamed:name];
      if (CGRectIsNull(rect)) {
        view.hidden = YES;
        continue;
      }
      view.hidden = ![self isSlotVisibleNamed:name];
      if (view.hidden) {
        continue;
      }
      view.frame = CGRectMake(rect.origin.x * scale, rect.origin.y * scale, rect.size.width * scale,
                              rect.size.height * scale);
    }
    [self updateDisplay];
    [self updateStrips];
    [self refreshAccessibility];
    return;
  }
  if (_lastLayoutWidth != self.bounds.size.width) {
    // The height of a static island follows its width, so the layout system has to ask again.
    [self invalidateIntrinsicContentSize];
  }
  _lastLayoutWidth = self.bounds.size.width;
  for (NSUInteger index = 0; index < self.fallbackViews.count && index < spec.fallback.count;
       index++) {
    PAGXFallbackSlice* slice = spec.fallback[index];
    UIImageView* view = self.fallbackViews[index];
    view.frame = CGRectMake(slice.rect.origin.x * scale, slice.rect.origin.y * scale,
                            slice.rect.size.width * scale, slice.rect.size.height * scale);
  }
  self.renderView.frame = self.bounds;
  CGFloat screenScale = self.contentScaleFactor;
  self.renderView.layer.contentsScale = screenScale;
  CGSize drawableSize =
      CGSizeMake(self.bounds.size.width * screenScale, self.bounds.size.height * screenScale);
  PAGXViewMetalLayer* layer = (PAGXViewMetalLayer*)self.renderView.layer;
  if (!CGSizeEqualToSize(drawableSize, _lastDrawableSize)) {
    layer.drawableSize = drawableSize;
    _lastDrawableSize = drawableSize;
    if (_attached) {
      [self.target resize:drawableSize];
    }
  }
  for (NSString* name in self.slotViews) {
    UIView* view = self.slotViews[name];
    CGRect rect = [self slotIslandRectNamed:name];
    if (CGRectIsNull(rect)) {
      view.hidden = YES;
      continue;
    }
    view.hidden = ![self isSlotVisibleNamed:name];
    if (view.hidden) {
      continue;
    }
    view.frame = CGRectMake(rect.origin.x * scale, rect.origin.y * scale, rect.size.width * scale,
                            rect.size.height * scale);
  }
  if (self.target != nil && !_attached && !_degraded && drawableSize.width > 0 &&
      drawableSize.height > 0) {
    _attached = YES;
    [self.target attachMetalLayer:layer];
  }
  [self updateDisplay];
  [self applyTallMode];
  [self updateTallVisibleRange];
  [self updateTallStrips];
  [self refreshAccessibility];
}

- (CGSize)intrinsicContentSize {
  PAGXSpec* spec = self.spec;
  CGFloat width = self.bounds.size.width;
  if (spec == nil || spec.size.width <= 0 || width <= 0) {
    return CGSizeMake(UIViewNoIntrinsicMetric, UIViewNoIntrinsicMetric);
  }
  if (spec.scroll == PAGXScrollVertical) {
    // The size of a scroll island comes from its parent.
    return CGSizeMake(UIViewNoIntrinsicMetric, UIViewNoIntrinsicMetric);
  }
  return CGSizeMake(UIViewNoIntrinsicMetric, spec.size.height * width / spec.size.width);
}

- (CGSize)sizeThatFits:(CGSize)size {
  PAGXSpec* spec = self.spec;
  if (spec == nil || spec.size.width <= 0) {
    return CGSizeMake(size.width, 0);
  }
  if (spec.scroll == PAGXScrollVertical) {
    return size;
  }
  return CGSizeMake(size.width, spec.size.height * size.width / spec.size.width);
}

- (void)updateDisplay {
  PAGXSpec* spec = self.spec;
  if (spec == nil || spec.size.width <= 0 || self.bounds.size.width <= 0) {
    return;
  }
  CGFloat scale = self.bounds.size.width / spec.size.width;
  float zoom = static_cast<float>(scale * self.contentScaleFactor);
  BOOL zoomChanged = zoom != _displayZoom;
  _displayZoom = zoom;
  _displayOffsetX = 0;
  _displayOffsetY = 0;
  if (_scrollView != nil) {
    if (!zoomChanged) {
      return;
    }
    // The strips are rebuilt at the new zoom, so they show the fallback image until they have
    // been drawn again.
    for (PAGXStrip* strip in _strips) {
      if (strip.index < 0 || strip.target == nil) {
        continue;
      }
      strip.ready = NO;
      strip.coverView.hidden = NO;
      [strip.target setDisplayZoom:_displayZoom
                           offsetX:strip.offsetX
                           offsetY:strip.offsetY
                        renderMode:RenderModeDirect];
    }
    return;
  }
  if (_tallMode) {
    if (!zoomChanged) {
      return;
    }
    for (PAGXStrip* strip in _strips) {
      if (strip.index < 0 || strip.target == nil) {
        continue;
      }
      strip.ready = NO;
      strip.coverView.hidden = NO;
      [strip.target setDisplayZoom:_displayZoom
                           offsetX:strip.offsetX
                           offsetY:strip.offsetY
                        renderMode:RenderModeDirect];
    }
    return;
  }
  if (self.target == nil) {
    return;
  }
  [self.target setDisplayZoom:_displayZoom
                      offsetX:_displayOffsetX
                      offsetY:_displayOffsetY
                   renderMode:RenderModePartial];
}

/**
 * Keeps the reading position in design coordinates when the width changes: the content offset is
 * scaled with the new scale and clamped to the scroll range. A change of the visible height alone
 * leaves the offset alone.
 */
- (void)applyReadingPositionWithScale:(CGFloat)scale contentHeight:(CGFloat)contentHeight {
  if (_lastScale <= 0) {
    _lastScale = scale;
    return;
  }
  if (scale == _lastScale) {
    return;
  }
  CGFloat designTop = _scrollView.contentOffset.y / _lastScale;
  _lastScale = scale;
  CGFloat maxTop = contentHeight - self.bounds.size.height;
  if (maxTop < 0) {
    maxTop = 0;
  }
  CGFloat contentTop = designTop * scale;
  if (contentTop < 0) {
    contentTop = 0;
  }
  if (contentTop > maxTop) {
    contentTop = maxTop;
  }
  _scrollView.contentOffset = CGPointMake(0, contentTop);
}

/**
 * Keeps the strips that intersect the visible area alive, plus the next one in the direction of the
 * scroll, and recycles the others into the windows that are missing. A recycled strip is covered by
 * the fallback image until it has been drawn at its new window.
 */
- (void)updateStrips {
  PAGXSpec* spec = self.spec;
  if (spec == nil || _contentView == nil) {
    return;
  }
  [self updateDisplay];
  CGFloat width = self.bounds.size.width;
  CGFloat height = self.bounds.size.height;
  if (width <= 0 || height <= 0) {
    return;
  }
  CGFloat scale = width / spec.size.width;
  CGFloat contentHeight = spec.size.height * scale;
  CGFloat stripHeight = height;
  NSInteger stripCount = static_cast<NSInteger>(ceil(contentHeight / stripHeight));
  CGFloat contentTop = [self contentTop];
  CGFloat visibleTop = contentTop > 0 ? contentTop : 0;
  CGFloat visibleBottom = contentTop + stripHeight;
  if (visibleBottom > contentHeight) {
    visibleBottom = contentHeight;
  }
  if (visibleBottom <= visibleTop) {
    return;
  }
  NSInteger first = static_cast<NSInteger>(floor(visibleTop / stripHeight));
  NSInteger last = static_cast<NSInteger>(floor((visibleBottom - 1) / stripHeight));
  if (last < first) {
    last = first;
  }
  NSMutableArray<NSNumber*>* needed = [NSMutableArray array];
  NSInteger lastNeeded = last < stripCount - 1 ? last : stripCount - 1;
  for (NSInteger index = first; index <= lastNeeded; index++) {
    [needed addObject:@(index)];
  }
  if (_scrollDirection > 0 && last + 1 <= stripCount - 1) {
    [needed addObject:@(last + 1)];
  } else if (_scrollDirection < 0 && first - 1 >= 0) {
    [needed addObject:@(first - 1)];
  }
  if (stripHeight != _assignedStripHeight) {
    // A strip covers a window of the view height, so a new height moves every window and all of
    // them are recycled and covered by the fallback image until they are drawn.
    _assignedStripHeight = stripHeight;
    for (PAGXStrip* strip in _strips) {
      strip.index = -1;
      strip.ready = NO;
      strip.coverView.hidden = YES;
    }
  }
  NSMutableSet<NSNumber*>* assigned = [NSMutableSet set];
  NSMutableArray<PAGXStrip*>* free = [NSMutableArray array];
  for (PAGXStrip* strip in _strips) {
    NSNumber* index = @(strip.index);
    if (strip.index >= 0 && [needed containsObject:index] && ![assigned containsObject:index]) {
      [assigned addObject:index];
    } else {
      [free addObject:strip];
    }
  }
  for (NSNumber* index in needed) {
    if ([assigned containsObject:index]) {
      continue;
    }
    PAGXStrip* strip = free.firstObject;
    if (strip == nil) {
      break;
    }
    [free removeObjectAtIndex:0];
    [self assignStrip:strip
                index:index.integerValue
          stripHeight:stripHeight
        contentHeight:contentHeight];
  }
  // The strip that owns the clock has to stay attached, so it takes over a window when it would
  // otherwise be left without one.
  PAGXStrip* driver = _strips.firstObject;
  if (driver != nil && driver.index < 0 && needed.count > 0) {
    NSNumber* window = needed.lastObject;
    PAGXStrip* holder = nil;
    for (PAGXStrip* candidate in _strips) {
      if (candidate != driver && candidate.index == window.integerValue) {
        holder = candidate;
        break;
      }
    }
    if (holder != nil) {
      holder.index = -1;
      holder.ready = NO;
      holder.coverView.hidden = YES;
      [self detachStrip:holder];
      [self assignStrip:driver
                  index:window.integerValue
            stripHeight:stripHeight
          contentHeight:contentHeight];
    }
  }
  // A strip that gave up its render surface under memory pressure gets it back once its window is
  // visible again.
  for (PAGXStrip* strip in _strips) {
    if (strip.released && strip.index >= first && strip.index <= last) {
      strip.released = NO;
      strip.ready = NO;
      strip.coverView.hidden = NO;
      [self attachStrip:strip];
    }
  }
  // A strip that is not assigned to a window stays out of the content, so it neither covers it nor
  // keeps a render surface alive.
  for (PAGXStrip* strip in _strips) {
    BOOL assignedToWindow = strip.index >= 0;
    strip.renderView.hidden = !assignedToWindow;
    if (!assignedToWindow) {
      strip.coverView.hidden = YES;
      [self detachStrip:strip];
    }
  }
}

- (void)assignStrip:(PAGXStrip*)strip
              index:(NSInteger)index
        stripHeight:(CGFloat)stripHeight
      contentHeight:(CGFloat)contentHeight {
  PAGXSpec* spec = self.spec;
  CGFloat top = index * stripHeight;
  CGFloat stripSize = contentHeight - top;
  if (stripSize > stripHeight) {
    stripSize = stripHeight;
  }
  if (stripSize < 1) {
    stripSize = 1;
  }
  strip.index = index;
  strip.column = 0;
  strip.ready = NO;
  strip.released = NO;
  CGFloat screenScale = self.contentScaleFactor;
  strip.offsetX = 0;
  // The content offset of the display options is in surface pixels, while the strip frame is in
  // points.
  strip.offsetY = static_cast<float>(-top * screenScale);
  CGRect frame = CGRectMake(0, top, self.bounds.size.width, stripSize);
  strip.renderView.frame = frame;
  strip.coverView.frame = frame;
  strip.coverView.contentTop = top;
  strip.coverView.contentLeft = 0;
  strip.coverView.pointScale = self.bounds.size.width / spec.size.width;
  strip.coverView.hidden = NO;
  [strip.coverView setNeedsDisplay];
  strip.renderView.layer.contentsScale = screenScale;
  PAGXViewMetalLayer* layer = (PAGXViewMetalLayer*)strip.renderView.layer;
  CGSize drawableSize = CGSizeMake(frame.size.width * screenScale, frame.size.height * screenScale);
  layer.drawableSize = drawableSize;
  PAGXRenderTarget* target = strip.target;
  if (target == nil) {
    return;
  }
  if (strip.attached) {
    [target resize:drawableSize];
  }
  __weak PAGXView* weakSelf = self;
  NSInteger assignedIndex = index;
  [target setDrawHandler:^{
    [weakSelf strip:strip didDrawIndex:assignedIndex];
  }];
  [target setDisplayZoom:_displayZoom
                 offsetX:strip.offsetX
                 offsetY:strip.offsetY
              renderMode:RenderModeDirect];
  [self attachStrip:strip];
}

- (void)strip:(PAGXStrip*)strip didDrawIndex:(NSInteger)index {
  if (strip.index != index) {
    return;
  }
  strip.ready = YES;
  strip.coverView.hidden = YES;
}

/**
 * Decides whether a static island is too tall for one render surface. An island taller than two
 * window heights, or than the largest texture the GPU supports, is drawn with strips of the
 * window height instead.
 */
- (void)applyTallMode {
  PAGXSpec* spec = self.spec;
  CGFloat width = self.bounds.size.width;
  CGFloat height = self.bounds.size.height;
  CGFloat windowHeight = self.window != nil ? self.window.bounds.size.height : 0;
  CGFloat scale = self.contentScaleFactor;
  CGFloat surfaceLimit = MaxTextureSize;
  if (2 * windowHeight * scale < surfaceLimit) {
    surfaceLimit = 2 * windowHeight * scale;
  }
  BOOL wantsTall = spec != nil && _scrollView == nil && width > 0 && height > 0 &&
                   windowHeight > 0 && height * scale > surfaceLimit;
  if (!wantsTall) {
    if (_tallMode) {
      [self leaveTallMode];
    }
    return;
  }
  NSInteger columns =
      width * scale > MaxTextureSize ? (NSInteger)ceil(width * scale / MaxTextureSize) : 1;
  if (!_tallMode || columns != _tallColumnCount) {
    if (_tallMode) {
      [self leaveTallMode];
    }
    [self enterTallModeWithColumns:columns windowHeight:windowHeight];
    return;
  }
  if (windowHeight != _tallStripHeight) {
    // A strip covers a window of the window height, so a new height moves every window.
    _tallStripHeight = windowHeight;
    for (PAGXStrip* strip in _strips) {
      strip.index = -1;
      strip.ready = NO;
      strip.coverView.hidden = YES;
    }
  }
}

- (void)enterTallModeWithColumns:(NSInteger)columns windowHeight:(CGFloat)windowHeight {
  _tallMode = YES;
  _tallColumnCount = columns;
  _tallColumnWidth = ceil(self.bounds.size.width / columns);
  _tallStripHeight = windowHeight;
  _attached = NO;
  [self.target detach];
  [self.target releaseTarget];
  self.target = nil;
  self.renderView.hidden = YES;
  for (NSInteger slot = 0; slot < 3 * columns; slot++) {
    PAGXViewRenderView* renderView = [[PAGXViewRenderView alloc] initWithFrame:CGRectZero];
    renderView.userInteractionEnabled = NO;
    PAGXViewMetalLayer* stripLayer = (PAGXViewMetalLayer*)renderView.layer;
    stripLayer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    stripLayer.framebufferOnly = NO;
    stripLayer.opaque = NO;
    PAGXFallbackCoverView* cover = [[PAGXFallbackCoverView alloc] initWithFrame:CGRectZero];
    cover.userInteractionEnabled = NO;
    cover.backgroundColor = [UIColor clearColor];
    cover.hidden = YES;
    PAGXStrip* strip = [[PAGXStrip alloc] init];
    strip.renderView = renderView;
    strip.coverView = cover;
    strip.index = -1;
    renderView.hidden = YES;
    [self addSubview:renderView];
    [self addSubview:cover];
    [_strips addObject:strip];
  }
  [self applyFallbackToCovers];
  if (self.scene != nil) {
    [self createStripTargets:self.scene];
  }
}

- (void)leaveTallMode {
  _tallMode = NO;
  _tallStripHeight = 0;
  _tallColumnCount = 1;
  _tallColumnWidth = 0;
  for (PAGXStrip* strip in _strips) {
    [strip.target detach];
    [strip.target releaseTarget];
    strip.target = nil;
    strip.attached = NO;
    [strip.renderView removeFromSuperview];
    [strip.coverView removeFromSuperview];
  }
  [_strips removeAllObjects];
  self.renderView.hidden = NO;
  if (self.scene != nil) {
    PAGXRenderTarget* target = [self makeTargetForScene:self.scene];
    if (target == nil) {
      return;
    }
    self.target = target;
    __weak PAGXView* weakSelf = self;
    [target setFirstFrameHandler:^{
      [weakSelf handleFirstFrame];
    }];
    [target setPlaybackEndHandler:^{
      [weakSelf handlePlaybackEnd];
    }];
    [target setSlotVisibilityHandler:^(NSDictionary<NSString*, NSNumber*>* changes) {
      [weakSelf applySlotVisibilityChanges:changes];
    }];
    [target setRepeatCount:_repeatCount];
    [self updateTargetVisibility];
  }
}

- (void)applyFallbackToCovers {
  PAGXSpec* spec = self.spec;
  if (spec == nil) {
    return;
  }
  for (PAGXStrip* strip in _strips) {
    strip.coverView.slices = spec.fallback;
    strip.coverView.images = _fallbackImages;
    [strip.coverView setNeedsDisplay];
  }
}

/**
 * Reads the part of the view that is inside the window, in the coordinates of the view.
 */
- (void)updateTallVisibleRange {
  if (!_tallMode) {
    return;
  }
  UIWindow* window = self.window;
  if (window == nil) {
    _tallVisibleTop = 0;
    _tallVisibleBottom = 0;
    return;
  }
  CGRect inWindow = [self convertRect:self.bounds toView:window];
  CGRect visible = CGRectIntersection(inWindow, window.bounds);
  if (CGRectIsEmpty(visible)) {
    _tallVisibleTop = 0;
    _tallVisibleBottom = 0;
    return;
  }
  CGRect inSelf = [self convertRect:visible fromView:window];
  CGFloat top = inSelf.origin.y > 0 ? inSelf.origin.y : 0;
  CGFloat bottom = CGRectGetMaxY(inSelf);
  if (bottom > self.bounds.size.height) {
    bottom = self.bounds.size.height;
  }
  if (top > _lastTallVisibleTop) {
    _tallScrollDirection = 1;
  } else if (top < _lastTallVisibleTop) {
    _tallScrollDirection = -1;
  }
  _lastTallVisibleTop = top;
  _tallVisibleTop = top;
  _tallVisibleBottom = bottom;
}

/**
 * Keeps the strips that intersect the visible part of a tall static island alive, plus the next
 * row in the direction of the scroll, and recycles the others into the windows that are missing.
 * A recycled strip is covered by the fallback image until it has been drawn at its new window.
 */
- (void)updateTallStrips {
  if (!_tallMode) {
    return;
  }
  PAGXSpec* spec = self.spec;
  CGFloat width = self.bounds.size.width;
  CGFloat height = self.bounds.size.height;
  if (spec == nil || width <= 0 || height <= 0 || _tallStripHeight <= 0 || _tallColumnWidth <= 0) {
    return;
  }
  [self updateDisplay];
  if (_tallVisibleBottom <= _tallVisibleTop) {
    return;
  }
  NSInteger rowCount = (NSInteger)ceil(height / _tallStripHeight);
  NSInteger first = (NSInteger)floor(_tallVisibleTop / _tallStripHeight);
  NSInteger last = (NSInteger)floor((_tallVisibleBottom - 1) / _tallStripHeight);
  if (last < first) {
    last = first;
  }
  NSMutableArray<NSNumber*>* needed = [NSMutableArray array];
  NSInteger lastNeeded = last < rowCount - 1 ? last : rowCount - 1;
  for (NSInteger row = first; row <= lastNeeded; row++) {
    [needed addObject:@(row)];
  }
  if (_tallScrollDirection > 0 && last + 1 <= rowCount - 1) {
    [needed addObject:@(last + 1)];
  } else if (_tallScrollDirection < 0 && first - 1 >= 0) {
    [needed addObject:@(first - 1)];
  }
  NSMutableArray<NSArray<NSNumber*>*>* windows = [NSMutableArray array];
  for (NSNumber* row in needed) {
    for (NSInteger column = 0; column < _tallColumnCount; column++) {
      [windows addObject:@[ row, @(column) ]];
    }
  }
  NSMutableSet<NSArray<NSNumber*>*>* assigned = [NSMutableSet set];
  NSMutableArray<PAGXStrip*>* free = [NSMutableArray array];
  for (PAGXStrip* strip in _strips) {
    NSArray<NSNumber*>* window = @[ @(strip.index), @(strip.column) ];
    if (strip.index >= 0 && [windows containsObject:window] && ![assigned containsObject:window]) {
      [assigned addObject:window];
    } else {
      [free addObject:strip];
    }
  }
  for (NSArray<NSNumber*>* window in windows) {
    if ([assigned containsObject:window]) {
      continue;
    }
    PAGXStrip* strip = free.firstObject;
    if (strip == nil) {
      break;
    }
    [free removeObjectAtIndex:0];
    [self assignTallStrip:strip row:window[0].integerValue column:window[1].integerValue];
  }
  // The strip that owns the clock has to stay attached, so it takes over a window when it would
  // otherwise be left without one.
  PAGXStrip* driver = _strips.firstObject;
  if (driver != nil && driver.index < 0 && windows.count > 0) {
    NSArray<NSNumber*>* window = windows.lastObject;
    PAGXStrip* holder = nil;
    for (PAGXStrip* candidate in _strips) {
      if (candidate != driver && candidate.index == window[0].integerValue &&
          candidate.column == window[1].integerValue) {
        holder = candidate;
        break;
      }
    }
    if (holder != nil) {
      holder.index = -1;
      holder.ready = NO;
      holder.coverView.hidden = YES;
      [self detachStrip:holder];
      [self assignTallStrip:driver row:window[0].integerValue column:window[1].integerValue];
    }
  }
  // A strip that gave up its render surface under memory pressure gets it back once its window is
  // visible again.
  for (PAGXStrip* strip in _strips) {
    if (strip.released && strip.index >= first && strip.index <= last) {
      strip.released = NO;
      strip.ready = NO;
      strip.coverView.hidden = NO;
      [self attachStrip:strip];
    }
  }
  for (PAGXStrip* strip in _strips) {
    BOOL assignedToWindow = strip.index >= 0;
    strip.renderView.hidden = !assignedToWindow;
    if (!assignedToWindow) {
      strip.coverView.hidden = YES;
      [self detachStrip:strip];
    }
  }
}

- (void)assignTallStrip:(PAGXStrip*)strip row:(NSInteger)row column:(NSInteger)column {
  PAGXSpec* spec = self.spec;
  CGFloat top = row * _tallStripHeight;
  CGFloat left = column * _tallColumnWidth;
  CGFloat stripHeight = self.bounds.size.height - top;
  if (stripHeight > _tallStripHeight) {
    stripHeight = _tallStripHeight;
  }
  if (stripHeight < 1) {
    stripHeight = 1;
  }
  CGFloat stripWidth = self.bounds.size.width - left;
  if (stripWidth > _tallColumnWidth) {
    stripWidth = _tallColumnWidth;
  }
  if (stripWidth < 1) {
    stripWidth = 1;
  }
  strip.index = row;
  strip.column = column;
  strip.ready = NO;
  strip.released = NO;
  CGFloat screenScale = self.contentScaleFactor;
  // The content offset of the display options is in surface pixels, while the strip frame is in
  // points.
  strip.offsetX = static_cast<float>(-left * screenScale);
  strip.offsetY = static_cast<float>(-top * screenScale);
  CGRect frame = CGRectMake(left, top, stripWidth, stripHeight);
  strip.renderView.frame = frame;
  strip.coverView.frame = frame;
  strip.coverView.contentTop = top;
  strip.coverView.contentLeft = left;
  strip.coverView.pointScale = spec.size.width > 0 ? self.bounds.size.width / spec.size.width : 1;
  strip.coverView.hidden = NO;
  [strip.coverView setNeedsDisplay];
  strip.renderView.layer.contentsScale = screenScale;
  PAGXViewMetalLayer* layer = (PAGXViewMetalLayer*)strip.renderView.layer;
  CGSize drawableSize = CGSizeMake(stripWidth * screenScale, stripHeight * screenScale);
  layer.drawableSize = drawableSize;
  PAGXRenderTarget* target = strip.target;
  if (target == nil) {
    return;
  }
  if (strip.attached) {
    [target resize:drawableSize];
  }
  __weak PAGXView* weakSelf = self;
  NSInteger assignedRow = row;
  NSInteger assignedColumn = column;
  [target setDrawHandler:^{
    [weakSelf strip:strip didDrawRow:assignedRow column:assignedColumn];
  }];
  [target setDisplayZoom:_displayZoom
                 offsetX:strip.offsetX
                 offsetY:strip.offsetY
              renderMode:RenderModeDirect];
  [self attachStrip:strip];
}

- (void)strip:(PAGXStrip*)strip didDrawRow:(NSInteger)row column:(NSInteger)column {
  if (strip.index != row || strip.column != column) {
    return;
  }
  strip.ready = YES;
  strip.coverView.hidden = YES;
}

- (void)didMoveToWindow {
  [super didMoveToWindow];
  [self updateObservedScrollView];
  [self updateTargetVisibility];
}

- (void)setHidden:(BOOL)hidden {
  [super setHidden:hidden];
  [self updateTargetVisibility];
}

- (void)setAlpha:(CGFloat)alpha {
  [super setAlpha:alpha];
  [self updateTargetVisibility];
}

// Tells every render target whether the view is visible, so that a memory warning can release the
// window surfaces of the targets that are not visible.
- (void)updateTargetVisibility {
  BOOL visible = self.window != nil && !self.hidden && self.alpha > 0;
  [self.target setVisible:visible];
  for (PAGXStrip* strip in _strips) {
    [strip.target setVisible:visible];
  }
}

- (void)updateObservedScrollView {
  UIScrollView* scroll = nil;
  UIView* parent = self.superview;
  while (parent != nil) {
    if ([parent isKindOfClass:[UIScrollView class]]) {
      scroll = (UIScrollView*)parent;
      break;
    }
    parent = parent.superview;
  }
  if (scroll == _observedScrollView) {
    return;
  }
  [self stopObservingScrollView];
  if (scroll != nil) {
    [scroll addObserver:self
             forKeyPath:@"contentOffset"
                options:NSKeyValueObservingOptionNew
                context:TallScrollObservationContext];
    _observedScrollView = scroll;
  }
}

- (void)stopObservingScrollView {
  UIScrollView* scroll = _observedScrollView;
  if (scroll != nil) {
    [scroll removeObserver:self forKeyPath:@"contentOffset" context:TallScrollObservationContext];
    _observedScrollView = nil;
  }
}

- (void)observeValueForKeyPath:(NSString*)keyPath
                      ofObject:(id)object
                        change:(NSDictionary*)change
                       context:(void*)context {
  if (context != TallScrollObservationContext) {
    [super observeValueForKeyPath:keyPath ofObject:object change:change context:context];
    return;
  }
  [self updateTallVisibleRange];
  [self updateTallStrips];
}

- (void)attachStrip:(PAGXStrip*)strip {
  PAGXRenderTarget* target = strip.target;
  if (target == nil || _degraded || strip.attached || strip.index < 0) {
    return;
  }
  strip.attached = YES;
  [target attachMetalLayer:(CAMetalLayer*)strip.renderView.layer];
}

- (void)detachStrip:(PAGXStrip*)strip {
  if (!strip.attached) {
    return;
  }
  strip.attached = NO;
  [strip.target detach];
}

- (void)scrollViewDidScroll:(UIScrollView*)scrollView {
  CGFloat offset = scrollView.contentOffset.y;
  if (offset > _lastContentOffsetY) {
    _scrollDirection = 1;
  } else if (offset < _lastContentOffsetY) {
    _scrollDirection = -1;
  }
  _lastContentOffsetY = offset;
  [self updateStrips];
  [self refreshAccessibility];
}

- (void)buildFallback:(PAGXSpec*)spec {
  for (UIImageView* view in self.fallbackViews) {
    [view removeFromSuperview];
  }
  [self.fallbackViews removeAllObjects];
  [_fallbackImages removeAllObjects];
  NSUInteger insertIndex = 0;
  for (PAGXFallbackSlice* slice in spec.fallback) {
    NSURL* url = ResolveResource(slice.resource, spec.subdirectory, spec.bundle);
    UIImage* image = url != nil ? [UIImage imageWithContentsOfFile:url.path] : nil;
    if (image == nil) {
      NSLog(@"PAGXView: missing fallback image %@", slice.resource);
    }
    UIImageView* imageView = [[UIImageView alloc] initWithImage:image];
    imageView.contentMode = UIViewContentModeScaleToFill;
    imageView.userInteractionEnabled = NO;
    if (_contentView != nil) {
      [_contentView insertSubview:imageView atIndex:insertIndex++];
    } else {
      [self insertSubview:imageView belowSubview:self.renderView];
    }
    [self.fallbackViews addObject:imageView];
    [_fallbackImages addObject:image != nil ? (id)image : (id)[NSNull null]];
  }
  for (PAGXStrip* strip in _strips) {
    strip.coverView.slices = spec.fallback;
    strip.coverView.images = _fallbackImages;
    [strip.coverView setNeedsDisplay];
  }
  [self showFallback];
}
- (void)showFallback {
  for (UIImageView* view in self.fallbackViews) {
    view.hidden = NO;
  }
  if (_scrollView == nil && !_tallMode) {
    self.renderView.hidden = YES;
  }
}

- (void)hideFallback {
  for (UIImageView* view in self.fallbackViews) {
    view.hidden = YES;
  }
  if (_scrollView == nil && !_tallMode) {
    self.renderView.hidden = NO;
  }
}

- (void)handleFirstFrame {
  if (_firstFrameDelivered) {
    return;
  }
  _firstFrameDelivered = YES;
  [self hideFallback];
  [self refreshAccessibility];
  if (self.onFirstFrame != nil) {
    self.onFirstFrame();
  }
}

- (void)releaseLoadedScene {
  [_target detach];
  [_target releaseTarget];
  _target = nil;
  _attached = NO;
  _sceneLoaded = NO;
  _lastDrawableSize = CGSizeZero;
  _displayZoom = 1;
  _displayOffsetX = 0;
  _displayOffsetY = 0;
  [self.resolvedSlotRects removeAllObjects];
  [self.slotVisibility removeAllObjects];
  [self.warnedSlots removeAllObjects];
  _assignedStripHeight = 0;
  _lastScale = 0;
  _lastLayoutWidth = 0;
  for (PAGXStrip* strip in _strips) {
    [strip.target detach];
    [strip.target releaseTarget];
    strip.target = nil;
    strip.attached = NO;
    strip.ready = NO;
    strip.index = -1;
    strip.column = 0;
    strip.offsetX = 0;
    strip.offsetY = 0;
    strip.coverView.hidden = YES;
  }
  [_scene releaseScene];
  _scene = nil;
}

- (void)notifyError:(NSInteger)code message:(NSString*)message {
  NSLog(@"PAGXView: %@", message);
  if (code == PAGXErrorCodeLoadFailed || code == PAGXErrorCodeUnsupportedFeature ||
      code == PAGXErrorCodeGPUUnavailable) {
    _lastDegradingErrorCode = code;
    _lastDegradingErrorMessage = message;
  }
  if (self.onError != nil) {
    self.onError(code, message);
  }
}

// A listener attached after the first frame was delivered is called at once.
- (void)setOnFirstFrame:(void (^)(void))onFirstFrame {
  _onFirstFrame = [onFirstFrame copy];
  if (_firstFrameDelivered && _onFirstFrame != nil) {
    dispatch_async(dispatch_get_main_queue(), _onFirstFrame);
  }
}

// A listener attached after a degrading error was delivered is called at once.
- (void)setOnError:(void (^)(NSInteger code, NSString* message))onError {
  _onError = [onError copy];
  if (_onError != nil && _lastDegradingErrorCode != 0) {
    NSInteger code = _lastDegradingErrorCode;
    NSString* message = _lastDegradingErrorMessage;
    dispatch_async(dispatch_get_main_queue(), ^{
      onError(code, message);
    });
  }
}

/**
 * Shows the fallback image, stops attaching render surfaces and reports why the island cannot be
 * displayed. A view that is already degraded keeps its first report.
 */
- (void)degradeWithCode:(NSInteger)code message:(NSString*)message {
  if (_degraded) {
    return;
  }
  _degraded = YES;
  [self showFallback];
  [self notifyError:code message:message];
  [self refreshAccessibility];
}

/**
 * Creates one render target for the scene and reports a target that could not be created. Returns
 * nil when the island has to stay degraded.
 */
- (PAGXRenderTarget*)makeTargetForScene:(PAGXScene*)scene {
  PAGXRenderTarget* target = [[PAGXRenderTarget alloc] initWithScene:scene];
  if (target == nil) {
    [self degradeWithCode:PAGXErrorCodeLoadFailed message:@"Failed to create the render target."];
    return nil;
  }
  __weak PAGXView* weakSelf = self;
  [target setWindowFailureHandler:^{
    [weakSelf degradeWithCode:PAGXErrorCodeGPUUnavailable
                      message:@"Failed to create the GPU device or the window surface."];
  }];
  return target;
}

- (BOOL)setValue:(id)value type:(PAGXValueType)type forField:(NSString*)name {
  if (name == nil) {
    return NO;
  }
  PAGXViewPendingValue* previous = self.pendingValues[name];
  if (previous != nil && previous.type == type &&
      (previous.value == value || [previous.value isEqual:value])) {
    // The value is the one the view already holds, so nothing is sent to the render thread.
    return YES;
  }
  PAGXViewPendingValue* pending = [[PAGXViewPendingValue alloc] init];
  pending.type = type;
  pending.value = value;
  self.pendingValues[name] = pending;
  [self.explicitFields addObject:name];
  PAGXViewModel* viewModel = self.scene.viewModel;
  if (viewModel == nil) {
    [self refreshAccessibility];
    return YES;
  }
  BOOL applied = [self applyValue:pending forField:name viewModel:viewModel];
  [self refreshAccessibility];
  return applied;
}

- (BOOL)applyValue:(PAGXViewPendingValue*)pending
          forField:(NSString*)name
         viewModel:(PAGXViewModel*)viewModel {
  PAGXValueType declared = [viewModel propertyTypeForName:name];
  if (declared != pending.type) {
    NSString* message = [NSString stringWithFormat:@"PAGXView: field %@ has type %ld, not %ld.",
                                                   name, (long)declared, (long)pending.type];
    NSAssert(NO, @"%@", message);
    NSLog(@"%@", message);
    return NO;
  }
  id value = pending.value;
  BOOL reset = value == [NSNull null];
  switch (pending.type) {
    case PAGXValueTypeString:
      return reset ? [viewModel resetName:name] : [viewModel setString:value forName:name];
    case PAGXValueTypeNumber:
      return reset ? [viewModel resetName:name]
                   : [viewModel setNumber:[value doubleValue] forName:name];
    case PAGXValueTypeBoolean:
      return reset ? [viewModel resetName:name]
                   : [viewModel setBoolean:[value boolValue] forName:name];
    case PAGXValueTypeColor:
      return reset ? [viewModel resetName:name]
                   : [viewModel setColorARGB:[value unsignedIntValue] forName:name];
    case PAGXValueTypeImage:
      return [viewModel setImage:reset ? nil : value forName:name];
    default:
      return NO;
  }
}

- (BOOL)setString:(NSString*)value forField:(NSString*)name {
  return [self setValue:value != nil ? value : [NSNull null]
                   type:PAGXValueTypeString
               forField:name];
}

- (BOOL)setNumber:(double)value forField:(NSString*)name {
  return [self setValue:@(value) type:PAGXValueTypeNumber forField:name];
}

- (BOOL)setBoolean:(BOOL)value forField:(NSString*)name {
  return [self setValue:@(value) type:PAGXValueTypeBoolean forField:name];
}

- (BOOL)setColorARGB:(uint32_t)argb forField:(NSString*)name {
  return [self setValue:@(argb) type:PAGXValueTypeColor forField:name];
}

- (BOOL)setImage:(PAGXImage*)image forField:(NSString*)name {
  return [self setValue:image != nil ? image : [NSNull null] type:PAGXValueTypeImage forField:name];
}

- (void)resetField:(NSString*)name {
  if (name == nil) {
    return;
  }
  self.pendingValues[name] = nil;
  [self.explicitFields addObject:name];
  PAGXViewModel* viewModel = self.scene.viewModel;
  if (viewModel != nil) {
    [viewModel resetName:name];
  }
  [self refreshAccessibility];
}

- (void)setLabel:(NSString*)label forHotspot:(NSString*)hotspotId {
  if (hotspotId == nil) {
    return;
  }
  self.hotspotLabels[hotspotId] = label != nil ? label : @"";
  [self refreshAccessibility];
}

- (void)refreshAccessibility {
  NSMutableArray<id>* hotspotElements = [NSMutableArray array];
  PAGXSpec* spec = self.spec;
  CGFloat scale = 0;
  if (spec != nil && spec.size.width > 0 && self.bounds.size.width > 0) {
    scale = self.bounds.size.width / spec.size.width;
  }
  if (spec != nil && scale > 0) {
    if (_degraded) {
      for (PAGXHotspotRect* declared in spec.hotspots) {
        [hotspotElements addObject:[self elementForHotspot:declared.hotspotId
                                                      rect:declared.rect
                                                     scale:scale
                                                  declared:declared.label]];
      }
    } else if (_sceneLoaded && self.scene != nil) {
      PAGXRenderTarget* target = [self queryTarget];
      if (target != nil) {
        for (PAGXRoleLayer* layer in [self.scene layersWithRole:PAGXLayerRoleHotspot]) {
          if (![target isLayerVisible:layer]) {
            continue;
          }
          CGRect bounds = [target globalLayoutBoundsOfLayer:layer zoom:1 offsetX:0 offsetY:0];
          if (CGRectIsNull(bounds) || CGRectIsEmpty(bounds)) {
            continue;
          }
          NSString* declaredLabel = nil;
          for (PAGXHotspotRect* declared in spec.hotspots) {
            if ([declared.hotspotId isEqualToString:layer.layerId]) {
              declaredLabel = declared.label;
              break;
            }
          }
          [hotspotElements addObject:[self elementForHotspot:layer.layerId
                                                        rect:bounds
                                                       scale:scale
                                                    declared:declaredLabel]];
        }
      }
    }
  }
  self.hotspotElements = hotspotElements;
  NSMutableArray<id>* elements = [NSMutableArray arrayWithArray:hotspotElements];
  for (UIView* view in self.slotViews.allValues) {
    if (!view.hidden && (_scrollView == nil || ![view isDescendantOfView:_scrollView])) {
      [elements addObject:view];
    }
  }
  if (_scrollView != nil) {
    [elements addObject:_scrollView];
  }
  self.accessibilityElements = elements;
}

- (id)elementForHotspot:(NSString*)hotspotId
                   rect:(CGRect)rect
                  scale:(CGFloat)scale
               declared:(NSString*)declaredLabel {
  PAGXHotspotAccessibilityElement* element =
      [[PAGXHotspotAccessibilityElement alloc] initWithAccessibilityContainer:self];
  element.hotspotId = hotspotId;
  element.accessibilityIdentifier = hotspotId;
  element.accessibilityLabel = [self labelForHotspot:hotspotId declared:declaredLabel];
  element.accessibilityTraits = UIAccessibilityTraitButton;
  // The hotspot rectangles are in the content coordinates of the scroll container, while the
  // element lives in the coordinate space of the view.
  CGFloat contentOffsetY = _scrollView != nil ? _scrollView.contentOffset.y : 0;
  element.accessibilityFrameInContainerSpace =
      CGRectMake(rect.origin.x * scale, rect.origin.y * scale - contentOffsetY,
                 rect.size.width * scale, rect.size.height * scale);
  __weak PAGXView* weakSelf = self;
  element.activateHandler = ^(NSString* identifier) {
    PAGXView* strongSelf = weakSelf;
    if (strongSelf != nil && strongSelf.onHotspot != nil) {
      strongSelf.onHotspot(identifier);
    }
  };
  return element;
}

- (NSString*)labelForHotspot:(NSString*)hotspotId declared:(NSString*)declaredLabel {
  NSString* override = self.hotspotLabels[hotspotId];
  if (override != nil) {
    return override;
  }
  if (declaredLabel.length > 0) {
    return [self resolvePlaceholders:declaredLabel];
  }
  return ActionNameOf(hotspotId);
}

- (NSString*)resolvePlaceholders:(NSString*)text {
  NSMutableString* result = [NSMutableString string];
  NSUInteger length = text.length;
  NSUInteger index = 0;
  while (index < length) {
    unichar character = [text characterAtIndex:index];
    if (character == '{') {
      if (index + 1 < length && [text characterAtIndex:index + 1] == '{') {
        [result appendString:@"{"];
        index += 2;
        continue;
      }
      NSRange closing = [text rangeOfString:@"}"
                                    options:0
                                      range:NSMakeRange(index + 1, length - index - 1)];
      if (closing.location == NSNotFound) {
        [result appendString:[text substringFromIndex:index]];
        break;
      }
      NSString* field =
          [text substringWithRange:NSMakeRange(index + 1, closing.location - index - 1)];
      NSString* value = [self.scene.viewModel stringForName:field];
      [result appendString:value != nil ? value : @""];
      index = closing.location + 1;
      continue;
    }
    if (character == '}' && index + 1 < length && [text characterAtIndex:index + 1] == '}') {
      [result appendString:@"}"];
      index += 2;
      continue;
    }
    [result appendFormat:@"%C", character];
    index++;
  }
  return result;
}

- (NSArray<id>*)testHotspotElements {
  return self.hotspotElements;
}

- (void)setSlotView:(UIView*)view forName:(NSString*)name {
  UIView* parent = _contentView != nil ? _contentView : self;
  UIView* previous = self.slotViews[name];
  if (previous != nil) {
    [previous removeFromSuperview];
    [self.slotViews removeObjectForKey:name];
  }
  if (view != nil) {
    self.slotViews[name] = view;
    [parent addSubview:view];
  }
  [self setNeedsLayout];
  [self refreshAccessibility];
}

- (CGRect)slotIslandRectNamed:(NSString*)name {
  for (PAGXSlotRect* rect in self.spec.slots) {
    if (![rect.name isEqualToString:name]) {
      continue;
    }
    if (_sceneLoaded) {
      NSValue* resolved = self.resolvedSlotRects[name];
      if (resolved != nil) {
        return resolved.CGRectValue;
      }
#if DEBUG
      if (![self.warnedSlots containsObject:name]) {
        [self.warnedSlots addObject:name];
        NSLog(@"PAGXView: the scene has no slot layer named %@.", rect.slotId);
      }
#endif
    }
    return rect.rect;
  }
  return CGRectNull;
}

// Whether the layer of the named slot is visible. A slot whose layer is hidden shows no view, so
// that the island decides what the area looks like.
- (BOOL)isSlotVisibleNamed:(NSString*)name {
  NSNumber* visible = self.slotVisibility[name];
  return visible == nil ? YES : visible.boolValue;
}

- (void)applySlotVisibilityChanges:(NSDictionary<NSString*, NSNumber*>*)changes {
  PAGXSpec* spec = self.spec;
  if (spec == nil) {
    return;
  }
  BOOL changed = NO;
  for (NSString* layerId in changes) {
    for (PAGXSlotRect* declared in spec.slots) {
      if (![declared.slotId isEqualToString:layerId]) {
        continue;
      }
      NSNumber* visible = changes[layerId];
      if (![self.slotVisibility[declared.name] isEqualToNumber:visible]) {
        self.slotVisibility[declared.name] = visible;
        changed = YES;
      }
    }
  }
  if (!changed) {
    return;
  }
  for (NSString* name in self.slotViews) {
    UIView* view = self.slotViews[name];
    CGRect rect = [self slotIslandRectNamed:name];
    view.hidden = CGRectIsNull(rect) || ![self isSlotVisibleNamed:name];
  }
  [self refreshAccessibility];
  [self setNeedsLayout];
}

// Tells the host which fonts the island needs and the process-wide registry does not resolve. The
// island is still displayed: the shaper covers the text with its fallback fonts.
- (void)reportMissingFonts:(PAGXScene*)scene {
  NSArray<PAGXFontRequirement*>* missing = [scene missingFonts];
  if (missing.count == 0) {
    return;
  }
  NSMutableString* message =
      [NSMutableString stringWithString:@"The island needs fonts that are not registered:"];
  for (PAGXFontRequirement* font in missing) {
    [message appendFormat:@" %@ %@;", font.family, font.style];
  }
  [message appendString:@" register them with [PAGXFonts registerSystemFamily:style:] or "
                        @"[PAGXFonts registerPath:ttcIndex:family:style:]."];
#if DEBUG
  NSLog(@"PAGXView: %@", message);
#endif
  if (self.onError != nil) {
    self.onError(PAGXErrorCodeFontMissing, message);
  }
}

- (void)resolveSlotRects {
  [self.resolvedSlotRects removeAllObjects];
  PAGXSpec* spec = self.spec;
  PAGXScene* scene = self.scene;
  PAGXRenderTarget* target = [self queryTarget];
  if (spec == nil || scene == nil || target == nil || spec.slots.count == 0) {
    return;
  }
  NSArray<PAGXRoleLayer*>* layers = [scene layersWithRole:PAGXLayerRoleSlot];
  for (PAGXSlotRect* declared in spec.slots) {
    PAGXRoleLayer* layer = nil;
    for (PAGXRoleLayer* candidate in layers) {
      if ([candidate.layerId isEqualToString:declared.slotId]) {
        layer = candidate;
        break;
      }
    }
    if (layer == nil) {
      continue;
    }
    // The slot rectangle is the layout rectangle at zoom 1 and no offset, which is the island
    // coordinate system the view scales from.
    CGRect bounds = [target globalLayoutBoundsOfLayer:layer zoom:1 offsetX:0 offsetY:0];
    if (CGRectIsNull(bounds) || CGRectIsEmpty(bounds)) {
      continue;
    }
    self.resolvedSlotRects[declared.name] = [NSValue valueWithCGRect:bounds];
  }
}

- (BOOL)pointInsideSlot:(CGPoint)point {
  CGFloat contentY = point.y + [self contentTop];
  for (UIView* view in self.slotViews.allValues) {
    if (view.hidden || view.bounds.size.width <= 0 || view.bounds.size.height <= 0) {
      continue;
    }
    if (CGRectContainsPoint(view.frame, CGPointMake(point.x, contentY))) {
      return YES;
    }
  }
  return NO;
}

/**
 * Turns a point in the coordinates of a surface's frame, in points, into the surface pixels that
 * the display options and the scene hit test use.
 */
- (CGPoint)surfacePointForPoint:(CGPoint)point {
  CGFloat screenScale = self.contentScaleFactor;
  return CGPointMake(point.x * screenScale, point.y * screenScale);
}

- (NSString*)hotspotIdAtPoint:(CGPoint)point {
  if ([self pointInsideSlot:point]) {
    return nil;
  }
  if (_degraded) {
    return [self declaredHotspotIdAtPoint:point];
  }
  if (_scrollView != nil) {
    return [self stripHotspotIdAtPoint:point];
  }
  if (_tallMode) {
    return [self tallStripHotspotIdAtPoint:point];
  }
  if (self.target == nil) {
    return nil;
  }
  return [self.target hitTestHotspotAtPoint:[self surfacePointForPoint:point]].layerId;
}

/**
 * Asks the strip that covers the touched part of a tall static island which hotspot lies under the
 * point. The point is turned into the coordinates of that strip's own window.
 */
- (NSString*)tallStripHotspotIdAtPoint:(CGPoint)point {
  if (_tallStripHeight <= 0 || _tallColumnWidth <= 0 || point.y < 0 || point.x < 0) {
    return nil;
  }
  NSInteger row = static_cast<NSInteger>(floor(point.y / _tallStripHeight));
  NSInteger column = static_cast<NSInteger>(floor(point.x / _tallColumnWidth));
  PAGXStrip* strip = nil;
  for (PAGXStrip* candidate in _strips) {
    if (candidate.index == row && candidate.column == column) {
      strip = candidate;
      break;
    }
  }
  if (strip == nil || strip.target == nil) {
    return nil;
  }
  CGPoint inStrip =
      CGPointMake(point.x - column * _tallColumnWidth, point.y - row * _tallStripHeight);
  return [strip.target hitTestHotspotAtPoint:[self surfacePointForPoint:inStrip]].layerId;
}

/**
 * Asks the strip that covers the touched content which hotspot lies under the point. The point is
 * turned into the coordinates of that strip's own window.
 */
- (NSString*)stripHotspotIdAtPoint:(CGPoint)point {
  CGFloat contentY = point.y + [self contentTop];
  CGFloat stripHeight = self.bounds.size.height;
  if (stripHeight <= 0 || contentY < 0) {
    return nil;
  }
  NSInteger index = static_cast<NSInteger>(floor(contentY / stripHeight));
  PAGXStrip* strip = nil;
  for (PAGXStrip* candidate in _strips) {
    if (candidate.index == index) {
      strip = candidate;
      break;
    }
  }
  if (strip == nil || strip.target == nil) {
    return nil;
  }
  CGPoint inStrip = CGPointMake(point.x, contentY - index * stripHeight);
  return [strip.target hitTestHotspotAtPoint:[self surfacePointForPoint:inStrip]].layerId;
}

- (NSString*)declaredHotspotIdAtPoint:(CGPoint)point {
  PAGXSpec* spec = self.spec;
  if (spec == nil || spec.size.width <= 0 || self.bounds.size.width <= 0) {
    return nil;
  }
  CGFloat scale = self.bounds.size.width / spec.size.width;
  CGFloat contentY = point.y + [self contentTop];
  for (PAGXHotspotRect* declared in spec.hotspots.reverseObjectEnumerator) {
    CGRect rect = CGRectMake(declared.rect.origin.x * scale, declared.rect.origin.y * scale,
                             declared.rect.size.width * scale, declared.rect.size.height * scale);
    if (CGRectContainsPoint(rect, CGPointMake(point.x, contentY))) {
      return declared.hotspotId;
    }
  }
  return nil;
}

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
  UITouch* touch = [touches anyObject];
  if (touch == nil || ![self testTouchBeganAtPoint:[touch locationInView:self]
                                         timestamp:touch.timestamp]) {
    [super touchesBegan:touches withEvent:event];
  }
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
  UITouch* touch = [touches anyObject];
  if (touch == nil || _downHotspot == nil) {
    [super touchesMoved:touches withEvent:event];
    return;
  }
  [self testTouchMovedToPoint:[touch locationInView:self] timestamp:touch.timestamp];
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
  UITouch* touch = [touches anyObject];
  if (touch == nil || ![self testTouchEndedAtPoint:[touch locationInView:self]
                                         timestamp:touch.timestamp]) {
    [super touchesEnded:touches withEvent:event];
  }
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
  [self testTouchCancelled];
  [super touchesCancelled:touches withEvent:event];
}

- (BOOL)testTouchBeganAtPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp {
  NSString* hotspotId = [self hotspotIdAtPoint:point];
  _downHotspot = hotspotId;
  _pressedReported = hotspotId != nil;
  _gestureCancelled = NO;
  _downPoint = point;
  _downTimestamp = timestamp;
  if (hotspotId != nil && self.onHotspotPressed != nil) {
    self.onHotspotPressed(hotspotId, YES);
  }
  return hotspotId != nil;
}

- (void)testTouchMovedToPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp {
  NSString* hotspotId = _downHotspot;
  if (hotspotId == nil) {
    return;
  }
  [self cancelGestureIfNeeded:hotspotId point:point timestamp:timestamp];
}

- (BOOL)testTouchEndedAtPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp {
  NSString* hotspotId = _downHotspot;
  _downHotspot = nil;
  if (hotspotId == nil) {
    return NO;
  }
  [self cancelGestureIfNeeded:hotspotId point:point timestamp:timestamp];
  if (_pressedReported) {
    _pressedReported = NO;
    if (self.onHotspotPressed != nil) {
      self.onHotspotPressed(hotspotId, NO);
    }
  }
  if (!_gestureCancelled && [[self hotspotIdAtPoint:point] isEqualToString:hotspotId]) {
    if (self.onHotspot != nil) {
      self.onHotspot(hotspotId);
    }
  }
  return YES;
}

- (void)testTouchCancelled {
  NSString* hotspotId = _downHotspot;
  _downHotspot = nil;
  if (hotspotId != nil && _pressedReported) {
    _pressedReported = NO;
    if (self.onHotspotPressed != nil) {
      self.onHotspotPressed(hotspotId, NO);
    }
  }
}

- (BOOL)testScrollTouchBeganAtContentPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp {
  if (_scrollView == nil) {
    return NO;
  }
  return [_scrollView forwardTouchBeganAtContentPoint:point timestamp:timestamp];
}

- (void)testScrollTouchMovedAtContentPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp {
  if (_scrollView == nil) {
    return;
  }
  [_scrollView forwardTouchMovedAtContentPoint:point timestamp:timestamp];
}

- (BOOL)testScrollTouchEndedAtContentPoint:(CGPoint)point timestamp:(NSTimeInterval)timestamp {
  if (_scrollView == nil) {
    return NO;
  }
  return [_scrollView forwardTouchEndedAtContentPoint:point timestamp:timestamp];
}

- (void)cancelGestureIfNeeded:(NSString*)hotspotId
                        point:(CGPoint)point
                    timestamp:(NSTimeInterval)timestamp {
  if (_gestureCancelled) {
    return;
  }
  CGFloat dx = point.x - _downPoint.x;
  CGFloat dy = point.y - _downPoint.y;
  CGFloat slop = TouchSlopPoints();
  if (dx * dx + dy * dy <= slop * slop && timestamp - _downTimestamp <= LongPressTimeout()) {
    return;
  }
  _gestureCancelled = YES;
  if (_pressedReported) {
    _pressedReported = NO;
    if (self.onHotspotPressed != nil) {
      self.onHotspotPressed(hotspotId, NO);
    }
  }
}

- (void)play {
  if ([PAGXView testFreezeProgress] != nil) {
    return;
  }
  _playbackRequested = @YES;
  [[self queryTarget] setPlaying:YES];
}

- (void)pause {
  _playbackRequested = @NO;
  [[self queryTarget] setPlaying:NO];
}

- (void)setRepeatCount:(NSInteger)repeatCount {
  _repeatCount = repeatCount;
  [[self queryTarget] setRepeatCount:repeatCount];
}

- (void)handlePlaybackEnd {
  _playbackRequested = @NO;
  if (self.onPlaybackEnd != nil) {
    self.onPlaybackEnd();
  }
}

- (void)setProgress:(double)progress {
  _progress = progress;
  [[self queryTarget] setProgress:progress];
}

- (void)setTheme:(PAGXTheme*)theme {
  _theme = theme;
  [self applyTheme];
}

- (void)applyTheme {
  PAGXSpec* spec = self.spec;
  if (spec.themeFields.count == 0) {
    return;
  }
  PAGXViewModel* viewModel = self.scene.viewModel;
  if (viewModel == nil) {
    return;
  }
  PAGXTheme* theme = self.theme;
  if (theme == nil && PAGXTheme.viewProvider != nil) {
    theme = PAGXTheme.viewProvider(self.traitCollection);
  }
  for (NSString* field in spec.themeFields) {
    if ([self.explicitFields containsObject:field]) {
      continue;
    }
    NSString* token = spec.themeFields[field];
    NSNumber* color = theme.colorsARGB[token];
    if (color != nil) {
      [viewModel setColorARGB:color.unsignedIntValue forName:field];
    } else {
#if DEBUG
      if ([self.warnedThemeTokens addObject:token]) {
        NSLog(@"PAGXView: the theme has no color for the token %@ of the field %@.", token, field);
      }
#endif
      [viewModel resetName:field];
    }
  }
}

- (void)traitCollectionDidChange:(UITraitCollection*)previousTraitCollection {
  [super traitCollectionDidChange:previousTraitCollection];
  if (@available(iOS 13.0, *)) {
    if (previousTraitCollection == nil ||
        previousTraitCollection.userInterfaceStyle != self.traitCollection.userInterfaceStyle) {
      [self applyTheme];
    }
  }
}

- (UIScrollView*)scrollView {
  return _scrollView;
}

- (void)setContentInsets:(UIEdgeInsets)contentInsets {
  _contentInsets = contentInsets;
  _scrollView.contentInset = contentInsets;
  [self updateStrips];
}

- (UIImage*)snapshotFull:(BOOL)full {
  PAGXSpec* spec = self.spec;
  CGFloat width = self.bounds.size.width > 1.0 ? self.bounds.size.width : 1.0;
  CGFloat height = self.bounds.size.height > 1.0 ? self.bounds.size.height : 1.0;
  if (full && spec != nil && spec.size.width > 0) {
    CGFloat contentHeight = spec.size.height * width / spec.size.width;
    height = contentHeight > 1.0 ? contentHeight : 1.0;
  }
  CGFloat contentTop = full ? 0 : [self contentTop];
  // The island is rendered at the pixels of the screen: the offscreen surface has the size of the
  // view in pixels, the content offset moves it by the same amount in pixels, and the renderer
  // keeps the size in points so that the image scales like the layer it was drawn from.
  CGFloat screenScale = self.contentScaleFactor;
  // A degraded view shows the fallback image on screen, so its snapshot holds the same image and
  // does not render the island offscreen.
  BOOL degraded = _degraded;
  UIImage* image = nil;
  if (!degraded) {
    image =
        [[self queryTarget] snapshotWithSize:CGSizeMake(width * screenScale, height * screenScale)
                                        zoom:_displayZoom
                                     offsetX:0
                                     offsetY:static_cast<float>(-contentTop * screenScale)];
  }
  NSArray* fallbackImages = _fallbackImages;
  UIGraphicsImageRendererFormat* format = [UIGraphicsImageRendererFormat defaultFormat];
  format.scale = screenScale;
  // The automatic range follows the screen and yields an extended sRGB image on newer systems,
  // whose colors shift when they are read back as standard sRGB pixels.
  format.preferredRange = UIGraphicsImageRendererFormatRangeStandard;
  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(width, height) format:format];
  return [renderer imageWithActions:^(UIGraphicsImageRendererContext* context) {
    if (degraded && spec != nil && spec.size.width > 0) {
      CGFloat scale = width / spec.size.width;
      for (NSUInteger index = 0; index < spec.fallback.count && index < fallbackImages.count;
           index++) {
        id candidate = fallbackImages[index];
        if (candidate == [NSNull null]) {
          continue;
        }
        CGRect rect = spec.fallback[index].rect;
        [(UIImage*)candidate
            drawInRect:CGRectMake(rect.origin.x * scale, rect.origin.y * scale - contentTop,
                                  rect.size.width * scale, rect.size.height * scale)];
      }
    } else if (image != nil) {
      [image drawInRect:CGRectMake(0, 0, width, height)];
    }
    for (UIView* view in self.slotViews.allValues) {
      if (view.hidden) {
        continue;
      }
      // drawViewHierarchyInRect: draws into the given rect of the current context, so the context
      // has to be moved to the slot position first. UIKit refuses to render a hierarchy when the
      // host is not on screen, which happens in a test host, so the layer is rendered instead.
      CGContextSaveGState(context.CGContext);
      CGContextTranslateCTM(context.CGContext, view.frame.origin.x,
                            view.frame.origin.y - contentTop);
      if (![view drawViewHierarchyInRect:view.bounds afterScreenUpdates:YES]) {
        [view.layer renderInContext:context.CGContext];
      }
      CGContextRestoreGState(context.CGContext);
    }
  }];
}

- (void)applicationDidReceiveMemoryWarning:(NSNotification*)notification {
  (void)notification;
  [self releaseInvisibleStrips];
  [PAGXRenderTarget trimMemory];
}

// Releases the render surfaces that are not visible. The surfaces that stay keep drawing, and the
// strip that owns the clock of the scene moves onto a visible window first, so a timeline does not
// stop.
- (void)releaseInvisibleStrips {
  PAGXSpec* spec = self.spec;
  CGFloat width = self.bounds.size.width;
  CGFloat height = self.bounds.size.height;
  PAGXStrip* driver = _strips.firstObject;
  if (spec == nil || driver == nil || width <= 0 || height <= 0) {
    return;
  }
  NSInteger first = 0;
  NSInteger last = -1;
  if (_scrollView != nil) {
    CGFloat scale = width / spec.size.width;
    CGFloat contentHeight = spec.size.height * scale;
    CGFloat contentTop = [self contentTop];
    CGFloat visibleTop = contentTop > 0 ? contentTop : 0;
    CGFloat visibleBottom = contentTop + height;
    if (visibleBottom > contentHeight) {
      visibleBottom = contentHeight;
    }
    if (visibleBottom <= visibleTop) {
      return;
    }
    first = static_cast<NSInteger>(floor(visibleTop / height));
    last = static_cast<NSInteger>(floor((visibleBottom - 1) / height));
    if (driver.index >= 0 && (driver.index < first || driver.index > last)) {
      PAGXStrip* holder = [self stripCoveringFirst:first last:last except:driver];
      if (holder == nil) {
        return;
      }
      NSInteger holderWindow = holder.index;
      NSInteger driverWindow = driver.index;
      [self assignStrip:driver index:holderWindow stripHeight:height contentHeight:contentHeight];
      [self assignStrip:holder index:driverWindow stripHeight:height contentHeight:contentHeight];
      [self releaseStrip:holder];
    }
  } else if (_tallMode && _tallStripHeight > 0 && _tallVisibleBottom > _tallVisibleTop) {
    NSInteger rowCount = static_cast<NSInteger>(ceil(height / _tallStripHeight));
    first = static_cast<NSInteger>(floor(_tallVisibleTop / _tallStripHeight));
    last = static_cast<NSInteger>(floor((_tallVisibleBottom - 1) / _tallStripHeight));
    if (last > rowCount - 1) {
      last = rowCount - 1;
    }
    if (driver.index >= 0 && (driver.index < first || driver.index > last)) {
      PAGXStrip* holder = [self stripCoveringFirst:first last:last except:driver];
      if (holder == nil) {
        return;
      }
      NSInteger holderRow = holder.index;
      NSInteger holderColumn = holder.column;
      NSInteger driverRow = driver.index;
      NSInteger driverColumn = driver.column;
      [self assignTallStrip:driver row:holderRow column:holderColumn];
      [self assignTallStrip:holder row:driverRow column:driverColumn];
      [self releaseStrip:holder];
    }
  } else {
    return;
  }
  for (PAGXStrip* strip in _strips) {
    if (strip.index < 0 || strip.released) {
      continue;
    }
    if (strip.index >= first && strip.index <= last) {
      continue;
    }
    [self releaseStrip:strip];
  }
}

- (PAGXStrip*)stripCoveringFirst:(NSInteger)first last:(NSInteger)last except:(PAGXStrip*)excluded {
  for (PAGXStrip* strip in _strips) {
    if (strip == excluded) {
      continue;
    }
    if (strip.index >= first && strip.index <= last) {
      return strip;
    }
  }
  return nil;
}

// Gives up the render surface of a strip while it keeps its window, so that the strip shows the
// fallback image until its window becomes visible again and it is attached once more.
- (void)releaseStrip:(PAGXStrip*)strip {
  strip.released = YES;
  strip.ready = NO;
  strip.coverView.hidden = NO;
  [strip.coverView setNeedsDisplay];
  [self detachStrip:strip];
}

- (id<CAMetalDrawable>)testLastDrawable {
  PAGXViewMetalLayer* layer = (PAGXViewMetalLayer*)self.renderView.layer;
  return layer.lastDrawable;
}

- (NSArray<PAGXStripInfo*>*)testStrips {
  NSMutableArray<PAGXStripInfo*>* result = [NSMutableArray array];
  for (NSUInteger slot = 0; slot < _strips.count; slot++) {
    PAGXStrip* strip = _strips[slot];
    PAGXStripInfo* info = [[PAGXStripInfo alloc] init];
    info.slot = static_cast<NSInteger>(slot);
    info.index = strip.index;
    info.frame = strip.renderView.frame;
    info.ready = strip.ready;
    info.covered = !strip.coverView.hidden;
    info.released = strip.released;
    info.drawable = ((PAGXViewMetalLayer*)strip.renderView.layer).lastDrawable;
    [result addObject:info];
  }
  return result;
}

- (NSArray<NSValue*>*)testSurfaceSizes {
  NSMutableArray<NSValue*>* sizes = [NSMutableArray array];
  if (!self.renderView.hidden) {
    [sizes addObject:[NSValue valueWithCGSize:self.renderView.bounds.size]];
  }
  for (PAGXStrip* strip in _strips) {
    if (!strip.renderView.hidden) {
      [sizes addObject:[NSValue valueWithCGSize:strip.renderView.bounds.size]];
    }
  }
  return sizes;
}

@end
