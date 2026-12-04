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
//  Unless required by applicable law or agreed to in writing, software distributed under the
//  License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "image-correction/ImageCorrectionBudget.h"
#include <algorithm>

namespace pagx {

CorrectionEvictionPlan PlanCorrectionEvictions(const std::vector<CorrectionBudgetEntry>& entries,
                                               uint64_t neededBytes,
                                               const std::string& protectedPath) {
  CorrectionEvictionPlan plan = {};
  if (neededBytes == 0) {
    plan.satisfiesNeed = true;
    return plan;
  }

  std::vector<const CorrectionBudgetEntry*> candidates = {};
  candidates.reserve(entries.size());
  for (const auto& entry : entries) {
    if (entry.visible || entry.bytes == 0 || entry.path == protectedPath) {
      continue;
    }
    candidates.push_back(&entry);
  }
  std::stable_sort(candidates.begin(), candidates.end(),
                   [](const CorrectionBudgetEntry* lhs, const CorrectionBudgetEntry* rhs) {
                     return lhs->bytes > rhs->bytes;
                   });
  for (const auto* candidate : candidates) {
    plan.paths.push_back(candidate->path);
    plan.freedBytes += candidate->bytes;
    if (plan.freedBytes >= neededBytes) {
      break;
    }
  }
  plan.satisfiesNeed = plan.freedBytes >= neededBytes;
  if (!plan.satisfiesNeed) {
    // Do not let a caller partially apply a plan that still leaves the new correction over budget.
    plan.paths.clear();
  }
  return plan;
}

std::vector<std::string> SelectCorrectionsToRestore(
    const std::vector<CorrectionBudgetEntry>& entries, size_t maxCount) {
  std::vector<std::string> result = {};
  if (maxCount == 0) {
    return result;
  }
  result.reserve(std::min(entries.size(), maxCount));
  for (const auto& entry : entries) {
    if (!entry.visible || entry.path.empty()) {
      continue;
    }
    result.push_back(entry.path);
    if (result.size() >= maxCount) {
      break;
    }
  }
  return result;
}

}  // namespace pagx
