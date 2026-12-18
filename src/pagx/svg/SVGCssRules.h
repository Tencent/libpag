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

enum class SvgCssCombinator {
  Descendant,
  Child,
  AdjacentSibling,
  GeneralSibling,
};

enum class SvgCssAttributeOperator {
  Exists,
  Equals,
  Includes,
  DashMatch,
  Prefix,
  Suffix,
  Substring,
};

enum class SvgCssPseudoClass {
  FirstChild,
  LastChild,
};

struct SvgCssAttributeSelector {
  std::string name = {};
  SvgCssAttributeOperator op = SvgCssAttributeOperator::Exists;
  std::string value = {};
};

/**
 * One compound selector: an optional type or "*" plus any mix of #id, .class, attribute selectors
 * and pseudo-classes. An empty tag represents "*" or an omitted type selector.
 */
struct SvgCssCompoundSelector {
  std::string tag = {};
  std::vector<std::string> ids = {};
  std::vector<std::string> classes = {};
  std::vector<SvgCssAttributeSelector> attributes = {};
  std::vector<SvgCssPseudoClass> pseudoClasses = {};
};

/**
 * One parsed CSS rule: compounds left to right, with combinators[i] joining compounds[i] and
 * compounds[i + 1]. Selector lists are split into one rule per selector.
 */
struct SvgCssRule {
  std::vector<SvgCssCompoundSelector> compounds = {};
  std::vector<SvgCssCombinator> combinators = {};
  int specificity = 0;
  size_t order = 0;
  std::string declarations = {};
  std::string importantDeclarations = {};
};

/**
 * Collects rules from every <style> element in svgRoot's subtree in document order.
 */
void CollectSvgStyleRules(const std::shared_ptr<DOMNode>& svgRoot, std::vector<SvgCssRule>* rules);

/**
 * Returns declarations of rules matching node ordered by importance, specificity, then source
 * order.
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
