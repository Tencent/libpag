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

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include "base/utils/Log.h"
#include "pagx/utils/StringParser.h"

namespace pagx {

/** Unified compact or pretty-print XML writer shared by PAGX, PPT, and SVG exporters. */
class XMLBuilder {
 public:
  /** Byte limits are per buffer to avoid charging merged fragments twice; counts and failure are shared. */
  struct Budget {
    size_t maxOutputBytes = std::numeric_limits<size_t>::max();
    size_t maxGeneratedElements = std::numeric_limits<size_t>::max();
    size_t maxTagDepth = 512;
    size_t generatedElements = 0;
    bool failed = false;
  };

  /** Builds compact or indented XML, optionally bounding every write with a session budget. */
  explicit XMLBuilder(bool prettyPrint = false, int indentSpaces = 2, int initialIndentLevel = 0,
                      size_t reserve = 4096, std::shared_ptr<Budget> budget = nullptr)
      : _prettyPrint(prettyPrint), _indentSpaces(indentSpaces), _indent(initialIndentLevel),
        _budget(std::move(budget)) {
    if (failed()) {
      return;
    }
    if (_prettyPrint && (_indentSpaces < 0 || _indent < 0)) {
      fail();
      return;
    }
    auto outputLimit = _budget ? _budget->maxOutputBytes : _buf.max_size();
    _buf.reserve(std::min(reserve, std::min(outputLimit, _buf.max_size())));
    auto tagReserve = _budget ? std::min(size_t{32}, _budget->maxTagDepth) : size_t{32};
    if (_budget) {
      tagReserve = std::min(tagReserve, _budget->maxGeneratedElements);
    }
    _tags.reserve(tagReserve);
  }

  /** Appends the UTF-8 XML declaration, optionally marking the document standalone. */
  XMLBuilder& appendDeclaration(bool standalone = false) {
    size_t count = 0;
    if (!addCount(count, sizeof("<?xml version=\"1.0\" encoding=\"UTF-8\"") - 1) ||
        (standalone && !addCount(count, sizeof(" standalone=\"yes\"") - 1)) ||
        !addCount(count, _prettyPrint ? 3 : 2)) {
      return *this;
    }
    _buf += "<?xml version=\"1.0\" encoding=\"UTF-8\"";
    if (standalone) {
      _buf += " standalone=\"yes\"";
    }
    _buf += "?>";
    if (_prettyPrint) {
      _buf += '\n';
    }
    return *this;
  }

  /** Opens a tag after reserving its bytes, shared generated-element count, and local depth. */
  XMLBuilder& openElement(const char* tag) {
    if (failed()) {
      return *this;
    }
    if (_tags.size() == _tags.max_size() ||
        (_budget && (_tags.size() >= _budget->maxTagDepth ||
                     _budget->generatedElements >= _budget->maxGeneratedElements))) {
      fail();
      return *this;
    }
    size_t count = 0;
    if (!addIndentCount(count, _indent) || !addCount(count, 1) ||
        !addCount(count, std::strlen(tag))) {
      return *this;
    }
    if (!isInline()) {
      writeIndent(_indent);
    }
    _buf += '<';
    _buf += tag;
    _tags.push_back(tag);
    if (_budget) {
      _budget->generatedElements++;
    }
    return *this;
  }

  XMLBuilder& addRequiredAttribute(const char* name, const char* value) {
    return attr(name, value);
  }

  XMLBuilder& addRequiredAttribute(const char* name, const std::string& value) {
    return attr(name, value);
  }

  XMLBuilder& addRequiredAttribute(const char* name, int value) {
    if (!failed()) {
      attr(name, std::to_string(value));
    }
    return *this;
  }

  XMLBuilder& addRequiredAttribute(const char* name, int64_t value) {
    if (!failed()) {
      attr(name, std::to_string(value));
    }
    return *this;
  }

  XMLBuilder& addRequiredAttribute(const char* name, float value) {
    if (!failed()) {
      attr(name, formatFloat(value));
    }
    return *this;
  }

  XMLBuilder& addAttribute(const char* name, const char* value) {
    if (value && value[0] != '\0') {
      return attr(name, value);
    }
    return *this;
  }

  XMLBuilder& addAttribute(const char* name, const std::string& value) {
    if (!value.empty()) {
      return attr(name, value);
    }
    return *this;
  }

  XMLBuilder& addAttribute(const char* name, float value, float defaultValue = 0) {
    if (value != defaultValue) {
      return addRequiredAttribute(name, value);
    }
    return *this;
  }

  XMLBuilder& addAttribute(const char* name, int value, int defaultValue = 0) {
    if (value != defaultValue) {
      return addRequiredAttribute(name, value);
    }
    return *this;
  }

  XMLBuilder& addAttribute(const char* name, int64_t value, int64_t defaultValue = 0) {
    if (value != defaultValue) {
      return addRequiredAttribute(name, value);
    }
    return *this;
  }

  XMLBuilder& addAttribute(const char* name, bool value, bool defaultValue = false) {
    if (value != defaultValue) {
      attr(name, value ? "true" : "false");
    }
    return *this;
  }

