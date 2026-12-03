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
//  license is distributed on license is any kind, either express or implied. see the license for
//  details.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/html/FontSignature.h"
#include "pagx/LayoutContext.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/nodes/Element.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/utils/StringParser.h"

namespace pagx {

FontSignature SignatureOf(const Text* text) {
  FontSignature sig = {};
  sig.fontFamily = text->fontFamily;
  sig.renderFontSize = text->renderFontSize();
  auto fontProps = ParseFontStyleToCSS(text->fontStyle);
  sig.fontWeight = fontProps.weight;
  sig.italic = fontProps.italic;
  sig.oblique = fontProps.oblique;
  sig.letterSpacing = text->letterSpacing;
  // sig.lineHeight stays at default NaN — the per-glyph fontLineHeight source was removed.
  return sig;
}

// Font size the last layout pass actually used for a Text. Legacy typesetting shrinks the box
// text to fit, so hoisting the authored size from Text::renderFontSize() would make every span in
// the layer inherit a size the layout never used.
static float LayoutFontSizeOfBoxText(const TextBox* textBox, const Text* text) {
  if (textBox->typesetting != Typesetting::Legacy) {
    return 0.0f;
  }
  return text->layoutFontSize();
}

static FontSignature SignatureOfText(const Text* text, float layoutFontSize,
                                     LayoutContext* layoutContext) {
  auto sig = SignatureOf(text);
  if (layoutFontSize > 0.0f) {
    sig.renderFontSize = layoutFontSize;
  }
  sig.fontFamily = ResolvedFontFamily(text, layoutContext);
  return sig;
}

std::string ResolvedFontFamily(const Text* text, LayoutContext* layoutContext) {
  if (layoutContext == nullptr) {
    return text->fontFamily;
  }
  // Name the typeface the shaper starts with. When the authored family resolved it is the same
  // name; when it did not, the browser would otherwise substitute a different face than the
  // native renderer, and this family lets its per-character fallback start from the same place.
  auto resolved = text->layoutFontFamily();
  return resolved.empty() ? text->fontFamily : resolved;
}

FontSignature CollectUniformSignature(const std::vector<Element*>& contents) {
  return CollectUniformSignature(contents, nullptr);
}

FontSignature CollectUniformSignature(const std::vector<Element*>& contents,
                                      LayoutContext* layoutContext) {
  std::vector<const Text*> texts = {};
  // Parallel to texts: the laid-out font size for legacy box text, 0 for every other Text.
  std::vector<float> layoutFontSizes = {};
  for (auto* element : contents) {
    auto type = element->nodeType();
    if (type == NodeType::Text) {
      auto text = static_cast<const Text*>(element);
      // Text with pre-shaped glyph runs renders as SVG, not HTML <span>.
      if (!text->glyphRuns.empty()) {
        return {};
      }
      texts.push_back(text);
      layoutFontSizes.push_back(0.0f);
    } else if (type == NodeType::Group) {
      // Group is not a Layer — it renders inside the same Layer <div>, so its Text
      // nodes participate in the same CSS inheritance scope and must be included.
      auto grp = static_cast<const Group*>(element);
      for (auto* ge : grp->elements) {
        if (ge->nodeType() == NodeType::Text) {
          auto text = static_cast<const Text*>(ge);
          if (!text->glyphRuns.empty()) {
            return {};
          }
          texts.push_back(text);
          layoutFontSizes.push_back(0.0f);
        }
      }
    } else if (type == NodeType::TextBox) {
      auto tb = static_cast<const TextBox*>(element);
      if (tb->elements.empty()) {
        continue;
      }
      for (auto* child : tb->elements) {
        auto ct = child->nodeType();
        if (ct == NodeType::Text) {
          auto text = static_cast<const Text*>(child);
          if (!text->glyphRuns.empty()) {
            return {};
          }
          texts.push_back(text);
          layoutFontSizes.push_back(LayoutFontSizeOfBoxText(tb, text));
        } else if (ct == NodeType::Group) {
          auto grp = static_cast<const Group*>(child);
          for (auto* ge : grp->elements) {
            if (ge->nodeType() == NodeType::Text) {
              auto text = static_cast<const Text*>(ge);
              if (!text->glyphRuns.empty()) {
                return {};
              }
              texts.push_back(text);
              layoutFontSizes.push_back(LayoutFontSizeOfBoxText(tb, text));
            }
          }
        }
      }
    }
    // Nested Layer children are not penetrated — they decide hoisting independently.
  }

  if (texts.empty()) {
    return {};
  }

  auto sig = SignatureOfText(texts[0], layoutFontSizes[0], layoutContext);
  for (size_t i = 1; i < texts.size(); i++) {
    if (!sig.equals(SignatureOfText(texts[i], layoutFontSizes[i], layoutContext))) {
      return {};
    }
  }
  return sig;
}

// EscapeCssFontFamily moved to pagx/utils/ExporterUtils.h so SVGExporter can share the same
// implementation. The declaration in FontSignature.h re-exports the symbol from the utils
// header for backwards compatibility with html/* call sites.

std::string FontSignatureToCss(const FontSignature& sig) {
  std::string css;
  if (!sig.fontFamily.empty()) {
    css += "font-family:'" + EscapeCssFontFamily(sig.fontFamily) + "'";
  }
  if (sig.renderFontSize > 0) {
    if (!css.empty()) css += ';';
    css += "font-size:" + CssFloatToString(sig.renderFontSize) + "px";
  }
  if (sig.fontWeight != 400) {
    if (!css.empty()) css += ';';
    css += "font-weight:" +
           std::string(sig.fontWeight == 700 ? "bold" : std::to_string(sig.fontWeight).c_str());
  }
  if (sig.italic) {
    if (!css.empty()) css += ';';
    css += "font-style:italic";
  } else if (sig.oblique) {
    if (!css.empty()) css += ';';
    css += "font-style:oblique";
  }
  if (!std::isnan(sig.letterSpacing) && sig.letterSpacing != 0.0f) {
    if (!css.empty()) css += ';';
    css += "letter-spacing:" + CssFloatToString(sig.letterSpacing) + "px";
  }
  if (!std::isnan(sig.lineHeight) && sig.lineHeight > 0) {
    if (!css.empty()) css += ';';
    css += "line-height:" + CssFloatToString(sig.lineHeight) + "px";
  }
  return css;
}

}  // namespace pagx
