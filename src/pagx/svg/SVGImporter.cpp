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

#include "pagx/SVGImporter.h"
#include <woff2/decode.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include "pagx/DocumentAccess.h"
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/runtime/MatrixDecompose.h"
#include "pagx/svg/SVGBlendMode.h"
#include "pagx/svg/SVGCssRules.h"
#include "pagx/svg/SVGFilterParser.h"
#include "pagx/svg/SVGParserContext.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/svg/SVGTransformParser.h"
#include "pagx/types/TextBaseline.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/CSSFontStyle.h"
#include "pagx/utils/ResourcePath.h"
#include "pagx/utils/StringParser.h"
#include "pagx/xml/XMLDOM.h"
#include "renderer/ToTGFX.h"
#include "renderer/UTF8Utils.h"
#include "tgfx/core/Font.h"
#include "tgfx/core/Path.h"
#include "tgfx/core/PathMeasure.h"
#include "tgfx/core/Typeface.h"

namespace pagx {

static constexpr float DEFAULT_FONT_SIZE = 16.0f;
static const char SoftLightRootKey[] = "\x01softlight-root";

static bool ParseInternalFloat(const std::string& value, float* result) {
  if (value.empty() || result == nullptr) return false;
  char* end = nullptr;
  float parsed = std::strtof(value.c_str(), &end);
  if (end == value.c_str() || *end != '\0' || !std::isfinite(parsed)) return false;
  *result = parsed;
  return true;
}

static constexpr const char* SVG_NAMESPACE_URI = "http://www.w3.org/2000/svg";

static bool IsSvgElement(const std::shared_ptr<DOMNode>& node) {
  if (node == nullptr || node->type != DOMNodeType::Element) {
    return false;
  }
  return node->namespaceUri.empty() || node->namespaceUri == SVG_NAMESPACE_URI;
}

struct DomNodeBorrowedDeleter {
  void operator()(DOMNode*) const {
  }
};

// Non-owning shared_ptr view for walking DOM parent chains during parsing.
static std::shared_ptr<DOMNode> BorrowDomNode(const DOMNode* node) {
  if (node == nullptr) {
    return nullptr;
  }
  return std::shared_ptr<DOMNode>(const_cast<DOMNode*>(node), DomNodeBorrowedDeleter{});
}

static bool IsInheritValue(const std::string& value);

static std::string ResolveStyleValue(const std::string& value, const std::string& inheritedValue);

static std::string ToLowerAscii(std::string value);

static Matrix ComputeViewBoxMatrix(const std::vector<float>& viewBox, float vpW, float vpH,
                                   const std::string& preserveAspectRatio);

static std::string ResolveImageHref(const std::shared_ptr<DOMNode>& imageElement,
                                    const std::string& href);

std::shared_ptr<PAGXDocument> SVGImporter::Parse(const std::string& filePath,
                                                 const Options& options) {
  SVGParserContext parser(options);
  auto doc = parser.parseFile(filePath);
  if (doc) {
    // Convert relative paths to absolute paths
    std::string basePath = {};
    auto lastSlash = filePath.find_last_of("/\\");
    if (lastSlash != std::string::npos) {
      basePath = filePath.substr(0, lastSlash + 1);
    }
    if (!basePath.empty()) {
      for (auto& node : doc->nodes) {
        if (node->nodeType() == NodeType::Image) {
          auto* image = static_cast<Image*>(node.get());
          if (IsRelativeFilePath(image->filePath)) {
            image->filePath = basePath + image->filePath;
          }
        }
      }
    }
  }
  return doc;
}

std::shared_ptr<PAGXDocument> SVGImporter::Parse(const uint8_t* data, size_t length,
                                                 const Options& options) {
  SVGParserContext parser(options);
  return parser.parse(data, length);
}

std::shared_ptr<PAGXDocument> SVGImporter::ParseString(const std::string& svgContent,
                                                       const Options& options) {
  return Parse(reinterpret_cast<const uint8_t*>(svgContent.data()), svgContent.size(), options);
}
// ============== SVGParserContext ==============

SVGParserContext::SVGParserContext(const SVGImporter::Options& options) : _options(options) {
}

std::shared_ptr<PAGXDocument> SVGParserContext::parse(const uint8_t* data, size_t length) {
  if (!data || length == 0) {
    return nullptr;
  }

  auto dom = XMLDOM::Make(data, length);
  if (!dom) {
    return nullptr;
  }

  return parseDOM(dom);
}

std::shared_ptr<PAGXDocument> SVGParserContext::parseFile(const std::string& filePath) {
  auto dom = XMLDOM::MakeFromFile(filePath);
  if (!dom) {
    return nullptr;
  }

  return parseDOM(dom);
}

// Mask/clip reference layers are converted with visible=false so mergeAdjacentLayers keeps them
// separate. Restore visible afterwards: consumers that read the mask node's visible flag (e.g.
// CoCraft) need true to enable masking; the mask reference itself is what keeps the layer from
// being rendered as regular content (the renderer sets tgfx maskOwner via setMask, mirroring
// LayerBuilder::resolvePendingMasks' own setVisible(true)).
static void RestoreMaskLayerVisibility(Layer* layer);

// SVG resolves mask/clipPath content in the user space of the referencing element, while every
// converted mask layer is hoisted to the document root. Baking the referencing element's
// accumulated matrix into the mask layer keeps the mask geometry at the SVG position.
static void BakeMaskOwnerSpace(Layer* layer, const Matrix& parentMatrix) {
  if (layer == nullptr) {
    return;
  }
  Matrix global = parentMatrix * layer->matrix;
  if (layer->mask != nullptr) {
    layer->mask->matrix = global * layer->mask->matrix;
  }
  for (auto* child : layer->children) {
    BakeMaskOwnerSpace(child, global);
  }
}

std::shared_ptr<PAGXDocument> SVGParserContext::parseDOM(const std::shared_ptr<XMLDOM>& dom) {
  auto root = dom->getRootNode();
  if (!root || root->name != "svg" || !IsSvgElement(root)) {
    return nullptr;
  }

  // Parse viewBox and dimensions.
  // viewBox defines the content coordinate space (sourceW × sourceH). The final document
  // size (targetW × targetH) is determined by: external target > SVG width/height > viewBox.
  // When targetW × targetH differs from sourceW × sourceH, a uniform scale + center offset
  // matrix is applied to map content into the target area.
  auto viewBox = parseViewBox(getAttribute(root, "viewBox"));
  float sourceW = 0;
  float sourceH = 0;

  if (viewBox.size() >= 4) {
    _viewBoxWidth = viewBox[2];
    _viewBoxHeight = viewBox[3];
    sourceW = _viewBoxWidth;
    sourceH = _viewBoxHeight;
  } else {
    sourceW = parseLength(getAttribute(root, "width"), 0);
    sourceH = parseLength(getAttribute(root, "height"), 0);
    _viewBoxWidth = sourceW;
    _viewBoxHeight = sourceH;
  }

  // A zero-size SVG (e.g. a hidden `<svg width="0" height="0">` that only hosts
  // <defs>, a common pattern in snapshotted HTML) is legal but paints nothing.
  // Return an empty document rather than failing the whole import: the caller
  // gets a valid result with no layers, and any visible siblings still resolve.
  if (!std::isfinite(sourceW) || !std::isfinite(sourceH) || sourceW <= 0 || sourceH <= 0) {
    return PAGXDocument::Make(0, 0);
  }

  // Determine target dimensions: external target > SVG explicit size > viewBox size.
  float targetW = sourceW;
  float targetH = sourceH;
  bool hasExternalTarget = !std::isnan(_options.targetWidth) && !std::isnan(_options.targetHeight);
  if (hasExternalTarget) {
    targetW = _options.targetWidth;
    targetH = _options.targetHeight;
  } else if (viewBox.size() >= 4) {
    // When viewBox is present, check if SVG has explicit width/height that differ.
    float svgW = parseLength(getAttribute(root, "width"), 0);
    float svgH = parseLength(getAttribute(root, "height"), 0);
    if (svgW > 0 && svgH > 0) {
      targetW = svgW;
      targetH = svgH;
    }
  }

  if (!std::isfinite(targetW) || !std::isfinite(targetH) || targetW <= 0 || targetH <= 0) {
    return PAGXDocument::Make(0, 0);
  }

  _document = PAGXDocument::Make(targetW, targetH);
  parseCustomData(root, _document.get());

  // Collect all IDs from the SVG to avoid conflicts when generating new IDs.
  collectAllIds(root);
  // Keeps the document root reachable from the recursive importer.
  _elementsById[SoftLightRootKey] = root;

  // First pass: collect defs.
  auto child = root->getFirstChild();
  while (child) {
    if (IsSvgElement(child) && child->name == "defs") {
      parseDefs(child);
    }
    child = child->getNextSibling();
  }

  // Parse <style> elements anywhere in the document.
  CollectSvgStyleRules(root, &_cssStyleRules);
  collectWoff2FontFaces(root);

  // Second pass: count references to gradients/patterns.
  // This determines which ColorSources should be extracted to resources.
  countColorSourceReferences(root);

  // Collect SMIL animation elements grouped by their parent graphics element. Must run before
  // convertToLayer so the converter knows which elements have animations and can assign ids /
  // create Groups accordingly.
  collectSMILAnimations(root);

  // Map viewBox coordinates into the target viewport honoring the root preserveAspectRatio value.
  // The mapping is folded into a single converted layer below or carried by a root wrapper layer.
  const std::string preserveAspectRatio = getAttribute(root, "preserveAspectRatio");
  Matrix contentMatrix = Matrix::Identity();
  if (viewBox.size() >= 4) {
    contentMatrix = ComputeViewBoxMatrix(viewBox, targetW, targetH, preserveAspectRatio);
  } else if (targetW != sourceW || targetH != sourceH) {
    contentMatrix =
        ComputeViewBoxMatrix({0, 0, sourceW, sourceH}, targetW, targetH, preserveAspectRatio);
  }
  bool needsContentTransform = !contentMatrix.isIdentity();

  // Compute initial inherited style from the root <svg> element.
  InheritedStyle rootStyle = {};
  rootStyle = computeInheritedStyle(root, rootStyle);

  // Collect converted layers.
  std::vector<Layer*> convertedLayers;
  child = root->getFirstChild();
  while (child) {
    if (IsSvgElement(child) && child->name != "defs") {
      auto layer = convertToLayer(child, rootStyle);
      if (layer) {
        convertedLayers.push_back(layer);
      }
    }
    child = child->getNextSibling();
  }

  // Add collected mask layers (invisible, used as mask references) before other layers.
  if (!_maskLayers.empty()) {
    std::vector<Layer*> allLayers;
    allLayers.reserve(_maskLayers.size() + convertedLayers.size());
    allLayers.insert(allLayers.end(), _maskLayers.begin(), _maskLayers.end());
    allLayers.insert(allLayers.end(), convertedLayers.begin(), convertedLayers.end());
    convertedLayers = std::move(allLayers);
    _maskLayers.clear();
  }

  // Merge adjacent layers with the same geometry (optimize Fill + Stroke into one Layer).
  mergeAdjacentLayers(convertedLayers);

  // Mask reference layers were kept invisible for the merge pass above; restore visible for
  // downstream consumers once merging is done.
  for (auto* layer : convertedLayers) {
    RestoreMaskLayerVisibility(layer);
  }

  // Mask layers sit at the document root, so the referencing element's accumulated matrix has to
  // be baked in before any viewBox wrapper introduces a shared parent transform.
  for (auto* layer : convertedLayers) {
    BakeMaskOwnerSpace(layer, Matrix::Identity());
  }

  // Apply content transform if needed. The viewBox -> target mapping must affect both the
  // converted layer's own contents AND any child layers (e.g. nested <g>) it owns. When there
  // is exactly one converted layer, pre-multiply the transform onto that layer's matrix so the
  // mapping covers the whole subtree without introducing an extra wrapper. Otherwise wrap all
  // layers in a fresh root layer that carries the transform.
  if (needsContentTransform) {
    if (convertedLayers.size() == 1) {
      auto* singleLayer = convertedLayers[0];
      singleLayer->matrix = contentMatrix * singleLayer->matrix;
      _contentMatrix = contentMatrix;
      _contentMatrixBakedIntoLayer = true;
      _contentMatrixLayer = singleLayer;
      _document->layers.push_back(singleLayer);
    } else {
      auto rootLayer = _document->makeNode<Layer>();
      rootLayer->matrix = contentMatrix;
      for (auto& layer : convertedLayers) {
        rootLayer->children.push_back(layer);
      }
      _document->layers.push_back(rootLayer);
    }
  } else {
    for (auto& layer : convertedLayers) {
      _document->layers.push_back(layer);
    }
  }

  // Build the SMIL Animation node (if any) and attach an AnimationTimeline to a root layer.
  // When the document has multiple top-level layers, wrap them in a new root layer to host the
  // timeline; single-layer documents reuse that layer directly.
  if (!_smilAnimations.empty()) {
    Layer* animationRootLayer = nullptr;
    if (_document->layers.size() == 1) {
      animationRootLayer = _document->layers[0];
    } else if (_document->layers.size() > 1) {
      animationRootLayer = _document->makeNode<Layer>();
      animationRootLayer->children = std::move(_document->layers);
      _document->layers.clear();
      _document->layers.push_back(animationRootLayer);
    }
    buildAnimation(animationRootLayer);
  }

  return _document;
}
void SVGParserContext::parseDefs(const std::shared_ptr<DOMNode>& defsNode) {
  if (!IsSvgElement(defsNode)) {
    return;
  }
  auto child = defsNode->getFirstChild();
  while (child) {
    if (IsSvgElement(child)) {
      std::string id = getAttribute(child, "id");
      if (!id.empty()) {
        _defs[id] = child;
      }
      if (child->name == "defs") {
        parseDefs(child);
      }
    }
    child = child->getNextSibling();
  }
}
static void EnsureOpaqueClipMaskFill(const std::shared_ptr<PAGXDocument>& document, Layer* layer);

// Splits "angle cx cy" style transform parameters into numbers.
static std::vector<float> ParseTransformParams(const std::string& value) {
  std::vector<float> params = {};
  std::string token = {};
  for (char ch : value) {
    if (ch == ',' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
      if (!token.empty()) {
        params.push_back(strtof(token.c_str(), nullptr));
        token.clear();
      }
      continue;
    }
    token.push_back(ch);
  }
  if (!token.empty()) {
    params.push_back(strtof(token.c_str(), nullptr));
  }
  return params;
}

static std::string TrimWhitespace(const std::string& value);

struct SoftLightInnerShadowParams {
  float offsetX = 0.0f;
  float offsetY = 0.0f;
  float blurX = 0.0f;
  float blurY = 0.0f;
  Color color = {0.0f, 0.0f, 0.0f, 1.0f};
  BlendMode blendMode = BlendMode::Normal;
  std::shared_ptr<DOMNode> blurNode = nullptr;
  std::shared_ptr<DOMNode> offsetNode = nullptr;
  std::shared_ptr<DOMNode> colorNode = nullptr;
};

struct SoftLightInnerShadowGroupData {
  std::shared_ptr<DOMNode> sourceGroup = nullptr;
  std::vector<SoftLightInnerShadowParams> shadows = {};
};

static bool SoftLightParseStrictFloatList(const std::string& value, std::vector<float>* result) {
  result->clear();
  const char* ptr = value.c_str();
  const char* end = ptr + value.size();
  while (ptr < end) {
    while (ptr < end && (std::isspace(static_cast<unsigned char>(*ptr)) != 0 || *ptr == ',')) {
      ++ptr;
    }
    if (ptr >= end) {
      break;
    }
    char* next = nullptr;
    float number = std::strtof(ptr, &next);
    if (next == ptr || !std::isfinite(number)) {
      return false;
    }
    result->push_back(number);
    ptr = next;
  }
  return !result->empty();
}

static bool SoftLightParseStrictFloat(const std::string& value, float* result) {
  std::vector<float> values = {};
  if (!SoftLightParseStrictFloatList(value, &values) || values.size() != 1) {
    return false;
  }
  *result = values[0];
  return true;
}

static bool SoftLightHasOnlyAllowedAttributes(const std::shared_ptr<DOMNode>& node,
                                              const char* const* allowed, size_t count) {
  for (const auto& attribute : node->attributes) {
    bool found = false;
    for (size_t index = 0; index < count; ++index) {
      if (attribute.name == allowed[index]) {
        found = true;
        break;
      }
    }
    if (!found) {
      return false;
    }
  }
  return true;
}

static bool SoftLightHasAttributeValue(const std::shared_ptr<DOMNode>& node, const char* name,
                                       const std::string& expected) {
  const std::string* value = node->findAttribute(name);
  return value != nullptr && TrimWhitespace(*value) == expected;
}

static bool SoftLightParseLocalUrlReference(const std::string& raw, std::string* id) {
  std::string value = TrimWhitespace(raw);
  if (value.size() < 7 || value.compare(0, 4, "url(") != 0 || value.back() != ')') {
    return false;
  }
  std::string inner = TrimWhitespace(value.substr(4, value.size() - 5));
  if (inner.size() >= 2 && ((inner.front() == '"' && inner.back() == '"') ||
                            (inner.front() == '\'' && inner.back() == '\''))) {
    inner = TrimWhitespace(inner.substr(1, inner.size() - 2));
  }
  if (inner.size() < 2 || inner.front() != '#' ||
      inner.find_first_of(" \t\r\n") != std::string::npos) {
    return false;
  }
  *id = inner.substr(1);
  return !id->empty();
}

static bool SoftLightDomReferencesFilter(const std::shared_ptr<DOMNode>& node,
                                         const std::string& filterId) {
  if (node == nullptr || !IsSvgElement(node)) {
    return false;
  }
  if (node->type == DOMNodeType::Element) {
    const std::string* filter = node->findAttribute("filter");
    std::string refId = {};
    if (filter != nullptr && SoftLightParseLocalUrlReference(*filter, &refId) &&
        refId == filterId) {
      return true;
    }
  }
  for (auto child = node->getFirstChild(); child; child = child->getNextSibling()) {
    if (SoftLightDomReferencesFilter(child, filterId)) {
      return true;
    }
  }
  return false;
}

static bool SoftLightParseHrefReference(const std::shared_ptr<DOMNode>& node,
                                        const std::string& sourceId) {
  const std::string* href = node->findAttribute("href");
  const std::string* xlinkHref = node->findAttribute("xlink:href");
  if (href == nullptr && xlinkHref == nullptr) {
    return false;
  }
  if (href != nullptr && xlinkHref != nullptr &&
      TrimWhitespace(*href) != TrimWhitespace(*xlinkHref)) {
    return false;
  }
  std::string value = TrimWhitespace(href != nullptr ? *href : *xlinkHref);
  return value.size() > 1 && value.front() == '#' ? value.substr(1) == sourceId : false;
}

static bool SoftLightParseMixBlendStyle(const std::shared_ptr<DOMNode>& node,
                                        BlendMode* blendMode) {
  const std::string* styleAttr = node->findAttribute("style");
  if (styleAttr == nullptr) {
    return false;
  }
  const std::string& style = *styleAttr;
  size_t position = 0;
  bool found = false;
  while (position < style.size()) {
    size_t end = style.find(';', position);
    if (end == std::string::npos) {
      end = style.size();
    }
    std::string declaration = TrimWhitespace(style.substr(position, end - position));
    if (!declaration.empty()) {
      size_t colon = declaration.find(':');
      if (colon == std::string::npos) {
        return false;
      }
      std::string name = TrimWhitespace(declaration.substr(0, colon));
      std::string value = TrimWhitespace(declaration.substr(colon + 1));
      if (name != "mix-blend-mode" || value.empty() || found) {
        return false;
      }
      found = true;
      BlendMode parsed = SVGBlendModeFromString(value);
      if (parsed == BlendMode::Normal || BlendModeToFEBlendString(parsed) == nullptr) {
        return false;
      }
      *blendMode = parsed;
    }
    position = end + 1;
  }
  return found;
}

static bool SoftLightAllowedAnimationAttribute(const std::string& primitiveName,
                                               const std::string& attributeName) {
  if (primitiveName == "feGaussianBlur") {
    return attributeName == "stdDeviation";
  }
  if (primitiveName == "feOffset") {
    return attributeName == "dx" || attributeName == "dy";
  }
  if (primitiveName == "feColorMatrix") {
    return attributeName == "values";
  }
  return false;
}

static bool SoftLightParseClockHostNode(const std::shared_ptr<DOMNode>& node) {
  if (node == nullptr || node->name != "animate" || node->getFirstChild() != nullptr) {
    return false;
  }
  static const char* const allowedAttributes[] = {"id",     "href",  "xlink:href", "attributeName",
                                                  "values", "begin", "dur",        "fill"};
  if (!SoftLightHasOnlyAllowedAttributes(node, allowedAttributes, 8)) {
    return false;
  }
  const std::string* id = node->findAttribute("id");
  if (id == nullptr || id->empty()) {
    return false;
  }
  const std::string* href = node->findAttribute("href");
  const std::string* xlinkHref = node->findAttribute("xlink:href");
  const std::string* effectiveHref = href != nullptr ? href : xlinkHref;
  if (effectiveHref == nullptr || TrimWhitespace(*effectiveHref) != "#" + *id) {
    return false;
  }
  if (!SoftLightHasAttributeValue(node, "attributeName", "visibility") ||
      !SoftLightHasAttributeValue(node, "values", "visible;visible") ||
      !SoftLightHasAttributeValue(node, "fill", "freeze")) {
    return false;
  }
  const std::string* begin = node->findAttribute("begin");
  if (begin == nullptr) {
    return false;
  }
  std::string trimmedBegin = TrimWhitespace(*begin);
  const std::string selfEnd = *id + ".end";
  bool validBegin = trimmedBegin == "0s";
  auto separator = trimmedBegin.find(';');
  if (!validBegin && separator != std::string::npos) {
    validBegin = TrimWhitespace(trimmedBegin.substr(0, separator)) == "0s" &&
                 TrimWhitespace(trimmedBegin.substr(separator + 1)) == selfEnd;
  }
  if (!validBegin) {
    return false;
  }
  const std::string* dur = node->findAttribute("dur");
  if (dur == nullptr) {
    return false;
  }
  std::string trimmedDur = TrimWhitespace(*dur);
  if (trimmedDur.size() < 2 || trimmedDur.back() != 's') {
    return false;
  }
  float seconds = 0.0f;
  if (!SoftLightParseStrictFloat(trimmedDur.substr(0, trimmedDur.size() - 1), &seconds) ||
      seconds <= 0.0f) {
    return false;
  }
  return true;
}

static bool SoftLightValidatePrimitiveChildren(const std::shared_ptr<DOMNode>& primitive,
                                               const std::string& primitiveName) {
  if (primitive == nullptr) {
    return false;
  }
  for (auto child = primitive->getFirstChild(); child; child = child->getNextSibling()) {
    if (!IsSvgElement(child) || (child->name != "animate" && child->name != "set") ||
        child->getFirstChild() != nullptr) {
      return false;
    }
    const std::string* attributeName = child->findAttribute("attributeName");
    if (attributeName != nullptr &&
        SoftLightAllowedAnimationAttribute(primitiveName, TrimWhitespace(*attributeName))) {
      continue;
    }
    if (child->name == "animate" && SoftLightParseClockHostNode(child)) {
      continue;
    }
    return false;
  }
  return true;
}

static bool SoftLightParseShadowFilter(const std::shared_ptr<DOMNode>& filter,
                                       const std::string& expectedId,
                                       SoftLightInnerShadowParams* result) {
  if (filter == nullptr || filter->name != "filter") {
    return false;
  }
  const std::string* filterId = filter->findAttribute("id");
  if (filterId == nullptr || *filterId != expectedId) {
    return false;
  }
  const char* const filterAttributes[] = {"id",    "x",      "y",
                                          "width", "height", "color-interpolation-filters"};
  if (!SoftLightHasOnlyAllowedAttributes(filter, filterAttributes, 6)) {
    return false;
  }
  if (!SoftLightHasAttributeValue(filter, "x", "-50%") ||
      !SoftLightHasAttributeValue(filter, "y", "-50%") ||
      !SoftLightHasAttributeValue(filter, "width", "200%") ||
      !SoftLightHasAttributeValue(filter, "height", "200%") ||
      !SoftLightHasAttributeValue(filter, "color-interpolation-filters", "sRGB")) {
    return false;
  }
  std::vector<std::shared_ptr<DOMNode>> primitives = {};
  auto child = filter->getFirstChild();
  while (child) {
    if (!IsSvgElement(child)) {
      return false;
    }
    primitives.push_back(child);
    child = child->getNextSibling();
  }
  if (primitives.size() != 4 || primitives[0]->name != "feGaussianBlur" ||
      primitives[1]->name != "feOffset" || primitives[2]->name != "feComposite" ||
      primitives[3]->name != "feColorMatrix") {
    return false;
  }
  if (primitives[2]->getFirstChild() != nullptr ||
      !SoftLightValidatePrimitiveChildren(primitives[0], "feGaussianBlur") ||
      !SoftLightValidatePrimitiveChildren(primitives[1], "feOffset") ||
      !SoftLightValidatePrimitiveChildren(primitives[3], "feColorMatrix")) {
    return false;
  }

  const char* const blurAttributes[] = {"in", "stdDeviation", "result"};
  if (!SoftLightHasOnlyAllowedAttributes(primitives[0], blurAttributes, 3) ||
      !SoftLightHasAttributeValue(primitives[0], "in", "SourceAlpha")) {
    return false;
  }
  const std::string* blurResult = primitives[0]->findAttribute("result");
  const std::string* deviation = primitives[0]->findAttribute("stdDeviation");
  std::vector<float> deviations = {};
  if (blurResult == nullptr || blurResult->empty() || deviation == nullptr ||
      !SoftLightParseStrictFloatList(*deviation, &deviations) || deviations.size() > 2 ||
      deviations[0] < 0.0f || (deviations.size() == 2 && deviations[1] < 0.0f)) {
    return false;
  }
  float blurX = deviations[0];
  float blurY = deviations.size() == 2 ? deviations[1] : blurX;

  const char* const offsetAttributes[] = {"in", "dx", "dy", "result"};
  if (!SoftLightHasOnlyAllowedAttributes(primitives[1], offsetAttributes, 4) ||
      !SoftLightHasAttributeValue(primitives[1], "in", *blurResult)) {
    return false;
  }
  float offsetX = 0.0f;
  float offsetY = 0.0f;
  const std::string* dx = primitives[1]->findAttribute("dx");
  const std::string* dy = primitives[1]->findAttribute("dy");
  if ((dx != nullptr && !SoftLightParseStrictFloat(*dx, &offsetX)) ||
      (dy != nullptr && !SoftLightParseStrictFloat(*dy, &offsetY))) {
    return false;
  }
  const std::string* offsetResult = primitives[1]->findAttribute("result");
  if (offsetResult == nullptr || offsetResult->empty() || *offsetResult == *blurResult) {
    return false;
  }

  const char* const compositeAttributes[] = {"in", "in2", "operator", "k1",
                                             "k2", "k3",  "k4",       "result"};
  if (!SoftLightHasOnlyAllowedAttributes(primitives[2], compositeAttributes, 8) ||
      !SoftLightHasAttributeValue(primitives[2], "in", "SourceAlpha") ||
      !SoftLightHasAttributeValue(primitives[2], "in2", *offsetResult) ||
      !SoftLightHasAttributeValue(primitives[2], "operator", "arithmetic")) {
    return false;
  }
  float k1 = 0.0f;
  float k2 = 0.0f;
  float k3 = 0.0f;
  float k4 = 0.0f;
  const std::string* k1Attr = primitives[2]->findAttribute("k1");
  const std::string* k2Attr = primitives[2]->findAttribute("k2");
  const std::string* k3Attr = primitives[2]->findAttribute("k3");
  const std::string* k4Attr = primitives[2]->findAttribute("k4");
  if (k1Attr == nullptr || k2Attr == nullptr || !SoftLightParseStrictFloat(*k1Attr, &k1) ||
      !SoftLightParseStrictFloat(*k2Attr, &k2) ||
      (k3Attr != nullptr && !SoftLightParseStrictFloat(*k3Attr, &k3)) ||
      (k4Attr != nullptr && !SoftLightParseStrictFloat(*k4Attr, &k4)) ||
      std::fabs(k1 + 1.0f) > 1e-5f || std::fabs(k2 - 1.0f) > 1e-5f || std::fabs(k3) > 1e-5f ||
      std::fabs(k4) > 1e-5f) {
    return false;
  }
  const std::string* compositeResult = primitives[2]->findAttribute("result");
  if (compositeResult == nullptr || compositeResult->empty() || *compositeResult == *blurResult ||
      *compositeResult == *offsetResult) {
    return false;
  }

  const char* const colorAttributes[] = {"in", "type", "values", "result"};
  if (!SoftLightHasOnlyAllowedAttributes(primitives[3], colorAttributes, 4) ||
      !SoftLightHasAttributeValue(primitives[3], "in", *compositeResult) ||
      !SoftLightHasAttributeValue(primitives[3], "type", "matrix")) {
    return false;
  }
  const std::string* valuesAttr = primitives[3]->findAttribute("values");
  const std::string* colorResult = primitives[3]->findAttribute("result");
  std::vector<float> values = {};
  if (valuesAttr == nullptr || colorResult == nullptr || colorResult->empty() ||
      !SoftLightParseStrictFloatList(*valuesAttr, &values) || values.size() != 20) {
    return false;
  }
  for (size_t index = 0; index < values.size(); ++index) {
    if (index == 4 || index == 9 || index == 14 || index == 18) {
      continue;
    }
    if (std::fabs(values[index]) > 1e-6f) {
      return false;
    }
  }
  if (*colorResult == *blurResult || *colorResult == *offsetResult ||
      *colorResult == *compositeResult) {
    return false;
  }

  result->offsetX = offsetX;
  result->offsetY = offsetY;
  result->blurX = blurX;
  result->blurY = blurY;
  result->color = {values[4], values[9], values[14], values[18], ColorSpace::SRGB};
  result->blurNode = primitives[0];
  result->offsetNode = primitives[1];
  result->colorNode = primitives[3];
  return true;
}

static bool SoftLightStyleHasOnlyPaintProperties(const std::string& style) {
  size_t position = 0;
  while (position < style.size()) {
    size_t end = style.find(';', position);
    if (end == std::string::npos) {
      end = style.size();
    }
    std::string declaration = TrimWhitespace(style.substr(position, end - position));
    if (!declaration.empty()) {
      size_t colon = declaration.find(':');
      if (colon == std::string::npos) {
        return false;
      }
      std::string name = TrimWhitespace(declaration.substr(0, colon));
      if (name != "fill" && name != "stroke" && name != "fill-opacity" &&
          name != "stroke-opacity") {
        return false;
      }
    }
    position = end + 1;
  }
  return true;
}

static bool SoftLightValidateShapeTransform(const std::string& value) {
  Matrix matrix = MatrixFromSVGTransform(value);
  if (!std::isfinite(matrix.a) || !std::isfinite(matrix.b) || !std::isfinite(matrix.c) ||
      !std::isfinite(matrix.d) || !std::isfinite(matrix.tx) || !std::isfinite(matrix.ty)) {
    return false;
  }
  if (matrix.isIdentity()) {
    return true;
  }
  auto decomposed = DecomposeAffine(matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty);
  float a = 0.0f;
  float b = 0.0f;
  float c = 0.0f;
  float d = 0.0f;
  float tx = 0.0f;
  float ty = 0.0f;
  RecomposeAffine(decomposed, &a, &b, &c, &d, &tx, &ty);
  float scale = std::max({1.0f, std::fabs(matrix.a), std::fabs(matrix.b), std::fabs(matrix.c),
                          std::fabs(matrix.d), std::fabs(matrix.tx), std::fabs(matrix.ty)});
  float tolerance = 1e-4f * scale;
  return std::fabs(a - matrix.a) <= tolerance && std::fabs(b - matrix.b) <= tolerance &&
         std::fabs(c - matrix.c) <= tolerance && std::fabs(d - matrix.d) <= tolerance &&
         std::fabs(tx - matrix.tx) <= tolerance && std::fabs(ty - matrix.ty) <= tolerance;
}

static bool SoftLightValidateShapeChild(const std::shared_ptr<DOMNode>& child) {
  if (!IsSvgElement(child)) {
    return false;
  }
  static const char* const shapeTags[] = {"path", "rect",     "circle", "ellipse",
                                          "line", "polyline", "polygon"};
  bool isShape = false;
  for (const auto* tag : shapeTags) {
    if (child->name == tag) {
      isShape = true;
      break;
    }
  }
  if (!isShape || child->getFirstChild() != nullptr) {
    return false;
  }
  const char* const disallowedAttributes[] = {
      "filter",     "mask",  "clip-path",    "opacity",    "mix-blend-mode", "display",
      "visibility", "class", "marker-start", "marker-mid", "marker-end"};
  for (const auto& attribute : child->attributes) {
    for (const auto* disallowed : disallowedAttributes) {
      if (attribute.name == disallowed) {
        return false;
      }
    }
    if (attribute.name == "style" && !SoftLightStyleHasOnlyPaintProperties(attribute.value)) {
      return false;
    }
    if (attribute.name == "transform" && !SoftLightValidateShapeTransform(attribute.value)) {
      return false;
    }
  }
  return true;
}

static bool SoftLightParseInnerShadowGroup(
    const std::shared_ptr<DOMNode>& element,
    const std::unordered_map<std::string, std::shared_ptr<DOMNode>>& defs,
    const std::unordered_map<std::string, std::shared_ptr<DOMNode>>& elementsById,
    SoftLightInnerShadowGroupData* result) {
  if (element == nullptr || !IsSvgElement(element) ||
      (element->name != "g" && element->name != "svg") || result == nullptr) {
    return false;
  }
  std::shared_ptr<DOMNode> sourceGroup = nullptr;
  std::vector<std::shared_ptr<DOMNode>> uses = {};
  auto child = element->getFirstChild();
  size_t childIndex = 0;
  while (child) {
    if (!IsSvgElement(child)) {
      return false;
    }
    if (childIndex == 0) {
      if (child->name != "g") {
        return false;
      }
      sourceGroup = child;
    } else {
      if (child->name != "use") {
        return false;
      }
      uses.push_back(child);
    }
    child = child->getNextSibling();
    ++childIndex;
  }
  if (sourceGroup == nullptr || uses.empty()) {
    return false;
  }
  const std::string* sourceIdAttr = sourceGroup->findAttribute("id");
  if (sourceIdAttr == nullptr || sourceIdAttr->empty()) {
    return false;
  }
  const std::string sourceId = *sourceIdAttr;
  const std::string* outerId = element->findAttribute("id");
  if (outerId != nullptr && *outerId == sourceId) {
    return false;
  }
  auto sourceIt = elementsById.find(sourceId);
  if (sourceIt == elementsById.end() || sourceIt->second.get() != sourceGroup.get()) {
    return false;
  }
  for (const auto& attribute : sourceGroup->attributes) {
    if (attribute.name == "id") {
      continue;
    }
    if (attribute.name.size() > 5 && attribute.name.compare(0, 5, "data-") == 0) {
      continue;
    }
    return false;
  }
  size_t shapeCount = 0;
  auto sourceChild = sourceGroup->getFirstChild();
  while (sourceChild) {
    if (sourceChild->type != DOMNodeType::Element || !SoftLightValidateShapeChild(sourceChild)) {
      return false;
    }
    ++shapeCount;
    sourceChild = sourceChild->getNextSibling();
  }
  if (shapeCount == 0) {
    return false;
  }
  std::unordered_set<std::string> usedFilterIds = {};
  result->sourceGroup = sourceGroup;
  result->shadows.clear();
  for (const auto& use : uses) {
    const char* const useAttributes[] = {"href", "xlink:href", "filter", "style"};
    if (!SoftLightHasOnlyAllowedAttributes(use, useAttributes, 4) ||
        !SoftLightParseHrefReference(use, sourceId)) {
      return false;
    }
    const std::string* filterAttr = use->findAttribute("filter");
    std::string filterId = {};
    if (filterAttr == nullptr || !SoftLightParseLocalUrlReference(*filterAttr, &filterId) ||
        filterId == sourceId || !usedFilterIds.insert(filterId).second) {
      return false;
    }
    auto defIt = defs.find(filterId);
    if (defIt == defs.end() || defIt->second == nullptr) {
      return false;
    }
    auto elementIt = elementsById.find(filterId);
    if (elementIt == elementsById.end() || elementIt->second.get() != defIt->second.get()) {
      return false;
    }
    SoftLightInnerShadowParams params = {};
    if (!SoftLightParseShadowFilter(defIt->second, filterId, &params)) {
      return false;
    }
    BlendMode blendMode = BlendMode::Normal;
    if (!SoftLightParseMixBlendStyle(use, &blendMode)) {
      return false;
    }
    params.blendMode = blendMode;
    result->shadows.push_back(params);
  }
  auto rootIt = elementsById.find(SoftLightRootKey);
  const std::shared_ptr<DOMNode> root = rootIt == elementsById.end() ? nullptr : rootIt->second;
  for (const auto& entry : defs) {
    if (entry.second == nullptr || entry.second->name != "filter") {
      continue;
    }
    const std::string* id = entry.second->findAttribute("id");
    if (id == nullptr || id->empty() || usedFilterIds.count(*id) != 0) {
      continue;
    }
    if (root != nullptr && SoftLightDomReferencesFilter(root, *id)) {
      continue;
    }
    SoftLightInnerShadowParams unused = {};
    if (SoftLightParseShadowFilter(entry.second, *id, &unused)) {
      return false;
    }
  }
  return !result->shadows.empty();
}

// An SVG filter with no fe* primitive produces empty output, which hides the filtered element.
static bool IsEmptySvgFilter(const std::shared_ptr<DOMNode>& filterElement) {
  if (filterElement == nullptr) {
    return true;
  }
  for (auto child = filterElement->getFirstChild(); child; child = child->getNextSibling()) {
    if (IsSvgElement(child) && child->name.size() >= 2 && child->name.compare(0, 2, "fe") == 0) {
      return false;
    }
  }
  return true;
}

bool SVGParserContext::isElementHidden(const std::shared_ptr<DOMNode>& element) {
  if (!IsSvgElement(element)) {
    return true;
  }
  std::string display = getAttribute(element, "display");
  if (display == "none") {
    return true;
  }
  std::string visibility = getAttribute(element, "visibility");
  return visibility == "hidden";
}

bool SVGParserContext::isElementHiddenIncludingAncestors(const std::shared_ptr<DOMNode>& element) {
  if (!IsSvgElement(element)) {
    return true;
  }
  std::unordered_set<const DOMNode*> visited = {};
  bool visibilityResolved = false;
  bool visibilityHidden = false;
  const DOMNode* current = element.get();
  for (int depth = 0; current != nullptr && depth < MAX_SVG_RECURSION_DEPTH; ++depth) {
    if (!visited.insert(current).second) {
      break;
    }
    if (current->type == DOMNodeType::Element) {
      auto node = BorrowDomNode(current);
      if (getAttribute(node, "display") == "none") {
        return true;
      }
      if (!visibilityResolved) {
        std::string visibility = getAttribute(node, "visibility");
        if (!visibility.empty() && !IsInheritValue(visibility)) {
          visibilityResolved = true;
          visibilityHidden = visibility == "hidden" || visibility == "collapse";
        }
      }
    }
    current = current->parent;
  }
  return visibilityHidden;
}

bool SVGParserContext::isUseTargetHidden(const std::shared_ptr<DOMNode>& element) {
  if (!IsSvgElement(element)) {
    return true;
  }
  std::unordered_set<const DOMNode*> visited = {};
  auto current = element;
  for (int depth = 0; current != nullptr && depth < MAX_SVG_RECURSION_DEPTH; ++depth) {
    if (!IsSvgElement(current) || !visited.insert(current.get()).second) {
      return false;
    }
    if (isElementHiddenIncludingAncestors(current)) {
      return true;
    }
    if (current->name != "use") {
      return false;
    }
    std::string refId = resolveUrl(getHrefAttribute(current));
    if (refId.empty()) {
      return false;
    }
    auto it = _elementsById.find(refId);
    if (it == _elementsById.end() || !IsSvgElement(it->second) || it->second == current) {
      return false;
    }
    current = it->second;
  }
  return false;
}

static bool IsSupportedSvgFeature(const std::string& feature) {
  static const std::string prefix = "http://www.w3.org/TR/SVG11/feature#";
  if (feature.compare(0, prefix.size(), prefix) != 0) {
    return false;
  }
  auto name = feature.substr(prefix.size());
  // clang-format off
  static const std::unordered_set<std::string> supportedFeatures = {
      "SVG", "SVG-static", "SVGDOM", "SVG-static-DOM", "SVG-animation", "SVG-dynamic",
      "Animation", "BasicClip", "BasicFonts", "BasicGraphics", "BasicPaint", "BasicStructure",
      "BasicText", "Clipping", "ColorProfile", "ConditionalProcessing", "Cursors", "DOM",
      "DOMSubtree", "DocumentEvents", "Extensibility", "Filter", "Filters", "Font", "Fonts",
      "Gradient", "Hyperlinking", "Image", "Interaction", "Link", "Marker", "Masking", "Metadata",
      "Motion", "PaintServers", "Pattern", "Script", "Scripting", "Shape", "Structure", "Style",
      "Styling", "Text", "TextContent", "Transforms", "Units", "View", "Viewer", "Views", "XLink"};
  // clang-format on
  return supportedFeatures.count(name) > 0;
}

static bool AllRequiredFeaturesSupported(const std::string& value) {
  std::istringstream stream(value);
  std::string feature;
  while (stream >> feature) {
    if (!IsSupportedSvgFeature(feature)) {
      return false;
    }
  }
  return true;
}

static bool MatchesSystemLanguage(const std::string& tag) {
  auto lower = ToLowerAscii(tag);
  return lower == "en" || (lower.size() > 3 && lower.compare(0, 3, "en-") == 0);
}

static bool EvaluateSystemLanguageAttribute(const std::string& value) {
  std::string token = {};
  for (size_t index = 0; index <= value.size(); ++index) {
    char ch = index < value.size() ? value[index] : ',';
    if (ch == ',' || std::isspace(static_cast<unsigned char>(ch)) != 0) {
      if (!token.empty()) {
        if (MatchesSystemLanguage(token)) {
          return true;
        }
        token.clear();
      }
      continue;
    }
    token.push_back(ch);
  }
  return false;
}

bool SVGParserContext::evaluateSwitchConditions(const std::shared_ptr<DOMNode>& element) {
  if (!IsSvgElement(element)) {
    return false;
  }
  const std::string* requiredFeatures = element->findAttribute("requiredFeatures");
  if (requiredFeatures != nullptr && !AllRequiredFeaturesSupported(*requiredFeatures)) {
    return false;
  }
  const std::string* requiredExtensions = element->findAttribute("requiredExtensions");
  if (requiredExtensions != nullptr && !TrimWhitespace(*requiredExtensions).empty()) {
    return false;
  }
  const std::string* systemLanguage = element->findAttribute("systemLanguage");
  if (systemLanguage != nullptr && !EvaluateSystemLanguageAttribute(*systemLanguage)) {
    return false;
  }
  const std::string* requiredFormats = element->findAttribute("requiredFormats");
  if (requiredFormats != nullptr && !TrimWhitespace(*requiredFormats).empty()) {
    return false;
  }
  const std::string* requiredFonts = element->findAttribute("requiredFonts");
  if (requiredFonts != nullptr && !TrimWhitespace(*requiredFonts).empty()) {
    return false;
  }
  return true;
}

std::shared_ptr<DOMNode> SVGParserContext::selectSwitchChild(
    const std::shared_ptr<DOMNode>& element) {
  if (!IsSvgElement(element)) {
    return nullptr;
  }
  for (auto child = element->getFirstChild(); child; child = child->getNextSibling()) {
    if (IsSvgElement(child) && evaluateSwitchConditions(child)) {
      return child;
    }
  }
  return nullptr;
}

Layer* SVGParserContext::convertToLayer(const std::shared_ptr<DOMNode>& element,
                                        const InheritedStyle& parentStyle, int depth) {
  if (!IsSvgElement(element) || depth >= MAX_SVG_RECURSION_DEPTH) {
    return nullptr;
  }
  const auto& tag = element->name;

  if (tag == "defs" || tag == "linearGradient" || tag == "radialGradient" || tag == "pattern" ||
      tag == "mask" || tag == "clipPath" || tag == "filter" || tag == "marker" || tag == "style" ||
      tag == "title" || tag == "desc" || tag == "metadata" || tag == "animate" ||
      tag == "animateTransform" || tag == "animateMotion" || tag == "set" || tag == "mpath") {
    return nullptr;
  }

  // Skip invisible elements (display:none or visibility:hidden).
  // Mask layers are handled separately via convertMaskElement.
  if (isElementHidden(element)) {
    return nullptr;
  }
  if (tag == "use" && isUseTargetHidden(element)) {
    return nullptr;
  }

  // Compute inherited style for this element.
  InheritedStyle inheritedStyle = computeInheritedStyle(element, parentStyle);

  auto layer = _document->makeNode<Layer>();

  // Parse common layer attributes.
  layer->id = getAttribute(element, "id");

  // Parse data-* custom attributes.
  parseCustomData(element, layer);
  Matrix viewportMatrix = Matrix::Identity();
  bool overrideNestedViewBox = false;
  float nestedViewBoxWidth = _viewBoxWidth;
  float nestedViewBoxHeight = _viewBoxHeight;
  if (tag == "svg") {
    parseNestedSvgDimensions(element, layer);
    float viewportX = parseLength(getAttribute(element, "x", "0"), _viewBoxWidth);
    float viewportY = parseLength(getAttribute(element, "y", "0"), _viewBoxHeight);
    if (!std::isfinite(viewportX)) {
      viewportX = 0.0f;
    }
    if (!std::isfinite(viewportY)) {
      viewportY = 0.0f;
    }
    float viewportWidth = _viewBoxWidth;
    float viewportHeight = _viewBoxHeight;
    std::string widthAttr = getAttribute(element, "width");
    float parsedWidth = 0.0f;
    if (!widthAttr.empty() && parseExplicitDimension(widthAttr, _viewBoxWidth, &parsedWidth) &&
        parsedWidth > 0.0f) {
      viewportWidth = parsedWidth;
    }
    std::string heightAttr = getAttribute(element, "height");
    float parsedHeight = 0.0f;
    if (!heightAttr.empty() && parseExplicitDimension(heightAttr, _viewBoxHeight, &parsedHeight) &&
        parsedHeight > 0.0f) {
      viewportHeight = parsedHeight;
    }
    auto nestedViewBox = parseViewBox(getAttribute(element, "viewBox"));
    viewportMatrix = Matrix::Translate(viewportX, viewportY);
    if (nestedViewBox.size() >= 4 && std::isfinite(nestedViewBox[2]) &&
        std::isfinite(nestedViewBox[3]) && nestedViewBox[2] > 0.0f && nestedViewBox[3] > 0.0f &&
        std::isfinite(viewportWidth) && std::isfinite(viewportHeight) && viewportWidth > 0.0f &&
        viewportHeight > 0.0f) {
      Matrix fitMatrix = ComputeViewBoxMatrix(nestedViewBox, viewportWidth, viewportHeight,
                                              getAttribute(element, "preserveAspectRatio"));
      viewportMatrix = viewportMatrix * fitMatrix;
      nestedViewBoxWidth = nestedViewBox[2];
      nestedViewBoxHeight = nestedViewBox[3];
      overrideNestedViewBox = true;
    }
  }

  std::string transform = getAttribute(element, "transform");
  Matrix elementMatrix = transform.empty() ? Matrix::Identity() : MatrixFromSVGTransform(transform);
  layer->matrix = elementMatrix * viewportMatrix;

  std::string opacity = getAttribute(element, "opacity");
  if (!opacity.empty()) {
    layer->alpha = strtof(opacity.c_str(), nullptr);
  }

  std::string mixBlendMode = getAttribute(element, "mix-blend-mode");
  if (!mixBlendMode.empty()) {
    layer->blendMode = SVGBlendModeFromString(mixBlendMode);
  }

  if (tag == "g" || tag == "svg") {
    std::string softLightFilterAttr = getAttribute(element, "filter");
    std::string softLightMaskAttr = getAttribute(element, "mask");
    std::string softLightClipPathAttr = getAttribute(element, "clip-path");
    std::string softLightMarkerStart = getAttribute(element, "marker-start");
    std::string softLightMarkerMid = getAttribute(element, "marker-mid");
    std::string softLightMarkerEnd = getAttribute(element, "marker-end");
    bool softLightEffectsAbsent =
        (softLightFilterAttr.empty() || softLightFilterAttr == "none") &&
        (softLightMaskAttr.empty() || softLightMaskAttr == "none") &&
        (softLightClipPathAttr.empty() || softLightClipPathAttr == "none") &&
        softLightMarkerStart.empty() && softLightMarkerMid.empty() && softLightMarkerEnd.empty();
    SoftLightInnerShadowGroupData softLightData = {};
    if (softLightEffectsAbsent &&
        SoftLightParseInnerShadowGroup(element, _defs, _elementsById, &softLightData)) {
      InheritedStyle softLightSourceStyle =
          computeInheritedStyle(softLightData.sourceGroup, inheritedStyle);
      auto softLightChild = softLightData.sourceGroup->getFirstChild();
      while (softLightChild) {
        InheritedStyle softLightChildStyle =
            computeInheritedStyle(softLightChild, softLightSourceStyle);
        std::vector<Element*> softLightShapeElements = {};
        convertChildren(softLightChild, softLightShapeElements, softLightChildStyle);
        auto* softLightGroup = _document->makeNode<Group>();
        std::string softLightTransform = getAttribute(softLightChild, "transform");
        if (!softLightTransform.empty()) {
          Matrix softLightMatrix = MatrixFromSVGTransform(softLightTransform);
          if (!softLightMatrix.isIdentity()) {
            auto softLightDecomposed =
                DecomposeAffine(softLightMatrix.a, softLightMatrix.b, softLightMatrix.c,
                                softLightMatrix.d, softLightMatrix.tx, softLightMatrix.ty);
            softLightGroup->position = {softLightDecomposed.translateX,
                                        softLightDecomposed.translateY};
            softLightGroup->rotation =
                softLightDecomposed.rotation * 180.0f / 3.14159265358979323846f;
            softLightGroup->scale = {softLightDecomposed.scaleX, softLightDecomposed.scaleY};
            softLightGroup->skew = -softLightDecomposed.skew * 180.0f / 3.14159265358979323846f;
          }
        }
        softLightGroup->elements = std::move(softLightShapeElements);
        layer->contents.push_back(softLightGroup);
        softLightChild = softLightChild->getNextSibling();
      }
      for (const auto& attribute : softLightData.sourceGroup->attributes) {
        if (attribute.name.size() <= 5 || attribute.name.compare(0, 5, "data-") != 0) {
          continue;
        }
        auto key = attribute.name.substr(5);
        if (IsValidCustomDataKey(key) && layer->customData.find(key) == layer->customData.end()) {
          layer->customData[key] = attribute.value;
        }
      }
      for (const auto& shadow : softLightData.shadows) {
        auto* style = _document->makeNode<InnerShadowStyle>();
        style->offsetX = shadow.offsetX;
        style->offsetY = shadow.offsetY;
        style->blurX = shadow.blurX;
        style->blurY = shadow.blurY;
        style->spread = 0.0f;
        style->color = shadow.color;
        style->blendMode = shadow.blendMode;
        style->excludeChildEffects = true;
        const std::shared_ptr<DOMNode> styleSourceNodes[3] = {shadow.blurNode, shadow.offsetNode,
                                                              shadow.colorNode};
        bool animatedStyle = false;
        for (const auto& sourceNode : styleSourceNodes) {
          if (sourceNode != nullptr &&
              _smilAnimations.find(sourceNode.get()) != _smilAnimations.end()) {
            animatedStyle = true;
            break;
          }
        }
        if (animatedStyle) {
          style->id = generateUniqueId("innerShadowStyle");
          detail::DocumentAccess::RegisterNode(*_document, style, style->id);
          for (const auto& sourceNode : styleSourceNodes) {
            if (sourceNode == nullptr ||
                _smilAnimations.find(sourceNode.get()) == _smilAnimations.end()) {
              continue;
            }
            AnimatedNodeInfo info = {};
            info.targetStyle = style;
            info.targetId = style->id;
            info.domElement = sourceNode;
            _animatedNodeMap[sourceNode.get()].push_back(std::move(info));
          }
        }
        layer->styles.push_back(style);
      }
      layer->passThroughBackground = true;
      return layer;
    }
  }

  // Handle mask attribute.
  std::string maskAttr = getAttribute(element, "mask");
  if (!maskAttr.empty() && maskAttr != "none") {
    std::string maskId = resolveUrl(maskAttr);
    auto maskIt = _defs.find(maskId);
    if (maskIt != _defs.end()) {
      // Convert mask element to a mask layer.
      auto maskLayer = convertMaskElement(maskIt->second, inheritedStyle);
      if (maskLayer) {
        layer->mask = maskLayer;
        // SVG mask-type property determines how the mask is computed.
        // Default is "luminance" (uses luminance of mask content); "alpha" uses alpha channel.
        std::string maskTypeStr = getAttribute(maskIt->second, "mask-type");
        layer->maskType = (maskTypeStr == "alpha") ? MaskType::Alpha : MaskType::Luminance;
        // Add mask layer as invisible layer to the document.
        _maskLayers.push_back(maskLayer);
      }
    }
  }

  // Handle clip-path attribute (similar to mask but uses contour/alpha).
  std::string clipPathAttr = getAttribute(element, "clip-path");
  if (!clipPathAttr.empty() && clipPathAttr != "none") {
    std::string clipId = resolveUrl(clipPathAttr);
    auto clipIt = _defs.find(clipId);
    if (clipIt != _defs.end()) {
      auto clipElement = clipIt->second;
      auto firstChild = clipElement->getFirstChild();
      // A single plain rect keeps clipping as scrollRect only when it starts at the origin: TGFX
      // applies scrollRect as a content translation, so a non-zero origin would move the clipped
      // content instead of just clipping it. Everything else uses the contour mask.
      bool mappedToScrollRect = false;
      if (firstChild && IsSvgElement(firstChild) && !firstChild->getNextSibling() &&
          firstChild->name == "rect" && !isElementHiddenIncludingAncestors(firstChild) &&
          getAttribute(firstChild, "transform").empty() && getAttribute(firstChild, "rx").empty() &&
          getAttribute(firstChild, "ry").empty() &&
          getAttribute(clipElement, "clipPathUnits") != "objectBoundingBox") {
        float cx = parseLength(getAttribute(firstChild, "x"), _viewBoxWidth);
        float cy = parseLength(getAttribute(firstChild, "y"), _viewBoxHeight);
        float cw = parseLength(getAttribute(firstChild, "width"), _viewBoxWidth);
        float ch = parseLength(getAttribute(firstChild, "height"), _viewBoxHeight);
        if (cx == 0.0f && cy == 0.0f && cw > 0 && ch > 0) {
          layer->hasScrollRect = true;
          layer->scrollRect = Rect::MakeXYWH(cx, cy, cw, ch);
          mappedToScrollRect = true;
        }
      }
      if (!mappedToScrollRect) {
        // Convert clipPath element to a mask layer.
        auto clipLayer = convertMaskElement(clipElement, inheritedStyle);
        if (clipLayer) {
          EnsureOpaqueClipMaskFill(_document, clipLayer);
          if (layer->mask != nullptr) {
            // Both mask and clip-path are present. Wrap the current layer in a parent layer
            // so that the mask stays on the inner layer and clip-path goes on the outer layer.
            auto wrapperLayer = _document->makeNode<Layer>();
            wrapperLayer->mask = clipLayer;
            wrapperLayer->maskType = clipPathMaskType(clipElement);
            // Move properties from layer to wrapper.
            wrapperLayer->id = std::move(layer->id);
            wrapperLayer->matrix = layer->matrix;
            wrapperLayer->alpha = layer->alpha;
            layer->id.clear();
            layer->matrix = Matrix::Identity();
            layer->alpha = 1.0f;
            wrapperLayer->children.push_back(layer);
            _maskLayers.push_back(clipLayer);
            layer = wrapperLayer;
          } else {
            layer->mask = clipLayer;
            layer->maskType = clipPathMaskType(clipElement);
            // Add clip layer as invisible layer to the document.
            _maskLayers.push_back(clipLayer);
          }
        }
      }
    }
  }

  // Handle filter attribute.
  std::string filterAttr = getAttribute(element, "filter");
  ShadowOnlyType shadowOnlyType = ShadowOnlyType::None;
  if (!filterAttr.empty() && filterAttr != "none") {
    std::string filterId = resolveUrl(filterAttr);
    auto filterIt = _defs.find(filterId);
    if (filterIt != _defs.end()) {
      if (IsEmptySvgFilter(filterIt->second)) {
        return nullptr;
      }
      bool filterConverted =
          convertFilterElement(filterIt->second, layer->filters, layer->styles, &shadowOnlyType);
      if (!filterConverted) {
        // Filter could not be fully converted to PAGX format.
        if (shadowOnlyType != ShadowOnlyType::None) {
          // For shadowOnly filters (e.g., inner shadow), the element exists solely to produce
          // the filter effect. If the filter cannot be converted, skip the entire element
          // to avoid rendering incorrect results (e.g., black fill instead of shadow effect).
          return nullptr;
        }
        // For non-shadowOnly filters, continue rendering the element without the filter effect.
        layer->filters.clear();
        layer->styles.clear();
      }
    }
  }

  // Convert contents.
  if (tag == "g" || tag == "svg" || tag == "switch") {
    // Nested <svg> children resolve percentages against the nested viewBox while converting.
    float savedViewBoxWidth = _viewBoxWidth;
    float savedViewBoxHeight = _viewBoxHeight;
    if (overrideNestedViewBox) {
      _viewBoxWidth = nestedViewBoxWidth;
      _viewBoxHeight = nestedViewBoxHeight;
    }
    if (tag == "switch") {
      auto selectedChild = selectSwitchChild(element);
      if (selectedChild) {
        auto childLayer = convertToLayer(selectedChild, inheritedStyle, depth + 1);
        if (childLayer) {
          layer->children.push_back(childLayer);
        }
      }
    } else {
      // Group: convert children as child layers.
      auto child = element->getFirstChild();
      while (child) {
        auto childLayer = convertToLayer(child, inheritedStyle, depth + 1);
        if (childLayer) {
          layer->children.push_back(childLayer);
        }
        child = child->getNextSibling();
      }
    }
    if (overrideNestedViewBox) {
      _viewBoxWidth = savedViewBoxWidth;
      _viewBoxHeight = savedViewBoxHeight;
    }
    // Skip empty <g> elements that have no renderable content and no visual effects.
    if (tag == "g" && layer->children.empty() && layer->contents.empty() &&
        layer->mask == nullptr && layer->filters.empty() && layer->styles.empty()) {
      return nullptr;
    }

    // A rotate animation about a point ("angle cx cy") becomes a matrix with the pivot baked into
    // tx/ty. Consumers that decompose the matrix see a translation track, so hoist the pivot onto
    // a parent layer and let the animated layer rotate about its own origin instead.
    if (layer->matrix.isIdentity() && layer->contents.empty() && !layer->children.empty()) {
      auto smilIt = _smilAnimations.find(element.get());
      if (smilIt != _smilAnimations.end()) {
        float pivotX = 0.0f;
        float pivotY = 0.0f;
        bool hasPivot = false;
        for (const auto& transformElement : smilIt->second.animateTransforms) {
          if (getAttribute(transformElement, "type") != "rotate") {
            continue;
          }
          auto valuesAttribute = getAttribute(transformElement, "values");
          std::string first = valuesAttribute.empty()
                                  ? getAttribute(transformElement, "from")
                                  : valuesAttribute.substr(0, valuesAttribute.find(';'));
          auto params = ParseTransformParams(first);
          if (params.size() >= 3) {
            pivotX = params[1];
            pivotY = params[2];
            hasPivot = true;
          }
          break;
        }
        if (hasPivot && (pivotX != 0.0f || pivotY != 0.0f)) {
          // Registration normally happens after the content branch; the early return below skips
          // it, so the animated layer must be registered here.
          registerAnimatedElement(element, layer);
          // The compensation has to sit on a wrapper instead of the child's own matrix: a child
          // with a replace transform animation overwrites its matrix channel, which would drop the
          // T(-pivot) and shift the child to the pivot's origin.
          std::vector<Layer*> compensatedChildren = {};
          compensatedChildren.reserve(layer->children.size());
          for (auto* childLayer : layer->children) {
            auto* compensation = _document->makeNode<Layer>();
            compensation->matrix = Matrix::Translate(-pivotX, -pivotY);
            compensation->children.push_back(childLayer);
            compensatedChildren.push_back(compensation);
          }
          layer->children = std::move(compensatedChildren);
          auto* pivotLayer = _document->makeNode<Layer>();
          pivotLayer->matrix = Matrix::Translate(pivotX, pivotY);
          pivotLayer->children.push_back(layer);
          layer->matrix = Matrix::Identity();
          _pivotNormalizedLayers[layer] = {pivotX, pivotY};
          return pivotLayer;
        }
      }
    }
  } else if (tag == "use") {
    // A <use> may reference a container (<symbol>/<g>/<svg>) or a leaf (<image>/shape). Container
    // references must be instantiated as child layers: convertElement (used by the leaf path below)
    // only handles leaf shapes and returns null for containers, which would drop the referenced
    // sub-tree entirely (e.g. glyph <symbol>s referenced by digit slots).
    std::string refId = resolveUrl(getHrefAttribute(element));
    auto refIt = refId.empty() ? _elementsById.end() : _elementsById.find(refId);
    bool handledAsContainer = false;
    if (_options.expandUseReferences && refIt != _elementsById.end() &&
        IsSvgElement(refIt->second) && _useStack.count(refId) == 0 &&
        (refIt->second->name == "symbol" || refIt->second->name == "g" ||
         refIt->second->name == "svg")) {
      auto* useGroup = convertUseContainer(element, refIt->second, inheritedStyle, depth);
      if (useGroup) {
        layer->children.push_back(useGroup);
      }
      handledAsContainer = true;
    }
    if (!handledAsContainer) {
      convertChildren(element, layer->contents, inheritedStyle, shadowOnlyType);
      // A <use> referencing a shape converts that shape's content into this layer, so the
      // referenced element's SMIL animations belong to this instance as well. Registering them on
      // the <use> element itself would find nothing: the animations live on the referenced node.
      if (refIt != _elementsById.end() && IsSvgElement(refIt->second) && refIt->second != element) {
        registerAnimatedElement(refIt->second, layer);
      }
    }
  } else {
    // Shape element: convert to vector contents.
    // Pass the shadow-only type to determine how to handle fill.
    convertChildren(element, layer->contents, inheritedStyle, shadowOnlyType);

    // HTMLImporter marks transform-animated inline-SVG leaf shapes with a private Group id and a
    // resolved pixel pivot. Wrapping the vector elements here lets the HTML animation builder emit
    // a scalar Group.rotation channel for pure rotations. The static position and anchor cancel,
    // so the wrapper is visually neutral before animation is applied.
    std::string rotationGroupId = getAttribute(element, "pagx-rotation-group");
    float rotationOriginX = 0.0f;
    float rotationOriginY = 0.0f;
    if (!rotationGroupId.empty() &&
        ParseFiniteFloat(getAttribute(element, "pagx-rotation-origin-x"), &rotationOriginX) &&
        ParseFiniteFloat(getAttribute(element, "pagx-rotation-origin-y"), &rotationOriginY) &&
        !layer->contents.empty()) {
      auto* rotationGroup = _document->makeNode<Group>(rotationGroupId);
      rotationGroup->anchor = {rotationOriginX, rotationOriginY};
      rotationGroup->position = rotationGroup->anchor;
      rotationGroup->elements = std::move(layer->contents);
      layer->contents.push_back(rotationGroup);
    }
  }

  // Register the element with SMIL animations: assign an id, create a Group to host transform
  // channels when animateTransform/animateMotion targets a shape, and record the mapping for
  // buildAnimation to consume. Done after contents are populated so the Group can wrap them.
  registerAnimatedElement(element, layer);

  // Expand SVG marker references into additional child layers.
  std::string markerStart = getAttribute(element, "marker-start");
  std::string markerMid = getAttribute(element, "marker-mid");
  std::string markerEnd = getAttribute(element, "marker-end");
  if (!markerStart.empty() || !markerMid.empty() || !markerEnd.empty()) {
    auto markerLayers = expandMarkers(element, inheritedStyle);
    if (!markerLayers.empty()) {
      // Wrap the shape layer and marker layers in a group layer.
      auto wrapperLayer = _document->makeNode<Layer>();
      wrapperLayer->id = std::move(layer->id);
      wrapperLayer->matrix = layer->matrix;
      wrapperLayer->alpha = layer->alpha;
      wrapperLayer->blendMode = layer->blendMode;
      wrapperLayer->mask = layer->mask;
      wrapperLayer->maskType = layer->maskType;
      wrapperLayer->filters = std::move(layer->filters);
      wrapperLayer->styles = std::move(layer->styles);
      layer->id.clear();
      layer->matrix = Matrix::Identity();
      layer->alpha = 1.0f;
      layer->blendMode = BlendMode::Normal;
      layer->mask = nullptr;
      layer->filters.clear();
      layer->styles.clear();
      wrapperLayer->children.push_back(layer);
      for (auto* markerLayer : markerLayers) {
        wrapperLayer->children.push_back(markerLayer);
      }
      layer = wrapperLayer;
    }
  }

  return layer;
}
// Extract the start point and tangent angle from a path.
static MarkerPoint GetPathStartPoint(const PathData* pathData) {
  MarkerPoint result = {};
  if (!pathData || pathData->verbs().empty()) {
    return result;
  }
  const auto& verbs = pathData->verbs();
  const auto& points = pathData->points();
  if (points.empty()) {
    return result;
  }
  result.x = points[0].x;
  result.y = points[0].y;
  // Compute tangent at start: direction from first point to next point.
  if (verbs.size() >= 2 && points.size() >= 2) {
    float dx = points[1].x - points[0].x;
    float dy = points[1].y - points[0].y;
    result.angle = (dx == 0.0f && dy == 0.0f) ? 0.0f : std::atan2(dy, dx);
  }
  return result;
}

// Extract the end point and tangent angle from a path.
static MarkerPoint GetPathEndPoint(const PathData* pathData) {
  MarkerPoint result = {};
  if (!pathData || pathData->verbs().empty()) {
    return result;
  }
  const auto& verbs = pathData->verbs();
  const auto& points = pathData->points();
  if (points.empty()) {
    return result;
  }
  // The end point is the last point in the path.
  result.x = points.back().x;
  result.y = points.back().y;
  // Compute tangent at end: direction into the last point.
  size_t lastVerb = verbs.size() - 1;
  // Skip trailing Close verb.
  if (verbs[lastVerb] == PathVerb::Close && lastVerb > 0) {
    lastVerb--;
  }
  size_t pointCount = points.size();
  if (pointCount >= 2) {
    // For the tangent at end, use the direction from the second-to-last relevant point.
    size_t endIdx = pointCount - 1;
    size_t prevIdx = endIdx - 1;
    // For cubic, the tangent comes from the last control point to the endpoint.
    if (verbs[lastVerb] == PathVerb::Cubic && pointCount >= 4) {
      prevIdx = endIdx - 1;  // Last control point of cubic.
    } else if (verbs[lastVerb] == PathVerb::Quad && pointCount >= 3) {
      prevIdx = endIdx - 1;  // Control point of quad.
    }
    float dx = points[endIdx].x - points[prevIdx].x;
    float dy = points[endIdx].y - points[prevIdx].y;
    result.angle = (dx == 0.0f && dy == 0.0f) ? 0.0f : std::atan2(dy, dx);
  }
  return result;
}

// Extract mid points and tangent angles from a path (vertices between start and end).
static std::vector<MarkerPoint> GetPathMidPoints(const PathData* pathData) {
  std::vector<MarkerPoint> midPoints = {};
  if (!pathData || pathData->verbs().size() < 3) {
    return midPoints;
  }
  const auto& verbs = pathData->verbs();
  const auto& points = pathData->points();
  size_t pointIndex = 0;
  size_t verbCount = verbs.size();
  for (size_t i = 0; i < verbCount; i++) {
    auto verb = verbs[i];
    if (verb == PathVerb::Move) {
      pointIndex += 1;
    } else if (verb == PathVerb::Line) {
      // Mid points are all line endpoints except the first move and the last segment.
      if (i > 0 && i < verbCount - 1 && verbs[i + 1] != PathVerb::Close) {
        MarkerPoint mp = {};
        mp.x = points[pointIndex].x;
        mp.y = points[pointIndex].y;
        // Tangent: average of incoming and outgoing directions.
        float inDx = points[pointIndex].x - points[pointIndex - 1].x;
        float inDy = points[pointIndex].y - points[pointIndex - 1].y;
        if (i + 1 < verbCount && pointIndex + 1 < points.size()) {
          float outDx = points[pointIndex + 1].x - points[pointIndex].x;
          float outDy = points[pointIndex + 1].y - points[pointIndex].y;
          mp.angle = std::atan2(inDy + outDy, inDx + outDx);
        } else {
          mp.angle = std::atan2(inDy, inDx);
        }
        midPoints.push_back(mp);
      }
      pointIndex += 1;
    } else if (verb == PathVerb::Quad) {
      pointIndex += 2;
    } else if (verb == PathVerb::Cubic) {
      pointIndex += 3;
    } else if (verb == PathVerb::Close) {
      // No points consumed.
    }
  }
  return midPoints;
}

std::vector<Layer*> SVGParserContext::expandMarkers(const std::shared_ptr<DOMNode>& element,
                                                    const InheritedStyle& inheritedStyle) {
  std::vector<Layer*> markerLayers = {};

  // Resolve marker references.
  std::string markerStartRef = resolveUrl(getAttribute(element, "marker-start"));
  std::string markerMidRef = resolveUrl(getAttribute(element, "marker-mid"));
  std::string markerEndRef = resolveUrl(getAttribute(element, "marker-end"));

  // Get the path data from the element to extract endpoint positions.
  auto shapeElement = convertElement(element);
  PathData* pathData = nullptr;
  if (shapeElement && shapeElement->nodeType() == NodeType::Path) {
    pathData = static_cast<Path*>(shapeElement)->data;
  }
  PathData fallbackPathData = {};
  if (!pathData) {
    if (element->name == "line") {
      float x1 = parseLength(getAttribute(element, "x1"), _viewBoxWidth);
      float y1 = parseLength(getAttribute(element, "y1"), _viewBoxHeight);
      float x2 = parseLength(getAttribute(element, "x2"), _viewBoxWidth);
      float y2 = parseLength(getAttribute(element, "y2"), _viewBoxHeight);
      fallbackPathData.moveTo(x1, y1);
      fallbackPathData.lineTo(x2, y2);
    } else if (element->name == "path") {
      auto d = getAttribute(element, "d");
      if (!d.empty()) {
        fallbackPathData = PathDataFromSVGString(d);
      }
    } else if (element->name == "polyline" || element->name == "polygon") {
      fallbackPathData = parsePoints(getAttribute(element, "points"), element->name == "polygon");
    }
    if (!fallbackPathData.isEmpty()) {
      pathData = &fallbackPathData;
    }
  }
  if (!pathData) {
    return markerLayers;
  }

  // Get the stroke width from the referencing element for markerUnits="strokeWidth".
  std::string strokeWidthStr =
      ResolveStyleValue(getAttribute(element, "stroke-width"), inheritedStyle.strokeWidth);
  float strokeWidth = strokeWidthStr.empty() ? 1.0f : parseLength(strokeWidthStr, _viewBoxWidth);

  // Create marker-start layer.
  if (!markerStartRef.empty()) {
    auto startPoint = GetPathStartPoint(pathData);
    auto* markerLayer = createMarkerLayer(markerStartRef, startPoint, strokeWidth, inheritedStyle);
    if (markerLayer) {
      markerLayers.push_back(markerLayer);
    }
  }

  // Create marker-mid layers.
  if (!markerMidRef.empty()) {
    auto midPoints = GetPathMidPoints(pathData);
    for (const auto& mp : midPoints) {
      auto* markerLayer = createMarkerLayer(markerMidRef, mp, strokeWidth, inheritedStyle);
      if (markerLayer) {
        markerLayers.push_back(markerLayer);
      }
    }
  }

  // Create marker-end layer.
  if (!markerEndRef.empty()) {
    auto endPoint = GetPathEndPoint(pathData);
    auto* markerLayer = createMarkerLayer(markerEndRef, endPoint, strokeWidth, inheritedStyle);
    if (markerLayer) {
      markerLayers.push_back(markerLayer);
    }
  }

  return markerLayers;
}

Layer* SVGParserContext::createMarkerLayer(const std::string& markerId, const MarkerPoint& point,
                                           float strokeWidth,
                                           const InheritedStyle& inheritedStyle) {
  auto markerIt = _defs.find(markerId);
  if (markerIt == _defs.end()) {
    return nullptr;
  }
  auto markerDef = markerIt->second;
  if (!IsSvgElement(markerDef) || markerDef->name != "marker") {
    return nullptr;
  }

  float markerWidth = parseLength(getAttribute(markerDef, "markerWidth", "3"), _viewBoxWidth);
  float markerHeight = parseLength(getAttribute(markerDef, "markerHeight", "3"), _viewBoxHeight);
  float refX = parseLength(getAttribute(markerDef, "refX", "0"), markerWidth);
  float refY = parseLength(getAttribute(markerDef, "refY", "0"), markerHeight);
  std::string orientStr = getAttribute(markerDef, "orient", "0");
  std::string markerUnitsStr = getAttribute(markerDef, "markerUnits", "strokeWidth");

  auto viewBox = parseViewBox(getAttribute(markerDef, "viewBox"));
  Matrix viewBoxMatrix = Matrix::Identity();
  if (viewBox.size() >= 4 && std::isfinite(viewBox[2]) && std::isfinite(viewBox[3]) &&
      viewBox[2] > 0.0f && viewBox[3] > 0.0f && markerWidth > 0.0f && markerHeight > 0.0f) {
    viewBoxMatrix = ComputeViewBoxMatrix(viewBox, markerWidth, markerHeight,
                                         getAttribute(markerDef, "preserveAspectRatio"));
  }

  float angle = 0;
  if (orientStr == "auto" || orientStr == "auto-start-reverse") {
    angle = point.angle;
  } else {
    angle = strtof(orientStr.c_str(), nullptr) * 3.14159265358979323846f / 180.0f;
  }

  // The marker's own coordinates are fitted from its viewBox into the marker viewport, scaled by
  // markerUnits, then rotated and anchored so (refX, refY) lands on the path point.
  float unitScale = (markerUnitsStr != "userSpaceOnUse") ? strokeWidth : 1.0f;
  Matrix markerMatrix = Matrix::Translate(point.x, point.y) *
                        Matrix::Rotate(angle * 180.0f / 3.14159265358979323846f) *
                        Matrix::Scale(unitScale, unitScale) * viewBoxMatrix *
                        Matrix::Translate(-refX, -refY);

  auto markerLayer = _document->makeNode<Layer>();
  markerLayer->matrix = markerMatrix;

  // Clear stroke-related inherited styles so marker children don't inherit the referencing
  // element's stroke properties (e.g., dashed stroke would cause visual artifacts on marker
  // triangles).
  InheritedStyle markerStyle = inheritedStyle;
  markerStyle.stroke = "none";
  markerStyle.strokeWidth = {};
  markerStyle.strokeDasharray = {};
  markerStyle.strokeDashoffset = {};
  markerStyle.strokeLinecap = {};
  markerStyle.strokeLinejoin = {};
  markerStyle.strokeMiterlimit = {};
  markerStyle.strokeOpacity = {};

  // Convert the marker's children as layers.
  auto child = markerDef->getFirstChild();
  while (child) {
    if (child->type == DOMNodeType::Element) {
      auto childLayer = convertToLayer(child, markerStyle);
      if (childLayer) {
        markerLayer->children.push_back(childLayer);
      }
    }
    child = child->getNextSibling();
  }

  if (markerLayer->children.empty() && markerLayer->contents.empty()) {
    return nullptr;
  }

  return markerLayer;
}

void SVGParserContext::convertChildren(const std::shared_ptr<DOMNode>& element,
                                       std::vector<Element*>& contents,
                                       const InheritedStyle& inheritedStyle,
                                       ShadowOnlyType shadowOnlyType) {
  if (!IsSvgElement(element)) {
    return;
  }
  const auto& tag = element->name;
  if (tag == "use" && isUseTargetHidden(element)) {
    return;
  }

  // Handle text element specially - it returns a Group with Text.
  if (tag == "text") {
    auto textGroup = convertText(element, inheritedStyle);
    if (textGroup) {
      parseCustomData(element, textGroup);
      contents.push_back(textGroup);
    }
    return;
  }

  // Check if this is a use element referencing an image, or a direct image element.
  // In that case, we don't add fill/stroke because the image already has its own fill.
  bool skipFillStroke = false;
  if (tag == "image") {
    skipFillStroke = true;
  } else if (tag == "use") {
    std::string refId = resolveUrl(getHrefAttribute(element));
    auto it = _elementsById.find(refId);
    if (it != _elementsById.end() && IsSvgElement(it->second) && it->second->name == "image") {
      skipFillStroke = true;
    }
  }

  auto shapeElement = convertElement(element);
  if (shapeElement) {
    contents.push_back(shapeElement);
  }

  if (!skipFillStroke) {
    if (shadowOnlyType == ShadowOnlyType::DropShadow) {
      // For shadowOnly DropShadow filters, we need to add a fill to provide a source for the shadow.
      // The DropShadowFilter generates shadow based on the layer's content alpha channel.
      // We use black (alpha=1) as the fill color since the actual shadow color is determined
      // by the DropShadowFilter's color property, not the fill color.
      auto fillNode = _document->makeNode<Fill>();
      auto solidColor = _document->makeNode<SolidColor>();
      solidColor->color = {0, 0, 0, 1, ColorSpace::SRGB};
      fillNode->color = solidColor;
      contents.push_back(fillNode);
    } else if (shadowOnlyType == ShadowOnlyType::InnerShadow) {
      // For shadowOnly InnerShadow filters, no fill is needed.
      // The InnerShadowFilter draws shadow inside the layer's alpha boundary,
      // using only the shape geometry as the clipping region.
    } else {
      // For <use> elements, the fill/stroke on the referenced element should be inherited by the
      // use instance. Since addFillStroke reads fill/stroke from `element` (the use element), we
      // overlay the referenced element's fill/stroke onto an extended inherited style so the
      // "use inherits referenced fill="none"" case is handled correctly.
      InheritedStyle effectiveStyle = inheritedStyle;
      if (tag == "use") {
        std::string refId = resolveUrl(getHrefAttribute(element));
        auto it = _elementsById.find(refId);
        if (it != _elementsById.end() && IsSvgElement(it->second)) {
          InheritedStyle refStyle = computeInheritedStyle(it->second, effectiveStyle);
          effectiveStyle.fill = refStyle.fill;
          effectiveStyle.stroke = refStyle.stroke;
          effectiveStyle.color = refStyle.color;
        }
      }
      addFillStroke(element, contents, effectiveStyle);
    }
  }
}
Element* SVGParserContext::convertElement(const std::shared_ptr<DOMNode>& element) {
  if (!IsSvgElement(element)) {
    return nullptr;
  }
  const auto& tag = element->name;

  Element* result = nullptr;
  if (tag == "rect") {
    result = convertRect(element);
  } else if (tag == "circle") {
    result = convertCircle(element);
  } else if (tag == "ellipse") {
    result = convertEllipse(element);
  } else if (tag == "line") {
    result = convertLine(element);
  } else if (tag == "polyline") {
    result = convertPolyline(element);
  } else if (tag == "polygon") {
    result = convertPolygon(element);
  } else if (tag == "path") {
    result = convertPath(element);
  } else if (tag == "use") {
    result = convertUse(element);
  } else if (tag == "image") {
    result = convertImage(element);
  }
  if (result) {
    parseCustomData(element, result);
  }
  return result;
}
Element* SVGParserContext::convertRect(const std::shared_ptr<DOMNode>& element) {
  float x = parseLength(getAttribute(element, "x"), _viewBoxWidth);
  float y = parseLength(getAttribute(element, "y"), _viewBoxHeight);
  float width = parseLength(getAttribute(element, "width"), _viewBoxWidth);
  float height = parseLength(getAttribute(element, "height"), _viewBoxHeight);
  float rx = parseLength(getAttribute(element, "rx"), _viewBoxWidth);
  float ry = parseLength(getAttribute(element, "ry"), _viewBoxHeight);

  if (rx == 0) {
    rx = ry;
  }
  if (ry == 0) {
    ry = rx;
  }

  auto rect = _document->makeNode<Rectangle>();
  rect->position.x = x + width / 2;
  rect->position.y = y + height / 2;
  rect->size.width = width;
  rect->size.height = height;
  rect->roundness = std::max(rx, ry);

  return rect;
}
Element* SVGParserContext::convertCircle(const std::shared_ptr<DOMNode>& element) {
  float cx = parseLength(getAttribute(element, "cx"), _viewBoxWidth);
  float cy = parseLength(getAttribute(element, "cy"), _viewBoxHeight);
  float r = parseLength(getAttribute(element, "r"), _viewBoxWidth);

  auto ellipse = _document->makeNode<Ellipse>();
  ellipse->position.x = cx;
  ellipse->position.y = cy;
  ellipse->size.width = r * 2;
  ellipse->size.height = r * 2;

  return ellipse;
}
Element* SVGParserContext::convertEllipse(const std::shared_ptr<DOMNode>& element) {
  float cx = parseLength(getAttribute(element, "cx"), _viewBoxWidth);
  float cy = parseLength(getAttribute(element, "cy"), _viewBoxHeight);
  float rx = parseLength(getAttribute(element, "rx"), _viewBoxWidth);
  float ry = parseLength(getAttribute(element, "ry"), _viewBoxHeight);

  auto ellipse = _document->makeNode<Ellipse>();
  ellipse->position.x = cx;
  ellipse->position.y = cy;
  ellipse->size.width = rx * 2;
  ellipse->size.height = ry * 2;

  return ellipse;
}
Element* SVGParserContext::convertLine(const std::shared_ptr<DOMNode>& element) {
  float x1 = parseLength(getAttribute(element, "x1"), _viewBoxWidth);
  float y1 = parseLength(getAttribute(element, "y1"), _viewBoxHeight);
  float x2 = parseLength(getAttribute(element, "x2"), _viewBoxWidth);
  float y2 = parseLength(getAttribute(element, "y2"), _viewBoxHeight);

  auto path = _document->makeNode<Path>();
  auto pathData = _document->makeNode<PathData>();
  pathData->moveTo(x1, y1);
  pathData->lineTo(x2, y2);
  if (!pathData->isEmpty()) {
    registerPathDataResource(pathData);
    path->data = pathData;
  }

  return path;
}
Element* SVGParserContext::convertPolyline(const std::shared_ptr<DOMNode>& element) {
  auto path = _document->makeNode<Path>();
  auto pathDataNode = _document->makeNode<PathData>();
  *pathDataNode = parsePoints(getAttribute(element, "points"), false);
  if (!pathDataNode->isEmpty()) {
    registerPathDataResource(pathDataNode);
    path->data = pathDataNode;
  }
  return path;
}
Element* SVGParserContext::convertPolygon(const std::shared_ptr<DOMNode>& element) {
  auto path = _document->makeNode<Path>();
  auto pathDataNode = _document->makeNode<PathData>();
  *pathDataNode = parsePoints(getAttribute(element, "points"), true);
  if (!pathDataNode->isEmpty()) {
    registerPathDataResource(pathDataNode);
    path->data = pathDataNode;
  }
  return path;
}
Element* SVGParserContext::convertPath(const std::shared_ptr<DOMNode>& element) {
  auto path = _document->makeNode<Path>();
  std::string d = getAttribute(element, "d");
  if (!d.empty()) {
    auto pathDataNode = _document->makeNode<PathData>();
    *pathDataNode = PathDataFromSVGString(d);
    if (!pathDataNode->isEmpty()) {
      registerPathDataResource(pathDataNode);
      path->data = pathDataNode;
    }
  }
  return path;
}
// SVG default whitespace handling: newlines and tabs become spaces, consecutive spaces collapse
// to one, and leading/trailing spaces are trimmed.
static std::string NormalizeTextWhitespace(const std::string& text) {
  std::string collapsed = text;
  for (auto& ch : collapsed) {
    if (ch == '\n' || ch == '\r' || ch == '\t') {
      ch = ' ';
    }
  }
  std::string normalized;
  normalized.reserve(collapsed.size());
  bool previousWasSpace = true;
  for (char ch : collapsed) {
    if (ch == ' ') {
      if (!previousWasSpace) {
        normalized += ch;
      }
      previousWasSpace = true;
    } else {
      normalized += ch;
      previousWasSpace = false;
    }
  }
  if (!normalized.empty() && normalized.back() == ' ') {
    normalized.pop_back();
  }
  return normalized;
}

static void AppendTrimmedFontFamily(const std::string& value, std::vector<std::string>* families) {
  if (families == nullptr) {
    return;
  }
  size_t start = value.find_first_not_of(" \t\r\n");
  if (start == std::string::npos) {
    return;
  }
  size_t end = value.find_last_not_of(" \t\r\n");
  families->push_back(value.substr(start, end - start + 1));
}

// Splits a CSS font-family value into unquoted, trimmed family names. Commas inside quotes do not
// split, and backslash escapes are resolved so names escaped by EscapeCssFontFamily match their
// @font-face declarations.
static std::vector<std::string> ParseFontFamilyList(const std::string& value) {
  std::vector<std::string> families = {};
  std::string current = {};
  char quote = 0;
  for (size_t index = 0; index < value.size(); ++index) {
    char character = value[index];
    if (character == '\\' && index + 1 < value.size()) {
      current += value[++index];
      continue;
    }
    if (quote != 0) {
      if (character == quote) {
        quote = 0;
      } else {
        current += character;
      }
      continue;
    }
    if (character == '\'' || character == '"') {
      quote = character;
      continue;
    }
    if (character == ',') {
      AppendTrimmedFontFamily(current, &families);
      current.clear();
      continue;
    }
    current += character;
  }
  AppendTrimmedFontFamily(current, &families);
  return families;
}

// SVG font-family may list fallbacks ("A, B"); PAGX stores a single family, so keep the first.
static std::string FirstFontFamily(const std::string& value) {
  auto families = ParseFontFamilyList(value);
  return families.empty() ? std::string() : families.front();
}

// Returns the authored family from a CSS fallback chain, skipping the generated pagx-font-*
// families that name embedded @font-face declarations.
static std::string AuthoredFontFamily(const std::string& value) {
  for (const auto& family : ParseFontFamilyList(value)) {
    std::string key = family;
    for (auto& character : key) {
      character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }
    if (key.rfind("pagx-font-", 0) != 0) {
      return family;
    }
  }
  return {};
}

// A Text run owns exactly one solid paint. Gradients, patterns and "none" need the element-level
// path (addFillStroke), so runs using them stay merged with the line.
static bool IsSolidTextPaint(const std::string& paint) {
  return !paint.empty() && paint != "none" && paint.rfind("url(", 0) != 0;
}

// A paint string that references a gradient / pattern definition.
static bool IsUrlPaint(const std::string& paint) {
  return paint.rfind("url(", 0) == 0;
}

// Resolves the CSS text-transform values that change only ASCII letter case. full-width and
// full-size-kana require character folding and are left to the viewer.
static int ResolveTextTransform(const std::string& value) {
  if (value.find("uppercase") != std::string::npos) {
    return 1;
  }
  if (value.find("lowercase") != std::string::npos) {
    return 2;
  }
  if (value.find("capitalize") != std::string::npos) {
    return 3;
  }
  return 0;
}

static void ApplyTextTransform(std::string* text, int textTransform) {
  if (text == nullptr) {
    return;
  }
  if (textTransform == 1) {
    for (auto& ch : *text) {
      if (ch >= 'a' && ch <= 'z') {
        ch = static_cast<char>(ch - ('a' - 'A'));
      }
    }
    return;
  }
  if (textTransform == 2) {
    for (auto& ch : *text) {
      if (ch >= 'A' && ch <= 'Z') {
        ch = static_cast<char>(ch + ('a' - 'A'));
      }
    }
    return;
  }
  if (textTransform == 3) {
    bool wordStart = true;
    for (auto& ch : *text) {
      const bool letter = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
      if (letter && wordStart && ch >= 'a' && ch <= 'z') {
        ch = static_cast<char>(ch - ('a' - 'A'));
      }
      wordStart = !letter && ch != '\'';
    }
  }
}

// Maps the SVG text-decoration tokens Ardot can represent. Overline has no Ardot enum and is
// ignored; when both underline and line-through are present underline wins.
static int ResolveTextDecoration(const std::string& value) {
  if (value.find("underline") != std::string::npos) {
    return 1;
  }
  if (value.find("line-through") != std::string::npos) {
    return 2;
  }
  return 0;
}

static std::string ToLowerAscii(std::string value) {
  for (auto& ch : value) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  return value;
}

static bool IsInheritValue(const std::string& value) {
  return ToLowerAscii(TrimWhitespace(value)) == "inherit";
}

static std::string ResolveStyleValue(const std::string& value, const std::string& inheritedValue) {
  if (!value.empty() && !IsInheritValue(value)) {
    return value;
  }
  if (!inheritedValue.empty() && !IsInheritValue(inheritedValue)) {
    return inheritedValue;
  }
  return {};
}

static TextAnchor ParseTextAnchor(const std::string& value) {
  std::string anchor = ToLowerAscii(TrimWhitespace(value));
  if (anchor == "middle") {
    return TextAnchor::Center;
  }
  if (anchor == "end") {
    return TextAnchor::End;
  }
  return TextAnchor::Start;
}

static bool IsCssIdentifierChar(char ch) {
  auto byte = static_cast<unsigned char>(ch);
  return std::isalnum(byte) != 0 || ch == '-' || ch == '_';
}

static void AppendStyleElementText(const std::shared_ptr<DOMNode>& styleNode, std::string* output) {
  if (styleNode == nullptr || output == nullptr) {
    return;
  }
  for (auto child = styleNode->getFirstChild(); child; child = child->getNextSibling()) {
    if (child->type == DOMNodeType::Text) {
      output->append(child->name);
    }
  }
}

static void CollectWoff2StyleText(const std::shared_ptr<DOMNode>& node, std::string* output) {
  if (node == nullptr || output == nullptr || !IsSvgElement(node)) {
    return;
  }
  if (node->name == "style") {
    AppendStyleElementText(node, output);
    return;
  }
  for (auto child = node->getFirstChild(); child; child = child->getNextSibling()) {
    if (child->type == DOMNodeType::Text) {
      continue;
    }
    CollectWoff2StyleText(child, output);
  }
}

struct ParsedWoff2FontFace {
  std::string family = {};
  std::string weight = {};
  std::string style = {};
  std::string dataUri = {};
};

static void ParseWoff2FontFaceDeclarations(const std::string& body, ParsedWoff2FontFace* face) {
  if (face == nullptr) {
    return;
  }
  size_t pos = 0;
  while (pos < body.size()) {
    while (pos < body.size() && std::isspace(static_cast<unsigned char>(body[pos])) != 0) {
      ++pos;
    }
    if (pos + 1 < body.size() && body[pos] == '/' && body[pos + 1] == '*') {
      auto commentEnd = body.find("*/", pos + 2);
      pos = commentEnd == std::string::npos ? body.size() : commentEnd + 2;
      continue;
    }
    if (pos >= body.size()) {
      break;
    }
    if (body[pos] == ';') {
      ++pos;
      continue;
    }
    size_t nameStart = pos;
    while (pos < body.size() && body[pos] != ':' && body[pos] != ';') {
      ++pos;
    }
    std::string name = TrimWhitespace(body.substr(nameStart, pos - nameStart));
    if (pos >= body.size() || body[pos] != ':') {
      if (pos < body.size()) {
        ++pos;
      }
      continue;
    }
    ++pos;
    size_t valueStart = pos;
    int parenDepth = 0;
    char quote = 0;
    while (pos < body.size()) {
      char ch = body[pos];
      if (quote != 0) {
        if (ch == quote) {
          quote = 0;
        }
        ++pos;
        continue;
      }
      if (ch == '\'' || ch == '"') {
        quote = ch;
        ++pos;
        continue;
      }
      if (ch == '(') {
        ++parenDepth;
        ++pos;
        continue;
      }
      if (ch == ')') {
        if (parenDepth > 0) {
          --parenDepth;
        }
        ++pos;
        continue;
      }
      if (ch == ';' && parenDepth == 0) {
        break;
      }
      ++pos;
    }
    std::string value = TrimWhitespace(body.substr(valueStart, pos - valueStart));
    if (pos < body.size() && body[pos] == ';') {
      ++pos;
    }
    std::string lowerName = ToLowerAscii(name);
    if (lowerName == "font-family") {
      face->family = FirstFontFamily(value);
      continue;
    }
    if (lowerName == "font-weight") {
      face->weight = TrimWhitespace(value);
      continue;
    }
    if (lowerName == "font-style") {
      face->style = TrimWhitespace(value);
      continue;
    }
    if (lowerName != "src") {
      continue;
    }
    std::string lowerValue = ToLowerAscii(value);
    size_t search = 0;
    while (search < value.size()) {
      size_t urlStart = lowerValue.find("url(", search);
      if (urlStart == std::string::npos) {
        break;
      }
      size_t cursor = urlStart + 4;
      while (cursor < value.size() &&
             std::isspace(static_cast<unsigned char>(value[cursor])) != 0) {
        ++cursor;
      }
      std::string inner = {};
      if (cursor < value.size() && (value[cursor] == '\'' || value[cursor] == '"')) {
        char quoteChar = value[cursor];
        size_t endQuote = value.find(quoteChar, cursor + 1);
        if (endQuote == std::string::npos) {
          break;
        }
        inner = value.substr(cursor + 1, endQuote - cursor - 1);
        search = endQuote + 1;
      } else {
        size_t endParen = value.find(')', cursor);
        if (endParen == std::string::npos) {
          break;
        }
        inner = value.substr(cursor, endParen - cursor);
        search = endParen + 1;
      }
      inner = TrimWhitespace(inner);
      std::string prefix = ToLowerAscii(inner.substr(0, std::min<size_t>(inner.size(), 24)));
      if (prefix.rfind("data:font/woff2", 0) == 0) {
        face->dataUri = inner;
        break;
      }
    }
  }
}

static void ParseWoff2FontFaceRules(const std::string& cssContent,
                                    std::vector<ParsedWoff2FontFace>* fontFaces) {
  if (fontFaces == nullptr) {
    return;
  }
  static constexpr const char* FONT_FACE_RULE = "@font-face";
  static constexpr size_t FONT_FACE_RULE_LENGTH = 10;
  size_t pos = 0;
  while (pos < cssContent.size()) {
    if (pos + 1 < cssContent.size() && cssContent[pos] == '/' && cssContent[pos + 1] == '*') {
      auto commentEnd = cssContent.find("*/", pos + 2);
      pos = commentEnd == std::string::npos ? cssContent.size() : commentEnd + 2;
      continue;
    }
    if (cssContent[pos] != '@') {
      ++pos;
      continue;
    }
    if (pos + FONT_FACE_RULE_LENGTH > cssContent.size()) {
      break;
    }
    bool matches = true;
    for (size_t index = 0; index < FONT_FACE_RULE_LENGTH; ++index) {
      auto actual =
          static_cast<char>(std::tolower(static_cast<unsigned char>(cssContent[pos + index])));
      if (actual != FONT_FACE_RULE[index]) {
        matches = false;
        break;
      }
    }
    if (!matches) {
      ++pos;
      continue;
    }
    size_t afterRule = pos + FONT_FACE_RULE_LENGTH;
    if (afterRule < cssContent.size() && IsCssIdentifierChar(cssContent[afterRule])) {
      ++pos;
      continue;
    }
    size_t openBrace = cssContent.find('{', afterRule);
    if (openBrace == std::string::npos) {
      break;
    }
    size_t closeBrace = cssContent.find('}', openBrace + 1);
    if (closeBrace == std::string::npos) {
      break;
    }
    ParsedWoff2FontFace face = {};
    ParseWoff2FontFaceDeclarations(cssContent.substr(openBrace + 1, closeBrace - openBrace - 1),
                                   &face);
    std::string familyKey = ToLowerAscii(TrimWhitespace(face.family));
    if (!familyKey.empty() && !face.dataUri.empty()) {
      face.family = familyKey;
      fontFaces->push_back(std::move(face));
    }
    pos = closeBrace + 1;
  }
}

static std::string NormalizeWoff2Weight(const std::string& value) {
  const std::string lower = ToLowerAscii(TrimWhitespace(value));
  if (lower.empty() || lower == "normal") {
    return "400";
  }
  if (lower == "bold" || lower == "bolder") {
    return "700";
  }
  if (lower == "lighter") {
    return "300";
  }
  char* end = nullptr;
  long number = std::strtol(lower.c_str(), &end, 10);
  if (end == lower.c_str() || number <= 0) {
    return "400";
  }
  if (number < 1) {
    number = 1;
  }
  if (number > 1000) {
    number = 1000;
  }
  return std::to_string(number);
}

static std::string NormalizeWoff2Style(const std::string& value) {
  const std::string lower = ToLowerAscii(TrimWhitespace(value));
  return (lower == "italic" || lower == "oblique") ? "italic" : "normal";
}

static std::string MakeWoff2FaceKey(const std::string& family, const std::string& weight,
                                    const std::string& style) {
  return family + "\x1f" + NormalizeWoff2Weight(weight) + "\x1f" + NormalizeWoff2Style(style);
}

template <typename FaceMap>
static std::string SelectWoff2FaceKey(const FaceMap& faces, const std::string& fontFamilyList,
                                      const std::string& weight, const std::string& style) {
  const std::string wantedWeight = NormalizeWoff2Weight(weight);
  const std::string wantedStyle = NormalizeWoff2Style(style);
  const int wantedWeightNumber = std::atoi(wantedWeight.c_str());
  for (const auto& family : ParseFontFamilyList(fontFamilyList)) {
    const std::string familyKey = ToLowerAscii(family);
    std::string bestKey = {};
    int bestWeightDistance = 0;
    bool bestStyleMatched = false;
    for (const auto& entry : faces) {
      const auto& key = entry.first;
      std::string faceFamily = key;
      std::string faceWeight = "400";
      std::string faceStyle = "normal";
      const auto firstSeparator = key.find('\x1f');
      if (firstSeparator != std::string::npos) {
        faceFamily = key.substr(0, firstSeparator);
        const auto secondSeparator = key.find('\x1f', firstSeparator + 1);
        if (secondSeparator != std::string::npos) {
          faceWeight = key.substr(firstSeparator + 1, secondSeparator - firstSeparator - 1);
          faceStyle = key.substr(secondSeparator + 1);
        }
      }
      if (faceFamily != familyKey) {
        continue;
      }
      const bool styleMatched = faceStyle == wantedStyle;
      const int distance = std::abs(std::atoi(faceWeight.c_str()) - wantedWeightNumber);
      if (bestKey.empty() || (styleMatched && !bestStyleMatched) ||
          (styleMatched == bestStyleMatched && distance < bestWeightDistance)) {
        bestKey = key;
        bestWeightDistance = distance;
        bestStyleMatched = styleMatched;
      }
    }
    if (!bestKey.empty()) {
      return bestKey;
    }
  }
  return {};
}

void SVGParserContext::collectWoff2FontFaces(const std::shared_ptr<DOMNode>& root) {
  if (root == nullptr || !IsSvgElement(root)) {
    return;
  }
  std::string cssText = {};
  CollectWoff2StyleText(root, &cssText);
  if (cssText.empty()) {
    return;
  }
  std::vector<ParsedWoff2FontFace> fontFaces = {};
  ParseWoff2FontFaceRules(cssText, &fontFaces);
  static constexpr size_t MAX_WOFF2_DECODED_SIZE = 64u * 1024u * 1024u;
  for (const auto& entry : fontFaces) {
    auto decoded = DecodeBase64DataURI(entry.dataUri);
    if (decoded == nullptr || decoded->empty()) {
      continue;
    }
    size_t finalSize = woff2::ComputeWOFF2FinalSize(decoded->bytes(), decoded->size());
    if (finalSize == 0 || finalSize > MAX_WOFF2_DECODED_SIZE) {
      continue;
    }
    std::vector<uint8_t> sfnt(finalSize);
    if (!woff2::ConvertWOFF2ToTTF(sfnt.data(), sfnt.size(), decoded->bytes(), decoded->size())) {
      continue;
    }
    auto typeface = tgfx::Typeface::MakeFromBytes(sfnt.data(), sfnt.size(), 0);
    if (typeface == nullptr) {
      continue;
    }
    const std::string faceKey = MakeWoff2FaceKey(entry.family, entry.weight, entry.style);
    auto& face = _woff2FontFaces[faceKey];
    face.typeface = std::move(typeface);
  }
}

Font* SVGParserContext::getOrCreateWoff2Font(const std::string& familyKey) {
  auto cached = _woff2PAGXFonts.find(familyKey);
  if (cached != _woff2PAGXFonts.end()) {
    return cached->second;
  }
  if (_document == nullptr || _woff2FailedFamilies.count(familyKey) > 0) {
    return nullptr;
  }
  auto faceIt = _woff2FontFaces.find(familyKey);
  if (faceIt == _woff2FontFaces.end() || faceIt->second.typeface == nullptr) {
    _woff2FailedFamilies.insert(familyKey);
    return nullptr;
  }
  auto typeface = faceIt->second.typeface;
  int unitsPerEm = typeface->unitsPerEm();
  size_t glyphCount = typeface->glyphsCount();
  if (!typeface->hasOutlines() || unitsPerEm <= 0 || glyphCount <= 1 || glyphCount > 65536u) {
    _woff2FailedFamilies.insert(familyKey);
    return nullptr;
  }
  tgfx::Font tgfxFont(typeface, static_cast<float>(unitsPerEm));
  std::vector<Glyph*> glyphs = {};
  glyphs.reserve(glyphCount - 1);
  for (size_t glyphIndex = 1; glyphIndex < glyphCount; ++glyphIndex) {
    auto glyphID = static_cast<tgfx::GlyphID>(glyphIndex);
    auto* glyph = _document->makeNode<Glyph>();
    float advance = tgfxFont.getAdvance(glyphID);
    if (!std::isfinite(advance)) {
      _woff2FailedFamilies.insert(familyKey);
      return nullptr;
    }
    glyph->advance = advance;
    tgfx::Path glyphPath = {};
    if (!tgfxFont.getPath(glyphID, &glyphPath)) {
      _woff2FailedFamilies.insert(familyKey);
      return nullptr;
    }
    if (!glyphPath.isEmpty()) {
      auto pathData = _document->makeNode<PathData>();
      if (!TGFXPathToPathData(glyphPath, pathData, 200000, 0.25f) || pathData->isEmpty()) {
        _woff2FailedFamilies.insert(familyKey);
        return nullptr;
      }
      glyph->path = pathData;
    }
    glyphs.push_back(glyph);
  }
  auto* font = _document->makeNode<Font>(generateUniqueId("font"));
  font->unitsPerEm = unitsPerEm;
  font->glyphs = std::move(glyphs);
  _woff2PAGXFonts.emplace(familyKey, font);
  return font;
}

std::string SVGParserContext::findWoff2FamilyKey(const std::string& fontFamilyList) const {
  if (_woff2FontFaces.empty()) {
    return {};
  }
  for (const auto& family : ParseFontFamilyList(fontFamilyList)) {
    std::string key = ToLowerAscii(family);
    auto found = _woff2FontFaces.find(key);
    if (found != _woff2FontFaces.end() && found->second.typeface != nullptr) {
      return key;
    }
  }
  const std::string selected = SelectWoff2FaceKey(_woff2FontFaces, fontFamilyList, "", "");
  if (selected.empty()) {
    return {};
  }
  auto found = _woff2FontFaces.find(selected);
  return found != _woff2FontFaces.end() && found->second.typeface != nullptr ? selected
                                                                             : std::string();
}

bool SVGParserContext::hasWoff2TextFont(const std::shared_ptr<DOMNode>& element,
                                        const InheritedStyle& inheritedStyle) {
  if (element == nullptr || _woff2FontFaces.empty()) {
    return false;
  }
  std::string hostFamily = getAttribute(element, "font-family");
  if (hostFamily.empty()) {
    hostFamily = inheritedStyle.fontFamily;
  }
  std::string hostWeight =
      ResolveStyleValue(getAttribute(element, "font-weight"), inheritedStyle.fontWeight);
  std::string hostStyle =
      ResolveStyleValue(getAttribute(element, "font-style"), inheritedStyle.fontStyle);
  if (!SelectWoff2FaceKey(_woff2FontFaces, hostFamily, hostWeight, hostStyle).empty()) {
    return true;
  }
  for (auto child = element->getFirstChild(); child; child = child->getNextSibling()) {
    if (!IsSvgElement(child) || child->name != "tspan") {
      continue;
    }
    std::string tspanFamily = getAttribute(child, "font-family");
    if (tspanFamily.empty()) {
      tspanFamily = hostFamily;
    }
    std::string tspanWeight = ResolveStyleValue(getAttribute(child, "font-weight"), hostWeight);
    std::string tspanStyle = ResolveStyleValue(getAttribute(child, "font-style"), hostStyle);
    if (!SelectWoff2FaceKey(_woff2FontFaces, tspanFamily, tspanWeight, tspanStyle).empty()) {
      return true;
    }
  }
  return false;
}

static void CollectTextRunContent(const std::shared_ptr<DOMNode>& node, std::string* output) {
  if (node == nullptr || output == nullptr) {
    return;
  }
  for (auto child = node->getFirstChild(); child; child = child->getNextSibling()) {
    if (child->type == DOMNodeType::Text) {
      output->append(child->name);
    } else if (IsSvgElement(child) && child->name == "tspan") {
      CollectTextRunContent(child, output);
    }
  }
}

static bool HasDirectChild(const std::shared_ptr<DOMNode>& element, const std::string& name) {
  if (element == nullptr) {
    return false;
  }
  for (auto child = element->getFirstChild(); child; child = child->getNextSibling()) {
    if (IsSvgElement(child) && child->name == name) {
      return true;
    }
  }
  return false;
}

struct Woff2TextRunSpec {
  std::shared_ptr<DOMNode> node = nullptr;
  std::string familyKey = {};
  std::string fontWeight = {};
  std::string fontStyle = {};
  std::string rawText = {};
  float fontSize = DEFAULT_FONT_SIZE;
  std::vector<float> xValues = {};
  std::vector<float> yValues = {};
  std::vector<float> dxValues = {};
  std::vector<float> dyValues = {};
};

struct Woff2GlyphRunData {
  std::string familyKey = {};
  float fontSize = DEFAULT_FONT_SIZE;
  std::vector<uint16_t> glyphs = {};
  std::vector<float> xs = {};
  std::vector<float> ys = {};
};

// XMLDOM keeps whitespace-only text nodes only inside xml:space="preserve" scopes, so exported
// standalone space <tspan> children arrive as real text nodes while legacy files without the
// attribute keep dropping them.
Group* SVGParserContext::convertWoff2Text(const std::shared_ptr<DOMNode>& element,
                                          const InheritedStyle& inheritedStyle) {
  if (element == nullptr || _document == nullptr) {
    return nullptr;
  }
  if (HasDirectChild(element, "textPath")) {
    return nullptr;
  }
  std::string hostFamilyRaw = getAttribute(element, "font-family");
  if (hostFamilyRaw.empty()) {
    hostFamilyRaw = inheritedStyle.fontFamily;
  }
  std::string hostWeight =
      ResolveStyleValue(getAttribute(element, "font-weight"), inheritedStyle.fontWeight);
  std::string hostStyle =
      ResolveStyleValue(getAttribute(element, "font-style"), inheritedStyle.fontStyle);
  const std::string hostFamilyKey =
      SelectWoff2FaceKey(_woff2FontFaces, hostFamilyRaw, hostWeight, hostStyle);
  std::string hostFontSizeAttr = getAttribute(element, "font-size");
  if (hostFontSizeAttr.empty()) {
    hostFontSizeAttr = inheritedStyle.fontSize;
  }
  float hostFontSize =
      hostFontSizeAttr.empty() ? DEFAULT_FONT_SIZE : parseLength(hostFontSizeAttr, _viewBoxHeight);
  if (!std::isfinite(hostFontSize) || hostFontSize < 0) {
    hostFontSize = DEFAULT_FONT_SIZE;
  }
  std::string hostXAttr = getAttribute(element, "x");
  std::string hostYAttr = getAttribute(element, "y");
  auto hostXValues = ParseFloatList(hostXAttr);
  auto hostYValues = ParseFloatList(hostYAttr);
  float hostOriginX = !hostXValues.empty()
                          ? hostXValues.front()
                          : (hostXAttr.empty() ? 0.0f : parseLength(hostXAttr, _viewBoxWidth));
  float hostOriginY = !hostYValues.empty()
                          ? hostYValues.front()
                          : (hostYAttr.empty() ? 0.0f : parseLength(hostYAttr, _viewBoxHeight));
  if (!std::isfinite(hostOriginX)) {
    hostOriginX = 0.0f;
  }
  if (!std::isfinite(hostOriginY)) {
    hostOriginY = 0.0f;
  }
  const bool hasTspan = HasDirectChild(element, "tspan");
  const bool hostPreservesSpace = getAttribute(element, "xml:space") == "preserve";
  std::vector<Woff2TextRunSpec> specs = {};
  if (hasTspan) {
    for (auto child = element->getFirstChild(); child; child = child->getNextSibling()) {
      Woff2TextRunSpec spec = {};
      if (IsSvgElement(child) && child->name == "tspan") {
        spec.node = child;
        CollectTextRunContent(child, &spec.rawText);
        if (spec.rawText.empty()) {
          continue;
        }
        std::string tspanFamily = getAttribute(child, "font-family");
        if (tspanFamily.empty()) {
          tspanFamily = hostFamilyRaw;
        }
        spec.fontWeight = ResolveStyleValue(getAttribute(child, "font-weight"), hostWeight);
        spec.fontStyle = ResolveStyleValue(getAttribute(child, "font-style"), hostStyle);
        spec.familyKey =
            SelectWoff2FaceKey(_woff2FontFaces, tspanFamily, spec.fontWeight, spec.fontStyle);
        std::string tspanSizeAttr = getAttribute(child, "font-size");
        if (tspanSizeAttr.empty()) {
          tspanSizeAttr = hostFontSizeAttr;
        }
        spec.fontSize =
            tspanSizeAttr.empty() ? DEFAULT_FONT_SIZE : parseLength(tspanSizeAttr, _viewBoxHeight);
        if (!std::isfinite(spec.fontSize) || spec.fontSize < 0) {
          spec.fontSize = hostFontSize;
        }
      } else if (child->type == DOMNodeType::Text) {
        spec.node = element;
        spec.rawText = child->name;
        if (spec.rawText.empty()) {
          continue;
        }
        spec.familyKey = hostFamilyKey;
        spec.fontWeight = hostWeight;
        spec.fontStyle = hostStyle;
        spec.fontSize = hostFontSize;
      } else {
        continue;
      }
      spec.xValues = ParseFloatList(getAttribute(spec.node, "x"));
      spec.yValues = ParseFloatList(getAttribute(spec.node, "y"));
      spec.dxValues = ParseFloatList(getAttribute(spec.node, "dx"));
      spec.dyValues = ParseFloatList(getAttribute(spec.node, "dy"));
      specs.push_back(std::move(spec));
    }
  } else {
    Woff2TextRunSpec spec = {};
    spec.node = element;
    CollectTextRunContent(element, &spec.rawText);
    if (!hostPreservesSpace) {
      spec.rawText = NormalizeTextWhitespace(spec.rawText);
    }
    spec.familyKey = hostFamilyKey;
    spec.fontWeight = hostWeight;
    spec.fontStyle = hostStyle;
    spec.fontSize = hostFontSize;
    if (!spec.rawText.empty()) {
      spec.xValues = ParseFloatList(getAttribute(element, "x"));
      spec.yValues = ParseFloatList(getAttribute(element, "y"));
      spec.dxValues = ParseFloatList(getAttribute(element, "dx"));
      spec.dyValues = ParseFloatList(getAttribute(element, "dy"));
      specs.push_back(std::move(spec));
    }
  }
  if (specs.empty()) {
    return nullptr;
  }

  std::vector<Woff2GlyphRunData> runs = {};
  runs.reserve(specs.size());
  bool hasAnchor = false;
  float anchorX = 0.0f;
  float anchorY = 0.0f;
  float lastPenX = 0.0f;
  float lastAdvance = 0.0f;
  float lastY = 0.0f;
  std::string concatenatedText = {};
  for (const auto& spec : specs) {
    auto faceIt = _woff2FontFaces.find(spec.familyKey);
    if (spec.familyKey.empty() || faceIt == _woff2FontFaces.end() ||
        faceIt->second.typeface == nullptr) {
      return nullptr;
    }
    auto typeface = faceIt->second.typeface;
    if (typeface->unitsPerEm() <= 0) {
      return nullptr;
    }
    tgfx::Font measureFont(typeface, spec.fontSize);
    Woff2GlyphRunData run = {};
    run.familyKey = spec.familyKey;
    run.fontSize = spec.fontSize;
    concatenatedText.append(spec.rawText);
    size_t textPosition = 0;
    size_t glyphIndex = 0;
    float penX =
        spec.xValues.empty() ? (hasAnchor ? lastPenX + lastAdvance : hostOriginX) : spec.xValues[0];
    float currentY = spec.yValues.empty() ? (hasAnchor ? lastY : hostOriginY) : spec.yValues[0];
    while (textPosition < spec.rawText.size()) {
      int32_t codePoint = 0;
      size_t consumed = DecodeUTF8(spec.rawText.data() + textPosition,
                                   spec.rawText.size() - textPosition, &codePoint);
      if (consumed == 0) {
        break;
      }
      textPosition += consumed;
      if (glyphIndex < spec.xValues.size()) {
        penX = spec.xValues[glyphIndex];
      }
      float glyphX = penX;
      if (glyphIndex < spec.dxValues.size()) {
        glyphX += spec.dxValues[glyphIndex];
      }
      float glyphY = glyphIndex < spec.yValues.size() ? spec.yValues[glyphIndex] : currentY;
      if (glyphIndex < spec.dyValues.size()) {
        glyphY += spec.dyValues[glyphIndex];
      }
      currentY = glyphY;
      tgfx::GlyphID glyphID = typeface->getGlyphID(static_cast<tgfx::Unichar>(codePoint));
      float advance = glyphID != 0 && spec.fontSize > 0 ? measureFont.getAdvance(glyphID) : 0.0f;
      if (!std::isfinite(glyphX) || !std::isfinite(glyphY) || !std::isfinite(advance)) {
        return nullptr;
      }
      run.glyphs.push_back(static_cast<uint16_t>(glyphID));
      run.xs.push_back(glyphX);
      run.ys.push_back(glyphY);
      penX = glyphX + advance;
      lastPenX = glyphX;
      lastAdvance = advance;
      lastY = glyphY;
      if (!hasAnchor) {
        anchorX = glyphX;
        anchorY = glyphY;
        hasAnchor = true;
      }
      ++glyphIndex;
    }
    if (run.glyphs.empty()) {
      continue;
    }
    runs.push_back(std::move(run));
  }
  if (!hasAnchor || runs.empty()) {
    return nullptr;
  }

  std::vector<Font*> runFonts = {};
  runFonts.reserve(runs.size());
  for (const auto& runData : runs) {
    auto* font = getOrCreateWoff2Font(runData.familyKey);
    if (font == nullptr) {
      return nullptr;
    }
    runFonts.push_back(font);
  }

  auto group = _document->makeNode<Group>();
  auto text = _document->makeNode<Text>();
  text->text = concatenatedText;
  text->position = {anchorX, anchorY};
  // SVG y coordinates address the alphabetic baseline of the first glyph.
  text->baseline = TextBaseline::Alphabetic;

  std::string fontFamily = AuthoredFontFamily(hostFamilyRaw);
  if (!fontFamily.empty()) {
    text->fontFamily = fontFamily;
  }
  // Standard CSS only carries the real face weight and slant; map them back to PAGX fontStyle and
  // keep italic's synthesis fallback instead of inventing synthetic flags.
  const auto fontStyle = ResolveFontStyleSynthesis(hostWeight, hostStyle);
  text->fontStyle = fontStyle.fontStyleName;
  text->fauxBold = fontStyle.fauxBold;
  text->fauxItalic = fontStyle.fauxItalic;
  text->fontSize = hostFontSize;

  std::string letterSpacing = getAttribute(element, "letter-spacing");
  if (letterSpacing.empty()) {
    letterSpacing = inheritedStyle.letterSpacing;
  }
  if (!letterSpacing.empty()) {
    float letterSpacingValue = parseLength(letterSpacing, _viewBoxWidth);
    if (std::isfinite(letterSpacingValue)) {
      text->letterSpacing = letterSpacingValue;
    }
  }

  std::string anchor = getAttribute(element, "text-anchor");
  if (anchor.empty()) {
    anchor = inheritedStyle.textAnchor;
  }
  text->textAnchor = ParseTextAnchor(anchor);
  int decoration = ResolveTextDecoration(inheritedStyle.textDecoration);
  if (decoration != 0) {
    text->customData["text-decoration"] = std::to_string(decoration);
  }

  for (size_t runIndex = 0; runIndex < runs.size(); ++runIndex) {
    const auto& runData = runs[runIndex];
    auto* run = _document->makeNode<GlyphRun>();
    run->font = runFonts[runIndex];
    run->fontSize = runData.fontSize;
    run->glyphs = runData.glyphs;
    run->x = 0.0f;
    float firstY = runData.ys.empty() ? anchorY : runData.ys.front();
    run->y = firstY - anchorY;
    run->positions.reserve(runData.xs.size());
    for (size_t index = 0; index < runData.xs.size(); ++index) {
      run->positions.push_back({runData.xs[index] - anchorX, runData.ys[index] - firstY});
    }
    text->glyphRuns.push_back(run);
  }

  group->elements.push_back(text);
  std::string fillValue = ResolveStyleValue(getAttribute(element, "fill"), inheritedStyle.fill);
  addFillStroke(element, group->elements, inheritedStyle, fillValue != "none");
  return group;
}

Group* SVGParserContext::convertText(const std::shared_ptr<DOMNode>& element,
                                     const InheritedStyle& inheritedStyle) {
  if (hasWoff2TextFont(element, inheritedStyle)) {
    auto woff2Group = convertWoff2Text(element, inheritedStyle);
    if (woff2Group != nullptr) {
      return woff2Group;
    }
  }
  auto group = _document->makeNode<Group>();

  float x = parseLength(getAttribute(element, "x"), _viewBoxWidth);
  float y = parseLength(getAttribute(element, "y"), _viewBoxHeight);

  // Resolve font size early so that em-based dx/dy can be computed correctly.
  std::string fontSizeStr = getAttribute(element, "font-size");
  if (fontSizeStr.empty()) {
    fontSizeStr = inheritedStyle.fontSize;
  }
  float currentFontSize =
      fontSizeStr.empty() ? DEFAULT_FONT_SIZE : parseLength(fontSizeStr, _viewBoxHeight);

  // Parse dx/dy offsets. SVG dx/dy provide relative offsets to the text position.
  x += parseLengthEm(getAttribute(element, "dx"), _viewBoxWidth, currentFontSize);
  y += parseLengthEm(getAttribute(element, "dy"), _viewBoxHeight, currentFontSize);

  // Parse text-anchor attribute for horizontal alignment (use inherited if not set).
  // SVG values: start (default), middle, end.
  std::string anchor = getAttribute(element, "text-anchor");
  if (anchor.empty()) {
    anchor = inheritedStyle.textAnchor;
  }

  // Illustrator-style exports position glyphs with explicit x/y on every <tspan> and encode line
  // breaks as a jump to a new baseline y. Walk children with a pen position and split the content
  // into lines whenever the baseline moves by more than half the font size, so each line keeps
  // its own explicit origin. Concatenating everything into a single run instead would lay
  // following lines out horizontally and overflow the text bounds.
  TextWalkState state;
  state.currentX = x;
  state.currentY = y;
  state.fontSize = currentFontSize;
  collectTextRuns(element, &state, inheritedStyle);

  // Collect the emitted runs: one per detected line, or a single combined run when a
  // <textPath> child turns the text into path-following text.
  const bool preservesSpace = getAttribute(element, "xml:space") == "preserve";
  std::vector<TextLine> emittedRuns;
  if (state.textPathElement) {
    auto normalized =
        preservesSpace ? state.textContent : NormalizeTextWhitespace(state.textContent);
    if (!normalized.empty()) {
      emittedRuns.push_back(TextLine{x,
                                     y,
                                     normalized,
                                     {},
                                     1.0f,
                                     ResolveTextDecoration(inheritedStyle.textDecoration),
                                     ResolveTextTransform(inheritedStyle.textTransform)});
    }
  } else {
    for (const auto& line : state.lines) {
      auto normalized = preservesSpace ? line.text : NormalizeTextWhitespace(line.text);
      if (!normalized.empty()) {
        emittedRuns.push_back(TextLine{line.startX, line.baseline, normalized, line.fill,
                                       line.fillOpacity, line.decoration, line.textTransform});
      }
    }
  }

  bool uniformFill = true;
  bool allRunsNone = false;
  std::string groupFill = {};
  // Gradient / pattern reference declared by the runs (a tspan may be the only place a paint is
  // written), resolved into the group-level Fill instead of being dropped.
  std::string groupPaintRef = {};
  // Alpha of the group-level Fill, taken from the first run when every run agrees.
  float groupFillOpacity = 1.0f;
  if (!emittedRuns.empty()) {
    // Font family: element attribute > inherited style.
    std::string fontFamily = getAttribute(element, "font-family");
    if (fontFamily.empty()) {
      fontFamily = inheritedStyle.fontFamily;
    }
    fontFamily = AuthoredFontFamily(fontFamily);

    // Font weight: element attribute > inherited style.
    // SVG font-weight maps to fontStyle in PAGX (e.g., "Bold", "Light", "Black").
    std::string fontWeight =
        ResolveStyleValue(getAttribute(element, "font-weight"), inheritedStyle.fontWeight);
    // Font style: element attribute > inherited style.
    std::string fontStyleAttr =
        ResolveStyleValue(getAttribute(element, "font-style"), inheritedStyle.fontStyle);
    // Combine font-weight and font-style into the PAGX fontStyle attribute. Numeric
    // weights are rounded to the nearest 100 and mapped to OpenType keywords (Thin,
    // Light, Medium, SemiBold, Bold, ExtraBold, Black) so that 900 does not collapse
    // to 700.
    const auto fontStyleSynthesis = ResolveFontStyleSynthesis(fontWeight, fontStyleAttr);
    const std::string fontStyleName = fontStyleSynthesis.fontStyleName;

    // Letter spacing: element attribute > inherited style.
    std::string letterSpacing = getAttribute(element, "letter-spacing");
    if (letterSpacing.empty()) {
      letterSpacing = inheritedStyle.letterSpacing;
    }
    const float letterSpacingValue =
        letterSpacing.empty() ? 0.0f : parseLength(letterSpacing, _viewBoxWidth);
    const bool hasLetterSpacing = !letterSpacing.empty();

    // Map SVG text-anchor to PAGX TextAnchor. SVG values: start (default), middle, end.
    const auto textAnchorValue = ParseTextAnchor(anchor);

    // Element-level fill; SVG defaults to black when nothing is specified.
    std::string elementFill = ResolveStyleValue(getAttribute(element, "fill"), inheritedStyle.fill);
    if (elementFill.empty()) {
      elementFill = "#000000";
    }
    // A Text node carries a single paint, so runs with different fills need their own Fill.
    std::string firstFill = {};
    float firstFillOpacity = 1.0f;
    allRunsNone = !emittedRuns.empty();
    bool hasNoneRun = false;
    for (const auto& run : emittedRuns) {
      auto fill = run.fill.empty() ? elementFill : run.fill;
      if (fill == "none") {
        hasNoneRun = true;
        continue;
      }
      allRunsNone = false;
      if (firstFill.empty()) {
        firstFill = fill;
        firstFillOpacity = run.fillOpacity;
      } else if (fill != firstFill || run.fillOpacity != firstFillOpacity) {
        uniformFill = false;
        break;
      }
    }

    // A group-level Fill paints every preceding shape, so a run asking for "none" cannot share it:
    // with any painted run present the runs have to be emitted one by one, each carrying its own
    // paint. "All none" is handled by allRunsNone below.
    if (hasNoneRun && !allRunsNone) {
      uniformFill = false;
    }

    // Reference geometry for gradient / pattern paints: objectBoundingBox units resolve against
    // the text element's bounds, the same box the element-level fill would use.
    const Rect textBounds = getShapeBounds(element);

    for (const auto& run : emittedRuns) {
      auto text = _document->makeNode<Text>();
      text->position = {run.startX, run.baseline};
      std::string transformedText = run.text;
      ApplyTextTransform(&transformedText, run.textTransform);
      text->text = transformedText;
      if (!fontFamily.empty()) {
        text->fontFamily = fontFamily;
      }
      text->fontSize = currentFontSize;
      // SVG <text> y attribute specifies the alphabetic baseline position.
      text->baseline = TextBaseline::Alphabetic;
      text->fontStyle = fontStyleName;
      text->fauxBold = fontStyleSynthesis.fauxBold;
      text->fauxItalic = fontStyleSynthesis.fauxItalic;
      if (hasLetterSpacing) {
        text->letterSpacing = letterSpacingValue;
      }
      text->textAnchor = textAnchorValue;
      if (run.decoration != 0) {
        text->customData["text-decoration"] = std::to_string(run.decoration);
      }
      auto fill = run.fill.empty() ? elementFill : run.fill;
      if (!uniformFill && fill != "none") {
        auto runGroup = _document->makeNode<Group>();
        runGroup->elements.push_back(text);
        auto fillNode = _document->makeNode<Fill>();
        if (IsUrlPaint(fill)) {
          // A run may be the only place its paint is declared (a tspan gradient over an unfilled
          // <text>). Resolve the reference here; parseColor would read it as black.
          fillNode->color = getColorSourceForRef(resolveUrl(fill), textBounds);
        } else {
          auto solidColor = _document->makeNode<SolidColor>();
          solidColor->color = parseColorWithStyle(fill, inheritedStyle);
          fillNode->color = solidColor;
        }
        fillNode->alpha = run.fillOpacity;
        runGroup->elements.push_back(fillNode);
        group->elements.push_back(runGroup);
      } else {
        group->elements.push_back(text);
      }
    }

    // A <textPath> child turns this run into path-following text. Emit the TextPath modifier
    // right after the Text so the resulting [Text, TextPath, Fill] ordering matches what the
    // PAGX renderer and HTML exporter expect for path text.
    if (state.textPathElement) {
      auto textPath = convertTextPath(state.textPathElement, element);
      if (textPath) {
        group->elements.push_back(textPath);
      }
    }

    // Runs may be the only place a paint is declared (a tspan fill with no <text> fill). When
    // every run agrees, use that paint for the group instead of the element default.
    if (uniformFill && !firstFill.empty()) {
      std::string elementFill =
          ResolveStyleValue(getAttribute(element, "fill"), inheritedStyle.fill);
      if (elementFill.empty()) {
        elementFill = "#000000";
      }
      // The run's paint wins whenever it says something the element-level paint cannot: a
      // different colour, or the same colour with a different opacity (the element-level
      // addFillStroke would otherwise swallow the tspan's fill-opacity).
      float elementFillOpacity = 1.0f;
      std::string elementOpacityAttr =
          ResolveStyleValue(getAttribute(element, "fill-opacity"), inheritedStyle.fillOpacity);
      if (!elementOpacityAttr.empty()) {
        elementFillOpacity = std::strtof(elementOpacityAttr.c_str(), nullptr);
      }
      bool paintDiffers = elementFill != firstFill || firstFillOpacity != elementFillOpacity;
      if (paintDiffers && IsSolidTextPaint(firstFill)) {
        groupFill = firstFill;
        groupFillOpacity = firstFillOpacity;
      } else if (paintDiffers && IsUrlPaint(firstFill)) {
        groupPaintRef = resolveUrl(firstFill);
        groupFillOpacity = firstFillOpacity;
      }
    }
  }

  if (!groupFill.empty()) {
    auto fillNode = _document->makeNode<Fill>();
    auto solidColor = _document->makeNode<SolidColor>();
    solidColor->color = parseColorWithStyle(groupFill, inheritedStyle);
    fillNode->color = solidColor;
    fillNode->alpha = groupFillOpacity;
    group->elements.push_back(fillNode);
  } else if (!groupPaintRef.empty()) {
    // A tspan-only gradient: resolve the reference at the text bounds so the run's paint survives.
    if (auto* colorSource = getColorSourceForRef(groupPaintRef, getShapeBounds(element))) {
      auto fillNode = _document->makeNode<Fill>();
      fillNode->color = colorSource;
      fillNode->alpha = groupFillOpacity;
      group->elements.push_back(fillNode);
    }
  }
  // Every run asking for "none" must stay unpainted; the element default would otherwise fill them.
  bool includeFill = uniformFill && groupFill.empty() && groupPaintRef.empty() && !allRunsNone;
  addFillStroke(element, group->elements, inheritedStyle, includeFill);
  return group;
}

void SVGParserContext::advanceTextPosition(const std::shared_ptr<DOMNode>& element,
                                           TextWalkState* state) {
  if (element == nullptr || state == nullptr) {
    return;
  }
  auto xAttribute = getAttribute(element, "x");
  auto yAttribute = getAttribute(element, "y");
  if (!xAttribute.empty()) {
    state->currentX = parseLength(xAttribute, _viewBoxWidth);
  } else {
    state->currentX += parseLengthEm(getAttribute(element, "dx"), _viewBoxWidth, state->fontSize);
  }
  if (!yAttribute.empty()) {
    state->currentY = parseLength(yAttribute, _viewBoxHeight);
  } else {
    state->currentY += parseLengthEm(getAttribute(element, "dy"), _viewBoxHeight, state->fontSize);
  }
}

void SVGParserContext::collectTextRuns(const std::shared_ptr<DOMNode>& element,
                                       TextWalkState* state, const InheritedStyle& parentStyle,
                                       int depth) {
  if (!IsSvgElement(element) || state == nullptr || depth >= MAX_SVG_RECURSION_DEPTH) {
    return;
  }
  // Only an explicit x on THIS element anchors the text that follows: a tspan without x continues
  // the previous run's advance, which the importer cannot measure, so a fill split there would
  // start the new run at a stale pen position and overlap the previous one.
  const bool anchored = !getAttribute(element, "x").empty();
  auto child = element->getFirstChild();
  while (child) {
    if (child->type == DOMNodeType::Text) {
      InheritedStyle childStyle = computeInheritedStyle(child, parentStyle);
      // An unresolved fill means the SVG default applies, which is still a concrete paint and
      // must be comparable with an explicit fill on a later run.
      auto fill = childStyle.fill.empty() ? std::string("#000000") : childStyle.fill;
      // Bare text flows at the current pen position: it joins the line of the previous run,
      // or opens the first line at the <text> element origin.
      bool opensLine = state->currentLineIndex < 0 ||
                       fabs(state->currentY - state->lines[state->currentLineIndex].baseline) >
                           state->fontSize * 0.5f;
      // A fill change inside one visual line also opens a run, so each Text keeps one paint.
      // fill-opacity lives on the element that owns the run (the <text> or <tspan>), not on the
      // text node being visited.
      std::string fillOpacityAttr =
          ResolveStyleValue(getAttribute(element, "fill-opacity"), parentStyle.fillOpacity);
      float fillOpacity = 1.0f;
      if (!fillOpacityAttr.empty()) {
        fillOpacity = std::strtof(fillOpacityAttr.c_str(), nullptr);
      }
      auto* currentLine = opensLine ? nullptr : &state->lines[state->currentLineIndex];
      bool fillChanged = currentLine != nullptr && currentLine->fill != fill && anchored &&
                         IsSolidTextPaint(fill) && IsSolidTextPaint(currentLine->fill);
      bool opacityChanged = currentLine != nullptr && currentLine->fillOpacity != fillOpacity &&
                            anchored && IsSolidTextPaint(fill);
      if (opensLine || fillChanged || opacityChanged) {
        state->lines.push_back(TextLine{state->currentX, state->currentY, "", fill, fillOpacity,
                                        ResolveTextDecoration(childStyle.textDecoration),
                                        ResolveTextTransform(childStyle.textTransform)});
        state->currentLineIndex = static_cast<int>(state->lines.size()) - 1;
        currentLine = &state->lines.back();
      }
      currentLine->text += child->name;
      state->textContent += child->name;
    } else if (IsSvgElement(child) && child->name == "tspan") {
      // A tspan's explicit x/y replace the pen position (absolute in the <text> element's
      // coordinate space); dx/dy shift it. Nested tspans continue the walk: Illustrator wraps
      // whole lines in an outer tspan while the inner ones carry the actual positions.
      InheritedStyle childStyle = computeInheritedStyle(child, parentStyle);
      advanceTextPosition(child, state);
      collectTextRuns(child, state, childStyle, depth + 1);
    } else if (IsSvgElement(child) && child->name == "textPath") {
      // <textPath> places the run along a referenced path; SVG ignores x/y on its inner
      // tspans, so no line splitting applies. Reuse the recursive walk to collect every
      // descendant text node into the combined content buffer; line entries it may produce
      // are discarded because the textPath emission path in convertText reads textContent
      // only. The path geometry and offset descriptors are converted separately into a
      // TextPath modifier sibling below.
      state->textPathElement = child;
      collectTextRuns(child, state, computeInheritedStyle(child, parentStyle), depth + 1);
    } else if (IsSvgElement(child)) {
      // Inline wrappers such as <a> keep their text inside the surrounding <text> run.
      if (!isElementHidden(child)) {
        InheritedStyle childStyle = computeInheritedStyle(child, parentStyle);
        advanceTextPosition(child, state);
        collectTextRuns(child, state, childStyle, depth + 1);
      }
    }
    child = child->getNextSibling();
  }
}

TextPath* SVGParserContext::convertTextPath(const std::shared_ptr<DOMNode>& textPathElement,
                                            const std::shared_ptr<DOMNode>& textElement) {
  std::string refId = resolveUrl(getHrefAttribute(textPathElement));
  if (refId.empty()) {
    return nullptr;
  }
  auto it = _elementsById.find(refId);
  if (it == _elementsById.end() || !IsSvgElement(it->second) || it->second->name != "path") {
    return nullptr;
  }
  std::string d = getAttribute(it->second, "d");
  if (d.empty()) {
    return nullptr;
  }
  auto pathData = _document->makeNode<PathData>();
  *pathData = PathDataFromSVGString(d);
  if (pathData->isEmpty()) {
    return nullptr;
  }
  registerPathDataResource(pathData);

  auto textPath = _document->makeNode<TextPath>();
  textPath->path = pathData;

  // startOffset shifts the text start along the path. SVG allows a length or a percentage of
  // the total path length; parseLength resolves the percentage against the measured length.
  std::string startOffset = getAttribute(textPathElement, "startOffset");
  float pathLength = computePathTotalLength(it->second);
  if (!startOffset.empty()) {
    textPath->firstMargin = parseLength(startOffset, pathLength);
  }

  // textLength + lengthAdjust="spacing" stretches the run to fill a fixed span: PAGX models this
  // as forceAlignment, which redistributes glyph spacing across the path region between the
  // first and last margins. Recover lastMargin so the stretched span ends where SVG places it.
  std::string textLength = getAttribute(textElement, "textLength");
  std::string lengthAdjust = getAttribute(textElement, "lengthAdjust");
  if (!textLength.empty() && (lengthAdjust.empty() || lengthAdjust == "spacing")) {
    textPath->forceAlignment = true;
    float span = parseLength(textLength, pathLength);
    if (span > 0 && pathLength > 0) {
      float lastMargin = pathLength - textPath->firstMargin - span;
      if (lastMargin > 0) {
        textPath->lastMargin = lastMargin;
      }
    }
  }

  return textPath;
}
Element* SVGParserContext::convertUse(const std::shared_ptr<DOMNode>& element) {
  if (!IsSvgElement(element) || isUseTargetHidden(element)) {
    return nullptr;
  }
  std::string refId = resolveUrl(getHrefAttribute(element));
  if (refId.empty() || _useStack.count(refId) > 0) {
    return nullptr;
  }
  auto it = _elementsById.find(refId);
  if (it == _elementsById.end() || !IsSvgElement(it->second)) {
    return nullptr;
  }

  // Parse position offset from use element.
  float x = parseLength(getAttribute(element, "x"), _viewBoxWidth);
  float y = parseLength(getAttribute(element, "y"), _viewBoxHeight);

  // Check if referenced element is an image.
  if (it->second->name == "image") {
    std::string imageHref = ResolveImageHref(it->second, getHrefAttribute(it->second));
    if (imageHref.empty()) {
      return nullptr;
    }

    // Get image dimensions from the referenced image element.
    // Note: The transform on the use element is handled by convertToLayer,
    // which sets it on the Layer's matrix. So here we just use the original
    // image dimensions without applying the transform again.
    float imageWidth = parseLength(getAttribute(it->second, "width"), _viewBoxWidth);
    float imageHeight = parseLength(getAttribute(it->second, "height"), _viewBoxHeight);
    return buildImageGroup(imageHref, x, y, imageWidth, imageHeight);
  }

  if (_options.expandUseReferences) {
    _useStack.insert(refId);
    auto node = convertElement(it->second);
    _useStack.erase(refId);
    if (node) {
      if (x != 0 || y != 0) {
        // Wrap in a group with translation.
        auto group = _document->makeNode<Group>();
        group->position = {x, y};
        group->elements.push_back(node);
        return group;
      }
    }
    return node;
  }

  // For non-expanded use references, just create an empty group for now.
  auto group = _document->makeNode<Group>();
  // group->name (removed) = "_useRef:" + refId;
  return group;
}
// Maps a viewBox (minX minY width height) into a viewport of size (vpW × vpH) honouring the SVG
// preserveAspectRatio rules ("[defer] <align> [meet|slice]", default "xMidYMid meet"). The returned
// matrix converts points from viewBox coordinates into the viewport's local space.
static Matrix ComputeViewBoxMatrix(const std::vector<float>& viewBox, float vpW, float vpH,
                                   const std::string& preserveAspectRatio) {
  if (viewBox.size() < 4 || !std::isfinite(viewBox[0]) || !std::isfinite(viewBox[1]) ||
      !std::isfinite(viewBox[2]) || !std::isfinite(viewBox[3]) || viewBox[2] <= 0 ||
      viewBox[3] <= 0 || !std::isfinite(vpW) || !std::isfinite(vpH) || vpW <= 0 || vpH <= 0) {
    return Matrix::Identity();
  }
  float vbX = viewBox[0];
  float vbY = viewBox[1];
  float vbW = viewBox[2];
  float vbH = viewBox[3];

  std::string align = "xMidYMid";
  std::string meetOrSlice = "meet";
  {
    std::istringstream iss(preserveAspectRatio);
    std::vector<std::string> tokens;
    std::string token;
    while (iss >> token) {
      tokens.push_back(token);
    }
    size_t i = 0;
    if (i < tokens.size() && tokens[i] == "defer") {
      i++;
    }
    if (i < tokens.size()) {
      align = tokens[i++];
    }
    if (i < tokens.size()) {
      meetOrSlice = tokens[i++];
    }
  }

  float scaleX = vpW / vbW;
  float scaleY = vpH / vbH;
  if (align != "none") {
    float uniform = (meetOrSlice == "slice") ? std::max(scaleX, scaleY) : std::min(scaleX, scaleY);
    scaleX = uniform;
    scaleY = uniform;
  }

  float tx = -vbX * scaleX;
  float ty = -vbY * scaleY;
  if (align.find("xMid") != std::string::npos) {
    tx += (vpW - vbW * scaleX) / 2.0f;
  } else if (align.find("xMax") != std::string::npos) {
    tx += vpW - vbW * scaleX;
  }
  if (align.find("YMid") != std::string::npos) {
    ty += (vpH - vbH * scaleY) / 2.0f;
  } else if (align.find("YMax") != std::string::npos) {
    ty += vpH - vbH * scaleY;
  }
  return Matrix::Translate(tx, ty) * Matrix::Scale(scaleX, scaleY);
}
Layer* SVGParserContext::convertUseContainer(const std::shared_ptr<DOMNode>& useElement,
                                             const std::shared_ptr<DOMNode>& refElement,
                                             const InheritedStyle& inheritedStyle, int depth) {
  if (!IsSvgElement(useElement) || !IsSvgElement(refElement) ||
      isElementHiddenIncludingAncestors(refElement)) {
    return nullptr;
  }
  std::string refId = resolveUrl(getHrefAttribute(useElement));
  float x = parseLength(getAttribute(useElement, "x"), _viewBoxWidth);
  float y = parseLength(getAttribute(useElement, "y"), _viewBoxHeight);

  // The use's x/y establishes the referenced content's origin. For <symbol>/<svg> the use's
  // width/height define a viewport that the referenced viewBox is fitted into (per
  // preserveAspectRatio); a plain <g> has no viewport of its own.
  Matrix contentMatrix = Matrix::Translate(x, y);
  if (refElement->name == "symbol" || refElement->name == "svg") {
    auto viewBox = parseViewBox(getAttribute(refElement, "viewBox"));
    float useWidth = parseLength(getAttribute(useElement, "width"), _viewBoxWidth);
    float useHeight = parseLength(getAttribute(useElement, "height"), _viewBoxHeight);
    if (viewBox.size() >= 4 && viewBox[2] > 0 && viewBox[3] > 0 && useWidth > 0 && useHeight > 0) {
      contentMatrix =
          contentMatrix * ComputeViewBoxMatrix(viewBox, useWidth, useHeight,
                                               getAttribute(refElement, "preserveAspectRatio"));
    }
  }

  auto group = _document->makeNode<Layer>();
  group->matrix = contentMatrix;
  // The instance positioning and the referenced element's own transform animation must stay on
  // separate layers: a replace animation on the container writes the whole matrix channel, which
  // would otherwise erase the use's x/y and the symbol viewport mapping.
  auto content = _document->makeNode<Layer>();
  group->children.push_back(content);

  InheritedStyle refStyle = computeInheritedStyle(refElement, inheritedStyle);
  _useStack.insert(refId);
  auto child = refElement->getFirstChild();
  while (child) {
    auto childLayer = convertToLayer(child, refStyle, depth + 1);
    if (childLayer) {
      content->children.push_back(childLayer);
    }
    child = child->getNextSibling();
  }
  _useStack.erase(refId);

  if (content->children.empty()) {
    return nullptr;
  }

  // A referenced <g>/<symbol>/<svg> may carry its own mask or clip-path.
  // Expanding a <use> copies only the referenced subtree children, so the referenced
  // element's own mask attributes are applied here; otherwise the mask is silently dropped.
  std::string refMaskAttr = getAttribute(refElement, "mask");
  if (!refMaskAttr.empty() && refMaskAttr != "none") {
    auto maskIt = _defs.find(resolveUrl(refMaskAttr));
    if (maskIt != _defs.end()) {
      auto* maskLayer = convertMaskElement(maskIt->second, refStyle);
      if (maskLayer) {
        // One mask definition expands into one instance per <use> reference; ids must stay
        // unique across instances, otherwise mask="@..." can resolve to the wrong one.
        maskLayer->id = maskLayer->id + "_" + std::to_string(++_maskInstanceSeq);
        maskLayer->name = maskLayer->id;
        // The mask geometry is authored in the referenced element's space, so it has to carry the
        // instance mapping too; otherwise the clip stays at the defs origin while the content moves.
        maskLayer->matrix = contentMatrix * maskLayer->matrix;
        group->mask = maskLayer;
        group->maskType = (getAttribute(maskIt->second, "mask-type") == "alpha")
                              ? MaskType::Alpha
                              : MaskType::Luminance;
        _maskLayers.push_back(maskLayer);
      }
    }
  }

  std::string refClipAttr = getAttribute(refElement, "clip-path");
  if (!refClipAttr.empty() && refClipAttr != "none") {
    auto clipIt = _defs.find(resolveUrl(refClipAttr));
    if (clipIt != _defs.end()) {
      auto* clipLayer = convertMaskElement(clipIt->second, refStyle);
      if (clipLayer) {
        EnsureOpaqueClipMaskFill(_document, clipLayer);
        clipLayer->matrix = contentMatrix * clipLayer->matrix;
        if (group->mask != nullptr) {
          // Both mask and clip-path are present: clip-path goes on the outer layer and the
          // mask stays on the inner one.
          auto* wrapper = _document->makeNode<Layer>();
          wrapper->mask = clipLayer;
          wrapper->maskType = clipPathMaskType(clipIt->second);
          wrapper->matrix = group->matrix;
          wrapper->alpha = group->alpha;
          group->matrix = Matrix::Identity();
          group->alpha = 1.0f;
          wrapper->children.push_back(group);
          _maskLayers.push_back(clipLayer);
          group = wrapper;
        } else {
          group->mask = clipLayer;
          group->maskType = clipPathMaskType(clipIt->second);
          _maskLayers.push_back(clipLayer);
        }
      }
    }
  }

  // The referenced container may carry its own animate / animateTransform children; the copy above
  // only converts the subtree, so register the container itself against the instantiated group.
  registerAnimatedElement(refElement, content);

  return group;
}
// Resolves an image href against the xml:base chain inherited from the image element and its
// ancestors. Absolute URLs, rooted paths and fragment references are used as-is.
static std::string ResolveImageHref(const std::shared_ptr<DOMNode>& imageElement,
                                    const std::string& href) {
  if (imageElement == nullptr || href.empty()) {
    return href;
  }
  if (!IsRelativeFilePath(href) || href[0] == '#') {
    return href;
  }
  std::vector<std::string> bases = {};
  const DOMNode* current = imageElement.get();
  for (int depth = 0; current != nullptr && depth < MAX_SVG_RECURSION_DEPTH; ++depth) {
    const std::string* baseAttr = current->findAttribute("xml:base");
    if (baseAttr != nullptr && !baseAttr->empty()) {
      bases.push_back(*baseAttr);
    }
    current = current->parent;
  }
  std::string base = {};
  for (auto it = bases.rbegin(); it != bases.rend(); ++it) {
    std::string value = TrimWhitespace(*it);
    if (value.empty()) {
      continue;
    }
    if (!IsRelativeFilePath(value)) {
      base = value;
    } else if (base.empty()) {
      base = value;
    } else {
      if (base.back() != '/') {
        base += '/';
      }
      base += value;
    }
  }
  if (base.empty()) {
    return href;
  }
  if (base.back() != '/') {
    base += '/';
  }
  return base + href;
}

// Builds a Rectangle + ImagePattern fill group rendering an image at the given box. Shared by the
// direct <image> element and <use> references to an image. The box (x, y, width, height) is in the
// element's own coordinate space; any transform on the host element is applied by the parent Layer.
Group* SVGParserContext::buildImageGroup(const std::string& imageHref, float x, float y,
                                         float width, float height) {
  if (imageHref.empty() || width <= 0 || height <= 0) {
    return nullptr;
  }

  auto imageNode = registerImageResource(imageHref);
  if (!imageNode) {
    return nullptr;
  }

  auto rect = _document->makeNode<Rectangle>();
  rect->position.x = x + width / 2;
  rect->position.y = y + height / 2;
  rect->size.width = width;
  rect->size.height = height;

  auto pattern = _document->makeNode<ImagePattern>();
  pattern->image = imageNode;
  // Position the pattern at the rectangle's origin so the image covers the box.
  pattern->matrix = Matrix::Translate(x, y);

  auto fill = _document->makeNode<Fill>();
  fill->color = pattern;

  auto group = _document->makeNode<Group>();
  group->elements.push_back(rect);
  group->elements.push_back(fill);
  return group;
}
// Converts a direct <image> element into a Rectangle + ImagePattern fill group. The element's
// transform / clip-path / mask are handled by convertToLayer on the owning Layer.
Element* SVGParserContext::convertImage(const std::shared_ptr<DOMNode>& element) {
  std::string imageHref = ResolveImageHref(element, getHrefAttribute(element));
  if (imageHref.empty()) {
    return nullptr;
  }
  float x = parseLength(getAttribute(element, "x"), _viewBoxWidth);
  float y = parseLength(getAttribute(element, "y"), _viewBoxHeight);
  float width = parseLength(getAttribute(element, "width"), _viewBoxWidth);
  float height = parseLength(getAttribute(element, "height"), _viewBoxHeight);
  return buildImageGroup(imageHref, x, y, width, height);
}

static float SanitizeGradientCoordinate(float value, float defaultValue) {
  return std::isfinite(value) ? value : defaultValue;
}

// objectBoundingBox maps gradient space through the shape bounds before gradientTransform.
static Matrix BuildGradientMappingMatrix(const std::string& gradientUnits,
                                         const std::string& gradientTransform,
                                         const Rect& shapeBounds) {
  Matrix mapping = Matrix::Identity();
  if (gradientUnits == "objectBoundingBox") {
    mapping = Matrix::Translate(shapeBounds.x, shapeBounds.y) *
              Matrix::Scale(shapeBounds.width, shapeBounds.height);
  }
  return mapping * MatrixFromSVGTransform(gradientTransform);
}

static bool HasDirectStopElement(const std::shared_ptr<DOMNode>& element) {
  for (auto child = element->getFirstChild(); child; child = child->getNextSibling()) {
    if (IsSvgElement(child) && child->name == "stop") {
      return true;
    }
  }
  return false;
}

std::shared_ptr<DOMNode> SVGParserContext::resolveGradientReference(
    const std::shared_ptr<DOMNode>& element) {
  if (element == nullptr) {
    return nullptr;
  }
  std::string href = TrimWhitespace(getHrefAttribute(element));
  if (href.size() < 2 || href[0] != '#') {
    return nullptr;
  }
  auto it = _elementsById.find(href.substr(1));
  if (it == _elementsById.end() || it->second == nullptr || !IsSvgElement(it->second)) {
    return nullptr;
  }
  const auto& name = it->second->name;
  if (name != "linearGradient" && name != "radialGradient") {
    return nullptr;
  }
  return it->second;
}

std::string SVGParserContext::getGradientAttribute(const std::shared_ptr<DOMNode>& element,
                                                   const std::string& name,
                                                   const std::string& defaultValue) {
  std::unordered_set<const DOMNode*> visited = {};
  auto current = element;
  for (int depth = 0; current != nullptr && depth < MAX_SVG_RECURSION_DEPTH; depth++) {
    if (!visited.insert(current.get()).second) {
      break;
    }
    std::string value = getAttribute(current, name);
    if (!value.empty()) {
      return value;
    }
    current = resolveGradientReference(current);
  }
  return defaultValue;
}

void SVGParserContext::collectGradientStops(const std::shared_ptr<DOMNode>& element,
                                            std::vector<ColorStop*>& colorStops) {
  std::unordered_set<const DOMNode*> visited = {};
  auto current = element;
  for (int depth = 0; current != nullptr && depth < MAX_SVG_RECURSION_DEPTH; depth++) {
    if (!visited.insert(current.get()).second) {
      return;
    }
    if (HasDirectStopElement(current)) {
      parseGradientStops(current, colorStops);
      return;
    }
    current = resolveGradientReference(current);
  }
}

LinearGradient* SVGParserContext::convertLinearGradient(const std::shared_ptr<DOMNode>& element,
                                                        const Rect& shapeBounds) {
  auto gradient = _document->makeNode<LinearGradient>();

  gradient->id = getAttribute(element, "id");

  std::string gradientUnits = getGradientAttribute(element, "gradientUnits", "objectBoundingBox");
  float x1 = SanitizeGradientCoordinate(
      parseLength(getGradientAttribute(element, "x1", "0%"), 1.0f), 0.0f);
  float y1 = SanitizeGradientCoordinate(
      parseLength(getGradientAttribute(element, "y1", "0%"), 1.0f), 0.0f);
  float x2 = SanitizeGradientCoordinate(
      parseLength(getGradientAttribute(element, "x2", "100%"), 1.0f), 1.0f);
  float y2 = SanitizeGradientCoordinate(
      parseLength(getGradientAttribute(element, "y2", "0%"), 1.0f), 0.0f);
  std::string gradientTransform = getGradientAttribute(element, "gradientTransform", "");

  Matrix matrix = BuildGradientMappingMatrix(gradientUnits, gradientTransform, shapeBounds);

  Point start = matrix.mapPoint(Point{x1, y1});
  if (!std::isfinite(start.x) || !std::isfinite(start.y)) {
    start = {x1, y1};
  }
  Point end = matrix.mapPoint(Point{x2, y2});
  if (!std::isfinite(end.x) || !std::isfinite(end.y)) {
    end = {x2, y2};
  }
  float dx = x2 - x1;
  float dy = y2 - y1;
  float lenSq = dx * dx + dy * dy;
  float det = matrix.a * matrix.d - matrix.b * matrix.c;
  if (lenSq > 1e-12f && std::isfinite(det) && std::fabs(det) > 1e-12f) {
    // Under an affine mapping the level sets of the gradient field stay correct when the PAGX end
    // point is derived from L^-T * d scaled to |end - start| instead of mapping (x2, y2) directly.
    float cx = (matrix.d * dx - matrix.b * dy) / det / lenSq;
    float cy = (-matrix.c * dx + matrix.a * dy) / det / lenSq;
    float coeffSq = cx * cx + cy * cy;
    if (std::isfinite(coeffSq) && coeffSq > 1e-20f) {
      float endX = start.x + cx / coeffSq;
      float endY = start.y + cy / coeffSq;
      if (std::isfinite(endX) && std::isfinite(endY)) {
        end = {endX, endY};
      }
    }
  }
  gradient->startPoint = start;
  gradient->endPoint = end;

  // SVG gradients are resolved into the parent container's coordinate space above, so disable
  // per-geometry fitting instead of using the default normalized 0-1 space.
  gradient->fitsToGeometry = false;

  collectGradientStops(element, gradient->colorStops);

  return gradient;
}
RadialGradient* SVGParserContext::convertRadialGradient(const std::shared_ptr<DOMNode>& element,
                                                        const Rect& shapeBounds) {
  auto gradient = _document->makeNode<RadialGradient>();

  gradient->id = getAttribute(element, "id");

  std::string gradientUnits = getGradientAttribute(element, "gradientUnits", "objectBoundingBox");
  float cx = SanitizeGradientCoordinate(
      parseLength(getGradientAttribute(element, "cx", "50%"), 1.0f), 0.5f);
  float cy = SanitizeGradientCoordinate(
      parseLength(getGradientAttribute(element, "cy", "50%"), 1.0f), 0.5f);
  float r = SanitizeGradientCoordinate(parseLength(getGradientAttribute(element, "r", "50%"), 1.0f),
                                       0.5f);
  std::string gradientTransform = getGradientAttribute(element, "gradientTransform", "");

  // Center and radius stay in gradient space; the matrix carries objectBoundingBox scaling
  // (including non-uniform bounds) and gradientTransform so the gradient stays elliptical.
  gradient->center = {cx, cy};
  gradient->radius = r;
  gradient->matrix = BuildGradientMappingMatrix(gradientUnits, gradientTransform, shapeBounds);
  gradient->fitsToGeometry = false;

  collectGradientStops(element, gradient->colorStops);

  return gradient;
}
ImagePattern* SVGParserContext::convertPattern(const std::shared_ptr<DOMNode>& element,
                                               const Rect& shapeBounds) {
  auto pattern = _document->makeNode<ImagePattern>();

  pattern->id = getAttribute(element, "id");

  // SVG patterns are already resolved into absolute coordinates via the matrix below (the
  // parent container's (Layer or Group) coordinate space in PAGX), so skip per-geometry fitting
  // instead of using the default LetterBox scale mode.
  pattern->scaleMode = ScaleMode::None;

  // Parse pattern dimensions from SVG attributes.
  float patternWidth = parseLength(getAttribute(element, "width"), 1.0f);
  float patternHeight = parseLength(getAttribute(element, "height"), 1.0f);

  // Check patternUnits - determines how pattern x/y/width/height are interpreted.
  // Default is objectBoundingBox, meaning values are relative to the shape bounds.
  std::string patternUnitsStr = getAttribute(element, "patternUnits", "objectBoundingBox");
  bool patternUnitsIsObjectBoundingBox = (patternUnitsStr == "objectBoundingBox");

  // Determine tile mode based on whether pattern covers the full shape.
  // When patternUnits is objectBoundingBox and width/height are 1.0 (100%),
  // the pattern covers the entire shape and should not repeat.
  if (patternUnitsIsObjectBoundingBox && patternWidth >= 1.0f && patternHeight >= 1.0f) {
    pattern->tileModeX = TileMode::Clamp;
    pattern->tileModeY = TileMode::Clamp;
  } else {
    // Pattern tile is smaller than shape - use repeat mode.
    pattern->tileModeX = TileMode::Repeat;
    pattern->tileModeY = TileMode::Repeat;
  }

  // Check patternContentUnits - determines how pattern content coordinates are interpreted.
  // Default is userSpaceOnUse, meaning content uses absolute coordinates.
  std::string contentUnitsStr = getAttribute(element, "patternContentUnits", "userSpaceOnUse");
  bool contentUnitsIsObjectBoundingBox = (contentUnitsStr == "objectBoundingBox");

  // Look for image reference inside the pattern.
  auto child = element->getFirstChild();
  while (child) {
    if (IsSvgElement(child) && child->name == "use") {
      std::string imageId = resolveUrl(getHrefAttribute(child));

      // Find the referenced image in defs.
      auto imgIt = _elementsById.find(imageId);
      if (imgIt != _elementsById.end() && IsSvgElement(imgIt->second) &&
          imgIt->second->name == "image") {
        std::string imageHref = ResolveImageHref(imgIt->second, getHrefAttribute(imgIt->second));

        // Register the image resource and use the reference pointer.
        auto imageNode = registerImageResource(imageHref);
        pattern->image = imageNode;

        // Parse transform on the use element.
        std::string useTransform = getAttribute(child, "transform");
        Matrix useMatrix = MatrixFromSVGTransform(useTransform);

        // Construct the complete transformation matrix for the ImagePattern.
        // In SVG with patternContentUnits="objectBoundingBox", the transformation chain is:
        //   image pixels → useMatrix → pattern space (0-1) → shapeBounds → screen space
        //
        // tgfx ImagePattern matrix maps from screen coordinates to image coordinates.
        // The tgfx shader internally inverts the matrix we provide, so we should provide
        // the forward transformation (image pixels to screen pixels).
        //
        // Forward transform = T(shapeBounds.origin) * S(shapeBounds.size) * useMatrix
        //
        // This means:
        // 1. useMatrix transforms image pixels to pattern space (0-1 coordinates)
        // 2. Scale by shapeBounds.size transforms to user space dimensions
        // 3. Translate by shapeBounds.origin positions the pattern at the shape location

        Matrix forwardMatrix = Matrix::Identity();
        if (contentUnitsIsObjectBoundingBox) {
          // Pattern content is in objectBoundingBox coordinates (0-1).
          // Build the complete forward transform: image pixels → screen pixels
          forwardMatrix = Matrix::Translate(shapeBounds.x, shapeBounds.y) *
                          Matrix::Scale(shapeBounds.width, shapeBounds.height) * useMatrix;
        } else {
          // Pattern content is in userSpaceOnUse coordinates.
          // useMatrix transforms image directly to user space, then translate to shape bounds.
          forwardMatrix = Matrix::Translate(shapeBounds.x, shapeBounds.y) * useMatrix;
        }

        pattern->matrix = forwardMatrix;
      }
    } else if (IsSvgElement(child) && child->name == "image") {
      // Direct image element inside pattern.
      std::string imageHref = ResolveImageHref(child, getHrefAttribute(child));

      // Register the image resource and use the reference pointer.
      auto imageNode = registerImageResource(imageHref);
      pattern->image = imageNode;

      std::string imageTransform = getAttribute(child, "transform");
      Matrix imageMatrix = MatrixFromSVGTransform(imageTransform);

      if (contentUnitsIsObjectBoundingBox) {
        // Image dimensions are 0-1 ratios, scale by shape bounds.
        pattern->matrix = Matrix::Translate(shapeBounds.x, shapeBounds.y) *
                          Matrix::Scale(shapeBounds.width, shapeBounds.height) * imageMatrix;
      } else {
        // Image dimensions are absolute, translate to shape bounds origin.
        pattern->matrix = Matrix::Translate(shapeBounds.x, shapeBounds.y) * imageMatrix;
      }
    }
    child = child->getNextSibling();
  }

  return pattern;
}
static bool IsPaintNode(NodeType type) {
  return type == NodeType::Fill || type == NodeType::Stroke;
}

// A clipPath only contributes geometry; SVG ignores the paint declared inside it. PAGX masks are
// alpha based, so a clip shape with "fill: none" would render nothing and hide the whole masked
// layer. Give every geometry set an opaque fill before it becomes a mask.
static void EnsureOpaqueClipFill(const std::shared_ptr<PAGXDocument>& document,
                                 std::vector<Element*>& elements) {
  bool hasPaint = false;
  bool hasGeometry = false;
  for (auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (IsPaintNode(element->nodeType())) {
      hasPaint = true;
    } else if (element->nodeType() == NodeType::Group) {
      auto* group = static_cast<Group*>(element);
      EnsureOpaqueClipFill(document, group->elements);
    } else {
      hasGeometry = true;
    }
  }
  if (!hasGeometry || hasPaint) {
    return;
  }
  auto* fill = document->makeNode<Fill>();
  auto* color = document->makeNode<SolidColor>();
  color->color = {1, 1, 1, 1, ColorSpace::SRGB};
  fill->color = color;
  elements.push_back(fill);
}

static void EnsureOpaqueClipMaskFill(const std::shared_ptr<PAGXDocument>& document, Layer* layer) {
  if (layer == nullptr) {
    return;
  }
  for (auto* child : layer->children) {
    EnsureOpaqueClipMaskFill(document, child);
  }
  EnsureOpaqueClipFill(document, layer->contents);
}

static bool IsClipPathShape(const std::shared_ptr<DOMNode>& node) {
  const std::string& name = node->name;
  return name == "rect" || name == "circle" || name == "ellipse" || name == "path" ||
         name == "polygon" || name == "polyline" || name == "line";
}

bool SVGParserContext::clipPathContentHasStroke(const std::shared_ptr<DOMNode>& element,
                                                bool inheritedStroke) {
  if (!IsSvgElement(element)) {
    return false;
  }
  bool stroked = inheritedStroke;
  std::string stroke = getAttribute(element, "stroke");
  if (!stroke.empty() && !IsInheritValue(stroke)) {
    stroked = stroke != "none";
  }
  if (IsClipPathShape(element)) {
    return stroked;
  }
  // A <use> can resolve to a stroked shape the walker cannot inspect from here.
  if (element->name == "use") {
    return true;
  }
  for (auto child = element->getFirstChild(); child; child = child->getNextSibling()) {
    if (clipPathContentHasStroke(child, stroked)) {
      return true;
    }
  }
  return false;
}

MaskType SVGParserContext::clipPathMaskType(const std::shared_ptr<DOMNode>& clipElement) {
  if (!IsSvgElement(clipElement)) {
    return MaskType::Alpha;
  }
  if (getAttribute(clipElement, "clipPathUnits") == "objectBoundingBox") {
    return MaskType::Alpha;
  }
  return clipPathContentHasStroke(clipElement, false) ? MaskType::Alpha : MaskType::Contour;
}

Layer* SVGParserContext::convertMaskElement(const std::shared_ptr<DOMNode>& maskElement,
                                            const InheritedStyle& parentStyle) {
  if (!IsSvgElement(maskElement)) {
    return nullptr;
  }
  auto maskLayer = _document->makeNode<Layer>();
  maskLayer->id = getAttribute(maskElement, "id");
  maskLayer->name = maskLayer->id;
  maskLayer->visible = true;

  // Compute inherited style from the mask element itself (it may have fill="white" etc.).
  InheritedStyle maskStyle = computeInheritedStyle(maskElement, parentStyle);

  // Parse mask contents recursively.
  parseMaskChildren(maskElement, maskLayer, maskStyle, Matrix::Identity());

  parseCustomData(maskElement, maskLayer);

  return maskLayer;
}
void SVGParserContext::parseMaskChildren(const std::shared_ptr<DOMNode>& parent, Layer* maskLayer,
                                         const InheritedStyle& parentStyle,
                                         const Matrix& parentMatrix) {
  auto child = parent->getFirstChild();
  while (child) {
    if (!IsSvgElement(child) || isElementHidden(child) ||
        (child->name == "use" && isUseTargetHidden(child))) {
      child = child->getNextSibling();
      continue;
    }
    if (child->name == "rect" || child->name == "circle" || child->name == "ellipse" ||
        child->name == "path" || child->name == "polygon" || child->name == "polyline" ||
        child->name == "use" || child->name == "image") {
      InheritedStyle inheritedStyle = computeInheritedStyle(child, parentStyle);
      std::string transformStr = getAttribute(child, "transform");
      Matrix combinedMatrix = parentMatrix;
      if (!transformStr.empty()) {
        combinedMatrix = combinedMatrix * MatrixFromSVGTransform(transformStr);
      }
      bool hasTransform = !combinedMatrix.isIdentity();
      if (hasTransform) {
        auto subLayer = _document->makeNode<Layer>();
        subLayer->matrix = combinedMatrix;
        convertChildren(child, subLayer->contents, inheritedStyle);
        maskLayer->children.push_back(subLayer);
        // Mask content can carry SMIL animations; registering the host layer is required for
        // those animations to bind.
        registerAnimatedElement(child, subLayer);
      } else {
        // Each SVG shape carries its own paint, so wrap it in a Group to isolate the fill/stroke.
        // Otherwise multiple shapes sharing the mask layer's flat contents list would let a later
        // shape's Fill paint all preceding geometry (e.g. a white rect followed by black holes
        // would collapse into an all-black mask, blanking a luminance mask).
        auto group = _document->makeNode<Group>();
        convertChildren(child, group->elements, inheritedStyle);
        if (!group->elements.empty()) {
          // Every mask shape goes through a child layer, animated or not. The runtime draws the
          // layer's own contents before its children, so mixing the two paths for one mask reverses
          // the SVG paint order (a later black rect would cover an earlier white circle).
          auto subLayer = _document->makeNode<Layer>();
          if (_smilAnimations.count(child.get()) > 0) {
            // Path/Stroke are put directly into the layer: an intermediate Group prevents stroke
            // channels from resolving their host element.
            convertChildren(child, subLayer->contents, inheritedStyle);
            registerAnimatedElement(child, subLayer);
          } else {
            subLayer->contents.push_back(group);
          }
          maskLayer->children.push_back(subLayer);
        }
      }
    } else if (child->name == "g") {
      InheritedStyle inheritedStyle = computeInheritedStyle(child, parentStyle);
      std::string groupTransform = getAttribute(child, "transform");
      Matrix combinedMatrix = parentMatrix;
      if (!groupTransform.empty()) {
        combinedMatrix = combinedMatrix * MatrixFromSVGTransform(groupTransform);
      }
      parseMaskChildren(child, maskLayer, inheritedStyle, combinedMatrix);
    }
    child = child->getNextSibling();
  }
}
static bool IsEmptyGradientColorSource(const ColorSource* source) {
  if (source == nullptr) {
    return true;
  }
  switch (source->nodeType()) {
    case NodeType::LinearGradient:
    case NodeType::RadialGradient:
    case NodeType::ConicGradient:
    case NodeType::DiamondGradient:
      return static_cast<const Gradient*>(source)->colorStops.empty();
    default:
      return false;
  }
}

bool SVGParserContext::convertFilterElement(const std::shared_ptr<DOMNode>& filterElement,
                                            std::vector<LayerFilter*>& filters,
                                            std::vector<LayerStyle*>& styles,
                                            ShadowOnlyType* outShadowOnlyType) {
  SVGFilterParser parser(this);
  return parser.parse(filterElement, filters, styles, outShadowOnlyType);
}

void SVGParserContext::addFillStroke(const std::shared_ptr<DOMNode>& element,
                                     std::vector<Element*>& contents,
                                     const InheritedStyle& inheritedStyle, bool includeFill) {
  // Lazily compute shape bounds only when needed (for gradient/pattern references).
  bool boundsComputed = false;
  Rect shapeBounds = {};

  // Determine effective fill value (element attribute overrides inherited).
  std::string fill = ResolveStyleValue(getAttribute(element, "fill"), inheritedStyle.fill);

  // Determine the effective fill-rule once so it applies to every fill branch below. Inside a
  // <clipPath> the winding rule is carried by `clip-rule` rather than `fill-rule`, and a clip
  // child usually has no `fill` attribute (taking the default-black branch), so honour either
  // spelling here to keep an even-odd clip's interior hole intact.
  std::string fillRule = getAttribute(element, "fill-rule");
  if (IsInheritValue(fillRule)) {
    fillRule = inheritedStyle.fillRule;
  } else if (fillRule.empty()) {
    fillRule = getAttribute(element, "clip-rule");
    if (fillRule.empty() || IsInheritValue(fillRule)) {
      fillRule = inheritedStyle.fillRule;
    }
  }
  if (IsInheritValue(fillRule)) {
    fillRule.clear();
  }
  FillRule effectiveFillRule = (fillRule == "evenodd") ? FillRule::EvenOdd : FillRule::Winding;

  // A shape carrying a DOM `id` (assigned by the HTML importer for animated inline-SVG shapes) gets
  // deterministic painter ids so the pre-resolve animation objects can target its Fill / Stroke by
  // string. Empty when the shape has no id (the common static case), which leaves the node id blank.
  std::string elementId = getAttribute(element, "id");
  std::string fillId = elementId.empty() ? std::string() : elementId + "__fill";
  std::string strokeId = elementId.empty() ? std::string() : elementId + "__stroke";

  // Only add fill if we have an effective fill value that is not "none".
  // If fill is empty and no inherited value, SVG default is black fill.
  // But if inherited value is "none", we skip fill entirely.
  if (includeFill && fill != "none") {
    if (fill.empty()) {
      // No fill specified anywhere - use SVG default black.
      auto fillNode = _document->makeNode<Fill>();
      fillNode->id = fillId;
      auto solidColor = _document->makeNode<SolidColor>();
      solidColor->color = {0, 0, 0, 1, ColorSpace::SRGB};
      fillNode->color = solidColor;
      fillNode->fillRule = effectiveFillRule;
      contents.push_back(fillNode);
    } else if (fill.compare(0, 4, "url(") == 0) {
      std::string refId = resolveUrl(fill);
      // Use getColorSourceForRef which handles reference counting.
      if (!boundsComputed) {
        shapeBounds = getShapeBounds(element);
        boundsComputed = true;
      }
      ColorSource* colorSource = getColorSourceForRef(refId, shapeBounds);
      if (!IsEmptyGradientColorSource(colorSource)) {
        auto fillNode = _document->makeNode<Fill>();
        fillNode->id = fillId;
        fillNode->color = colorSource;
        // Apply fill-opacity even for url() fills.
        std::string fillOpacity =
            ResolveStyleValue(getAttribute(element, "fill-opacity"), inheritedStyle.fillOpacity);
        if (!fillOpacity.empty()) {
          fillNode->alpha = strtof(fillOpacity.c_str(), nullptr);
        }
        fillNode->fillRule = effectiveFillRule;
        contents.push_back(fillNode);
      }
    } else {
      auto fillNode = _document->makeNode<Fill>();
      fillNode->id = fillId;

      // Determine effective fill-opacity.
      std::string fillOpacity =
          ResolveStyleValue(getAttribute(element, "fill-opacity"), inheritedStyle.fillOpacity);
      if (!fillOpacity.empty()) {
        fillNode->alpha = strtof(fillOpacity.c_str(), nullptr);
      }

      // Convert color to SolidColor for PAGX compatibility.
      // SolidColor is always inlined (no id).
      Color parsedColor = parseColorWithStyle(fill, inheritedStyle);
      auto solidColor = _document->makeNode<SolidColor>();
      solidColor->color = parsedColor;
      fillNode->color = solidColor;
      fillNode->fillRule = effectiveFillRule;

      contents.push_back(fillNode);
    }
  }

  // Determine effective stroke value (element attribute overrides inherited).
  std::string stroke = ResolveStyleValue(getAttribute(element, "stroke"), inheritedStyle.stroke);

  if (!stroke.empty() && stroke != "none") {
    // Check stroke width first. A zero-width stroke is invisible and should be skipped.
    std::string strokeWidth =
        ResolveStyleValue(getAttribute(element, "stroke-width"), inheritedStyle.strokeWidth);
    float parsedStrokeWidth = 1;
    if (!strokeWidth.empty()) {
      parsedStrokeWidth = parseLength(strokeWidth, _viewBoxWidth);
    }
    if (!std::isfinite(parsedStrokeWidth) || parsedStrokeWidth <= 0) {
      // Skip creating an invisible zero-width stroke.
      return;
    }

    ColorSource* strokeColorSource = nullptr;
    bool isUrlStroke = stroke.compare(0, 4, "url(") == 0;
    if (isUrlStroke) {
      std::string refId = resolveUrl(stroke);
      // Use getColorSourceForRef which handles reference counting.
      if (!boundsComputed) {
        shapeBounds = getShapeBounds(element);
        boundsComputed = true;
      }
      strokeColorSource = getColorSourceForRef(refId, shapeBounds);
      if (IsEmptyGradientColorSource(strokeColorSource)) {
        return;
      }
    }

    auto strokeNode = _document->makeNode<Stroke>();
    strokeNode->id = strokeId;

    // Determine effective stroke-opacity. Applies to both url() and solid color strokes.
    std::string strokeOpacity =
        ResolveStyleValue(getAttribute(element, "stroke-opacity"), inheritedStyle.strokeOpacity);
    if (!strokeOpacity.empty()) {
      strokeNode->alpha = strtof(strokeOpacity.c_str(), nullptr);
    }

    if (isUrlStroke) {
      strokeNode->color = strokeColorSource;
    } else {
      // Convert color to SolidColor for PAGX compatibility.
      // SolidColor is always inlined (no id).
      Color parsedColor = parseColorWithStyle(stroke, inheritedStyle);
      auto solidColor = _document->makeNode<SolidColor>();
      solidColor->color = parsedColor;
      strokeNode->color = solidColor;
    }

    strokeNode->width = parsedStrokeWidth;

    std::string strokeLinecap =
        ResolveStyleValue(getAttribute(element, "stroke-linecap"), inheritedStyle.strokeLinecap);
    if (!strokeLinecap.empty()) {
      std::string normalizedCap = ToLowerAscii(strokeLinecap);
      if (IsValidLineCapString(normalizedCap)) {
        strokeNode->cap = LineCapFromString(normalizedCap);
      }
    }

    std::string strokeLinejoin =
        ResolveStyleValue(getAttribute(element, "stroke-linejoin"), inheritedStyle.strokeLinejoin);
    if (!strokeLinejoin.empty()) {
      std::string normalizedJoin = ToLowerAscii(strokeLinejoin);
      if (IsValidLineJoinString(normalizedJoin)) {
        strokeNode->join = LineJoinFromString(normalizedJoin);
      }
    }

    std::string strokeMiterlimit = ResolveStyleValue(getAttribute(element, "stroke-miterlimit"),
                                                     inheritedStyle.strokeMiterlimit);
    if (!strokeMiterlimit.empty()) {
      float miterLimit = 0.0f;
      if (ParseInternalFloat(TrimWhitespace(strokeMiterlimit), &miterLimit) && miterLimit > 0.0f) {
        strokeNode->miterLimit = miterLimit;
      }
    }

    std::string dashArray = ResolveStyleValue(getAttribute(element, "stroke-dasharray"),
                                              inheritedStyle.strokeDasharray);
    if (!dashArray.empty() && dashArray != "none") {
      // Parse dash array values, which may contain units (e.g., "2px,2px" or "2,2").
      // Use parseLength to handle both numeric values and values with units.
      std::string token;
      for (size_t i = 0; i <= dashArray.size(); i++) {
        char c = (i < dashArray.size()) ? dashArray[i] : ',';
        if (c == ',' || c == ' ' || c == '\t' || c == '\n' || c == '\r') {
          if (!token.empty()) {
            strokeNode->dashes.push_back(parseLength(token, _viewBoxWidth));
            token.clear();
          }
        } else {
          token += c;
        }
      }
    }

    std::string dashOffset = ResolveStyleValue(getAttribute(element, "stroke-dashoffset"),
                                               inheritedStyle.strokeDashoffset);
    if (!dashOffset.empty()) {
      strokeNode->dashOffset = parseLength(dashOffset, _viewBoxWidth);
    }

    // SVG `pathLength` lets the author normalise the path to a chosen total length, so
    // `stroke-dasharray` / `stroke-dashoffset` values are expressed in that normalised space
    // (e.g. HTMLExporter emits `pathLength="1"` with fractional dashes to encode a trim path).
    // Scale the dash values back into user units by the real-to-author length ratio; without
    // this the fractional dashes are treated as absolute pixels and collapse into a solid line.
    std::string pathLengthStr = getAttribute(element, "pathLength");
    if (!strokeNode->dashes.empty() && !pathLengthStr.empty()) {
      float authorLength = strtof(pathLengthStr.c_str(), nullptr);
      if (authorLength > 0.0f) {
        float realLength = computePathTotalLength(element);
        if (realLength > 0.0f) {
          float scale = realLength / authorLength;
          for (auto& dash : strokeNode->dashes) {
            dash *= scale;
          }
          strokeNode->dashOffset *= scale;
        }
      }
    }

    // SVG <circle>/<ellipse> path starts at 3 o'clock (cx+r, cy) and proceeds
    // clockwise. PAGX <Ellipse> path starts at 12 o'clock, also clockwise. The
    // 90-degree phase difference would offset every dash by perimeter/4 if left
    // untouched, breaking donut charts that rely on stroke-dasharray. We shift
    // the dash phase by perimeter/4 so the first dash anchors at 3 o'clock,
    // matching SVG. Pixel tests on the renderer show that tgfx's dashOffset
    // shifts the phase along the reverse path direction, so a negative value
    // is required to advance the start point clockwise.
    //
    // Skip this correction when stroke-dashoffset is animated: the animation's
    // keyframe values come from the SVG author's coordinate space (un-corrected),
    // and applying the phase shift only to the static base value would cause a
    // visual jump when the animation starts.
    bool dashOffsetAnimated = false;
    auto smilIt = _smilAnimations.find(element.get());
    if (smilIt != _smilAnimations.end()) {
      for (const auto& animEl : smilIt->second.animates) {
        if (getAttribute(animEl, "attributeName") == "stroke-dashoffset") {
          dashOffsetAnimated = true;
          break;
        }
      }
    }
    if (!dashOffsetAnimated && !strokeNode->dashes.empty() &&
        (element->name == "circle" || element->name == "ellipse")) {
      float rx = 0.0f;
      float ry = 0.0f;
      if (element->name == "circle") {
        rx = ry = parseLength(getAttribute(element, "r"), _viewBoxWidth);
      } else {
        rx = parseLength(getAttribute(element, "rx"), _viewBoxWidth);
        ry = parseLength(getAttribute(element, "ry"), _viewBoxHeight);
      }
      const float sum = rx + ry;
      if (sum > 0.0f) {
        // Ramanujan's first approximation; exact when rx == ry.
        const float h = (rx - ry) * (rx - ry) / (sum * sum);
        const float perimeter = static_cast<float>(M_PI) * sum *
                                (1.0f + 3.0f * h / (10.0f + std::sqrt(4.0f - 3.0f * h)));
        strokeNode->dashOffset -= perimeter / 4.0f;
      }
    }

    contents.push_back(strokeNode);
  }
}
// Text box estimation for objectBoundingBox paints: no font metrics are available at import time,
// so a glyph contributes about one em when it is full-width (CJK) and 0.6 em otherwise. Only the
// gradient reference geometry depends on this — the text layout itself still uses the real font.
constexpr float kFullWidthAdvanceEm = 1.0f;
constexpr float kProportionalAdvanceEm = 0.6f;

// Decodes one UTF-8 sequence and returns its advance in em. Counting code points instead of bytes
// keeps a CJK string from being sized three times too wide.
static float Utf8AdvanceEm(const std::string& text, size_t* index) {
  const auto lead = static_cast<unsigned char>(text[*index]);
  uint32_t code = lead;
  size_t length = 1;
  if ((lead & 0xE0) == 0xC0) {
    length = 2;
    code = lead & 0x1Fu;
  } else if ((lead & 0xF0) == 0xE0) {
    length = 3;
    code = lead & 0x0Fu;
  } else if ((lead & 0xF8) == 0xF0) {
    length = 4;
    code = lead & 0x07u;
  }
  if (*index + length > text.size()) {
    length = 1;
  }
  for (size_t i = 1; i < length; ++i) {
    code = (code << 6) | (static_cast<unsigned char>(text[(*index) + i]) & 0x3Fu);
  }
  *index += length;
  // CJK Unified Ideographs, Hiragana / Katakana, Hangul and full-width forms start at U+2E80.
  return code >= 0x2E80u ? kFullWidthAdvanceEm : kProportionalAdvanceEm;
}

static float CollectTextAdvanceEm(const std::shared_ptr<DOMNode>& node) {
  if (node == nullptr) {
    return 0.0f;
  }
  float advance = 0.0f;
  auto child = node->getFirstChild();
  while (child) {
    if (child->type == DOMNodeType::Text) {
      const auto& text = child->name;
      for (size_t index = 0; index < text.size();) {
        advance += Utf8AdvanceEm(text, &index);
      }
    } else if (IsSvgElement(child)) {
      advance += CollectTextAdvanceEm(child);
    }
    child = child->getNextSibling();
  }
  return advance;
}

Rect SVGParserContext::getShapeBounds(const std::shared_ptr<DOMNode>& element) {
  const auto& tag = element->name;

  if (tag == "rect") {
    float x = parseLength(getAttribute(element, "x"), _viewBoxWidth);
    float y = parseLength(getAttribute(element, "y"), _viewBoxHeight);
    float width = parseLength(getAttribute(element, "width"), _viewBoxWidth);
    float height = parseLength(getAttribute(element, "height"), _viewBoxHeight);
    return Rect::MakeXYWH(x, y, width, height);
  }

  if (tag == "circle") {
    float cx = parseLength(getAttribute(element, "cx"), _viewBoxWidth);
    float cy = parseLength(getAttribute(element, "cy"), _viewBoxHeight);
    float r = parseLength(getAttribute(element, "r"), _viewBoxWidth);
    return Rect::MakeXYWH(cx - r, cy - r, r * 2, r * 2);
  }

  if (tag == "ellipse") {
    float cx = parseLength(getAttribute(element, "cx"), _viewBoxWidth);
    float cy = parseLength(getAttribute(element, "cy"), _viewBoxHeight);
    float rx = parseLength(getAttribute(element, "rx"), _viewBoxWidth);
    float ry = parseLength(getAttribute(element, "ry"), _viewBoxHeight);
    return Rect::MakeXYWH(cx - rx, cy - ry, rx * 2, ry * 2);
  }

  if (tag == "line") {
    float x1 = parseLength(getAttribute(element, "x1"), _viewBoxWidth);
    float y1 = parseLength(getAttribute(element, "y1"), _viewBoxHeight);
    float x2 = parseLength(getAttribute(element, "x2"), _viewBoxWidth);
    float y2 = parseLength(getAttribute(element, "y2"), _viewBoxHeight);
    float minX = std::min(x1, x2);
    float minY = std::min(y1, y2);
    float maxX = std::max(x1, x2);
    float maxY = std::max(y1, y2);
    return Rect::MakeXYWH(minX, minY, maxX - minX, maxY - minY);
  }

  if (tag == "path") {
    std::string d = getAttribute(element, "d");
    if (!d.empty()) {
      auto pathData = PathDataFromSVGString(d);
      return pathData.getBounds();
    }
  }

  // For polyline and polygon, parse points and compute bounds.
  if (tag == "polyline" || tag == "polygon") {
    std::string pointsStr = getAttribute(element, "points");
    if (!pointsStr.empty()) {
      auto pathData = parsePoints(pointsStr, tag == "polygon");
      return pathData.getBounds();
    }
  }

  // For use element, get bounds of the referenced element and apply x/y offset.
  if (tag == "use") {
    std::string refId = resolveUrl(getHrefAttribute(element));
    if (refId.empty() || _useStack.count(refId) > 0) {
      return Rect::MakeXYWH(0, 0, 0, 0);
    }
    auto it = _elementsById.find(refId);
    if (it != _elementsById.end() && IsSvgElement(it->second)) {
      _useStack.insert(refId);
      Rect refBounds = getShapeBounds(it->second);
      _useStack.erase(refId);
      float x = parseLength(getAttribute(element, "x"), _viewBoxWidth);
      float y = parseLength(getAttribute(element, "y"), _viewBoxHeight);
      return Rect::MakeXYWH(refBounds.x + x, refBounds.y + y, refBounds.width, refBounds.height);
    }
  }

  // Text has no geometry branch of its own: without an estimate the box stays empty and an
  // objectBoundingBox gradient or pattern collapses onto a single point.
  if (tag == "text") {
    float x = parseLength(getAttribute(element, "x"), _viewBoxWidth);
    const float y = parseLength(getAttribute(element, "y"), _viewBoxHeight);
    std::string fontSizeStr = getAttribute(element, "font-size");
    const float fontSize =
        fontSizeStr.empty() ? DEFAULT_FONT_SIZE : parseLength(fontSizeStr, _viewBoxHeight);
    const float width = CollectTextAdvanceEm(element) * fontSize;
    // The anchor decides which side of `x` the glyphs run to; without this a centred or end-anchored
    // run would shift an objectBoundingBox paint by up to a full width.
    const auto anchor = getAttribute(element, "text-anchor");
    if (anchor == "middle") {
      x -= width * 0.5f;
    } else if (anchor == "end") {
      x -= width;
    }
    // The baseline sits at `y`: the box reaches one line above it and a descender below.
    return Rect::MakeXYWH(x, y - fontSize, width, fontSize * 1.2f);
  }

  return Rect::MakeXYWH(0, 0, 0, 0);
}
float SVGParserContext::computePathTotalLength(const std::shared_ptr<DOMNode>& element) {
  const auto& tag = element->name;
  tgfx::Path path = {};

  if (tag == "path") {
    std::string d = getAttribute(element, "d");
    if (!d.empty()) {
      path = ToTGFX(PathDataFromSVGString(d));
    }
  } else if (tag == "polyline" || tag == "polygon") {
    std::string pointsStr = getAttribute(element, "points");
    if (!pointsStr.empty()) {
      path = ToTGFX(parsePoints(pointsStr, tag == "polygon"));
    }
  } else if (tag == "line") {
    float x1 = parseLength(getAttribute(element, "x1"), _viewBoxWidth);
    float y1 = parseLength(getAttribute(element, "y1"), _viewBoxHeight);
    float x2 = parseLength(getAttribute(element, "x2"), _viewBoxWidth);
    float y2 = parseLength(getAttribute(element, "y2"), _viewBoxHeight);
    path.moveTo(x1, y1);
    path.lineTo(x2, y2);
  } else if (tag == "circle") {
    float cx = parseLength(getAttribute(element, "cx"), _viewBoxWidth);
    float cy = parseLength(getAttribute(element, "cy"), _viewBoxHeight);
    float r = parseLength(getAttribute(element, "r"), _viewBoxWidth);
    path.addOval(tgfx::Rect::MakeXYWH(cx - r, cy - r, r * 2, r * 2));
  } else if (tag == "ellipse") {
    float cx = parseLength(getAttribute(element, "cx"), _viewBoxWidth);
    float cy = parseLength(getAttribute(element, "cy"), _viewBoxHeight);
    float rx = parseLength(getAttribute(element, "rx"), _viewBoxWidth);
    float ry = parseLength(getAttribute(element, "ry"), _viewBoxHeight);
    path.addOval(tgfx::Rect::MakeXYWH(cx - rx, cy - ry, rx * 2, ry * 2));
  } else if (tag == "rect") {
    float x = parseLength(getAttribute(element, "x"), _viewBoxWidth);
    float y = parseLength(getAttribute(element, "y"), _viewBoxHeight);
    float width = parseLength(getAttribute(element, "width"), _viewBoxWidth);
    float height = parseLength(getAttribute(element, "height"), _viewBoxHeight);
    float rx = parseLength(getAttribute(element, "rx"), _viewBoxWidth);
    float ry = parseLength(getAttribute(element, "ry"), _viewBoxHeight);
    if (rx == 0) {
      rx = ry;
    }
    if (ry == 0) {
      ry = rx;
    }
    path.addRoundRect(tgfx::Rect::MakeXYWH(x, y, width, height), rx, ry);
  }

  if (path.isEmpty()) {
    return 0.0f;
  }
  auto measure = tgfx::PathMeasure::MakeFrom(path);
  if (measure == nullptr) {
    return 0.0f;
  }
  float total = 0.0f;
  do {
    total += measure->getLength();
  } while (measure->nextContour());
  return total;
}
InheritedStyle SVGParserContext::computeInheritedStyle(const std::shared_ptr<DOMNode>& element,
                                                       const InheritedStyle& parentStyle) {
  InheritedStyle style = parentStyle;
  if (element == nullptr) {
    return style;
  }

  static const std::pair<const char*, std::string InheritedStyle::*> StyleProperties[] = {
      {"fill", &InheritedStyle::fill},
      {"stroke", &InheritedStyle::stroke},
      {"fill-opacity", &InheritedStyle::fillOpacity},
      {"stroke-opacity", &InheritedStyle::strokeOpacity},
      {"fill-rule", &InheritedStyle::fillRule},
      {"stroke-dasharray", &InheritedStyle::strokeDasharray},
      {"stroke-dashoffset", &InheritedStyle::strokeDashoffset},
      {"stroke-width", &InheritedStyle::strokeWidth},
      {"stroke-linecap", &InheritedStyle::strokeLinecap},
      {"stroke-linejoin", &InheritedStyle::strokeLinejoin},
      {"stroke-miterlimit", &InheritedStyle::strokeMiterlimit},
      {"color", &InheritedStyle::color},
      {"stop-color", &InheritedStyle::stopColor},
      {"stop-opacity", &InheritedStyle::stopOpacity},
      {"font-family", &InheritedStyle::fontFamily},
      {"font-size", &InheritedStyle::fontSize},
      {"font-weight", &InheritedStyle::fontWeight},
      {"font-style", &InheritedStyle::fontStyle},
      {"letter-spacing", &InheritedStyle::letterSpacing},
      {"text-anchor", &InheritedStyle::textAnchor},
      {"text-decoration", &InheritedStyle::textDecoration},
      {"text-transform", &InheritedStyle::textTransform},
  };

  for (const auto& [propName, memberPtr] : StyleProperties) {
    auto value = getAttribute(element, propName);
    if (!value.empty() && !IsInheritValue(value)) {
      style.*memberPtr = value;
    }
  }

  return style;
}

InheritedStyle SVGParserContext::computeInheritedStyleFromRoot(
    const std::shared_ptr<DOMNode>& element) {
  if (!IsSvgElement(element)) {
    return {};
  }
  std::vector<const DOMNode*> chain = {};
  std::unordered_set<const DOMNode*> visited = {};
  for (const DOMNode* node = element.get();
       node != nullptr && chain.size() < MAX_SVG_RECURSION_DEPTH; node = node->parent) {
    if (!visited.insert(node).second) {
      break;
    }
    chain.push_back(node);
  }
  InheritedStyle style = {};
  for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
    style = computeInheritedStyle(BorrowDomNode(*it), style);
  }
  return style;
}