  XMLBuilder& addAttributeIfNonZero(const char* name, float value,
                                    float tolerance = 1.0f / 4096.0f) {
    if (std::fabs(value) > tolerance) {
      return addRequiredAttribute(name, value);
    }
    return *this;
  }

  XMLBuilder& addOptionalAttribute(const char* name, float value) {
    if (!std::isnan(value)) {
      return addRequiredAttribute(name, value);
    }
    return *this;
  }

  /** Writes a percentage when present, an absolute dimension otherwise, and skips two NaNs. */
  XMLBuilder& addDimensionAttribute(const char* name, float absoluteValue, float percentValue) {
    if (failed()) {
      return *this;
    }
    if (!std::isnan(percentValue)) {
      attr(name, formatFloat(percentValue) + "%");
    } else if (!std::isnan(absoluteValue)) {
      addRequiredAttribute(name, absoluteValue);
    }
    return *this;
  }

  /** Finishes a start tag and increases the pretty-print indentation level. */
  XMLBuilder& closeElementStart() {
    if (failed()) {
      return *this;
    }
    if (_prettyPrint && _indent == std::numeric_limits<int>::max()) {
      fail();
      return *this;
    }
    size_t count = 0;
    if (!addCount(count, _prettyPrint ? 2 : 1)) {
      return *this;
    }
    _buf += '>';
    if (_prettyPrint) {
      if (!isInline()) {
        _buf += '\n';
      }
      _indent++;
    }
    return *this;
  }

  /** Finishes the current tag as a self-closing element. */
  XMLBuilder& closeElementSelfClosing() {
    if (failed()) {
      return *this;
    }
    DEBUG_ASSERT(!_tags.empty());
    if (_tags.empty()) {
      return *this;
    }
    size_t count = 0;
    if (!addCount(count, _prettyPrint ? 3 : 2)) {
      return *this;
    }
    _buf += "/>";
    if (_prettyPrint && !isInline()) {
      _buf += '\n';
    }
    _tags.pop_back();
    return *this;
  }

  /** Closes the current element on its own line in pretty-print mode. */
  XMLBuilder& closeElement() {
    if (failed()) {
      return *this;
    }
    DEBUG_ASSERT(!_tags.empty());
    if (_tags.empty()) {
      return *this;
    }
    if (_prettyPrint && _indent <= 0) {
      fail();
      return *this;
    }
    auto indent = _prettyPrint ? _indent - 1 : _indent;
    size_t count = 0;
    if (!addIndentCount(count, indent) || !addCount(count, _tags.back().size()) ||
        !addCount(count, _prettyPrint ? 4 : 3)) {
      return *this;
    }
    if (!isInline()) {
      writeIndent(indent);
    }
    _buf += "</";
    _buf += _tags.back();
    _buf += '>';
    if (_prettyPrint) {
      if (!isInline()) {
        _buf += '\n';
      }
      _indent = indent;
    }
    _tags.pop_back();
    return *this;
  }

  /** Writes escaped inline text and closes the current element. */
  XMLBuilder& closeElementWithText(const std::string& text) {
    if (failed()) {
      return *this;
    }
    DEBUG_ASSERT(!_tags.empty());
    if (_tags.empty()) {
      return *this;
    }
    size_t count = 0;
    if (!addCount(count, _prettyPrint ? 5 : 4) || !addCount(count, _tags.back().size()) ||
        !addEscapedCount(count, text.data(), text.size(), false)) {
      return *this;
    }
    _buf += '>';
    writeEscaped(text.data(), text.size(), false);
    _buf += "</";
    _buf += _tags.back();
    _buf += '>';
    if (_prettyPrint && !isInline()) {
      _buf += '\n';
    }
    _tags.pop_back();
    return *this;
  }

  /** Appends text after accounting for XML escape expansion. */
  XMLBuilder& addTextContent(const std::string& text) {
    size_t count = 0;
    if (addEscapedCount(count, text.data(), text.size(), false)) {
      writeEscaped(text.data(), text.size(), false);
    }
    return *this;
  }

  /** Appends already-generated XML without recounting its generated elements. */
  XMLBuilder& addRawContent(const std::string& content) {
    size_t count = 0;
    if (addCount(count, content.size())) {
      _buf += content;
    }
    return *this;
  }

  /** Appends raw lines, adding the current indentation and line endings in pretty-print mode. */
  XMLBuilder& writeRawLine(const std::string& content) {
    if (failed()) {
      return *this;
    }
    size_t count = 0;
    size_t start = 0;
    while (start < content.size()) {
      auto end = content.find('\n', start);
      if (end == std::string::npos) {
        end = content.size();
      }
      if (!addIndentCount(count, _indent) || !addCount(count, end - start) ||
          (_prettyPrint && !addCount(count, 1))) {
        return *this;
      }
      start = end == content.size() ? end : end + 1;
    }
    start = 0;
    while (start < content.size()) {
      auto end = content.find('\n', start);
      if (end == std::string::npos) {
        end = content.size();
      }
      writeIndent(_indent);
      _buf.append(content, start, end - start);
      if (_prettyPrint) {
        _buf += '\n';
      }
      start = end == content.size() ? end : end + 1;
    }
    return *this;
  }

