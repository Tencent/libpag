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

#include <set>
#include "pagx/HTMLExporter.h"
#include "pagx/html/d2c/D2CNode.h"

namespace pagx {
class HTMLWriterContext;
namespace d2c {
class Converter;
}

struct HTMLPageContent {
  std::string head;
  std::string body;
  std::string language;
  std::string scopeAttribute;
};

HTMLExportOptions NormalizeHTMLExportOptions(const HTMLExportOptions& options);

std::string FontLinks(const HTMLD2COptions& options,
                      const std::map<std::string, std::set<int>>& weights);

std::string BuildHTML(PAGXDocument& doc, const d2c::Frame& frame, HTMLOutputMode mode,
                      const HTMLExportRequest& options, HTMLWriterContext& context,
                      d2c::Converter* converter, HTMLD2CFrameReport& report, bool exportAnimations,
                      std::string* errorMsg, const d2c::D2CNode* prepared = nullptr);
}  // namespace pagx
