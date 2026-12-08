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
struct DomTargetBundle;

/**
 * Emits the text shaping channels that map onto a CSS property: font size (with the line box that
 * keeps the glyphs on PAGX's baseline) and letter spacing.
 */
void EmitTextCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet, Frame t,
                        std::string& decls);

/**
 * Emits the text face channels: the synthetic italic shear and its baseline pivot, the font family,
 * the font style, and the synthetic bold stroke width. `wantsStepped` says whether the rule carries
 * the stepped group, which the bold emulation belongs to.
 */
void EmitTextShapeCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet, Frame t,
                             bool wantsStepped, std::string& decls);

}  // namespace html_animation
}  // namespace pagx
