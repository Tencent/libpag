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

#include "cli/CommandLayout.h"
#include <libxml/parser.h>
#include <cmath>
#include <cstring>
#include <iostream>
#include <sstream>
#include <vector>
#include "cli/CliUtils.h"
#include "cli/FormatUtils.h"
#include "cli/XPathQuery.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LayoutNode.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/utils/StringParser.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/layers/Layer.h"

namespace pagx::cli {

// ============================================================================
// Data Structures
// ============================================================================

struct CheckRect {
  float x = 0;
  float y = 0;
  float width = 0;
  float height = 0;
};

struct LayoutAttrs {
  LayoutMode layoutMode = LayoutMode::None;
  float gap = 0;
  float flex = 0;
  Padding padding = {};
  Alignment alignment = Alignment::Stretch;
  Arrangement arrangement = Arrangement::Start;
  bool includeInLayout = true;
  bool clipToBounds = false;
};

struct CheckNode {
  std::string tagName;
  std::string id;
  int index = -1;
  int line = 0;
  const Layer* layer = nullptr;
  CheckRect bounds;
  LayoutAttrs attrs;
  std::vector<std::shared_ptr<CheckNode>> children;
};

struct LayoutOptions {
  std::string inputFile;
  std::string id;
  std::string xpath;
  int depth = 0;
  bool jsonOutput = false;
  bool renderBounds = false;
  FontOptions fontOptions = {};
};

// ============================================================================
// Element Tree Building
// ============================================================================

static void BuildElementNodes(const std::vector<Element*>& elements,
                              std::vector<std::shared_ptr<CheckNode>>& out, float parentX,
                              float parentY) {
  for (int i = 0; i < static_cast<int>(elements.size()); ++i) {
    auto* element = elements[i];
    auto* layoutNode = pagx::LayoutNode::AsLayoutNode(element);
    if (!layoutNode) {
      continue;
    }
    auto bounds = layoutNode->layoutBounds();

    auto node = std::make_shared<CheckNode>();
    node->tagName = cli::NodeTypeName(element->nodeType());
    node->id = element->id;
    node->index = i;
    node->line = element->sourceLine;
    node->bounds = {parentX + bounds.x, parentY + bounds.y, bounds.width, bounds.height};

    if (element->nodeType() == NodeType::Group || element->nodeType() == NodeType::TextBox) {
      auto* group = static_cast<const Group*>(element);
      if (!group->elements.empty()) {
        std::vector<std::shared_ptr<CheckNode>> groupChildren;
        BuildElementNodes(group->elements, groupChildren, node->bounds.x, node->bounds.y);
        if (!groupChildren.empty()) {
          node->children = std::move(groupChildren);
        }
      }
    }

    out.push_back(node);
  }
}

// ============================================================================
// Layer Tree Building
// ============================================================================

// A Layer may interleave its elements and child Layers in the source file, while the document
// model keeps them in two separate lists. Merge both lists back into source order by line number.
// Nodes without line information (e.g. loaded from a .pag file) keep elements before child Layers.
static std::vector<std::shared_ptr<CheckNode>> MergeInSourceOrder(
    const std::vector<std::shared_ptr<CheckNode>>& elementNodes,
    const std::vector<std::shared_ptr<CheckNode>>& childLayerNodes) {
  std::vector<std::shared_ptr<CheckNode>> result;
  result.reserve(elementNodes.size() + childLayerNodes.size());
  size_t elementIndex = 0;
  size_t layerIndex = 0;
  while (elementIndex < elementNodes.size() && layerIndex < childLayerNodes.size()) {
    int elementLine = elementNodes[elementIndex]->line;
    int layerLine = childLayerNodes[layerIndex]->line;
    if (elementLine >= 0 && layerLine >= 0 && layerLine < elementLine) {
      result.push_back(childLayerNodes[layerIndex++]);
    } else {
      result.push_back(elementNodes[elementIndex++]);
    }
  }
  result.insert(result.end(), elementNodes.begin() + static_cast<std::ptrdiff_t>(elementIndex),
                elementNodes.end());
  result.insert(result.end(), childLayerNodes.begin() + static_cast<std::ptrdiff_t>(layerIndex),
                childLayerNodes.end());
  return result;
}

static std::shared_ptr<CheckNode> BuildLayoutTree(const Layer* layer, float parentX, float parentY,
                                                  int indexInParent, int maxDepth,
                                                  int currentDepth = 0) {
  if (layer == nullptr) {
    return nullptr;
  }

  auto node = std::make_shared<CheckNode>();
  node->tagName = "Layer";
  node->id = layer->id;
  node->index = indexInParent;
  node->line = layer->sourceLine;
  node->layer = layer;

  auto lb = layer->layoutBounds();
  node->bounds = {parentX + lb.x, parentY + lb.y, lb.width, lb.height};

  node->attrs.layoutMode = layer->layout;
  node->attrs.gap = layer->gap;
  node->attrs.flex = layer->flex;
  node->attrs.padding = layer->padding;
  node->attrs.alignment = layer->alignment;
  node->attrs.arrangement = layer->arrangement;
  node->attrs.includeInLayout = layer->includeInLayout;
  node->attrs.clipToBounds = layer->clipToBounds;

  std::vector<std::shared_ptr<CheckNode>> elementNodes;
  std::vector<std::shared_ptr<CheckNode>> childLayerNodes;

  if (!layer->contents.empty()) {
    BuildElementNodes(layer->contents, elementNodes, node->bounds.x, node->bounds.y);
  }

  if (maxDepth <= 0 || currentDepth < maxDepth) {
    for (int i = 0; i < static_cast<int>(layer->children.size()); ++i) {
      auto childNode = BuildLayoutTree(layer->children[i], node->bounds.x, node->bounds.y, i,
                                       maxDepth, currentDepth + 1);
      if (childNode) {
        childLayerNodes.push_back(childNode);
      }
    }
  }

  auto allChildren = MergeInSourceOrder(elementNodes, childLayerNodes);
  if (!allChildren.empty()) {
    node->children = std::move(allChildren);
  }

  return node;
}

// ============================================================================
// XML Output
// ============================================================================

static void PrintNodeXml(std::ostream& os, const CheckNode& node, int indent) {
  std::string pad(indent * 2, ' ');
  os << pad << "<" << node.tagName;

  // id attribute
  if (!node.id.empty()) {
    os << " id=\"" << EscapeXmlAttr(node.id) << "\"";
  }

  if (node.layer != nullptr && node.layer->role != LayerRole::None) {
    os << " role=\"" << LayerRoleToString(node.layer->role) << "\"";
  }

  // line attribute
  if (node.line >= 0) {
    os << " line=\"" << node.line << "\"";
  }

  // bounds attribute
  WriteBoundsAttr(os, node.bounds.x, node.bounds.y, node.bounds.width, node.bounds.height);

  // Layout attributes (only non-default values, only for Layer nodes)
  if (node.tagName == "Layer") {
    const auto& a = node.attrs;
    WriteLayoutAttrs(os, a.layoutMode, a.gap, a.flex, a.padding, a.alignment, a.arrangement,
                     a.includeInLayout, a.clipToBounds);
  }

  if (node.children.empty()) {
    os << "/>\n";
    return;
  }

  os << ">\n";

  // Child nodes
  for (const auto& child : node.children) {
    PrintNodeXml(os, *child, indent + 1);
  }

  os << pad << "</" << node.tagName << ">\n";
}

// ============================================================================
// JSON Output
// ============================================================================

static void WriteJsonRect(std::ostream& os, const char* key, float x, float y, float width,
                          float height) {
  os << ", \"" << key << "\": [" << FormatFloat(x) << ", " << FormatFloat(y) << ", "
     << FormatFloat(width) << ", " << FormatFloat(height) << "]";
}

static void CollectNodeJson(const CheckNode& node, int depth, const LayerBuildResult* renderResult,
                            std::vector<std::string>& out) {
  std::ostringstream os;
  os << "{";
  if (node.line >= 0) {
    os << "\"line\": " << node.line << ", ";
  }
  os << "\"tag\": \"" << node.tagName << "\"";
  if (node.layer != nullptr) {
    os << ", \"id\": \"" << EscapeJson(node.layer->id) << "\", \"name\": \""
       << EscapeJson(node.layer->name) << "\"";
  }
  os << ", \"depth\": " << depth;
  if (node.layer != nullptr && !node.layer->visible) {
    os << ", \"visible\": false";
  }
  if (node.layer != nullptr && node.layer->role != LayerRole::None) {
    os << ", \"role\": \"" << LayerRoleToString(node.layer->role) << "\"";
  }
  WriteJsonRect(os, "layoutBounds", node.bounds.x, node.bounds.y, node.bounds.width,
                node.bounds.height);
  if (node.layer != nullptr && renderResult != nullptr) {
    auto tgfxLayer = renderResult->getLayer(node.layer);
    if (tgfxLayer != nullptr) {
      auto bounds = tgfxLayer->getBounds(renderResult->root.get(), true);
      WriteJsonRect(os, "renderBounds", bounds.left, bounds.top, bounds.width(), bounds.height());
    }
  }
  os << "}";
  out.push_back(os.str());
  for (const auto& child : node.children) {
    CollectNodeJson(*child, depth + 1, renderResult, out);
  }
}

static int PrintLayoutJson(PAGXDocument* document, bool includeRenderBounds) {
  std::vector<std::shared_ptr<CheckNode>> roots = {};
  for (int i = 0; i < static_cast<int>(document->layers.size()); ++i) {
    auto node = BuildLayoutTree(document->layers[i], 0, 0, i, 0);
    if (node) {
      roots.push_back(node);
    }
  }

  LayerBuildResult buildResult = {};
  if (includeRenderBounds) {
    buildResult = LayerBuilder::BuildWithMap(document);
    if (buildResult.root == nullptr) {
      std::cerr << "pagx layout: failed to build layer tree\n";
      return 1;
    }
  }

  std::vector<std::string> nodes = {};
  for (const auto& root : roots) {
    CollectNodeJson(*root, 0, includeRenderBounds ? &buildResult : nullptr, nodes);
  }

  std::cout << "{\n"
            << "  \"version\": 1,\n"
            << "  \"document\": {\"width\": " << FormatFloat(document->width)
            << ", \"height\": " << FormatFloat(document->height) << "},\n"
            << "  \"nodes\": [";
  for (size_t i = 0; i < nodes.size(); ++i) {
    std::cout << (i == 0 ? "\n    " : ",\n    ") << nodes[i];
  }
  std::cout << (nodes.empty() ? "]\n" : "\n  ]\n") << "}\n";
  return 0;
}

// ============================================================================
// Public API
// ============================================================================

std::string GenerateLayoutXml(const PAGXDocument* doc, const Layer* targetLayer) {
  std::ostringstream oss;
  oss << "<layout>\n";
  if (targetLayer != nullptr) {
    auto lb = targetLayer->layoutBounds();
    auto node = BuildLayoutTree(targetLayer, -lb.x, -lb.y, 0, 0);
    if (node) {
      PrintNodeXml(oss, *node, 1);
    }
  } else {
    oss << "  <pagx width=\"" << static_cast<int>(doc->width) << "\" height=\""
        << static_cast<int>(doc->height) << "\">\n";
    for (int i = 0; i < static_cast<int>(doc->layers.size()); ++i) {
      auto node = BuildLayoutTree(doc->layers[i], 0, 0, i, 0);
      if (node) {
        PrintNodeXml(oss, *node, 2);
      }
    }
    oss << "  </pagx>\n";
  }
  oss << "</layout>\n";
  return oss.str();
}

// ============================================================================
// Command
// ============================================================================

static void PrintUsage() {
  std::cout
      << "Usage: pagx layout [options] <file.pagx>\n"
      << "\n"
      << "Display layout structure of a PAGX file in XML format. Outputs the full\n"
      << "layout tree with bounds (x,y,width,height) for all Layers and elements.\n"
      << "Bounds keep up to 3 decimals.\n"
      << "\n"
      << "Options:\n"
      << "  --id <id>             Limit scope to the Layer with the specified id\n"
      << "  --xpath <expr>        Limit scope to Layers matched by XPath expression\n"
      << "  --depth <n>           Limit Layer nesting depth (0 or negative = unlimited)\n"
      << "  --json                Output all Layers and elements as a JSON node list in\n"
      << "                        document order, with bounds in document coordinates.\n"
      << "                        Cannot be combined with --id, --xpath or --depth\n"
      << "  --render-bounds       With --json, also output the rendered pixel bounds of\n"
      << "                        each Layer (including stroke, shadows, and blur)\n"
      << "  --font <path[#index]> Register a font file, optionally selecting a face of a TTC\n"
         "                        collection (can be specified multiple times)\n"
      << "  --font-key <family|style>\n"
         "                        Register the preceding --font under this key instead of\n"
         "                        the names stored in the file; the style may be empty\n"
      << "  --fallback <path[#index]|name>\n"
         "                        Add a fallback font file or system font name (can be\n"
         "                        specified multiple times)\n"
      << "  -h, --help            Show this help message\n";
}

static int ParseOptions(int argc, char* argv[], LayoutOptions* opts) {
  for (int i = 1; i < argc; ++i) {
    if (strcmp(argv[i], "--id") == 0) {
      if (i + 1 >= argc) {
        std::cerr << "pagx layout: --id requires an argument\n";
        return 1;
      }
      opts->id = argv[++i];
    } else if (strcmp(argv[i], "--xpath") == 0) {
      if (i + 1 >= argc) {
        std::cerr << "pagx layout: --xpath requires an argument\n";
        return 1;
      }
      opts->xpath = argv[++i];
    } else if (strcmp(argv[i], "--depth") == 0) {
      if (i + 1 >= argc) {
        std::cerr << "pagx layout: --depth requires an argument\n";
        return 1;
      }
      opts->depth = atoi(argv[++i]);
    } else if (strcmp(argv[i], "--json") == 0) {
      opts->jsonOutput = true;
    } else if (strcmp(argv[i], "--render-bounds") == 0) {
      opts->renderBounds = true;
    } else if (strcmp(argv[i], "--font") == 0 || strcmp(argv[i], "--font-key") == 0 ||
               strcmp(argv[i], "--fallback") == 0) {
      if (opts->fontOptions.ParseArgument(argc, argv, &i, "pagx layout") < 0) {
        return 2;
      }
    } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
      PrintUsage();
      return -1;
    } else if (argv[i][0] == '-') {
      std::cerr << "pagx layout: unknown option '" << argv[i] << "'\n";
      return 1;
    } else {
      opts->inputFile = argv[i];
    }
  }
  if (opts->inputFile.empty()) {
    std::cerr << "pagx layout: missing input file\n";
    return 1;
  }
  if (!opts->id.empty() && !opts->xpath.empty()) {
    std::cerr << "pagx layout: --id and --xpath are mutually exclusive\n";
    return 1;
  }
  if (opts->jsonOutput && (!opts->id.empty() || !opts->xpath.empty() || opts->depth > 0)) {
    std::cerr << "pagx layout: --json cannot be combined with --id, --xpath or --depth\n";
    return 1;
  }
  if (opts->renderBounds && !opts->jsonOutput) {
    std::cerr << "pagx layout: --render-bounds requires --json\n";
    return 1;
  }
  return 0;
}

