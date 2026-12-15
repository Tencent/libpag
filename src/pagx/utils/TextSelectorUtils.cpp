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

#include "pagx/utils/TextSelectorUtils.h"
#include "pagx/nodes/RangeSelector.h"
#include "renderer/ToTGFX.h"

namespace pagx {

std::shared_ptr<tgfx::TextSelector> ToTGFXTextSelector(const TextSelector* selector) {
  if (selector == nullptr || selector->nodeType() != NodeType::RangeSelector) {
    return nullptr;
  }
  auto* range = static_cast<const RangeSelector*>(selector);
  auto result = std::make_shared<tgfx::RangeSelector>();
  result->setSourceTag(range);
  result->setStart(range->start);
  result->setEnd(range->end);
  result->setOffset(range->offset);
  result->setUnit(ToTGFX(range->unit));
  result->setShape(ToTGFX(range->shape));
  result->setEaseIn(range->easeIn);
  result->setEaseOut(range->easeOut);
  result->setMode(ToTGFX(range->mode));
  result->setWeight(range->weight);
  result->setRandomOrder(range->randomOrder);
  result->setRandomSeed(static_cast<uint16_t>(range->randomSeed));
  return result;
}

TextSelectorEvaluator::TextSelectorEvaluator(const std::vector<TextSelector*>& selectors,
                                             size_t count)
    : _count(count) {
  _selectors.reserve(selectors.size());
  for (auto* selector : selectors) {
    auto converted = ToTGFXTextSelector(selector);
    if (converted != nullptr) {
      _selectors.push_back(std::move(converted));
    }
  }
}

float TextSelectorEvaluator::weight(size_t index) const {
  if (index >= _count) {
    return 0.0f;
  }
  return tgfx::TextSelector::CalculateCombinedFactor(_selectors, index, _count);
}

}  // namespace pagx
