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

#include "pagx/xml/XMLParser.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include "expat.h"

namespace pagx {

template <typename T, T* P>
struct OverloadedFunctionObject {
  template <typename... Args>
  auto operator()(Args&&... args) const -> decltype(P(std::forward<Args>(args)...)) {
    return P(std::forward<Args>(args)...);
  }
};

template <auto F>
using FunctionObject = OverloadedFunctionObject<std::remove_pointer_t<decltype(F)>, F>;

template <typename T, void (*P)(T*)>
class AutoTCallVProc : public std::unique_ptr<T, FunctionObject<P>> {
  using inherited = std::unique_ptr<T, FunctionObject<P>>;

 public:
  using inherited::inherited;
  AutoTCallVProc(const AutoTCallVProc&) = delete;
  AutoTCallVProc(AutoTCallVProc&& that) noexcept : inherited(std::move(that)) {
  }

  operator T*() const {
    return this->get();
  }
};

static const XML_Memory_Handling_Suite XML_alloc = {malloc, realloc, free};

namespace {

constexpr size_t MAX_INTERNAL_ENTITY_COUNT = 256;
constexpr int MAX_ENTITY_REFERENCE_DEPTH = 8;
constexpr size_t MIN_ENTITY_EXPANSION_LIMIT = 8u * 1024u * 1024u;
constexpr size_t MAX_ENTITY_REFERENCE_LENGTH = 256;

template <size_t N>
bool StartsWith(const std::string& text, size_t pos, const char (&token)[N]) {
  const size_t tokenLength = N - 1;
  return pos <= text.size() && text.size() - pos >= tokenLength &&
         text.compare(pos, tokenLength, token) == 0;
}

bool IsXmlWhitespace(char ch) {
  return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

bool FindCommentEnd(const std::string& input, size_t pos, size_t limit, size_t* afterEnd) {
  auto end = input.find("-->", pos + 4);
  if (end == std::string::npos || end + 3 > limit) {
    return false;
  }
  *afterEnd = end + 3;
  return true;
}

bool SkipQuotedString(const std::string& input, size_t pos, size_t limit, size_t* afterQuote) {
  char quote = input[pos];
  auto end = input.find(quote, pos + 1);
  if (end == std::string::npos || end >= limit) {
    return false;
  }
  *afterQuote = end + 1;
  return true;
}

bool SkipMarkupDeclaration(const std::string& input, size_t pos, size_t limit,
                           size_t* afterDeclaration) {
  while (pos < limit) {
    char ch = input[pos];
    if (ch == '"' || ch == '\'') {
      if (!SkipQuotedString(input, pos, limit, &pos)) {
        return false;
      }
      continue;
    }
    if (StartsWith(input, pos, "<!--")) {
      if (!FindCommentEnd(input, pos, limit, &pos)) {
        return false;
      }
      continue;
    }
    if (ch == '>') {
      *afterDeclaration = pos + 1;
      return true;
    }
    ++pos;
  }
  return false;
}

struct DoctypeLocation {
  size_t endPos = 0;
  size_t subsetBegin = 0;
  size_t subsetEnd = 0;
  bool hasSubset = false;
};

bool ScanDoctype(const std::string& input, size_t startPos, DoctypeLocation* location) {
  size_t pos = startPos + 9;
  size_t subsetBegin = 0;
  size_t subsetEnd = 0;
  size_t bracketDepth = 0;
  bool hasSubset = false;
  while (pos < input.size()) {
    char ch = input[pos];
    if (ch == '"' || ch == '\'') {
      if (!SkipQuotedString(input, pos, input.size(), &pos)) {
        return false;
      }
      continue;
    }
    if (StartsWith(input, pos, "<!--")) {
      if (!FindCommentEnd(input, pos, input.size(), &pos)) {
        return false;
      }
      continue;
    }
    if (!hasSubset && ch == '[') {
      hasSubset = true;
      subsetBegin = pos + 1;
      bracketDepth = 1;
      ++pos;
      continue;
    }
    if (hasSubset && bracketDepth > 0) {
      if (ch == '[') {
        ++bracketDepth;
      } else if (ch == ']') {
        --bracketDepth;
        if (bracketDepth == 0) {
          subsetEnd = pos;
        }
      }
      ++pos;
      continue;
    }
    if (ch == '>') {
      location->endPos = pos + 1;
      location->subsetBegin = subsetBegin;
      location->subsetEnd = subsetEnd;
      location->hasSubset = hasSubset;
      return true;
    }
    ++pos;
  }
  return false;
}

bool StripDoctypeDeclarations(const std::string& input, std::string* stripped,
                              std::vector<std::string>* subsets) {
  stripped->clear();
  stripped->reserve(input.size());
  size_t copyStart = 0;
  size_t pos = 0;
  while (pos < input.size()) {
    if (input[pos] != '<') {
      ++pos;
      continue;
    }
    if (StartsWith(input, pos, "<!--")) {
      size_t end = 0;
      if (!FindCommentEnd(input, pos, input.size(), &end)) {
        return false;
      }
      pos = end;
      continue;
    }
    if (StartsWith(input, pos, "<![CDATA[")) {
      auto end = input.find("]]>", pos + 9);
      if (end == std::string::npos) {
        return false;
      }
      pos = end + 3;
      continue;
    }
    if (StartsWith(input, pos, "<?")) {
      auto end = input.find("?>", pos + 2);
      if (end == std::string::npos) {
        return false;
      }
      pos = end + 2;
      continue;
    }
    if (StartsWith(input, pos, "<!DOCTYPE") &&
        (pos + 9 == input.size() || IsXmlWhitespace(input[pos + 9]))) {
      DoctypeLocation location = {};
      if (!ScanDoctype(input, pos, &location)) {
        return false;
      }
      stripped->append(input, copyStart, pos - copyStart);
      if (location.hasSubset) {
        subsets->push_back(
            input.substr(location.subsetBegin, location.subsetEnd - location.subsetBegin));
      }
      pos = location.endPos;
      copyStart = pos;
      continue;
    }
    if (StartsWith(input, pos, "<!")) {
      size_t end = 0;
      if (!SkipMarkupDeclaration(input, pos, input.size(), &end)) {
        return false;
      }
      pos = end;
      continue;
    }
    if (StartsWith(input, pos, "</")) {
      auto end = input.find('>', pos + 2);
      if (end == std::string::npos) {
        return false;
      }
      pos = end + 1;
      continue;
    }
    // Skip a start tag as a unit so '<!DOCTYPE' inside attribute values is not mistaken for a
    // declaration.
    ++pos;
    while (pos < input.size()) {
      char ch = input[pos];
      if (ch == '"' || ch == '\'') {
        if (!SkipQuotedString(input, pos, input.size(), &pos)) {
          return false;
        }
        continue;
      }
      if (ch == '>') {
        ++pos;
        break;
      }
      if (ch == '<') {
        break;
      }
      ++pos;
    }
  }
  stripped->append(input, copyStart, input.size() - copyStart);
  return true;
}

bool ParseEntityDeclaration(const std::string& input, size_t pos, size_t limit, std::string* name,
                            std::string* value, bool* isGeneralEntity, size_t* afterDeclaration) {
  *isGeneralEntity = false;
  while (pos < limit && IsXmlWhitespace(input[pos])) {
    ++pos;
  }
  if (pos >= limit) {
    return false;
  }
  if (input[pos] == '%') {
    return SkipMarkupDeclaration(input, pos, limit, afterDeclaration);
  }
  size_t nameStart = pos;
  while (pos < limit && !IsXmlWhitespace(input[pos]) && input[pos] != '>' && input[pos] != '<') {
    ++pos;
  }
  if (pos == nameStart) {
    return false;
  }
  *name = input.substr(nameStart, pos - nameStart);
  while (pos < limit && IsXmlWhitespace(input[pos])) {
    ++pos;
  }
  if (pos >= limit) {
    return false;
  }
  if (input[pos] != '"' && input[pos] != '\'') {
    // External entity declarations are skipped and never loaded.
    return SkipMarkupDeclaration(input, pos, limit, afterDeclaration);
  }
  char quote = input[pos];
  size_t valueStart = pos + 1;
  auto valueEnd = input.find(quote, valueStart);
  if (valueEnd == std::string::npos || valueEnd >= limit) {
    return false;
  }
  *value = input.substr(valueStart, valueEnd - valueStart);
  pos = valueEnd + 1;
  while (pos < limit && IsXmlWhitespace(input[pos])) {
    ++pos;
  }
  if (pos >= limit || input[pos] != '>') {
    return false;
  }
  *afterDeclaration = pos + 1;
  *isGeneralEntity = true;
  return true;
}

bool ParseInternalEntities(const std::string& subset,
                           std::unordered_map<std::string, std::string>* entities,
                           size_t* collectedCount) {
  size_t pos = 0;
  while (pos < subset.size()) {
    if (subset[pos] != '<') {
      if (subset[pos] == '%') {
        auto semi = subset.find(';', pos + 1);
        if (semi == std::string::npos) {
          return false;
        }
        pos = semi + 1;
        continue;
      }
      ++pos;
      continue;
    }
    if (StartsWith(subset, pos, "<!--")) {
      size_t end = 0;
      if (!FindCommentEnd(subset, pos, subset.size(), &end)) {
        return false;
      }
      pos = end;
      continue;
    }
    if (StartsWith(subset, pos, "<?")) {
      auto end = subset.find("?>", pos + 2);
      if (end == std::string::npos) {
        return false;
      }
      pos = end + 2;
      continue;
    }
    if (StartsWith(subset, pos, "<!ENTITY") && pos + 8 < subset.size() &&
        IsXmlWhitespace(subset[pos + 8])) {
      std::string name = {};
      std::string value = {};
      bool isGeneralEntity = false;
      size_t afterDeclaration = 0;
      if (!ParseEntityDeclaration(subset, pos + 8, subset.size(), &name, &value, &isGeneralEntity,
                                  &afterDeclaration)) {
        return false;
      }
      if (isGeneralEntity) {
        ++(*collectedCount);
        if (*collectedCount > MAX_INTERNAL_ENTITY_COUNT) {
          return false;
        }
        entities->emplace(std::move(name), std::move(value));
      }
      pos = afterDeclaration;
      continue;
    }
    if (StartsWith(subset, pos, "<!")) {
      size_t afterDeclaration = 0;
      if (!SkipMarkupDeclaration(subset, pos, subset.size(), &afterDeclaration)) {
        return false;
      }
      pos = afterDeclaration;
      continue;
    }
    ++pos;
  }
  return true;
}

bool IsPredefinedXmlEntity(const std::string& name) {
  return name == "amp" || name == "lt" || name == "gt" || name == "quot" || name == "apos";
}

class XmlEntityExpander {
 public:
  XmlEntityExpander(const std::unordered_map<std::string, std::string>& entities, size_t limit)
      : _entities(entities), _limit(limit) {
  }

  bool ExpandDocument(const std::string& document, std::string* output) {
    output->clear();
    output->reserve(std::min(document.size(), _limit));
    size_t pos = 0;
    size_t copyStart = 0;
    while (pos < document.size()) {
      if (document[pos] == '<') {
        if (StartsWith(document, pos, "<!--")) {
          size_t end = 0;
          if (!FindCommentEnd(document, pos, document.size(), &end) ||
              !CopyVerbatimSection(document, pos, end, &copyStart, output)) {
            return false;
          }
          pos = end;
          continue;
        }
        if (StartsWith(document, pos, "<![CDATA[")) {
          auto end = document.find("]]>", pos + 9);
          if (end == std::string::npos ||
              !CopyVerbatimSection(document, pos, end + 3, &copyStart, output)) {
            return false;
          }
          pos = end + 3;
          continue;
        }
        if (StartsWith(document, pos, "<?")) {
          auto end = document.find("?>", pos + 2);
          if (end == std::string::npos ||
              !CopyVerbatimSection(document, pos, end + 2, &copyStart, output)) {
            return false;
          }
          pos = end + 2;
          continue;
        }
        ++pos;
        continue;
      }
      if (document[pos] == '&') {
        std::string referenceName = {};
        size_t afterReference = 0;
        if (!ParseEntityReference(document, pos, &referenceName, &afterReference)) {
          ++pos;
          continue;
        }
        if (!referenceName.empty() && referenceName[0] != '#' &&
            !IsPredefinedXmlEntity(referenceName) &&
            _entities.find(referenceName) != _entities.end()) {
          if (!AppendRange(document.data() + copyStart, pos - copyStart, output)) {
            return false;
          }
          if (!ExpandEntity(referenceName, 1, output)) {
            return false;
          }
          pos = afterReference;
          copyStart = pos;
          continue;
        }
        pos = afterReference;
        continue;
      }
      ++pos;
    }
    return AppendRange(document.data() + copyStart, document.size() - copyStart, output);
  }

 private:
  bool ParseEntityReference(const std::string& text, size_t ampPos, std::string* name,
                            size_t* afterReference) const {
    const size_t maxSemi = ampPos + 1 + MAX_ENTITY_REFERENCE_LENGTH;
    size_t semi = ampPos + 1;
    while (semi <= maxSemi && semi < text.size() && text[semi] != ';') {
      ++semi;
    }
    if (semi > maxSemi || semi >= text.size() || semi == ampPos + 1) {
      return false;
    }
    *name = text.substr(ampPos + 1, semi - ampPos - 1);
    *afterReference = semi + 1;
    return true;
  }

  bool AppendRange(const char* data, size_t length, std::string* output) const {
    if (length == 0) {
      return true;
    }
    if (output->size() > _limit || length > _limit - output->size()) {
      return false;
    }
    output->append(data, length);
    return true;
  }

  bool CopyVerbatimSection(const std::string& document, size_t pos, size_t end, size_t* copyStart,
                           std::string* output) const {
    if (!AppendRange(document.data() + *copyStart, pos - *copyStart, output)) {
      return false;
    }
    *copyStart = end;
    return AppendRange(document.data() + pos, end - pos, output);
  }

  bool ExpandEntity(const std::string& name, int depth, std::string* output) {
    if (depth > MAX_ENTITY_REFERENCE_DEPTH || _active.count(name) != 0) {
      return false;
    }
    auto it = _entities.find(name);
    if (it == _entities.end()) {
      return false;
    }
    _active.insert(name);
    bool success = ExpandValue(it->second, depth, output);
    _active.erase(name);
    return success;
  }

  bool ExpandValue(const std::string& value, int depth, std::string* output) {
    size_t pos = 0;
    size_t copyStart = 0;
    while (pos < value.size()) {
      if (value[pos] != '&') {
        ++pos;
        continue;
      }
      std::string referenceName = {};
      size_t afterReference = 0;
      if (!ParseEntityReference(value, pos, &referenceName, &afterReference)) {
        ++pos;
        continue;
      }
      if (referenceName.empty() || referenceName[0] == '#' ||
          IsPredefinedXmlEntity(referenceName)) {
        pos = afterReference;
        continue;
      }
      if (_entities.find(referenceName) == _entities.end()) {
        pos = afterReference;
        continue;
      }
      if (!AppendRange(value.data() + copyStart, pos - copyStart, output)) {
        return false;
      }
      if (!ExpandEntity(referenceName, depth + 1, output)) {
        return false;
      }
      pos = afterReference;
      copyStart = pos;
    }
    return AppendRange(value.data() + copyStart, value.size() - copyStart, output);
  }

  const std::unordered_map<std::string, std::string>& _entities;
  size_t _limit = 0;
  std::unordered_set<std::string> _active = {};
};

bool PreprocessXml(const std::string& input, std::string* output) {
  std::string stripped = {};
  std::vector<std::string> subsets = {};
  if (!StripDoctypeDeclarations(input, &stripped, &subsets)) {
    return false;
  }
  std::unordered_map<std::string, std::string> entities = {};
  size_t entityCount = 0;
  for (const auto& subset : subsets) {
    if (!ParseInternalEntities(subset, &entities, &entityCount)) {
      return false;
    }
  }
  size_t growthLimit = MIN_ENTITY_EXPANSION_LIMIT;
  if (input.size() <= std::numeric_limits<size_t>::max() / 4) {
    growthLimit = std::max(growthLimit, input.size() * 4);
  }
  XmlEntityExpander expander(entities, growthLimit);
  return expander.ExpandDocument(stripped, output);
}

// Entities can only be declared in a DOCTYPE, so documents without one skip preprocessing.
bool ContainsDoctypeDeclaration(const uint8_t* data, size_t length) {
  static constexpr const char DOCTYPE_PREFIX[] = "<!DOCTYPE";
  constexpr size_t DOCTYPE_PREFIX_LENGTH = sizeof(DOCTYPE_PREFIX) - 1;
  if (data == nullptr || length < DOCTYPE_PREFIX_LENGTH) {
    return false;
  }
  auto begin = reinterpret_cast<const char*>(data);
  auto end = begin + length;
  return std::search(begin, end, DOCTYPE_PREFIX, DOCTYPE_PREFIX + DOCTYPE_PREFIX_LENGTH) != end;
}

}  // namespace

struct ParsingContext {
  explicit ParsingContext(XMLParser* parser);