static void RestoreMaskLayerVisibility(Layer* layer) {
  if (layer == nullptr) {
    return;
  }
  if (layer->mask != nullptr) {
    layer->mask->visible = true;
    RestoreMaskLayerVisibility(layer->mask);
  }
  for (auto* child : layer->children) {
    RestoreMaskLayerVisibility(child);
  }
}

// Parse CSS Color Level 4 color() function: color(display-p3 r g b) or color(display-p3 r g b / a).
// Returns a Color with alpha=-1 on parse failure.
static Color ParseCSSColorFunction(const std::string& value) {
  auto start = value.find('(');
  auto end = value.find(')');
  if (start == std::string::npos || end == std::string::npos) {
    return {0, 0, 0, -1};
  }
  auto inner = value.substr(start + 1, end - start - 1);
  // Trim leading whitespace.
  inner.erase(0, inner.find_first_not_of(" \t"));

  // Detect color space identifier.
  ColorSpace colorSpace = ColorSpace::SRGB;
  if (inner.compare(0, 10, "display-p3") == 0) {
    colorSpace = ColorSpace::DisplayP3;
    inner = inner.substr(10);
  } else if (inner.compare(0, 7, "a98-rgb") == 0) {
    inner = inner.substr(7);
  } else if (inner.compare(0, 7, "rec2020") == 0) {
    inner = inner.substr(7);
  } else if (inner.compare(0, 4, "srgb") == 0) {
    inner = inner.substr(4);
  }

  // Trim whitespace after color space name.
  inner.erase(0, inner.find_first_not_of(" \t"));
  auto lastNonSpace = inner.find_last_not_of(" \t");
  if (lastNonSpace != std::string::npos) {
    inner.erase(lastNonSpace + 1);
  } else {
    inner.clear();
  }

  // Parse space-separated values and optional "/ alpha".
  std::vector<float> components;
  float alpha = 1.0f;
  const char* ptr = inner.c_str();
  const char* endPtr = ptr + inner.size();
  bool foundSlash = false;
  while (ptr < endPtr) {
    while (ptr < endPtr && std::isspace(*ptr)) {
      ++ptr;
    }
    if (ptr >= endPtr) {
      break;
    }
    if (*ptr == '/') {
      foundSlash = true;
      ++ptr;
      continue;
    }
    char* numEnd = nullptr;
    float val = strtof(ptr, &numEnd);
    if (numEnd == ptr) {
      break;
    }
    if (foundSlash) {
      alpha = val;
    } else {
      components.push_back(val);
    }
    ptr = numEnd;
  }
  if (components.size() >= 3) {
    return {components[0], components[1], components[2], alpha, colorSpace};
  }
  return {0, 0, 0, -1};
}
static bool LookupSystemColor(const std::string& name, uint32_t* rgb) {
  // clang-format off
  static const std::unordered_map<std::string, uint32_t> systemColors = {
      {"activeborder", 0xB4B4B4},       {"activecaption", 0x99B4D1},
      {"activecaptiontext", 0x101010},  {"appworkspace", 0xABABAB},
      {"background", 0x3A6EA5},         {"buttonface", 0xF0F0F0},
      {"buttonhighlight", 0xFFFFFF},    {"buttonshadow", 0xA0A0A0},
      {"buttontext", 0x101010},         {"captiontext", 0x101010},
      {"graytext", 0x6D6D6D},           {"highlight", 0x3399FF},
      {"highlighttext", 0xFFFFFF},      {"inactiveborder", 0xD0D0D0},
      {"inactivecaption", 0xBFCDDB},    {"inactivecaptiontext", 0x6A6A6A},
      {"infobackground", 0xFFFFE1},     {"infotext", 0x1A1A1A},
      {"menu", 0xF0F0F0},               {"menutext", 0x181818},
      {"scrollbar", 0xC8C8C8},          {"threeddarkshadow", 0x404040},
      {"threedface", 0xF0F0F0},         {"threedhighlight", 0xFFFFFF},
      {"threedlightshadow", 0xC0C0C0},  {"threedshadow", 0x808080},
      {"window", 0xFFFFFF},             {"windowframe", 0x666666},
      {"windowtext", 0x121212},         {"canvas", 0xFFFFFF},
      {"canvastext", 0x121212},         {"linktext", 0x0000EE},
      {"visitedtext", 0x551A8B},        {"activetext", 0xEE0000},
      {"field", 0xFFFFFF},              {"fieldtext", 0x121212},
      {"mark", 0xFFFF00},               {"marktext", 0x101010},
      {"buttonborder", 0x808080},       {"selecteditem", 0x3399FF},
      {"selecteditemtext", 0xFFFFFF},   {"accentcolor", 0x3399FF},
      {"accentcolortext", 0xFFFFFF},
  };
  // clang-format on
  auto it = systemColors.find(name);
  if (it == systemColors.end()) {
    return false;
  }
  *rgb = it->second;
  return true;
}

