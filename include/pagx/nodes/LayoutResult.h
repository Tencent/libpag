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

#include <cmath>
#include "pagx/types/Point.h"
#include "pagx/types/Rect.h"

namespace pagx {

struct LayoutResult {
  float preferredX = 0;
  float preferredY = 0;
  float preferredWidth = NAN;
  float preferredHeight = NAN;
  float layoutX = NAN;
  float layoutY = NAN;
  float layoutWidth = NAN;
  float layoutHeight = NAN;

  Rect bounds() const;
  Point position() const;
};

}  // namespace pagx
