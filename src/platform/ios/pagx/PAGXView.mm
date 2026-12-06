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
#import "PAGXRenderTarget.h"
#import "PAGXScene.h"
#import "PAGXViewInternal.h"
#import "PAGXViewModel.h"

namespace {

constexpr int RenderModePartial = 1;

NSURL* ResolveResource(NSString* name, NSString* subdirectory, NSBundle* bundle) {
  NSBundle* resolved = bundle != nil ? bundle : [NSBundle mainBundle];
  return [resolved URLForResource:name withExtension:nil subdirectory:subdirectory];
}

}  // namespace

/**
 * A CAMetalLayer that keeps the last drawable handed to tgfx so the tests can read the presented
 * frame back.
 */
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

@interface PAGXViewPendingValue : NSObject
@property(nonatomic) PAGXValueType type;
@property(nonatomic, strong) id value;
@end

@implementation PAGXViewPendingValue
@end

@interface PAGXView () {
  NSInteger _loadGeneration;
  BOOL _degraded;
  BOOL _firstFrameDelivered;
  BOOL _attached;
  BOOL _playing;
  CGSize _lastDrawableSize;
}

@property(nonatomic, strong, nullable) PAGXScene* scene;
@property(nonatomic, strong, nullable) PAGXRenderTarget* target;
@property(nonatomic, strong) PAGXViewRenderView* renderView;
@property(nonatomic, strong) NSMutableArray<UIImageView*>* fallbackViews;
@property(nonatomic, strong) NSMutableDictionary<NSString*, UIView*>* slotViews;
@property(nonatomic, strong) NSMutableDictionary<NSString*, PAGXViewPendingValue*>* pendingValues;
@property(nonatomic, strong) NSMutableSet<NSString*>* explicitFields;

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
  _slotViews = [NSMutableDictionary dictionary];
  _pendingValues = [NSMutableDictionary dictionary];
  _explicitFields = [NSMutableSet set];
  _contentInsets = UIEdgeInsetsZero;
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
  [_target detach];
  [_target releaseTarget];
  [_scene releaseScene];
}

- (void)setSpec:(PAGXSpec*)spec {
  if (_spec == spec) {
    return;
  }
  _spec = spec;
  _loadGeneration++;
  [self releaseLoadedScene];
  _firstFrameDelivered = NO;
  _degraded = NO;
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
    _degraded = YES;
    [self showFallback];
    NSString* message =
        [NSString stringWithFormat:@"Unsupported features: %@",
                                   [[unsupported allObjects] componentsJoinedByString:@", "]];
    [self notifyError:PAGXErrorCodeUnsupportedFeature message:message];
    [self setNeedsLayout];
    return;
  }
  [self loadScene:spec];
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
      if (generation != self->_loadGeneration || self.spec != spec) {
        [scene releaseScene];
        return;
      }
      if (scene == nil) {
        self->_degraded = YES;
        [self showFallback];
        [self notifyError:PAGXErrorCodeLoadFailed
                  message:[NSString stringWithFormat:@"Failed to load %@", spec.asset]];
        return;
      }
      [self didLoadScene:scene];
    });
  });
}

- (void)didLoadScene:(PAGXScene*)scene {
  self.scene = scene;
  PAGXViewModel* viewModel = scene.viewModel;
  if (viewModel != nil) {
    for (NSString* name in self.pendingValues) {
      [self applyValue:self.pendingValues[name] forField:name viewModel:viewModel];
    }
  }
  [self applyTheme];

  PAGXRenderTarget* target = [[PAGXRenderTarget alloc] initWithScene:scene];
  self.target = target;
  __weak PAGXView* weakSelf = self;
  [target setFirstFrameHandler:^{
    [weakSelf handleFirstFrame];
  }];
  NSNumber* freeze = [PAGXView testFreezeProgress];
  if (freeze != nil) {
    [target setPlaying:NO];
    [target setProgress:freeze.doubleValue];
  } else {
    [target setPlaying:_playing];
    [target setProgress:self.progress];
  }
  [self setNeedsLayout];
  [self layoutIfNeeded];
}

- (void)layoutSubviews {
  [super layoutSubviews];
  PAGXSpec* spec = self.spec;
  if (spec == nil || spec.size.width <= 0) {
    return;
  }
  CGFloat scale = self.bounds.size.width / spec.size.width;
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
    PAGXSlotRect* rect = [self slotRectNamed:name];
    UIView* view = self.slotViews[name];
    if (rect == nil) {
      view.hidden = YES;
      continue;
    }
    view.hidden = NO;
    view.frame = CGRectMake(rect.rect.origin.x * scale, rect.rect.origin.y * scale,
                            rect.rect.size.width * scale, rect.rect.size.height * scale);
  }
  if (self.target != nil && !_attached && drawableSize.width > 0 && drawableSize.height > 0) {
    _attached = YES;
    [self.target attachMetalLayer:layer];
  }
  [self updateDisplay];
}

- (CGSize)intrinsicContentSize {
  PAGXSpec* spec = self.spec;
  CGFloat width = self.bounds.size.width;
  if (spec == nil || spec.size.width <= 0 || width <= 0) {
    return CGSizeMake(UIViewNoIntrinsicMetric, UIViewNoIntrinsicMetric);
  }
  return CGSizeMake(UIViewNoIntrinsicMetric, spec.size.height * width / spec.size.width);
}

- (CGSize)sizeThatFits:(CGSize)size {
  PAGXSpec* spec = self.spec;
  if (spec == nil || spec.size.width <= 0) {
    return CGSizeMake(size.width, 0);
  }
  return CGSizeMake(size.width, spec.size.height * size.width / spec.size.width);
}

