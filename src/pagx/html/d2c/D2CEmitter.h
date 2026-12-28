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
#include <filesystem>
#include <set>
#include <string_view>
#include <unordered_map>
#include "pagx/html/HTMLPage.h"
#include "pagx/html/d2c/D2CConverter.h"
#include "pagx/html/d2c/D2CSourceMap.h"

namespace pagx {
class HTMLWriterContext;
namespace d2c {
class Assets {
 public:
  explicit Assets(HTMLWriterContext& context) : context(context) {
  }
  std::string resolve(const Image* image);
  std::string rasterURL(const Data* png);
  std::string error = {};

 private:
  HTMLWriterContext& context;
  std::map<const Image*, std::string> images = {};
  std::map<const Data*, std::string> externalURLs = {};
  std::unordered_map<std::string_view, std::string> rasterURLs = {};
};

class Emitter {
 public:
  Emitter(const HTMLD2COptions& options, HTMLD2CFrameReport& report, Assets& assets, SourceMap& sources)
      : options(options), report(report), assets(assets), sources(sources) {
  }
  HTMLPageContent content(const D2CNode& page, HTMLOutputMode mode);

 private:
  const HTMLD2COptions& options;
  HTMLD2CFrameReport& report;
  Assets& assets;
  SourceMap& sources;
  std::optional<Point> origin = {};
  std::string dominant = {};
  std::map<std::string, std::string> fonts = {};
  std::map<std::string, std::set<int>> weights = {};
  std::map<Style, std::string> names = {};
  std::map<std::string, size_t> suffix = {};
  std::set<std::string> usedNames = {"page", "page-wrap", "ph", "ph-img", "ph-icon", "sprite"};
  std::vector<std::pair<std::string, Style>> rules = {};
  std::map<std::string, size_t> components = {};
  std::set<std::string> templated = {};
  std::string templates = {};
  std::map<std::string, std::string> symbols = {};
  std::string sprite = {};
  size_t inlineVectors = 0;
  bool hasBoundedColumns = false;
  std::set<std::string> authoredVariables = {};
  std::string unitVariable = "--u";
  void prepare(const D2CNode& page);
  std::string classFor(const std::string& hint, const Style& style, bool before = false);
  std::string font(const TextRun& run);
  std::string symbol(const SvgContent& svg);
  Style nodeStyle(const D2CNode& node, bool parentRow, bool image, bool parentStretch = false);
  std::string runHTML(const D2CNode& node);
  void emit(const D2CNode& n, const D2CNode& parent, bool relative, bool negativeGap,
            std::string& out);
  void emitChildren(const D2CNode& n, std::string& out);
  std::string stylesheet(const Style& root, const std::string& selector, float width) const;
  std::string headLinks() const;
};
}  // namespace d2c
}  // namespace pagx