Color SVGParserContext::parseColor(const std::string& value) {
  if (value.empty() || value == "none") {
    return {0, 0, 0, 0, ColorSpace::SRGB};
  }
  std::string loweredValue = ToLowerAscii(TrimWhitespace(value));
  if (loweredValue == "currentcolor") {
    return {0, 0, 0, 1, ColorSpace::SRGB};
  }

  if (value[0] == '#') {
    uint32_t hex = 0;
    Color color = {};
    color.colorSpace = ColorSpace::SRGB;
    if (value.length() == 4) {
      // #RGB -> #RRGGBB
      char r = value[1];
      char g = value[2];
      char b = value[3];
      char expanded[7] = {r, r, g, g, b, b, '\0'};
      hex = strtoul(expanded, nullptr, 16);
      color.red = static_cast<float>((hex >> 16) & 0xFF) / 255.0f;
      color.green = static_cast<float>((hex >> 8) & 0xFF) / 255.0f;
      color.blue = static_cast<float>(hex & 0xFF) / 255.0f;
      color.alpha = 1.0f;
      return color;
    } else if (value.length() == 7) {
      hex = strtoul(value.c_str() + 1, nullptr, 16);
      color.red = static_cast<float>((hex >> 16) & 0xFF) / 255.0f;
      color.green = static_cast<float>((hex >> 8) & 0xFF) / 255.0f;
      color.blue = static_cast<float>(hex & 0xFF) / 255.0f;
      color.alpha = 1.0f;
      return color;
    } else if (value.length() == 9) {
      hex = strtoul(value.c_str() + 1, nullptr, 16);
      color.red = static_cast<float>((hex >> 24) & 0xFF) / 255.0f;
      color.green = static_cast<float>((hex >> 16) & 0xFF) / 255.0f;
      color.blue = static_cast<float>((hex >> 8) & 0xFF) / 255.0f;
      color.alpha = static_cast<float>(hex & 0xFF) / 255.0f;
      return color;
    }
  }

  if (value.compare(0, 3, "rgb") == 0) {
    size_t start = value.find('(');
    size_t end = value.find(')');
    if (start != std::string::npos && end != std::string::npos) {
      std::string inner = value.substr(start + 1, end - start - 1);
      bool percent = inner.find('%') != std::string::npos;
      if (percent) {
        for (char& character : inner) {
          if (character == '%') {
            character = ' ';
          }
        }
      }
      auto components = ParseFloatList(inner);
      float r = 0, g = 0, b = 0, a = 1.0f;
      if (components.size() >= 3) {
        r = components[0];
        g = components[1];
        b = components[2];
        if (components.size() >= 4) {
          a = components[3];
        }
      }
      if (percent) {
        return {r / 100.0f, g / 100.0f, b / 100.0f, a, ColorSpace::SRGB};
      }
      return {r / 255.0f, g / 255.0f, b / 255.0f, a, ColorSpace::SRGB};
    }
  }

  // CSS Color 3/4 hsl()/hsla(). SVG presentation attributes (`fill="hsl(120,100%,50%)"`,
  // `stroke="hsla(...)"`) preserve the authored function call verbatim, so the importer must
  // resolve the same colour space the browser does. Falls through to the named-color table on
  // a parse miss to preserve the historical behaviour for malformed input.
  if (value.size() >= 3 && (value[0] == 'h' || value[0] == 'H') &&
      (value[1] == 's' || value[1] == 'S') && (value[2] == 'l' || value[2] == 'L')) {
    Color hsl = {};
    if (ParseCSSHSLColor(value, hsl)) {
      return hsl;
    }
  }

  // CSS Color Level 4: color(display-p3 r g b) or color(display-p3 r g b / a)
  if (value.compare(0, 6, "color(") == 0) {
    auto color = ParseCSSColorFunction(value);
    if (color.alpha >= 0) {
      return color;
    }
  }

  // SVG/CSS named colors (CSS Color 3 + CSS Color 4 rebeccapurple).
  // clang-format off
  static const std::unordered_map<std::string, uint32_t> namedColors = {
      {"aliceblue", 0xF0F8FF},
      {"antiquewhite", 0xFAEBD7},
      {"aqua", 0x00FFFF},
      {"aquamarine", 0x7FFFD4},
      {"azure", 0xF0FFFF},
      {"beige", 0xF5F5DC},
      {"bisque", 0xFFE4C4},
      {"black", 0x000000},
      {"blanchedalmond", 0xFFEBCD},
      {"blue", 0x0000FF},
      {"blueviolet", 0x8A2BE2},
      {"brown", 0xA52A2A},
      {"burlywood", 0xDEB887},
      {"cadetblue", 0x5F9EA0},
      {"chartreuse", 0x7FFF00},
      {"chocolate", 0xD2691E},
      {"coral", 0xFF7F50},
      {"cornflowerblue", 0x6495ED},
      {"cornsilk", 0xFFF8DC},
      {"crimson", 0xDC143C},
      {"cyan", 0x00FFFF},
      {"darkblue", 0x00008B},
      {"darkcyan", 0x008B8B},
      {"darkgoldenrod", 0xB8860B},
      {"darkgray", 0xA9A9A9},
      {"darkgreen", 0x006400},
      {"darkgrey", 0xA9A9A9},
      {"darkkhaki", 0xBDB76B},
      {"darkmagenta", 0x8B008B},
      {"darkolivegreen", 0x556B2F},
      {"darkorange", 0xFF8C00},
      {"darkorchid", 0x9932CC},
      {"darkred", 0x8B0000},
      {"darksalmon", 0xE9967A},
      {"darkseagreen", 0x8FBC8F},
      {"darkslateblue", 0x483D8B},
      {"darkslategray", 0x2F4F4F},
      {"darkslategrey", 0x2F4F4F},
      {"darkturquoise", 0x00CED1},
      {"darkviolet", 0x9400D3},
      {"deeppink", 0xFF1493},
      {"deepskyblue", 0x00BFFF},
      {"dimgray", 0x696969},
      {"dimgrey", 0x696969},
      {"dodgerblue", 0x1E90FF},
      {"firebrick", 0xB22222},
      {"floralwhite", 0xFFFAF0},
      {"forestgreen", 0x228B22},
      {"fuchsia", 0xFF00FF},
      {"gainsboro", 0xDCDCDC},
      {"ghostwhite", 0xF8F8FF},
      {"gold", 0xFFD700},
      {"goldenrod", 0xDAA520},
      {"gray", 0x808080},
      {"green", 0x008000},
      {"greenyellow", 0xADFF2F},
      {"grey", 0x808080},
      {"honeydew", 0xF0FFF0},
      {"hotpink", 0xFF69B4},
      {"indianred", 0xCD5C5C},
      {"indigo", 0x4B0082},
      {"ivory", 0xFFFFF0},
      {"khaki", 0xF0E68C},
      {"lavender", 0xE6E6FA},
      {"lavenderblush", 0xFFF0F5},
      {"lawngreen", 0x7CFC00},
      {"lemonchiffon", 0xFFFACD},
      {"lightblue", 0xADD8E6},
      {"lightcoral", 0xF08080},
      {"lightcyan", 0xE0FFFF},
      {"lightgoldenrodyellow", 0xFAFAD2},
      {"lightgray", 0xD3D3D3},
      {"lightgreen", 0x90EE90},
      {"lightgrey", 0xD3D3D3},
      {"lightpink", 0xFFB6C1},
      {"lightsalmon", 0xFFA07A},
      {"lightseagreen", 0x20B2AA},
      {"lightskyblue", 0x87CEFA},
      {"lightslategray", 0x778899},
      {"lightslategrey", 0x778899},
      {"lightsteelblue", 0xB0C4DE},
      {"lightyellow", 0xFFFFE0},
      {"lime", 0x00FF00},
      {"limegreen", 0x32CD32},
      {"linen", 0xFAF0E6},
      {"magenta", 0xFF00FF},
      {"maroon", 0x800000},
      {"mediumaquamarine", 0x66CDAA},
      {"mediumblue", 0x0000CD},
      {"mediumorchid", 0xBA55D3},
      {"mediumpurple", 0x9370DB},
      {"mediumseagreen", 0x3CB371},
      {"mediumslateblue", 0x7B68EE},
      {"mediumspringgreen", 0x00FA9A},
      {"mediumturquoise", 0x48D1CC},
      {"mediumvioletred", 0xC71585},
      {"midnightblue", 0x191970},
      {"mintcream", 0xF5FFFA},
      {"mistyrose", 0xFFE4E1},
      {"moccasin", 0xFFE4B5},
      {"navajowhite", 0xFFDEAD},
      {"navy", 0x000080},
      {"oldlace", 0xFDF5E6},
      {"olive", 0x808000},
      {"olivedrab", 0x6B8E23},
      {"orange", 0xFFA500},
      {"orangered", 0xFF4500},
      {"orchid", 0xDA70D6},
      {"palegoldenrod", 0xEEE8AA},
      {"palegreen", 0x98FB98},
      {"paleturquoise", 0xAFEEEE},
      {"palevioletred", 0xDB7093},
      {"papayawhip", 0xFFEFD5},
      {"peachpuff", 0xFFDAB9},
      {"peru", 0xCD853F},
      {"pink", 0xFFC0CB},
      {"plum", 0xDDA0DD},
      {"powderblue", 0xB0E0E6},
      {"purple", 0x800080},
      {"red", 0xFF0000},
      {"rosybrown", 0xBC8F8F},
      {"royalblue", 0x4169E1},
      {"saddlebrown", 0x8B4513},
      {"salmon", 0xFA8072},
      {"sandybrown", 0xF4A460},
      {"seagreen", 0x2E8B57},
      {"seashell", 0xFFF5EE},
      {"sienna", 0xA0522D},
      {"silver", 0xC0C0C0},
      {"skyblue", 0x87CEEB},
      {"slateblue", 0x6A5ACD},
      {"slategray", 0x708090},
      {"slategrey", 0x708090},
      {"snow", 0xFFFAFA},
      {"springgreen", 0x00FF7F},
      {"steelblue", 0x4682B4},
      {"tan", 0xD2B48C},
      {"teal", 0x008080},
      {"thistle", 0xD8BFD8},
      {"tomato", 0xFF6347},
      {"transparent", 0x000000},
      {"turquoise", 0x40E0D0},
      {"violet", 0xEE82EE},
      {"wheat", 0xF5DEB3},
      {"white", 0xFFFFFF},
      {"whitesmoke", 0xF5F5F5},
      {"yellow", 0xFFFF00},
      {"yellowgreen", 0x9ACD32},
      // CSS Color 4 addition
      {"rebeccapurple", 0x663399},
  };
  // clang-format on

  uint32_t systemHex = 0;
  if (LookupSystemColor(loweredValue, &systemHex)) {
    Color color = {};
    color.red = static_cast<float>((systemHex >> 16) & 0xFF) / 255.0f;
    color.green = static_cast<float>((systemHex >> 8) & 0xFF) / 255.0f;
    color.blue = static_cast<float>(systemHex & 0xFF) / 255.0f;
    color.alpha = 1.0f;
    color.colorSpace = ColorSpace::SRGB;
    return color;
  }

  auto it = namedColors.find(loweredValue);
  if (it != namedColors.end()) {
    uint32_t hex = it->second;
    Color color = {};
    color.red = static_cast<float>((hex >> 16) & 0xFF) / 255.0f;
    color.green = static_cast<float>((hex >> 8) & 0xFF) / 255.0f;
    color.blue = static_cast<float>(hex & 0xFF) / 255.0f;
    color.alpha = (loweredValue == "transparent") ? 0.0f : 1.0f;
    color.colorSpace = ColorSpace::SRGB;
    return color;
  }

  return {0, 0, 0, 1, ColorSpace::SRGB};
}

