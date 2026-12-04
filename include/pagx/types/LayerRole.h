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
//  license is distributed on an "AS IS" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

namespace pagx {

/**
 * The interaction role of a Layer. A role layer carries no content: it only reserves a rectangle
 * for the host, either as the placeholder of a native view (Slot) or as a tap target (Hotspot).
 * Its geometry is the layout rectangle, not the rendered content bounds, so it stays meaningful
 * for an empty layer.
 */
enum class LayerRole {
  /**
   * The layer is an ordinary drawing layer (default).
   */
  None,
  /**
   * The layer reserves a rectangle where the host places a native view. Nothing is drawn there.
   */
  Slot,
  /**
   * The layer is a tap target. Hit testing uses its layout rectangle.
   */
  Hotspot
};

}  // namespace pagx
