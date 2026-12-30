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
#import "PAGXRenderTarget.h"
#import "PAGXSpec.h"
#import "PAGXView.h"
#import "PAGXViewInternal.h"

namespace {

constexpr int BasicWidth = 375;
constexpr int BasicHeight = 200;
constexpr int ValuesSize = 160;
constexpr int RolesWidth = 375;
constexpr int RolesHeight = 200;
constexpr int SlotsViewWidth = 750;
constexpr int SlotsViewHeight = 400;

// Role rectangles of the samples, as reported by the pagx command line tool.
constexpr float ClaimCenterX = 80;
constexpr float ClaimCenterY = 64;
constexpr float DetailCenterX = 260;
constexpr float DetailCenterY = 64;
constexpr float EmptyX = 300;
constexpr float EmptyY = 160;
constexpr float LeftEdgeX = 79;
constexpr float RightEdgeX = 81;
constexpr float PairY = 160;
constexpr float SlotX = 36;
constexpr float SlotY = 72;
constexpr float SlotWidth = 303;
constexpr float SlotHeight = 44;
constexpr float CardLabelX = 180;
constexpr float CardLabelY = 48;

// Rectangles of the animated sample, as reported by the pagx command line tool.
constexpr int MotionWidth = 375;
constexpr int MotionHeight = 200;
constexpr int MoverStartX = 20;
constexpr int MoverEndX = 315;
constexpr int MoverRowY = 100;
constexpr int DotX = 30;
constexpr int DotY = 150;
constexpr float MotionSlotX = 200;
constexpr float MotionSlotY = 140;
constexpr float MotionSlotWidth = 155;
constexpr float MotionSlotHeight = 40;
constexpr float MotionHotspotX = 40;
constexpr float MotionHotspotY = 100;
constexpr NSTimeInterval FreezeWait = 0.6;

// The playback samples move a square between MoverStartX and MoverEndX in half a second. A
// ping-pong timeline needs twice that for one full period.
constexpr NSTimeInterval PlaybackPeriod = 0.5;
constexpr NSTimeInterval PlaybackTimeout = 10;

// The width a static island is resized to, and the size a scroll island is rotated to.
constexpr int ResizeWidth = 768;
constexpr int RotateWidth = 600;
constexpr int RotateHeight = 375;
// The middle of the second screen of the scrolling sample, in design pixels.
constexpr int RotateOffset = 900;
constexpr int RotateDesignTop = 900;
constexpr int Band9Color = 0xFDD835;
constexpr int Band0Color = 0xE53935;

NSString* const SlotName = @"redeemInput";
NSString* const SlotId = @"slot_redeemInput";
NSString* const ShowSlotField = @"showSlot";
NSString* const RegisteredFontFamily = @"Noto Sans CJK SC";
NSString* const MissingFontFamily = @"PAGX Test Missing";

// The CJK sample: two text layers with the same string and size, one per style of the system
// family, so a test can tell the registered faces apart from a fallback face.
NSString* const CjkSystemFamily = @"PingFang SC";
NSString* const CjkRegularStyle = @"Regular";
NSString* const CjkSemiboldStyle = @"Semibold";
constexpr int CjkWidth = 375;
constexpr int CjkHeight = 200;
constexpr int CjkRegularTop = 20;
constexpr int CjkSemiboldTop = 110;
constexpr int CjkBandHeight = 70;
NSString* const MotionSlotName = @"banner";
NSString* const MotionSlotId = @"slot_banner";

// The scrolling sample: 375 x 1800 design pixels shown in a 375 x 600 view, so the strips cover the
// content in windows of 600 pixels.
constexpr int ScrollWidth = 375;
constexpr int ScrollHeight = 1800;
constexpr int ScrollViewHeight = 600;
constexpr int ScrollStep = 120;
constexpr int ScrollTopInset = 47;
constexpr int ScrollBottomInset = 34;
constexpr float ScrollSlotX = 20;
constexpr float ScrollSlotY = 900;
constexpr float ScrollSlotWidth = 335;
constexpr float ScrollSlotHeight = 60;
constexpr float ScrollMarkerHeight = 20;
constexpr float ScrollTopHotspotTop = 40;
constexpr float ScrollBottomHotspotTop = 1720;
constexpr float ScrollHotspotHeight = 60;

NSString* const ScrollSlotName = @"banner";
NSString* const ScrollSlotId = @"slot_banner";

// The tall sample: 375 x 2400 design pixels inside an outer native scroll container. The window of
// the test host is 400 points high, so the island is taller than two window heights.
constexpr int TallWidth = 375;
constexpr int TallHeight = 2400;
constexpr int TallStep = 300;
constexpr float TallSlotX = 20;
constexpr float TallSlotY = 1200;
constexpr float TallSlotWidth = 335;
constexpr float TallSlotHeight = 60;
constexpr float TallMarkerHeight = 20;
constexpr float TallTopHotspotTop = 40;
constexpr float TallMidHotspotTop = 1150;
constexpr float TallBottomHotspotTop = 2300;
constexpr float TallHotspotHeight = 60;
constexpr int TallMarkerSampleX = 200;
// A column that is outside the marker and the slot, so every band can be probed by color.
constexpr int TallBandSampleX = 370;
constexpr int TallBandHeight = 100;
constexpr int TallBandColorCount = 18;
constexpr int TallBandColors[TallBandColorCount] = {
    0xE53935, 0xD81B60, 0x8E24AA, 0x5E35B1, 0x3949AB, 0x1E88E5, 0x00897B, 0x43A047, 0x7CB342,
    0xFDD835, 0xFB8C00, 0xF4511E, 0x6D4C41, 0x546E7A, 0x00ACC1, 0xC0CA33, 0xFFB300, 0xF06292};

NSString* const TallSlotName = @"banner";
NSString* const TallSlotId = @"slot_banner";

// The ten-screen scrolling sample. It repeats the structure of the three-screen one, so the memory
// a page costs can be compared between the two lengths.
constexpr int LongWidth = 375;
constexpr int LongHeight = 6000;
constexpr int LongStep = 240;
constexpr float LongSlotX = 20;
constexpr float LongSlotY = 2700;
constexpr float LongSlotWidth = 335;
constexpr float LongSlotHeight = 60;
constexpr float LongTopHotspotTop = 40;
constexpr float LongMidHotspotTop = 2950;
constexpr float LongBottomHotspotTop = 5920;
constexpr float LongHotspotHeight = 60;

NSString* const LongSlotName = @"banner";
NSString* const LongSlotId = @"slot_banner";

// A mounted render surface stores four bytes per pixel.
constexpr int BytesPerPixel = 4;
constexpr double MemoryTolerance = 0.1;

// The two islands of a list item, and the points the tests read their colors at.
constexpr int StarWidth = 100;
constexpr int StarHeight = 20;
constexpr int StarSampleX = 10;
constexpr int StarSampleY = 10;
constexpr int BadgeWidth = 60;
constexpr int BadgeHeight = 24;
constexpr int BadgeSampleX = 5;
constexpr int BadgeSampleY = 12;
constexpr int ListItemCount = 100;
constexpr int ListItemHeight = 40;
// The item the reuse test scrolls to, and how far the fling test moves the list at a time.
constexpr int ListReusePosition = 29;
constexpr int ListFlingStep = 240;
constexpr int ListFlingSteps = 40;

// The theme sample: two regions follow theme fields and one keeps the color of the document.
constexpr int ThemeWidth = 180;
constexpr int ThemeHeight = 60;
constexpr int ThemeBrandSampleX = 30;
constexpr int ThemeAccentSampleX = 90;
constexpr int ThemeFixedSampleX = 150;
constexpr int ThemeSampleY = 30;
constexpr int ThemeListItemCount = 20;
constexpr int ThemeListHeight = 200;

NSString* const ThemeBrandField = @"themeBrand";
NSString* const ThemeAccentField = @"themeAccent";
NSString* const ThemeBrandToken = @"brand";
NSString* const ThemeAccentToken = @"accent";

constexpr uint32_t ThemeDefaultBrand = 0xFFFF8800;
constexpr uint32_t ThemeDefaultAccent = 0xFF2D6CDF;
constexpr uint32_t ThemeFixedColor = 0xFF101010;
constexpr uint32_t ThemeLightBrand = 0xFF34C759;
constexpr uint32_t ThemeLightAccent = 0xFF8E24AA;
constexpr uint32_t ThemeDarkBrand = 0xFFFF3B30;
constexpr uint32_t ThemeDarkAccent = 0xFFFDD835;
constexpr uint32_t ThemeExplicitBrand = 0xFF00FF00;

// The tablet sample: 375 x 200 design pixels with fine detail, shown at four times its design
// width so that a surface rendered below the scale of the view shows blurred edges.
constexpr int TabletWidth = 375;
constexpr int TabletHeight = 200;
constexpr int TabletZoom = 4;
constexpr double TabletTolerance = 0.005;

/**
 * What the mounted render surfaces of a view cost.
 */
struct Peak {
  uint64_t surfaceBytes;
  uint64_t windowCount;
  uint64_t footprintBytes;
};

uint64_t CurrentFootprint() {
  task_vm_info_data_t info = {};
  mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
  if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) !=
      KERN_SUCCESS) {
    return 0;
  }
  return info.phys_footprint;
}

int MaxChannelDiff(const uint8_t* first, const uint8_t* second) {
  int result = 0;
  for (int i = 0; i < 4; i++) {
    result = MAX(result, abs(static_cast<int>(first[i]) - static_cast<int>(second[i])));
  }
  return result;
}

// The colors of the two islands cycle with the position, so a cell that shows the values of
// another item is recognizable.
uint32_t StarColorForPosition(NSInteger position) {
  const uint32_t colors[4] = {0xFFFFB300, 0xFF2D6CDF, 0xFF34C759, 0xFFFF3B30};
  return colors[position % 4];
}

uint32_t BadgeColorForPosition(NSInteger position) {
  const uint32_t colors[4] = {0xFF8E24AA, 0xFF00897B, 0xFFF4511E, 0xFF3949AB};
  return colors[position % 4];
}

NSString* LabelForPosition(NSInteger position) {
  return [NSString stringWithFormat:@"item%ld", (long)position];
}

// The theme a host provides for the given traits, the way the generated setup code reads its
// colors from the resources of the application.
PAGXTheme* ThemeForTraits(UITraitCollection* traits) {
  BOOL dark = traits.userInterfaceStyle == UIUserInterfaceStyleDark;
  return [[PAGXTheme alloc] initWithColorsARGB:@{
    ThemeBrandToken : @(dark ? ThemeDarkBrand : ThemeLightBrand),
    ThemeAccentToken : @(dark ? ThemeDarkAccent : ThemeLightAccent)
  }];
}

}  // namespace

/**
 * One cell of the list the reuse tests scroll: a row of stars and a badge, each drawn by its own
 * island, bound to the same two specs the way generated code binds a list template.
 */
@interface PAGXListCell : UICollectionViewCell
@property(nonatomic, strong) PAGXView* starView;
@property(nonatomic, strong) PAGXView* badgeView;
@end

@implementation PAGXListCell

- (instancetype)initWithFrame:(CGRect)frame {
  self = [super initWithFrame:frame];
  if (self) {
    _starView = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, StarWidth, StarHeight)];
    _starView.contentScaleFactor = 1;
    _badgeView = [[PAGXView alloc] initWithFrame:CGRectMake(120, 0, BadgeWidth, BadgeHeight)];
    _badgeView.contentScaleFactor = 1;
    [self.contentView addSubview:_starView];
    [self.contentView addSubview:_badgeView];
  }
  return self;
}

@end

/**
 * The list the reuse tests scroll. It binds every cell to the values of the position it stands
 * for and reuses its cells the way a real list does.
 */
@interface PAGXListHost : NSObject <UICollectionViewDataSource, UICollectionViewDelegate>
@property(nonatomic, strong) UICollectionView* collectionView;
@property(nonatomic, strong) PAGXSpec* starSpec;
@property(nonatomic, strong) PAGXSpec* badgeSpec;
@property(nonatomic) NSInteger bindCount;
// The islands of every cell the list created, so the tests can tell how many cells were reused.
@property(nonatomic, strong) NSMutableSet<NSValue*>* createdIslands;
- (instancetype)initWithFrame:(CGRect)frame;
@end

@implementation PAGXListHost

- (instancetype)initWithFrame:(CGRect)frame {
  self = [super init];
  if (self) {
    NSBundle* bundle = [NSBundle bundleForClass:[PAGXListHost class]];
    PAGXFallbackSlice* starSlice = [[PAGXFallbackSlice alloc]
        initWithResource:@"star.png"
                   rect:CGRectMake(0, 0, StarWidth, StarHeight)];
    _starSpec = [[PAGXSpec alloc] initWithAsset:@"star.pag"
                                   subdirectory:nil
                                         bundle:bundle
                                       fallback:@[ starSlice ]
                                           size:CGSizeMake(StarWidth, StarHeight)
                                         scroll:PAGXScrollNone
                                       requires:[NSSet set]
                                       hotspots:@[]
                                          slots:@[]
                                    themeFields:@{}
    ];
    PAGXFallbackSlice* badgeSlice = [[PAGXFallbackSlice alloc]
        initWithResource:@"badge.png"
                   rect:CGRectMake(0, 0, BadgeWidth, BadgeHeight)];
    _badgeSpec = [[PAGXSpec alloc] initWithAsset:@"badge.pag"
                                    subdirectory:nil
                                          bundle:bundle
                                        fallback:@[ badgeSlice ]
                                            size:CGSizeMake(BadgeWidth, BadgeHeight)
                                          scroll:PAGXScrollNone
                                        requires:[NSSet set]
                                        hotspots:@[]
                                           slots:@[]
                                     themeFields:@{}
    ];
    UICollectionViewFlowLayout* layout = [[UICollectionViewFlowLayout alloc] init];
    layout.itemSize = CGSizeMake(frame.size.width, ListItemHeight);
    layout.minimumLineSpacing = 0;
    _collectionView = [[UICollectionView alloc] initWithFrame:frame
                                        collectionViewLayout:layout];
    _collectionView.dataSource = self;
    _collectionView.delegate = self;
    _createdIslands = [NSMutableSet set];
    [_collectionView registerClass:[PAGXListCell class]
        forCellWithReuseIdentifier:@"cell"];
  }
  return self;
}

- (NSInteger)collectionView:(UICollectionView*)collectionView
     numberOfItemsInSection:(NSInteger)section {
  return ListItemCount;
}

- (UICollectionViewCell*)collectionView:(UICollectionView*)collectionView
                 cellForItemAtIndexPath:(NSIndexPath*)indexPath {
  PAGXListCell* cell =
      [collectionView dequeueReusableCellWithReuseIdentifier:@"cell"
                                                forIndexPath:indexPath];
  NSInteger position = indexPath.item;
  cell.starView.spec = self.starSpec;
  [cell.starView setColorARGB:StarColorForPosition(position) forField:@"tint"];
  cell.badgeView.spec = self.badgeSpec;
  [cell.badgeView setColorARGB:BadgeColorForPosition(position) forField:@"tint"];
  [cell.badgeView setString:LabelForPosition(position) forField:@"label"];
  [self.createdIslands addObject:[NSValue valueWithNonretainedObject:cell.starView]];
  [self.createdIslands addObject:[NSValue valueWithNonretainedObject:cell.badgeView]];
  self.bindCount++;
  return cell;
}

@end

/**
 * One cell of the list the theme tests scroll: a single island that only receives its spec, so it
 * follows the theme of the host.
 */
@interface PAGXThemeCell : UICollectionViewCell
@property(nonatomic, strong) PAGXView* island;
@end

@implementation PAGXThemeCell

- (instancetype)initWithFrame:(CGRect)frame {
  self = [super initWithFrame:frame];
  if (self) {
    _island = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ThemeWidth, ThemeHeight)];
    _island.contentScaleFactor = 1;
    [self.contentView addSubview:_island];
  }
  return self;
}

@end

/**
 * The list the theme tests scroll. It only sets the spec of every island, the way generated code
 * binds a list template that holds no values of its own.
 */
@interface PAGXThemeListHost : NSObject <UICollectionViewDataSource, UICollectionViewDelegate>
@property(nonatomic, strong) UICollectionView* collectionView;
@property(nonatomic, strong) PAGXSpec* spec;
- (instancetype)initWithFrame:(CGRect)frame spec:(PAGXSpec*)spec;
@end

@implementation PAGXThemeListHost

- (instancetype)initWithFrame:(CGRect)frame spec:(PAGXSpec*)spec {
  self = [super init];
  if (self) {
    _spec = spec;
    UICollectionViewFlowLayout* layout = [[UICollectionViewFlowLayout alloc] init];
    layout.itemSize = CGSizeMake(ThemeWidth, ThemeHeight);
    layout.minimumLineSpacing = 0;
    _collectionView = [[UICollectionView alloc] initWithFrame:frame
                                        collectionViewLayout:layout];
    _collectionView.dataSource = self;
    _collectionView.delegate = self;
    [_collectionView registerClass:[PAGXThemeCell class]
        forCellWithReuseIdentifier:@"cell"];
  }
  return self;
}

- (NSInteger)collectionView:(UICollectionView*)collectionView
     numberOfItemsInSection:(NSInteger)section {
  return ThemeListItemCount;
}

- (UICollectionViewCell*)collectionView:(UICollectionView*)collectionView
                 cellForItemAtIndexPath:(NSIndexPath*)indexPath {
  PAGXThemeCell* cell =
      [collectionView dequeueReusableCellWithReuseIdentifier:@"cell"
                                                forIndexPath:indexPath];
  cell.island.spec = self.spec;
  return cell;
}

@end

/**
 * A control of the host that shows an island inside itself. It only sets the spec of the island,
 * so the island follows the theme through the view provider.
 */
@interface PAGXThemeControl : UIView
@property(nonatomic, strong) PAGXView* island;
- (instancetype)initWithFrame:(CGRect)frame spec:(PAGXSpec*)spec;
@end

@implementation PAGXThemeControl

- (instancetype)initWithFrame:(CGRect)frame spec:(PAGXSpec*)spec {
  self = [super initWithFrame:frame];
  if (self) {
    _island = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ThemeWidth, ThemeHeight)];
    _island.contentScaleFactor = 1;
    _island.spec = spec;
    [self addSubview:_island];
  }
  return self;
}

@end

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
  // The theme cases expect the light colors first, so the appearance is pinned here instead of
  // following the system setting of the device the suite runs on.
  self.window.overrideUserInterfaceStyle = UIUserInterfaceStyleLight;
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

- (void)testHotspotTap {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self hotspotsSpec];
  NSMutableArray<NSString*>* tapped = [NSMutableArray array];
  NSMutableArray<NSString*>* pressed = [NSMutableArray array];
  view.onHotspot = ^(NSString* hotspotId) {
    [tapped addObject:hotspotId];
  };
  view.onHotspotPressed = ^(NSString* hotspotId, BOOL isPressed) {
    [pressed addObject:[NSString stringWithFormat:@"%@:%@", hotspotId, isPressed ? @"YES" : @"NO"]];
  };
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(ClaimCenterX, ClaimCenterY) timestamp:0]);
  XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(ClaimCenterX, ClaimCenterY) timestamp:0.03]);
  XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(DetailCenterX, DetailCenterY) timestamp:0]);
  XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(DetailCenterX, DetailCenterY) timestamp:0.03]);
  XCTAssertFalse([view testTouchBeganAtPoint:CGPointMake(EmptyX, EmptyY) timestamp:0]);
  XCTAssertFalse([view testTouchEndedAtPoint:CGPointMake(EmptyX, EmptyY) timestamp:0.03]);

  UILongPressGestureRecognizer* platformDefaults = [[UILongPressGestureRecognizer alloc] init];
  CGFloat slop = platformDefaults.allowableMovement;
  NSTimeInterval longPressTimeout = platformDefaults.minimumPressDuration;
  CGPoint slideStart = CGPointMake(ClaimCenterX - 50, ClaimCenterY);
  CGPoint slideEnd = CGPointMake(slideStart.x + slop + 1, slideStart.y);
  XCTAssertTrue([view testTouchBeganAtPoint:slideStart timestamp:0]);
  [view testTouchMovedToPoint:slideEnd timestamp:0.02];
  XCTAssertEqualObjects(
      (@[
        @"hs_claimCoupon:YES", @"hs_claimCoupon:NO", @"hs_openDetail:YES", @"hs_openDetail:NO",
        @"hs_claimCoupon:YES", @"hs_claimCoupon:NO"
      ]),
      pressed);
  XCTAssertTrue([view testTouchEndedAtPoint:slideEnd timestamp:0.04]);

  XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(LeftEdgeX, PairY) timestamp:0]);
  [view testTouchMovedToPoint:CGPointMake(RightEdgeX, PairY) timestamp:0.02];
  XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(RightEdgeX, PairY) timestamp:0.04]);

  XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(DetailCenterX, DetailCenterY) timestamp:0]);
  XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(DetailCenterX, DetailCenterY)
                                  timestamp:longPressTimeout + 0.2]);

  XCTAssertEqualObjects((@[ @"hs_claimCoupon", @"hs_openDetail" ]), tapped);
  XCTAssertEqualObjects(
      (@[
        @"hs_claimCoupon:YES", @"hs_claimCoupon:NO", @"hs_openDetail:YES", @"hs_openDetail:NO",
        @"hs_claimCoupon:YES", @"hs_claimCoupon:NO", @"hs_left:YES", @"hs_left:NO",
        @"hs_openDetail:YES", @"hs_openDetail:NO"
      ]),
      pressed);
}