Color SVGParserContext::parseColorWithStyle(const std::string& value,
                                            const InheritedStyle& inheritedStyle) {
  std::string resolved = TrimWhitespace(value);
  if (ToLowerAscii(resolved) == "currentcolor") {
    resolved = TrimWhitespace(inheritedStyle.color);
    if (resolved.empty() || IsInheritValue(resolved) || ToLowerAscii(resolved) == "currentcolor") {
      resolved = "#000000";
    }
  }
  return parseColor(resolved);
}
float SVGParserContext::parseLength(const std::string& value, float containerSize) {
  if (value.empty()) {
    return 0;
  }

  char* endPtr = nullptr;
  float num = strtof(value.c_str(), &endPtr);
  if (endPtr == value.c_str()) {
    return 0;
  }

  if (*endPtr == '\0') {
    return num;
  }
  if (strcmp(endPtr, "%") == 0) {
    return num / 100.0f * containerSize;
  }
  if (strcmp(endPtr, "px") == 0) {
    return num;
  }
  if (strcmp(endPtr, "pt") == 0) {
    return num * 1.333333f;
  }
  if (strcmp(endPtr, "em") == 0 || strcmp(endPtr, "rem") == 0) {
    return num * DEFAULT_FONT_SIZE;
  }
  if (strcmp(endPtr, "in") == 0) {
    return num * 96.0f;
  }
  if (strcmp(endPtr, "cm") == 0) {
    return num * 37.795275591f;
  }
  if (strcmp(endPtr, "mm") == 0) {
    return num * 3.7795275591f;
  }

  return num;
}
void SVGParserContext::parseGradientStops(const std::shared_ptr<DOMNode>& element,
                                          std::vector<ColorStop*>& colorStops) {
  if (!IsSvgElement(element)) {
    return;
  }
  InheritedStyle gradientStyle = computeInheritedStyleFromRoot(element);
  auto child = element->getFirstChild();
  while (child) {
    if (IsSvgElement(child) && child->name == "stop") {
      InheritedStyle stopStyle = computeInheritedStyle(child, gradientStyle);
      auto stop = _document->makeNode<ColorStop>();
      stop->offset = parseLength(getAttribute(child, "offset", "0"), 1.0f);
      if (!std::isfinite(stop->offset)) {
        stop->offset = 0.0f;
      }
      std::string stopColor =
          ResolveStyleValue(getAttribute(child, "stop-color"), stopStyle.stopColor);
      if (stopColor.empty()) {
        stopColor = "#000000";
      }
      stop->color = parseColorWithStyle(stopColor, stopStyle);
      std::string stopOpacity =
          ResolveStyleValue(getAttribute(child, "stop-opacity"), stopStyle.stopOpacity);
      float opacity = 1.0f;
      if (!stopOpacity.empty()) {
        float parsedOpacity = parseLength(stopOpacity, 1.0f);
        if (std::isfinite(parsedOpacity)) {
          opacity = std::clamp(parsedOpacity, 0.0f, 1.0f);
        }
      }
      stop->color.alpha = opacity;
      colorStops.push_back(stop);
    }
    child = child->getNextSibling();
  }
}
float SVGParserContext::parseLengthEm(const std::string& value, float containerSize,
                                      float fontSize) {
  if (value.empty()) {
    return 0;
  }
  char* endPtr = nullptr;
  float num = strtof(value.c_str(), &endPtr);
  if (endPtr == value.c_str()) {
    return 0;
  }
  if (strcmp(endPtr, "em") == 0 || strcmp(endPtr, "rem") == 0) {
    return num * fontSize;
  }
  return parseLength(value, containerSize);
}
bool SVGParserContext::parseExplicitDimension(const std::string& value, float containerSize,
                                              float* result) {
  if (result == nullptr) {
    return false;
  }
  std::string trimmed = TrimWhitespace(value);
  if (trimmed.empty() || trimmed == "auto") {
    return false;
  }
  char* end = nullptr;
  float number = std::strtof(trimmed.c_str(), &end);
  if (end == trimmed.c_str() || !std::isfinite(number)) {
    return false;
  }
  std::string unit = end;
  if (!unit.empty() && unit != "%" && unit != "px" && unit != "pt" && unit != "em" &&
      unit != "rem" && unit != "in" && unit != "cm" && unit != "mm") {
    return false;
  }
  float parsed = parseLength(trimmed, containerSize);
  if (!std::isfinite(parsed) || parsed < 0.0f) {
    return false;
  }
  *result = parsed == 0.0f ? 0.0f : parsed;
  return true;
}
void SVGParserContext::parseNestedSvgDimensions(const std::shared_ptr<DOMNode>& element,
                                                Layer* layer) {
  if (!element || !layer) {
    return;
  }
  const std::string* width = element->findAttribute("width");
  if (width != nullptr) {
    float dimension = 0.0f;
    if (parseExplicitDimension(*width, _viewBoxWidth, &dimension)) {
      layer->width = dimension;
    }
  }
  const std::string* height = element->findAttribute("height");
  if (height != nullptr) {
    float dimension = 0.0f;
    if (parseExplicitDimension(*height, _viewBoxHeight, &dimension)) {
      layer->height = dimension;
    }
  }
}
std::vector<float> SVGParserContext::parseViewBox(const std::string& value) {
  if (value.empty()) {
    return {};
  }
  return ParseFloatList(value);
}
PathData SVGParserContext::parsePoints(const std::string& value, bool closed) {
  PathData path;
  if (value.empty()) {
    return path;
  }

  // Parse space/comma-separated float values.
  std::vector<float> points;
  points.reserve(value.size() / 4);
  const char* ptr = value.c_str();
  const char* end = ptr + value.size();
  while (ptr < end) {
    // Skip whitespace and commas.
    while (ptr < end && (std::isspace(*ptr) || *ptr == ',')) {
      ++ptr;
    }
    if (ptr >= end) {
      break;
    }
    char* numEnd = nullptr;
    float num = strtof(ptr, &numEnd);
    if (numEnd == ptr) {
      break;
    }
    points.push_back(num);
    ptr = numEnd;
  }

  if (points.size() >= 2) {
    path.moveTo(points[0], points[1]);
    for (size_t i = 2; i + 1 < points.size(); i += 2) {
      path.lineTo(points[i], points[i + 1]);
    }
    if (closed) {
      path.close();
    }
  }

  return path;
}
static std::string TrimWhitespace(const std::string& value) {
  size_t first = 0;
  while (first < value.size() && std::isspace(static_cast<unsigned char>(value[first])) != 0) {
    ++first;
  }
  size_t last = value.size();
  while (last > first && std::isspace(static_cast<unsigned char>(value[last - 1])) != 0) {
    --last;
  }
  return value.substr(first, last - first);
}

