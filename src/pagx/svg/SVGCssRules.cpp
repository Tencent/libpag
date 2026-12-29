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
static constexpr int MAX_CSS_MATCH_DEPTH = 128;
static constexpr int MAX_CSS_MATCH_STEPS = 4096;

static bool IsCssWhitespace(char ch) {
  return std::isspace(static_cast<unsigned char>(ch)) != 0;
}

static bool IsCssQuote(char ch) {
  return ch == '"' || ch == '\'';
}

static bool IsCssIdentifierStart(char ch) {
  auto byte = static_cast<unsigned char>(ch);
  return std::isalpha(byte) != 0 || ch == '-' || ch == '_' || byte >= 0x80;
}

static bool IsCssIdentifierChar(char ch) {
  auto byte = static_cast<unsigned char>(ch);
  return std::isalnum(byte) != 0 || ch == '-' || ch == '_' || byte >= 0x80;
}

static bool IsCssAttributeNameChar(char ch) {
  return IsCssIdentifierChar(ch) || ch == ':';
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

// Returns the index just past the quoted string starting at quotePos, or text.size() when the
// quote is unterminated.
static size_t FindCssQuotedStringEnd(const std::string& text, size_t quotePos) {
  if (quotePos >= text.size() || !IsCssQuote(text[quotePos])) {
    return quotePos;
  }
  char quote = text[quotePos];
  size_t pos = quotePos + 1;
  while (pos < text.size()) {
    if (text[pos] == '\\' && pos + 1 < text.size()) {
      pos += 2;
      continue;
    }
    if (text[pos] == quote) {
      return pos + 1;
    }
    ++pos;
  }
  return text.size();
}

static std::string StripCssComments(const std::string& css) {
  std::string result = {};
  result.reserve(css.size());
  size_t pos = 0;
  while (pos < css.size()) {
    char ch = css[pos];
    if (IsCssQuote(ch)) {
      size_t end = FindCssQuotedStringEnd(css, pos);
      result.append(css, pos, end - pos);
      pos = end;
      continue;
    }
    if (ch == '/' && pos + 1 < css.size() && css[pos + 1] == '*') {
      size_t commentEnd = css.find("*/", pos + 2);
      pos = (commentEnd == std::string::npos) ? css.size() : commentEnd + 2;
      continue;
    }
    result += ch;
    ++pos;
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

static void SkipCssWhitespace(const std::string& text, size_t* pos) {
  while (*pos < text.size() && IsCssWhitespace(text[*pos])) {
    ++(*pos);
  }
}

static bool StripImportantMarker(std::string* value) {
  if (value == nullptr) {
    return false;
  }
  *value = TrimCssWhitespace(*value);
  static constexpr size_t IMPORTANT_LENGTH = 9;
  if (value->size() < IMPORTANT_LENGTH) {
    return false;
  }
  size_t keywordStart = value->size() - IMPORTANT_LENGTH;
  if (ToLowerAscii(value->substr(keywordStart)) != "important") {
    return false;
  }
  size_t bangPos = keywordStart;
  while (bangPos > 0 && IsCssWhitespace((*value)[bangPos - 1])) {
    --bangPos;
  }
  if (bangPos == 0 || (*value)[bangPos - 1] != '!') {
    return false;
  }
  *value = TrimCssWhitespace(value->substr(0, bangPos - 1));
  return true;
}

// Splits a declaration block into normal and !important groups so the cascade can apply important
// declarations after every normal declaration. The marker is removed because the SVG style parser
// treats raw declaration values verbatim.
static void SplitCssDeclarations(const std::string& declarations, std::string* normalDeclarations,
                                 std::string* importantDeclarations) {
  if (normalDeclarations == nullptr || importantDeclarations == nullptr) {
    return;
  }
  normalDeclarations->clear();
  importantDeclarations->clear();
  size_t pos = 0;
  while (pos < declarations.size()) {
    size_t end = pos;
    int parenDepth = 0;
    while (end < declarations.size()) {
      char ch = declarations[end];
      if (IsCssQuote(ch)) {
        end = FindCssQuotedStringEnd(declarations, end);
        continue;
      }
      if (ch == '(') {
        parenDepth++;
      } else if (ch == ')' && parenDepth > 0) {
        parenDepth--;
      } else if (ch == ';' && parenDepth == 0) {
        break;
      }
      ++end;
    }
    std::string declaration = TrimCssWhitespace(declarations.substr(pos, end - pos));
    pos = end < declarations.size() ? end + 1 : declarations.size();
    if (declaration.empty()) {
      continue;
    }
    size_t colonPos = declaration.find(':');
    if (colonPos == std::string::npos) {
      continue;
    }
    std::string propertyName = TrimCssWhitespace(declaration.substr(0, colonPos));
    std::string propertyValue = TrimCssWhitespace(declaration.substr(colonPos + 1));
    if (propertyName.empty() || propertyValue.empty()) {
      continue;
    }
    bool important = StripImportantMarker(&propertyValue);
    if (propertyValue.empty()) {
      continue;
    }
    std::string normalized = propertyName + ":" + propertyValue;
    AppendDeclarations(important ? importantDeclarations : normalDeclarations, normalized);
  }
}

static bool ParseCssIdentifier(const std::string& selector, size_t* pos, std::string* ident) {
  size_t start = *pos;
  while (*pos < selector.size() && IsCssIdentifierChar(selector[*pos])) {
    ++(*pos);
  }
  if (*pos == start) {
    return false;
  }
  *ident = selector.substr(start, *pos - start);
  return true;
}

static bool ParseCssAttributeValue(const std::string& selector, size_t* pos, std::string* value) {
  value->clear();
  if (*pos >= selector.size()) {
    return false;
  }
  char ch = selector[*pos];
  if (IsCssQuote(ch)) {
    char quote = ch;
    ++(*pos);
    while (*pos < selector.size()) {
      char current = selector[*pos];
      if (current == quote) {
        ++(*pos);
        return true;
      }
      if (current == '\\' && *pos + 1 < selector.size()) {
        ++(*pos);
        current = selector[*pos];
      }
      *value += current;
      ++(*pos);
    }
    return false;
  }
  while (*pos < selector.size() && !IsCssWhitespace(selector[*pos]) && selector[*pos] != ']') {
    char current = selector[*pos];
    if (IsCssQuote(current) || current == '[') {
      return false;
    }
    *value += current;
    ++(*pos);
  }
  return !value->empty();
}

static bool ParseCssAttributeSelector(const std::string& selector, size_t* pos,
                                      SvgCssAttributeSelector* attribute) {
  if (*pos >= selector.size() || selector[*pos] != '[') {
    return false;
  }
  ++(*pos);
  SkipCssWhitespace(selector, pos);
  size_t nameStart = *pos;
  while (*pos < selector.size() && IsCssAttributeNameChar(selector[*pos])) {
    ++(*pos);
  }
  if (*pos == nameStart) {
    return false;
  }
  attribute->name = selector.substr(nameStart, *pos - nameStart);
  attribute->value.clear();
  attribute->op = SvgCssAttributeOperator::Exists;
  SkipCssWhitespace(selector, pos);
  if (*pos >= selector.size()) {
    return false;
  }
  if (selector[*pos] == ']') {
    ++(*pos);
    return true;
  }
  char opChar = selector[*pos];
  if (opChar == '=') {
    attribute->op = SvgCssAttributeOperator::Equals;
    ++(*pos);
  } else if ((opChar == '~' || opChar == '|' || opChar == '^' || opChar == '$' || opChar == '*') &&
             *pos + 1 < selector.size() && selector[*pos + 1] == '=') {
    *pos += 2;
    if (opChar == '~') {
      attribute->op = SvgCssAttributeOperator::Includes;
    } else if (opChar == '|') {
      attribute->op = SvgCssAttributeOperator::DashMatch;
    } else if (opChar == '^') {
      attribute->op = SvgCssAttributeOperator::Prefix;
    } else if (opChar == '$') {
      attribute->op = SvgCssAttributeOperator::Suffix;
    } else {
      attribute->op = SvgCssAttributeOperator::Substring;
    }
  } else {
    return false;
  }
  SkipCssWhitespace(selector, pos);
  if (!ParseCssAttributeValue(selector, pos, &attribute->value)) {
    return false;
  }
  SkipCssWhitespace(selector, pos);
  if (*pos >= selector.size() || selector[*pos] != ']') {
    return false;
  }
  ++(*pos);
  if (attribute->value.empty() && attribute->op != SvgCssAttributeOperator::Equals) {
    return false;
  }
  return true;
}

static bool ParseCssCompoundSelector(const std::string& selector, size_t* pos,
                                     SvgCssCompoundSelector* compound) {
  compound->tag.clear();
  compound->ids.clear();
  compound->classes.clear();
  compound->attributes.clear();
  compound->pseudoClasses.clear();
  if (*pos >= selector.size()) {
    return false;
  }
  bool parsed = false;
  if (selector[*pos] == '*') {
    ++(*pos);
    parsed = true;
  } else if (IsCssIdentifierStart(selector[*pos])) {
    size_t start = *pos;
    while (*pos < selector.size() && IsCssIdentifierChar(selector[*pos])) {
      ++(*pos);
    }
    compound->tag = ToLowerAscii(selector.substr(start, *pos - start));
    parsed = true;
  }
  while (*pos < selector.size()) {
    char ch = selector[*pos];
    if (ch == '.') {
      ++(*pos);
      std::string className = {};
      if (!ParseCssIdentifier(selector, pos, &className)) {
        return false;
      }
      compound->classes.push_back(std::move(className));
      parsed = true;
    } else if (ch == '#') {
      ++(*pos);
      std::string id = {};
      if (!ParseCssIdentifier(selector, pos, &id)) {
        return false;
      }
      compound->ids.push_back(std::move(id));
      parsed = true;
    } else if (ch == '[') {
      SvgCssAttributeSelector attribute = {};
      if (!ParseCssAttributeSelector(selector, pos, &attribute)) {
        return false;
      }
      compound->attributes.push_back(std::move(attribute));
      parsed = true;
    } else if (ch == ':') {
      ++(*pos);
      if (*pos < selector.size() && selector[*pos] == ':') {
        return false;
      }
      std::string pseudoName = {};
      if (!ParseCssIdentifier(selector, pos, &pseudoName)) {
        return false;
      }
      std::string loweredName = ToLowerAscii(pseudoName);
      if (loweredName == "first-child") {
        compound->pseudoClasses.push_back(SvgCssPseudoClass::FirstChild);
      } else if (loweredName == "last-child") {
        compound->pseudoClasses.push_back(SvgCssPseudoClass::LastChild);
      } else {
        return false;
      }
      parsed = true;
    } else {
      break;
    }
  }
  return parsed;
}

static int ComputeCompoundSpecificity(const SvgCssCompoundSelector& compound) {
  int specificity = compound.tag.empty() ? 0 : 1;
  specificity += static_cast<int>(compound.ids.size()) * 100;
  auto simpleCount =
      compound.classes.size() + compound.attributes.size() + compound.pseudoClasses.size();
  specificity += static_cast<int>(simpleCount) * 10;
  return specificity;
}

static bool ParseComplexCssSelector(const std::string& selector, SvgCssRule* rule) {
  if (selector.empty() || rule == nullptr) {
    return false;
  }
  rule->compounds.clear();
  rule->combinators.clear();
  rule->specificity = 0;
  size_t pos = 0;
  SvgCssCompoundSelector compound = {};
  if (!ParseCssCompoundSelector(selector, &pos, &compound)) {
    return false;
  }
  rule->specificity += ComputeCompoundSpecificity(compound);
  rule->compounds.push_back(std::move(compound));
  while (pos < selector.size()) {
    bool sawWhitespace = false;
    while (pos < selector.size() && IsCssWhitespace(selector[pos])) {
      sawWhitespace = true;
      ++pos;
    }
    if (pos >= selector.size()) {
      break;
    }
    SvgCssCombinator combinator = SvgCssCombinator::Descendant;
    char ch = selector[pos];
    if (ch == '>' || ch == '+' || ch == '~') {
      if (ch == '>') {
        combinator = SvgCssCombinator::Child;
      } else if (ch == '+') {
        combinator = SvgCssCombinator::AdjacentSibling;
      } else {
        combinator = SvgCssCombinator::GeneralSibling;
      }
      ++pos;
      while (pos < selector.size() && IsCssWhitespace(selector[pos])) {
        ++pos;
      }
      if (pos >= selector.size()) {
        return false;
      }
    } else if (!sawWhitespace) {
      return false;
    }
    SvgCssCompoundSelector nextCompound = {};
    if (!ParseCssCompoundSelector(selector, &pos, &nextCompound)) {
      return false;
    }
    rule->combinators.push_back(combinator);
    rule->specificity += ComputeCompoundSpecificity(nextCompound);
    rule->compounds.push_back(std::move(nextCompound));
  }
  return !rule->compounds.empty();
}

static size_t FindCssBlockStart(const std::string& css, size_t startPos) {
  size_t pos = startPos;
  while (pos < css.size()) {
    char ch = css[pos];
    if (IsCssQuote(ch)) {
      pos = FindCssQuotedStringEnd(css, pos);
      continue;
    }
    if (ch == '{') {
      return pos;
    }
    ++pos;
  }
  return std::string::npos;
}

static size_t FindCssStatementEnd(const std::string& css, size_t startPos) {
  size_t pos = startPos;
  while (pos < css.size()) {
    char ch = css[pos];
    if (IsCssQuote(ch)) {
      pos = FindCssQuotedStringEnd(css, pos);
      continue;
    }
    if (ch == ';' || ch == '{') {
      return pos;
    }
    ++pos;
  }
  return std::string::npos;
}

static size_t FindMatchingBrace(const std::string& css, size_t openBracePos) {
  int depth = 0;
  size_t pos = openBracePos;
  while (pos < css.size()) {
    char ch = css[pos];
    if (IsCssQuote(ch)) {
      pos = FindCssQuotedStringEnd(css, pos);
      continue;
    }
    if (ch == '{') {
      depth++;
    } else if (ch == '}') {
      depth--;
      if (depth == 0) {
        return pos;
      }
    }
    ++pos;
  }
  return std::string::npos;
}

// Splits a selector group on top-level commas only, so commas inside quoted attribute values or
// functional pseudo-classes do not split a selector.
static void SplitCssSelectorList(const std::string& selectorGroup,
                                 std::vector<std::string>* selectors) {
  if (selectors == nullptr) {
    return;
  }
  size_t start = 0;
  size_t pos = 0;
  int parenDepth = 0;
  int bracketDepth = 0;
  while (pos < selectorGroup.size()) {
    char ch = selectorGroup[pos];
    if (IsCssQuote(ch)) {
      pos = FindCssQuotedStringEnd(selectorGroup, pos);
      continue;
    }
    if (ch == '(') {
      parenDepth++;
    } else if (ch == ')' && parenDepth > 0) {
      parenDepth--;
    } else if (ch == '[') {
      bracketDepth++;
    } else if (ch == ']' && bracketDepth > 0) {
      bracketDepth--;
    } else if (ch == ',' && parenDepth == 0 && bracketDepth == 0) {
      std::string selector = TrimCssWhitespace(selectorGroup.substr(start, pos - start));
      if (!selector.empty()) {
        selectors->push_back(std::move(selector));
      }
      start = pos + 1;
    }
    ++pos;
  }
  std::string selector = TrimCssWhitespace(selectorGroup.substr(start));
  if (!selector.empty()) {
    selectors->push_back(std::move(selector));
  }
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
      size_t scan = FindCssStatementEnd(css, pos);
      if (scan == std::string::npos) {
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

    size_t bracePos = FindCssBlockStart(css, pos);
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
    std::string normalDeclarations = {};
    std::string importantDeclarations = {};
    SplitCssDeclarations(declarations, &normalDeclarations, &importantDeclarations);
    if (normalDeclarations.empty() && importantDeclarations.empty()) {
      continue;
    }
    std::vector<std::string> selectors = {};
    SplitCssSelectorList(selectorGroup, &selectors);
    for (const auto& selector : selectors) {
      SvgCssRule rule = {};
      if (!ParseComplexCssSelector(selector, &rule)) {
        continue;
      }
      rule.declarations = normalDeclarations;
      rule.importantDeclarations = importantDeclarations;
      rule.order = rules->size();
      rules->push_back(std::move(rule));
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

static const DOMNode* CssParentElement(const DOMNode* node) {
  if (node == nullptr) {
    return nullptr;
  }
  const DOMNode* parent = node->parent;
  if (parent == nullptr || parent->type != DOMNodeType::Element) {
    return nullptr;
  }
  return parent;
}

static const DOMNode* CssPreviousElementSibling(const DOMNode* node) {
  const DOMNode* parent = CssParentElement(node);
  if (parent == nullptr) {
    return nullptr;
  }
  const DOMNode* previous = nullptr;
  for (auto child = parent->getFirstChild(); child != nullptr; child = child->getNextSibling()) {
    if (child.get() == node) {
      return previous;
    }
    if (child->type == DOMNodeType::Element) {
      previous = child.get();
    }
  }
  return nullptr;
}

static bool CssWhitespaceSeparatedListContains(const std::string& list, const std::string& token) {
  if (token.empty()) {
    return false;
  }
  size_t pos = 0;
  while (pos < list.size()) {
    while (pos < list.size() && IsCssWhitespace(list[pos])) {
      ++pos;
    }
    if (pos >= list.size()) {
      break;
    }
    size_t end = pos;
    while (end < list.size() && !IsCssWhitespace(list[end])) {
      ++end;
    }
    if (end - pos == token.size() && list.compare(pos, end - pos, token) == 0) {
      return true;
    }
    pos = end;
  }
  return false;
}

static bool MatchesCssAttribute(const SvgCssAttributeSelector& attribute, const DOMNode* node) {
  const std::string* value = node->findAttribute(attribute.name);
  if (value == nullptr) {
    return false;
  }
  switch (attribute.op) {
    case SvgCssAttributeOperator::Exists:
      return true;
    case SvgCssAttributeOperator::Equals:
      return *value == attribute.value;
    case SvgCssAttributeOperator::Includes:
      return CssWhitespaceSeparatedListContains(*value, attribute.value);
    case SvgCssAttributeOperator::DashMatch:
      if (*value == attribute.value) {
        return true;
      }
      return value->size() > attribute.value.size() &&
             value->compare(0, attribute.value.size(), attribute.value) == 0 &&
             (*value)[attribute.value.size()] == '-';
    case SvgCssAttributeOperator::Prefix:
      return !attribute.value.empty() && value->size() >= attribute.value.size() &&
             value->compare(0, attribute.value.size(), attribute.value) == 0;
    case SvgCssAttributeOperator::Suffix:
      return !attribute.value.empty() && value->size() >= attribute.value.size() &&
             value->compare(value->size() - attribute.value.size(), attribute.value.size(),
                            attribute.value) == 0;
    case SvgCssAttributeOperator::Substring:
      return !attribute.value.empty() && value->find(attribute.value) != std::string::npos;
  }
  return false;
}

static bool MatchesCssPseudoClass(SvgCssPseudoClass pseudoClass, const DOMNode* node) {
  const DOMNode* parent = CssParentElement(node);
  if (parent == nullptr) {
    return false;
  }
  switch (pseudoClass) {
    case SvgCssPseudoClass::FirstChild: {
      for (auto child = parent->getFirstChild(); child != nullptr;
           child = child->getNextSibling()) {
        if (child->type == DOMNodeType::Element) {
          return child.get() == node;
        }
      }
      return false;
    }
    case SvgCssPseudoClass::LastChild: {
      const DOMNode* lastChild = nullptr;
      for (auto child = parent->getFirstChild(); child != nullptr;
           child = child->getNextSibling()) {
        if (child->type == DOMNodeType::Element) {
          lastChild = child.get();
        }
      }
      return lastChild == node;
    }
  }
  return false;
}

static bool MatchesCssCompound(const SvgCssCompoundSelector& compound, const DOMNode* node) {
  if (node == nullptr || node->type != DOMNodeType::Element) {
    return false;
  }
  if (!compound.tag.empty() && ToLowerAscii(node->name) != compound.tag) {
    return false;
  }
  if (!compound.ids.empty()) {
    const std::string* idValue = node->findAttribute("id");
    if (idValue == nullptr) {
      return false;
    }
    for (const auto& id : compound.ids) {
      if (*idValue != id) {
        return false;
      }
    }
  }
  if (!compound.classes.empty()) {
    const std::string* classValue = node->findAttribute("class");
    if (classValue == nullptr) {
      return false;
    }
    for (const auto& className : compound.classes) {
      if (!CssWhitespaceSeparatedListContains(*classValue, className)) {
        return false;
      }
    }
  }
  for (const auto& attribute : compound.attributes) {
    if (!MatchesCssAttribute(attribute, node)) {
      return false;
    }
  }
  for (auto pseudoClass : compound.pseudoClasses) {
    if (!MatchesCssPseudoClass(pseudoClass, node)) {
      return false;
    }
  }
  return true;
}

// Matches from right to left; descendant and general-sibling combinators backtrack through every
// candidate because an earlier compound may only match a farther ancestor or sibling.
static bool MatchesCssSelectorFrom(const SvgCssRule& rule, size_t compoundIndex,
                                   const DOMNode* node, int depth, int* steps) {
  if (node == nullptr || depth >= MAX_CSS_MATCH_DEPTH || steps == nullptr || *steps <= 0 ||
      compoundIndex >= rule.compounds.size()) {
    return false;
  }
  --(*steps);
  if (!MatchesCssCompound(rule.compounds[compoundIndex], node)) {
    return false;
  }
  if (compoundIndex == 0) {
    return true;
  }
  if (compoundIndex - 1 >= rule.combinators.size()) {
    return false;
  }
  SvgCssCombinator combinator = rule.combinators[compoundIndex - 1];
  switch (combinator) {
    case SvgCssCombinator::Child: {
      const DOMNode* parent = CssParentElement(node);
      return parent != nullptr &&
             MatchesCssSelectorFrom(rule, compoundIndex - 1, parent, depth + 1, steps);
    }
    case SvgCssCombinator::Descendant: {
      int ancestorDepth = 0;
      for (const DOMNode* ancestor = CssParentElement(node); ancestor != nullptr;
           ancestor = CssParentElement(ancestor), ++ancestorDepth) {
        if (ancestorDepth >= MAX_CSS_MATCH_DEPTH || *steps <= 0) {
          break;
        }
        if (MatchesCssSelectorFrom(rule, compoundIndex - 1, ancestor, depth + 1, steps)) {
          return true;
        }
      }
      return false;
    }
    case SvgCssCombinator::AdjacentSibling: {
      const DOMNode* previous = CssPreviousElementSibling(node);
      return previous != nullptr &&
             MatchesCssSelectorFrom(rule, compoundIndex - 1, previous, depth + 1, steps);
    }
    case SvgCssCombinator::GeneralSibling: {
      const DOMNode* previous = CssPreviousElementSibling(node);
      while (previous != nullptr && *steps > 0) {
        if (MatchesCssSelectorFrom(rule, compoundIndex - 1, previous, depth + 1, steps)) {
          return true;
        }
        previous = CssPreviousElementSibling(previous);
      }
      return false;
    }
  }
  return false;
}

static bool MatchesCssRule(const SvgCssRule& rule, const DOMNode* node) {
  if (rule.compounds.empty() || rule.combinators.size() + 1 != rule.compounds.size()) {
    return false;
  }
  int steps = MAX_CSS_MATCH_STEPS;
  return MatchesCssSelectorFrom(rule, rule.compounds.size() - 1, node, 0, &steps);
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
  std::vector<const SvgCssRule*> matches = {};
  for (const auto& rule : rules) {
    if (MatchesCssRule(rule, node.get())) {
      matches.push_back(&rule);
    }
  }
  std::sort(matches.begin(), matches.end(), CompareCssRulePriority);
  std::string declarations = {};
  for (const auto* rule : matches) {
    if (!rule->declarations.empty()) {
      AppendDeclarations(&declarations, rule->declarations);
    }
  }
  for (const auto* rule : matches) {
    if (!rule->importantDeclarations.empty()) {
      AppendDeclarations(&declarations, rule->importantDeclarations);
    }
  }
  return declarations;
}

static const std::string* GetSimpleCssClassRuleName(const SvgCssRule& rule) {
  if (!rule.combinators.empty() || rule.compounds.size() != 1) {
    return nullptr;
  }
  const auto& compound = rule.compounds[0];
  if (!compound.tag.empty() || !compound.ids.empty() || !compound.attributes.empty() ||
      !compound.pseudoClasses.empty() || compound.classes.size() != 1) {
    return nullptr;
  }
  return &compound.classes[0];
}

void CollectSvgClassRules(const std::shared_ptr<DOMNode>& svgRoot,
                          std::unordered_map<std::string, std::string>* rules) {
  if (svgRoot == nullptr || rules == nullptr) {
    return;
  }
  std::vector<SvgCssRule> parsedRules = {};
  ParseStyleSheet(CollectStyleSheetText(svgRoot), &parsedRules);
  for (const auto& rule : parsedRules) {
    const std::string* className = GetSimpleCssClassRuleName(rule);
    if (className == nullptr) {
      continue;
    }
    auto& declarations = (*rules)[*className];
    if (!rule.declarations.empty()) {
      AppendDeclarations(&declarations, rule.declarations);
    }
    if (!rule.importantDeclarations.empty()) {
      AppendDeclarations(&declarations, rule.importantDeclarations);
    }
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
