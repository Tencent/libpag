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

#include "pagx/nodes/TextBox.h"

namespace pagx {

// Preserve the authored constraints independently of the CSS used for drawing (which can
// include measured sizes or rounded design coordinates). Missing fields stay auto on import.
struct HTMLTextBoxDimension {
  const char* attribute;
  float LayoutNode::*value;
};
inline constexpr HTMLTextBoxDimension HTMLTextBoxDimensions[] = {
    {"data-pagx-box-width", &LayoutNode::width},
    {"data-pagx-box-height", &LayoutNode::height},
    {"data-pagx-box-width-pct", &LayoutNode::percentWidth},
    {"data-pagx-box-height-pct", &LayoutNode::percentHeight},
    {"data-pagx-box-left", &LayoutNode::left},
    {"data-pagx-box-right", &LayoutNode::right},
    {"data-pagx-box-top", &LayoutNode::top},
    {"data-pagx-box-bottom", &LayoutNode::bottom},
};

}  // namespace pagx