std::string SVGParserContext::resolveUrl(const std::string& url) {
  std::string value = TrimWhitespace(url);
  if (value.empty()) {
    return "";
  }
  // Handle CSS url(#id), url("#id") and url('#id') forms. Computed SVG
  // presentation attributes emitted by Chromium commonly retain the quotes;
  // including the closing quote in the lookup key makes the gradient/filter
  // reference miss and leaves the painter black.
  if (value.compare(0, 4, "url(") == 0) {
    size_t end = value.rfind(')');
    if (end != std::string::npos && end >= 4) {
      std::string inner = TrimWhitespace(value.substr(4, end - 4));
      if (inner.size() >= 2 && ((inner.front() == '"' && inner.back() == '"') ||
                                (inner.front() == '\'' && inner.back() == '\''))) {
        inner = TrimWhitespace(inner.substr(1, inner.size() - 2));
      }
      if (!inner.empty() && inner.front() == '#') {
        return inner.substr(1);
      }
    }
  }
  // Handle #id format.
  if (value[0] == '#') {
    return value.substr(1);
  }
  return value;
}
std::pair<float, float> SVGParserContext::parseFilterOffset(const std::shared_ptr<DOMNode>& node) {
  std::string dx = getAttribute(node, "dx", "0");
  std::string dy = getAttribute(node, "dy", "0");
  return {strtof(dx.c_str(), nullptr), strtof(dy.c_str(), nullptr)};
}
std::pair<float, float> SVGParserContext::parseFilterBlur(const std::shared_ptr<DOMNode>& node) {
  std::string stdDeviation = getAttribute(node, "stdDeviation", "0");
  auto values = ParseFloatList(stdDeviation);
  float blurX = values.empty() ? 0 : values[0];
  float blurY = values.size() > 1 ? values[1] : blurX;
  return {blurX, blurY};
}
Color SVGParserContext::parseFilterColorMatrix(const std::shared_ptr<DOMNode>& node) {
  Color color = {0, 0, 0, 1.0f};
  std::string colorMatrix = getAttribute(node, "values");
  if (!colorMatrix.empty()) {
    auto values = ParseFloatList(colorMatrix);
    if (values.size() >= 19) {
      color.red = values[4];
      color.green = values[9];
      color.blue = values[14];
      color.alpha = values[18];
    }
  }
  return color;
}
DropShadowFilter* SVGParserContext::createDropShadow(float offsetX, float offsetY, float blurX,
                                                     float blurY, const Color& color,
                                                     bool shadowOnly) {
  auto dropShadow = _document->makeNode<DropShadowFilter>();
  dropShadow->offsetX = offsetX;
  dropShadow->offsetY = offsetY;
  dropShadow->blurX = blurX;
  dropShadow->blurY = blurY;
  dropShadow->color = color;
  dropShadow->shadowOnly = shadowOnly;
  return dropShadow;
}