/**
 * Covers hotspot lookup at the screen density of a real device: the touch point is in points and
 * has to be turned into the surface pixels the scene hit test expects.
 */
- (void)testHotspotTapAtScreenDensity {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  view.contentScaleFactor = 3;
  view.spec = [self hotspotsSpec];
  NSMutableArray<NSString*>* tapped = [NSMutableArray array];
  view.onHotspot = ^(NSString* hotspotId) {
    [tapped addObject:hotspotId];
  };
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(ClaimCenterX, ClaimCenterY) timestamp:0]);
  XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(ClaimCenterX, ClaimCenterY) timestamp:0.03]);
  XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(DetailCenterX, DetailCenterY) timestamp:0]);
  XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(DetailCenterX, DetailCenterY) timestamp:0.03]);
  XCTAssertFalse([view testTouchBeganAtPoint:CGPointMake(EmptyX, EmptyY) timestamp:0]);
  XCTAssertEqualObjects((@[ @"hs_claimCoupon", @"hs_openDetail" ]), tapped);
}

- (void)testHotspotHidden {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self hotspotsSpec];
  NSMutableArray<NSString*>* tapped = [NSMutableArray array];
  NSMutableArray<NSString*>* pressed = [NSMutableArray array];
  view.onHotspot = ^(NSString* hotspotId) {
    [tapped addObject:hotspotId];
  };
  view.onHotspotPressed = ^(NSString* hotspotId, BOOL isPressed) {
    [pressed addObject:[NSString stringWithFormat:@"%@:%@", hotspotId, isPressed ? @"YES" : @"NO"]];
  };
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  XCTAssertTrue([view setBoolean:YES forField:@"showClaim"]);
  XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(ClaimCenterX, ClaimCenterY) timestamp:0]);
  XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(ClaimCenterX, ClaimCenterY) timestamp:0.03]);
  XCTAssertTrue([view setBoolean:NO forField:@"showClaim"]);
  XCTAssertFalse([view testTouchBeganAtPoint:CGPointMake(ClaimCenterX, ClaimCenterY) timestamp:0]);
  XCTAssertFalse([view testTouchEndedAtPoint:CGPointMake(ClaimCenterX, ClaimCenterY) timestamp:0.03]);
  XCTAssertTrue([view setBoolean:YES forField:@"showClaim"]);
  XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(ClaimCenterX, ClaimCenterY) timestamp:0]);
  XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(ClaimCenterX, ClaimCenterY) timestamp:0.03]);

  XCTAssertEqualObjects((@[ @"hs_claimCoupon", @"hs_claimCoupon" ]), tapped);
  XCTAssertEqualObjects(
      (@[ @"hs_claimCoupon:YES", @"hs_claimCoupon:NO", @"hs_claimCoupon:YES", @"hs_claimCoupon:NO" ]),
      pressed);
}

- (void)testSlotLayout {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, SlotsViewWidth, SlotsViewHeight)];
  view.contentScaleFactor = 1;
  UIView* slotView = [[UIView alloc] initWithFrame:CGRectZero];
  [view setSlotView:slotView forName:SlotName];
  view.spec = [self slotsSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  CGFloat scale = SlotsViewWidth / static_cast<CGFloat>(RolesWidth);
  CGRect expected = CGRectMake(SlotX * scale, SlotY * scale, SlotWidth * scale, SlotHeight * scale);
  CGRect frame = [self awaitSlotFrame:slotView inView:view expected:expected];
  XCTAssertEqualWithAccuracy(frame.origin.x, expected.origin.x, 1.0);
  XCTAssertEqualWithAccuracy(frame.origin.y, expected.origin.y, 1.0);
  XCTAssertEqualWithAccuracy(frame.size.width, expected.size.width, 1.0);
  XCTAssertEqualWithAccuracy(frame.size.height, expected.size.height, 1.0);
  XCTAssertFalse(slotView.hidden);
  XCTAssertEqualWithAccuracy(view.bounds.size.width, SlotsViewWidth, 0.5);
}

- (void)testSlotTouch {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  view.contentScaleFactor = 1;
  UITextField* field = [[UITextField alloc] initWithFrame:CGRectZero];
  field.borderStyle = UITextBorderStyleRoundedRect;
  [view setSlotView:field forName:SlotName];
  view.spec = [self slotsSpec];
  NSMutableArray<NSString*>* tapped = [NSMutableArray array];
  view.onHotspot = ^(NSString* hotspotId) {
    [tapped addObject:hotspotId];
  };
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  CGRect expected = CGRectMake(SlotX, SlotY, SlotWidth, SlotHeight);
  CGRect frame = [self awaitSlotFrame:field inView:view expected:expected];
  XCTAssertEqualWithAccuracy(frame.origin.x, expected.origin.x, 1.0);
  XCTAssertEqualWithAccuracy(frame.origin.y, expected.origin.y, 1.0);

  CGPoint inSlot = CGPointMake(SlotX + 20, SlotY + 20);
  UIView* hit = [view hitTest:inSlot withEvent:nil];
  XCTAssertTrue(hit == field || [hit isDescendantOfView:field],
                @"The slot view does not receive touches inside the slot.");
  XCTAssertFalse([view testTouchBeganAtPoint:inSlot timestamp:0]);
  XCTAssertFalse([view testTouchEndedAtPoint:inSlot timestamp:0.03]);

  XCTAssertTrue([field becomeFirstResponder]);
  [field insertText:@"abc"];
  XCTAssertEqualObjects(@"abc", field.text);

  XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(CardLabelX, CardLabelY) timestamp:0]);
  XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(CardLabelX, CardLabelY) timestamp:0.03]);
  XCTAssertEqualObjects((@[ @"hs_card" ]), tapped);

  CGRect afterKeyboard = field.frame;
  XCTAssertEqualWithAccuracy(afterKeyboard.origin.x, expected.origin.x, 1.0);
  XCTAssertEqualWithAccuracy(afterKeyboard.origin.y, expected.origin.y, 1.0);
  XCTAssertEqualWithAccuracy(afterKeyboard.size.width, expected.size.width, 1.0);
  XCTAssertEqualWithAccuracy(afterKeyboard.size.height, expected.size.height, 1.0);
  XCTAssertEqualWithAccuracy(view.bounds.size.width, RolesWidth, 0.5);
  XCTAssertEqualWithAccuracy(view.bounds.size.height, RolesHeight, 0.5);

  // A slot view that does not handle touches still keeps the hotspot out of the slot area.
  UIView* plainSlot = [[UIView alloc] initWithFrame:CGRectZero];
  [view setSlotView:plainSlot forName:SlotName];
  CGRect plainFrame = [self awaitSlotFrame:plainSlot inView:view expected:expected];
  XCTAssertEqualWithAccuracy(plainFrame.origin.x, expected.origin.x, 1.0);
  XCTAssertEqualWithAccuracy(plainFrame.origin.y, expected.origin.y, 1.0);
  XCTAssertFalse([view testTouchBeganAtPoint:inSlot timestamp:0]);
  XCTAssertFalse([view testTouchEndedAtPoint:inSlot timestamp:0.03]);
  XCTAssertEqualObjects((@[ @"hs_card" ]), tapped);
  [field resignFirstResponder];
}

- (void)testA11y {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self hotspotsSpec];
  NSMutableArray<NSString*>* tapped = [NSMutableArray array];
  view.onHotspot = ^(NSString* hotspotId) {
    [tapped addObject:hotspotId];
  };
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  NSArray<id>* elements = [self
      awaitHotspotIds:@[ @"hs_claimCoupon", @"hs_openDetail", @"hs_left", @"hs_right" ]
              inView:view];
  XCTAssertEqual(4, elements.count);
  for (id element in elements) {
    XCTAssertTrue(([element accessibilityTraits] & UIAccessibilityTraitButton) != 0,
                  @"The hotspot is not exposed as a button.");
  }
  XCTAssertEqualObjects(@"claimCoupon", [elements[0] accessibilityLabel]);
  [self assertElement:elements[0] frame:CGRectMake(20, 40, 120, 48)];
  [self assertElement:elements[1] frame:CGRectMake(200, 40, 120, 48)];
  [self assertElement:elements[2] frame:CGRectMake(20, 140, 60, 40)];
  [self assertElement:elements[3] frame:CGRectMake(80, 140, 60, 40)];

  XCTAssertTrue([elements[1] accessibilityActivate]);
  XCTAssertEqualObjects((@[ @"hs_openDetail" ]), tapped);

  XCTAssertTrue([view setBoolean:NO forField:@"showClaim"]);
  NSArray<id>* hidden =
      [self awaitHotspotIds:@[ @"hs_openDetail", @"hs_left", @"hs_right" ] inView:view];
  XCTAssertEqual(3, hidden.count);

  // A slot view stays in the accessibility tree next to the hotspot elements.
  PAGXView* slotHost = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  slotHost.contentScaleFactor = 1;
  UIView* slotView = [[UIView alloc] initWithFrame:CGRectZero];
  [slotHost setSlotView:slotView forName:SlotName];
  slotHost.spec = [self slotsSpec];
  XCTestExpectation* slotFirstFrame = [self expectationWithDescription:@"slot first frame"];
  slotHost.onFirstFrame = ^{
    [slotFirstFrame fulfill];
  };
  [self.hostView addSubview:slotHost];
  [self waitForExpectations:@[ slotFirstFrame ] timeout:10];
  NSArray<id>* slotElements = [self awaitHotspotIds:@[ @"hs_card" ] inView:slotHost];
  XCTAssertEqual(1, slotElements.count);
  XCTAssertTrue([slotHost.accessibilityElements containsObject:slotView],
                @"The slot view is missing from the accessibility elements.");
}

- (void)testHotspotLabel {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self labelsSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  NSDictionary<NSString*, NSString*>* defaults = @{
    @"hs_claimCoupon" : @"SAVE5 claim",
    @"hs_openDetail" : @"Details",
    @"hs_openCategory_waimai" : @"openCategory",
    @"hs_literalBraces" : @"{couponTitle}"
  };
  XCTAssertEqualObjects(defaults, [self awaitHotspotLabels:defaults inView:view]);

  XCTAssertTrue([view setString:@"SAVE10" forField:@"couponTitle"]);
  NSDictionary<NSString*, NSString*>* updated = @{
    @"hs_claimCoupon" : @"SAVE10 claim",
    @"hs_openDetail" : @"Details",
    @"hs_openCategory_waimai" : @"openCategory",
    @"hs_literalBraces" : @"{couponTitle}"
  };
  XCTAssertEqualObjects(updated, [self awaitHotspotLabels:updated inView:view]);

  [view setLabel:@"Open details" forHotspot:@"hs_openDetail"];
  [view setLabel:@"Waimai" forHotspot:@"hs_openCategory_waimai"];
  NSDictionary<NSString*, NSString*>* overridden = @{
    @"hs_claimCoupon" : @"SAVE10 claim",
    @"hs_openDetail" : @"Open details",
    @"hs_openCategory_waimai" : @"Waimai",
    @"hs_literalBraces" : @"{couponTitle}"
  };
  XCTAssertEqualObjects(overridden, [self awaitHotspotLabels:overridden inView:view]);
}

- (void)testDegradeRequires {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  view.contentScaleFactor = 1;
  NSMutableArray<NSString*>* errors = [NSMutableArray array];
  NSMutableArray<NSString*>* tapped = [NSMutableArray array];
  __block BOOL firstFrameDelivered = NO;
  view.onError = ^(NSInteger code, NSString* message) {
    [errors addObject:[NSString stringWithFormat:@"%ld:%@", (long)code, message]];
  };
  view.onFirstFrame = ^{
    firstFrameDelivered = YES;
  };
  view.onHotspot = ^(NSString* hotspotId) {
    [tapped addObject:hotspotId];
  };
  view.spec = [self degradedSpec];
  [self.hostView addSubview:view];
  [view layoutIfNeeded];
  [NSThread sleepForTimeInterval:0.5];

  XCTAssertEqual(1, errors.count);
  XCTAssertTrue([errors[0] hasPrefix:@"2:"], @"Unexpected error: %@", errors[0]);
  XCTAssertTrue([errors[0] containsString:@"futureFeature"]);
  XCTAssertFalse(firstFrameDelivered, @"The degraded view drew a first frame.");
  BOOL sawFallback = NO;
  for (UIView* subview in view.subviews) {
    if ([subview isKindOfClass:[UIImageView class]]) {
      sawFallback = YES;
      XCTAssertFalse(subview.hidden, @"The fallback image is not visible.");
    }
  }
  XCTAssertTrue(sawFallback, @"The view has no fallback image.");

  XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(50, 160) timestamp:0]);
  XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(50, 160) timestamp:0.03]);
  XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(260, 160) timestamp:0]);
  XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(260, 160) timestamp:0.03]);
  XCTAssertFalse([view testTouchBeganAtPoint:CGPointMake(ClaimCenterX, ClaimCenterY) timestamp:0]);
  XCTAssertEqualObjects((@[ @"hs_claimCoupon", @"hs_openDetail" ]), tapped);

  NSArray<id>* elements = [self awaitHotspotIds:@[ @"hs_claimCoupon", @"hs_openDetail" ] inView:view];
  XCTAssertEqual(2, elements.count);
  XCTAssertEqualObjects(@"Claim", [elements[0] accessibilityLabel]);
  XCTAssertEqualObjects(@"openDetail", [elements[1] accessibilityLabel]);
  [self assertElement:elements[0] frame:CGRectMake(20, 140, 60, 40)];
  [self assertElement:elements[1] frame:CGRectMake(200, 140, 120, 40)];
}

- (void)testDegradeLoadFailed {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  view.contentScaleFactor = 1;
  NSMutableArray<NSString*>* errors = [NSMutableArray array];
  NSMutableArray<NSString*>* tapped = [NSMutableArray array];
  __block BOOL firstFrameDelivered = NO;
  view.onError = ^(NSInteger code, NSString* message) {
    [errors addObject:[NSString stringWithFormat:@"%ld:%@", (long)code, message]];
  };
  view.onFirstFrame = ^{
    firstFrameDelivered = YES;
  };
  view.onHotspot = ^(NSString* hotspotId) {
    [tapped addObject:hotspotId];
  };
  view.spec = [self missingAssetSpec];
  [self.hostView addSubview:view];
  [view layoutIfNeeded];

  NSString* reported = [self awaitErrorIn:errors containing:@"missing.pag"];
  XCTAssertNotNil(reported, @"The missing asset was not reported.");
  XCTAssertTrue([reported hasPrefix:@"1:"], @"Unexpected error: %@", reported);
  XCTAssertFalse(firstFrameDelivered, @"The degraded view drew a first frame.");
  BOOL sawFallback = NO;
  for (UIView* subview in view.subviews) {
    if ([subview isKindOfClass:[UIImageView class]]) {
      sawFallback = YES;
      XCTAssertFalse(subview.hidden, @"The fallback image is not visible.");
    }
  }
  XCTAssertTrue(sawFallback, @"The view has no fallback image.");

  XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(50, 160) timestamp:0]);
  XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(50, 160) timestamp:0.03]);
  XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(260, 160) timestamp:0]);
  XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(260, 160) timestamp:0.03]);
  XCTAssertFalse([view testTouchBeganAtPoint:CGPointMake(ClaimCenterX, ClaimCenterY) timestamp:0]);
  XCTAssertEqualObjects((@[ @"hs_claimCoupon", @"hs_openDetail" ]), tapped);

  NSArray<id>* elements = [self awaitHotspotIds:@[ @"hs_claimCoupon", @"hs_openDetail" ] inView:view];
  XCTAssertEqual(2, elements.count);
  [self assertElement:elements[0] frame:CGRectMake(20, 140, 60, 40)];
  [self assertElement:elements[1] frame:CGRectMake(200, 140, 120, 40)];
}

- (void)testDegradeGPUUnavailable {
  [PAGXRenderTarget testSetForceGPUUnavailable:YES];
  @try {
    PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
    view.contentScaleFactor = 1;
    NSMutableArray<NSString*>* errors = [NSMutableArray array];
    NSMutableArray<NSString*>* tapped = [NSMutableArray array];
    __block BOOL firstFrameDelivered = NO;
    view.onError = ^(NSInteger code, NSString* message) {
      [errors addObject:[NSString stringWithFormat:@"%ld:%@", (long)code, message]];
    };
    view.onFirstFrame = ^{
      firstFrameDelivered = YES;
    };
    view.onHotspot = ^(NSString* hotspotId) {
      [tapped addObject:hotspotId];
    };
    view.spec = [self declaredRectSpec];
    [self.hostView addSubview:view];
    [view layoutIfNeeded];

    NSString* reported = [self awaitErrorIn:errors containing:@"3:"];
    XCTAssertNotNil(reported, @"The GPU failure was not reported.");
    XCTAssertFalse(firstFrameDelivered, @"The degraded view drew a first frame.");
    BOOL sawFallback = NO;
    for (UIView* subview in view.subviews) {
      if ([subview isKindOfClass:[UIImageView class]]) {
        sawFallback = YES;
        XCTAssertFalse(subview.hidden, @"The fallback image is not visible.");
      }
    }
    XCTAssertTrue(sawFallback, @"The view has no fallback image.");

    XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(50, 160) timestamp:0]);
    XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(50, 160) timestamp:0.03]);
    XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(260, 160) timestamp:0]);
    XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(260, 160) timestamp:0.03]);
    XCTAssertFalse([view testTouchBeganAtPoint:CGPointMake(ClaimCenterX, ClaimCenterY) timestamp:0]);
    XCTAssertEqualObjects((@[ @"hs_claimCoupon", @"hs_openDetail" ]), tapped);

    NSArray<id>* elements = [self awaitHotspotIds:@[ @"hs_claimCoupon", @"hs_openDetail" ] inView:view];
    XCTAssertEqual(2, elements.count);
    [self assertElement:elements[0] frame:CGRectMake(20, 140, 60, 40)];
    [self assertElement:elements[1] frame:CGRectMake(200, 140, 120, 40)];
  } @finally {
    [PAGXRenderTarget testSetForceGPUUnavailable:NO];
  }
}

- (void)testDegradeTargetCreationFailed {
  [PAGXRenderTarget testSetForceTargetCreationFailure:YES];
  @try {
    PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
    view.contentScaleFactor = 1;
    NSMutableArray<NSString*>* errors = [NSMutableArray array];
    NSMutableArray<NSString*>* tapped = [NSMutableArray array];
    __block BOOL firstFrameDelivered = NO;
    view.onError = ^(NSInteger code, NSString* message) {
      [errors addObject:[NSString stringWithFormat:@"%ld:%@", (long)code, message]];
    };
    view.onFirstFrame = ^{
      firstFrameDelivered = YES;
    };
    view.onHotspot = ^(NSString* hotspotId) {
      [tapped addObject:hotspotId];
    };
    view.spec = [self declaredRectSpec];
    [self.hostView addSubview:view];
    [view layoutIfNeeded];

    NSString* reported = [self awaitErrorIn:errors containing:@"render target"];
    XCTAssertNotNil(reported, @"The failed render target was not reported.");
    XCTAssertTrue([reported hasPrefix:@"1:"], @"Unexpected error: %@", reported);
    XCTAssertFalse(firstFrameDelivered, @"The degraded view drew a first frame.");
    BOOL sawFallback = NO;
    for (UIView* subview in view.subviews) {
      if ([subview isKindOfClass:[UIImageView class]]) {
        sawFallback = YES;
        XCTAssertFalse(subview.hidden, @"The fallback image is not visible.");
      }
    }
    XCTAssertTrue(sawFallback, @"The view has no fallback image.");

    XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(50, 160) timestamp:0]);
    XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(50, 160) timestamp:0.03]);
    XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(260, 160) timestamp:0]);
    XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(260, 160) timestamp:0.03]);
    XCTAssertFalse([view testTouchBeganAtPoint:CGPointMake(ClaimCenterX, ClaimCenterY) timestamp:0]);
    XCTAssertEqualObjects((@[ @"hs_claimCoupon", @"hs_openDetail" ]), tapped);

    NSArray<id>* elements = [self awaitHotspotIds:@[ @"hs_claimCoupon", @"hs_openDetail" ] inView:view];
    XCTAssertEqual(2, elements.count);
    [self assertElement:elements[0] frame:CGRectMake(20, 140, 60, 40)];
    [self assertElement:elements[1] frame:CGRectMake(200, 140, 120, 40)];
  } @finally {
    [PAGXRenderTarget testSetForceTargetCreationFailure:NO];
  }
}

