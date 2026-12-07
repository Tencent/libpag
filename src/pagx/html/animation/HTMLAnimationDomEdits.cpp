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

#include "pagx/html/animation/HTMLAnimationDomEdits.h"
#include <algorithm>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>
#include "pagx/html/animation/HTMLAnimationCssParts.h"
#include "pagx/html/animation/HTMLAnimationDomIndex.h"

namespace pagx {
namespace html_animation {

namespace {

// Rewrites the width of a span's text stroke declarations so they read the animated variable, keeping
// the authored width as its fallback. The width cannot ride on the `-webkit-text-stroke` shorthand's
// own animation: Chromium treats `-webkit-text-stroke-width` as non-interpolable and steps it at the
// midpoint. A separate longhand declaration would not work either: the style extractor hoists
// declarations into class rules by value, and a class carrying the shorthand (which resets the width)
// would win over the longhand. Every declaration is bound because a span can carry both the real
// Stroke and the faux-bold emulation, and each writes the same property.
bool BindTextStrokeWidthVars(std::string& style) {
  static const std::string strokeProp = "-webkit-text-stroke:";
  bool bound = false;
  size_t pos = style.find(strokeProp);
  while (pos != std::string::npos) {
    size_t widthStart = pos + strokeProp.size();
    size_t widthEnd = style.find(' ', widthStart);
    if (widthEnd == std::string::npos) {
      return bound;
    }
    std::string fallback = style.substr(widthStart, widthEnd - widthStart);
    style.replace(widthStart, widthEnd - widthStart,
                  std::string("var(") + kTextStrokeWidthVar + ", " + fallback + ")");
    bound = true;
    size_t colorEnd = style.find(';', widthEnd);
    pos = style.find(strokeProp, colorEnd == std::string::npos ? style.size() : colorEnd);
  }
  return bound;
}

// Builds the opening tag text with the animation declarations added to its style attribute. A tag
// without a style attribute gets one after its last attribute. `tagStr` is the opening tag without
// its closing '>', so the new attribute goes at the end, or before the '/' of a self-closing tag.
std::string BuildWovenTag(const std::string& tagStr, const std::string& animDecl,
                          const std::string& baseDecl, bool needsZeroTransformOrigin,
                          bool consumesTextStrokeWidthVar, bool fauxBoldStrokeWidth) {
  std::string woven = tagStr;
  size_t stylePos = woven.find(" style=\"");
  if (stylePos != std::string::npos) {
    size_t valStart = stylePos + 8;
    size_t valEnd = woven.find('"', valStart);
    if (valEnd != std::string::npos) {
      std::string styleVal = woven.substr(valStart, valEnd - valStart);
      if (needsZeroTransformOrigin && styleVal.find("transform-origin:") == std::string::npos) {
        if (!styleVal.empty() && styleVal.back() != ';') {
          styleVal += ';';
        }
        styleVal += "transform-origin:0 0";
      }
      if (consumesTextStrokeWidthVar) {
        bool bound = BindTextStrokeWidthVars(styleVal);
        // A faux-bold-only span has nothing to bind: the emulation exists only while the animation
        // says the text is bold, so the document never wrote a text stroke for it. The properties the
        // rule animates are declared here instead; the width starts at zero and is invisible until
        // the rule raises it.
        if (!bound && fauxBoldStrokeWidth) {
          if (!styleVal.empty() && styleVal.back() != ';') {
            styleVal += ';';
          }
          styleVal += "-webkit-text-stroke-color:currentColor;";
          styleVal += std::string("-webkit-text-stroke-width:var(") + kTextStrokeWidthVar + ")";
        }
      }
      if (!baseDecl.empty()) {
        if (!styleVal.empty() && styleVal.back() != ';') {
          styleVal += ';';
        }
        styleVal += baseDecl;
      }
      if (!styleVal.empty() && styleVal.back() != ';') {
        styleVal += ';';
      }
      styleVal += "animation:" + animDecl;
      woven.replace(valStart, valEnd - valStart, styleVal);
      return woven;
    }
  }
  std::string newStyle = " style=\"";
  if (needsZeroTransformOrigin) {
    newStyle += "transform-origin:0 0;";
  }
  if (!baseDecl.empty()) {
    newStyle += baseDecl + ";";
  }
  newStyle += "animation:" + animDecl + "\"";
  size_t insertPos = woven.size();
  if (insertPos > 0 && woven[insertPos - 1] == '>') {
    insertPos -= 1;
  }
  if (insertPos > 0 && woven[insertPos - 1] == '/') {
    insertPos -= 1;
  }
  woven.insert(insertPos, newStyle);
  return woven;
}

// Builds the <svg ...> opening tag with clipping lifted, or returns an empty string when the tag
// already exposes clipping or has no style attribute to extend.
std::string BuildLiftedSvgTag(const std::string& svgTag) {
  size_t stylePos = svgTag.find(" style=\"");
  if (stylePos == std::string::npos) {
    std::string lifted = svgTag;
    size_t insertPos = lifted.size() - 1;
    lifted.insert(insertPos, " style=\"overflow:visible\"");
    return lifted;
  }
  size_t valStart = stylePos + 8;
  size_t valEnd = svgTag.find('"', valStart);
  if (valEnd == std::string::npos) {
    return {};
  }
  std::string styleVal = svgTag.substr(valStart, valEnd - valStart);
  if (styleVal.find("overflow:") != std::string::npos) {
    return {};
  }
  if (!styleVal.empty() && styleVal.back() != ';') {
    styleVal += ';';
  }
  styleVal += "overflow:visible";
  std::string lifted = svgTag;
  lifted.replace(valStart, valEnd - valStart, styleVal);
  return lifted;
}

// One replacement of a byte range in the body, collected while resolving the recorded ids.
struct TextEdit {
  size_t start = 0;
  size_t end = 0;
  std::string text = {};
};

bool TextEditStartsBefore(const TextEdit& a, const TextEdit& b) {
  if (a.start != b.start) {
    return a.start < b.start;
  }
  // An insertion at an element's start has to be ordered before the edit that rewrites that same
  // tag: the rewrite advances the cursor past the insertion point, which would drop the insertion.
  return a.end == a.start && b.end != b.start;
}

// The SVG viewport is sized for the static paint, so a shape whose animation widens its painted
// extent would be clipped; lift the clipping on the hosting <svg> while keeping its viewport. One
// edit per hosting tag, however many elements inside it move.
void AppendSvgLiftEdits(const std::string& bodyHtml, size_t tagStart,
                        std::unordered_set<size_t>& liftedSvgStarts,
                        std::vector<TextEdit>& textEdits) {
  auto svgStart = FindEnclosingSvgStart(bodyHtml, tagStart);
  if (svgStart == std::string::npos || !liftedSvgStarts.insert(svgStart).second) {
    return;
  }
  auto svgEnd = bodyHtml.find('>', svgStart);
  if (svgEnd == std::string::npos) {
    return;
  }
  auto liftedTag = BuildLiftedSvgTag(bodyHtml.substr(svgStart, svgEnd - svgStart));
  if (!liftedTag.empty()) {
    textEdits.push_back({svgStart, svgEnd, std::move(liftedTag)});
  }
}

void BuildTagEdits(const std::string& bodyHtml,
                   const std::unordered_map<std::string, std::pair<size_t, size_t>>& tagRanges,
                   const ElementEdits& edits, std::unordered_set<size_t>& liftedSvgStarts,
                   std::vector<TextEdit>& textEdits) {
  for (const auto& elementId : edits.idOrder) {
    auto rangeIt = tagRanges.find(elementId);
    if (rangeIt == tagRanges.end()) {
      continue;
    }
    auto declIt = edits.animDecls.find(elementId);
    if (declIt == edits.animDecls.end()) {
      continue;
    }
    const auto& decls = declIt->second;
    std::string combined;
    for (size_t i = 0; i < decls.size(); ++i) {
      if (i > 0) {
        combined += ", ";
      }
      combined += decls[i];
    }
    auto zeroIt = edits.needsZeroOrigin.find(elementId);
    bool needsZeroOrigin = zeroIt != edits.needsZeroOrigin.end() && zeroIt->second;
    auto liftIt = edits.liftsSvgClip.find(elementId);
    bool liftsSvgClip = liftIt != edits.liftsSvgClip.end() && liftIt->second;
    size_t tagStart = rangeIt->second.first;
    size_t tagEnd = rangeIt->second.second;
    auto baseDeclIt = edits.baseDecls.find(elementId);
    const std::string baseDecl = baseDeclIt != edits.baseDecls.end() ? baseDeclIt->second : "";
    auto strokeVarIt = edits.textStrokeWidthVars.find(elementId);
    unsigned strokeDrivers =
        strokeVarIt != edits.textStrokeWidthVars.end() ? strokeVarIt->second : 0u;
    textEdits.push_back({tagStart, tagEnd,
                         BuildWovenTag(bodyHtml.substr(tagStart, tagEnd - tagStart), combined,
                                       baseDecl, needsZeroOrigin, strokeDrivers != 0,
                                       (strokeDrivers & ElementEdits::FauxBoldWidth) != 0)});
    if (liftsSvgClip) {
      AppendSvgLiftEdits(bodyHtml, tagStart, liftedSvgStarts, textEdits);
    }
  }
}

bool BuildResidualWrapperEdits(
    const std::string& bodyHtml,
    const std::unordered_map<std::string, std::pair<size_t, size_t>>& tagRanges,
    const ElementEdits& edits, std::string* errorMsg, std::vector<TextEdit>& textEdits) {
  // A residual filter reference cannot live in an animated `filter` list (Chromium steps the whole
  // list), so it gets one wrapper div around the element. The id stays on the element itself: the
  // keyframes target it by id. The wrapper reuses the same def and adds nothing but the geometry
  // and the reference, so it becomes the containing block without touching flow or clipping.
  for (const auto& entry : edits.residualFilterWrappers) {
    auto rangeIt = tagRanges.find(entry.first);
    if (rangeIt == tagRanges.end()) {
      // The route was already chosen; dropping the request here would leave the element with neither
      // a wrapper nor an inline stage. Fail the export instead, so the caller sees it.
      if (errorMsg != nullptr) {
        *errorMsg = "residual filter wrapper: no tag for id '" + entry.first + "'";
      }
      return false;
    }
    size_t tagStart = rangeIt->second.first;
    // Every entry here was routed to the wrapper when the frame was decided; the applier only builds
    // it. `inset:0` reproduces the containing block exactly, which is layout-neutral because the
    // writer only routes absolutely positioned hosts here.
    std::string tagName = ReadTagName(bodyHtml, tagStart);
    size_t elementEnd = FindElementEnd(bodyHtml, tagStart, tagName);
    if (elementEnd == std::string::npos) {
      if (errorMsg != nullptr) {
        *errorMsg =
            "residual filter wrapper: unterminated <" + tagName + "> for id '" + entry.first + "'";
      }
      return false;
    }
    size_t lineStart = tagStart;
    while (lineStart > 0 && (bodyHtml[lineStart - 1] == ' ' || bodyHtml[lineStart - 1] == '\t')) {
      lineStart--;
    }
    std::string indent = bodyHtml.substr(lineStart, tagStart - lineStart);
    textEdits.push_back(
        {lineStart, lineStart,
         indent + "<div style=\"position:absolute;inset:0;filter:" + entry.second + "\">\n"});
    textEdits.push_back({elementEnd, elementEnd, "\n" + indent + "</div>"});
  }

  for (const auto& entry : edits.residualInnerWrappers) {
    auto rangeIt = tagRanges.find(entry.first);
    if (rangeIt == tagRanges.end()) {
      if (errorMsg != nullptr) {
        *errorMsg = "residual filter wrapper (inner): no tag for id '" + entry.first + "'";
      }
      return false;
    }
    // `rangeById` stores the index of the tag's closing '>', so the content starts after it.
    size_t openEnd = rangeIt->second.second + 1;
    std::string tagName = ReadTagName(bodyHtml, rangeIt->second.first);
    size_t elementEnd = FindElementEnd(bodyHtml, rangeIt->second.first, tagName);
    if (elementEnd == std::string::npos) {
      if (errorMsg != nullptr) {
        *errorMsg = "residual filter wrapper (inner): unterminated <" + tagName + "> for id '" +
                    entry.first + "'";
      }
      return false;
    }
    textEdits.push_back(
        {openEnd, openEnd,
         "\n<div style=\"position:absolute;inset:0;filter:" + entry.second + "\">"});
    textEdits.push_back({elementEnd, elementEnd, "</div>"});
  }
  return true;
}

void ApplyTextEdits(std::string& bodyHtml, std::vector<TextEdit>& textEdits) {
  if (textEdits.empty()) {
    return;
  }
  std::sort(textEdits.begin(), textEdits.end(), TextEditStartsBefore);
  std::string rebuilt;
  rebuilt.reserve(bodyHtml.size() + textEdits.size() * 64);
  size_t cursor = 0;
  for (const auto& edit : textEdits) {
    if (edit.start < cursor) {
      continue;
    }
    rebuilt.append(bodyHtml, cursor, edit.start - cursor);
    rebuilt += edit.text;
    cursor = edit.end;
  }
  rebuilt.append(bodyHtml, cursor, std::string::npos);
  bodyHtml = std::move(rebuilt);
}

}  // namespace

// Applies every recorded declaration and rebuilds the body once. Applying one declaration at a time
// and letting std::string::replace shift the tail costs O(targets x bodyLength).
bool ApplyElementEdits(std::string& bodyHtml,
                       const std::unordered_map<std::string, std::pair<size_t, size_t>>& tagRanges,
                       const ElementEdits& edits, std::string* errorMsg) {
  std::vector<TextEdit> textEdits = {};
  std::unordered_set<size_t> liftedSvgStarts = {};
  BuildTagEdits(bodyHtml, tagRanges, edits, liftedSvgStarts, textEdits);
  if (!BuildResidualWrapperEdits(bodyHtml, tagRanges, edits, errorMsg, textEdits)) {
    return false;
  }
  ApplyTextEdits(bodyHtml, textEdits);
  return true;
}

}  // namespace html_animation
}  // namespace pagx