void SVGParserContext::registerFilterAnimationTarget(
    LayerFilter* filterNode, const std::shared_ptr<DOMNode>& primaryElement,
    const std::shared_ptr<DOMNode>& secondaryElement) {
  if (filterNode == nullptr) {
    return;
  }
  // Only register the filter when at least one contributing fe* primitive carries SMIL
  // animations. Filters without animations must stay unregistered: an id + nodeMap entry with
  // no AnimationObject referencing it trips the verifier's unreferenced-resource check (and
  // would needlessly bloat exported SVG with the id attribute).
  if (!hasSmilAnimation(primaryElement) && !hasSmilAnimation(secondaryElement)) {
    return;
  }
  if (filterNode->nodeType() == NodeType::TextureFilter) {
    // Texture animations are rejected by the SMIL parser, so keep the contributing primitive
    // mappings for diagnostics without assigning an otherwise-unreferenced filter id.
    registerFeAnimationTarget(primaryElement, filterNode);
    registerFeAnimationTarget(secondaryElement, filterNode);
    return;
  }
  // Assign an id and register so AnimationObject.target can resolve the filter node at runtime
  // and in tests. Without this, findNode(filterId) would return nullptr.
  if (filterNode->id.empty()) {
    filterNode->id = generateUniqueId("anim_filter");
  }
  detail::DocumentAccess::RegisterNode(*_document, filterNode, filterNode->id);
  // Record each fe* primitive → filter mapping so registerAnimatedElement can route <animate>
  // children of feGaussianBlur/feOffset to this filter node. A single DropShadowFilter is built
  // from multiple fe* primitives, so multiple DOM keys map to the same filter.
  // fe* elements are not graphics elements (convertToLayer never visits them), so we also
  // populate _animatedNodeMap here — registerAnimatedElement would otherwise never be called
  // for fe* and buildAnimation would skip their <animate> children.
  registerFeAnimationTarget(primaryElement, filterNode);
  registerFeAnimationTarget(secondaryElement, filterNode);
}

