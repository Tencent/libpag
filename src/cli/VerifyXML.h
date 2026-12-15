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

#include <libxml/tree.h>
#include <string>
#include <unordered_map>
#include <vector>

namespace pagx::cli {

struct VerifyDiagnostic {
  std::vector<int> lines;
  std::string message;
};

using LineNodeMap = std::unordered_multimap<int, xmlNodePtr>;

void BuildLineNodeMap(xmlNodePtr node, LineNodeMap& map);
void RunXsdValidation(xmlDocPtr xmlDoc, std::vector<VerifyDiagnostic>& diagnostics);
xmlNodePtr FindXmlNode(const LineNodeMap& map, int sourceLine, const char* elementName);
std::string GenerateNodeSignature(xmlNodePtr node, const std::vector<const char*>& extraStripAttrs,
                                  bool stripChildIdentity = true);
std::string SerializePainterSignature(xmlNodePtr groupNode);
std::string GenerateLayerSignature(const LineNodeMap& lineNodeMap, int sourceLine);

}  // namespace pagx::cli
