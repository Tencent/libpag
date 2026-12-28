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

#include <string>
#include <string_view>
#include <utility>
#include "pagx/nodes/Gradient.h"

namespace pagx::d2c {

// Authored bindings live on the paint using a color, or on its shared color source.
// read() accepts a var() expression or a single color declaration. The latter can
// retain its original property spacing when emitted into the matching CSS slot.
struct ColorBinding {
  // A name-only binding synthesizes a var() expression with the resolved paint as fallback.
  std::string expression;
  std::string declaration;
  std::string property;

  static ColorBinding Read(const Node* owner, const Node* source = nullptr);
  static bool HasBoundStop(const Gradient* gradient);

  explicit operator bool() const {
    return !expression.empty();
  }
  std::string cssValue(float paintAlpha = 1.0f) const;
  std::string withFallback(const std::string& color, float alpha = 1) const;
  // Split at the authored colon to retain whitespace on both sides in the CSS property map.
  std::pair<std::string, std::string> cssProperty(std::string_view name, float alpha) const;
};

}  // namespace pagx::d2c