bool SVGParserContext::hasSmilAnimation(const std::shared_ptr<DOMNode>& element) const {
  return element != nullptr && _smilAnimations.find(element.get()) != _smilAnimations.end();
}

void SVGParserContext::registerFeAnimationTarget(const std::shared_ptr<DOMNode>& feElement,
                                                 LayerFilter* filterNode) {
  if (feElement == nullptr || filterNode == nullptr) {
    return;
  }
  _feToFilterMap[feElement.get()] = filterNode;
  // Only register AnimatedNodeInfo when the fe* actually has SMIL animation children;
  // otherwise buildAnimation would still pick it up and emit an empty AnimationObject.
  if (!hasSmilAnimation(feElement)) {
    return;
  }
  AnimatedNodeInfo info = {};
  info.targetFilter = filterNode;
  info.targetId = filterNode->id;
  info.domElement = feElement;
  _animatedNodeMap[feElement.get()].push_back(std::move(info));
}

// Parse a CSS style string into a property map. Later properties override earlier ones.
// Handles parenthesized values (e.g., color(display-p3 ...)) by tracking parenthesis depth.
static void ParseStyleString(const std::string& styleStr,
                             std::unordered_map<std::string, std::string>& out) {
  size_t pos = 0;
  while (pos < styleStr.size()) {
    // Consecutive separators produce empty declarations; consume them together so the next
    // property name does not keep a leading ";".
    while (pos < styleStr.size() &&
           (std::isspace(static_cast<unsigned char>(styleStr[pos])) || styleStr[pos] == ';')) {
      ++pos;
    }
    // Skip CSS comments.
    if (pos + 1 < styleStr.size() && styleStr[pos] == '/' && styleStr[pos + 1] == '*') {
      auto commentEnd = styleStr.find("*/", pos + 2);
      pos = (commentEnd == std::string::npos) ? styleStr.size() : commentEnd + 2;
      continue;
    }
    size_t colonPos = styleStr.find(':', pos);
    if (colonPos == std::string::npos) {
      break;
    }
    std::string propName = styleStr.substr(pos, colonPos - pos);
    size_t propStart = propName.find_first_not_of(" \t");
    size_t propEnd = propName.find_last_not_of(" \t");
    if (propStart != std::string::npos && propEnd != std::string::npos) {
      propName = propName.substr(propStart, propEnd - propStart + 1);
    }
    size_t searchStart = colonPos + 1;
    size_t semicolonPos = std::string::npos;
    int parenDepth = 0;
    for (size_t i = searchStart; i < styleStr.size(); i++) {
      if (styleStr[i] == '(') {
        parenDepth++;
      } else if (styleStr[i] == ')') {
        parenDepth--;
      } else if (styleStr[i] == ';' && parenDepth == 0) {
        semicolonPos = i;
        break;
      }
    }
    if (semicolonPos == std::string::npos) {
      semicolonPos = styleStr.size();
    }
    std::string propValue = styleStr.substr(colonPos + 1, semicolonPos - colonPos - 1);
    size_t valStart = propValue.find_first_not_of(" \t");
    size_t valEnd = propValue.find_last_not_of(" \t");
    if (valStart != std::string::npos && valEnd != std::string::npos) {
      propValue = propValue.substr(valStart, valEnd - valStart + 1);
    }
    if (!propName.empty() && !propValue.empty()) {
      out[propName] = propValue;
      // The `marker` shorthand sets every marker position; explicit longhands declared later in
      // source order overwrite their own key.
      if (propName == "marker") {
        out["marker-start"] = propValue;
        out["marker-mid"] = propValue;
        out["marker-end"] = propValue;
      }
    }
    pos = semicolonPos + 1;
  }
}
std::string SVGParserContext::getAttribute(const std::shared_ptr<DOMNode>& node,
                                           const std::string& name,
                                           const std::string& defaultValue) {
  // CSS priority: style attribute > presentation attribute > CSS style rules. The cached style
  // properties map merges both style rules and the style attribute, with inline style values
  // overriding rule values.
  const auto& styleProps = getStyleProperties(node);
  auto styleIt = styleProps.find(name);
  if (styleIt != styleProps.end()) {
    return styleIt->second;
  }

  // Fallback: check for direct attribute (presentation attribute).
  auto* directValue = node->findAttribute(name);
  if (directValue) {
    return *directValue;
  }

  return defaultValue;
}
const std::unordered_map<std::string, std::string>& SVGParserContext::getStyleProperties(
    const std::shared_ptr<DOMNode>& node) {
  auto cacheIt = _stylePropertiesCache.find(node.get());
  if (cacheIt != _stylePropertiesCache.end()) {
    return cacheIt->second;
  }

  auto* stylePtr = node->findAttribute("style");
  bool hasStyle = stylePtr && !stylePtr->empty();
  std::string cssDeclarations = CollectSvgStyleDeclarations(_cssStyleRules, node);
  bool hasCssDeclarations = !cssDeclarations.empty();

  if (!hasCssDeclarations && !hasStyle) {
    return _stylePropertiesCache[node.get()];
  }

  auto& result = _stylePropertiesCache[node.get()];

  if (hasCssDeclarations) {
    ParseStyleString(cssDeclarations, result);
  }

  // Inline style has the highest priority and overwrites matching CSS rule declarations.
  if (hasStyle) {
    ParseStyleString(*stylePtr, result);
  }

  return result;
}
std::string SVGParserContext::getHrefAttribute(const std::shared_ptr<DOMNode>& node) {
  auto href = getAttribute(node, "href");
  if (!href.empty()) {
    return href;
  }
  return getAttribute(node, "xlink:href");
}
Image* SVGParserContext::registerImageResource(const std::string& imageSource) {
  if (imageSource.empty()) {
    return nullptr;
  }

  // Check if this image source has already been registered.
  auto it = _imageSourceToId.find(imageSource);
  if (it != _imageSourceToId.end()) {
    return it->second;
  }

  // Generate a unique image ID that doesn't conflict with existing SVG IDs.
  std::string imageId = generateUniqueId("image");

  // Create and add the image resource to the document.
  auto imageNode = _document->makeNode<Image>();
  imageNode->id = imageId;
  imageNode->filePath = imageSource;

  // Cache the mapping.
  _imageSourceToId[imageSource] = imageNode;

  return imageNode;
}
std::string SVGParserContext::registerPathDataResource(PathData* pathData) {
  std::string pathId = generateUniqueId("path");
  pathData->id = pathId;
  return pathId;
}
// Helper function to check if two VectorElement nodes are the same geometry.
static bool isSameGeometry(const Element* a, const Element* b) {
  if (!a || !b || a->nodeType() != b->nodeType()) {
    return false;
  }

  switch (a->nodeType()) {
    case NodeType::Rectangle: {
      auto rectA = static_cast<const Rectangle*>(a);
      auto rectB = static_cast<const Rectangle*>(b);
      return rectA->position.x == rectB->position.x && rectA->position.y == rectB->position.y &&
             rectA->size.width == rectB->size.width && rectA->size.height == rectB->size.height &&
             rectA->roundness == rectB->roundness;
    }
    case NodeType::Ellipse: {
      auto ellipseA = static_cast<const Ellipse*>(a);
      auto ellipseB = static_cast<const Ellipse*>(b);
      return ellipseA->position.x == ellipseB->position.x &&
             ellipseA->position.y == ellipseB->position.y &&
             ellipseA->size.width == ellipseB->size.width &&
             ellipseA->size.height == ellipseB->size.height;
    }
    case NodeType::Path: {
      auto pathA = static_cast<const Path*>(a);
      auto pathB = static_cast<const Path*>(b);
      if (!pathA->data || !pathB->data) {
        return pathA->data == pathB->data;
      }
      return pathA->data->verbs() == pathB->data->verbs() &&
             pathA->data->points() == pathB->data->points();
    }
    default:
      return false;
  }
}