int RunLayout(int argc, char* argv[]) {
  LayoutOptions opts;
  int rc = ParseOptions(argc, argv, &opts);
  if (rc != 0) {
    return rc == -1 ? 0 : rc;
  }

  auto document = LoadDocument(opts.inputFile, "pagx layout");
  if (document == nullptr) {
    return 1;
  }
  if (document->hasUnresolvedImports()) {
    std::cerr << "pagx layout: error: unresolved import directive, run 'pagx resolve' first\n";
    return 1;
  }

  // Without font arguments the document keeps its own font configuration (an imported document may
  // carry a font stack). Passing any replaces it, matching how pagx render builds its config.
  if (opts.fontOptions.fonts.empty() && opts.fontOptions.fallbacks.empty()) {
    document->applyLayout();
  } else {
    FontConfig fontConfig = {};
    if (!LoadFontConfig(&fontConfig, opts.fontOptions.fonts, opts.fontOptions.fallbacks,
                        "pagx layout")) {
      return 1;
    }
    document->applyLayout(&fontConfig);
  }

  if (opts.jsonOutput) {
    return PrintLayoutJson(document.get(), opts.renderBounds);
  }

  // Resolve target layers.
  std::vector<const Layer*> targetLayers;
  if (!opts.id.empty()) {
    auto* layer = document->findNode<Layer>(opts.id);
    if (layer == nullptr) {
      std::cerr << "pagx layout: node not found: " << opts.id << "\n";
      return 1;
    }
    targetLayers.push_back(layer);
  } else if (!opts.xpath.empty()) {
    auto xmlDoc = xmlReadFile(opts.inputFile.c_str(), nullptr, XML_PARSE_NONET);
    if (xmlDoc == nullptr) {
      std::cerr << "pagx layout: failed to parse XML from '" << opts.inputFile << "'\n";
      return 1;
    }
    auto matched = EvaluateXPath(xmlDoc, opts.xpath, document.get());
    xmlFreeDoc(xmlDoc);
    if (matched.empty()) {
      std::cerr << "pagx layout: no layers matched xpath '" << opts.xpath << "'\n";
      return 1;
    }
    for (auto* layer : matched) {
      targetLayers.push_back(layer);
    }
  } else {
    for (const auto* layer : document->layers) {
      targetLayers.push_back(layer);
    }
  }

  // Build layout tree. Use the target layer's own position as the coordinate origin so that
  // bounds are output relative to the specified root (matching --id / --xpath expectation).
  std::vector<std::shared_ptr<CheckNode>> results;
  bool scopedQuery = !opts.id.empty() || !opts.xpath.empty();
  for (int i = 0; i < static_cast<int>(targetLayers.size()); ++i) {
    auto lb = targetLayers[i]->layoutBounds();
    float originX = scopedQuery ? -lb.x : 0;
    float originY = scopedQuery ? -lb.y : 0;
    auto node = BuildLayoutTree(targetLayers[i], originX, originY, i, opts.depth);
    if (node) {
      results.push_back(node);
    }
  }

  // Output XML.
  bool hasTargetScope = !opts.id.empty() || !opts.xpath.empty();
  std::cout << "<layout>\n";
  if (!hasTargetScope) {
    auto docWidth = static_cast<int>(document->width);
    auto docHeight = static_cast<int>(document->height);
    std::cout << "  <pagx width=\"" << docWidth << "\" height=\"" << docHeight << "\">\n";
  }
  int contentIndent = hasTargetScope ? 1 : 2;
  for (const auto& node : results) {
    PrintNodeXml(std::cout, *node, contentIndent);
  }
  if (!hasTargetScope) {
    std::cout << "  </pagx>\n";
  }
  std::cout << "</layout>\n";

  return 0;
}

}  // namespace pagx::cli
