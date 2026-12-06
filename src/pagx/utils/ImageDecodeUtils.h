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

#pragma once

#include <memory>
#include "pagx/PAGImage.h"

namespace pagx {

class Image;

/**
 * Decodes an <Image> resource node into a PAGImage using the same precedence as the renderer's
 * ImagePattern path: host-injected data first, then an inline data URI, then an external file
 * path. Returns nullptr for a null node or one with no usable source.
 */
std::shared_ptr<PAGImage> DecodeImageNode(const Image* imageNode);

}  // namespace pagx