  /** Appends a comment, including its indentation and XML delimiters in the byte budget. */
  XMLBuilder& writeComment(const std::string& text) {
    size_t count = 0;
    if (!addIndentCount(count, _indent) || !addCount(count, text.size()) ||
        !addCount(count, _prettyPrint ? 10 : 9)) {
      return *this;
    }
    writeIndent(_indent);
    _buf += "<!-- ";
    _buf += text;
    _buf += " -->";
    if (_prettyPrint) {
      _buf += '\n';
    }
    return *this;
  }

  /** Reports a local failure or any failure latched by the shared export session. */
  bool failed() const {
    return _failed || (_budget && _budget->failed);
  }

  /** Returns the shared budget for nested writers, or null for unrestricted output. */
  std::shared_ptr<Budget> budget() const {
    return _budget;
  }

  /** Suppresses pretty-print indentation and newlines until endInline(). */
  XMLBuilder& beginInline() {
    if (_inlineDepth < std::numeric_limits<int>::max()) {
      _inlineDepth++;
    }
    return *this;
  }

  /** Restores pretty-print formatting after the matching beginInline(). */
  XMLBuilder& endInline(bool trailingNewline = false) {
    if (_inlineDepth > 0) {
      _inlineDepth--;
    }
    size_t count = 0;
    if (trailingNewline && _prettyPrint && !isInline() && addCount(count, 1)) {
      _buf += '\n';
    }
    return *this;
  }

  /** Moves out successful output; a failed session never releases partial XML. */
  std::string release() {
    if (failed()) {
      return {};
    }
    return std::move(_buf);
  }

 private:
  std::string _buf;
  std::vector<std::string> _tags;
  bool _prettyPrint;
  int _indentSpaces;
  int _indent = 0;
  int _inlineDepth = 0;
  std::shared_ptr<Budget> _budget;
  bool _failed = false;

  bool isInline() const {
    return _inlineDepth > 0;
  }

  void fail() {
    _failed = true;
    if (_budget) {
      _budget->failed = true;
    }
  }

  bool addCount(size_t& count, size_t additional) {
    if (failed()) {
      return false;
    }
    auto limit = _budget ? std::min(_budget->maxOutputBytes, _buf.max_size()) : _buf.max_size();
    if (_buf.size() > limit || count > limit - _buf.size() ||
        additional > limit - _buf.size() - count) {
      fail();
      return false;
    }
    count += additional;
    return true;
  }

  bool addIndentCount(size_t& count, int indent) {
    if (failed()) {
      return false;
    }
    if (!_prettyPrint) {
      return true;
    }
    if (indent < 0 || _indentSpaces < 0) {
      fail();
      return false;
    }
    auto levels = static_cast<size_t>(indent);
    auto spaces = static_cast<size_t>(_indentSpaces);
    if (spaces != 0 && levels > std::numeric_limits<size_t>::max() / spaces) {
      fail();
      return false;
    }
    return addCount(count, levels * spaces);
  }

  void writeIndent(int indent) {
    if (_prettyPrint && indent > 0) {
      _buf.append(static_cast<size_t>(indent) * static_cast<size_t>(_indentSpaces), ' ');
    }
  }

  XMLBuilder& attr(const char* name, const char* value) {
    if (failed()) {
      return *this;
    }
    auto length = std::strlen(value);
    size_t count = 0;
    if (!addCount(count, 4) || !addCount(count, std::strlen(name)) ||
        !addEscapedCount(count, value, length, true)) {
      return *this;
    }
    _buf += ' ';
    _buf += name;
    _buf += "=\"";
    writeEscaped(value, length, true);
    _buf += '"';
    return *this;
  }

  XMLBuilder& attr(const char* name, const std::string& value) {
    return attr(name, value.c_str());
  }

  bool addEscapedCount(size_t& count, const char* text, size_t length, bool attribute) {
    if (failed()) {
      return false;
    }
    for (size_t index = 0; index < length; index++) {
      auto replacement = Escape(text[index], attribute);
      if (!addCount(count, replacement ? std::strlen(replacement) : 1)) {
        return false;
      }
    }
    return true;
  }

  void writeEscaped(const char* text, size_t length, bool attribute) {
    for (size_t index = 0; index < length; index++) {
      auto replacement = Escape(text[index], attribute);
      if (replacement) {
        _buf += replacement;
      } else {
        _buf += text[index];
      }
    }
  }

  static const char* Escape(char value, bool attribute) {
    switch (value) {
      case '&':
        return "&amp;";
      case '<':
        return "&lt;";
      case '>':
        return attribute ? nullptr : "&gt;";
      case '"':
        return attribute ? "&quot;" : nullptr;
      case '\'':
        return attribute ? "&apos;" : nullptr;
      case '\n':
        return attribute ? "&#10;" : nullptr;
      case '\r':
        return attribute ? "&#13;" : nullptr;
      case '\t':
        return attribute ? "&#9;" : nullptr;
      default:
        return nullptr;
    }
  }

  static std::string formatFloat(float value) {
    return FloatToString(value);
  }
};

}  // namespace pagx
