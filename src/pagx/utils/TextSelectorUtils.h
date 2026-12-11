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
//  either express or implied. see the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <cstddef>
#include <memory>
#include <vector>
#include "pagx/nodes/TextSelector.h"
#include "tgfx/layers/vectors/TextSelector.h"

namespace pagx {

/**
 * Converts one authored text selector to the tgfx selector used by the runtime. Returns nullptr for
 * selector types that carry no runtime range. The authored node is kept as the opaque source tag.
 */
std::shared_ptr<tgfx::TextSelector> ToTGFXTextSelector(const TextSelector* selector);

/**
 * Evaluates the selectors of one TextModifier for a text of `count` characters. Selector conversion,
 * range shaping and mode combination are delegated to tgfx so static export and runtime agree.
 */
class TextSelectorEvaluator {
 public:
  /**
   * Builds the evaluator. Selectors that are not RangeSelector nodes are ignored; an empty selector
   * list makes every character weigh 1 so a modifier without selectors affects the whole run.
   */
  TextSelectorEvaluator(const std::vector<TextSelector*>& selectors, size_t count);

  /**
   * Returns the combined weight of the character at `index`. Out-of-range indices return 0.
   */
  float weight(size_t index) const;

 private:
  std::vector<std::shared_ptr<tgfx::TextSelector>> _selectors = {};
  size_t _count = 0;
};

}  // namespace pagx
