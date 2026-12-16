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

#include "pagx/xml/XMLDOM.h"
#include <stack>
#include <utility>
#include "pagx/xml/XMLParser.h"

namespace pagx {

/**
 * XML parser that builds a DOM tree from parsing events.
 */
class DOMParser : public XMLParser {
 public:
  DOMParser() = default;

  std::shared_ptr<DOMNode> getRoot() const {
    return _root;
  }

 protected:
  bool onStartElement(const char* element) override {
    startCommon(element, DOMNodeType::Element);
    return false;
  }

  bool onAddAttribute(const char* name, const char* value) override {
    _attributes.push_back({name, value});
    return false;
  }

  bool onEndElement(const char* /*element*/) override {
    if (_needToFlush) {
      flushAttributes();
    }
    _needToFlush = false;
    --_level;

    if (!_parentStack.empty()) {
      _parentStack.top().node->endLine = currentLine();
    }
    _parentStack.pop();
    return false;
  }

  bool onText(const std::string& text) override {
    // Ignore whitespace-only text unless an ancestor or the current element opts into
    // xml:space="preserve"; SVG text inside such a scope needs its real spaces kept.
    const bool preserveSpace = _needToFlush
                                   ? currentPreserveSpace()
                                   : (!_parentStack.empty() && _parentStack.top().preserveSpace);
    if (preserveSpace || text.find_first_not_of(" \n\r\t") != std::string::npos) {
      startCommon(text, DOMNodeType::Text);
      onEndElement(_elementName.c_str());
    }
    return false;
  }

 private:
  bool currentPreserveSpace() const {
    bool preserveSpace = !_parentStack.empty() && _parentStack.top().preserveSpace;
    for (const auto& attribute : _attributes) {
      if (attribute.name == "xml:space") {
        return attribute.value == "preserve";
      }
    }
    return preserveSpace;
  }

  void flushAttributes() {
    const bool preserveSpace = currentPreserveSpace();
    auto node = std::make_shared<DOMNode>();
    node->name = _elementName;
    node->firstChild = nullptr;
    node->attributes.swap(_attributes);
    node->type = _elementType;
    node->line = _pendingLine;

    if (_root == nullptr) {
      node->nextSibling = nullptr;
      _root = node;
    } else {
      // Append to the end of the parent's child list (tail insertion).
      auto& parent = _parentStack.top();
      node->nextSibling = nullptr;
      if (parent.lastChild != nullptr) {
        parent.lastChild->nextSibling = node;
      } else {
        parent.node->firstChild = node;
      }
      parent.lastChild = node;
    }
    _parentStack.push({node, nullptr, preserveSpace});
    _attributes.clear();
  }

  void startCommon(std::string element, DOMNodeType type) {
    if (_level > 0 && _needToFlush) {
      flushAttributes();
    }
    _needToFlush = true;
    _elementName = std::move(element);
    _elementType = type;
    _pendingLine = currentLine();
    ++_level;
  }

  struct ParentEntry {
    std::shared_ptr<DOMNode> node = nullptr;
    std::shared_ptr<DOMNode> lastChild = nullptr;
    bool preserveSpace = false;
  };

  std::stack<ParentEntry> _parentStack;
  std::shared_ptr<DOMNode> _root = nullptr;
  bool _needToFlush = true;

  std::vector<DOMAttribute> _attributes;
  std::string _elementName;
  DOMNodeType _elementType = DOMNodeType::Element;
  int _level = 0;
  int _pendingLine = 0;
};

// ============== XMLDOM ==============

XMLDOM::XMLDOM(std::shared_ptr<DOMNode> root) : _root(std::move(root)) {
}

XMLDOM::~XMLDOM() = default;

std::shared_ptr<XMLDOM> XMLDOM::Make(const uint8_t* data, size_t length) {
  DOMParser parser;
  if (!parser.parse(data, length)) {
    return nullptr;
  }
  auto root = parser.getRoot();
  if (!root) {
    return nullptr;
  }
  return std::shared_ptr<XMLDOM>(new XMLDOM(root));
}

std::shared_ptr<XMLDOM> XMLDOM::MakeFromFile(const std::string& filePath) {
  DOMParser parser;
  if (!parser.parseFile(filePath)) {
    return nullptr;
  }
  auto root = parser.getRoot();
  if (!root) {
    return nullptr;
  }
  return std::shared_ptr<XMLDOM>(new XMLDOM(root));
}

std::shared_ptr<DOMNode> XMLDOM::getRootNode() const {
  return _root;
}

// ============== DOMNode ==============

DOMNode::~DOMNode() {
  // Avoid recursive destruction crash on huge node counts: iteratively unlink children/siblings.
  if (!firstChild && !nextSibling) {
    return;
  }

  std::vector<std::shared_ptr<DOMNode>> stack;
  if (firstChild) {
    stack.emplace_back(std::move(firstChild));
  }
  if (nextSibling) {
    stack.emplace_back(std::move(nextSibling));
  }

  while (!stack.empty()) {
    auto node = std::move(stack.back());
    stack.pop_back();
    if (!node) {
      continue;
    }
    if (node->firstChild) {
      stack.emplace_back(std::move(node->firstChild));
    }
    if (node->nextSibling) {
      stack.emplace_back(std::move(node->nextSibling));
    }
  }
}

std::shared_ptr<DOMNode> DOMNode::getFirstChild(const std::string& name) const {
  auto child = firstChild;
  if (!name.empty()) {
    while (child && child->name != name) {
      child = child->nextSibling;
    }
  }
  return child;
}

std::shared_ptr<DOMNode> DOMNode::getNextSibling(const std::string& name) const {
  auto sibling = nextSibling;
  if (!name.empty()) {
    while (sibling && sibling->name != name) {
      sibling = sibling->nextSibling;
    }
  }
  return sibling;
}

const std::string* DOMNode::findAttribute(const std::string& attrName) const {
  for (const auto& attr : attributes) {
    if (attr.name == attrName) {
      return &attr.value;
    }
  }
  return nullptr;
}

}  // namespace pagx
