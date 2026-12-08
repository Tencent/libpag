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
 * Emits the box declarations of a DropShadowStyle's own blurred div: the offset moves it, the spread
 * grows it on every side, the colour tints it.
 */
void EmitShadowStyleCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet,
                               Frame t, std::string& decls);

/**
 * Emits the `filter` list of one frame from the stages CSS can rewrite per frame. The residual
 * stages are not appended here: they ride on the recorded wrapper request, and a `filter` list
 * containing a `url()` is non-interpolable.
 */
void EmitFilterCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet, Frame t,
                          std::string& decls);

}  // namespace html_animation
}  // namespace pagx
