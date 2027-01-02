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

#import <UIKit/UIKit.h>
#include "gtest/gtest.h"

/**
 * Runs the tests once the window scene is connected. UIWindow throws on Mac Catalyst before the
 * application has launched, and a window only reaches the screen through a connected scene.
 */
@interface TestSceneDelegate : UIResponder <UIWindowSceneDelegate>
@end

@implementation TestSceneDelegate
- (void)scene:(UIScene*)scene
    willConnectToSession:(UISceneSession*)session
                 options:(UISceneConnectionOptions*)connectionOptions {
  [self performSelector:@selector(runTests) withObject:nil afterDelay:0];
}

- (void)runTests {
  exit(RUN_ALL_TESTS());
}
@end

@interface TestAppDelegate : UIResponder <UIApplicationDelegate>
@end

@implementation TestAppDelegate
@end

int main(int argc, char** argv) {
  testing::InitGoogleTest(&argc, argv);
  @autoreleasepool {
    return UIApplicationMain(argc, argv, nil, NSStringFromClass([TestAppDelegate class]));
  }
}
