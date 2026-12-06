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

#include "ImageDecodeUtils.h"
#include "pagx/nodes/Image.h"

namespace pagx {

std::shared_ptr<PAGImage> DecodeImageNode(const Image* imageNode) {
  if (imageNode == nullptr) {
    return nullptr;
  }
  if (imageNode->data) {
    return PAGImage::MakeFromData(imageNode->data);
  }
  if (imageNode->filePath.find("data:") == 0) {
    return PAGImage::MakeFromDataURI(imageNode->filePath);
  }
  if (!imageNode->filePath.empty()) {
    return PAGImage::MakeFromPath(imageNode->filePath);
  }
  return nullptr;
}

}  // namespace pagx
