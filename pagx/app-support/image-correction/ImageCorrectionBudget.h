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

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pagx {

/**
 * One path currently holding a corrected texture in the byte-loading correction budget.
 */
struct CorrectionBudgetEntry {
  std::string path = {};
  uint64_t bytes = 0;
  bool visible = false;
};

/**
 * Result of choosing which corrected textures to release before installing a new one.
 */
struct CorrectionEvictionPlan {
  /**
   * Paths to release, in eviction order. Visible paths are never included.
   */
  std::vector<std::string> paths = {};

  /**
   * Bytes represented by paths. It can exceed the requested need because entries are not split.
   */
  uint64_t freedBytes = 0;

  /**
   * True when the selected paths cover the requested need. When false, the caller must reject the
   * new correction instead of degrading visible content.
   */
  bool satisfiesNeed = false;
};

/**
 * Selects off-viewport corrected textures to release until neededBytes is covered.
 *
 * Visible entries are retained even when that means the new correction cannot be installed. The
 * protected path is never selected. Larger off-viewport entries are released first so fewer paths
 * lose their correction.
 * @param entries the currently resident correction entries.
 * @param neededBytes the byte shortfall that must be released; zero needs no eviction.
 * @param protectedPath the path about to be installed; it is skipped.
 */
CorrectionEvictionPlan PlanCorrectionEvictions(const std::vector<CorrectionBudgetEntry>& entries,
                                               uint64_t neededBytes,
                                               const std::string& protectedPath);

/**
 * Selects evicted paths that have returned to the viewport, in input order.
 * @param entries the evicted correction entries and their current visibility.
 * @param maxCount the maximum number of paths to return.
 */
std::vector<std::string> SelectCorrectionsToRestore(
    const std::vector<CorrectionBudgetEntry>& entries, size_t maxCount);

}  // namespace pagx