- (void)testDegradeSnapshotShowsFallback {
  UIImage* fallback = [self imageNamed:@"basic"];
  XCTAssertNotNil(fallback);
  [PAGXRenderTarget testSetForceGPUUnavailable:YES];
  @try {
    PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
    view.contentScaleFactor = 1;
    NSMutableArray<NSString*>* errors = [NSMutableArray array];
    view.onError = ^(NSInteger code, NSString* message) {
      [errors addObject:[NSString stringWithFormat:@"%ld:%@", (long)code, message]];
    };
    view.spec = [self mismatchedFallbackSpec];
    [self.hostView addSubview:view];
    [view layoutIfNeeded];
    XCTAssertNotNil([self awaitErrorIn:errors containing:@"3:"], @"The GPU failure was not reported.");

    // The island itself still renders offscreen, so the snapshot has to hold the fallback image the
    // degraded view shows on screen instead of the scene.
    UIImage* snapshot = [view snapshotFull:NO];
    XCTAssertNotNil(snapshot);
    NSData* expected = [self rgbaFromImage:fallback size:CGSizeMake(RolesWidth, RolesHeight)];
    NSData* actual = [self rgbaFromImage:snapshot size:CGSizeMake(RolesWidth, RolesHeight)];
    XCTAssertNotNil(expected);
    XCTAssertNotNil(actual);
    [self assertPixels:expected closeTo:actual];
  } @finally {
    [PAGXRenderTarget testSetForceGPUUnavailable:NO];
  }
}

- (void)testFirstFrameRedelivery {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, BasicWidth, BasicHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self basicSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  // The listener is attached after the first frame was delivered, so it is called at once.
  XCTestExpectation* redelivered = [self expectationWithDescription:@"redelivered first frame"];
  view.onFirstFrame = ^{
    [redelivered fulfill];
  };
  [self waitForExpectations:@[ redelivered ] timeout:5];
}

- (void)testErrorRedelivery {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  view.contentScaleFactor = 1;
  NSMutableArray<NSString*>* errors = [NSMutableArray array];
  view.onError = ^(NSInteger code, NSString* message) {
    [errors addObject:[NSString stringWithFormat:@"%ld:%@", (long)code, message]];
  };
  view.spec = [self missingAssetSpec];
  [self.hostView addSubview:view];
  [view layoutIfNeeded];
  XCTAssertNotNil([self awaitErrorIn:errors containing:@"missing.pag"],
                  @"The missing asset was not reported.");

  // The listener is attached after the error was delivered, so it is called at once.
  NSMutableArray<NSString*>* redelivered = [NSMutableArray array];
  view.onError = ^(NSInteger code, NSString* message) {
    [redelivered addObject:[NSString stringWithFormat:@"%ld:%@", (long)code, message]];
  };
  NSString* again = [self awaitErrorIn:redelivered containing:@"missing.pag"];
  XCTAssertNotNil(again, @"The listener attached after the error was not called.");
  XCTAssertTrue([again hasPrefix:@"1:"], @"Unexpected error: %@", again);
}

- (void)testSnapshotScreenPixels {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  view.contentScaleFactor = 2;
  UIView* slotView = [[UIView alloc] initWithFrame:CGRectZero];
  slotView.backgroundColor = [UIColor magentaColor];
  [view setSlotView:slotView forName:SlotName];
  view.spec = [self slotsSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  CGRect expectedSlot = CGRectMake(SlotX, SlotY, SlotWidth, SlotHeight);
  CGRect slotFrame = [self awaitSlotFrame:slotView inView:view expected:expectedSlot];

  NSData* rendered = [self awaitDrawable:view];
  XCTAssertNotNil(rendered);
  XCTAssertEqual(rendered.length, (NSUInteger)(RolesWidth * 2 * RolesHeight * 2 * 4));

  // The snapshot holds one pixel per screen pixel, like the window it is compared with.
  UIImage* snapshot = [view snapshotFull:NO];
  XCTAssertNotNil(snapshot);
  XCTAssertEqualWithAccuracy(snapshot.scale, 2, 0.001);
  XCTAssertEqualWithAccuracy(snapshot.size.width, RolesWidth, 0.5);
  XCTAssertEqualWithAccuracy(snapshot.size.height, RolesHeight, 0.5);
  NSData* snapshotPixels =
      [self rgbaFromImage:snapshot size:CGSizeMake(RolesWidth * 2, RolesHeight * 2)];
  XCTAssertNotNil(snapshotPixels);
  XCTAssertEqual(snapshotPixels.length, rendered.length);

  CGRect slotRectInPixels =
      CGRectMake(slotFrame.origin.x * 2, slotFrame.origin.y * 2, slotFrame.size.width * 2,
                 slotFrame.size.height * 2);
  [self assertPixels:rendered
      closeToOutside:snapshotPixels
                 rect:slotRectInPixels
                width:RolesWidth * 2];
  [self assertPixelInData:snapshotPixels
                       x:static_cast<int>(CGRectGetMidX(slotFrame) * 2)
                       y:static_cast<int>(CGRectGetMidY(slotFrame) * 2)
                     red:255
                   green:0
                    blue:255
                   width:RolesWidth * 2];
}

- (void)testFreezeProgress {
  UIImage* motionFirstFrame = [self imageNamed:@"motion"];
  UIImage* stateFirstFrame = [self imageNamed:@"states"];
  XCTAssertNotNil(motionFirstFrame);
  XCTAssertNotNil(stateFirstFrame);
  NSData* expectedMotion =
      [self rgbaFromImage:motionFirstFrame size:CGSizeMake(MotionWidth, MotionHeight)];
  NSData* expectedState =
      [self rgbaFromImage:stateFirstFrame size:CGSizeMake(MotionWidth, MotionHeight)];
  XCTAssertNotNil(expectedMotion);
  XCTAssertNotNil(expectedState);

  PAGXView.testFreezeProgress = @0;
  @try {
    PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, MotionWidth, MotionHeight)];
    view.contentScaleFactor = 1;
    UIView* slotView = [[UIView alloc] initWithFrame:CGRectZero];
    [view setSlotView:slotView forName:MotionSlotName];
    view.spec = [self motionSpec];
    NSMutableArray<NSString*>* tapped = [NSMutableArray array];
    view.onHotspot = ^(NSString* hotspotId) {
      [tapped addObject:hotspotId];
    };
    XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
    view.onFirstFrame = ^{
      [firstFrame fulfill];
    };
    [self.hostView addSubview:view];
    [self waitForExpectations:@[ firstFrame ] timeout:10];

    NSData* frozen = [self awaitDrawable:view];
    XCTAssertNotNil(frozen);
    [self assertPixels:expectedMotion closeTo:frozen];
    [self assertPixelInData:frozen
                       x:MoverStartX + 1
                       y:MoverRowY
                     red:255
                   green:59
                    blue:48
                   width:MotionWidth];
    [self assertPixelInData:frozen
                       x:MoverEndX
                       y:MoverRowY
                     red:255
                   green:255
                    blue:255
                   width:MotionWidth];

    // A frozen view keeps its first frame while time passes and ignores play.
    [NSThread sleepForTimeInterval:FreezeWait];
    [view play];
    [NSThread sleepForTimeInterval:FreezeWait];
    NSData* later = [self awaitDrawable:view];
    XCTAssertNotNil(later);
    [self assertPixels:expectedMotion closeTo:later];

    // Values, hotspots and slots keep working while the timeline is frozen.
    XCTAssertTrue([view setBoolean:NO forField:@"showDot"]);
    XCTAssertTrue([view testTouchBeganAtPoint:CGPointMake(MotionHotspotX, MotionHotspotY)
                                    timestamp:0]);
    XCTAssertTrue([view testTouchEndedAtPoint:CGPointMake(MotionHotspotX, MotionHotspotY)
                                    timestamp:0.03]);
    XCTAssertEqualObjects((@[ @"hs_mover" ]), tapped);
    CGRect expectedSlot =
        CGRectMake(MotionSlotX, MotionSlotY, MotionSlotWidth, MotionSlotHeight);
    CGRect slotFrame = [self awaitSlotFrame:slotView inView:view expected:expectedSlot];
    XCTAssertEqualWithAccuracy(slotFrame.origin.x, expectedSlot.origin.x, 1.0);
    XCTAssertEqualWithAccuracy(slotFrame.origin.y, expectedSlot.origin.y, 1.0);
    NSData* withoutDot = [self awaitPixelInView:view
                                              x:DotX
                                              y:DotY
                                            red:255
                                          green:255
                                           blue:255
                                          width:MotionWidth];
    [self assertPixelInData:withoutDot
                       x:DotX
                       y:DotY
                     red:255
                   green:255
                    blue:255
                   width:MotionWidth];

    // A state machine stays in its initial state while frozen.
    PAGXView* stateView =
        [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, MotionWidth, MotionHeight)];
    stateView.contentScaleFactor = 1;
    stateView.spec = [self statesSpec];
    XCTestExpectation* stateFirstFrame = [self expectationWithDescription:@"state first frame"];
    stateView.onFirstFrame = ^{
      [stateFirstFrame fulfill];
    };
    [self.hostView addSubview:stateView];
    [self waitForExpectations:@[ stateFirstFrame ] timeout:10];
    [NSThread sleepForTimeInterval:FreezeWait];
    NSData* frozenState = [self awaitDrawable:stateView];
    XCTAssertNotNil(frozenState);
    [self assertPixels:expectedState closeTo:frozenState];
  } @finally {
    PAGXView.testFreezeProgress = nil;
  }

  // Without the freeze the same asset plays on its own, so the checks above can fail.
  PAGXView* playingView =
      [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, MotionWidth, MotionHeight)];
  playingView.contentScaleFactor = 1;
  playingView.spec = [self motionSpec];
  XCTestExpectation* playingFirstFrame = [self expectationWithDescription:@"playing first frame"];
  playingView.onFirstFrame = ^{
    [playingFirstFrame fulfill];
  };
  [self.hostView addSubview:playingView];
  [self waitForExpectations:@[ playingFirstFrame ] timeout:10];
  NSData* moved = [self awaitMovedSquare:playingView];
  XCTAssertNotNil(moved);
  [self assertPixelInData:moved
                       x:MoverStartX + 1
                       y:MoverRowY
                     red:255
                   green:255
                    blue:255
                   width:MotionWidth];
}

- (void)testPlaybackEnd {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, MotionWidth, MotionHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self onceSpec];
  NSMutableArray<NSNumber*>* ended = [NSMutableArray array];
  view.onPlaybackEnd = ^{
    [ended addObject:@1];
  };
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];
  [self awaitPlaybackEndCount:ended expected:1];

  // A timeline that plays once stops on its last frame and stays there.
  NSData* last = [self awaitPixelInView:view
                                      x:MoverEndX + 1
                                      y:MoverRowY
                                    red:255
                                  green:59
                                   blue:48
                                  width:MotionWidth];
  [self assertPixelInData:last
                       x:MoverEndX + 1
                       y:MoverRowY
                     red:255
                   green:59
                    blue:48
                   width:MotionWidth];
  [self assertPixelInData:last
                       x:MoverStartX + 1
                       y:MoverRowY
                     red:255
                   green:255
                    blue:255
                   width:MotionWidth];
  [NSThread sleepForTimeInterval:PlaybackPeriod];
  NSData* later = [self awaitDrawable:view];
  [self assertPixelInData:later
                       x:MoverEndX + 1
                       y:MoverRowY
                     red:255
                   green:59
                    blue:48
                   width:MotionWidth];
  XCTAssertEqual(ended.count, 1, @"The end was reported more than once.");

  // Playing again starts over and reports the end a second time.
  [view play];
  [self awaitPlaybackEndCount:ended expected:2];
  NSData* again = [self awaitPixelInView:view
                                      x:MoverEndX + 1
                                      y:MoverRowY
                                    red:255
                                  green:59
                                   blue:48
                                  width:MotionWidth];
  [self assertPixelInData:again
                       x:MoverEndX + 1
                       y:MoverRowY
                     red:255
                   green:59
                    blue:48
                   width:MotionWidth];
}

- (void)testTimelineStartsAtFirstFrame {
  PAGXView.testFirstFrameDelay = 0.3;
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, MotionWidth, MotionHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self onceSpec];
  __block double progressAtFirstFrame = -1;
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    progressAtFirstFrame = view.testFirstFrameProgress;
    [firstFrame fulfill];
  };
  @try {
    [self.hostView addSubview:view];
    [self waitForExpectations:@[ firstFrame ] timeout:10];
    XCTAssertEqual(progressAtFirstFrame, 0.0, @"The first frame is past the start of the timeline.");
    // The first advance after the first frame is one frame interval, not the time the slow
    // first draw took.
    double first = -1;
    NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:10];
    while (first < 0 && deadline.timeIntervalSinceNow > 0) {
      first = view.testFirstAdvanceProgress;
      [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    }
    XCTAssertGreaterThan(first, 0.0, @"The timeline never advanced after the first frame.");
    XCTAssertLessThan(first, 0.1, @"The timeline skipped the opening after the first frame.");
  } @finally {
    PAGXView.testFirstFrameDelay = 0;
  }
}

// The default timeline follows the real time between display link ticks rather than the frame
// duration the link reports, because a ProMotion display can report the duration of a faster
// refresh rate than the one the link actually ticks at. The reported duration is shrunk here, so a
// clock built on it would take many times the length of the timeline to reach the end.
- (void)testTimelineFollowsTimeBetweenTicks {
  constexpr NSTimeInterval onceDuration = 0.5;
  [PAGXRenderTarget testSetDisplayLinkDuration:onceDuration / 300];
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, MotionWidth, MotionHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self onceSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  __block NSDate* endedAt = nil;
  view.onPlaybackEnd = ^{
    endedAt = [NSDate date];
  };
  @try {
    [self.hostView addSubview:view];
    [self waitForExpectations:@[ firstFrame ] timeout:10];
    NSDate* startedAt = [NSDate date];
    NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:onceDuration * 8];
    while (endedAt == nil && deadline.timeIntervalSinceNow > 0) {
      [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    }
    XCTAssertNotNil(endedAt, @"The timeline did not reach its end in real time.");
    if (endedAt != nil) {
      XCTAssertLessThan([endedAt timeIntervalSinceDate:startedAt], onceDuration * 3,
                        @"The timeline ran slower than real time.");
    }
  } @finally {
    [PAGXRenderTarget testSetDisplayLinkDuration:0];
  }
}

- (void)testAutoPlayOff {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, MotionWidth, MotionHeight)];
  view.contentScaleFactor = 1;
  view.autoPlay = NO;
  view.spec = [self onceSpec];
  NSMutableArray<NSNumber*>* ended = [NSMutableArray array];
  view.onPlaybackEnd = ^{
    [ended addObject:@1];
  };
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  // Without autoplay the island stays on its first frame for longer than the timeline. The run
  // loop keeps running, so a display link that advanced the timeline would show it.
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:PlaybackPeriod * 2]];
  NSData* still = [self awaitDrawable:view];
  [self assertPixelInData:still
                       x:MoverStartX + 1
                       y:MoverRowY
                     red:255
                   green:59
                    blue:48
                   width:MotionWidth];
  [self assertPixelInData:still
                       x:MoverEndX + 1
                       y:MoverRowY
                     red:255
                   green:255
                    blue:255
                   width:MotionWidth];
  XCTAssertEqual(ended.count, 0u, @"The end was reported without playing.");

  // play then follows the usual playback: the timeline plays once and stops at its end.
  [view play];
  [self awaitPlaybackEndCount:ended expected:1];
  NSData* last = [self awaitPixelInView:view
                                      x:MoverEndX + 1
                                      y:MoverRowY
                                    red:255
                                  green:59
                                   blue:48
                                  width:MotionWidth];
  [self assertPixelInData:last
                       x:MoverStartX + 1
                       y:MoverRowY
                     red:255
                   green:255
                    blue:255
                   width:MotionWidth];
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:PlaybackPeriod]];
  XCTAssertEqual(ended.count, 1u, @"The end was reported more than once.");
}

- (void)testPlaybackRepeatCount {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, MotionWidth, MotionHeight)];
  view.contentScaleFactor = 1;
  // The asset loops forever, so a positive repeat count is the only thing that can end it.
  view.repeatCount = 2;
  view.spec = [self motionSpec];
  NSMutableArray<NSNumber*>* ended = [NSMutableArray array];
  view.onPlaybackEnd = ^{
    [ended addObject:@1];
  };
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];
  [self awaitPlaybackEndCount:ended expected:1];
  NSData* last = [self awaitPixelInView:view
                                      x:MoverEndX + 1
                                      y:MoverRowY
                                    red:255
                                  green:59
                                   blue:48
                                  width:MotionWidth];
  [self assertPixelInData:last
                       x:MoverEndX + 1
                       y:MoverRowY
                     red:255
                   green:59
                    blue:48
                   width:MotionWidth];
  [self assertPixelInData:last
                       x:MoverStartX + 1
                       y:MoverRowY
                     red:255
                   green:255
                    blue:255
                   width:MotionWidth];
  [NSThread sleepForTimeInterval:PlaybackPeriod * 2];
  XCTAssertEqual(ended.count, 1, @"The end was reported more than once.");
}

- (void)testPlaybackRepeatCountPingPong {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, MotionWidth, MotionHeight)];
  view.contentScaleFactor = 1;
  view.repeatCount = 1;
  view.spec = [self pingPongSpec];
  NSMutableArray<NSNumber*>* ended = [NSMutableArray array];
  view.onPlaybackEnd = ^{
    [ended addObject:@1];
  };
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];
  [self awaitPlaybackEndCount:ended expected:1];

  // One period of a ping-pong timeline ends where it started.
  NSData* last = [self awaitPixelInView:view
                                      x:MoverStartX + 1
                                      y:MoverRowY
                                    red:255
                                  green:59
                                   blue:48
                                  width:MotionWidth];
  [self assertPixelInData:last
                       x:MoverStartX + 1
                       y:MoverRowY
                     red:255
                   green:59
                    blue:48
                   width:MotionWidth];
  [self assertPixelInData:last
                       x:MoverEndX + 1
                       y:MoverRowY
                     red:255
                   green:255
                    blue:255
                   width:MotionWidth];
}

- (void)testPlaybackEndLoopingAsset {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, MotionWidth, MotionHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self motionSpec];
  NSMutableArray<NSNumber*>* ended = [NSMutableArray array];
  view.onPlaybackEnd = ^{
    [ended addObject:@1];
  };
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];
  [NSThread sleepForTimeInterval:PlaybackPeriod * 3];
  XCTAssertEqual(ended.count, 0, @"A looping timeline reported its end.");
}

- (void)testPlaybackEndStateMachine {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, MotionWidth, MotionHeight)];
  view.contentScaleFactor = 1;
  view.repeatCount = 1;
  view.spec = [self statesSpec];
  NSMutableArray<NSNumber*>* ended = [NSMutableArray array];
  view.onPlaybackEnd = ^{
    [ended addObject:@1];
  };
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];
  [NSThread sleepForTimeInterval:PlaybackPeriod * 3];
  XCTAssertEqual(ended.count, 0, @"A state machine reported its end.");
}

