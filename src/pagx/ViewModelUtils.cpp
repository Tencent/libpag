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
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "ViewModelUtils.h"
#include "pagx/PAGViewModel.h"
#include "pagx/PropertyData.h"

namespace pagx {

bool ResetViewModelProperty(const std::shared_ptr<PAGViewModel>& viewModel,
                            const std::string& name) {
  if (viewModel == nullptr) {
    return false;
  }
  for (const auto& value : viewModel->properties()) {
    if (value->name() != name) {
      continue;
    }
    auto data = value->propertyData();
    switch (value->valueType()) {
      case ViewModelPropertyType::Number: {
        auto property = viewModel->propertyNumber(name);
        auto propertyData = std::static_pointer_cast<NumberPropertyData>(data);
        if (property != nullptr) {
          property->value(propertyData != nullptr && propertyData->defaultValue.has_value()
                              ? *propertyData->defaultValue
                              : 0.0f);
        }
        return true;
      }
      case ViewModelPropertyType::String: {
        auto property = viewModel->propertyString(name);
        auto propertyData = std::static_pointer_cast<StringPropertyData>(data);
        if (property != nullptr) {
          property->value(propertyData != nullptr && propertyData->defaultValue.has_value()
                              ? *propertyData->defaultValue
                              : std::string());
        }
        return true;
      }
      case ViewModelPropertyType::Boolean: {
        auto property = viewModel->propertyBoolean(name);
        auto propertyData = std::static_pointer_cast<BooleanPropertyData>(data);
        if (property != nullptr) {
          property->value(propertyData != nullptr && propertyData->defaultValue.has_value()
                              ? *propertyData->defaultValue
                              : false);
        }
        return true;
      }
      case ViewModelPropertyType::Color: {
        auto property = viewModel->propertyColor(name);
        auto propertyData = std::static_pointer_cast<ColorPropertyData>(data);
        if (property != nullptr) {
          property->value(propertyData != nullptr && propertyData->defaultValue.has_value()
                              ? *propertyData->defaultValue
                              : Color());
        }
        return true;
      }
      case ViewModelPropertyType::Image: {
        auto property = viewModel->propertyImage(name);
        if (property != nullptr) {
          property->resetToDefault();
        }
        return true;
      }
      case ViewModelPropertyType::Enum: {
        auto property = viewModel->propertyEnum(name);
        if (property != nullptr) {
          property->value(0);
        }
        return true;
      }
      default:
        return true;
    }
  }
  return false;
}

}  // namespace pagx
