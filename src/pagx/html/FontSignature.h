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
#include <string>
#include <vector>

namespace pagx {

class Text;
class TextBox;
class Element;
class LayoutContext;

/**
 * Captures the font-related attributes of a Text node that are safe to hoist to a parent Layer
 * via CSS inheritance. Two Text nodes with the same FontSignature will produce identical
 * font-family / font-size / font-weight / font-style / letter-spacing CSS declarations, so
 * those declarations can be placed on the parent Layer once and inherited by every child span.
 */
struct FontSignature {
  std::string fontFamily = {};
  float renderFontSize = 0.0f;
  int fontWeight = 400;
  bool italic = false;
  bool oblique = false;
  float letterSpacing = std::nanf("");
  float lineHeight = std::nanf("");

  bool equals(const FontSignature& other) const {
    if (fontFamily != other.fontFamily) return false;
    if (renderFontSize != other.renderFontSize) return false;
    if (fontWeight != other.fontWeight) return false;
    if (italic != other.italic) return false;
    if (oblique != other.oblique) return false;
    if (!FloatEqNaN(letterSpacing, other.letterSpacing)) return false;
    if (!FloatEqNaN(lineHeight, other.lineHeight)) return false;
    return true;
  }

 private:
  static bool FloatEqNaN(float a, float b) {
    return (std::isnan(a) && std::isnan(b)) || a == b;
  }
};

/**
 * Extracts the FontSignature from a Text node.
 */
FontSignature SignatureOf(const Text* text);

/**
 * Returns the font family the export should name for a Text. When the authored family resolves in
 * the document's font config the authored name is kept; otherwise it returns the family the shaper
 * actually fell back to, so the browser does not substitute a different face than the native
 * renderer (on macOS a missing CJK family falls back to Noto Sans SC in tgfx while Chromium would
 * pick Songti or PingFang for the same CSS).
 * @param text the Text node to resolve.
 * @param layoutContext the export's layout context; null keeps the authored family.
 */
std::string ResolvedFontFamily(const Text* text, LayoutContext* layoutContext);

/**
 * Scans a Layer's direct children for Text nodes that render as HTML <span> elements and
 * returns their uniform FontSignature if all of them share the same signature. Returns an
 * empty (default-constructed) FontSignature when the children have no Text nodes, when the
 * signatures differ, or when any Text renders as SVG instead of HTML.
 *
 * Nested Layers are not penetrated (they decide hoisting independently). Group and TextBox
 * children are penetrated — their inner Text elements participate in the signature comparison.
 */
FontSignature CollectUniformSignature(const std::vector<Element*>& contents);

/**
 * Same as above, resolving each Text's emitted family through the layout context so a hoisted
 * layer font names the family the native renderer actually used.
 */
FontSignature CollectUniformSignature(const std::vector<Element*>& contents,
                                      LayoutContext* layoutContext);

/**
 * Converts a FontSignature into a CSS declaration string (e.g. "font-family:'Arial';font-size:16px").
 * Properties with default values (fontWeight 400, non-italic, letterSpacing 0, NaN lineHeight) are
 * omitted. The output order is fixed for deterministic deduplication in Phase 2.
 */
std::string FontSignatureToCss(const FontSignature& sig);

/**
 * Escapes a font-family value for safe emission inside a CSS declaration wrapped in single
 * quotes. Implementation lives in pagx/utils/ExporterUtils.h so the SVG exporter shares the
 * same definition; the declaration is re-exported here for the html call sites that already
 * include FontSignature.h. Backslash-escapes single quotes and backslashes, and strips
 * characters that would allow escaping the CSS context (';', '}', '<', '>') or control
 * characters. The returned string is intended to be used as the content between single quotes
 * in "font-family:'<escaped>'". Empty input yields an empty output.
 */
std::string EscapeCssFontFamily(const std::string& family);

}  // namespace pagx
