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
}

@property(nonatomic, strong, nullable) PAGXScene* scene;
@property(nonatomic, strong, nullable) PAGXRenderTarget* target;
@property(nonatomic, strong) PAGXViewRenderView* renderView;
@property(nonatomic, strong) NSMutableArray<UIImageView*>* fallbackViews;
@property(nonatomic, strong) NSMutableDictionary<NSString*, UIView*>* slotViews;
@property(nonatomic, strong) NSMutableDictionary<NSString*, NSValue*>* resolvedSlotRects;
@property(nonatomic, strong) NSMutableSet<NSString*>* warnedSlots;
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
  _resolvedSlotRects = [NSMutableDictionary dictionary];
  _warnedSlots = [NSMutableSet set];
  _pendingValues = [NSMutableDictionary dictionary];
  _explicitFields = [NSMutableSet set];
  _hotspotLabels = [NSMutableDictionary dictionary];
  _hotspotElements = @[];
  _contentInsets = UIEdgeInsetsZero;
  _displayZoom = 1;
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
    [self refreshAccessibility];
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
      if (generation != self->_loadGeneration || self.spec != spec) {
        [scene releaseScene];
        return;
      }
      if (scene == nil) {
        self->_degraded = YES;
        [self showFallback];
        [self notifyError:PAGXErrorCodeLoadFailed
                  message:[NSString stringWithFormat:@"Failed to load %@", spec.asset]];
        [self refreshAccessibility];
        return;
      }
      [self didLoadScene:scene];
    });
  });
}

- (void)didLoadScene:(PAGXScene*)scene {
  self.scene = scene;
  _sceneLoaded = YES;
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
  [self resolveSlotRects];
  [self refreshAccessibility];
  NSNumber* freeze = [PAGXView testFreezeProgress];
  if (freeze != nil) {
    [target setPlaying:NO];
    [target setProgress:freeze.doubleValue];
  } else {
    // The render target starts playing on its own when the asset declares a default timeline;
    // only an explicit play or pause overrides that.
    if (_playbackRequested != nil) {
      [target setPlaying:_playbackRequested.boolValue];
    }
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
    UIView* view = self.slotViews[name];
    CGRect rect = [self slotIslandRectNamed:name];
    if (CGRectIsNull(rect)) {
      view.hidden = YES;
      continue;
    }
    view.hidden = NO;
    view.frame = CGRectMake(rect.origin.x * scale, rect.origin.y * scale, rect.size.width * scale,
                            rect.size.height * scale);
  }
  if (self.target != nil && !_attached && drawableSize.width > 0 && drawableSize.height > 0) {
    _attached = YES;
    [self.target attachMetalLayer:layer];
  }
  [self updateDisplay];
  [self refreshAccessibility];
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
  _displayZoom = static_cast<float>(scale * self.contentScaleFactor);
  _displayOffsetX = 0;
  _displayOffsetY = 0;
  [self.target setDisplayZoom:_displayZoom
                      offsetX:_displayOffsetX
                      offsetY:_displayOffsetY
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
  [self.warnedSlots removeAllObjects];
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
  [self.explicitFields removeObject:name];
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
    } else if (_sceneLoaded && self.scene != nil && self.target != nil) {
      for (PAGXRoleLayer* layer in [self.scene layersWithRole:PAGXLayerRoleHotspot]) {
        if (![self.target isLayerVisible:layer]) {
          continue;
        }
        CGRect bounds = [self.target globalLayoutBoundsOfLayer:layer];
        if (CGRectIsNull(bounds) || CGRectIsEmpty(bounds)) {
          continue;
        }
        CGRect island =
            CGRectMake((bounds.origin.x - _displayOffsetX) / _displayZoom,
                       (bounds.origin.y - _displayOffsetY) / _displayZoom,
                       bounds.size.width / _displayZoom, bounds.size.height / _displayZoom);
        NSString* declaredLabel = nil;
        for (PAGXHotspotRect* declared in spec.hotspots) {
          if ([declared.hotspotId isEqualToString:layer.layerId]) {
            declaredLabel = declared.label;
            break;
          }
        }
        [hotspotElements addObject:[self elementForHotspot:layer.layerId
                                                      rect:island
                                                     scale:scale
                                                  declared:declaredLabel]];
      }
    }
  }
  self.hotspotElements = hotspotElements;
  NSMutableArray<id>* elements = [NSMutableArray arrayWithArray:hotspotElements];
  for (UIView* view in self.slotViews.allValues) {
    if (!view.hidden) {
      [elements addObject:view];
    }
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
  element.accessibilityFrameInContainerSpace =
      CGRectMake(rect.origin.x * scale, rect.origin.y * scale, rect.size.width * scale,
                 rect.size.height * scale);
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

- (void)resolveSlotRects {
  [self.resolvedSlotRects removeAllObjects];
  PAGXSpec* spec = self.spec;
  PAGXScene* scene = self.scene;
  PAGXRenderTarget* target = self.target;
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
    CGRect bounds = [target globalLayoutBoundsOfLayer:layer];
    if (CGRectIsNull(bounds) || CGRectIsEmpty(bounds)) {
      continue;
    }
    CGRect island = CGRectMake((bounds.origin.x - _displayOffsetX) / _displayZoom,
                               (bounds.origin.y - _displayOffsetY) / _displayZoom,
                               bounds.size.width / _displayZoom, bounds.size.height / _displayZoom);
    self.resolvedSlotRects[declared.name] = [NSValue valueWithCGRect:island];
  }
}

- (BOOL)pointInsideSlot:(CGPoint)point {
  for (UIView* view in self.slotViews.allValues) {
    if (view.hidden || view.bounds.size.width <= 0 || view.bounds.size.height <= 0) {
      continue;
    }
    if (CGRectContainsPoint(view.frame, point)) {
      return YES;
    }
  }
  return NO;
}

- (NSString*)hotspotIdAtPoint:(CGPoint)point {
  if ([self pointInsideSlot:point]) {
    return nil;
  }
  if (_degraded) {
    return [self declaredHotspotIdAtPoint:point];
  }
  if (self.target == nil) {
    return nil;
  }
  return [self.target hitTestHotspotAtPoint:point].layerId;
}

- (NSString*)declaredHotspotIdAtPoint:(CGPoint)point {
  PAGXSpec* spec = self.spec;
  if (spec == nil || spec.size.width <= 0 || self.bounds.size.width <= 0) {
    return nil;
  }
  CGFloat scale = self.bounds.size.width / spec.size.width;
  for (PAGXHotspotRect* declared in spec.hotspots.reverseObjectEnumerator) {
    CGRect rect = CGRectMake(declared.rect.origin.x * scale, declared.rect.origin.y * scale,
                             declared.rect.size.width * scale, declared.rect.size.height * scale);
    if (CGRectContainsPoint(rect, point)) {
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
  [self.target setPlaying:YES];
}

- (void)pause {
  _playbackRequested = @NO;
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
    for (UIView* view in self.slotViews.allValues) {
      if (view.hidden) {
        continue;
      }
      // drawViewHierarchyInRect: renders the view where it already sits, so the context is not
      // moved for it. UIKit refuses to render a hierarchy when the host is not on screen, which
      // happens in a test host, so the layer is rendered at the slot position in that case.
      if ([view drawViewHierarchyInRect:view.bounds afterScreenUpdates:YES]) {
        continue;
      }
      CGContextSaveGState(context.CGContext);
      CGContextTranslateCTM(context.CGContext, view.frame.origin.x, view.frame.origin.y);
      [view.layer renderInContext:context.CGContext];
      CGContextRestoreGState(context.CGContext);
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