- (void)testSnapshot {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, MotionWidth, MotionHeight)];
  view.contentScaleFactor = 1;
  UIView* slotView = [[UIView alloc] initWithFrame:CGRectZero];
  slotView.backgroundColor = [UIColor magentaColor];
  [view setSlotView:slotView forName:SlotName];
  view.spec = [self slotsSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  CGRect expectedSlot = CGRectMake(SlotX, SlotY, SlotWidth, SlotHeight);
  CGRect slotFrame = [self awaitSlotFrame:slotView inView:view expected:expectedSlot];
  XCTAssertEqualWithAccuracy(slotFrame.origin.x, expectedSlot.origin.x, 1.0);
  XCTAssertEqualWithAccuracy(slotFrame.origin.y, expectedSlot.origin.y, 1.0);

  NSData* rendered = [self awaitDrawable:view];
  XCTAssertNotNil(rendered);
  UIImage* snapshot = [view snapshotFull:NO];
  XCTAssertNotNil(snapshot);
  NSData* snapshotPixels =
      [self rgbaFromImage:snapshot size:CGSizeMake(RolesWidth, RolesHeight)];
  XCTAssertNotNil(snapshotPixels);

  // The PAGX part matches the window outside the slot, and the slot view is drawn on top of it
  // at its own position.
  [self assertPixels:rendered
      closeToOutside:snapshotPixels
                 rect:slotFrame
                width:RolesWidth];
  [self assertPixelInData:snapshotPixels
                       x:static_cast<int>(CGRectGetMidX(slotFrame))
                       y:static_cast<int>(CGRectGetMidY(slotFrame))
                     red:255
                   green:0
                    blue:255
                   width:RolesWidth];
  const uint8_t* renderedPixels = static_cast<const uint8_t*>(rendered.bytes);
  auto slotIndex = (static_cast<size_t>(static_cast<int>(CGRectGetMidY(slotFrame))) * RolesWidth +
                    static_cast<int>(CGRectGetMidX(slotFrame))) * 4;
  XCTAssertTrue(renderedPixels[slotIndex] != 255 || renderedPixels[slotIndex + 1] != 0 ||
                    renderedPixels[slotIndex + 2] != 255,
                @"The window already shows the slot view.");

  // A full snapshot of a non-scrolling island covers the same area.
  UIImage* full = [view snapshotFull:YES];
  XCTAssertNotNil(full);
  NSData* fullPixels = [self rgbaFromImage:full size:CGSizeMake(RolesWidth, RolesHeight)];
  XCTAssertNotNil(fullPixels);
  [self assertPixels:snapshotPixels closeTo:fullPixels];
}

- (void)testBackgroundForeground {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ValuesSize, ValuesSize)];
  view.contentScaleFactor = 1;
  view.spec = [self valuesSpec];
  NSMutableArray<NSString*>* errors = [NSMutableArray array];
  __block NSInteger firstFrameCount = 0;
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    firstFrameCount++;
    [firstFrame fulfill];
  };
  view.onError = ^(NSInteger code, NSString* message) {
    [errors addObject:[NSString stringWithFormat:@"%ld:%@", (long)code, message]];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  XCTAssertTrue([view setColorARGB:0xFF00FF00 forField:@"tint"]);
  NSData* before = [self awaitPixelInView:view
                                        x:20
                                        y:20
                                      red:0
                                    green:255
                                     blue:0
                                    width:ValuesSize];

  // The window goes away while the app is in the background and comes back afterwards.
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationDidEnterBackgroundNotification
                    object:nil];
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationWillEnterForegroundNotification
                    object:nil];

  NSData* after = [self awaitPixelInView:view
                                       x:20
                                       y:20
                                     red:0
                                   green:255
                                    blue:0
                                   width:ValuesSize];
  [self assertPixels:before closeTo:after];
  XCTAssertEqual(1, firstFrameCount, @"The first frame was delivered again.");
  for (UIView* subview in view.subviews) {
    if ([subview isKindOfClass:[UIImageView class]]) {
      XCTAssertTrue(subview.hidden, @"The fallback image is visible again.");
    }
  }
  XCTAssertEqual(0, errors.count, @"The view reported an error: %@", errors);
}

- (void)testScrollApi {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ScrollWidth, ScrollViewHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self scrollSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  XCTAssertNotNil(view.scrollView);
  UIImage* full = [view snapshotFull:YES];
  XCTAssertNotNil(full);
  NSData* reference = [self rgbaFromImage:full size:CGSizeMake(ScrollWidth, ScrollHeight)];
  view.scrollView.contentOffset = CGPointMake(0, ScrollViewHeight);
  XCTAssertEqualWithAccuracy(view.scrollView.contentOffset.y, ScrollViewHeight, 0.5);
  // The second strip now starts at the top of the view, so it has to show the first band of the
  // second screen instead of the first band of the content.
  NSData* strip = [self awaitStripMatchingReference:reference index:1 inView:view];
  [self assertPixelInData:strip x:10 y:10 red:0 green:137 blue:123 width:ScrollWidth];
}

- (void)testContentInsets {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ScrollWidth, ScrollViewHeight)];
  view.contentScaleFactor = 1;
  view.contentInsets = UIEdgeInsetsMake(ScrollTopInset, 0, ScrollBottomInset, 0);
  UIView* slotView = [[UIView alloc] initWithFrame:CGRectZero];
  slotView.backgroundColor = [UIColor blackColor];
  [view setSlotView:slotView forName:ScrollSlotName];
  view.spec = [self scrollSpec];
  NSMutableArray<NSString*>* tapped = [NSMutableArray array];
  view.onHotspot = ^(NSString* hotspotId) {
    [tapped addObject:hotspotId];
  };
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  // The content starts below the top inset, so the first hotspot moved down with it.
  CGPoint inHotspot = CGPointMake(187, ScrollTopInset + ScrollTopHotspotTop + 30);
  [self awaitTap:view point:inHotspot tapped:tapped expected:@"hs_top"];
  [tapped removeAllObjects];
  XCTAssertFalse([view testTouchBeganAtPoint:CGPointMake(187, 20) timestamp:0]);
  XCTAssertFalse([view testTouchEndedAtPoint:CGPointMake(187, 20) timestamp:0.03]);
  XCTAssertEqual(0, tapped.count, @"A tap inside the top inset hit a hotspot.");

  CGFloat maxOffset = ScrollHeight + ScrollBottomInset - ScrollViewHeight;
  view.scrollView.contentOffset = CGPointMake(0, maxOffset);
  XCTAssertEqualWithAccuracy(view.scrollView.contentOffset.y, maxOffset, 0.5);
  CGFloat hotspotTop = ScrollBottomHotspotTop - maxOffset;
  XCTAssertTrue(hotspotTop + ScrollHotspotHeight <= ScrollViewHeight - ScrollBottomInset,
                @"The last hotspot is not above the bottom inset.");
  CGPoint inLastHotspot = CGPointMake(187, hotspotTop + ScrollHotspotHeight / 2);
  [self awaitTap:view point:inLastHotspot tapped:tapped expected:@"hs_bottom"];

  // The slot keeps its place inside the content while the content itself moves.
  view.scrollView.contentOffset = CGPointMake(0, 700);
  XCTAssertEqualWithAccuracy(slotView.frame.origin.x, ScrollSlotX, 1.0);
  XCTAssertEqualWithAccuracy(slotView.frame.origin.y, ScrollSlotY, 1.0);
  XCTAssertEqualWithAccuracy(slotView.frame.size.width, ScrollSlotWidth, 1.0);
  XCTAssertEqualWithAccuracy(slotView.frame.size.height, ScrollSlotHeight, 1.0);
  [self assertMarkerSlotDistance:[self awaitStrip:1 inView:view]
                             index:1
                          slotView:slotView
                             scale:static_cast<int>(view.contentScaleFactor + 0.5)];
}

/**
 * Covers hotspot hit testing through the scroll container after the content has been scrolled: a
 * touch in the scroll view reports content coordinates that include the content offset, so the
 * point handed to the view has to be translated back to the view's coordinates before the hotspot
 * lookup adds the offset again.
 */
- (void)testScrollHotspotTouchAfterScroll {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ScrollWidth, ScrollViewHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self scrollSpec];
  NSMutableArray<NSString*>* tapped = [NSMutableArray array];
  view.onHotspot = ^(NSString* hotspotId) {
    [tapped addObject:hotspotId];
  };
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  // Scroll so that the middle hotspot sits near the top of the viewport. Its center is reported in
  // content coordinates by the scroll container.
  view.scrollView.contentOffset = CGPointMake(0, 700);
  XCTAssertEqualWithAccuracy(view.scrollView.contentOffset.y, 700, 0.5);
  CGPoint inMiddle = CGPointMake(187, 700 + ScrollHotspotHeight / 2);
  XCTAssertTrue([view testScrollTouchBeganAtContentPoint:inMiddle timestamp:0]);
  [view testScrollTouchMovedAtContentPoint:CGPointMake(189, inMiddle.y) timestamp:0.02];
  XCTAssertTrue([view testScrollTouchEndedAtContentPoint:CGPointMake(189, inMiddle.y) timestamp:0.03]);
  XCTAssertEqualObjects(tapped, (@[ @"hs_mid" ]));

  // The same point of the viewport observes nothing once the content has moved further and the
  // hotspot is no longer under it.
  [tapped removeAllObjects];
  view.scrollView.contentOffset = CGPointMake(0, 600);
  XCTAssertFalse([view testScrollTouchBeganAtContentPoint:CGPointMake(10, 700) timestamp:0]);
  XCTAssertFalse([view testScrollTouchEndedAtContentPoint:CGPointMake(10, 700) timestamp:0.03]);
  XCTAssertEqual(0, tapped.count, @"A tap that missed the scrolled hotspot reported one.");
}

/**
 * Covers the accessibility of a scroll island: the hotspot elements live in the container space of
 * the view, so their frames follow the scroll offset and content insets, the scroll container is
 * exposed in the accessibility tree, and both stay in step with scrolling.
 */
- (void)testScrollHotspotAccessibilityFrame {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ScrollWidth, ScrollViewHeight)];
  view.contentScaleFactor = 1;
  view.contentInsets = UIEdgeInsetsMake(ScrollTopInset, 0, ScrollBottomInset, 0);
  view.spec = [self scrollSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  XCTAssertEqualWithAccuracy(view.scrollView.contentOffset.y, -ScrollTopInset, 0.5);
  XCTAssertTrue([view.accessibilityElements containsObject:view.scrollView],
                @"The scroll container is missing from the accessibility tree.");
  CGRect topAtRest =
      CGRectMake(20, ScrollTopInset + ScrollTopHotspotTop, 335, ScrollHotspotHeight);
  CGRect middleAtRest = CGRectMake(20, ScrollTopInset + 700, 335, ScrollHotspotHeight);
  id top = [self awaitHotspotElement:@"hs_top" frame:topAtRest inView:view];
  XCTAssertNotNil(top);
  if (top != nil) {
    [self assertElement:top frame:topAtRest];
  }
  id middle = [self awaitHotspotElement:@"hs_mid" frame:middleAtRest inView:view];
  XCTAssertNotNil(middle);
  if (middle != nil) {
    [self assertElement:middle frame:middleAtRest];
  }

  view.scrollView.contentOffset = CGPointMake(0, 600);
  XCTAssertEqualWithAccuracy(view.scrollView.contentOffset.y, 600, 0.5);
  CGRect topScrolled = CGRectMake(20, ScrollTopHotspotTop - 600, 335, ScrollHotspotHeight);
  CGRect middleScrolled = CGRectMake(20, 700 - 600, 335, ScrollHotspotHeight);
  CGRect bottomScrolled = CGRectMake(20, ScrollBottomHotspotTop - 600, 335, ScrollHotspotHeight);
  top = [self awaitHotspotElement:@"hs_top" frame:topScrolled inView:view];
  XCTAssertNotNil(top);
  if (top != nil) {
    [self assertElement:top frame:topScrolled];
  }
  middle = [self awaitHotspotElement:@"hs_mid" frame:middleScrolled inView:view];
  XCTAssertNotNil(middle);
  if (middle != nil) {
    [self assertElement:middle frame:middleScrolled];
  }
  id bottom = [self awaitHotspotElement:@"hs_bottom" frame:bottomScrolled inView:view];
  XCTAssertNotNil(bottom);
  if (bottom != nil) {
    [self assertElement:bottom frame:bottomScrolled];
  }
  XCTAssertTrue([view.accessibilityElements containsObject:view.scrollView],
                @"The scroll container left the accessibility tree after scrolling.");
}

// Covers a slot view that is placed before the spec is set. The scroll container does not exist yet
// at that point, so the view has to move into the content view once the structure is built,
// otherwise it never follows the content.
- (void)testSlotBeforeSpec {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ScrollWidth, ScrollViewHeight)];
  view.contentScaleFactor = 1;
  UIView* slotView = [[UIView alloc] initWithFrame:CGRectZero];
  slotView.backgroundColor = [UIColor blackColor];
  [view setSlotView:slotView forName:ScrollSlotName];
  view.spec = [self scrollSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  // The slot view has to live inside the content view of the scroll container, so that scrolling
  // moves it on screen together with the content.
  XCTAssertEqualObjects(view.scrollView.subviews.firstObject, slotView.superview);
  CGRect onScreen = [slotView convertRect:slotView.bounds toView:view];
  XCTAssertEqualWithAccuracy(onScreen.origin.y, ScrollSlotY, 1.0);
  view.scrollView.contentOffset = CGPointMake(0, 700);
  onScreen = [slotView convertRect:slotView.bounds toView:view];
  XCTAssertEqualWithAccuracy(onScreen.origin.y, ScrollSlotY - 700, 1.0);
  [self assertMarkerSlotDistance:[self awaitStrip:1 inView:view]
                             index:1
                          slotView:slotView
                             scale:static_cast<int>(view.contentScaleFactor + 0.5)];
}

- (void)testStripSeam {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ScrollWidth, ScrollViewHeight)];
  view.contentScaleFactor = 1;
  UIView* slotView = [[UIView alloc] initWithFrame:CGRectZero];
  slotView.backgroundColor = [UIColor blackColor];
  [view setSlotView:slotView forName:ScrollSlotName];
  view.spec = [self scrollSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  UIImage* full = [view snapshotFull:YES];
  XCTAssertNotNil(full);
  NSData* reference = [self rgbaFromImage:full size:CGSizeMake(ScrollWidth, ScrollHeight)];
  XCTAssertNotNil(reference);
  // Scrolling down leaves the first two strips visible and keeps the third one alive as the next
  // strip, so both strip boundaries are covered by the comparison.
  view.scrollView.contentOffset = CGPointMake(0, ScrollViewHeight / 2);
  NSArray<NSNumber*>* expectedIndexes = @[ @0, @1, @2 ];
  XCTAssertEqualObjects(expectedIndexes, [self awaitStripIndexes:expectedIndexes inView:view]);
  for (NSInteger index = 0; index < 3; index++) {
    [self awaitStripMatchingReference:reference index:index inView:view];
  }
}

/**
 * Covers the coordinates of the scroll strips at the screen density of a real device: the strip
 * windows, their content offsets and the hotspot lookups all have to scale with the density.
 */
- (void)testScrollStripsAtScreenDensity {
  const int scale = 2;
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ScrollWidth, ScrollViewHeight)];
  view.contentScaleFactor = scale;
  view.spec = [self scrollSpec];
  NSMutableArray<NSString*>* tapped = [NSMutableArray array];
  view.onHotspot = ^(NSString* hotspotId) {
    [tapped addObject:hotspotId];
  };
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  UIImage* full = [view snapshotFull:YES];
  XCTAssertNotNil(full);
  NSData* reference =
      [self rgbaFromImage:full size:CGSizeMake(ScrollWidth * scale, ScrollHeight * scale)];
  XCTAssertNotNil(reference);
  view.scrollView.contentOffset = CGPointMake(0, ScrollViewHeight);
  [self awaitStripsSettledInView:view];
  [self awaitStripMatchingReference:reference index:1 inView:view];
  // The middle hotspot is at design y = 700, which is 100 points into the visible window.
  [self awaitTap:view
           point:CGPointMake(187, 100 + ScrollHotspotHeight / 2)
          tapped:tapped
        expected:@"hs_mid"];
}

- (void)testScrollSync {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ScrollWidth, ScrollViewHeight)];
  view.contentScaleFactor = 1;
  UIView* slotView = [[UIView alloc] initWithFrame:CGRectZero];
  slotView.backgroundColor = [UIColor blackColor];
  [view setSlotView:slotView forName:ScrollSlotName];
  view.spec = [self scrollSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  UIImage* full = [view snapshotFull:YES];
  NSData* reference = [self rgbaFromImage:full size:CGSizeMake(ScrollWidth, ScrollHeight)];

  // A fast scroll in steps: every step is captured and compared with the full render.
  for (int offset = 0; offset <= ScrollHeight - ScrollViewHeight; offset += ScrollStep) {
    view.scrollView.contentOffset = CGPointMake(0, offset);
    XCTAssertEqualWithAccuracy(slotView.frame.origin.y, ScrollSlotY, 1.0);
    int first = offset / ScrollViewHeight;
    int last = (offset + ScrollViewHeight - 1) / ScrollViewHeight;
    for (int index = first; index <= last; index++) {
      NSData* strip = [self awaitStripMatchingReference:reference index:index inView:view];
      [self assertMarkerSlotDistance:strip
                               index:index
                            slotView:slotView
                               scale:static_cast<int>(view.contentScaleFactor + 0.5)];
    }
  }

  // A fast scroll with a decelerating profile: strips are recycled while the content moves, and a
  // strip that waits for its redraw has to be covered by the fallback image instead of showing old
  // content. UIKit does not advance an animated content offset in this test host, so the movement
  // is driven with offsets of decreasing size.
  NSMutableSet<NSNumber*>* seenIndexes = [NSMutableSet set];
  view.scrollView.contentOffset = CGPointMake(0, 0);
  CGFloat offset = 0;
  CGFloat step = 240;
  while (offset < ScrollHeight - ScrollViewHeight) {
    offset = MIN(offset + step, ScrollHeight - ScrollViewHeight);
    step = step * 0.8 > 30 ? step * 0.8 : 30;
    view.scrollView.contentOffset = CGPointMake(0, offset);
    NSArray<PAGXStripInfo*>* strips = [view testStrips];
    XCTAssertTrue(strips.count <= 3, @"More than three strips are alive.");
    for (PAGXStripInfo* info in strips) {
      if (info.index >= 0) {
        [seenIndexes addObject:@(info.index)];
      }
      if (!info.ready) {
        XCTAssertTrue(info.covered, @"A strip waiting for its redraw is not covered by the fallback.");
      }
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];
  }
  XCTAssertTrue(seenIndexes.count >= 3, @"The scroll never recycled a strip.");
  XCTAssertEqualWithAccuracy(slotView.frame.origin.y, ScrollSlotY, 1.0);
  for (NSNumber* index in [self liveStripIndexesInView:view]) {
    NSData* strip = [self awaitStripMatchingReference:reference index:index.integerValue inView:view];
    [self assertMarkerSlotDistance:strip
                             index:index.integerValue
                          slotView:slotView
                             scale:static_cast<int>(view.contentScaleFactor + 0.5)];
  }
}

- (void)testResizeRescale {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  view.contentScaleFactor = 1;
  view.translatesAutoresizingMaskIntoConstraints = NO;
  UIView* slotView = [[UIView alloc] initWithFrame:CGRectZero];
  [view setSlotView:slotView forName:SlotName];
  view.spec = [self slotsSpec];
  __block NSInteger firstFrameCount = 0;
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    firstFrameCount++;
    if (firstFrameCount == 1) {
      [firstFrame fulfill];
    }
  };
  NSMutableArray<NSString*>* tapped = [NSMutableArray array];
  view.onHotspot = ^(NSString* hotspotId) {
    [tapped addObject:hotspotId];
  };
  [self.hostView addSubview:view];
  NSLayoutConstraint* widthConstraint = [view.widthAnchor constraintEqualToConstant:RolesWidth];
  [NSLayoutConstraint activateConstraints:@[
    [view.leadingAnchor constraintEqualToAnchor:self.hostView.leadingAnchor],
    [view.topAnchor constraintEqualToAnchor:self.hostView.topAnchor],
    widthConstraint
  ]];
  [self.hostView layoutIfNeeded];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  // A wider view scales the island by its width, so the height and the slot follow.
  CGFloat scale = ResizeWidth / static_cast<CGFloat>(RolesWidth);
  widthConstraint.constant = ResizeWidth;
  CGFloat height = [self awaitHeight:RolesHeight * scale ofView:view];
  XCTAssertEqualWithAccuracy(view.bounds.size.width, ResizeWidth, 0.5);
  XCTAssertEqualWithAccuracy(height, RolesHeight * scale, 1.0,
                             @"The height does not follow the width.");

  CGRect expected = CGRectMake(SlotX * scale, SlotY * scale, SlotWidth * scale, SlotHeight * scale);
  CGRect frame = [self awaitSlotFrame:slotView inView:view expected:expected];
  XCTAssertEqualWithAccuracy(frame.origin.x, expected.origin.x, 1.0);
  XCTAssertEqualWithAccuracy(frame.origin.y, expected.origin.y, 1.0);
  XCTAssertEqualWithAccuracy(frame.size.width, expected.size.width, 1.0);
  XCTAssertEqualWithAccuracy(frame.size.height, expected.size.height, 1.0);

  // The hotspot is queried on the tap, so it follows the new scale without a reload.
  [self awaitTap:view
           point:CGPointMake(CardLabelX * scale, CardLabelY * scale)
          tapped:tapped
        expected:@"hs_card"];
  [NSThread sleepForTimeInterval:0.5];
  XCTAssertEqual(1, firstFrameCount, @"The view loaded the asset again.");
}