  bool flushText();
  void discardBufferedWhitespace();
  void appendText(const char* txt, size_t len);
  bool startElement(const char* element);
  bool addAttribute(const char* name, const char* value);
  bool endElement(const char* element);

  AutoTCallVProc<std::remove_pointer_t<XML_Parser>, XML_ParserFree> _XMLParser = nullptr;

 private:
  XMLParser* _parser = nullptr;
  std::string _bufferedText = {};
};

ParsingContext::ParsingContext(XMLParser* parser)
    : _XMLParser(XML_ParserCreate_MM(nullptr, &XML_alloc, nullptr)), _parser(parser) {
}

bool ParsingContext::flushText() {
  if (!_bufferedText.empty()) {
    bool stop = _parser->text(_bufferedText);
    _bufferedText.clear();
    return stop;
  }
  return false;
}

void ParsingContext::discardBufferedWhitespace() {
  if (_bufferedText.find_first_not_of(" \n\r\t") == std::string::npos) {
    _bufferedText.clear();
  }
}

void ParsingContext::appendText(const char* txt, size_t len) {
  _bufferedText.insert(_bufferedText.end(), txt, &txt[len]);
}

bool ParsingContext::startElement(const char* element) {
  return _parser->startElement(element);
}

bool ParsingContext::addAttribute(const char* name, const char* value) {
  return _parser->addAttribute(name, value);
}

bool ParsingContext::endElement(const char* element) {
  return _parser->endElement(element);
}

namespace {

#define HANDLER_CONTEXT(arg, name) ParsingContext* name = static_cast<ParsingContext*>(arg)

void XMLCALL start_element_handler(void* data, const char* tag, const char** attributes) {
  HANDLER_CONTEXT(data, context);
  if (context->flushText()) {
    XML_StopParser(context->_XMLParser, XML_FALSE);
    return;
  }

  if (context->startElement(tag)) {
    XML_StopParser(context->_XMLParser, XML_FALSE);
    return;
  }

  for (size_t i = 0; attributes[i]; i += 2) {
    if (context->addAttribute(attributes[i], attributes[i + 1])) {
      XML_StopParser(context->_XMLParser, XML_FALSE);
      return;
    }
  }
}

void XMLCALL end_element_handler(void* data, const char* tag) {
  HANDLER_CONTEXT(data, context);
  if (context->flushText()) {
    XML_StopParser(context->_XMLParser, XML_FALSE);
    return;
  }

  if (context->endElement(tag)) {
    XML_StopParser(context->_XMLParser, XML_FALSE);
  }
}

void XMLCALL text_handler(void* data, const char* txt, int len) {
  HANDLER_CONTEXT(data, context);
  context->appendText(txt, static_cast<size_t>(len));
}

void XMLCALL start_cdata_handler(void* data) {
  HANDLER_CONTEXT(data, context);
  // Discard any pure whitespace text buffered before the CDATA section (e.g. formatting
  // indentation between the element start tag and the CDATA section).
  context->discardBufferedWhitespace();
}

void XMLCALL end_cdata_handler(void* data) {
  HANDLER_CONTEXT(data, context);
  // Flush the CDATA content immediately so that any trailing whitespace after the CDATA section
  // does not get merged with it.
  if (context->flushText()) {
    XML_StopParser(context->_XMLParser, XML_FALSE);
  }
}

void XMLCALL entity_decl_handler(void* data, const XML_Char* /*entityName*/,
                                 int /*is_parameter_entity*/, const XML_Char* /*value*/,
                                 int /*value_length*/, const XML_Char* /*base*/,
                                 const XML_Char* /*systemId*/, const XML_Char* /*publicId*/,
                                 const XML_Char* /*notationName*/) {
  HANDLER_CONTEXT(data, context);
  // Disable entity processing to inhibit internal entity expansion. See expat CVE-2013-0340.
  XML_StopParser(context->_XMLParser, XML_FALSE);
}

}  // anonymous namespace

XMLParser::XMLParser() = default;
XMLParser::~XMLParser() = default;

bool XMLParser::parse(const uint8_t* data, size_t length) {
  if (data == nullptr || length == 0) {
    return false;
  }
  if (length > static_cast<size_t>(std::numeric_limits<int>::max())) {
    return false;
  }

  const char* parseData = reinterpret_cast<const char*>(data);
  size_t parseLength = length;
  std::string expanded = {};
  if (ContainsDoctypeDeclaration(data, length)) {
    std::string input(parseData, length);
    if (!PreprocessXml(input, &expanded)) {
      return false;
    }
    if (expanded.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
      return false;
    }
    parseData = expanded.data();
    parseLength = expanded.size();
  }

  ParsingContext parsingContext(this);
  if (!parsingContext._XMLParser) {
    return false;
  }
  _expatParser = parsingContext._XMLParser.get();

  XML_SetUserData(parsingContext._XMLParser, &parsingContext);
  XML_SetElementHandler(parsingContext._XMLParser, start_element_handler, end_element_handler);
  XML_SetCharacterDataHandler(parsingContext._XMLParser, text_handler);
  XML_SetCdataSectionHandler(parsingContext._XMLParser, start_cdata_handler, end_cdata_handler);
  XML_SetEntityDeclHandler(parsingContext._XMLParser, entity_decl_handler);

  auto status =
      XML_Parse(parsingContext._XMLParser, parseData, static_cast<int>(parseLength), true);

  _expatParser = nullptr;

  return XML_STATUS_ERROR != status;
}

bool XMLParser::parseFile(const std::string& filePath) {
  FILE* file = fopen(filePath.c_str(), "rb");
  if (!file) {
    return false;
  }

  fseek(file, 0, SEEK_END);
  long fileSize = ftell(file);
  fseek(file, 0, SEEK_SET);

  if (fileSize <= 0) {
    fclose(file);
    return false;
  }

  std::string content;
  content.resize(static_cast<size_t>(fileSize));
  size_t bytesRead = fread(&content[0], 1, static_cast<size_t>(fileSize), file);
  fclose(file);

  if (bytesRead != static_cast<size_t>(fileSize)) {
    return false;
  }

  return parse(reinterpret_cast<const uint8_t*>(content.data()), content.size());
}

bool XMLParser::startElement(const char* element) {
  return this->onStartElement(element);
}

bool XMLParser::addAttribute(const char* name, const char* value) {
  return this->onAddAttribute(name, value);
}

bool XMLParser::endElement(const char* element) {
  return this->onEndElement(element);
}

bool XMLParser::text(const std::string& text) {
  return this->onText(text);
}

int XMLParser::currentLine() const {
  if (!_expatParser) {
    return 0;
  }
  return static_cast<int>(XML_GetCurrentLineNumber(static_cast<XML_Parser>(_expatParser)));
}

}  // namespace pagx
