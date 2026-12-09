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

#pragma once

#ifdef __cplusplus

#include <memory>

namespace pagx {
class PAGImage;
class PAGLayer;
class PAGScene;
class PAGViewModel;
class PAGXDocument;
}  // namespace pagx

#import "PAGXImage.h"
#import "PAGXRenderTarget.h"
#import "PAGXRoleLayer.h"
#import "PAGXScene.h"
#import "PAGXSpec.h"
#import "PAGXViewModel.h"

/**
 * Bridges between the Objective-C wrappers and the pagx runtime objects. Not part of the public
 * framework API.
 */
@interface PAGXScene (Internal)
- (std::shared_ptr<pagx::PAGScene>)pagScene;
- (std::shared_ptr<pagx::PAGViewModel>)pagViewModel;
- (void)addRenderTarget:(PAGXRenderTarget*)target;
- (void)removeRenderTarget:(PAGXRenderTarget*)target;
- (void)requestDraw;
- (NSArray<PAGXFontRequirement*>*)missingFonts;
@end

@interface PAGXViewModel (Internal)
- (instancetype)initWithViewModel:(std::shared_ptr<pagx::PAGViewModel>)viewModel;
- (void)attachScene:(PAGXScene*)scene;
@end

@interface PAGXRenderTarget (Internal)
- (void)requestDraw;
@end

@interface PAGXImage (Internal)
- (std::shared_ptr<pagx::PAGImage>)pagImage;
@end

@interface PAGXRoleLayer (Internal)
+ (instancetype)layerWithPagLayer:(std::shared_ptr<pagx::PAGLayer>)layer role:(PAGXLayerRole)role;
- (std::shared_ptr<pagx::PAGLayer>)pagLayer;
@end

#endif  // __cplusplus
