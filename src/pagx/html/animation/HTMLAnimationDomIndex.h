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

#include <cstddef>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "pagx/nodes/Node.h"

namespace pagx {

class HTMLWriterContext;
class Path;

namespace html_animation {

struct DomTargetBundle;

/**
 * Read-only views over the emitted HTML body that the animation weaving pass needs: the tag each id
 * landed on, the tags a bundle has to be woven into, and the byte ranges those edits replace. The
 * indexes are built once per export; resolving a target by scanning the body again would cost
 * O(targets x bodyLength).
 */
struct BundleElement {
  std::string id = {};
  std::string tagName = {};
};

// Every id emitted into the body, resolved once: its tag name and the byte range of its opening tag.
// Looking an id up with a fresh scan of the whole body costs O(targets x bodyLength) on documents
// with many animated elements, and matching raw text mistakes a literal `id="..."` in content for an
// element, so the scan walks tags instead.
struct BodyTagIndex {
  std::unordered_map<std::string, std::string> nameById = {};
  std::unordered_map<std::string, std::pair<size_t, size_t>> rangeById = {};
};

// Animated tags grouped by the node they render, so a bundle does not have to scan every tag.
using AnimatedTagIndex =
    std::unordered_map<const Node*, std::vector<std::pair<size_t, std::string>>>;

// Start of the innermost `<svg` opening tag enclosing `pos`, or npos outside any <svg>.
size_t FindEnclosingSvgStart(const std::string& html, size_t pos);

// Indexes every id in the body once, in a single tag walk.
BodyTagIndex BuildTagIndex(const std::string& html);

// Regroups the ids the writer recorded for each animated node by that node.
AnimatedTagIndex BuildAnimatedTagIndex(const HTMLWriterContext& ctx);

// Resolves every tag a bundle has to be woven into, through the ids recorded for its node.
std::vector<BundleElement> FindBundleElementsForNode(
    const std::unordered_map<std::string, std::string>& tagIndex,
    const AnimatedTagIndex& tagIndexByNode, const DomTargetBundle& bundle, size_t scope,
    const std::map<std::pair<const Path*, size_t>, std::string>& maskPathIds);

// Lower-cased name of the tag that opens at `tagStart`, closing tags included.
std::string ReadTagName(const std::string& html, size_t tagStart);

// Offset just past the closing tag of the named element, or npos when the document is unbalanced.
size_t FindElementEnd(const std::string& html, size_t tagStart, const std::string& tagName);

}  // namespace html_animation
}  // namespace pagx
