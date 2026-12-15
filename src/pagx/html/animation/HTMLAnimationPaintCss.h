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
#include "pagx/nodes/Keyframe.h"

namespace pagx {
namespace html_animation {

struct BundleChannelSet;

bool IsSvgShapeTag(const std::string& tagName);

/**
 * Emits the paint declarations of one frame: the fill and the stroke of the painter, each folding
 * the colour's own alpha and the painter alpha into the value the static writer would have emitted.
 */
void EmitPaintCssAtFrame(const BundleChannelSet& chSet, const std::string& tagName, Frame t,
                         std::string& decls);

/**
 * Emits a gradient element's animated geometry as a CSS `transform`, which Chromium maps onto
 * gradientTransform, or a colour stop's own colour.
 */
void EmitGradientCssAtFrame(const BundleChannelSet& chSet, const std::string& tagName, Frame t,
                            std::string& decls);

/**
 * Emits `flood-color` on an <feFlood>, which CSS can animate even though the pipeline's geometry
 * attributes are not animatable.
 */
void EmitFloodColorCssAtFrame(const BundleChannelSet& chSet, const std::string& tagName, Frame t,
                              std::string& decls);

}  // namespace html_animation
}  // namespace pagx