- (void)testRotateScrollPosition {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ScrollWidth, ScrollViewHeight)];
  view.contentScaleFactor = 1;
  UIView* slotView = [[UIView alloc] initWithFrame:CGRectZero];
  slotView.backgroundColor = [UIColor blackColor];
  [view setSlotView:slotView forName:ScrollSlotName];
  view.spec = [self scrollSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  view.scrollView.contentOffset = CGPointMake(0, RotateOffset);
  XCTAssertEqualWithAccuracy(view.scrollView.contentOffset.y, RotateOffset, 0.5);

  // Rotating changes the width and the visible height at once: the reading position stays in
  // design coordinates and every strip is rebuilt at the new height.
  view.frame = CGRectMake(0, 0, RotateWidth, RotateHeight);
  [view setNeedsLayout];
  [view layoutIfNeeded];

  CGFloat scale = RotateWidth / static_cast<CGFloat>(ScrollWidth);
  CGFloat designTop = [self awaitDesignTop:RotateDesignTop inView:view];
  XCTAssertEqualWithAccuracy(designTop, RotateDesignTop, 1.0,
                             @"The reading position moved in design pixels.");

  XCTAssertEqualWithAccuracy(slotView.frame.origin.x, ScrollSlotX * scale, 1.0);
  XCTAssertEqualWithAccuracy(slotView.frame.origin.y, ScrollSlotY * scale, 1.0);
  XCTAssertEqualWithAccuracy(slotView.frame.size.width, ScrollSlotWidth * scale, 1.0);
  XCTAssertEqualWithAccuracy(slotView.frame.size.height, ScrollSlotHeight * scale, 1.0);

  // A strip that waits for its redraw at the new height is covered by the fallback image instead
  // of showing the window it drew before.
  [self assertStripsCoveredWhilePendingInView:view];
  [self assertStripFramesWithHeight:RotateHeight contentHeight:ScrollHeight * scale inView:view];
  // The strip that covers the top of the view shows the band the reading position points at, so
  // the strips were rebuilt for the new scale and height.
  int contentTop = static_cast<int>(designTop * scale);
  int index = contentTop / RotateHeight;
  NSData* strip = [self awaitStrip:index
                             point:CGPointMake(10, contentTop - index * RotateHeight + 20)
                             color:Band9Color
                             width:RotateWidth
                            inView:view];
  XCTAssertNotNil(strip);
}

/**
 * Covers a change of the visible height alone: the reading position stays where it was and the
 * strips are rebuilt for the new height, so a window that keeps its index is not left showing the
 * content of the old one.
 */
- (void)testStripHeightChange {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ScrollWidth, ScrollViewHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self scrollSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];
  XCTAssertNotNil([self awaitStrip:0 inView:view]);

  view.frame = CGRectMake(0, 0, ScrollWidth, RotateHeight);
  [view setNeedsLayout];
  [view layoutIfNeeded];
  XCTAssertEqualWithAccuracy(view.scrollView.contentOffset.y, 0, 0.5,
                             @"The reading position moved.");
  [self assertStripsCoveredWhilePendingInView:view];
  // The first strip keeps its index across the change, so it has to be rebuilt for the new height
  // instead of keeping the window it drew before.
  [self assertStripFramesWithHeight:RotateHeight contentHeight:ScrollHeight inView:view];
  XCTAssertEqualObjects((@[ @0 ]), [self awaitStripIndexes:@[ @0 ] inView:view]);
  NSData* strip = [self awaitStrip:0 point:CGPointMake(10, 20) color:Band0Color width:ScrollWidth inView:view];
  XCTAssertNotNil(strip);
  XCTAssertEqual(static_cast<int>(strip.length / 4 / static_cast<NSUInteger>(ScrollWidth)),
                 RotateHeight);
}

/**
 * Covers a static island that is taller than two window heights inside a native scroll container:
 * it must not be drawn into one tall render surface, a part that scrolls into view shows the
 * fallback image until it has been drawn, and hotspots and slots keep their places.
 */
- (void)testTallStaticIsland {
  UIScrollView* container = [[UIScrollView alloc] initWithFrame:self.hostView.bounds];
  container.contentSize = CGSizeMake(TallWidth, TallHeight);
  [self.hostView addSubview:container];

  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, TallWidth, TallHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self tallSpec];
  UIView* slotView = [[UIView alloc] initWithFrame:CGRectZero];
  slotView.backgroundColor = [UIColor blackColor];
  [view setSlotView:slotView forName:TallSlotName];
  NSMutableArray<NSString*>* tapped = [NSMutableArray array];
  view.onHotspot = ^(NSString* hotspotId) {
    [tapped addObject:hotspotId];
  };
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [container addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  CGFloat windowHeight = self.window.bounds.size.height;
  XCTAssertTrue(TallHeight > 2 * windowHeight, @"The island is not taller than two window heights.");
  [self assertNoSurfaceTallerThan:2 * windowHeight inView:view];
  NSArray<PAGXStripInfo*>* strips = [view testStrips];
  XCTAssertTrue(strips.count > 0, @"The island is not drawn with strips.");
  for (PAGXStripInfo* info in strips) {
    if (info.index < 0) {
      continue;
    }
    XCTAssertEqualWithAccuracy(info.frame.size.height, windowHeight, 1.0,
                               @"A strip is not as tall as the window.");
  }

  CGRect expectedSlot = CGRectMake(TallSlotX, TallSlotY, TallSlotWidth, TallSlotHeight);
  CGRect frame = [self awaitSlotFrame:slotView inView:view expected:expectedSlot];
  XCTAssertEqualWithAccuracy(frame.origin.x, expectedSlot.origin.x, 1.0);
  XCTAssertEqualWithAccuracy(frame.origin.y, expectedSlot.origin.y, 1.0);
  XCTAssertEqualWithAccuracy(frame.size.width, expectedSlot.size.width, 1.0);
  XCTAssertEqualWithAccuracy(frame.size.height, expectedSlot.size.height, 1.0);

  int windowHeightPixels = static_cast<int>(windowHeight);
  for (int offset = 0; offset <= TallHeight - windowHeightPixels; offset += TallStep) {
    container.contentOffset = CGPointMake(0, offset);
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    [self assertStripsCoveredWhilePendingInView:view];
    [self assertNoSurfaceTallerThan:2 * windowHeight inView:view];
    XCTAssertTrue([view testStrips].count <= 3, @"More than three strips are alive.");
    NSArray<NSNumber*>* indexes = [self liveStripIndexesInView:view];
    // The strips follow the visible part of the island instead of staying at the top.
    XCTAssertTrue([indexes containsObject:@(offset / windowHeightPixels)],
                  @"The strip that covers the top of the visible part is not alive: %@.", indexes);
    for (NSNumber* index in indexes) {
      [self assertTallStrip:index.integerValue
          showsItsWindowInView:view
                   stripHeight:windowHeightPixels];
      [self assertTallMarkerSlotDistance:[self awaitStrip:index.integerValue inView:view]
                                   index:index.integerValue
                             stripHeight:windowHeightPixels
                                 slotView:slotView];
    }
  }

  // The hotspots keep their island positions; each one is tapped while the part of the island that
  // holds it is visible.
  NSArray<NSArray*>* hotspots = @[
    @[ @(TallTopHotspotTop), @"hs_top" ],
    @[ @(TallMidHotspotTop), @"hs_mid" ],
    @[ @(TallBottomHotspotTop), @"hs_bottom" ]
  ];
  CGFloat maxScroll = TallHeight - windowHeight;
  for (NSArray* hotspot in hotspots) {
    CGFloat center = [hotspot[0] floatValue] + TallHotspotHeight / 2;
    CGFloat scrollTo = center - windowHeight / 2;
    if (scrollTo < 0) {
      scrollTo = 0;
    }
    if (scrollTo > maxScroll) {
      scrollTo = maxScroll;
    }
    container.contentOffset = CGPointMake(0, scrollTo);
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
    [self awaitTap:view
             point:CGPointMake(187, center)
            tapped:tapped
          expected:hotspot[1]];
  }
}

/**
 * Covers the process cache of asset bytes: loading the same resource twice reads the file once.
 */
- (void)testByteCacheReuse {
  NSBundle* bundle = [NSBundle bundleForClass:[PAGXViewTests class]];
  PAGXScene* first = [PAGXScene sceneNamed:@"basic.pag" subdirectory:nil inBundle:bundle];
  XCTAssertNotNil(first);
  NSInteger readsAfterFirst = [PAGXScene testAssetReadCount];
  PAGXScene* second = [PAGXScene sceneNamed:@"basic.pag" subdirectory:nil inBundle:bundle];
  XCTAssertNotNil(second);
  XCTAssertEqual(readsAfterFirst, [PAGXScene testAssetReadCount],
                 @"The asset bytes were read from the file again.");
  XCTAssertNotEqual(first, second, @"The scenes must not be shared.");
}

/**
 * Covers the memory a page costs: scrolling a ten-screen page to its end must not cost noticeably
 * more than scrolling a three-screen one, because only the strips around the visible area stay
 * alive. The peak is the sum of the pixel bytes of the mounted render surfaces and the number of
 * windows that hold the shared device; the footprint of the whole process is only recorded, because
 * the fallback image and the document grow with the length of the page.
 */
- (void)testStripMemory {
  Peak shortPeak = [self awaitScrollPeakWithSpec:[self scrollSpec]
                                    designHeight:ScrollHeight
                                            step:ScrollStep];
  Peak longPeak = [self awaitScrollPeakWithSpec:[self longSpec]
                                   designHeight:LongHeight
                                           step:LongStep];
  NSLog(@"strip_memory: 3 screens %llu bytes in %ld windows, footprint %llu; 10 screens %llu bytes "
        @"in %ld windows, footprint %llu",
        shortPeak.surfaceBytes, (long)shortPeak.windowCount, shortPeak.footprintBytes,
        longPeak.surfaceBytes, (long)longPeak.windowCount, longPeak.footprintBytes);
  XCTAssertTrue(shortPeak.surfaceBytes > 0, @"The three-screen page has no render surface.");
  XCTAssertTrue(longPeak.surfaceBytes > 0, @"The ten-screen page has no render surface.");
  XCTAssertTrue(shortPeak.windowCount > 0, @"The three-screen page holds no window.");
  [self assertPeak:longPeak.surfaceBytes
      withinOfPeak:shortPeak.surfaceBytes
           message:@"The render surfaces of the ten-screen page cost %llu bytes and the "
                   @"three-screen page %llu."];
  [self assertPeak:longPeak.windowCount
      withinOfPeak:shortPeak.windowCount
           message:@"The ten-screen page holds %ld windows and the three-screen page %ld."];
}

/**
 * Checks that the two costs differ by less than the tolerance the memory case allows.
 */
- (void)assertPeak:(double)actual withinOfPeak:(double)expected message:(NSString*)message {
  double difference = fabs(actual - expected) / expected;
  XCTAssertTrue(difference < MemoryTolerance, @"%@ The difference is %f.", message, difference);
}

/**
 * Scrolls a page of the given design height to its end and returns the highest cost the render
 * surfaces of the view reached on the way.
 */
- (Peak)awaitScrollPeakWithSpec:(PAGXSpec*)spec designHeight:(int)designHeight step:(int)step {
  NSInteger windowsBefore = [PAGXRenderTarget attachedWindowCount];
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ScrollWidth, ScrollViewHeight)];
  view.contentScaleFactor = 1;
  view.spec = spec;
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  Peak peak = {0, 0, 0};
  CGFloat maxOffset = designHeight - ScrollViewHeight;
  for (CGFloat offset = 0; offset <= maxOffset; offset += step) {
    view.scrollView.contentOffset = CGPointMake(0, offset);
    [self awaitStripsSettledInView:view];
    Peak sample = [self samplePeakInView:view windowsBefore:windowsBefore];
    if (sample.surfaceBytes > peak.surfaceBytes) {
      peak.surfaceBytes = sample.surfaceBytes;
    }
    if (sample.windowCount > peak.windowCount) {
      peak.windowCount = sample.windowCount;
    }
    if (sample.footprintBytes > peak.footprintBytes) {
      peak.footprintBytes = sample.footprintBytes;
    }
  }
  [view removeFromSuperview];
  return peak;
}

/**
 * Runs the run loop until every strip that is assigned to a window has been drawn at it, so the
 * sample taken afterwards sees the surfaces the scroll position really costs.
 */
- (void)awaitStripsSettledInView:(PAGXView*)view {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  while ([deadline timeIntervalSinceNow] > 0) {
    BOOL settled = YES;
    for (PAGXStripInfo* info in [view testStrips]) {
      if (info.index >= 0 && !info.ready && !info.released) {
        settled = NO;
        break;
      }
    }
    if (settled) {
      return;
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
}

/**
 * Returns what the mounted render surfaces of the view cost right now: the pixel bytes they store,
 * the number of windows this view holds on the shared device and the footprint of the whole
 * process.
 */
- (Peak)samplePeakInView:(PAGXView*)view windowsBefore:(NSInteger)windowsBefore {
  Peak peak = {0, 0, 0};
  CGFloat scale = view.contentScaleFactor;
  for (NSValue* value in [view testSurfaceSizes]) {
    CGSize size = value.CGSizeValue;
    peak.surfaceBytes += static_cast<uint64_t>(size.width * scale) *
                         static_cast<uint64_t>(size.height * scale) * BytesPerPixel;
  }
  peak.windowCount = [PAGXRenderTarget attachedWindowCount] - windowsBefore;
  peak.footprintBytes = CurrentFootprint();
  return peak;
}

- (void)assertNoSurfaceTallerThan:(CGFloat)limit inView:(PAGXView*)view {
  NSArray<NSValue*>* sizes = [view testSurfaceSizes];
  XCTAssertTrue(sizes.count > 0, @"The view has no render surface.");
  for (NSValue* value in sizes) {
    CGSize size = value.CGSizeValue;
    XCTAssertTrue(size.height <= limit, @"A render surface is %.0f points tall, the limit is %.0f.",
                  size.height, limit);
  }
}

/**
 * Checks that a strip shows the bands of the window it stands for: every band of the sample has
 * its own color, so a strip that shows another window or no content at all is recognizable.
 */
- (void)assertTallStrip:(NSInteger)index
    showsItsWindowInView:(PAGXView*)view
             stripHeight:(int)stripHeight {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  NSString* last = @"no content";
  while ([deadline timeIntervalSinceNow] > 0) {
    NSData* strip = [self awaitStrip:index inView:view];
    if (strip != nil) {
      int height = static_cast<int>(strip.length / 4 / static_cast<NSUInteger>(TallWidth));
      const uint8_t* pixels = static_cast<const uint8_t*>(strip.bytes);
      BOOL matches = YES;
      for (int y = 0; y < height; y += TallBandHeight / 2) {
        int contentY = static_cast<int>(index) * stripHeight + y;
        if (contentY >= TallHeight) {
          break;
        }
        auto pixel = pixels + (static_cast<size_t>(y) * TallWidth + TallBandSampleX) * 4;
        int actual = (pixel[0] << 16) | (pixel[1] << 8) | pixel[2];
        int expected = TallBandColors[(contentY / TallBandHeight) % TallBandColorCount];
        if (actual != expected) {
          last = [NSString stringWithFormat:@"row %d of strip %ld is %06x, expected %06x", y,
                                            (long)index, actual, expected];
          matches = NO;
          break;
        }
      }
      if (matches) {
        return;
      }
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  XCTFail(@"Strip %ld never showed its own window: %@", (long)index, last);
}

/**
 * Measures the distance between the marker drawn by the scene and the slot view placed above it,
 * which is the offset between the rendered content and the native view.
 */
- (void)assertTallMarkerSlotDistance:(NSData*)strip
                               index:(NSInteger)index
                         stripHeight:(int)stripHeight
                             slotView:(UIView*)slotView {
  if (strip == nil) {
    return;
  }
  const uint8_t* pixels = static_cast<const uint8_t*>(strip.bytes);
  int height = static_cast<int>(strip.length / 4 / static_cast<NSUInteger>(TallWidth));
  int markerRow = -1;
  for (int y = 0; y < height; y++) {
    auto pixel = pixels + (static_cast<size_t>(y) * TallWidth + TallMarkerSampleX) * 4;
    if (pixel[0] == 0 && pixel[1] == 255 && pixel[2] == 0) {
      markerRow = y;
      break;
    }
  }
  if (markerRow < 0) {
    return;
  }
  int markerTop = static_cast<int>(index) * stripHeight + markerRow;
  XCTAssertEqualWithAccuracy(slotView.frame.origin.y - markerTop, TallMarkerHeight, 1.0,
                             @"The slot view and the rendered content moved apart.");
}

- (PAGXSpec*)tallSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"tall.png"
                                             rect:CGRectMake(0, 0, TallWidth, TallHeight)];
  PAGXHotspotRect* top = [[PAGXHotspotRect alloc] initWithId:@"hs_top"
                                                        rect:CGRectMake(20, TallTopHotspotTop, 335,
                                                                        TallHotspotHeight)
                                                       label:nil];
  PAGXHotspotRect* middle = [[PAGXHotspotRect alloc] initWithId:@"hs_mid"
                                                           rect:CGRectMake(20, TallMidHotspotTop,
                                                                           335, TallHotspotHeight)
                                                          label:nil];
  PAGXHotspotRect* bottom = [[PAGXHotspotRect alloc] initWithId:@"hs_bottom"
                                                          rect:CGRectMake(20, TallBottomHotspotTop,
                                                                          335, TallHotspotHeight)
                                                         label:nil];
  PAGXSlotRect* slot = [[PAGXSlotRect alloc] initWithId:TallSlotId
                                                  name:TallSlotName
                                                  rect:CGRectMake(TallSlotX, TallSlotY,
                                                                  TallSlotWidth, TallSlotHeight)];
  return [[PAGXSpec alloc] initWithAsset:@"tall.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(TallWidth, TallHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[ top, middle, bottom ]
                                   slots:@[ slot ]
                             themeFields:@{}
  ];
}

/**
 * Lays the host out again until the view reaches the given height. The view asks for a new
 * intrinsic size once it has been laid out at the new width, which takes one more layout pass.
 */
- (CGFloat)awaitHeight:(CGFloat)expected ofView:(PAGXView*)view {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  CGFloat height = view.bounds.size.height;
  while ([deadline timeIntervalSinceNow] > 0) {
    [self.hostView setNeedsLayout];
    [self.hostView layoutIfNeeded];
    height = view.bounds.size.height;
    if (fabs(height - expected) <= 1.0) {
      return height;
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  return height;
}

- (CGFloat)designTopInView:(PAGXView*)view {
  CGFloat width = view.bounds.size.width;
  if (view.scrollView == nil || width <= 0) {
    return 0;
  }
  return view.scrollView.contentOffset.y * ScrollWidth / width;
}

- (CGFloat)awaitDesignTop:(CGFloat)expected inView:(PAGXView*)view {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  CGFloat current = 0;
  while ([deadline timeIntervalSinceNow] > 0) {
    current = [self designTopInView:view];
    if (fabs(current - expected) <= 1.0) {
      return current;
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  return current;
}

- (void)assertStripsCoveredWhilePendingInView:(PAGXView*)view {
  for (PAGXStripInfo* info in [view testStrips]) {
    if (info.index < 0 || info.ready) {
      continue;
    }
    XCTAssertTrue(info.covered, @"A strip waiting for its redraw is not covered by the fallback.");
  }
}

/**
 * Checks that every strip that is assigned to a window covers a window of the given height,
 * starting at the offset its index stands for.
 */
- (void)assertStripFramesWithHeight:(int)stripHeight
                      contentHeight:(CGFloat)contentHeight
                             inView:(PAGXView*)view {
  for (PAGXStripInfo* info in [view testStrips]) {
    if (info.index < 0) {
      continue;
    }
    int top = static_cast<int>(info.index) * stripHeight;
    int expected = static_cast<int>(contentHeight) - top;
    if (expected > stripHeight) {
      expected = stripHeight;
    }
    if (expected < 1) {
      expected = 1;
    }
    XCTAssertEqualWithAccuracy(info.frame.origin.x, 0, 0.5, @"Unexpected strip left.");
    XCTAssertEqualWithAccuracy(info.frame.origin.y, top, 0.5, @"Unexpected strip top.");
    XCTAssertEqualWithAccuracy(info.frame.size.height, expected, 0.5, @"Unexpected strip height.");
  }
}

/**
 * Waits until the strip shows the expected color at the given point of its own window.
 */
- (NSData*)awaitStrip:(NSInteger)index
                point:(CGPoint)point
                color:(int)color
                width:(int)width
               inView:(PAGXView*)view {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  NSData* last = nil;
  while ([deadline timeIntervalSinceNow] > 0) {
    last = [self awaitStrip:index inView:view];
    if (last != nil) {
      int height = static_cast<int>(last.length / 4 / static_cast<NSUInteger>(width));
      int x = static_cast<int>(point.x);
      int y = static_cast<int>(point.y);
      if (x < width && y < height) {
        const uint8_t* pixels = static_cast<const uint8_t*>(last.bytes);
        const uint8_t* pixel = pixels + (static_cast<size_t>(y) * width + x) * 4;
        int actual = (pixel[0] << 16) | (pixel[1] << 8) | pixel[2];
        if (actual == color) {
          return last;
        }
      }
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  return last;
}

- (PAGXSpec*)motionSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"motion.png"
                                             rect:CGRectMake(0, 0, MotionWidth, MotionHeight)];
  PAGXHotspotRect* mover = [[PAGXHotspotRect alloc] initWithId:@"hs_mover"
                                                         rect:CGRectMake(20, 80, 40, 40)
                                                        label:nil];
  // The declared rectangle differs from the asset on purpose, so the tests can check that the
  // scene takes over once it is loaded.
  PAGXSlotRect* slot = [[PAGXSlotRect alloc] initWithId:MotionSlotId
                                                  name:MotionSlotName
                                                  rect:CGRectMake(0, 0, 10, 10)];
  return [[PAGXSpec alloc] initWithAsset:@"motion.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(MotionWidth, MotionHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[ mover ]
                                   slots:@[ slot ]
                             themeFields:@{}
  ];
}

- (PAGXSpec*)statesSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"states.png"
                                             rect:CGRectMake(0, 0, MotionWidth, MotionHeight)];
  return [[PAGXSpec alloc] initWithAsset:@"states.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(MotionWidth, MotionHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[]
                                   slots:@[]
                             themeFields:@{}
  ];
}

- (PAGXSpec*)onceSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"once.png"
                                             rect:CGRectMake(0, 0, MotionWidth, MotionHeight)];
  return [[PAGXSpec alloc] initWithAsset:@"once.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(MotionWidth, MotionHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[]
                                   slots:@[]
                             themeFields:@{}
  ];
}

- (PAGXSpec*)pingPongSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"pingpong.png"
                                             rect:CGRectMake(0, 0, MotionWidth, MotionHeight)];
  return [[PAGXSpec alloc] initWithAsset:@"pingpong.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(MotionWidth, MotionHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[]
                                   slots:@[]
                             themeFields:@{}
  ];
}

