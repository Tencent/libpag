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

#include "cli/VerifyXML.h"
#include <libxml/xmlschemas.h>
#include "cli/FormatUtils.h"
#include "pagx_xsd.h"

namespace pagx::cli {

void BuildLineNodeMap(xmlNodePtr node, LineNodeMap& map) {
  for (auto cur = node; cur != nullptr; cur = cur->next) {
    if (cur->type == XML_ELEMENT_NODE) {
      map.insert({static_cast<int>(cur->line), cur});
      BuildLineNodeMap(cur->children, map);
    }
  }
}

// ============================================================================
// XSD Schema Validation
// ============================================================================

static void XsdValidationCallback(void* ctx, const xmlError* error) {
  if (error == nullptr || error->message == nullptr) {
    return;
  }
  // Skip errors about "data-*" attributes — PAGX allows custom data attributes on any element
  // but XSD cannot express prefix-based wildcard attributes.
  std::string msg(error->message);
  if (msg.find("data-") != std::string::npos && msg.find("attribute") != std::string::npos) {
    return;
  }
  // Trim trailing newline.
  while (!msg.empty() && msg.back() == '\n') {
    msg.pop_back();
  }
  auto* diags = static_cast<std::vector<VerifyDiagnostic>*>(ctx);
  int line = error->line > 0 ? error->line : 0;
  diags->push_back({{line}, msg});
}

void RunXsdValidation(xmlDocPtr xmlDoc, std::vector<VerifyDiagnostic>& diagnostics) {
  auto& xsdContent = PagxXsdContent();
  auto* parserCtxt =
      xmlSchemaNewMemParserCtxt(xsdContent.data(), static_cast<int>(xsdContent.size()));
  if (parserCtxt == nullptr) {
    return;
  }
  auto* schema = xmlSchemaParse(parserCtxt);
  xmlSchemaFreeParserCtxt(parserCtxt);
  if (schema == nullptr) {
    return;
  }
  auto* validCtxt = xmlSchemaNewValidCtxt(schema);
  if (validCtxt == nullptr) {
    xmlSchemaFree(schema);
    return;
  }
  xmlSchemaSetValidStructuredErrors(validCtxt, XsdValidationCallback, &diagnostics);
  xmlSchemaValidateDoc(validCtxt, xmlDoc);
  xmlSchemaFreeValidCtxt(validCtxt);
  xmlSchemaFree(schema);
}

xmlNodePtr FindXmlNode(const LineNodeMap& map, int sourceLine, const char* elementName) {
  auto range = map.equal_range(sourceLine);
  for (auto it = range.first; it != range.second; ++it) {
    if (xmlStrcmp(it->second->name, reinterpret_cast<const xmlChar*>(elementName)) == 0) {
      return it->second;
    }
  }
  return nullptr;
}

static void StripAttribute(xmlNodePtr node, const char* attrName) {
  auto* attr = xmlHasProp(node, reinterpret_cast<const xmlChar*>(attrName));
  if (attr != nullptr) {
    xmlRemoveProp(attr);
  }
}

static void StripDataAttributes(xmlNodePtr node) {
  auto* attr = node->properties;
  while (attr != nullptr) {
    auto* next = attr->next;
    auto name = std::string(reinterpret_cast<const char*>(attr->name));
    if (name.compare(0, 5, "data-") == 0) {
      xmlRemoveProp(attr);
    }
    attr = next;
  }
}

static void StripCommonAttrsRecursive(xmlNodePtr node) {
  for (auto cur = node; cur != nullptr; cur = cur->next) {
    if (cur->type != XML_ELEMENT_NODE) {
      continue;
    }
    StripAttribute(cur, "id");
    StripAttribute(cur, "name");
    StripDataAttributes(cur);
    StripCommonAttrsRecursive(cur->children);
  }
}

std::string GenerateNodeSignature(xmlNodePtr node, const std::vector<const char*>& extraStripAttrs,
                                  bool stripChildIdentity) {
  auto* copy = xmlCopyNode(node, 1);
  if (copy == nullptr) {
    return {};
  }
  ReorderAttributesRecursive(copy);
  if (stripChildIdentity) {
    StripCommonAttrsRecursive(copy);
  } else {
    StripAttribute(copy, "id");
    StripAttribute(copy, "name");
    StripDataAttributes(copy);
  }
  for (auto* attr : extraStripAttrs) {
    StripAttribute(copy, attr);
  }
  std::string output;
  SerializeNode(output, copy, 0, 2);
  xmlFreeNode(copy);
  return output;
}

std::string SerializePainterSignature(xmlNodePtr groupNode) {
  std::string sig;
  bool foundPainter = false;
  for (auto child = groupNode->children; child != nullptr; child = child->next) {
    if (child->type != XML_ELEMENT_NODE) {
      continue;
    }
    auto childName = std::string(reinterpret_cast<const char*>(child->name));
    bool isPainter = (childName == "Fill" || childName == "Stroke");
    if (isPainter) {
      foundPainter = true;
      sig += GenerateNodeSignature(child, {});
    } else if (foundPainter) {
      break;
    }
  }
  return sig;
}

// Attributes to strip from the root Layer node for Composition extraction comparison.
// These are positional/identity attributes that don't affect the structural content.
// clang-format off
static const std::vector<const char*> LAYER_ROOT_STRIP_ATTRS = {
    "x", "y", "matrix", "matrix3D", "anchor",
    "left", "right", "top", "bottom", "centerX", "centerY",
    "flex", "includeInLayout",
};
// clang-format on

std::string GenerateLayerSignature(const LineNodeMap& lineNodeMap, int sourceLine) {
  auto* xmlNode = FindXmlNode(lineNodeMap, sourceLine, "Layer");
  if (xmlNode == nullptr) {
    return {};
  }
  // The instance can retain the root's identity, but sharing a Composition would merge the
  // identities of its descendants. Keep those attributes when comparing candidate subtrees.
  return GenerateNodeSignature(xmlNode, LAYER_ROOT_STRIP_ATTRS, false);
}

}  // namespace pagx::cli
