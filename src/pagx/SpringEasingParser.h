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

#include <memory>
#include <string>
#include <vector>
#include "pagx/nodes/Keyframe.h"

namespace pagx {

struct DOMNode;

/**
 * SpringParsingResult carries the parsed spring parameters, the verbatim raw declaration retained
 * for lossless export when validation fails, and diagnostics for the caller to report.
 */
struct SpringParsingResult {
  SpringEasing spring = {};
  std::shared_ptr<const SpringEasingRawDeclaration> raw = nullptr;
  std::vector<std::string> errors = {};
};

/**
 * Parses the spring attributes of a Key or Transition element. When interpolation is Spring,
 * missing, malformed or unsupported spring parameters are reported in errors and the result is an
 * invalid placeholder spring with raw attributes retained. Non-spring elements carrying spring
 * attributes report the mismatch error and also retain the raw attributes.
 */
SpringParsingResult ParseSpringAttributes(const DOMNode* node,
                                          KeyframeInterpolationType interpolation);

}  // namespace pagx