- (PAGXSpec*)labelsSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"labels.png"
                                             rect:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  PAGXHotspotRect* claim = [[PAGXHotspotRect alloc] initWithId:@"hs_claimCoupon"
                                                         rect:CGRectMake(20, 40, 120, 48)
                                                        label:@"{couponTitle} claim"];
  PAGXHotspotRect* detail = [[PAGXHotspotRect alloc] initWithId:@"hs_openDetail"
                                                          rect:CGRectMake(200, 40, 120, 48)
                                                         label:@"Details"];
  PAGXHotspotRect* category = [[PAGXHotspotRect alloc] initWithId:@"hs_openCategory_waimai"
                                                            rect:CGRectMake(20, 140, 120, 40)
                                                           label:nil];
  PAGXHotspotRect* literal = [[PAGXHotspotRect alloc] initWithId:@"hs_literalBraces"
                                                           rect:CGRectMake(200, 140, 120, 40)
                                                          label:@"{{couponTitle}}"];
  return [[PAGXSpec alloc] initWithAsset:@"labels.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(RolesWidth, RolesHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[ claim, detail, category, literal ]
                                   slots:@[]
                             themeFields:@{}
  ];
}

- (PAGXSpec*)degradedSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"hotspots.png"
                                             rect:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  // The declared rectangles differ from the ones in the asset on purpose, so the test can check
  // that a degraded view hits the rectangles of the spec instead of the scene.
  PAGXHotspotRect* claim = [[PAGXHotspotRect alloc] initWithId:@"hs_claimCoupon"
                                                         rect:CGRectMake(20, 140, 60, 40)
                                                        label:@"Claim"];
  PAGXHotspotRect* detail = [[PAGXHotspotRect alloc] initWithId:@"hs_openDetail"
                                                          rect:CGRectMake(200, 140, 120, 40)
                                                         label:nil];
  return [[PAGXSpec alloc] initWithAsset:@"hotspots.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(RolesWidth, RolesHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet setWithObjects:@"viewModel", @"futureFeature", nil]
                                hotspots:@[ claim, detail ]
                                   slots:@[]
                             themeFields:@{}
  ];
}

- (PAGXSpec*)missingAssetSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"hotspots.png"
                                             rect:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  PAGXHotspotRect* claim = [[PAGXHotspotRect alloc] initWithId:@"hs_claimCoupon"
                                                         rect:CGRectMake(20, 140, 60, 40)
                                                        label:@"Claim"];
  PAGXHotspotRect* detail = [[PAGXHotspotRect alloc] initWithId:@"hs_openDetail"
                                                          rect:CGRectMake(200, 140, 120, 40)
                                                         label:nil];
  return [[PAGXSpec alloc] initWithAsset:@"missing.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(RolesWidth, RolesHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[ claim, detail ]
                                   slots:@[]
                             themeFields:@{}
  ];
}

- (PAGXSpec*)declaredRectSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"hotspots.png"
                                             rect:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  // The declared rectangles differ from the ones in the asset on purpose, so the test can check
  // that a degraded view hits the rectangles of the spec instead of the scene.
  PAGXHotspotRect* claim = [[PAGXHotspotRect alloc] initWithId:@"hs_claimCoupon"
                                                         rect:CGRectMake(20, 140, 60, 40)
                                                        label:@"Claim"];
  PAGXHotspotRect* detail = [[PAGXHotspotRect alloc] initWithId:@"hs_openDetail"
                                                          rect:CGRectMake(200, 140, 120, 40)
                                                         label:nil];
  return [[PAGXSpec alloc] initWithAsset:@"hotspots.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(RolesWidth, RolesHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[ claim, detail ]
                                   slots:@[]
                             themeFields:@{}
  ];
}

- (PAGXSpec*)mismatchedFallbackSpec {
  // The fallback image is the one of another island on purpose, so a snapshot that still renders
  // the scene cannot pass for the fallback image.
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"basic.png"
                                             rect:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  return [[PAGXSpec alloc] initWithAsset:@"hotspots.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(RolesWidth, RolesHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[]
                                   slots:@[]
                             themeFields:@{}
  ];
}

- (NSArray<id>*)awaitHotspotIds:(NSArray<NSString*>*)expected inView:(PAGXView*)view {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  NSArray<id>* elements = @[];
  while ([deadline timeIntervalSinceNow] > 0) {
    elements = [view testHotspotElements];
    NSMutableArray<NSString*>* ids = [NSMutableArray array];
    for (id element in elements) {
      [ids addObject:[element accessibilityIdentifier]];
    }
    if ([ids isEqualToArray:expected]) {
      return elements;
    }
    [NSThread sleepForTimeInterval:0.05];
  }
  return elements;
}

- (NSDictionary<NSString*, NSString*>*)awaitHotspotLabels:(NSDictionary<NSString*, NSString*>*)expected
                                                   inView:(PAGXView*)view {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  NSDictionary<NSString*, NSString*>* labels = @{};
  while ([deadline timeIntervalSinceNow] > 0) {
    NSMutableDictionary<NSString*, NSString*>* current = [NSMutableDictionary dictionary];
    for (id element in [view testHotspotElements]) {
      NSString* label = [element accessibilityLabel];
      current[[element accessibilityIdentifier]] = label != nil ? label : @"";
    }
    labels = [current copy];
    if ([labels isEqualToDictionary:expected]) {
      return labels;
    }
    [NSThread sleepForTimeInterval:0.05];
  }
  return labels;
}

- (void)assertElement:(id)element frame:(CGRect)expected {
  CGRect frame = [element accessibilityFrameInContainerSpace];
  XCTAssertEqualWithAccuracy(frame.origin.x, expected.origin.x, 1.0);
  XCTAssertEqualWithAccuracy(frame.origin.y, expected.origin.y, 1.0);
  XCTAssertEqualWithAccuracy(frame.size.width, expected.size.width, 1.0);
  XCTAssertEqualWithAccuracy(frame.size.height, expected.size.height, 1.0);
}

- (id)awaitHotspotElement:(NSString*)hotspotId
                    frame:(CGRect)expected
                   inView:(PAGXView*)view {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  id last = nil;
  while ([deadline timeIntervalSinceNow] > 0) {
    last = nil;
    for (id element in [view testHotspotElements]) {
      if ([[element accessibilityIdentifier] isEqualToString:hotspotId]) {
        last = element;
        break;
      }
    }
    if (last != nil) {
      CGRect frame = [last accessibilityFrameInContainerSpace];
      if (fabs(frame.origin.x - expected.origin.x) <= 1 &&
          fabs(frame.origin.y - expected.origin.y) <= 1 &&
          fabs(frame.size.width - expected.size.width) <= 1 &&
          fabs(frame.size.height - expected.size.height) <= 1) {
        break;
      }
    }
    [NSThread sleepForTimeInterval:0.05];
  }
  return last;
}

- (PAGXSpec*)hotspotsSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"hotspots.png"
                                             rect:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  PAGXHotspotRect* claim = [[PAGXHotspotRect alloc] initWithId:@"hs_claimCoupon"
                                                         rect:CGRectMake(20, 40, 120, 48)
                                                        label:nil];
  PAGXHotspotRect* detail = [[PAGXHotspotRect alloc] initWithId:@"hs_openDetail"
                                                          rect:CGRectMake(200, 40, 120, 48)
                                                         label:nil];
  PAGXHotspotRect* left = [[PAGXHotspotRect alloc] initWithId:@"hs_left"
                                                        rect:CGRectMake(20, 140, 60, 40)
                                                       label:nil];
  PAGXHotspotRect* right = [[PAGXHotspotRect alloc] initWithId:@"hs_right"
                                                         rect:CGRectMake(80, 140, 60, 40)
                                                        label:nil];
  return [[PAGXSpec alloc] initWithAsset:@"hotspots.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(RolesWidth, RolesHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[ claim, detail, left, right ]
                                   slots:@[]
                             themeFields:@{}
  ];
}

- (PAGXSpec*)slotsSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"slots.png"
                                             rect:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  PAGXHotspotRect* card = [[PAGXHotspotRect alloc] initWithId:@"hs_card"
                                                        rect:CGRectMake(20, 20, 335, 120)
                                                       label:nil];
  // The declared rectangle differs from the asset on purpose, so the tests can check that the
  // scene takes over once it is loaded.
  PAGXSlotRect* slot = [[PAGXSlotRect alloc] initWithId:SlotId
                                                  name:SlotName
                                                  rect:CGRectMake(0, 0, 10, 10)];
  return [[PAGXSpec alloc] initWithAsset:@"slots.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(RolesWidth, RolesHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[ card ]
                                   slots:@[ slot ]
                             themeFields:@{}
  ];
}

- (CGRect)awaitSlotFrame:(UIView*)slotView inView:(PAGXView*)view expected:(CGRect)expected {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  CGRect frame = slotView.frame;
  while ([deadline timeIntervalSinceNow] > 0) {
    [view setNeedsLayout];
    [view layoutIfNeeded];
    frame = slotView.frame;
    if (fabs(frame.origin.x - expected.origin.x) <= 1.0 &&
        fabs(frame.origin.y - expected.origin.y) <= 1.0 &&
        fabs(frame.size.width - expected.size.width) <= 1.0 &&
        fabs(frame.size.height - expected.size.height) <= 1.0) {
      break;
    }
    [NSThread sleepForTimeInterval:0.05];
  }
  return frame;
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

- (PAGXSpec*)themeSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"theme.png"
                                             rect:CGRectMake(0, 0, ThemeWidth, ThemeHeight)];
  return [[PAGXSpec alloc] initWithAsset:@"theme.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(ThemeWidth, ThemeHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[]
                                   slots:@[]
                             themeFields:@{
                               ThemeBrandField : ThemeBrandToken,
                               ThemeAccentField : ThemeAccentToken
                             }
  ];
}

