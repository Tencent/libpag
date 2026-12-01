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

#include "PAGXDiagnostics.h"
#include <string>
#include <unordered_map>
#include <utility>

namespace pagx {

std::vector<PAGXDiagnostic> CollapseDiagnostics(const std::vector<PAGXDiagnostic>& diagnostics) {
  std::vector<PAGXDiagnostic> result = {};
  std::unordered_map<std::string, size_t> firstIndexByMessage = {};
  std::unordered_map<size_t, size_t> suppressedCount = {};
  for (const auto& diagnostic : diagnostics) {
    auto it = firstIndexByMessage.find(diagnostic.message);
    if (it == firstIndexByMessage.end()) {
      firstIndexByMessage[diagnostic.message] = result.size();
      result.push_back(diagnostic);
    } else {
      ++suppressedCount[it->second];
    }
  }
  for (size_t i = 0; i < result.size(); ++i) {
    auto it = suppressedCount.find(i);
    if (it != suppressedCount.end()) {
      result[i].message += " (and " + std::to_string(it->second) + " more)";
    }
  }
  return result;
}

}  // namespace pagx
