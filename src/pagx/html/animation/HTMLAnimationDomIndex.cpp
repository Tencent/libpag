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

#include "pagx/html/animation/HTMLAnimationDomIndex.h"
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"

namespace pagx {
namespace html_animation {

namespace {

bool IsHtmlSpace(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

// Reverses HTMLBuilder::EscapeAttr for the five entities it emits. The index has to be keyed by the
// id the document holds: an authored `a&b` reaches the markup as `a&amp;b`, and looking that up
// verbatim finds nothing, so the animation silently detaches from its element.
std::string UnescapeAttr(const std::string& escaped) {
  std::string out = {};
  out.reserve(escaped.size());
  for (size_t i = 0; i < escaped.size(); ++i) {
    if (escaped[i] != '&') {
      out += escaped[i];
      continue;
    }
    if (escaped.compare(i, 5, "&amp;") == 0) {
      out += '&';
      i += 4;
    } else if (escaped.compare(i, 6, "&quot;") == 0) {
      out += '"';
      i += 5;
    } else if (escaped.compare(i, 5, "&#39;") == 0) {
      out += '\'';
      i += 4;
    } else if (escaped.compare(i, 4, "&lt;") == 0) {
      out += '<';
      i += 3;
    } else if (escaped.compare(i, 4, "&gt;") == 0) {
      out += '>';
      i += 3;
    } else {
      out += escaped[i];
    }
  }
  return out;
}

// Reads the id attribute of the opening tag spanning [`tagStart`, `tagEnd`), starting the attribute
// search at `nameEnd` so the tag name itself is never matched.
std::string ReadTagId(const std::string& html, size_t tagStart, size_t tagEnd, size_t nameEnd) {
  size_t searchFrom = nameEnd;
  while (searchFrom < tagEnd) {
    auto idPos = html.find("id=\"", searchFrom);
    if (idPos == std::string::npos || idPos >= tagEnd) {
      return {};
    }
    // A standalone attribute is preceded by whitespace; `data-id="..."` and text content are not.
    if (idPos > tagStart && IsHtmlSpace(html[idPos - 1])) {
      auto idEnd = html.find('"', idPos + 4);
      if (idEnd != std::string::npos && idEnd < tagEnd) {
        return UnescapeAttr(html.substr(idPos + 4, idEnd - idPos - 4));
      }
      return {};
    }
    searchFrom = idPos + 4;
  }
  return {};
}

// Lists every tag rendering the bundle's target: the base id plus the "<base>__N" copies that
// HTMLWriterContext::claimAnimatedDomId hands out when one node renders into several tags.
std::vector<BundleElement> FindBundleElements(
    const std::unordered_map<std::string, std::string>& tagIndex, const std::string& domId) {
  std::vector<BundleElement> elements = {};
  for (size_t copyIndex = 0;; ++copyIndex) {
    BundleElement element = {};
    element.id = copyIndex == 0 ? domId : domId + "__" + std::to_string(copyIndex);
    auto it = tagIndex.find(element.id);
    if (it == tagIndex.end()) {
      break;
    }
    element.tagName = it->second;
    elements.push_back(std::move(element));
  }
  return elements;
}

}  // namespace

// Returns the start of the innermost `<svg` opening tag that encloses `pos`, or npos when `pos` is
// not inside an <svg>. Scans backwards, skipping sibling <svg> elements that close before `pos`.
size_t FindEnclosingSvgStart(const std::string& html, size_t pos) {
  int closedSiblings = 0;
  size_t cursor = pos;
  while (cursor > 0) {
    size_t openPos = html.rfind("<svg", cursor - 1);
    size_t closePos = html.rfind("</svg>", cursor - 1);
    if (openPos == std::string::npos) {
      return std::string::npos;
    }
    if (closePos != std::string::npos && closePos > openPos) {
      closedSiblings++;
      cursor = closePos;
      continue;
    }
    if (closedSiblings == 0) {
      return openPos;
    }
    closedSiblings--;
    cursor = openPos;
  }
  return std::string::npos;
}

BodyTagIndex BuildTagIndex(const std::string& html) {
  BodyTagIndex index = {};
  size_t pos = 0;
  while ((pos = html.find('<', pos)) != std::string::npos) {
    auto tagEnd = html.find('>', pos);
    if (tagEnd == std::string::npos) {
      break;
    }
    // Closing tags, comments and declarations carry no attributes.
    if (pos + 1 >= html.size() || html[pos + 1] == '/' || html[pos + 1] == '!' ||
        html[pos + 1] == '?') {
      pos = tagEnd + 1;
      continue;
    }
    size_t nameStart = pos + 1;
    size_t nameEnd = nameStart;
    while (nameEnd < tagEnd && !IsHtmlSpace(html[nameEnd]) && html[nameEnd] != '/' &&
           html[nameEnd] != '>') {
      nameEnd++;
    }
    std::string tagName = html.substr(nameStart, nameEnd - nameStart);
    for (char& c : tagName) {
      if (c >= 'A' && c <= 'Z') {
        c = static_cast<char>(c - 'A' + 'a');
      }
    }
    std::string id = ReadTagId(html, pos, tagEnd, nameEnd);
    if (!id.empty()) {
      index.nameById.emplace(id, std::move(tagName));
      index.rangeById.emplace(id, std::make_pair(pos, tagEnd));
    }
    pos = tagEnd + 1;
  }
  return index;
}

AnimatedTagIndex BuildAnimatedTagIndex(const HTMLWriterContext& ctx) {
  AnimatedTagIndex index = {};
  for (const auto& tag : ctx.animation.tags) {
    index[tag.node].push_back({tag.scope, tag.id});
  }
  return index;
}

// Resolves the tags a bundle must be woven into. A node can render into several tags (Repeater
// copies, a Fill shared by a box and a span), and one tag can be shared by several animated nodes
// (a shape, its Fill, its Stroke and its TrimPath), so resolve through the ids recorded for the
// node when a claim was made: searching only for its own base id would miss the tag that a sibling
// candidate claimed. Layers, layer filters and mask paths keep their own id instead.
std::vector<BundleElement> FindBundleElementsForNode(
    const std::unordered_map<std::string, std::string>& tagIndex,
    const AnimatedTagIndex& tagIndexByNode, const DomTargetBundle& bundle, size_t scope,
    const std::map<std::pair<const Path*, size_t>, std::string>& maskPathIds) {
  std::vector<BundleElement> elements = {};
  std::set<std::string> addedIds = {};
  if (bundle.maskPath != nullptr) {
    // A mask source renders once per mount inside the masked element's inline <mask>, and its id
    // carries the mount scope, so only the id the writer recorded for this exact mount is a match.
    auto idIt = maskPathIds.find({bundle.maskPath, scope});
    if (idIt == maskPathIds.end()) {
      return {};
    }
    auto nameIt = tagIndex.find(idIt->second);
    if (nameIt == tagIndex.end()) {
      return {};
    }
    elements.push_back({idIt->second, nameIt->second});
    return elements;
  }
  if (bundle.composedGlyph) {
    if (scope == bundle.glyphScope) {
      return FindBundleElements(tagIndex, bundle.domId);
    }
    return {};
  }
  if (bundle.repeaterIndex >= 0) {
    // A copy bundle names exactly one copy, and copy ids are unique in the document (they carry the
    // mount scope). Matching by node and scope would return every copy of the repeater at once, and
    // inside a Composition the copies are not registered under that key at all.
    return FindBundleElements(tagIndex, bundle.domId);
  }
  auto it = tagIndexByNode.find(bundle.primaryHost);
  if (it != tagIndexByNode.end()) {
    for (const auto& entry : it->second) {
      if (entry.first != scope || !addedIds.insert(entry.second).second) {
        continue;
      }
      auto nameIt = tagIndex.find(entry.second);
      if (nameIt != tagIndex.end()) {
        elements.push_back({entry.second, nameIt->second});
      }
    }
  }
  if (elements.empty() && scope == 0) {
    return FindBundleElements(tagIndex, bundle.domId);
  }
  return elements;
}

std::string ReadTagName(const std::string& html, size_t tagStart) {
  size_t nameStart = tagStart + 1;
  if (nameStart < html.size() && html[nameStart] == '/') {
    nameStart++;
  }
  size_t nameEnd = nameStart;
  while (nameEnd < html.size() && !IsHtmlSpace(html[nameEnd]) && html[nameEnd] != '/' &&
         html[nameEnd] != '>') {
    nameEnd++;
  }
  std::string tagName = html.substr(nameStart, nameEnd - nameStart);
  for (char& c : tagName) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return tagName;
}

// Returns the offset just past the closing tag of the `tagName` element that opens at `tagStart`,
// or npos when the document is unbalanced. Attribute values are quoted by HTMLBuilder, but a
// `</div>` inside a data attribute or a text run must not be counted, so this walks tags and skips
// quoted runs instead of counting raw occurrences.
size_t FindElementEnd(const std::string& html, size_t tagStart, const std::string& tagName) {
  size_t pos = tagStart;
  int depth = 0;
  while ((pos = html.find('<', pos)) != std::string::npos) {
    if (html.compare(pos, 4, "<!--") == 0) {
      auto commentEnd = html.find("-->", pos + 4);
      if (commentEnd == std::string::npos) {
        return std::string::npos;
      }
      pos = commentEnd + 3;
      continue;
    }
    size_t scan = pos + 1;
    bool closing = scan < html.size() && html[scan] == '/';
    size_t nameStart = closing ? scan + 1 : scan;
    size_t nameEnd = nameStart;
    while (nameEnd < html.size() && !IsHtmlSpace(html[nameEnd]) && html[nameEnd] != '/' &&
           html[nameEnd] != '>') {
      nameEnd++;
    }
    std::string name = html.substr(nameStart, nameEnd - nameStart);
    for (char& c : name) {
      if (c >= 'A' && c <= 'Z') {
        c = static_cast<char>(c - 'A' + 'a');
      }
    }
    char quote = 0;
    bool selfClosing = false;
    size_t tagEndPos = std::string::npos;
    for (size_t i = nameEnd; i < html.size(); i++) {
      char c = html[i];
      if (quote != 0) {
        if (c == quote) {
          quote = 0;
        }
        continue;
      }
      if (c == '"' || c == '\'') {
        quote = c;
        continue;
      }
      if (c == '>') {
        selfClosing = i > 0 && html[i - 1] == '/';
        tagEndPos = i;
        break;
      }
    }
    if (tagEndPos == std::string::npos) {
      return std::string::npos;
    }
    if (name == tagName) {
      if (closing) {
        depth--;
        if (depth == 0) {
          return tagEndPos + 1;
        }
      } else if (!selfClosing) {
        depth++;
      }
    }
    pos = tagEndPos + 1;
  }
  return std::string::npos;
}

}  // namespace html_animation
}  // namespace pagx
