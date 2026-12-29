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

#include <unordered_map>
#include "pagx/html/d2c/D2CNode.h"

namespace pagx::d2c {

class Converter;

// References and owner numbers are local to one exported frame or fragment.
class SourceMap {
 public:
  SourceMap(const Layer* frame, const std::vector<Layer*>& roots, const Converter& converter);
  std::string references(const Layer* layer, const std::vector<const Layer*>& instances);
  std::string attributes(const D2CNode& node, bool placeholder = false);
  const std::string& html() const {
    return records;
  }

 private:
  std::unordered_map<const Node*, size_t> definitions = {};
  size_t owners = 0;
  std::string records = {};
};

}  // namespace pagx::d2c