// Check if a layer is a simple shape layer (contains exactly one geometry and one Fill or Stroke).
static bool isSimpleShapeLayer(const Layer* layer, const Element*& outGeometry,
                               const Element*& outPainter) {
  if (!layer || layer->contents.size() != 2) {
    return false;
  }
  // Invisible layers (e.g., mask reference layers) must not be merged with visible layers,
  // even when they share the same geometry. Otherwise the visible layer's painter would be
  // pulled into the invisible layer and disappear from the final output.
  if (!layer->visible) {
    return false;
  }
  if (!layer->children.empty() || !layer->filters.empty() || !layer->styles.empty()) {
    return false;
  }
  if (layer->mask != nullptr) {
    return false;
  }
  // Merging copies only the id, so a scrollRect clip would be dropped with the source layer.
  if (layer->hasScrollRect) {
    return false;
  }
  // Merging copies only the id, so authored layer dimensions would be dropped as well.
  if (!std::isnan(layer->width) || !std::isnan(layer->height)) {
    return false;
  }
  if (!layer->matrix.isIdentity() || layer->alpha != 1.0f) {
    return false;
  }

  const auto* first = layer->contents[0];
  const auto* second = layer->contents[1];

  // Check if first is geometry and second is painter.
  bool firstIsGeometry =
      (first->nodeType() == NodeType::Rectangle || first->nodeType() == NodeType::Ellipse ||
       first->nodeType() == NodeType::Path);
  bool secondIsPainter =
      (second->nodeType() == NodeType::Fill || second->nodeType() == NodeType::Stroke);

  if (firstIsGeometry && secondIsPainter) {
    outGeometry = first;
    outPainter = second;
    return true;
  }
  return false;
}
void SVGParserContext::mergeAdjacentLayers(std::vector<Layer*>& layers) {
  if (layers.size() < 2) {
    return;
  }

  // Merging replaces both layers with a new node that only copies the id, so any animation bound to
  // the original target would resolve against a node that is no longer in the tree. Keep such
  // layers intact.
  std::unordered_set<const Layer*> animatedTargets = {};
  for (const auto& entry : _animatedNodeMap) {
    for (const auto& info : entry.second) {
      if (info.targetLayer != nullptr) {
        animatedTargets.insert(info.targetLayer);
      }
    }
  }

  std::vector<Layer*> merged;
  size_t i = 0;

  while (i < layers.size()) {
    const Element* geomA = nullptr;
    const Element* painterA = nullptr;

    if (isSimpleShapeLayer(layers[i], geomA, painterA)) {
      // Check if the next layer has the same geometry.
      if (i + 1 < layers.size()) {
        const Element* geomB = nullptr;
        const Element* painterB = nullptr;

        if (isSimpleShapeLayer(layers[i + 1], geomB, painterB) && isSameGeometry(geomA, geomB) &&
            animatedTargets.count(layers[i]) == 0 && animatedTargets.count(layers[i + 1]) == 0) {
          // Merge: one has Fill, the other has Stroke.
          bool aHasFill = (painterA->nodeType() == NodeType::Fill);
          bool bHasFill = (painterB->nodeType() == NodeType::Fill);

          if (aHasFill != bHasFill) {
            // Create merged layer.
            auto mergedLayer = _document->makeNode<Layer>();
            mergedLayer->id = layers[i]->id;

            // Move geometry from first layer.
            mergedLayer->contents.push_back(layers[i]->contents[0]);

            // Add Fill first, then Stroke (standard order).
            if (aHasFill) {
              mergedLayer->contents.push_back(layers[i]->contents[1]);
              mergedLayer->contents.push_back(layers[i + 1]->contents[1]);
            } else {
              mergedLayer->contents.push_back(layers[i + 1]->contents[1]);
              mergedLayer->contents.push_back(layers[i]->contents[1]);
            }

            merged.push_back(mergedLayer);
            i += 2;  // Skip both layers.
            continue;
          }
        }
      }
    }

    // No merge, keep the layer as is.
    merged.push_back(layers[i]);
    i++;
  }

  layers = std::move(merged);
}
void SVGParserContext::collectAllIds(const std::shared_ptr<DOMNode>& node) {
  if (!IsSvgElement(node)) {
    return;
  }

  // Collect id from this node.
  auto* idPtr = node->findAttribute("id");
  if (idPtr && !idPtr->empty()) {
    const std::string& id = *idPtr;
    _existingIds.insert(id);
    _elementsById[id] = node;
    // Also collect referenceable elements (mask, clipPath, filter, etc.) to _defs,
    // even if they are defined inline (not inside <defs>).
    const auto& name = node->name;
    if (name == "mask" || name == "clipPath" || name == "filter" || name == "marker" ||
        name == "linearGradient" || name == "radialGradient" || name == "pattern") {
      _defs[id] = node;
    }
  }

  // Recursively collect from children.
  auto child = node->getFirstChild();
  while (child) {
    collectAllIds(child);
    child = child->getNextSibling();
  }
}
void SVGParserContext::countColorSourceReferences(const std::shared_ptr<DOMNode>& root) {
  // Traverse all elements and count references to gradients/patterns.
  auto child = root->getFirstChild();
  while (child) {
    if (IsSvgElement(child) && child->name != "defs") {
      countColorSourceReferencesInElement(child);
    }
    child = child->getNextSibling();
  }
}
void SVGParserContext::countColorSourceReferencesInElement(
    const std::shared_ptr<DOMNode>& element) {
  if (!IsSvgElement(element)) {
    return;
  }

  countUrlReference(getAttribute(element, "fill"));
  countUrlReference(getAttribute(element, "stroke"));

  // Recurse into children.
  auto child = element->getFirstChild();
  while (child) {
    countColorSourceReferencesInElement(child);
    child = child->getNextSibling();
  }
}
std::string SVGParserContext::generateUniqueId(const std::string& prefix) {
  std::string id;
  do {
    id = prefix + std::to_string(_nextGeneratedId++);
  } while (_existingIds.count(id) > 0 || (_document && _document->findNode(id) != nullptr));
  _existingIds.insert(id);
  return id;
}
void SVGParserContext::countUrlReference(const std::string& attrValue) {
  if (!attrValue.empty() && attrValue.compare(0, 4, "url(") == 0) {
    std::string refId = resolveUrl(attrValue);
    auto it = _defs.find(refId);
    if (it != _defs.end()) {
      const auto& defName = it->second->name;
      if (defName == "linearGradient" || defName == "radialGradient" || defName == "pattern") {
        _colorSourceRefCount[refId]++;
      }
    }
  }
}
std::string SVGParserContext::generateColorSourceId() {
  return generateUniqueId("color");
}
void SVGParserContext::parseCustomData(const std::shared_ptr<DOMNode>& element, Node* node) {
  if (!element || !node) {
    return;
  }

  // Iterate through all attributes and find data-* ones.
  for (const auto& attr : element->attributes) {
    if (attr.name.length() > 5 && attr.name.compare(0, 5, "data-") == 0) {
      // Remove "data-" prefix and store in customData.
      auto key = attr.name.substr(5);
      if (IsValidCustomDataKey(key)) {
        node->customData[std::move(key)] = attr.value;
      }
    }
  }
}
ColorSource* SVGParserContext::getColorSourceForRef(const std::string& refId,
                                                    const Rect& shapeBounds) {
  auto defIt = _defs.find(refId);
  if (defIt == _defs.end() || !IsSvgElement(defIt->second)) {
    return nullptr;
  }

  const auto& defNode = defIt->second;
  const auto& defName = defNode->name;

  // Check if this reference is used multiple times.
  int refCount = 0;
  auto countIt = _colorSourceRefCount.find(refId);
  if (countIt != _colorSourceRefCount.end()) {
    refCount = countIt->second;
  }

  // Don't cache gradients/patterns that use objectBoundingBox units, because their coordinates
  // depend on the referencing shape's bounds and differ for each usage.
  if (refCount > 1) {
    std::string unitsAttr;
    if (defName == "linearGradient" || defName == "radialGradient") {
      unitsAttr = getAttribute(defNode, "gradientUnits", "objectBoundingBox");
    } else if (defName == "pattern") {
      unitsAttr = getAttribute(defNode, "patternUnits", "objectBoundingBox");
    }
    if (unitsAttr == "objectBoundingBox") {
      refCount = 1;
    }
  }

  // If refCount > 1, check if we already created a resource for this ref.
  if (refCount > 1) {
    auto cacheIt = _colorSourceCache.find(refId);
    if (cacheIt != _colorSourceCache.end()) {
      return cacheIt->second;
    }
  }

  // Convert the SVG def to a ColorSource.
  ColorSource* colorSource = nullptr;
  if (defName == "linearGradient") {
    colorSource = convertLinearGradient(defNode, shapeBounds);
  } else if (defName == "radialGradient") {
    colorSource = convertRadialGradient(defNode, shapeBounds);
  } else if (defName == "pattern") {
    colorSource = convertPattern(defNode, shapeBounds);
  }

  if (!colorSource || IsEmptyGradientColorSource(colorSource)) {
    return nullptr;
  }

  parseCustomData(defNode, colorSource);

  if (refCount > 1) {
    colorSource->id = generateColorSourceId();
    _colorSourceCache[refId] = colorSource;
  } else {
    colorSource->id.clear();
  }
  return colorSource;
}

void SVGParserContext::collectSMILAnimations(const std::shared_ptr<DOMNode>& node) {
  if (!IsSvgElement(node)) {
    return;
  }

  // Non-graphics subtrees cannot host SMIL animations on their children, so skip them entirely.
  // <defs>, <filter> and <mask> are NOT skipped: filter primitives carry <animate> elements that
  // drive blur/offset channels (see registerAnimatedElement's fe* branch and
  // SMILAnimationParser::resolveAnimateTarget's filter mapping), and mask content can animate too.
  // Definitions that never host animations (gradients, patterns, markers, clipPath) are skipped by
  // their own entries below.
  const auto& name = node->name;
  if (name == "style" || name == "title" || name == "desc" || name == "metadata" ||
      name == "clipPath" || name == "marker" || name == "linearGradient" ||
      name == "radialGradient" || name == "pattern") {
    return;
  }

  // Collect SMIL animation children of this element. SMIL elements target their parent graphics
  // element, so we group them by the parent node pointer. mpath is a child of animateMotion and
  // is handled when the animateMotion is parsed, not here.
  // For fe* filter primitives (feGaussianBlur/feOffset/...), only <animate>/<set> are meaningful
  // (driving the filter's blur/offset channels); <animateTransform>/<animateMotion> have no
  // PAGX channel to drive on a filter node, so they are not collected to avoid dead entries.
  bool isFilterPrimitive = !name.empty() && name.compare(0, 2, "fe") == 0;
  SMILAnimationGroup group = {};
  bool hasAnimation = false;
  auto child = node->getFirstChild();
  while (child) {
    if (IsSvgElement(child)) {
      const auto& childName = child->name;
      if (childName == "animate") {
        group.animates.push_back(child);
        hasAnimation = true;
      } else if (!isFilterPrimitive && childName == "animateTransform") {
        group.animateTransforms.push_back(child);
        hasAnimation = true;
      } else if (!isFilterPrimitive && childName == "animateMotion") {
        group.animateMotions.push_back(child);
        hasAnimation = true;
      } else if (childName == "set") {
        group.sets.push_back(child);
        hasAnimation = true;
      }
    }
    child = child->getNextSibling();
  }
  if (hasAnimation) {
    _smilAnimations[node.get()] = std::move(group);
  }

  // Recurse into children.
  child = node->getFirstChild();
  while (child) {
    collectSMILAnimations(child);
    child = child->getNextSibling();
  }
}

std::string SVGParserContext::registerAnimatedElement(const std::shared_ptr<DOMNode>& element,
                                                      Layer* layer) {
  if (!element || !layer) {
    return {};
  }
  auto it = _smilAnimations.find(element.get());
  if (it == _smilAnimations.end()) {
    return {};
  }

  // Ensure the Layer has an id so AnimationObject.target can reference it. SVG elements with an
  // explicit id attribute set layer->id directly during convertToLayer, but that path does not
  // register the id in the document's nodeMap. Register here so findNode(target) succeeds at
  // runtime and in tests.
  if (layer->id.empty()) {
    layer->id = generateUniqueId("anim_layer");
  }
  detail::DocumentAccess::RegisterNode(*_document, layer, layer->id);

  AnimatedNodeInfo info = {};
  info.targetLayer = layer;
  info.targetId = layer->id;
  info.domElement = element;
  // animateTransform/animateMotion bake their keyframes into Matrix values on the Layer's
  // runtime "matrix" channel (see SMILAnimationParser::parseAnimateTransform), so no Group host
  // node is needed — the Layer itself carries the transform animation.

  _animatedNodeMap[element.get()].push_back(std::move(info));
  return layer->id;
}

// A matrix channel replaces the target layer's static matrix at runtime. Consumers that render the
// document without evaluating the timeline (design canvases, static exports) only see the shipped
// matrix, so a layer positioned solely by the animation would collapse to the parent origin.
// Mirror the first keyframe onto layers that carry no authored transform of their own.
static void BakeFirstMatrixKeyframe(const Animation* animation, PAGXDocument* document) {
  if (animation == nullptr || document == nullptr) {
    return;
  }
  for (auto* object : animation->objects) {
    if (object == nullptr || object->target.empty()) {
      continue;
    }
    auto* node = document->findNode(object->target);
    if (node == nullptr || node->nodeType() != NodeType::Layer) {
      continue;
    }
    auto* layer = static_cast<Layer*>(node);
    if (!layer->matrix.isIdentity() || layer->layout != LayoutMode::None) {
      continue;
    }
    for (auto* channel : object->channels) {
      if (channel == nullptr || channel->name != "matrix" ||
          channel->valueType() != ChannelValueType::Matrix) {
        continue;
      }
      auto* matrixChannel = static_cast<TypedChannel<Matrix>*>(channel);
      if (matrixChannel->keyframes.empty() || matrixChannel->keyframes.front().time != 0) {
        continue;
      }
      layer->matrix = matrixChannel->keyframes.front().value;
      break;
    }
  }
}

// With the pivot hoisted onto a parent layer, the animated layer only needs the rotation part of
// each keyframe. Rewrite M as T(-p) * M * T(p) so the composed transform stays identical while the
// translation components collapse to zero for pure rotations.
static void NormalizePivotKeyframes(
    const Animation* animation, PAGXDocument* document,
    const std::unordered_map<const Layer*, std::pair<float, float>>& pivots) {
  if (animation == nullptr || document == nullptr || pivots.empty()) {
    return;
  }
  for (auto* object : animation->objects) {
    if (object == nullptr || object->target.empty()) {
      continue;
    }
    auto* node = document->findNode(object->target);
    if (node == nullptr || node->nodeType() != NodeType::Layer) {
      continue;
    }
    auto* layer = static_cast<Layer*>(node);
    auto pivotIt = pivots.find(layer);
    if (pivotIt == pivots.end()) {
      continue;
    }
    const float pivotX = pivotIt->second.first;
    const float pivotY = pivotIt->second.second;
    for (auto* channel : object->channels) {
      if (channel == nullptr || channel->name != "matrix" ||
          channel->valueType() != ChannelValueType::Matrix) {
        continue;
      }
      auto* matrixChannel = static_cast<TypedChannel<Matrix>*>(channel);
      for (auto& keyframe : matrixChannel->keyframes) {
        const Matrix& value = keyframe.value;
        keyframe.value.tx = value.tx + (value.a * pivotX + value.c * pivotY) - pivotX;
        keyframe.value.ty = value.ty + (value.b * pivotX + value.d * pivotY) - pivotY;
      }
    }
  }
}

// SMIL time values are converted with the animation frame rate PAGX stores in Animation::frameRate;
// keeping one constant here means keyframe indices and the serialized metadata always agree.
constexpr float kAnimationFrameRate = 60.0f;

void SVGParserContext::buildAnimation(Layer* rootLayer) {
  if (_animatedNodeMap.empty() || !rootLayer) {
    return;
  }
  auto* animation = SMILAnimationParser::buildAnimation(*this, _document.get(), _smilAnimations,
                                                        _animatedNodeMap, kAnimationFrameRate);
  if (animation == nullptr) {
    return;
  }
  animation->id = generateUniqueId("smil_anim");
  detail::DocumentAccess::RegisterNode(*_document, animation, animation->id);
  _document->animations.push_back(animation);
  NormalizePivotKeyframes(animation, _document.get(), _pivotNormalizedLayers);
  BakeFirstMatrixKeyframe(animation, _document.get());

  // Attach an AnimationTimeline to the root layer so the runtime activates this animation.
  auto timeline = std::make_unique<AnimationTimeline>();
  timeline->animationId = animation->id;
  timeline->playing = true;
  rootLayer->timelines.push_back(std::move(timeline));
}

}  // namespace pagx