- (void)updateDisplay {
  PAGXSpec* spec = self.spec;
  if (self.target == nil || spec == nil || spec.size.width <= 0 || self.bounds.size.width <= 0) {
    return;
  }
  CGFloat scale = self.bounds.size.width / spec.size.width;
  [self.target setDisplayZoom:(float)(scale * self.contentScaleFactor)
                      offsetX:0
                      offsetY:0
                   renderMode:RenderModePartial];
}

- (void)buildFallback:(PAGXSpec*)spec {
  for (UIImageView* view in self.fallbackViews) {
    [view removeFromSuperview];
  }
  [self.fallbackViews removeAllObjects];
  for (PAGXFallbackSlice* slice in spec.fallback) {
    NSURL* url = ResolveResource(slice.resource, spec.subdirectory, spec.bundle);
    UIImage* image = url != nil ? [UIImage imageWithContentsOfFile:url.path] : nil;
    if (image == nil) {
      NSLog(@"PAGXView: missing fallback image %@", slice.resource);
    }
    UIImageView* imageView = [[UIImageView alloc] initWithImage:image];
    imageView.contentMode = UIViewContentModeScaleToFill;
    imageView.userInteractionEnabled = NO;
    [self insertSubview:imageView belowSubview:self.renderView];
    [self.fallbackViews addObject:imageView];
  }
  [self showFallback];
}

- (void)showFallback {
  for (UIImageView* view in self.fallbackViews) {
    view.hidden = NO;
  }
  self.renderView.hidden = YES;
}

- (void)hideFallback {
  for (UIImageView* view in self.fallbackViews) {
    view.hidden = YES;
  }
  self.renderView.hidden = NO;
}

- (void)handleFirstFrame {
  if (_firstFrameDelivered) {
    return;
  }
  _firstFrameDelivered = YES;
  [self hideFallback];
  if (self.onFirstFrame != nil) {
    self.onFirstFrame();
  }
}

- (void)releaseLoadedScene {
  [_target detach];
  [_target releaseTarget];
  _target = nil;
  _attached = NO;
  _lastDrawableSize = CGSizeZero;
  [_scene releaseScene];
  _scene = nil;
}

- (void)notifyError:(NSInteger)code message:(NSString*)message {
  NSLog(@"PAGXView: %@", message);
  if (self.onError != nil) {
    self.onError(code, message);
  }
}

- (BOOL)setValue:(id)value type:(PAGXValueType)type forField:(NSString*)name {
  if (name == nil) {
    return NO;
  }
  PAGXViewPendingValue* pending = [[PAGXViewPendingValue alloc] init];
  pending.type = type;
  pending.value = value;
  self.pendingValues[name] = pending;
  [self.explicitFields addObject:name];
  PAGXViewModel* viewModel = self.scene.viewModel;
  if (viewModel == nil) {
    return YES;
  }
  return [self applyValue:pending forField:name viewModel:viewModel];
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
  [self.explicitFields removeObject:name];
  PAGXViewModel* viewModel = self.scene.viewModel;
  if (viewModel != nil) {
    [viewModel resetName:name];
  }
}

- (void)setLabel:(NSString*)label forHotspot:(NSString*)hotspotId {
}

- (void)setSlotView:(UIView*)view forName:(NSString*)name {
  UIView* previous = self.slotViews[name];
  if (previous != nil) {
    [previous removeFromSuperview];
    [self.slotViews removeObjectForKey:name];
  }
  if (view != nil) {
    self.slotViews[name] = view;
    [self addSubview:view];
  }
  [self setNeedsLayout];
}

- (PAGXSlotRect*)slotRectNamed:(NSString*)name {
  for (PAGXSlotRect* rect in self.spec.slots) {
    if ([rect.name isEqualToString:name]) {
      return rect;
    }
  }
  return nil;
}

- (void)play {
  if ([PAGXView testFreezeProgress] != nil) {
    return;
  }
  _playing = YES;
  [self.target setPlaying:YES];
}

- (void)pause {
  _playing = NO;
  [self.target setPlaying:NO];
}

- (void)setProgress:(double)progress {
  _progress = progress;
  [self.target setProgress:progress];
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
    NSNumber* color = theme.colorsARGB[spec.themeFields[field]];
    if (color != nil) {
      [viewModel setColorARGB:color.unsignedIntValue forName:field];
    } else {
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
  return nil;
}

- (UIImage*)snapshotFull:(BOOL)full {
  PAGXSpec* spec = self.spec;
  CGFloat width = self.bounds.size.width > 1.0 ? self.bounds.size.width : 1.0;
  CGFloat height = self.bounds.size.height > 1.0 ? self.bounds.size.height : 1.0;
  if (full && spec != nil && spec.size.width > 0) {
    CGFloat contentHeight = spec.size.height * width / spec.size.width;
    height = contentHeight > 1.0 ? contentHeight : 1.0;
  }
  UIImage* image = [self.target snapshotWithSize:CGSizeMake(width, height)];
  UIGraphicsImageRendererFormat* format = [UIGraphicsImageRendererFormat defaultFormat];
  format.scale = 1;
  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(width, height) format:format];
  return [renderer imageWithActions:^(UIGraphicsImageRendererContext* context) {
    [image drawInRect:CGRectMake(0, 0, width, height)];
    if (!full) {
      for (UIView* view in self.slotViews.allValues) {
        if (!view.hidden) {
          [view.layer renderInContext:context.CGContext];
        }
      }
    }
  }];
}

- (void)applicationDidReceiveMemoryWarning:(NSNotification*)notification {
  (void)notification;
  [PAGXRenderTarget trimMemory];
}

- (id<CAMetalDrawable>)testLastDrawable {
  PAGXViewMetalLayer* layer = (PAGXViewMetalLayer*)self.renderView.layer;
  return layer.lastDrawable;
}

@end
