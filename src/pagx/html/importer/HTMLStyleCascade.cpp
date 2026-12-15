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

#include "pagx/html/importer/HTMLStyleCascade.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>
#include "base/utils/MathUtil.h"
#include "pagx/html/importer/HTMLAnimationBuilder.h"
#include "pagx/html/importer/HTMLCssCascade.h"
#include "pagx/html/importer/HTMLDetail.h"
#include "pagx/html/importer/HTMLDiagnosticSink.h"
#include "pagx/html/importer/HTMLTransform3D.h"
#include "pagx/html/importer/HTMLValueParser.h"
#include "pagx/utils/CSSFontStyle.h"
#include "pagx/utils/StringParser.h"
#include "pagx/xml/XMLDOM.h"

namespace pagx {

using namespace pagx::html;

namespace {

// The element's effective `background-image`: the longhand, or the `background` shorthand when
// that carries a gradient (the only shorthand form PAGX can paint). `none` declares no image but
// is a non-empty computed value, so it folds to empty here — every downstream "does this element
// have a background image?" decision, including the `background-clip: text` redirect, treats the
// two alike, and a literal "none" would otherwise be painted as an image or block the
// solid-colour channel.
std::string LookupEffectiveBackgroundImage(
    const std::unordered_map<std::string, std::string>& props) {
  std::string bgImage = LookupProperty(props, "background-image");
  if (ToLower(Trim(bgImage)) == "none") {
    return {};
  }
  if (bgImage.empty()) {
    const std::string& shorthand = LookupProperty(props, "background");
    if (!shorthand.empty() && ToLower(shorthand).find("gradient") != std::string::npos) {
      return shorthand;
    }
  }
  return bgImage;
}

// CSS edge-overlap scaling: when the sum of two border radii exceeds the box edge they
// share, every radius shrinks by the smallest factor that keeps every edge within bounds.
// `scale` carries the running minimum across all four edges.
void ClampBorderRadiusScale(float sum, float edge, float& scale) {
  if (sum > edge && sum > 0.0f) {
    float fe = edge / sum;
    if (fe < scale) scale = fe;
  }
}

// Parses a CSS 1-4 token px shorthand (used by `padding` and `margin`). Each whitespace-separated
// token is resolved through `parseAbsoluteLengthPx`; tokens that fail to parse are reported with
// `propName` and skipped (the corresponding slot stays at the shorthand-expansion default of 0).
// Returns false when no usable token survived; otherwise fills `out` via `ExpandFourSideShorthand`.
bool ParsePxShorthandTokens(const std::string& raw, const char* propName,
                            HTMLValueParser& valueParser, HTMLDiagnosticSink& diagnostics,
                            FourSidedValue& out) {
  auto tokens = SplitTopLevelWhitespace(raw);
  std::vector<float> nums;
  nums.reserve(tokens.size());
  for (auto& t : tokens) {
    float v = valueParser.parseAbsoluteLengthPx(t);
    if (std::isnan(v)) {
      diagnostics.warn(std::string("html: invalid ") + propName + " token '" + t + "'");
      continue;
    }
    nums.push_back(v);
  }
  if (nums.empty()) return false;
  out = ExpandFourSideShorthand(nums);
  return true;
}

}  // namespace

HTMLStyleCascade::HTMLStyleCascade(HTMLDiagnosticSink& sink, HTMLValueParser& valueParser)
    : _diagnostics(sink), _valueParser(valueParser) {
}

void HTMLStyleCascade::setFontFallbackSink(FontFallbackThunk thunk, void* userData) {
  _fontFallbackThunk = thunk;
  _fontFallbackUserData = userData;
}

void HTMLStyleCascade::setFontAvailabilitySink(FontAvailabilityThunk thunk, void* userData) {
  _fontAvailabilityThunk = thunk;
  _fontAvailabilityUserData = userData;
}

void HTMLStyleCascade::setFontFaceNameSink(FontFaceNameThunk thunk, void* userData) {
  _fontFaceNameThunk = thunk;
  _fontFaceNameUserData = userData;
}

void HTMLStyleCascade::markFontFaceUsable(size_t index) {
  if (index >= _fontFaces.size()) {
    return;
  }
  // Only the descriptors selection reads are kept: a source may be a multi-megabyte base64 data
  // URI, and copying one per usable face would hold it twice for the whole parse.
  html::CssFontFaceRule face = {};
  face.family = _fontFaces[index].family;
  face.weight = _fontFaces[index].weight;
  face.style = _fontFaces[index].style;
  _usableFontFaces.push_back(std::move(face));
}

void HTMLStyleCascade::applyFontFaceSelection(HTMLInheritedStyle& out) {
  if (_usableFontFaces.empty() || out.primaryFontFamily.empty()) {
    return;
  }
  html::CssFontFaceMatch match = {};
  if (!html::SelectFontFace(_usableFontFaces, out.primaryFontFamily, out.fontRequest, match)) {
    return;
  }
  // The label names what the text renders with: the heavier of the request and the face's weight —
  // a request lighter than the only face is lifted to it, while a heavier request is kept because a
  // browser synthesises bold on top of a Regular-only family. An upright request takes the face's
  // own slant (a family that only ships an italic face renders italic), while a slanted request
  // keeps the authored slant: `fauxItalic` asks the renderer to synthesise it when the family has
  // no slanted face. The width stays at 100% because a `@font-face` rule declares no width
  // descriptor, so the label never names a width the loaded file may not provide.
  CSSFontStyle label = {};
  label.weight = std::max(out.fontRequest.weight, match.style.weight);
  label.slant = out.fauxItalic ? out.fontRequest.slant : match.style.slant;
  out.fontStyleName = FontStyleRequestName(label);
}

void HTMLStyleCascade::applyFontFaceNames(HTMLInheritedStyle& out,
                                          const HTMLInheritedStyle& parent) {
  if (out.primaryFontFamily.empty()) {
    return;
  }
  applyFontFaceSelection(out);
  if (_fontFaceNameThunk == nullptr) {
    return;
  }
  // The parent already resolved this exact request — same family, same width, slant and weight —
  // so its names are the answer here too. Comparing the request rather than the style label keeps a
  // child that changes only the weight from inheriting the face its parent selected.
  if (out.primaryFontFamily == parent.primaryFontFamily &&
      out.fontRequest.weight == parent.fontRequest.weight &&
      out.fontRequest.width == parent.fontRequest.width &&
      out.fontRequest.slant == parent.fontRequest.slant) {
    out.fontStyleName = parent.fontStyleName;
    return;
  }
  _fontFaceNameThunk(_fontFaceNameUserData, out.primaryFontFamily, out.fontStyleName,
                     out.fontRequest);
}

std::string HTMLStyleCascade::selectPrimaryFontFamily(
    const std::vector<std::string>& authoredFamilies,
    const std::vector<std::string>& genericFamilies, const std::string& fallback) {
  if (_fontAvailabilityThunk == nullptr) {
    return fallback;
  }
  // An authored family always outranks a generic: `system-ui, ..., "PingFang SC", ..., sans-serif`
  // must not collapse to whatever face the import platform treats as its UI or default sans
  // ("Helvetica" on macOS, "DejaVu Sans" on Linux) — that name need not exist on the consuming
  // machine and hides every later CSS fallback. The generic wins only when no authored family is
  // installed here, which is what the CSS cascade does, since the generic sits at the tail of the
  // stack. Within a group the first resolvable family wins, so a leading family the renderer would
  // silently substitute (a hidden system font such as "SF Mono") is skipped in favour of a later
  // one that does resolve (e.g. "Menlo" for a `monospace` stack).
  for (const auto& family : authoredFamilies) {
    if (_fontAvailabilityThunk(_fontAvailabilityUserData, family)) {
      return family;
    }
  }
  for (const auto& family : genericFamilies) {
    if (_fontAvailabilityThunk(_fontAvailabilityUserData, family)) {
      return family;
    }
  }
  return fallback;
}

void HTMLStyleCascade::collectStyles(const std::shared_ptr<DOMNode>& head) {
  auto child = head->getFirstChild();
  while (child) {
    if (child->type == DOMNodeType::Element) {
      if (child->name == "style") {
        parseStyleBlock(child);
      } else if (child->name != "title" && child->name != "meta" && child->name != "link") {
        _diagnostics.warn("html: element '<" + child->name +
                          ">' inside <head> is not allowed; skipped");
      } else if (child->name == "link") {
        auto* rel = child->findAttribute("rel");
        if (rel && ToLower(Trim(*rel)) == "stylesheet") {
          _diagnostics.warn("html: external <link rel=\"stylesheet\"> is not supported; ignored");
        }
        // Other <link> uses (preconnect/icon/etc.) are silently ignored.
      }
    }
    child = child->getNextSibling();
  }
}

void HTMLStyleCascade::parseStyleBlock(const std::shared_ptr<DOMNode>& styleNode) {
  // The text content is stored as a child Text node whose `name` field carries the text.
  auto textChild = styleNode->getFirstChild();
  if (!textChild || textChild->type != DOMNodeType::Text) {
    return;
  }
  std::vector<std::string> droppedAtRules;
  std::vector<CssKeyframesRule> keyframesRules;
  std::vector<CssFontFaceRule> fontFaceRules;
  auto rules = TokenizeStyleSheet(textChild->name, droppedAtRules, keyframesRules, fontFaceRules);
  for (auto& at : droppedAtRules) {
    _diagnostics.warn("html: at-rule '" + at + "' not supported in <style>; dropped");
  }
  // Keep `@keyframes` so the animation builder can map them onto PAGX animations (see §13).
  for (auto& kf : keyframesRules) {
    _keyframes[kf.name] = std::move(kf);
  }
  for (auto& fontFace : fontFaceRules) {
    _fontFaces.push_back(std::move(fontFace));
  }
  for (auto& rule : rules) {
    if (rule.declarations.empty()) continue;
    auto selectors = SplitTopLevelCommas(rule.selectors);
    for (auto& rawSel : selectors) {
      std::string sel = Trim(rawSel);
      if (sel.empty()) continue;
      ParsedSelector parsed = ClassifySelector(sel);
      if (parsed.kind == SelectorKind::Universal) {
        _diagnostics.warn(
            "html: universal selector '*' not allowed in <style>; declarations dropped");
        continue;
      }
      // Parse each rule's declarations once at <style> collection time so per-element
      // resolution can copy the resulting PropertyMap instead of re-parsing the same string.
      if (parsed.kind == SelectorKind::Class) {
        ParseStyleString(rule.declarations, _classRules[parsed.key]);
        continue;
      }
      if (parsed.kind == SelectorKind::Element) {
        ParseStyleString(rule.declarations, _elementRules[parsed.key]);
        continue;
      }
      _diagnostics.warn("html: unsupported selector '" + sel +
                        "' in <style>; declarations dropped");
    }
  }
}

void HTMLStyleCascade::mergeClassRules(const std::string& classAttribute, PropertyMap& out) {
  size_t p = 0;
  const auto& s = classAttribute;
  while (p < s.size()) {
    while (p < s.size() && std::isspace(static_cast<unsigned char>(s[p]))) p++;
    if (p >= s.size()) break;
    size_t e = p;
    while (e < s.size() && !std::isspace(static_cast<unsigned char>(s[e]))) e++;
    auto it = _classRules.find(s.substr(p, e - p));
    if (it != _classRules.end()) {
      // Last writer wins, matching the inline-style cascade order.
      for (const auto& kv : it->second) {
        out[kv.first] = kv.second;
      }
    }
    p = e;
  }
}

const HTMLStyleCascade::PropertyMap& HTMLStyleCascade::getResolvedStyle(
    const std::shared_ptr<DOMNode>& node) {
  auto it = _resolvedCache.find(node.get());
  if (it != _resolvedCache.end()) {
    return it->second;
  }
  auto& slot = _resolvedCache[node.get()];

  // Priority: element defaults -> element rules from <style> -> class rules -> inline.
  const auto& tagDefaults = ParsedElementDefaults();
  auto tagIt = tagDefaults.find(node->name);
  if (tagIt != tagDefaults.end()) {
    for (const auto& kv : tagIt->second) {
      slot[kv.first] = kv.second;
    }
  }
  auto elemRuleIt = _elementRules.find(node->name);
  if (elemRuleIt != _elementRules.end()) {
    for (const auto& kv : elemRuleIt->second) {
      slot[kv.first] = kv.second;
    }
  }
  auto* classAttr = node->findAttribute("class");
  if (classAttr) {
    mergeClassRules(*classAttr, slot);
  }
  auto* styleAttr = node->findAttribute("style");
  if (styleAttr) {
    ParseStyleString(*styleAttr, slot);
  }
  return slot;
}

std::string HTMLStyleCascade::getStyleProperty(const std::shared_ptr<DOMNode>& node,
                                               const std::string& property,
                                               const std::string& fallback) {
  const auto& props = getResolvedStyle(node);
  auto it = props.find(property);
  if (it != props.end()) return it->second;
  return fallback;
}

bool HTMLStyleCascade::applyFontReplacement(HTMLInheritedStyle& style) {
  if (_fontReplacements.empty()) return false;
  auto families = html::ParseFontFamilyTokens(style.fontFamily);
  for (auto& family : families) family = ToLower(family);
  auto cssWeight = ToLower(style.fontWeight);
  float weight = cssWeight.empty() || cssWeight == "normal" ? 400
                 : cssWeight == "bold"                      ? 700
                                       : std::strtof(cssWeight.c_str(), nullptr);
  auto slant = ToLower(style.fontStyle);
  slant = slant.find("oblique") == 0 ? "oblique" : slant == "italic" ? "italic" : "normal";
  for (const auto& replacement : _fontReplacements) {
    if (weight != replacement.weight || slant != replacement.style) continue;
    auto expected = html::ParseFontFamilyTokens(replacement.families);
    for (auto& family : expected) family = ToLower(family);
    if (families != expected) continue;
    style.primaryFontFamily = replacement.targetFamily;
    style.fontStyleName = replacement.targetStyle;
    style.fauxBold = false;
    style.fauxItalic = false;
    return true;
  }
  return false;
}

HTMLInheritedStyle HTMLStyleCascade::resolveInheritedStyle(const std::shared_ptr<DOMNode>& element,
                                                           const HTMLInheritedStyle& parent,
                                                           bool recordFontFallbacks) {
  HTMLInheritedStyle out = parent;
  // `perspective` applies to direct children only, so it never travels with the inherited bag; the
  // parent re-applies it on the bag it hands to its own children.
  out.parentCamera.distancePx = 0.0f;
  out.parentCamera.localOrigin.x = NAN;
  out.parentCamera.localOrigin.y = NAN;
  const auto& props = getResolvedStyle(element);
  auto color = props.count("color") ? ToLower(Trim(props.at("color"))) : std::string();
  if (!color.empty() && color != "inherit" && color != "unset" && color != "currentcolor") {
    out.color = color == "initial" ? HTML_DEFAULT_TEXT_COLOR : props.at("color");
    out.colorOwner = nullptr;
  }
  if ((props.count("animation") || props.count("animation-name")) &&
      HTMLAnimationBuilder::AnimatesTextColor(props, _keyframes)) {
    out.colorOwner = element.get();
  }
  CopyProperty(props, "font-family", out.fontFamily);
  // A replacement may have changed the parent's resolved family without changing its CSS.
  // Rebuild from source CSS so an unmatched child cannot inherit the mapped family.
  if (!_fontReplacements.empty() || out.fontFamily != parent.fontFamily ||
      (parent.fontFamilyChain.empty() && !out.fontFamily.empty())) {
    out.fontFamilyChain.clear();
    out.primaryFontFamily.clear();
    // Families the page named, and the faces its generic keywords map to, kept apart so the
    // primary pick below can prefer the former.
    std::vector<std::string> authoredFamilies = {};
    std::vector<std::string> genericFamilies = {};
    auto tokens = html::ParseFontFamilyTokens(out.fontFamily);
    for (auto& token : tokens) {
      auto classified = html::ClassifyFontFamilyToken(token);
      if (classified.resolved.empty()) {
        // Recognised generic with no concrete mapping on this platform (cursive,
        // fantasy, ...). Drop with a single diagnostic so a stack like
        // `cursive, "Foo"` still falls through to "Foo".
        _diagnostics.warn("html: font-family generic '" + token +
                          "' not mapped on this platform; dropped");
        continue;
      }
      out.fontFamilyChain.push_back(classified.resolved);
      if (classified.isGeneric) {
        genericFamilies.push_back(classified.resolved);
      } else {
        authoredFamilies.push_back(classified.resolved);
      }
    }
    if (!out.fontFamilyChain.empty()) {
      out.primaryFontFamily =
          selectPrimaryFontFamily(authoredFamilies, genericFamilies, out.fontFamilyChain.front());
    }
    if (recordFontFallbacks && _fontFallbackThunk) {
      _fontFallbackThunk(_fontFallbackUserData, out.fontFamilyChain);
    }
  }
  CopyProperty(props, "font-size", out.fontSize);
  CopyProperty(props, "font-weight", out.fontWeight);
  CopyProperty(props, "font-style", out.fontStyle);
  CopyProperty(props, "font-stretch", out.fontStretch);
  // These are inherited properties. Resolve CSS-wide keywords before parsing the numeric
  // request, including explicit `inherit` on an inline run inside a condensed parent.
  for (auto field : {&HTMLInheritedStyle::fontWeight, &HTMLInheritedStyle::fontStyle,
                     &HTMLInheritedStyle::fontStretch}) {
    auto& value = out.*field;
    auto keyword = ToLower(Trim(value));
    if (keyword == "inherit" || keyword == "unset") value = parent.*field;
    else if (keyword == "initial" || keyword == "revert")
      value.clear();
  }
  CopyProperty(props, "letter-spacing", out.letterSpacing);
  CopyProperty(props, "line-height", out.lineHeight);
  CopyProperty(props, "text-align", out.textAlign);
  CopyProperty(props, "text-decoration", out.textDecoration);
  CopyProperty(props, "text-decoration-color", out.textDecorationColor);
  CopyProperty(props, "white-space", out.whiteSpace);
  CopyProperty(props, "writing-mode", out.writingMode);
  // Propagate the glyph fill from the nearest clip-to-text ancestor. Both `textFillImage` and
  // `textFillSolid` already inherit the parent's values via `out = parent`; we only override
  // when this element itself sets `background-clip: text`. Such an element's own background
  // paints its glyphs, so it replaces the inherited fill of the other channel and outranks
  // `color` — CSS inherits a transparent text-fill-color through the subtree, leaving the
  // clipped background as the only glyph paint.
  std::string ownBgImage = LookupEffectiveBackgroundImage(props);
  if (LookupLowerTrimmed(props, "background-clip") == "text") {
    if (!ownBgImage.empty() && ToLower(ownBgImage).find("gradient") != std::string::npos) {
      out.textFillImage = ownBgImage;
      out.textFillSolidSet = false;
    } else if (ownBgImage.empty()) {
      // The solid-colour half of the same technique. A fully transparent colour carries no
      // paint, so it keeps the box path untouched rather than blanking the text.
      Color background = {};
      if (resolveBackgroundColor(props, &background) && background.alpha > 0.0f) {
        out.textFillSolid = background;
        out.textFillSolidSet = true;
        out.textFillImage.clear();
      }
    }
  }
  // Split the CSS font-weight / font-style request into the real-face style label PAGX Text
  // resolves plus the synthetic (faux) italic axis the renderer may emboss on top. Both axes are
  // written as real-face keywords (Bold / SemiBold / Italic / Medium Italic ...) so the renderer
  // resolves the authored face when it is installed or embedded. If that face is unavailable,
  // normal font lookup fallback applies without faux bold. Italic additionally keeps a faux flag
  // so an oblique slant survives when the styled italic face is unavailable; text layout drops
  // the flag when the resolved typeface already provides a real italic face.
  FontStyleSynthesis fontSynthesis = ResolveFontStyleSynthesis(out.fontWeight, out.fontStyle);
  // Relative weights are resolved once, against the parent's computed value.
  if (out.fontWeight == "bolder" || out.fontWeight == "lighter") {
    auto weight = parent.fontRequest.weight;
    double resolved = out.fontWeight == "bolder" ? (weight < 350   ? 400
                                                    : weight < 550 ? 700
                                                    : weight < 900 ? 900
                                                                   : weight)
                                                 : (weight < 100   ? weight
                                                    : weight < 550 ? 100
                                                    : weight < 750 ? 400
                                                                   : 700);
    out.fontWeight = std::to_string(resolved);
  }
  out.fontRequest = ParseCSSFontStyle(out.fontWeight, out.fontStyle, out.fontStretch);
  out.fontStyleName = FontStyleRequestName(out.fontRequest);
  out.fauxBold = fontSynthesis.fauxBold;
  out.fauxItalic = out.fontRequest.slant != CSSFontSlant::Normal;
  // A caller-supplied replacement is authoritative: its target family/style is what the document
  // must carry, so the platform face lookup is skipped for the element it matched. An <svg> root
  // keeps the lookup so its own font stack still resolves against the platform.
  if (ToLower(element->name) == "svg" || !applyFontReplacement(out)) {
    applyFontFaceNames(out, parent);
  }

  static const char* TextDisallowed[] = {"text-transform", "text-indent",  "word-spacing",
                                         "unicode-bidi",   "font-variant", "font"};
  for (const auto* prop : TextDisallowed) {
    if (!LookupProperty(props, prop).empty()) {
      _diagnostics.warn(std::string("html: ") + prop + " not supported; ignored");
    }
  }
  std::string textOverflow = LookupLowerTrimmed(props, "text-overflow");
  if (textOverflow == "ellipsis") {
    _diagnostics.warn("html: text-overflow: ellipsis is not implemented in PAGX");
  }

  // Refresh the pre-resolved numeric forms so text-leaf conversion can read them directly
  // without re-parsing strings for every fragment.
  if (out.fontSize.empty()) {
    out.fontSizePx = HTML_DEFAULT_FONT_SIZE;
  } else {
    float fontSizePx = _valueParser.parseAbsoluteLengthPx(out.fontSize);
    if (std::isnan(fontSizePx) || fontSizePx <= 0) fontSizePx = HTML_DEFAULT_FONT_SIZE;
    out.fontSizePx = fontSizePx;
  }
  if (out.letterSpacing.empty()) {
    out.letterSpacingPx = 0.0f;
  } else {
    float ls = _valueParser.parseAbsoluteLengthPx(out.letterSpacing);
    out.letterSpacingPx = std::isnan(ls) ? 0.0f : ls;
  }
  out.resolvedTextColor =
      _valueParser.parseColor(out.color.empty() ? std::string(HTML_DEFAULT_TEXT_COLOR) : out.color);
  resolveTextStroke(props, out);
  return out;
}

void HTMLStyleCascade::resolveTextStroke(const PropertyMap& props, HTMLInheritedStyle& out) {
  // CSS `-webkit-text-stroke` is `<line-width> || <color>`. Chromium's snapshot emits the
  // shorthand (`-webkit-text-stroke`); hand-authored subset HTML may use the two longhands
  // instead. Prefer the shorthand, then fall back to the longhands. A missing / zero / invalid
  // width leaves `textStrokeWidthPx` at NaN so the text-leaf builder emits no Stroke. The colour
  // token is optional and defaults to the resolved text colour, matching CSS.
  out.textStrokeWidthPx = NAN;
  out.textStrokeColor = out.resolvedTextColor;

  std::string widthToken;
  std::string colorToken;
  const std::string& shorthand = LookupProperty(props, "-webkit-text-stroke");
  if (!shorthand.empty()) {
    for (const auto& token : SplitTopLevelWhitespace(shorthand)) {
      float w = _valueParser.parseAbsoluteLengthPx(token);
      if (!std::isnan(w)) {
        widthToken = token;
      } else {
        colorToken = token;
      }
    }
  } else {
    widthToken = LookupProperty(props, "-webkit-text-stroke-width");
    colorToken = LookupProperty(props, "-webkit-text-stroke-color");
  }

  if (widthToken.empty()) return;
  float width = _valueParser.parseAbsoluteLengthPx(widthToken);
  if (std::isnan(width) || width <= 0.0f) return;
  out.textStrokeWidthPx = width;
  if (!colorToken.empty()) {
    out.textStrokeColor = _valueParser.parseColor(colorToken);
  }
}

HTMLTransformReference HTMLStyleCascade::getTransformReferenceSize(
    const std::shared_ptr<DOMNode>& element) {
  const auto& props = getResolvedStyle(element);
  // Only the px / percentage split is needed here. `parseBoxSizing` is skipped on purpose: it emits
  // the `box-sizing` / min-max / aspect-ratio diagnostics, which would otherwise be reported twice
  // because `computeBoxAttributes` already ran it for this element.
  HTMLTransformReference reference = {};
  float widthPct = NAN;
  float heightPct = NAN;
  ParseSizingDimension(LookupProperty(props, "width"), reference.widthPx, widthPct);
  ParseSizingDimension(LookupProperty(props, "height"), reference.heightPx, heightPct);
  if (element->name != "svg") {
    return reference;
  }
  if (std::isnan(reference.widthPx) && std::isnan(widthPct)) {
    const auto* attribute = element->findAttribute("width");
    if (attribute != nullptr) {
      reference.widthPx = _valueParser.parseAbsoluteLengthPx(*attribute);
    }
  }
  if (std::isnan(reference.heightPx) && std::isnan(heightPct)) {
    const auto* attribute = element->findAttribute("height");
    if (attribute != nullptr) {
      reference.heightPx = _valueParser.parseAbsoluteLengthPx(*attribute);
    }
  }
  return reference;
}

HTMLBoxAttributes HTMLStyleCascade::computeBoxAttributes(const std::shared_ptr<DOMNode>& element) {
  HTMLBoxAttributes box = {};
  const auto& props = getResolvedStyle(element);
  const std::string elementName = element->name;
  parseBoxSizing(box, props);
  if (element->name == "svg") {
    // SVG geometry attributes are presentation attributes. CSS wins, including an explicit
    // auto/zero value; otherwise the viewport must size the HTML host before layout runs.
    if (LookupProperty(props, "width").empty()) {
      auto* width = element->findAttribute("width");
      if (width != nullptr) ParseSizingDimension(*width, box.widthPx, box.widthPct);
    }
    if (LookupProperty(props, "height").empty()) {
      auto* height = element->findAttribute("height");
      if (height != nullptr) ParseSizingDimension(*height, box.heightPx, box.heightPct);
    }
    auto* viewBoxAttr = element->findAttribute("viewBox");
    auto viewBox = viewBoxAttr == nullptr ? std::vector<float>{} : ParseFloatList(*viewBoxAttr);
    if (viewBox.size() == 4 && viewBox[2] > 0 && viewBox[3] > 0) {
      bool autoWidth = std::isnan(box.widthPx) && std::isnan(box.widthPct);
      bool autoHeight = std::isnan(box.heightPx) && std::isnan(box.heightPct);
      if (autoWidth && !std::isnan(box.heightPx)) {
        box.widthPx = box.heightPx * viewBox[2] / viewBox[3];
      } else if (autoHeight && !std::isnan(box.widthPx)) {
        box.heightPx = box.widthPx * viewBox[3] / viewBox[2];
      }
    }
  }
  // Resolve the pivot / camera reference box once, before the intrinsic-width marker clears the
  // measured size, so `transform-origin` and `perspective-origin` share one reference box.
  const auto reference = getTransformReferenceSize(element);
  // html-snapshot keeps Chromium's measured width in CSS while flex inference runs, then marks
  // boxes whose source `width:auto` was genuinely content-sized. Consume that internal marker
  // only at Layer construction time so inference can still use the measured child geometry.
  // The marker is deliberately exact and private; arbitrary author data-* attributes retain
  // their normal customData behaviour.
  const auto* intrinsicWidth = element->findAttribute("data-pagx-intrinsic-width");
  if (intrinsicWidth != nullptr) {
    auto mode = ToLower(Trim(*intrinsicWidth));
    if (mode == "true" || mode == "center") {
      box.widthPx = NAN;
      box.widthPct = NAN;
    }
  }
  parseBoxPositioning(box, props);
  parseBoxLayout(box, props);
  parseBoxVisuals(box, props,
                  element->name == "img" && (std::isnan(box.widthPx) || std::isnan(box.heightPx)));
  parseBoxTransform(box, props, elementName, reference.widthPx, reference.heightPx);
  return box;
}

void HTMLStyleCascade::parseBoxSizing(HTMLBoxAttributes& box, const PropertyMap& props) {
  ParseSizingDimension(LookupProperty(props, "width"), box.widthPx, box.widthPct);
  ParseSizingDimension(LookupProperty(props, "height"), box.heightPx, box.heightPct);
  std::string boxSizing = LookupLowerTrimmed(props, "box-sizing");
  if (!boxSizing.empty() && boxSizing != "border-box") {
    _diagnostics.warn("html: box-sizing: " + boxSizing + " not supported; treated as border-box");
  }
  static const char* SizingDisallowed[] = {"min-width", "min-height", "max-width", "max-height",
                                           "aspect-ratio"};
  for (const auto* prop : SizingDisallowed) {
    if (!LookupProperty(props, prop).empty()) {
      _diagnostics.warn(std::string("html: ") + prop + " not supported; ignored");
    }
  }
}

void HTMLStyleCascade::parseBoxPositioning(HTMLBoxAttributes& box, const PropertyMap& props) {
  std::string pos = LookupLowerTrimmed(props, "position");
  if (pos == "absolute") {
    box.absolute = true;
  } else if (!pos.empty() && pos != "static") {
    _diagnostics.warn("html: position: " + pos + " not supported; downgraded to absolute");
    box.absolute = true;
  }
  if (!box.absolute) return;
  struct OffsetField {
    const char* propName;
    float HTMLBoxAttributes::*field;
  };
  static const OffsetField OffsetFields[] = {{"left", &HTMLBoxAttributes::leftPx},
                                             {"right", &HTMLBoxAttributes::rightPx},
                                             {"top", &HTMLBoxAttributes::topPx},
                                             {"bottom", &HTMLBoxAttributes::bottomPx}};
  for (const auto& f : OffsetFields) {
    const std::string& raw = LookupProperty(props, f.propName);
    if (!raw.empty()) box.*(f.field) = _valueParser.parseAbsoluteLengthPx(raw);
  }
}

void HTMLStyleCascade::applyMarginLonghand(const PropertyMap& props, const char* propName,
                                           float& outPx) {
  const std::string& v = LookupProperty(props, propName);
  if (v.empty()) return;
  float n = _valueParser.parseAbsoluteLengthPx(v);
  if (std::isnan(n)) {
    _diagnostics.warn(std::string("html: invalid ") + propName + " value '" + v + "'");
    return;
  }
  outPx = n;
}

void HTMLStyleCascade::parseBoxLayout(HTMLBoxAttributes& box, const PropertyMap& props) {
  std::string disp = LookupLowerTrimmed(props, "display");
  if (disp == "flex") {
    box.displayFlex = true;
  } else if (!disp.empty() && disp != "block" && disp != "inline" && disp != "inline-block") {
    _diagnostics.warn("html: display: " + disp + " not supported; ignored");
  } else if (disp == "inline-block") {
    _diagnostics.warn("html: display: inline-block not supported; treated as block");
  }
  std::string fd = LookupLowerTrimmed(props, "flex-direction");
  if (fd == "column" || fd == "column-reverse") {
    box.flexRow = false;
    if (fd == "column-reverse") {
      _diagnostics.warn("html: flex-direction: column-reverse not supported");
    }
  } else if (fd == "row-reverse") {
    _diagnostics.warn("html: flex-direction: row-reverse not supported");
  }
  // CSS resolves `flex-direction` against the writing mode: `row` runs along the inline axis and
  // `column` along the block axis. Under a vertical writing mode the inline axis is vertical and
  // the block axis is horizontal, so the flex main axis is rotated 90° from the horizontal-writing
  // default. PAGX's LayoutMode is purely geometric (Horizontal = left-to-right, Vertical =
  // top-to-bottom) and has no writing-mode notion, so fold the rotation in here: `box.flexRow`
  // henceforth means "main axis is geometrically horizontal". Without this a `flex-direction:
  // column` + `vertical-rl` container (the canonical centred vertical-text idiom) would map to
  // LayoutMode::Vertical and apply justify-content along the wrong axis, leaving the column flush
  // against an edge instead of centred across the box.
  std::string wm = LookupLowerTrimmed(props, "writing-mode");
  if (wm == "vertical-rl" || wm == "vertical-lr") {
    box.flexRow = !box.flexRow;
  }
  const std::string& gap = LookupProperty(props, "gap");
  if (!gap.empty()) {
    box.gapPx = _valueParser.parseAbsoluteLengthPx(gap);
    box.gapSet = !std::isnan(box.gapPx);
    if (!box.gapSet) box.gapPx = 0;
  }
  const std::string& padding = LookupProperty(props, "padding");
  if (!padding.empty()) {
    FourSidedValue p = {};
    if (ParsePxShorthandTokens(padding, "padding", _valueParser, _diagnostics, p)) {
      box.padding.top = p.top;
      box.padding.right = p.right;
      box.padding.bottom = p.bottom;
      box.padding.left = p.left;
      box.paddingSet = true;
    }
  }
  std::string ai = LookupLowerTrimmed(props, "align-items");
  if (!ai.empty()) box.alignItems = ai;
  std::string jc = LookupLowerTrimmed(props, "justify-content");
  if (!jc.empty()) box.justifyContent = jc;
  const std::string& flex = LookupProperty(props, "flex");
  if (!flex.empty()) {
    float v = 0.0f;
    if (ParseScalarFloat(flex, v) && v >= 0) {
      box.flexGrow = v;
      box.flexGrowSet = true;
    } else {
      _diagnostics.warn("html: flex shorthand '" + flex + "' not supported beyond 'flex: N'");
    }
  }
  if (!LookupProperty(props, "flex-wrap").empty()) {
    _diagnostics.warn("html: flex-wrap not supported; ignored");
  }
  static const char* LayoutDisallowed[] = {"flex-grow", "flex-shrink",   "flex-basis", "float",
                                           "order",     "align-content", "align-self", "direction"};
  for (const auto* prop : LayoutDisallowed) {
    if (!LookupProperty(props, prop).empty()) {
      _diagnostics.warn(std::string("html: ") + prop + " not supported; ignored");
    }
  }
  parseBoxMargin(box, props);
  if (!LookupProperty(props, "grid-template-columns").empty()) {
    _diagnostics.warn("html: grid layout not supported");
  }
  if (!LookupProperty(props, "grid-template-rows").empty()) {
    _diagnostics.warn("html: grid layout not supported");
  }
}

void HTMLStyleCascade::parseBoxMargin(HTMLBoxAttributes& box, const PropertyMap& props) {
  if (LookupProperty(props, "margin").empty() && LookupProperty(props, "margin-top").empty() &&
      LookupProperty(props, "margin-right").empty() &&
      LookupProperty(props, "margin-bottom").empty() &&
      LookupProperty(props, "margin-left").empty()) {
    return;
  }
  // CSS `margin` shorthand: 1-4 length tokens (T / TB,RL / T,RL,B / T,R,B,L). Longhands
  // override individual sides after the shorthand expansion. The subset transformer has
  // already normalised every accepted unit to plain px, so any token that fails to parse
  // here is malformed input and is reported and skipped (the corresponding side stays at
  // its default 0). Resulting per-side values are routed onto positioning / padding by
  // `wrapForMargin` at apply time — PAGX has no margin field on Layer / LayoutNode.
  const std::string& margin = LookupProperty(props, "margin");
  if (!margin.empty()) {
    FourSidedValue m = {};
    if (ParsePxShorthandTokens(margin, "margin", _valueParser, _diagnostics, m)) {
      box.marginTopPx = m.top;
      box.marginRightPx = m.right;
      box.marginBottomPx = m.bottom;
      box.marginLeftPx = m.left;
    }
  }
  applyMarginLonghand(props, "margin-top", box.marginTopPx);
  applyMarginLonghand(props, "margin-right", box.marginRightPx);
  applyMarginLonghand(props, "margin-bottom", box.marginBottomPx);
  applyMarginLonghand(props, "margin-left", box.marginLeftPx);
}

bool HTMLStyleCascade::resolveBackgroundColor(const PropertyMap& props, Color* out) {
  std::string bgColor = LookupProperty(props, "background-color");
  if (bgColor.empty()) {
    bgColor = LookupProperty(props, "background");  // accept shorthand if it's color-only
  }
  // `parseColor` accepts hex, named colors, and `rgb()/rgba()` literals. We only need to bail
  // out when the value is actually a non-color shorthand (gradient / url-image).
  if (bgColor.empty() || bgColor.find("gradient") != std::string::npos ||
      bgColor.find("url(") != std::string::npos) {
    return false;
  }
  *out = _valueParser.parseColor(bgColor);
  return true;
}

void HTMLStyleCascade::parseBoxVisuals(HTMLBoxAttributes& box, const PropertyMap& props,
                                       bool deferBorderRadius) {
  if (resolveBackgroundColor(props, &box.backgroundColor)) {
    box.backgroundColorSet = true;
  }
  std::string bgImage = LookupEffectiveBackgroundImage(props);
  if (!bgImage.empty()) {
    box.backgroundImage = bgImage;
  }
  if (!bgImage.empty()) {
    box.backgroundSize = LookupLowerTrimmed(props, "background-size");
    box.backgroundRepeat = LookupLowerTrimmed(props, "background-repeat");
    box.backgroundPosition = LookupLowerTrimmed(props, "background-position");
    box.backgroundOrigin = LookupLowerTrimmed(props, "background-origin");
  }
  // `background-blend-mode` blends the element's background layers among themselves. Kept
  // lower-cased so the keyword comparison in applyBackgroundFill is case-insensitive; `normal`
  // is treated as "no blending" there.
  box.backgroundBlendMode = LookupLowerTrimmed(props, "background-blend-mode");
  // `background-clip: text` routes the gradient onto descendant text fills. Any other
  // non-empty list carries per-layer box clips (`padding-box`, comma-separated in CSS layer
  // order) — kept raw so `applyBackgroundFill` can rebuild each layer with its own inset
  // geometry (gradient borders). The subset transformer has already dropped all-default
  // `border-box` lists, so a non-`text` value here always contains at least one
  // `padding-box` / `content-box` layer.
  std::string bgClip = LookupLowerTrimmed(props, "background-clip");
  if (bgClip == "text") {
    box.backgroundClipText = true;
  } else if (!bgClip.empty()) {
    box.backgroundClip = bgClip;
  }

  const std::string& br = LookupProperty(props, "border-radius");
  if (!br.empty() && !deferBorderRadius) {
    parseBorderRadius(box, props);
  }

  const std::string& border = LookupProperty(props, "border");
  if (!border.empty()) {
    parseBorder(box, border);
  }

  box.boxShadow = LookupProperty(props, "box-shadow");
  box.filter = LookupProperty(props, "filter");
  box.backdropFilter = LookupProperty(props, "backdrop-filter");

  // Alpha / luminance mask descriptors. `mask-image` is kept raw (the `url(data:...)` wrapper is
  // stripped at apply time); the rest are lower-cased so keyword comparisons are case-insensitive.
  box.maskImage = LookupProperty(props, "mask-image");
  box.maskMode = LookupLowerTrimmed(props, "mask-mode");
  box.maskSize = LookupLowerTrimmed(props, "mask-size");
  box.maskPosition = LookupLowerTrimmed(props, "mask-position");
  box.maskRepeat = LookupLowerTrimmed(props, "mask-repeat");
  // `clip-path: url(#id)` reference, kept raw so the apply-side can extract the id.
  box.clipPathRef = LookupProperty(props, "clip-path");

  const std::string& op = LookupProperty(props, "opacity");
  if (!op.empty()) {
    char* end = nullptr;
    float v = std::strtof(op.c_str(), &end);
    if (end != op.c_str()) {
      box.opacity = std::max(0.0f, std::min(1.0f, v));
      box.opacitySet = true;
    }
  }
  box.mixBlendMode = LookupLowerTrimmed(props, "mix-blend-mode");
  const auto isolation = LookupLowerTrimmed(props, "isolation");
  if (isolation == "isolate") {
    box.isolate = true;
  } else if (!isolation.empty() && isolation != "auto") {
    _diagnostics.warn("html: unsupported isolation '" + isolation + "'");
  }

  // CSS `overflow` takes one or two values (`<x> <y>`) and clips the box whenever either axis is
  // not `visible` (the other axis computes to `auto` and still clips), so every clipping axis
  // folds into PAGX's single `Layer.clipToBounds` flag. `hidden` / `clip` clip without implying
  // any scrolling and map silently; `auto` / `scroll` / `overlay` also clip but lose a scroll
  // affordance PAGX cannot model, so they keep a diagnostic. Chromium emits the two-value form
  // for per-axis CSS (`overflow-x: auto; overflow-y: hidden` → `overflow: auto hidden`);
  // comparing against the whole string would drop the clip and let off-screen content bleed in —
  // carousel clones parked at a negative offset are the common case.
  std::string overflow = LookupLowerTrimmed(props, "overflow");
  if (!overflow.empty()) {
    bool clips = false;
    bool silent = true;
    for (const auto& token : SplitTopLevelWhitespace(overflow)) {
      if (token == "visible") {
        continue;
      }
      if (token == "hidden" || token == "clip") {
        clips = true;
      } else if (token == "auto" || token == "scroll" || token == "overlay") {
        clips = true;
        silent = false;
      } else {
        silent = false;
      }
    }
    box.clipOverflow = clips;
    if (!silent) {
      _diagnostics.warn("html: overflow: " + overflow + " not fully supported");
    }
  }

  box.objectFit = LookupLowerTrimmed(props, "object-fit");
  if (!box.objectFit.empty() && box.objectFit != "fill" && box.objectFit != "contain" &&
      box.objectFit != "cover" && box.objectFit != "none" && box.objectFit != "scale-down") {
    _diagnostics.warn("html: unsupported object-fit '" + box.objectFit + "'; using fill");
    box.objectFit.clear();
  }
  auto objectPosition = LookupLowerTrimmed(props, "object-position");
  if (!objectPosition.empty() &&
      !ParseHTMLCSSPosition(objectPosition, _valueParser, box.objectPosition)) {
    _diagnostics.warn("html: unsupported object-position '" + objectPosition + "'; using center");
  }

  static const char* VisualsDisallowed[] = {"outline"};
  for (const auto* prop : VisualsDisallowed) {
    if (!LookupProperty(props, prop).empty()) {
      _diagnostics.warn(std::string("html: ") + prop + " not supported; ignored");
    }
  }
}

void HTMLStyleCascade::parseBoxTransform(HTMLBoxAttributes& box, const PropertyMap& props,
                                         const std::string& elementName, float referenceWidthPx,
                                         float referenceHeightPx) {
  // CSS `perspective` on this element projects its children. The value rides on the box so the parser
  // context can hand it to the camera wrapper layer (`wrapInCameraLayer`); nothing is multiplied into
  // a child pose. `perspective-origin` is resolved against the same reference box and kept together
  // with the distance, so the independent camera wrapper layer can express the parent projection.
  const std::string perspective = LookupLowerTrimmed(props, "perspective");
  if (!perspective.empty() && perspective != "none") {
    const float distance = _valueParser.parseAbsoluteLengthPx(perspective);
    if (std::isfinite(distance) && distance >= 0.0f) {
      // CSS Transforms 2 §Perspective: values below 1px "must be treated as 1px for rendering
      // purposes", the same rule `perspective()` follows, so `perspective: 0` is a 1px camera and
      // only `none` disables the projection.
      box.camera.distancePx = distance < 1.0f ? 1.0f : distance;
    } else {
      _diagnostics.warn("html: perspective '" + perspective +
                        "' must be a non-negative length; ignored");
    }
  }
  if (box.camera.distancePx > 0.0f) {
    // CSS projects about `perspective-origin`, which defaults to the centre of the declaring box.
    const std::string authored = Trim(LookupProperty(props, "perspective-origin"));
    const std::string origin = authored.empty() ? std::string("50% 50%") : authored;
    const auto resolved =
        ResolveTransformOrigin(origin, referenceWidthPx, referenceHeightPx, _valueParser);
    if (!resolved.valid) {
      _diagnostics.warn("html: perspective-origin '" + origin + "' on <" + elementName +
                        "> is not a valid CSS position; using the default 50% 50%");
    }
    if (resolved.resolved) {
      box.camera.localOrigin.x = resolved.point.x;
      box.camera.localOrigin.y = resolved.point.y;
    } else {
      // The default vanishing point is the box centre, which needs an absolute box size. Without it
      // the projection cannot be placed, and the camera is dropped for this box's children instead
      // of being projected about a guessed point; say so where the declaration is resolved.
      _diagnostics.warn("html: perspective-origin '" + origin + "' on <" + elementName +
                        "> has no absolute box size; the vanishing point cannot be resolved, so "
                        "this perspective is not applied to the children");
    }
  }

  box.preserve3D = ToLower(Trim(LookupProperty(props, "transform-style"))) == "preserve-3d";
  const std::string transform = Trim(LookupProperty(props, "transform"));
  Matrix3D pose = {};
  if (!ParseCssTransformList(transform, _valueParser, _diagnostics, &pose, referenceWidthPx,
                             referenceHeightPx)) {
    return;
  }
  // `valid` means "this element has a pose of its own", not "the `transform` property was
  // declared": an exact identity (`none`, a computed `matrix(1,0,0,1,0,0)`, `rotate(0deg)`,
  // `scale(1)`) leaves nothing to apply, so the box keeps `valid = false` and no pose reaches the
  // layer; a parent camera still reaches it as the wrapper layer above it. The pivot is skipped with
  // it: an origin cannot change a transform that is not there. A flat but non-identity pose
  // (`scale(0)`) stays `valid`, or the `scale(0)` fix would lose the pose it exists to keep.
  if (pose.isIdentity()) {
    return;
  }
  const std::string originValue = Trim(LookupProperty(props, "transform-origin"));
  const HTMLTransformReference reference = {referenceWidthPx, referenceHeightPx};
  // Provisional: the layer resolves the same value with the final box size and reports diagnostics
  // there, so this pass must not repeat them (an em origin used to warn twice).
  const HTMLElementAnchor anchor =
      ResolveElementAnchor(originValue, reference, nullptr, _valueParser, /*quiet=*/true);
  HTMLTransform parsed = {};
  parsed.valid = true;
  parsed.pose = pose;
  parsed.originValue = originValue;
  parsed.reference = reference;
  // A percentage / keyword origin only resolves against a laid-out box, which does not exist yet: the
  // layer builder finishes the shared fallback chain and reports the case where even that fails (see
  // `HTMLLayerBuilder::applyBoxTransform`). A value that is not a CSS `<position>` at all is wrong
  // regardless of the box, so it is reported here.
  if (!anchor.valid) {
    _diagnostics.warn("html: transform-origin '" + originValue + "' on <" + elementName +
                      "> is not a valid CSS position; using the default 50% 50%");
  }
  // CSS conjugates `transform-origin` across the whole function list, so an authored `perspective()`
  // is conjugated with it; PAGX can only conjugate the affine part through `anchor`. The projection
  // centre therefore moves by `originZ` and cannot be reproduced — say so instead of approximating.
  if (std::fabs(anchor.depth) > 0.0f &&
      ToLower(transform).find("perspective(") != std::string::npos) {
    _diagnostics.warn("html: transform '" + transform + "' on <" + elementName +
                      "> combines an authored perspective() with a 3D transform-origin; the "
                      "projection centre cannot be reproduced because PAGX conjugates only the "
                      "affine part of the pivot");
  }
  box.transform = parsed;
}

// Resolves one axis of a `border-radius` value (the horizontal radii before the optional '/',
// or the vertical radii after it) into four per-corner pixel values in TL/TR/BR/BL order.
// `axisLengthPx` is the box dimension that percentage tokens resolve against (width for the
// horizontal axis, height for the vertical axis). Returns false when any token is invalid or a
// percentage appears without a fixed px size on that axis, recording a diagnostic; on success the
// four corners are written to `out`.
static bool ResolveBorderRadiusAxis(const std::vector<std::string>& tokens, float axisLengthPx,
                                    HTMLValueParser& valueParser, HTMLDiagnosticSink& diagnostics,
                                    FourSidedValue& out) {
  std::vector<float> nums;
  nums.reserve(tokens.size());
  for (auto& t : tokens) {
    std::string trimmed = Trim(t);
    if (trimmed.empty()) {
      continue;
    }
    float v = NAN;
    if (trimmed.back() == '%') {
      float fraction = NAN;
      if (!ParseCssPercentage(trimmed, fraction)) {
        diagnostics.warn("html: invalid border-radius token '" + t + "'");
        return false;
      }
      if (std::isnan(axisLengthPx)) {
        diagnostics.warn("html: percentage border-radius '" + t +
                         "' requires fixed px width/height on the same element; ignored");
        return false;
      }
      v = fraction * axisLengthPx;
    } else {
      v = valueParser.parseAbsoluteLengthPx(trimmed);
      if (std::isnan(v)) {
        diagnostics.warn("html: invalid border-radius token '" + t + "'");
        return false;
      }
    }
    nums.push_back(std::max(v, 0.0f));
  }
  if (nums.empty()) {
    return false;
  }
  out = ExpandFourSideShorthand(nums);
  return true;
}

void HTMLStyleCascade::resolveUsedBoxSize(HTMLBoxAttributes& box,
                                          const std::shared_ptr<DOMNode>& element, float width,
                                          float height) {
  box.widthPx = width;
  box.heightPx = height;
  const auto& props = getResolvedStyle(element);
  if (!LookupProperty(props, "border-radius").empty()) parseBorderRadius(box, props);
}

void HTMLStyleCascade::parseBorderRadius(HTMLBoxAttributes& box, const PropertyMap& props) {
  // CSS `border-radius` shorthand accepts up to 4 lengths or percentages (top-left,
  // top-right, bottom-right, bottom-left), with an optional '/' separating horizontal
  // and vertical radii for elliptical corners. PAGX has two shapes that can carry the
  // result — `Ellipse` (a center+size oval) and `Rectangle` (single uniform `roundness`):
  //   - ellipse case: when every corner's horizontal radius equals half the box width and
  //     every corner's vertical radius equals half the box height, the rounded rectangle
  //     degenerates into an inscribed ellipse. This covers the canonical `border-radius: 50%`
  //     (on both square and non-square boxes) and the explicit `50% / 50%` form, and is the
  //     only configuration in which PAGX can represent a true two-axis radius. Marked with
  //     `borderRadiusEllipse` so the layer builder emits an `Ellipse`.
  //   - elliptical form (containing '/') that is NOT a full ellipse: PAGX has no per-axis
  //     corner-radius primitive, so warn and drop the value.
  //   - 1-4 length / percentage tokens: expand to per-corner (TL, TR, BR, BL). When all four
  //     resolved values are equal the layer builder emits a `Rectangle` with that uniform
  //     `roundness`; when they differ it synthesises a `Path` tracing the rounded outline so
  //     the "single rounded corner" patterns used as corner decorations (e.g. Tailwind
  //     `rounded-bl-full`) round-trip exactly.
  //   - percentage tokens in the non-ellipse single-axis path resolve per corner against
  //     `min(widthPx, heightPx)`. Percentages on elements without fixed px sizes are dropped
  //     with a warning, and the affected corner stays at 0.
  const std::string& br = LookupProperty(props, "border-radius");

  // Split the optional '/' into horizontal and vertical token groups; without a '/' the vertical
  // radii mirror the horizontal ones. Detect the inscribed-ellipse case first, before collapsing
  // to the single-axis representation that loses the per-axis radii.
  auto slashPos = br.find('/');
  std::string hPart = slashPos == std::string::npos ? br : br.substr(0, slashPos);
  std::string vPart = slashPos == std::string::npos ? br : br.substr(slashPos + 1);
  auto hTokens = SplitTopLevelWhitespace(hPart);
  auto vTokens = SplitTopLevelWhitespace(vPart);
  if (!std::isnan(box.widthPx) && !std::isnan(box.heightPx) && box.widthPx > 0 &&
      box.heightPx > 0) {
    FourSidedValue h{};
    FourSidedValue v{};
    if (ResolveBorderRadiusAxis(hTokens, box.widthPx, _valueParser, _diagnostics, h) &&
        ResolveBorderRadiusAxis(vTokens, box.heightPx, _valueParser, _diagnostics, v)) {
      float halfW = box.widthPx * 0.5f;
      float halfH = box.heightPx * 0.5f;
      bool hIsHalf = pag::FloatNearlyEqual(h.top, halfW) && pag::FloatNearlyEqual(h.right, halfW) &&
                     pag::FloatNearlyEqual(h.bottom, halfW) && pag::FloatNearlyEqual(h.left, halfW);
      bool vIsHalf = pag::FloatNearlyEqual(v.top, halfH) && pag::FloatNearlyEqual(v.right, halfH) &&
                     pag::FloatNearlyEqual(v.bottom, halfH) && pag::FloatNearlyEqual(v.left, halfH);
      if (hIsHalf && vIsHalf) {
        box.borderRadiusTLPx = halfW;
        box.borderRadiusTRPx = halfW;
        box.borderRadiusBRPx = halfW;
        box.borderRadiusBLPx = halfW;
        box.borderRadiusUniform = true;
        box.borderRadiusEllipse = true;
        box.borderRadiusSet = true;
        return;
      }
    }
  }

  if (slashPos != std::string::npos) {
    _diagnostics.warn("html: elliptical border-radius '" + br +
                      "' not supported by PAGX Rectangle; ignored");
    return;
  }
  auto tokens = hTokens;
  std::vector<float> nums;
  nums.reserve(tokens.size());
  for (auto& t : tokens) {
    std::string trimmed = Trim(t);
    float v = NAN;
    if (!trimmed.empty() && trimmed.back() == '%') {
      float fraction = NAN;
      if (!ParseCssPercentage(trimmed, fraction)) {
        _diagnostics.warn("html: invalid border-radius token '" + t + "'");
        continue;
      }
      if (std::isnan(box.widthPx) || std::isnan(box.heightPx)) {
        _diagnostics.warn("html: percentage border-radius '" + t +
                          "' requires fixed px width/height on the same element; ignored");
        continue;
      }
      v = fraction * std::min(box.widthPx, box.heightPx);
    } else {
      v = _valueParser.parseAbsoluteLengthPx(trimmed);
      if (std::isnan(v)) {
        _diagnostics.warn("html: invalid border-radius token '" + t + "'");
        continue;
      }
    }
    nums.push_back(v);
  }
  if (nums.empty()) {
    return;
  }

  // CSS shorthand expansion. We tolerate the irregular 0/empty-token case by padding with 0s
  // so a malformed input doesn't lose unrelated corner data. Slot mapping for `border-radius`
  // is top-left / top-right / bottom-right / bottom-left.
  FourSidedValue rs = ExpandFourSideShorthand(nums);
  float tl = std::max(rs.top, 0.0f);
  float tr = std::max(rs.right, 0.0f);
  float brad = std::max(rs.bottom, 0.0f);
  float bl = std::max(rs.left, 0.0f);

  // CSS edge-overlap clamp: shrink all radii uniformly so the sum of the two radii on any
  // edge never exceeds that edge's length. Pre-clamp values like `9999px` collapse to the
  // box dimension here (so `rounded-bl-full` on a 380x380 box yields BL=380, not 9999).
  if (!std::isnan(box.widthPx) && !std::isnan(box.heightPx) && box.widthPx > 0 &&
      box.heightPx > 0) {
    float scale = 1.0f;
    ClampBorderRadiusScale(tl + tr, box.widthPx, scale);
    ClampBorderRadiusScale(bl + brad, box.widthPx, scale);
    ClampBorderRadiusScale(tl + bl, box.heightPx, scale);
    ClampBorderRadiusScale(tr + brad, box.heightPx, scale);
    if (scale < 1.0f) {
      tl *= scale;
      tr *= scale;
      brad *= scale;
      bl *= scale;
    }
  }
  box.borderRadiusTLPx = tl;
  box.borderRadiusTRPx = tr;
  box.borderRadiusBRPx = brad;
  box.borderRadiusBLPx = bl;
  box.borderRadiusUniform = (tl == tr) && (tr == brad) && (brad == bl);
  // Mirror the legacy behaviour: any successfully parsed border-radius (even all zeros)
  // marks the box as "carrying border-radius styling". Downstream `hasBackgroundVisuals`
  // uses this to decide whether the layer needs a background geometry; emitting a
  // `Rectangle roundness=0` for an all-zero shorthand is harmless and keeps the legacy
  // tests stable.
  box.borderRadiusSet = true;
}

void HTMLStyleCascade::parseBorder(HTMLBoxAttributes& box, const std::string& border) {
  auto tokens = SplitTopLevelWhitespace(border);
  // Collect candidate colour tokens — anything that's not a width / known style keyword.
  // Take the FIRST candidate as the border colour and warn on any subsequent ones so the
  // author notices `border: 1px solid red blue`-style mistakes (previously the second
  // colour silently overwrote the first).
  std::string colorToken;
  bool sawExtraColor = false;
  for (auto& t : tokens) {
    float w = _valueParser.parseAbsoluteLengthPx(t);
    if (!std::isnan(w)) {
      box.borderWidthPx = w;
      continue;
    }
    std::string lt = ToLower(t);
    if (lt == "solid" || lt == "none") continue;
    if (lt == "dashed") {
      box.borderStyle = BorderStyle::Dashed;
      continue;
    }
    if (lt == "dotted") {
      box.borderStyle = BorderStyle::Dotted;
      continue;
    }
    if (lt == "double" || lt == "groove" || lt == "ridge" || lt == "inset" || lt == "outset") {
      _diagnostics.warn("html: border style '" + lt + "' not supported; treated as solid");
      continue;
    }
    if (colorToken.empty()) {
      colorToken = t;
    } else {
      sawExtraColor = true;
    }
  }
  if (sawExtraColor) {
    _diagnostics.warn("html: border value '" + border +
                      "' has multiple colour tokens; first one used");
  }
  if (!colorToken.empty()) {
    box.borderColor = _valueParser.parseColor(colorToken);
  }
  box.borderSet = box.borderWidthPx > 0;
}

}  // namespace pagx
