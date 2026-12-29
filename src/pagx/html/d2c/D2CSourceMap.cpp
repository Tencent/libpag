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

#include "pagx/html/d2c/D2CSourceMap.h"
#include <unordered_set>
#include "pagx/html/HTMLBuilder.h"
#include "pagx/html/d2c/D2CConverter.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/utils/StringParser.h"

namespace pagx::d2c {
namespace {
std::string Attr(const std::string& name, const std::string& value) {
  return " " + name + "=\"" + HTMLBuilder::EscapeAttr(value) + "\"";
}
std::string Identity(const Node& node, bool definition, const std::string* exportId = nullptr) {
  std::map<std::string, std::string> fields;
  if (!node.id.empty()) fields["node-id"] = node.id;
  fields["node-type"] = NodeTypeName(node.nodeType());
  if (node.nodeType() == NodeType::Layer) fields["name"] = static_cast<const Layer&>(node).name;
  for (const auto& [key, value] : node.customData) {
    if (definition ? IsValidCustomDataKey(key) && key.rfind("pagx-", 0) != 0
                   : key == "node-id" || key == "node-type" || key == "name" ||
                         key.rfind("component-", 0) == 0)
      fields[key] = value;
  }
  if (exportId) fields["node-id"] = *exportId;
  std::string out;
  for (const auto& [key, value] : fields) out += Attr("data-" + key, value);
  return out;
}
void AppendDesignChildren(const Node* node, std::vector<const Node*>& pending) {
  switch (node->nodeType()) {
    case NodeType::Group:
    case NodeType::TextBox: {
      const auto& children = static_cast<const Group*>(node)->elements;
      pending.insert(pending.end(), children.rbegin(), children.rend());
      break;
    }
    case NodeType::Fill:
      pending.push_back(static_cast<const Fill*>(node)->color);
      break;
    case NodeType::Stroke:
      pending.push_back(static_cast<const Stroke*>(node)->color);
      break;
    case NodeType::Path:
      pending.push_back(static_cast<const Path*>(node)->data);
      break;
    case NodeType::TextPath:
      pending.push_back(static_cast<const TextPath*>(node)->path);
      break;
    case NodeType::TextModifier: {
      const auto& selectors = static_cast<const TextModifier*>(node)->selectors;
      pending.insert(pending.end(), selectors.rbegin(), selectors.rend());
      break;
    }
    case NodeType::LinearGradient:
    case NodeType::RadialGradient:
    case NodeType::ConicGradient:
    case NodeType::DiamondGradient: {
      const auto& stops = static_cast<const Gradient*>(node)->colorStops;
      pending.insert(pending.end(), stops.rbegin(), stops.rend());
      break;
    }
    case NodeType::ImagePattern:
      pending.push_back(static_cast<const ImagePattern*>(node)->image);
      break;
    case NodeType::Text:
      for (auto* run : static_cast<const Text*>(node)->glyphRuns) {
        if (run) pending.push_back(run->font);
      }
      break;
    default:
      break;
  }
}

// Non-layer paint nodes can be shared by unrelated layers. Record their metadata under
// each owning definition, without copying their geometry, glyph outlines or binary resources.
void Contributors(std::string& out, const Layer& layer) {
  std::vector<const Node*> nodes(layer.contents.rbegin(), layer.contents.rend());
  nodes.insert(nodes.end(), layer.filters.rbegin(), layer.filters.rend());
  nodes.insert(nodes.end(), layer.styles.rbegin(), layer.styles.rend());
  std::unordered_set<const Node*> seen;
  while (!nodes.empty()) {
    auto* n = nodes.back();
    nodes.pop_back();
    if (!n || !seen.insert(n).second) continue;
    if (!n->id.empty() || !n->customData.empty()) out += "<span" + Identity(*n, true) + "></span>";
    AppendDesignChildren(n, nodes);
  }
}
}  // namespace

SourceMap::SourceMap(const Layer* frame, const std::vector<Layer*>& roots,
                     const Converter& converter) {
  std::vector<const Node*> pending;
  auto ref = [&](const Node* node) {
    auto [it, added] = definitions.emplace(node, definitions.size() + 1);
    if (added) pending.push_back(node);
    return std::to_string(it->second);
  };
  auto edge = [&](const Node* node) {
    if (node) records += "<span" + Attr("data-pagx-source-ref", ref(node)) + "></span>";
  };
  records = "<template" + Attr("data-pagx-source-map", "") + ">";
  if (frame) edge(frame);
  else
    for (auto* layer : roots) edge(layer);
  for (size_t i = 0; i < pending.size(); ++i) {
    auto* node = pending[i];
    records +=
        "<span" + Attr("data-pagx-source-def", std::to_string(i + 1)) + Identity(*node, true);
    if (node->nodeType() == NodeType::Composition) {
      records += ">";
      for (auto* layer : static_cast<const Composition*>(node)->layers) edge(layer);
    } else {
      auto* layer = static_cast<const Layer*>(node);
      if (auto* reason = converter.omitted(layer)) records += Attr("data-pagx-omitted", reason);
      if (layer->mask) records += Attr("data-pagx-mask-ref", ref(layer->mask));
      if (layer->composition) records += Attr("data-pagx-composition-ref", ref(layer->composition));
      records += ">";
      for (auto* child : layer->children) edge(child);
      Contributors(records, *layer);
    }
    records += "</span>\n";
  }
  records += "</template>\n";
}

std::string SourceMap::references(const Layer* layer, const std::vector<const Layer*>& instances) {
  auto it = definitions.find(layer);
  if (it == definitions.end()) return {};
  std::string out = Attr("data-pagx-owner", std::to_string(++owners)) +
                    Attr("data-pagx-source-ref", std::to_string(it->second));
  std::string path;
  for (auto* instance : instances) {
    if (!path.empty()) path += " ";
    path += std::to_string(definitions.at(instance));
  }
  if (!path.empty()) out += Attr("data-pagx-instance-path", path);
  return out;
}

std::string SourceMap::attributes(const D2CNode& n, bool placeholder) {
  if (n.kind == Kind::Slot || !n.source) return {};
  auto out = references(n.source, n.instances);
  if (out.empty()) return {};
  out += Identity(*n.source, false, placeholder && !n.sourceId.empty() ? &n.sourceId : nullptr);
  if (n.componentSource && n.componentSource != n.source) {
    out += Attr("data-pagx-component-ref", std::to_string(definitions.at(n.componentSource)));
    for (const auto& [k, v] : std::map<std::string, std::string>(
             n.componentSource->customData.begin(), n.componentSource->customData.end()))
      if (k.rfind("component-", 0) == 0 && !n.source->customData.count(k))
        out += Attr("data-" + k, v);
  }
  return out;
}
}  // namespace pagx::d2c
