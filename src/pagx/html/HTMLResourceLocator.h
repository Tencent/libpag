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

#pragma once

#include <algorithm>
#include <filesystem>
#include <map>
#include <optional>
#include <string_view>
#include <unordered_map>
#include "pagx/HTMLD2COptions.h"
#include "pagx/PAGXDocument.h"

namespace pagx {
class Image;

std::string StableId(std::string_view value);
std::string URLSegment(const std::string& value);
bool Publish(const std::filesystem::path& path, std::string_view content, std::string* error);

// Supplies external bytes to layout, native rasterization and both resource sinks for one export.
class HTMLResourceLocator {
 public:
  HTMLResourceLocator(PAGXDocument& document, const HTMLD2COptions& options)
      : document(document), options(options) {
  }
  ~HTMLResourceLocator();
  void prepare(bool handoff);
  std::shared_ptr<Data> imageBytes(const Image* image, std::string* error = nullptr) const;
  bool supplied(const Image* image) const {
    return std::binary_search(bound.begin(), bound.end(), image, std::less<const Image*>{});
  }

 private:
  PAGXDocument& document;
  const HTMLD2COptions& options;
  std::optional<std::map<std::string, std::filesystem::path>> hashes;
  std::vector<Image*> bound;
  std::unordered_map<const Image*, std::string> unreadable;
  std::filesystem::path pathFor(const std::string& source, const std::string& importedDirectory);
};
}  // namespace pagx