- (PAGXSpec*)tabletSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"tablet.png"
                                             rect:CGRectMake(0, 0, TabletWidth, TabletHeight)];
  return [[PAGXSpec alloc] initWithAsset:@"tablet.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(TabletWidth, TabletHeight)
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

- (void)awaitPlaybackEndCount:(NSArray<NSNumber*>*)ended expected:(NSUInteger)expected {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:PlaybackTimeout];
  while ([deadline timeIntervalSinceNow] > 0) {
    if (ended.count >= expected) {
      return;
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  XCTFail(@"The playback end was reported %lu times, expected %lu.",
           static_cast<unsigned long>(ended.count), static_cast<unsigned long>(expected));
}

- (NSData*)awaitMovedSquare:(PAGXView*)view {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  NSData* result = nil;
  while ([deadline timeIntervalSinceNow] > 0) {
    result = [self rgbaFromDrawable:[view testLastDrawable]];
    if (result.length >= 4) {
      const uint8_t* pixels = static_cast<const uint8_t*>(result.bytes);
      auto index = (static_cast<size_t>(MoverRowY) * MotionWidth + MoverStartX + 1) * 4;
      if (pixels[index] != 255 || pixels[index + 1] != 59 || pixels[index + 2] != 48) {
        return result;
      }
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  return result;
}

// Waits until the window shows the expected color at the given point, so a value change that only
// reaches the render queue on the next frame is not read as a stale frame.
- (NSData*)awaitPixelInView:(PAGXView*)view
                          x:(int)x
                          y:(int)y
                        red:(int)red
                      green:(int)green
                       blue:(int)blue
                      width:(int)width {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  NSData* result = nil;
  while ([deadline timeIntervalSinceNow] > 0) {
    result = [self rgbaFromDrawable:[view testLastDrawable]];
    if (result.length >= 4) {
      const uint8_t* pixels = static_cast<const uint8_t*>(result.bytes);
      auto index = (static_cast<size_t>(y) * width + x) * 4;
      if (abs(static_cast<int>(pixels[index]) - red) <= 2 &&
          abs(static_cast<int>(pixels[index + 1]) - green) <= 2 &&
          abs(static_cast<int>(pixels[index + 2]) - blue) <= 2) {
        return result;
      }
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  return result;
}

- (void)assertPixels:(NSData*)expected closeTo:(NSData*)actual {
  [self assertPixels:expected closeTo:actual within:0.002];
}

- (NSUInteger)assertPixels:(NSData*)expected closeTo:(NSData*)actual within:(double)ratio {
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
  XCTAssertTrue(differing <= count * ratio,
                @"The images differ in %lu of %lu pixels, first at index %lu.", (unsigned long)differing,
                (unsigned long)count, (unsigned long)firstIndex);
  return differing;
}

- (void)assertPixels:(NSData*)expected
      closeToOutside:(NSData*)actual
                 rect:(CGRect)rect
                width:(int)width {
  XCTAssertEqual(expected.length, actual.length);
  const uint8_t* first = static_cast<const uint8_t*>(expected.bytes);
  const uint8_t* second = static_cast<const uint8_t*>(actual.bytes);
  int height = static_cast<int>(expected.length / 4 / static_cast<NSUInteger>(width));
  NSUInteger differing = 0;
  int firstX = -1;
  int firstY = -1;
  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++) {
      if (CGRectContainsPoint(rect, CGPointMake(x, y))) {
        continue;
      }
      auto index = (static_cast<size_t>(y) * width + x) * 4;
      if (MaxChannelDiff(first + index, second + index) > 40) {
        if (differing == 0) {
          firstX = x;
          firstY = y;
        }
        differing++;
      }
    }
  }
  XCTAssertEqual(0, differing, @"The images differ outside the slot in %lu pixels, first at (%d, %d).",
                 (unsigned long)differing, firstX, firstY);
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

- (void)assertPixelInData:(NSData*)data
                       x:(int)x
                       y:(int)y
                     red:(int)red
                   green:(int)green
                    blue:(int)blue
                   width:(int)width {
  XCTAssertNotNil(data);
  const uint8_t* pixels = static_cast<const uint8_t*>(data.bytes);
  const uint8_t* pixel = pixels + (static_cast<size_t>(y) * width + x) * 4;
  XCTAssertEqualWithAccuracy(pixel[0], red, 2, @"Unexpected red at (%d, %d).", x, y);
  XCTAssertEqualWithAccuracy(pixel[1], green, 2, @"Unexpected green at (%d, %d).", x, y);
  XCTAssertEqualWithAccuracy(pixel[2], blue, 2, @"Unexpected blue at (%d, %d).", x, y);
}

- (PAGXSpec*)longSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"long.png"
                                             rect:CGRectMake(0, 0, LongWidth, LongHeight)];
  PAGXHotspotRect* top = [[PAGXHotspotRect alloc] initWithId:@"hs_top"
                                                        rect:CGRectMake(20, LongTopHotspotTop, 335,
                                                                        LongHotspotHeight)
                                                       label:nil];
  PAGXHotspotRect* middle = [[PAGXHotspotRect alloc] initWithId:@"hs_mid"
                                                           rect:CGRectMake(20, LongMidHotspotTop,
                                                                           335, LongHotspotHeight)
                                                          label:nil];
  PAGXHotspotRect* bottom = [[PAGXHotspotRect alloc] initWithId:@"hs_bottom"
                                                          rect:CGRectMake(20, LongBottomHotspotTop,
                                                                          335, LongHotspotHeight)
                                                         label:nil];
  PAGXSlotRect* slot = [[PAGXSlotRect alloc] initWithId:LongSlotId
                                                  name:LongSlotName
                                                  rect:CGRectMake(LongSlotX, LongSlotY,
                                                                  LongSlotWidth, LongSlotHeight)];
  return [[PAGXSpec alloc] initWithAsset:@"long.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(LongWidth, LongHeight)
                                  scroll:PAGXScrollVertical
                                requires:[NSSet set]
                                hotspots:@[ top, middle, bottom ]
                                   slots:@[ slot ]
                             themeFields:@{}
  ];
}

- (PAGXSpec*)scrollSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"scroll.png"
                                             rect:CGRectMake(0, 0, ScrollWidth, ScrollHeight)];
  PAGXHotspotRect* top = [[PAGXHotspotRect alloc] initWithId:@"hs_top"
                                                        rect:CGRectMake(20, ScrollTopHotspotTop, 335,
                                                                        ScrollHotspotHeight)
                                                       label:nil];
  PAGXHotspotRect* middle = [[PAGXHotspotRect alloc] initWithId:@"hs_mid"
                                                           rect:CGRectMake(20, 700, 335,
                                                                           ScrollHotspotHeight)
                                                          label:nil];
  PAGXHotspotRect* bottom = [[PAGXHotspotRect alloc] initWithId:@"hs_bottom"
                                                          rect:CGRectMake(20, ScrollBottomHotspotTop,
                                                                          335, ScrollHotspotHeight)
                                                         label:nil];
  PAGXSlotRect* slot = [[PAGXSlotRect alloc] initWithId:ScrollSlotId
                                                  name:ScrollSlotName
                                                  rect:CGRectMake(ScrollSlotX, ScrollSlotY,
                                                                  ScrollSlotWidth, ScrollSlotHeight)];
  return [[PAGXSpec alloc] initWithAsset:@"scroll.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(ScrollWidth, ScrollHeight)
                                  scroll:PAGXScrollVertical
                                requires:[NSSet set]
                                hotspots:@[ top, middle, bottom ]
                                   slots:@[ slot ]
                             themeFields:@{}
  ];
}

- (NSArray<NSNumber*>*)liveStripIndexesInView:(PAGXView*)view {
  NSMutableArray<NSNumber*>* indexes = [NSMutableArray array];
  for (PAGXStripInfo* info in [view testStrips]) {
    if (info.index >= 0) {
      [indexes addObject:@(info.index)];
    }
  }
  [indexes sortUsingSelector:@selector(compare:)];
  return indexes;
}

- (NSArray<NSNumber*>*)awaitStripIndexes:(NSArray<NSNumber*>*)expected inView:(PAGXView*)view {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  NSArray<NSNumber*>* indexes = @[];
  while ([deadline timeIntervalSinceNow] > 0) {
    indexes = [self liveStripIndexesInView:view];
    if ([indexes isEqualToArray:expected]) {
      return indexes;
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  return indexes;
}

- (NSData*)awaitStrip:(NSInteger)index inView:(PAGXView*)view {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  NSData* result = nil;
  while ([deadline timeIntervalSinceNow] > 0) {
    for (PAGXStripInfo* info in [view testStrips]) {
      if (info.index != index || !info.ready) {
        continue;
      }
      result = [self rgbaFromDrawable:info.drawable];
      if (result.length >= 4 && [self visibleCountInData:result] > 4) {
        return result;
      }
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  return result;
}

- (NSUInteger)visibleCountInData:(NSData*)data {
  const uint8_t* pixels = static_cast<const uint8_t*>(data.bytes);
  NSUInteger count = 0;
  NSUInteger total = data.length / 4;
  for (NSUInteger i = 0; i < total; i++) {
    if (pixels[i * 4 + 3] != 0) {
      count++;
    }
  }
  return count;
}

/**
 * Compares a strip with the window of the full render it covers. The slot view is drawn into the
 * full render but not into the strip, so the slot rectangle is left out. The backdrop blur of the
 * sample is sampled on a grid that depends on the window, so a pixel may differ by one step of a
 * channel, including the rows next to a strip boundary.
 */
- (void)assertStrip:(NSData*)strip
   matchesReference:(NSData*)reference
              index:(NSInteger)index
              scale:(int)scale {
  XCTAssertNotNil(strip);
  int width = ScrollWidth * scale;
  int windowHeight = ScrollViewHeight * scale;
  int top = static_cast<int>(index) * windowHeight;
  int height = static_cast<int>(strip.length / 4 / static_cast<NSUInteger>(width));
  const uint8_t* first = static_cast<const uint8_t*>(reference.bytes);
  const uint8_t* second = static_cast<const uint8_t*>(strip.bytes);
  NSUInteger differing = 0;
  int maxDiff = 0;
  int firstX = -1;
  int firstY = -1;
  for (int y = 0; y < height; y++) {
    int contentY = top + y;
    for (int x = 0; x < width; x++) {
      if (contentY >= ScrollSlotY * scale && contentY < (ScrollSlotY + ScrollSlotHeight) * scale &&
          x >= ScrollSlotX * scale && x < (ScrollSlotX + ScrollSlotWidth) * scale) {
        continue;
      }
      auto stripIndex = (static_cast<size_t>(y) * width + x) * 4;
      auto referenceIndex = (static_cast<size_t>(contentY) * width + x) * 4;
      int diff = MaxChannelDiff(first + referenceIndex, second + stripIndex);
      if (diff > 1) {
        if (differing == 0) {
          firstX = x;
          firstY = contentY;
        }
        differing++;
        maxDiff = MAX(maxDiff, diff);
      }
    }
  }
  XCTAssertEqual(0, differing,
                 @"Strip %ld differs from the full render in %lu pixels, at most by %d, first at "
                 @"(%d, %d).",
                 (long)index, (unsigned long)differing, maxDiff, firstX, firstY);
}

/**
 * Waits until the strip has been drawn at its window and the presented frame shows it. Reading the
 * drawable right after the draw can still return the previous frame.
 */
- (NSData*)awaitStripMatchingReference:(NSData*)reference index:(NSInteger)index inView:(PAGXView*)view {
  int scale = static_cast<int>(view.contentScaleFactor + 0.5);
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  NSData* last = nil;
  while ([deadline timeIntervalSinceNow] > 0) {
    last = [self awaitStrip:index inView:view];
    if (last != nil && [self strip:last matchesReference:reference index:index scale:scale]) {
      return last;
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  [self assertStrip:last matchesReference:reference index:index scale:scale];
  return last;
}

- (BOOL)strip:(NSData*)strip
    matchesReference:(NSData*)reference
               index:(NSInteger)index
               scale:(int)scale {
  if (strip == nil || reference == nil) {
    return NO;
  }
  int width = ScrollWidth * scale;
  int windowHeight = ScrollViewHeight * scale;
  int top = static_cast<int>(index) * windowHeight;
  int height = static_cast<int>(strip.length / 4 / static_cast<NSUInteger>(width));
  const uint8_t* first = static_cast<const uint8_t*>(reference.bytes);
  const uint8_t* second = static_cast<const uint8_t*>(strip.bytes);
  for (int y = 0; y < height; y++) {
    int contentY = top + y;
    for (int x = 0; x < width; x++) {
      if (contentY >= ScrollSlotY * scale && contentY < (ScrollSlotY + ScrollSlotHeight) * scale &&
          x >= ScrollSlotX * scale && x < (ScrollSlotX + ScrollSlotWidth) * scale) {
        continue;
      }
      auto stripIndex = (static_cast<size_t>(y) * width + x) * 4;
      auto referenceIndex = (static_cast<size_t>(contentY) * width + x) * 4;
      if (MaxChannelDiff(first + referenceIndex, second + stripIndex) > 1) {
        return NO;
      }
    }
  }
  return YES;
}

/**
 * Measures the distance between the marker drawn by the scene and the slot view placed above it,
 * which is the offset between the rendered content and the native view.
 */
- (void)assertMarkerSlotDistance:(NSData*)strip
                           index:(NSInteger)index
                        slotView:(UIView*)slotView
                           scale:(int)scale {
  if (strip == nil) {
    return;
  }
  int width = ScrollWidth * scale;
  const uint8_t* pixels = static_cast<const uint8_t*>(strip.bytes);
  int height = static_cast<int>(strip.length / 4 / static_cast<NSUInteger>(width));
  int markerRow = -1;
  for (int y = 0; y < height; y++) {
    auto pixel = pixels + (static_cast<size_t>(y) * width + 10 * scale) * 4;
    if (pixel[0] == 0 && pixel[1] == 255 && pixel[2] == 0) {
      markerRow = y;
      break;
    }
  }
  if (markerRow < 0) {
    return;
  }
  CGFloat markerTop =
      static_cast<CGFloat>(index) * ScrollViewHeight + static_cast<CGFloat>(markerRow) / scale;
  XCTAssertEqualWithAccuracy(slotView.frame.origin.y - markerTop, ScrollMarkerHeight, 1.0,
                             @"The slot view and the rendered content moved apart.");
}

/**
 * Taps the given point until the hotspot reports it. A hit test is a blocking query with a short
 * timeout, so it can miss while the render queue is drawing the strips that were just recycled.
 */
- (void)awaitTap:(PAGXView*)view
           point:(CGPoint)point
          tapped:(NSMutableArray<NSString*>*)tapped
        expected:(NSString*)expected {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  while ([deadline timeIntervalSinceNow] > 0) {
    [tapped removeAllObjects];
    BOOL began = [view testTouchBeganAtPoint:point timestamp:0];
    [view testTouchEndedAtPoint:point timestamp:0.03];
    if (began && [tapped containsObject:expected]) {
      return;
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
  }
  XCTFail(@"The tap at %@ never reached %@.", NSStringFromCGPoint(point), expected);
}

/**
 * Covers a list that reuses its cells: a hundred items, each holding two islands and a text field,
 * are scrolled quickly, and every step is checked while they move. A cell that slides in shows at
 * most its fallback image and never an empty surface, the values of the item it now stands for are
 * shown once it has settled, and the cells that were reused kept their render surfaces.
 */
- (void)testListReuseFling {
  PAGXListHost* list = [[PAGXListHost alloc] initWithFrame:CGRectMake(0, 0, 375, 400)];
  [self.hostView addSubview:list.collectionView];
  [self awaitListSettled:list];

  NSInteger windowsBefore = [PAGXRenderTarget attachedWindowCount];
  NSInteger peakWindows = 0;
  CGFloat maxOffset = ListItemCount * ListItemHeight - list.collectionView.bounds.size.height;
  for (int step = 0; step < ListFlingSteps; step++) {
    CGFloat offset = MIN(maxOffset, (step + 1) * ListFlingStep);
    list.collectionView.contentOffset = CGPointMake(0, offset);
    [list.collectionView setNeedsLayout];
    [list.collectionView layoutIfNeeded];
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    peakWindows = MAX(peakWindows, [PAGXRenderTarget attachedWindowCount] - windowsBefore);
    for (PAGXListCell* cell in list.collectionView.visibleCells) {
      XCTAssertTrue([self cellShowsContent:cell],
                    @"A cell of the list shows neither its fallback image nor a surface.");
    }
  }
  XCTAssertTrue(list.bindCount > 0, @"The list never bound a cell.");
  NSArray<PAGXListCell*>* settled = [self awaitListSettled:list];
  XCTAssertTrue(settled.count > 0, @"The list shows no cell.");
  for (PAGXListCell* cell in settled) {
    NSIndexPath* path = [list.collectionView indexPathForCell:cell];
    [self assertCellShowsItsValues:cell position:path.item];
  }
  // The cells that were reused kept their render surfaces, so the list holds no more windows than
  // the cells it created.
  NSInteger cells = [self createdCellCount:list];
  XCTAssertTrue(peakWindows <= cells * 2,
                @"The list holds %ld windows for %ld cells.", (long)peakWindows, (long)cells);
}

/**
 * Covers the values of a reused cell: the first item and the thirtieth write different values, and
 * after the list has scrolled far enough for the cells to be reused, the cell that stands for the
 * thirtieth shows the values of the thirtieth.
 */
- (void)testListValuesAfterReuse {
  PAGXListHost* list = [[PAGXListHost alloc] initWithFrame:CGRectMake(0, 0, 375, 400)];
  [self.hostView addSubview:list.collectionView];
  NSArray<PAGXListCell*>* first = [self awaitListSettled:list];
  XCTAssertTrue(first.count > 0, @"The list shows no cell.");
  PAGXListCell* firstCell = [self cellAtPosition:0 inList:list];
  XCTAssertNotNil(firstCell, @"The list does not show the first item.");
  [self assertCellShowsItsValues:firstCell position:0];
  XCTAssertNotEqual(StarColorForPosition(0), StarColorForPosition(ListReusePosition),
                    @"The first and the thirtieth item write the same values.");

  NSInteger bindsBefore = list.bindCount;
  list.collectionView.contentOffset = CGPointMake(0, ListReusePosition * ListItemHeight);
  [list.collectionView setNeedsLayout];
  [list.collectionView layoutIfNeeded];
  NSArray<PAGXListCell*>* reused = [self awaitListSettled:list];
  XCTAssertTrue(reused.count > 0, @"The list shows no cell.");
  XCTAssertTrue(list.bindCount > bindsBefore, @"The list never reused a cell.");
  PAGXListCell* cell = [self cellAtPosition:ListReusePosition inList:list];
  XCTAssertNotNil(cell, @"The list never showed item %d.", ListReusePosition);
  [self assertCellShowsItsValues:cell position:ListReusePosition];
}

/**
 * Covers the theme fields of an island: the view takes the color of the token from the theme of
 * the host, follows a switch to the dark mode without any code of the host, keeps a value the host
 * wrote itself and falls back to the color of the asset when the theme has no such token.
 */
- (void)testThemeSwitch {
  PAGXTheme.viewProvider = ^PAGXTheme*(UITraitCollection* traits) {
    return ThemeForTraits(traits);
  };
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ThemeWidth, ThemeHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self themeSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  // The theme of the host supplies both tokens, and the region no theme field drives keeps the
  // color of the asset.
  [self awaitThemeColorsInView:view brand:ThemeLightBrand accent:ThemeLightAccent];
  [self awaitPixelInView:view
                       x:ThemeFixedSampleX
                       y:ThemeSampleY
                     red:0x10
                   green:0x10
                    blue:0x10
                   width:ThemeWidth];

  // A theme that has no color for a token leaves that field at the color of the asset.
  view.theme = [[PAGXTheme alloc]
      initWithColorsARGB:@{ThemeBrandToken : @(ThemeDarkBrand)}];
  [self awaitThemeColorsInView:view brand:ThemeDarkBrand accent:ThemeDefaultAccent];
  view.theme = nil;
  [self awaitThemeColorsInView:view brand:ThemeLightBrand accent:ThemeLightAccent];

  // Switching to the dark mode updates the island without any code of the host.
  self.window.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
  [self awaitThemeColorsInView:view brand:ThemeDarkBrand accent:ThemeDarkAccent];

  // A value the host wrote itself wins over the theme and survives a theme switch.
  XCTAssertTrue([view setColorARGB:ThemeExplicitBrand forField:ThemeBrandField]);
  [self awaitPixelInView:view
                       x:ThemeBrandSampleX
                       y:ThemeSampleY
                     red:0x00
                   green:0xFF
                    blue:0x00
                   width:ThemeWidth];
  self.window.overrideUserInterfaceStyle = UIUserInterfaceStyleLight;
  [self awaitThemeColorsInView:view brand:ThemeExplicitBrand accent:ThemeLightAccent];

  self.window.overrideUserInterfaceStyle = UIUserInterfaceStyleUnspecified;
  PAGXTheme.viewProvider = nil;
}

/**
 * Covers writing nil to a theme field: the field keeps the color declared by the asset from then
 * on, and a later theme switch no longer writes it.
 */
- (void)testThemeNullValue {
  PAGXTheme.viewProvider = ^PAGXTheme*(UITraitCollection* traits) {
    return ThemeForTraits(traits);
  };
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ThemeWidth, ThemeHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self themeSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];
  [self awaitThemeColorsInView:view brand:ThemeLightBrand accent:ThemeLightAccent];

  // Writing nil restores the color of the asset, and the field counts as written by the host from
  // then on.
  [view resetField:ThemeBrandField];
  [self awaitThemeColorsInView:view brand:ThemeDefaultBrand accent:ThemeLightAccent];
  view.theme = [[PAGXTheme alloc] initWithColorsARGB:@{
    ThemeBrandToken : @(ThemeDarkBrand),
    ThemeAccentToken : @(ThemeDarkAccent)
  }];
  // The region that follows the theme proves that the new frame reached the window, and the field
  // the host wrote nil to has to keep the color of the asset in that frame.
  NSData* pixels = [self awaitPixelInView:view
                                        x:ThemeAccentSampleX
                                        y:ThemeSampleY
                                      red:static_cast<int>((ThemeDarkAccent >> 16) & 0xFF)
                                    green:static_cast<int>((ThemeDarkAccent >> 8) & 0xFF)
                                     blue:static_cast<int>(ThemeDarkAccent & 0xFF)
                                    width:ThemeWidth];
  [self assertThemePixel:pixels x:ThemeAccentSampleX color:ThemeDarkAccent];
  [self assertThemePixel:pixels x:ThemeBrandSampleX color:ThemeDefaultBrand];

  PAGXTheme.viewProvider = nil;
}

/**
 * Covers the islands that only received their spec: the ones inside the items of a list and the one
 * inside a control of the host follow a theme switch as well.
 */
- (void)testThemeInListAndControl {
  PAGXTheme.viewProvider = ^PAGXTheme*(UITraitCollection* traits) {
    return ThemeForTraits(traits);
  };
  PAGXSpec* spec = [self themeSpec];
  PAGXThemeControl* control =
      [[PAGXThemeControl alloc] initWithFrame:CGRectMake(0, 0, ThemeWidth, ThemeHeight) spec:spec];
  [self.hostView addSubview:control];
  PAGXThemeListHost* list = [[PAGXThemeListHost alloc]
      initWithFrame:CGRectMake(0, ThemeHeight, ThemeWidth, ThemeListHeight)
               spec:spec];
  [self.hostView addSubview:list.collectionView];

  [self awaitThemeColorsInView:control.island brand:ThemeLightBrand accent:ThemeLightAccent];
  XCTAssertTrue([self awaitThemeIslandsInList:list brand:ThemeLightBrand
                                       accent:ThemeLightAccent] > 0,
                @"The list shows no island.");

  self.window.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
  [self awaitThemeColorsInView:control.island brand:ThemeDarkBrand accent:ThemeDarkAccent];
  XCTAssertTrue([self awaitThemeIslandsInList:list brand:ThemeDarkBrand
                                       accent:ThemeDarkAccent] > 0,
                @"The list shows no island.");

  // The items that slide in after the switch take the theme as well.
  CGFloat maxOffset = ThemeListItemCount * ThemeHeight - list.collectionView.bounds.size.height;
  list.collectionView.contentOffset = CGPointMake(0, MAX(0, maxOffset));
  [list.collectionView setNeedsLayout];
  [list.collectionView layoutIfNeeded];
  XCTAssertTrue([self awaitThemeIslandsInList:list brand:ThemeDarkBrand
                                       accent:ThemeDarkAccent] > 0,
                @"The list shows no island.");

  self.window.overrideUserInterfaceStyle = UIUserInterfaceStyleUnspecified;
  PAGXTheme.viewProvider = nil;
}

- (void)testTabletScale {
  UIImage* reference = [self imageNamed:@"tablet_4x"];
  XCTAssertNotNil(reference);
  CGFloat screenScale = UIScreen.mainScreen.scale;
  CGFloat viewWidth = TabletWidth * TabletZoom / screenScale;
  CGFloat viewHeight = TabletHeight * TabletZoom / screenScale;
  // The case needs a tablet sized screen: the island is shown at four times its design width,
  // which does not fit into the screen of a phone.
  XCTSkipIf(UIScreen.mainScreen.bounds.size.width < viewWidth,
            @"The screen is too narrow for the tablet scale case.");

  UIWindow* window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
  window.rootViewController = [[UIViewController alloc] init];
  [window makeKeyAndVisible];
  UIView* host = [[UIView alloc] initWithFrame:window.bounds];
  [window.rootViewController.view addSubview:host];

  NSInteger windowsBefore = [PAGXRenderTarget attachedWindowCount];
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, viewWidth, viewHeight)];
  // The window of the test host has no window scene, so a view does not inherit the scale of the
  // screen on its own.
  view.contentScaleFactor = screenScale;
  view.spec = [self tabletSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [host addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  // The surface has to hold one pixel per screen pixel, otherwise the content is stretched and
  // the edges of the fine shapes blur.
  NSArray<NSValue*>* sizes = [view testSurfaceSizes];
  XCTAssertEqual(1, sizes.count);
  CGSize surfaceSize = sizes.firstObject.CGSizeValue;
  XCTAssertEqualWithAccuracy(viewWidth, surfaceSize.width, 0.5);
  XCTAssertEqualWithAccuracy(viewHeight, surfaceSize.height, 0.5);

  NSData* rendered = [self awaitDrawable:view];
  XCTAssertNotNil(rendered);
  NSData* expected =
      [self rgbaFromImage:reference
                     size:CGSizeMake(TabletWidth * TabletZoom, TabletHeight * TabletZoom)];
  XCTAssertNotNil(expected);
  NSUInteger differing = [self assertPixels:expected closeTo:rendered within:TabletTolerance];

  Peak peak = [self samplePeakInView:view windowsBefore:windowsBefore];
  NSLog(@"tablet_scale: %lu of %lu pixels differ, %llu bytes in %ld windows, footprint %llu",
        (unsigned long)differing, (unsigned long)(expected.length / 4), peak.surfaceBytes,
        (long)peak.windowCount, peak.footprintBytes);
  [view removeFromSuperview];
  window.hidden = YES;
}

/**
 * Waits until the two regions driven by theme fields of the island show the given colors, and
 * fails when they never do.
 */
- (void)awaitThemeColorsInView:(PAGXView*)view brand:(uint32_t)brand accent:(uint32_t)accent {
  NSData* brandPixels = [self awaitPixelInView:view
                                            x:ThemeBrandSampleX
                                            y:ThemeSampleY
                                          red:static_cast<int>((brand >> 16) & 0xFF)
                                        green:static_cast<int>((brand >> 8) & 0xFF)
                                         blue:static_cast<int>(brand & 0xFF)
                                        width:ThemeWidth];
  [self assertThemePixel:brandPixels x:ThemeBrandSampleX color:brand];
  NSData* accentPixels = [self awaitPixelInView:view
                                             x:ThemeAccentSampleX
                                             y:ThemeSampleY
                                           red:static_cast<int>((accent >> 16) & 0xFF)
                                         green:static_cast<int>((accent >> 8) & 0xFF)
                                          blue:static_cast<int>(accent & 0xFF)
                                         width:ThemeWidth];
  [self assertThemePixel:accentPixels x:ThemeAccentSampleX color:accent];
}

/**
 * Fails when the given pixels of the theme sample do not show the given color at the given column.
 */
- (void)assertThemePixel:(NSData*)pixels x:(int)x color:(uint32_t)color {
  XCTAssertNotNil(pixels);
  auto index = (static_cast<size_t>(ThemeSampleY) * ThemeWidth + x) * 4;
  XCTAssertGreaterThan(pixels.length, index + 3, @"The window is smaller than the sample point.");
  const uint8_t* bytes = static_cast<const uint8_t*>(pixels.bytes);
  XCTAssertEqualWithAccuracy(bytes[index], static_cast<int>((color >> 16) & 0xFF), 2,
                             @"Red at x=%d.", x);
  XCTAssertEqualWithAccuracy(bytes[index + 1], static_cast<int>((color >> 8) & 0xFF), 2,
                             @"Green at x=%d.", x);
  XCTAssertEqualWithAccuracy(bytes[index + 2], static_cast<int>(color & 0xFF), 2,
                             @"Blue at x=%d.", x);
}

/**
 * Waits until every island the list shows has the given colors, and reports how many it shows.
 */
- (NSInteger)awaitThemeIslandsInList:(PAGXThemeListHost*)list
                               brand:(uint32_t)brand
                              accent:(uint32_t)accent {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:8];
  NSInteger count = 0;
  while ([deadline timeIntervalSinceNow] > 0) {
    NSArray<PAGXThemeCell*>* cells = (NSArray<PAGXThemeCell*>*)list.collectionView.visibleCells;
    count = static_cast<NSInteger>(cells.count);
    BOOL settled = count > 0;
    for (PAGXThemeCell* cell in cells) {
      if (![self viewShowsThemeColors:cell.island brand:brand accent:accent]) {
        settled = NO;
        break;
      }
    }
    if (settled) {
      return count;
    }
    [list.collectionView setNeedsLayout];
    [list.collectionView layoutIfNeeded];
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  return count;
}

/**
 * Reports whether the island shows the given colors in the regions its theme fields drive.
 */
- (BOOL)viewShowsThemeColors:(PAGXView*)view brand:(uint32_t)brand accent:(uint32_t)accent {
  NSData* data = [self rgbaFromDrawable:[view testLastDrawable]];
  if (data.length < static_cast<NSUInteger>(ThemeWidth * ThemeHeight * 4)) {
    return NO;
  }
  const uint8_t* pixels = static_cast<const uint8_t*>(data.bytes);
  auto brandIndex = (static_cast<size_t>(ThemeSampleY) * ThemeWidth + ThemeBrandSampleX) * 4;
  auto accentIndex = (static_cast<size_t>(ThemeSampleY) * ThemeWidth + ThemeAccentSampleX) * 4;
  return abs(static_cast<int>(pixels[brandIndex]) - static_cast<int>((brand >> 16) & 0xFF)) <= 2 &&
         abs(static_cast<int>(pixels[brandIndex + 1]) - static_cast<int>((brand >> 8) & 0xFF)) <= 2 &&
         abs(static_cast<int>(pixels[brandIndex + 2]) - static_cast<int>(brand & 0xFF)) <= 2 &&
         abs(static_cast<int>(pixels[accentIndex]) - static_cast<int>((accent >> 16) & 0xFF)) <= 2 &&
         abs(static_cast<int>(pixels[accentIndex + 1]) - static_cast<int>((accent >> 8) & 0xFF)) <=
             2 &&
         abs(static_cast<int>(pixels[accentIndex + 2]) - static_cast<int>(accent & 0xFF)) <= 2;
}

/**
 * Returns the visible cell that stands for the given position, or nil when the list does not show
 * it.
 */
- (PAGXListCell*)cellAtPosition:(NSInteger)position inList:(PAGXListHost*)list {
  for (PAGXListCell* cell in list.collectionView.visibleCells) {
    NSIndexPath* path = [list.collectionView indexPathForCell:cell];
    if (path != nil && path.item == position) {
      return cell;
    }
  }
  return nil;
}

/**
 * Waits until every visible cell shows the values of the position it stands for, or until the list
 * has stopped moving. Returns the cells that were visible at that moment.
 */
- (NSArray<PAGXListCell*>*)awaitListSettled:(PAGXListHost*)list {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:8];
  NSArray<PAGXListCell*>* cells = list.collectionView.visibleCells;
  while ([deadline timeIntervalSinceNow] > 0) {
    cells = list.collectionView.visibleCells;
    BOOL settled = cells.count > 0;
    for (PAGXListCell* cell in cells) {
      if (![self cellMatchesItsValues:cell inList:list]) {
        settled = NO;
        break;
      }
    }
    if (settled) {
      return cells;
    }
    [list.collectionView setNeedsLayout];
    [list.collectionView layoutIfNeeded];
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  return cells;
}

- (BOOL)cellMatchesItsValues:(PAGXListCell*)cell inList:(PAGXListHost*)list {
  NSIndexPath* path = [list.collectionView indexPathForCell:cell];
  if (path == nil) {
    return NO;
  }
  NSInteger position = path.item;
  NSData* star = [self rgbaFromDrawable:[cell.starView testLastDrawable]];
  NSData* badge = [self rgbaFromDrawable:[cell.badgeView testLastDrawable]];
  if (star.length < 4 || badge.length < 4) {
    return NO;
  }
  return [self data:star matchesColor:StarColorForPosition(position)
                  x:StarSampleX
                  y:StarSampleY
              width:StarWidth] &&
         [self data:badge matchesColor:BadgeColorForPosition(position)
                  x:BadgeSampleX
                  y:BadgeSampleY
              width:BadgeWidth] &&
         [self nearWhiteCountInData:badge width:BadgeWidth] > 0;
}

- (BOOL)data:(NSData*)data
    matchesColor:(uint32_t)argb
              x:(int)x
              y:(int)y
          width:(int)width {
  const uint8_t* pixels = static_cast<const uint8_t*>(data.bytes);
  auto index = (static_cast<size_t>(y) * width + x) * 4;
  int red = static_cast<int>((argb >> 16) & 0xFF);
  int green = static_cast<int>((argb >> 8) & 0xFF);
  int blue = static_cast<int>(argb & 0xFF);
  return abs(static_cast<int>(pixels[index]) - red) <= 2 &&
         abs(static_cast<int>(pixels[index + 1]) - green) <= 2 &&
         abs(static_cast<int>(pixels[index + 2]) - blue) <= 2;
}

- (NSUInteger)nearWhiteCountInData:(NSData*)data width:(int)width {
  const uint8_t* pixels = static_cast<const uint8_t*>(data.bytes);
  NSUInteger count = 0;
  NSUInteger height = data.length / (static_cast<NSUInteger>(width) * 4);
  for (NSUInteger y = 0; y < height; y++) {
    for (int x = 0; x < width; x++) {
      auto index = (y * static_cast<NSUInteger>(width) + static_cast<NSUInteger>(x)) * 4;
      if (pixels[index] > 200 && pixels[index + 1] > 200 && pixels[index + 2] > 200) {
        count++;
      }
    }
  }
  return count;
}

/**
 * Whether a cell shows something: a fallback image that is still visible, or a surface it draws
 * into.
 */
- (BOOL)cellShowsContent:(PAGXListCell*)cell {
  return [self viewShowsFallback:cell.starView] || [self viewShowsFallback:cell.badgeView] ||
         [cell.starView testLastDrawable] != nil || [cell.badgeView testLastDrawable] != nil;
}

- (BOOL)viewShowsFallback:(PAGXView*)view {
  for (UIView* subview in view.subviews) {
    if ([subview isKindOfClass:[UIImageView class]] && !subview.hidden) {
      return YES;
    }
  }
  return NO;
}

- (NSInteger)createdCellCount:(PAGXListHost*)list {
  return static_cast<NSInteger>(list.createdIslands.count) / 2;
}

- (void)assertCellShowsItsValues:(PAGXListCell*)cell position:(NSInteger)position {
  NSData* star = [self rgbaFromDrawable:[cell.starView testLastDrawable]];
  XCTAssertTrue(star.length >= 4, @"The star island shows no content.");
  XCTAssertTrue([self data:star
              matchesColor:StarColorForPosition(position)
                        x:StarSampleX
                        y:StarSampleY
                    width:StarWidth],
                @"The star island of item %ld shows another color.", (long)position);
  NSData* badge = [self rgbaFromDrawable:[cell.badgeView testLastDrawable]];
  XCTAssertTrue(badge.length >= 4, @"The badge island shows no content.");
  XCTAssertTrue([self data:badge
              matchesColor:BadgeColorForPosition(position)
                        x:BadgeSampleX
                        y:BadgeSampleY
                    width:BadgeWidth],
                @"The badge island of item %ld shows another color.", (long)position);
  XCTAssertTrue([self nearWhiteCountInData:badge width:BadgeWidth] > 0,
                @"The badge island of item %ld shows no text.", (long)position);
}

/**
 * Covers the font check: an island that needs a font the process-wide registry does not resolve
 * reports it through onError and still shows its content, while a style the registered family does
 * not carry is not reported.
 */
- (void)testFontMissing {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  view.contentScaleFactor = 1;
  NSMutableArray<NSString*>* errors = [NSMutableArray array];
  view.onError = ^(NSInteger code, NSString* message) {
    [errors addObject:[NSString stringWithFormat:@"%ld:%@", (long)code, message]];
  };
  view.spec = [self fontsSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  NSString* reported = [self awaitErrorIn:errors containing:MissingFontFamily];
  XCTAssertNotNil(reported, @"The missing font was not reported.");
  XCTAssertTrue([reported hasPrefix:@"4:"], @"The missing font was reported with another code.");
  XCTAssertFalse([reported containsString:RegisteredFontFamily],
                 @"The message names a family the registry resolves.");
  // A missing font does not degrade the island.
  XCTAssertNotNil([self awaitDrawable:view], @"The island drew no content.");
}

/**
 * Covers the positive path of the font check: an island whose fonts are all registered reports no
 * missing font.
 */
- (void)testFontRegistered {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ValuesSize, ValuesSize)];
  view.contentScaleFactor = 1;
  NSMutableArray<NSString*>* errors = [NSMutableArray array];
  view.onError = ^(NSInteger code, NSString* message) {
    [errors addObject:[NSString stringWithFormat:@"%ld:%@", (long)code, message]];
  };
  view.spec = [self valuesSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];
  XCTAssertNotNil([self awaitDrawable:view], @"The island drew no content.");
  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
  for (NSString* entry in errors) {
    XCTAssertFalse([entry hasPrefix:@"4:"], @"A registered font was reported as missing: %@",
                   entry);
  }
}

/**
 * Covers CJK text typeset with the faces of a system font: both styles resolve from the system, no
 * font is reported missing, and the two layers differ, which only happens when each layer is
 * typeset with its own registered face instead of a fallback face.
 */
- (void)testCjkSystemFont {
  XCTAssertTrue([PAGXFonts registerSystemFamily:CjkSystemFamily style:CjkRegularStyle],
                @"The Regular face of the system font was not registered.");
  XCTAssertTrue([PAGXFonts registerSystemFamily:CjkSystemFamily style:CjkSemiboldStyle],
                @"The Semibold face of the system font was not registered.");
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, CjkWidth, CjkHeight)];
  view.contentScaleFactor = 1;
  NSMutableArray<NSString*>* errors = [NSMutableArray array];
  view.onError = ^(NSInteger code, NSString* message) {
    [errors addObject:[NSString stringWithFormat:@"%ld:%@", (long)code, message]];
  };
  view.spec = [self cjkSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  NSData* rendered = [self awaitDrawable:view];
  XCTAssertNotNil(rendered, @"The island drew no content.");
  XCTAssertEqual(rendered.length, (NSUInteger)(CjkWidth * CjkHeight * 4));
  for (UIView* subview in view.subviews) {
    if ([subview isKindOfClass:[UIImageView class]]) {
      XCTAssertTrue(subview.hidden, @"The fallback image is still visible.");
    }
  }

  NSData* regular = [self bandInData:rendered width:CjkWidth top:CjkRegularTop height:CjkBandHeight];
  NSData* semibold =
      [self bandInData:rendered width:CjkWidth top:CjkSemiboldTop height:CjkBandHeight];
  XCTAssertGreaterThan([self inkCountInBand:regular], 100, @"The Regular layer drew no CJK text.");
  XCTAssertGreaterThan([self inkCountInBand:semibold], 100, @"The Semibold layer drew no CJK text.");
  XCTAssertFalse([regular isEqualToData:semibold],
                 @"Both layers were typeset with the same face, so a registered face was not used.");

  [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
  for (NSString* entry in errors) {
    XCTAssertFalse([entry hasPrefix:@"4:"], @"A font of the island was reported as missing: %@",
                   entry);
  }
}

/**
 * Covers the slot visibility notification: hiding the layer of a slot through its ViewModel hides
 * the slot view and hands the touches of that area to the hotspot below it.
 */
- (void)testSlotVisibility {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  view.contentScaleFactor = 1;
  UIView* slotView = [[UIView alloc] initWithFrame:CGRectZero];
  [view setSlotView:slotView forName:SlotName];
  view.spec = [self slotVisibilitySpec];
  NSMutableArray<NSString*>* tapped = [NSMutableArray array];
  view.onHotspot = ^(NSString* hotspotId) {
    [tapped addObject:hotspotId];
  };
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  CGRect expected = CGRectMake(SlotX, SlotY, SlotWidth, SlotHeight);
  CGRect frame = [self awaitSlotFrame:slotView inView:view expected:expected];
  XCTAssertEqualWithAccuracy(frame.origin.x, expected.origin.x, 1.0);
  XCTAssertFalse(slotView.hidden, @"The slot view is hidden while its layer is visible.");

  // A tap inside a visible slot belongs to the slot view.
  CGPoint inSlot = CGPointMake(SlotX + 20, SlotY + 20);
  XCTAssertFalse([view testTouchBeganAtPoint:inSlot timestamp:0]);
  XCTAssertFalse([view testTouchEndedAtPoint:inSlot timestamp:0.03]);
  XCTAssertEqual(0, tapped.count, @"A tap inside the slot reached the hotspot.");

  XCTAssertTrue([view setBoolean:NO forField:ShowSlotField]);
  XCTAssertTrue([self awaitSlotView:slotView hidden:YES inView:view],
                @"The slot view is still visible.");
  [self awaitTap:view point:inSlot tapped:tapped expected:@"hs_card"];

  XCTAssertTrue([view setBoolean:YES forField:ShowSlotField]);
  XCTAssertTrue([self awaitSlotView:slotView hidden:NO inView:view],
                @"The slot view did not come back.");
  [tapped removeAllObjects];
  XCTAssertFalse([view testTouchBeganAtPoint:inSlot timestamp:0]);
  XCTAssertFalse([view testTouchEndedAtPoint:inSlot timestamp:0.03]);
  XCTAssertEqual(0, tapped.count, @"A tap inside the slot reached the hotspot again.");
}

/**
 * Covers the memory warning: the strips that are not visible give up their render surfaces, the
 * visible window keeps drawing, and scrolling back rebuilds what was released.
 */
- (void)testMemoryWarningStrips {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, ScrollWidth, ScrollViewHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self scrollSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];

  // The second window keeps the visible window and the next one in the scroll direction alive.
  view.scrollView.contentOffset = CGPointMake(0, ScrollViewHeight);
  [self awaitStripsSettledInView:view];
  NSInteger aliveBefore = 0;
  for (PAGXStripInfo* info in [view testStrips]) {
    if (info.index >= 0 && !info.released) {
      aliveBefore++;
    }
  }
  XCTAssertTrue(aliveBefore >= 2, @"The island keeps no strip alive.");

  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationDidReceiveMemoryWarningNotification
                    object:nil];
  NSInteger aliveAfter = 0;
  for (PAGXStripInfo* info in [view testStrips]) {
    if (info.index < 0 || info.released) {
      continue;
    }
    aliveAfter++;
    XCTAssertEqual(1, info.index, @"A strip outside the visible window stayed alive.");
  }
  XCTAssertTrue(aliveAfter > 0, @"The visible window was released.");
  XCTAssertTrue(aliveAfter < aliveBefore, @"No strip was released.");

  view.scrollView.contentOffset = CGPointMake(0, 0);
  [self awaitStripsSettledInView:view];
  BOOL showsFirstWindow = NO;
  for (PAGXStripInfo* info in [view testStrips]) {
    if (info.index == 0 && info.ready && !info.released) {
      showsFirstWindow = YES;
    }
  }
  XCTAssertTrue(showsFirstWindow, @"The first window was not drawn again.");
}

/**
 * A view that left the window keeps its render surface, so that a list can reuse it. A memory
 * warning releases that surface, and the view draws again once it is back without showing the
 * fallback image.
 */
- (void)testMemoryWarningRetainedSurface {
  PAGXView* view = [[PAGXView alloc] initWithFrame:CGRectMake(0, 0, BasicWidth, BasicHeight)];
  view.contentScaleFactor = 1;
  view.spec = [self basicSpec];
  XCTestExpectation* firstFrame = [self expectationWithDescription:@"first frame"];
  view.onFirstFrame = ^{
    [firstFrame fulfill];
  };
  [self.hostView addSubview:view];
  [self waitForExpectations:@[ firstFrame ] timeout:10];
  XCTAssertNotNil([self awaitDrawable:view], @"The island drew no content.");
  NSInteger windows = [PAGXRenderTarget attachedWindowCount];

  [view removeFromSuperview];
  XCTAssertTrue([self awaitWindowCount:windows], @"The view did not keep its render surface.");

  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationDidReceiveMemoryWarningNotification
                    object:nil];
  XCTAssertTrue([self awaitWindowCount:windows - 1],
                @"The view still keeps its render surface.");

  [self.hostView addSubview:view];
  XCTAssertNotNil([self awaitDrawable:view], @"The view did not draw again.");
  for (UIView* subview in view.subviews) {
    if ([subview isKindOfClass:[UIImageView class]]) {
      XCTAssertTrue(subview.hidden, @"The view shows the fallback image again.");
    }
  }
}

- (PAGXSpec*)fontsSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"fonts.png"
                                             rect:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  return [[PAGXSpec alloc] initWithAsset:@"fonts.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(RolesWidth, RolesHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[]
                                   slots:@[]
                             themeFields:@{}
  ];
}

- (PAGXSpec*)cjkSpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"cjk_pingfang.png"
                                             rect:CGRectMake(0, 0, CjkWidth, CjkHeight)];
  return [[PAGXSpec alloc] initWithAsset:@"cjk_pingfang.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(CjkWidth, CjkHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[]
                                   slots:@[]
                             themeFields:@{}
  ];
}

