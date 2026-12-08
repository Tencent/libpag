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
#include "pagx/PAGScene.h"
#include "pagx/PAGXDocument.h"
#include "pagx/types/Point.h"
#include "pagx/types/Rect.h"

namespace pagx {

class Layer;

// Returns the laid-out box of the layer's own text element in the layer's local coordinates, or an
// empty rect when the layer has no text of its own or has not been laid out yet.
Rect TextBoxOf(const Layer* layer);

// Resolves a surface point to the runtime layer a host should select: the top-most layer under the
// point (a text layer counts over its whole laid-out box), walked up to the first Composition whose
// source node belongs to the given document, so a click inside a <Layer composition="@X"> instance
// selects the reference layer instead of the internal definition. Returns nullptr when nothing
// should be selected.
std::shared_ptr<PAGLayer> ResolveSelectionTarget(const std::shared_ptr<PAGScene>& scene,
                                                 PAGXDocument* document, float surfaceX,
                                                 float surfaceY);

}  // namespace pagx
