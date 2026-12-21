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

namespace pagx {
namespace html_animation {

// Name of the registered custom property that carries a span's animated text stroke width. One name
// serves the whole document: custom properties are per element, so spans that share a keyframes rule
// still animate their own copy. Chromium does not interpolate `-webkit-text-stroke-width` itself.
inline constexpr const char* TEXT_STROKE_WIDTH_VAR = "--pagx-text-stroke-width";

/**
 * Appends one `property: value` declaration to a CSS declaration list.
 */
inline void AppendCssDecl(std::string& decls, const std::string& prop, const std::string& val) {
  if (!decls.empty()) {
    decls += "; ";
  }
  decls += prop + ": " + val;
}

/**
 * Appends one function to a CSS `transform` list. The functions are space separated and order
 * matters: each one left-multiplies the ones before it, exactly as the runtime composes its
 * matrix.
 */
inline void AppendTransformPart(std::string& transform, const std::string& part) {
  if (!transform.empty()) {
    transform += ' ';
  }
  transform += part;
}

}  // namespace html_animation
}  // namespace pagx