- (PAGXSpec*)slotVisibilitySpec {
  PAGXFallbackSlice* slice =
      [[PAGXFallbackSlice alloc] initWithResource:@"slot_visibility.png"
                                             rect:CGRectMake(0, 0, RolesWidth, RolesHeight)];
  PAGXHotspotRect* card = [[PAGXHotspotRect alloc] initWithId:@"hs_card"
                                                        rect:CGRectMake(20, 20, 335, 120)
                                                       label:nil];
  // The declared rectangle differs from the asset on purpose, so the test can check that the scene
  // takes over once it is loaded.
  PAGXSlotRect* slot = [[PAGXSlotRect alloc] initWithId:SlotId
                                                  name:SlotName
                                                  rect:CGRectMake(0, 0, 10, 10)];
  return [[PAGXSpec alloc] initWithAsset:@"slot_visibility.pag"
                            subdirectory:nil
                                  bundle:[NSBundle bundleForClass:[PAGXViewTests class]]
                                fallback:@[ slice ]
                                    size:CGSizeMake(RolesWidth, RolesHeight)
                                  scroll:PAGXScrollNone
                                requires:[NSSet set]
                                hotspots:@[ card ]
                                   slots:@[ slot ]
                             themeFields:@{}
  ];
}

- (NSString*)awaitErrorIn:(NSMutableArray<NSString*>*)errors containing:(NSString*)text {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  while ([deadline timeIntervalSinceNow] > 0) {
    for (NSString* entry in errors) {
      if ([entry containsString:text]) {
        return entry;
      }
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  return nil;
}

- (BOOL)awaitWindowCount:(NSInteger)count {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  while ([deadline timeIntervalSinceNow] > 0) {
    if ([PAGXRenderTarget attachedWindowCount] == count) {
      return YES;
    }
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  return NO;
}

- (BOOL)awaitSlotView:(UIView*)slotView hidden:(BOOL)hidden inView:(PAGXView*)view {
  NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:5];
  while ([deadline timeIntervalSinceNow] > 0) {
    if (slotView.hidden == hidden) {
      return YES;
    }
    [view setNeedsLayout];
    [view layoutIfNeeded];
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
  }
  return NO;
}

// Copies the rows of one horizontal band into a buffer that starts at the band top, so two
// bands of the same size can be compared directly.
- (NSData*)bandInData:(NSData*)data width:(int)width top:(int)top height:(int)height {
  NSMutableData* band = [NSMutableData dataWithLength:(NSUInteger)width * height * 4];
  const uint8_t* source = static_cast<const uint8_t*>(data.bytes);
  uint8_t* target = static_cast<uint8_t*>(band.mutableBytes);
  for (int y = 0; y < height; y++) {
    memcpy(target + (size_t)y * width * 4, source + ((size_t)(top + y) * width) * 4,
           (size_t)width * 4);
  }
  return band;
}

// Counts the pixels of a band that are not the white background of the sample.
- (NSUInteger)inkCountInBand:(NSData*)band {
  const uint8_t* pixels = static_cast<const uint8_t*>(band.bytes);
  NSUInteger count = 0;
  NSUInteger total = band.length / 4;
  for (NSUInteger i = 0; i < total; i++) {
    if (pixels[i * 4] < 200 || pixels[i * 4 + 1] < 200 || pixels[i * 4 + 2] < 200) {
      count++;
    }
  }
  return count;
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
