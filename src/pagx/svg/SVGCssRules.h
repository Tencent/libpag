/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2026 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License");
//  you may not use this file except in compliance with the License.
//  You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
//  Unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. See the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "pagx/xml/XMLDOM.h"

namespace pagx {

/**
 * One parsed <style> rule: optional tag or "*" plus any mix of .class and #id parts.
 */
struct SvgCssRule {
  std::string tag = {};
  std::string id = {};
  std::vector<std::string> classes = {};
  int specificity = 0;
  size_t order = 0;
  std::string declarations = {};
};

/**
 * Collects rules from every <style> element in svgRoot's subtree in document order.
 */
void CollectSvgStyleRules(const std::shared_ptr<DOMNode>& svgRoot, std::vector<SvgCssRule>* rules);

/**
 * Returns declarations of rules matching node ordered by specificity, then source order.
 */
std::string CollectSvgStyleDeclarations(const std::vector<SvgCssRule>& rules,
                                        const std::shared_ptr<DOMNode>& node);

/**
 * Collects simple ".class" rules from every <style> element in svgRoot's subtree.
 */
void CollectSvgClassRules(const std::shared_ptr<DOMNode>& svgRoot,
                          std::unordered_map<std::string, std::string>* rules);

/**
 * Returns declarations of class rules matching node's class attribute in attribute order.
 */
std::string CollectSvgClassDeclarations(const std::unordered_map<std::string, std::string>& rules,
                                        const std::shared_ptr<DOMNode>& node);

}  // namespace pagx
