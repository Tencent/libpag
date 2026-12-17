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
//  license is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/html/importer/HTMLImageResources.h"
#include <filesystem>
#include <utility>
#include "pagx/PAGXDocument.h"
#include "pagx/html/importer/HTMLDetail.h"
#include "pagx/html/importer/HTMLIdAllocator.h"
#include "pagx/nodes/Image.h"
#include "pagx/utils/Base64.h"

namespace pagx {

HTMLImageResources::HTMLImageResources(HTMLIdAllocator& idAllocator,
                                       HTMLImporter::ResourcePolicy policy)
    : _idAllocator(idAllocator), _policy(policy) {
}

void HTMLImageResources::bindDocument(PAGXDocument* document) {
  _document = document;
}

void HTMLImageResources::setBasePath(std::string basePath) {
  _basePath = std::move(basePath);
}

std::string HTMLImageResources::resolveSource(const std::string& src, bool* denied) const {
  if (denied) *denied = false;
  auto reject = [denied]() {
    if (denied) *denied = true;
    return std::string{};
  };
  if (src.empty() || IsDataUri(src)) return src;
  if (_policy == HTMLImporter::ResourcePolicy::TrustedLocal) {
    return html::LooksAbsolutePath(src) ? src : (_basePath + src);
  }
  if (_policy != HTMLImporter::ResourcePolicy::BaseDirectory || _basePath.empty() ||
      src.find(':') != std::string::npos || src.find('\\') != std::string::npos ||
      src.front() == '/' || src.find('\0') != std::string::npos)
    return reject();
  namespace fs = std::filesystem;
  std::error_code error;
  auto root = fs::canonical(fs::u8path(_basePath), error);
  if (error || !fs::is_directory(root, error)) return {};
  auto target = fs::canonical(root / fs::u8path(src), error);
  if (error || !fs::is_regular_file(target, error)) return {};
  auto relative = target.lexically_relative(root);
  if (relative.empty() || relative.is_absolute() || *relative.begin() == "..") return reject();
  return target.u8string();
}

Image* HTMLImageResources::registerResource(const std::string& imageSource) {
  if (imageSource.empty()) return nullptr;
  auto it = _sourceToImage.find(imageSource);
  if (it != _sourceToImage.end()) return it->second;
  auto imageNode = _document->makeNode<Image>();
  imageNode->id = _idAllocator.generateUnique("image");
  imageNode->filePath = imageSource;
  _sourceToImage[imageSource] = imageNode;
  return imageNode;
}

Image* HTMLImageResources::createPlaceholder() {
  auto imageNode = _document->makeNode<Image>();
  imageNode->id = _idAllocator.generateUnique("image");
  return imageNode;
}

}  // namespace pagx
