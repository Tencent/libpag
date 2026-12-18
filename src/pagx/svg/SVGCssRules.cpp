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

#include "pagx/svg/SVGCssRules.h"
#include <algorithm>
#include <cctype>
#include <utility>

namespace pagx {

static constexpr int MAX_CSS_SUBTREE_DEPTH = 128;

static bool IsCssWhitespace(char ch) {
  return std::isspace(static_cast<unsigned char>(ch)) != 0;
}

static bool IsCssIdentifierChar(char ch) {
  return std::isalnum(static_cast<unsigned char>(ch)) != 0 || ch == '-' || ch == '_';
}

static std::string TrimCssWhitespace(const std::string& value) {
  size_t first = 0;
  while (first < value.size() && IsCssWhitespace(value[first])) {
    ++first;
  }
  size_t last = value.size();
  while (last > first && IsCssWhitespace(value[last - 1])) {
    --last;
  }
  return value.substr(first, last - first);
}

static std::string ToLowerAscii(const std::string& value) {
  std::string result = value;
  for (auto& ch : result) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  return result;
}

// Appends declarations to target, adding the separator only when target does not already end with
// one, so a rule body that ends with a semicolon does not produce an empty declaration that the
// style parsers would read as part of the next property name.
static void AppendDeclarations(std::string* target, const std::string& declarations) {
  if (!target->empty() && target->back() != ';') {
    *target += ';';
  }
  *target += declarations;
}

static std::string StripCssComments(const std::string& css) {
  std::string result = {};
  result.reserve(css.size());
  size_t pos = 0;
  while (pos < css.size()) {
    if (pos + 1 < css.size() && css[pos] == '/' && css[pos + 1] == '*') {
      size_t commentEnd = css.find("*/", pos + 2);
      pos = (commentEnd == std::string::npos) ? css.size() : commentEnd + 2;
      continue;
    }
    result += css[pos++];
  }
  return result;
}

// Collects text from all direct text children of every <style> element in the subtree. Style
// elements can be nested arbitrarily deep (for example inside nested <defs> or <g>).
static void CollectStyleText(const std::shared_ptr<DOMNode>& node, std::string* cssText,
                             int depth) {
  if (node == nullptr || depth >= MAX_CSS_SUBTREE_DEPTH) {
    return;
  }
  for (auto child = node->getFirstChild(); child; child = child->getNextSibling()) {
    if (child->type != DOMNodeType::Element) {
      continue;
    }
    if (child->name == "style") {
      for (auto text = child->getFirstChild(); text; text = text->getNextSibling()) {
        if (text->type == DOMNodeType::Text) {
          *cssText += text->name;
          *cssText += '\n';
        }
      }
      continue;
    }
    CollectStyleText(child, cssText, depth + 1);
  }
}

static std::string CollectStyleSheetText(const std::shared_ptr<DOMNode>& svgRoot) {
  std::string cssText = {};
  CollectStyleText(svgRoot, &cssText, 0);
  return cssText;
}

// Parses a single compound selector (tag or "*", then any mix of .class and #id). Selectors with
// whitespace, combinators, pseudo-classes, attributes or multiple ids are rejected.
static bool ParseSimpleCssSelector(const std::string& selector, SvgCssRule* rule) {
  if (selector.empty() || rule == nullptr) {
    return false;
  }
  rule->tag.clear();
  rule->id.clear();
  rule->classes.clear();
  rule->specificity = 0;

  size_t pos = 0;
  if (selector[pos] == '*') {
    pos++;
  } else if (selector[pos] != '.' && selector[pos] != '#') {
    size_t start = pos;
    while (pos < selector.size() && IsCssIdentifierChar(selector[pos])) {
      pos++;
    }
    if (pos == start) {
      return false;
    }
    rule->tag = ToLowerAscii(selector.substr(start, pos - start));
  }

  while (pos < selector.size()) {
    char prefix = selector[pos];
    if (prefix != '.' && prefix != '#') {
      return false;
    }
    pos++;
    size_t identStart = pos;
    while (pos < selector.size() && IsCssIdentifierChar(selector[pos])) {
      pos++;
    }
    if (pos == identStart) {
      return false;
    }
    std::string ident = selector.substr(identStart, pos - identStart);
    if (prefix == '.') {
      rule->classes.push_back(std::move(ident));
    } else {
      if (!rule->id.empty()) {
        return false;
      }
      rule->id = std::move(ident);
    }
  }

  rule->specificity = (rule->id.empty() ? 0 : 100) + static_cast<int>(rule->classes.size()) * 10 +
                      (rule->tag.empty() ? 0 : 1);
  return true;
}

static size_t FindMatchingBrace(const std::string& css, size_t openBracePos) {
  int depth = 0;
  for (size_t i = openBracePos; i < css.size(); i++) {
    if (css[i] == '{') {
      depth++;
    } else if (css[i] == '}') {
      depth--;
      if (depth == 0) {
        return i;
      }
    }
  }
  return std::string::npos;
}

static void ParseStyleSheet(const std::string& rawCss, std::vector<SvgCssRule>* rules) {
  if (rules == nullptr) {
    return;
  }
  std::string css = StripCssComments(rawCss);
  size_t pos = 0;
  while (pos < css.size()) {
    while (pos < css.size() && (IsCssWhitespace(css[pos]) || css[pos] == ';' || css[pos] == '}')) {
      ++pos;
    }
    if (pos >= css.size()) {
      break;
    }
    if (css[pos] == '@') {
      size_t scan = pos;
      while (scan < css.size() && css[scan] != ';' && css[scan] != '{') {
        ++scan;
      }
      if (scan >= css.size()) {
        break;
      }
      if (css[scan] == ';') {
        pos = scan + 1;
      } else {
        size_t closeBracePos = FindMatchingBrace(css, scan);
        pos = (closeBracePos == std::string::npos) ? css.size() : closeBracePos + 1;
      }
      continue;
    }

    size_t bracePos = css.find('{', pos);
    if (bracePos == std::string::npos) {
      break;
    }
    size_t closeBracePos = FindMatchingBrace(css, bracePos);
    if (closeBracePos == std::string::npos) {
      break;
    }
    std::string selectorGroup = css.substr(pos, bracePos - pos);
    std::string declarations =
        TrimCssWhitespace(css.substr(bracePos + 1, closeBracePos - bracePos - 1));
    pos = closeBracePos + 1;
    if (declarations.empty()) {
      continue;
    }

    size_t selPos = 0;
    while (selPos <= selectorGroup.size()) {
      size_t commaPos = selectorGroup.find(',', selPos);
      size_t selEnd = (commaPos == std::string::npos) ? selectorGroup.size() : commaPos;
      std::string selector = TrimCssWhitespace(selectorGroup.substr(selPos, selEnd - selPos));
      SvgCssRule rule = {};
      if (ParseSimpleCssSelector(selector, &rule)) {
        rule.declarations = declarations;
        rule.order = rules->size();
        rules->push_back(std::move(rule));
      }
      if (commaPos == std::string::npos) {
        break;
      }
      selPos = commaPos + 1;
    }
  }
}

static bool CompareCssRulePriority(const SvgCssRule* lhs, const SvgCssRule* rhs) {
  if (lhs->specificity != rhs->specificity) {
    return lhs->specificity < rhs->specificity;
  }
  return lhs->order < rhs->order;
}

static void SplitCssClassNames(const std::string& classAttribute,
                               std::vector<std::string>* classNames) {
  size_t pos = 0;
  while (pos < classAttribute.size()) {
    while (pos < classAttribute.size() && IsCssWhitespace(classAttribute[pos])) {
      ++pos;
    }
    if (pos >= classAttribute.size()) {
      break;
    }
    size_t endPos = pos;
    while (endPos < classAttribute.size() && !IsCssWhitespace(classAttribute[endPos])) {
      ++endPos;
    }
    classNames->push_back(classAttribute.substr(pos, endPos - pos));
    pos = endPos;
  }
}

void CollectSvgStyleRules(const std::shared_ptr<DOMNode>& svgRoot, std::vector<SvgCssRule>* rules) {
  if (svgRoot == nullptr || rules == nullptr) {
    return;
  }
  ParseStyleSheet(CollectStyleSheetText(svgRoot), rules);
}

std::string CollectSvgStyleDeclarations(const std::vector<SvgCssRule>& rules,
                                        const std::shared_ptr<DOMNode>& node) {
  if (node == nullptr || node->type != DOMNodeType::Element) {
    return "";
  }
  std::string nodeTag = ToLowerAscii(node->name);
  const std::string* idAttr = node->findAttribute("id");
  const std::string* classAttr = node->findAttribute("class");
  std::vector<std::string> nodeClasses = {};
  if (classAttr != nullptr) {
    SplitCssClassNames(*classAttr, &nodeClasses);
  }

  std::vector<const SvgCssRule*> matches = {};
  for (const auto& rule : rules) {
    if (!rule.tag.empty() && rule.tag != nodeTag) {
      continue;
    }
    if (!rule.id.empty() && (idAttr == nullptr || *idAttr != rule.id)) {
      continue;
    }
    bool allClassesMatch = true;
    for (const auto& className : rule.classes) {
      if (std::find(nodeClasses.begin(), nodeClasses.end(), className) == nodeClasses.end()) {
        allClassesMatch = false;
        break;
      }
    }
    if (!allClassesMatch) {
      continue;
    }
    matches.push_back(&rule);
  }

  std::sort(matches.begin(), matches.end(), CompareCssRulePriority);
  std::string declarations = {};
  for (const auto* rule : matches) {
    AppendDeclarations(&declarations, rule->declarations);
  }
  return declarations;
}

void CollectSvgClassRules(const std::shared_ptr<DOMNode>& svgRoot,
                          std::unordered_map<std::string, std::string>* rules) {
  if (svgRoot == nullptr || rules == nullptr) {
    return;
  }
  std::vector<SvgCssRule> parsedRules = {};
  ParseStyleSheet(CollectStyleSheetText(svgRoot), &parsedRules);
  for (const auto& rule : parsedRules) {
    if (!rule.tag.empty() || !rule.id.empty() || rule.classes.size() != 1) {
      continue;
    }
    AppendDeclarations(&(*rules)[rule.classes[0]], rule.declarations);
  }
}

std::string CollectSvgClassDeclarations(const std::unordered_map<std::string, std::string>& rules,
                                        const std::shared_ptr<DOMNode>& node) {
  if (node == nullptr) {
    return "";
  }
  const auto* classAttr = node->findAttribute("class");
  if (classAttr == nullptr || classAttr->empty()) {
    return "";
  }
  std::vector<std::string> classNames = {};
  SplitCssClassNames(*classAttr, &classNames);
  std::string declarations = {};
  for (const auto& className : classNames) {
    auto rule = rules.find(className);
    if (rule != rules.end()) {
      AppendDeclarations(&declarations, rule->second);
    }
  }
  return declarations;
}

}  // namespace pagx
