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

#include "pagx/html/animation/HTMLAnimationTextCss.h"
#include <cmath>
#include <string>
#include "pagx/SystemFonts.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"
#include "pagx/html/animation/HTMLAnimationCssParts.h"
#include "pagx/html/animation/HTMLAnimationTiming.h"
#include "pagx/nodes/Text.h"
#include "pagx/utils/StringParser.h"
#include "tgfx/core/Font.h"

namespace pagx {
namespace html_animation {

namespace {

using pag::RadiansToDegrees;

// tgfx fakes italic by shearing the chosen face with Matrix::postSkew(ITALIC_SKEW = -0.2, 0) about
// the baseline, so the CSS equivalent is a skew of atan(0.2) pivoting on that same baseline.
float FauxItalicSkewDegrees() {
  return RadiansToDegrees(std::atan(-0.2f));
}

// Distance from the top of the span's line box down to its baseline. HTMLWriterText sizes that box
// so the browser baseline lands on PAGX's row; the shear has to pivot there, not at the box bottom.
bool TextBaselineOffset(const Text* text, float* offset) {
  auto typeface = SystemFonts::ResolveTypeface(text->fontFamily, text->fontStyle);
  if (typeface == nullptr) {
    return false;
  }
  tgfx::Font font(typeface, text->renderFontSize());
  auto metrics = font.getMetrics();
#ifdef __APPLE__
  // Same substitution adjustment the static span applies (GetTextLayoutMetrics): Chromium and
  // Safari raise the ascent of Helvetica/Times/Courier by 15% of (ascent + descent), and the
  // faux-italic shear axis has to sit on the baseline the span actually gets.
  if (auto appleTypeface = font.getTypeface(); appleTypeface != nullptr) {
    auto family = appleTypeface->fontFamily();
    if (family == "Helvetica" || family == "Times" || family == "Courier") {
      float roundedAscent = roundf(fabsf(metrics.ascent));
      float roundedDescent = roundf(metrics.descent);
      metrics.ascent -= floorf((roundedAscent + roundedDescent) * 0.15f + 0.5f);
    }
  }
#endif
  auto ascent = fabsf(metrics.ascent);
  auto descent = metrics.descent;
  auto leading = std::max(0.0f, metrics.leading);
  auto metricsHeight = ascent + descent + leading;
  if (metricsHeight <= 0.0f) {
    return false;
  }
  auto lineBox = roundf(metricsHeight);
  if (text->text.find('\n') == std::string::npos) {
    // Single line: the static span uses the height that already puts the baseline on PAGX's row.
    auto halfLeading = (lineBox - metricsHeight) / 2;
    *offset = roundf((halfLeading + ascent) * (lineBox / metricsHeight));
  } else {
    // Multi-line: the box is PAGX's line advance, so the first baseline is half-leading + ascent.
    *offset = (lineBox - (roundf(ascent) + roundf(descent))) / 2 + roundf(ascent);
  }
  return true;
}

}  // namespace

// Text shaping channels that map to a CSS property are emitted on the span itself. Only font size
// and letter spacing are bound: CSS interpolates them while re-laying out the text, which is what
// the runtime does when it reshapes. That holds for the short single-line labels this is used for;
// text content, font family and font style would need a step swap and stay static.
void EmitTextCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet, Frame t,
                        std::string& decls) {
  if (chSet.fontSizeCh == nullptr && chSet.letterSpacingCh == nullptr) {
    return;
  }
  const Text* text = nullptr;
  if (bundle.primaryHost != nullptr && bundle.primaryHost->nodeType() == NodeType::Text) {
    text = static_cast<const Text*>(bundle.primaryHost);
  }
  if (chSet.fontSizeCh != nullptr) {
    float size = EvalFloatChannel(chSet.fontSizeCh, t, text != nullptr ? text->fontSize : 0.0f,
                                  chSet.frameRate);
    AppendCssDecl(decls, "font-size", CssFloatToString(size) + "px");
    // The line box is what puts the glyphs on PAGX's baseline, and it scales with the font: leaving
    // it at the authored size makes a growing font drift off its row.
    if (text != nullptr) {
      bool singleLine = text->text.find('\n') == std::string::npos;
      float lineHeight = TextLineHeightForCSS(text->fontFamily, text->fontStyle, size, singleLine);
      if (lineHeight > 0.0f) {
        AppendCssDecl(decls, "line-height", CssFloatToString(lineHeight) + "px");
      }
    }
  }
  if (chSet.letterSpacingCh != nullptr) {
    float spacing = EvalFloatChannel(chSet.letterSpacingCh, t,
                                     text != nullptr ? text->letterSpacing : 0.0f, chSet.frameRate);
    AppendCssDecl(decls, "letter-spacing", CssFloatToString(spacing) + "px");
  }
}

void EmitTextShapeCssAtFrame(const DomTargetBundle& bundle, const BundleChannelSet& chSet, Frame t,
                             bool wantsStepped, std::string& decls) {
  const Text* animatedText =
      (bundle.primaryHost != nullptr && bundle.primaryHost->nodeType() == NodeType::Text)
          ? static_cast<const Text*>(bundle.primaryHost)
          : nullptr;
  if (animatedText != nullptr && chSet.fauxItalicCh != nullptr) {
    // A synthetic italic shears the glyph; `font-style: italic` would swap the face instead
    // (measured 0.84 vs 0.93). Both the angle and the pivot have to match tgfx's postSkew about
    // the baseline, otherwise the glyphs slide sideways as they tilt.
    bool italic = EvalBoolChannel(chSet.fauxItalicCh, t, animatedText->fauxItalic, chSet.frameRate);
    AppendCssDecl(
        decls, "transform",
        italic ? "skewX(" + CssFloatToString(FauxItalicSkewDegrees()) + "deg)" : "skewX(0deg)");
    if (!italic && chSet.fontStyleCh == nullptr) {
      // The static span chose `font-style: italic` because the document authored `fauxItalic`, and a
      // keyframe that only resets `transform` leaves the italic face behind: the glyph stays slanted
      // (and shears again on any frame that still applies the skew). Put the real face back.
      auto authoredProps = ParseFontStyleToCSS(animatedText->fontStyle);
      AppendCssDecl(
          decls, "font-style",
          authoredProps.italic ? "italic" : (authoredProps.oblique ? "oblique" : "normal"));
    }
    float baselineOffset = 0.0f;
    if (italic && TextBaselineOffset(animatedText, &baselineOffset)) {
      AppendCssDecl(decls, "transform-origin", "0px " + CssFloatToString(baselineOffset) + "px");
    } else {
      AppendCssDecl(decls, "transform-origin", "left bottom");
    }
  }
  if (animatedText != nullptr && chSet.fontFamilyCh != nullptr) {
    std::string family =
        EvalStringChannel(chSet.fontFamilyCh, t, animatedText->fontFamily, chSet.frameRate);
    // Same escaping the static path uses: a font name may legitimately contain a quote, and an
    // untrusted one must not be able to close the CSS string or the `<style>` raw-text element.
    AppendCssDecl(decls, "font-family", "'" + EscapeCssFontFamily(family) + "'");
  }
  if (animatedText != nullptr && chSet.fontStyleCh != nullptr) {
    // Same mapping the static text path uses: a simplified bold/normal split dropped the weights it
    // already handles (Light 300, Medium 500, SemiBold 600, Black 900) and flattened Oblique into
    // italic, so an animated fontStyle disagreed with the same face rendered statically.
    std::string style =
        EvalStringChannel(chSet.fontStyleCh, t, animatedText->fontStyle, chSet.frameRate);
    auto fontProps = ParseFontStyleToCSS(style);
    AppendCssDecl(decls, "font-weight", fontProps.weightString());
    AppendCssDecl(decls, "font-style",
                  fontProps.italic ? "italic" : (fontProps.oblique ? "oblique" : "normal"));
  }
  if (wantsStepped && animatedText != nullptr && chSet.fauxBoldCh != nullptr) {
    auto* text = animatedText;
    bool bold = EvalBoolChannel(chSet.fauxBoldCh, t, text->fauxBold, chSet.frameRate);
    // PAGX emboldens by stroking the outline, so the CSS stroke must use PAGX's stroke width
    // rather than an eyeballed constant: a measured 0.09em is almost 3x too wide for large sizes.
    float size =
        chSet.fontSizeCh != nullptr
            ? EvalFloatChannel(chSet.fontSizeCh, t, text->renderFontSize(), chSet.frameRate)
            : text->renderFontSize();
    float width = bold ? FauxBoldStrokeWidth(size) : 0.0f;
    if (chSet.hasFauxBoldBaseWidth) {
      // The span also paints a real Stroke: the emulation thickens that outline instead of owning
      // the width, so no stop can erase it. An animated stroke width still wins, because this
      // stepped rule is emitted before the continuous one in the animation list.
      width += chSet.fauxBoldBaseWidth;
    }
    // The emulated width rides the same registered variable as a real Stroke's width: both paint the
    // one CSS property, so the rule that comes later has to stay the winner.
    AppendCssDecl(decls, TEXT_STROKE_WIDTH_VAR, CssFloatToString(width) + "px");
  }
}

}  // namespace html_animation
}  // namespace pagx
