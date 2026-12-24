///////////////////////////////////////////////////////////////////////////////////////////////
//
// Tencent is pleased to support the open source community by making libpag available.
//
// Copyright (C) 2026 Tencent. All rights reserved.
//
// Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
// except in compliance with the License. You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software distributed under the
// License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
// either express or implied. See the License for the specific language governing permissions
// and limitations under the License.
//
///////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/svg/SVGFilterParser.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/TextureFilter.h"
#include "pagx/svg/SVGNoiseUtils.h"
#include "pagx/svg/SVGTextureFilterUtils.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/TextureFilterUtils.h"

namespace pagx {
namespace {

float ParseFloatOr(const std::string& value, float fallback) {
  if (value.empty()) {
    return fallback;
  }
  char* end = nullptr;
  const float parsed = std::strtof(value.c_str(), &end);
  if (end == value.c_str() || !std::isfinite(parsed)) {
    return fallback;
  }
  return parsed;
}

bool IsFinitePositive(float value) {
  return std::isfinite(value) && value > 0.0f;
}

bool IsBlurTokenSeparator(char value) {
  return value == ' ' || value == '\t' || value == '\n' || value == '\r' || value == ',';
}

// Only finite non-negative one- or two-number literals prove stdDeviation behavior; a single number
// applies to both axes like SVG's uniform form, and anything else is not counted as evidence.
bool ParseBlurPairLiteral(const std::string& text, float* blurX, float* blurY) {
  if (blurX == nullptr || blurY == nullptr) {
    return false;
  }
  const char* ptr = text.c_str();
  const char* end = ptr + text.size();
  float parsed[2] = {0.0f, 0.0f};
  int count = 0;
  while (ptr < end) {
    while (ptr < end && IsBlurTokenSeparator(*ptr)) {
      ++ptr;
    }
    if (ptr >= end) {
      break;
    }
    char* numberEnd = nullptr;
    const float value = std::strtof(ptr, &numberEnd);
    if (numberEnd == ptr || !std::isfinite(value) || count >= 2 || value < 0.0f) {
      return false;
    }
    if (numberEnd < end && !IsBlurTokenSeparator(*numberEnd)) {
      return false;
    }
    parsed[count++] = value;
    ptr = numberEnd;
  }
  if (count == 0) {
    return false;
  }
  *blurX = parsed[0];
  *blurY = count > 1 ? parsed[1] : parsed[0];
  return true;
}

bool ParseBlurPairValueList(const std::string& text, std::vector<std::pair<float, float>>* pairs) {
  if (pairs == nullptr || text.empty()) {
    return false;
  }
  pairs->clear();
  size_t start = 0;
  while (start < text.size()) {
    const size_t semicolon = text.find(';', start);
    const std::string token =
        semicolon == std::string::npos ? text.substr(start) : text.substr(start, semicolon - start);
    float blurX = 0.0f;
    float blurY = 0.0f;
    if (!ParseBlurPairLiteral(token, &blurX, &blurY)) {
      return false;
    }
    pairs->emplace_back(blurX, blurY);
    if (semicolon == std::string::npos) {
      return true;
    }
    start = semicolon + 1;
  }
  return false;
}

void ReportWarning(const std::shared_ptr<PAGXDocument>& document, const DOMNode* node,
                   const std::string& message) {
  const auto line = node != nullptr ? node->line : -1;
  auto position = line >= 0 ? "line " + std::to_string(line) + ": " : std::string();
  document->errors.push_back("warning: " + position + message);
  document->diagnostics.push_back({line, message});
}

void ReportTextureWarnings(const std::shared_ptr<PAGXDocument>& document,
                           const SVGTextureFilterParseResult& parsed,
                           const std::shared_ptr<DOMNode>& noise,
                           const std::shared_ptr<DOMNode>& displacement) {
  for (const auto& warning : parsed.warnings) {
    const DOMNode* node = warning.source == SVGTextureFilterWarningSource::Displacement
                              ? displacement.get()
                              : noise.get();
    ReportWarning(document, node, warning.message);
  }
}

}  // namespace

SVGFilterParser::SVGFilterParser(SVGParserContext* context) : context_(context) {
}

std::vector<SVGFilterParser::Primitive> SVGFilterParser::resolvePrimitives(
    const std::vector<std::shared_ptr<DOMNode>>& primitives) const {
  std::vector<Primitive> graph = {};
  graph.reserve(primitives.size());
  std::string previousOutput = "SourceGraphic";
  for (size_t index = 0; index < primitives.size(); ++index) {
    Primitive primitive = {};
    primitive.node = primitives[index];
    auto input = context_->getAttribute(primitive.node, "in");
    primitive.input = input.empty() ? previousOutput : input;
    auto input2 = context_->getAttribute(primitive.node, "in2");
    if (!input2.empty()) {
      primitive.input2 = input2;
    } else if (primitive.node->name == "feDisplacementMap") {
      primitive.input2 = previousOutput;
    }
    auto result = context_->getAttribute(primitive.node, "result");
    primitive.output =
        result.empty() ? std::string("\x01svgResult") + std::to_string(index) : result;
    graph.push_back(primitive);
    previousOutput = primitive.output;
  }
  return graph;
}

bool SVGFilterParser::parse(const std::shared_ptr<DOMNode>& filterElement,
                            std::vector<LayerFilter*>& filters, std::vector<LayerStyle*>& styles,
                            ShadowOnlyType* outShadowOnlyType) {
  const size_t initialFilterCount = filters.size();
  const size_t initialStyleCount = styles.size();

  std::vector<std::shared_ptr<DOMNode>> primitives;
  auto child = filterElement->getFirstChild();
  while (child) {
    if (!child->name.empty() && child->name.compare(0, 2, "fe") == 0) {
      primitives.push_back(child);
    }
    child = child->getNextSibling();
  }

  // A blur merged back with the sharp source is a glow composite; blurring the layer itself
  // would soften the artwork instead of adding a halo, so keep the graphic sharp.
  bool blurMergesWithSource = false;
  for (const auto& primitive : primitives) {
    if (primitive->name != "feMerge") {
      continue;
    }
    auto mergeChild = primitive->getFirstChild();
    while (mergeChild) {
      if (mergeChild->name == "feMergeNode" &&
          context_->getAttribute(mergeChild, "in") == "SourceGraphic") {
        blurMergesWithSource = true;
        break;
      }
      mergeChild = mergeChild->getNextSibling();
    }
    if (blurMergesWithSource) {
      break;
    }
  }
  // Preserve the legacy glow rule for non-texture filters. For a texture chain, decide per blur so
  // a shadow's own earlier SourceGraphic merge does not suppress an unrelated foreground blur.
  bool hasTextureStage = false;
  for (const auto& primitive : primitives) {
    if (primitive != nullptr && primitive->name == "feDisplacementMap") {
      hasTextureStage = true;
      break;
    }
  }

  if (parseNoise(primitives, filters) > 0) {
    return true;
  }

  auto graph = resolvePrimitives(primitives);
  const bool shadowOnly = !filterGraphShowsSource(primitives, graph);

  // Texture is a pipeline stage. Track the current primitive output so a shadow or blur that
  // follows it remains part of the same layer filter chain.
  std::string currentFilterResult = "SourceGraphic";

  size_t index = 0;
  while (index < primitives.size()) {
    const auto& node = primitives[index];
    if (node->name == "feFlood") {
      ++index;
      continue;
    }

    size_t consumed = 0;
    if (node->name == "feColorMatrix" || node->name == "feGaussianBlur" ||
        node->name == "feOffset" || node->name == "feMorphology") {
      consumed =
          parseStandardShadow(primitives, graph, index, currentFilterResult, filters, styles);
    }
    if (consumed == 0) {
      if (node->name == "feDisplacementMap") {
        consumed = parseTexture(primitives, graph, index, currentFilterResult, filters);
      } else if (node->name == "feColorMatrix" && graph[index].input == currentFilterResult &&
                 isAlphaExtractMatrix(node)) {
        consumed = parseCurrentResultShadow(primitives, graph, index, filters);
      } else if (node->name == "feColorMatrix" && graph[index].input == "SourceAlpha") {
        consumed = parseColorMatrixShadow(primitives, index, shadowOnly, filters);
      } else if (node->name == "feGaussianBlur" && graph[index].input == "SourceAlpha") {
        consumed = parseBlurFirstShadow(primitives, index, shadowOnly, filters);
      } else if (node->name == "feOffset") {
        consumed = parseOffsetShadow(primitives, index, shadowOnly, filters, styles);
      } else if (node->name == "feGaussianBlur") {
        consumed = parseForegroundBlur(
            primitives, graph, index,
            hasTextureStage ? reachesSourceGraphicMerge(graph, index) : blurMergesWithSource,
            currentFilterResult, filters);
      }
    }

    if (consumed > 0) {
      const size_t outputIndex = index + consumed - 1;
      currentFilterResult = graph[outputIndex].output;
      index += consumed;
    } else {
      ++index;
    }
  }

  if (outShadowOnlyType != nullptr && shadowOnly && filters.size() > initialFilterCount) {
    for (size_t i = initialFilterCount; i < filters.size(); ++i) {
      auto* filter = filters[i];
      if (filter->nodeType() == NodeType::InnerShadowFilter) {
        *outShadowOnlyType = ShadowOnlyType::InnerShadow;
        break;
      }
      if (filter->nodeType() == NodeType::DropShadowFilter) {
        *outShadowOnlyType = ShadowOnlyType::DropShadow;
        break;
      }
    }
  }

  return filters.size() > initialFilterCount || styles.size() > initialStyleCount;
}

InnerShadowFilter* SVGFilterParser::createInnerShadow(float offsetX, float offsetY, float blurX,
                                                      float blurY, const Color& color,
                                                      bool shadowOnly) {
  auto* innerShadow = context_->_document->makeNode<InnerShadowFilter>();
  innerShadow->offsetX = offsetX;
  innerShadow->offsetY = offsetY;
  innerShadow->blurX = blurX;
  innerShadow->blurY = blurY;
  innerShadow->color = color;
  innerShadow->shadowOnly = shadowOnly;
  return innerShadow;
}

void SVGFilterParser::setFilterBlurAxis(LayerFilter* filter, const std::shared_ptr<DOMNode>& node,
                                        int axis) const {
  if (filter == nullptr || node == nullptr || axis == 0) {
    return;
  }
  auto found = context_->_animatedNodeMap.find(node.get());
  if (found == context_->_animatedNodeMap.end()) {
    return;
  }
  for (auto& info : found->second) {
    if (info.targetFilter == filter) {
      info.filterBlurAxis = axis;
    }
  }
}

void SVGFilterParser::registerFilterAnimationTargets(
    LayerFilter* filter, const std::shared_ptr<DOMNode>& blurNode, int blurAxis,
    const std::shared_ptr<DOMNode>& blurNode2, int blurAxis2,
    const std::shared_ptr<DOMNode>& offsetNode, const std::shared_ptr<DOMNode>& floodNode) const {
  struct AnimatedNode {
    std::shared_ptr<DOMNode> node = nullptr;
    int axis = 0;
  };
  if (filter == nullptr) {
    return;
  }
  std::vector<AnimatedNode> animated = {};
  if (blurNode != nullptr && context_->hasSmilAnimation(blurNode)) {
    animated.push_back({blurNode, blurAxis});
  }
  if (blurNode2 != nullptr && context_->hasSmilAnimation(blurNode2)) {
    animated.push_back({blurNode2, blurAxis2});
  }
  if (offsetNode != nullptr && context_->hasSmilAnimation(offsetNode)) {
    animated.push_back({offsetNode, 0});
  }
  if (floodNode != nullptr && context_->hasSmilAnimation(floodNode)) {
    animated.push_back({floodNode, 0});
  }
  if (animated.empty()) {
    return;
  }
  context_->registerFilterAnimationTarget(filter, animated[0].node,
                                          animated.size() > 1 ? animated[1].node : nullptr);
  for (size_t index = 2; index < animated.size(); ++index) {
    context_->registerFeAnimationTarget(animated[index].node, filter);
  }
  for (const auto& entry : animated) {
    setFilterBlurAxis(filter, entry.node, entry.axis);
  }
}

bool SVGFilterParser::isInnerShadowComposite(const std::shared_ptr<DOMNode>& node) const {
  if (!node || node->name != "feComposite" ||
      context_->getAttribute(node, "operator") != "arithmetic") {
    return false;
  }
  const float k1 = ParseFloatOr(context_->getAttribute(node, "k1"), 0.0f);
  const float k2 = ParseFloatOr(context_->getAttribute(node, "k2"), 0.0f);
  const float k3 = ParseFloatOr(context_->getAttribute(node, "k3"), 0.0f);
  // Figma writes k2=-1,k3=1; the SVG exporter writes k1=-1,k2=1. Both subtract the second
  // input, which distinguishes an inner shadow from a positive-coefficient glow.
  return (k2 < 0.0f && k3 > 0.0f) || (k1 < 0.0f && k2 > 0.0f);
}

bool SVGFilterParser::isAlphaExtractMatrix(const std::shared_ptr<DOMNode>& node) const {
  const auto type = context_->getAttribute(node, "type");
  if (!type.empty() && type != "matrix") {
    return false;
  }
  const auto values = ParseFloatList(context_->getAttribute(node, "values"));
  if (values.size() != 20) {
    return false;
  }
  for (size_t index = 0; index < 18; ++index) {
    if (!std::isfinite(values[index]) || std::fabs(values[index]) > 1e-6f) {
      return false;
    }
  }
  return std::isfinite(values[18]) && std::isfinite(values[19]) && std::fabs(values[18]) > 1e-6f &&
         std::fabs(values[19]) <= 1e-6f;
}

bool SVGFilterParser::isMorphologyInput(const std::shared_ptr<DOMNode>& node, float* spread) const {
  if (!node || node->name != "feMorphology") {
    return false;
  }
  const std::string in = context_->getAttribute(node, "in");
  if (!in.empty() && in != "SourceAlpha" && in != "SourceGraphic") {
    return false;
  }
  const auto radiusValues = ParseFloatList(context_->getAttribute(node, "radius", "0"));
  if (radiusValues.empty() || !IsFinitePositive(radiusValues[0])) {
    return false;
  }
  // PAGX has a single spread value; a two-value radius (x/y) uses the x component.
  const float radius = radiusValues[0];
  const bool erode = context_->getAttribute(node, "operator") == "erode";
  *spread = erode ? -radius : radius;
  return true;
}

bool SVGFilterParser::isBlendOfSourceGraphic(
    const std::vector<std::shared_ptr<DOMNode>>& primitives, size_t blendIndex) const {
  if (blendIndex >= primitives.size() || primitives[blendIndex]->name != "feBlend") {
    return false;
  }
  const auto& node = primitives[blendIndex];
  const std::string in = context_->getAttribute(node, "in");
  if (in == "SourceGraphic") {
    return true;
  }
  if (!in.empty()) {
    return false;
  }
  // A missing "in" resolves to the previous primitive; only accept it when in2 names a result
  // produced earlier in this filter, which keeps unrelated blends from becoming the source.
  const std::string in2 = context_->getAttribute(node, "in2");
  if (in2.empty()) {
    return false;
  }
  if (in2 == "SourceGraphic") {
    return true;
  }
  for (size_t i = 0; i < blendIndex; ++i) {
    if (context_->getAttribute(primitives[i], "result") == in2) {
      return true;
    }
  }
  return false;
}

bool SVGFilterParser::isOffsetSourceInput(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                                          size_t offsetIndex) const {
  if (offsetIndex == 0) {
    return true;
  }
  const auto& previous = primitives[offsetIndex - 1];
  if (previous->name == "feFlood") {
    return ParseFloatOr(context_->getAttribute(previous, "flood-opacity"), 1.0f) == 0.0f;
  }
  if (previous->name == "feBlend") {
    return isBlendOfSourceGraphic(primitives, offsetIndex - 1);
  }
  return false;
}

size_t SVGFilterParser::parseColorMatrixShadow(
    const std::vector<std::shared_ptr<DOMNode>>& primitives, size_t index, bool shadowOnly,
    std::vector<LayerFilter*>& filters) {
  const size_t size = primitives.size();

  // feColorMatrix(SourceAlpha) -> feOffset -> feGaussianBlur -> feComposite -> feColorMatrix
  if (index + 4 < size && primitives[index + 1]->name == "feOffset" &&
      primitives[index + 2]->name == "feGaussianBlur" &&
      primitives[index + 3]->name == "feComposite" &&
      primitives[index + 4]->name == "feColorMatrix") {
    auto [offsetX, offsetY] = context_->parseFilterOffset(primitives[index + 1]);
    auto [blurX, blurY] = context_->parseFilterBlur(primitives[index + 2]);
    auto color = context_->parseFilterColorMatrix(primitives[index + 4]);
    if (isInnerShadowComposite(primitives[index + 3])) {
      auto* innerShadow = createInnerShadow(offsetX, offsetY, blurX, blurY, color, shadowOnly);
      context_->registerFilterAnimationTarget(innerShadow, primitives[index + 2],
                                              primitives[index + 1]);
      filters.push_back(innerShadow);
    } else {
      auto* filter = context_->createDropShadow(offsetX, offsetY, blurX, blurY, color, shadowOnly);
      context_->registerFilterAnimationTarget(filter, primitives[index + 2], primitives[index + 1]);
      filters.push_back(filter);
    }
    return 5;
  }

  // feColorMatrix(SourceAlpha) -> feOffset -> feComposite -> feColorMatrix (inner shadow, no blur)
  if (index + 3 < size && primitives[index + 1]->name == "feOffset" &&
      primitives[index + 2]->name == "feComposite" &&
      primitives[index + 3]->name == "feColorMatrix" &&
      isInnerShadowComposite(primitives[index + 2])) {
    auto [offsetX, offsetY] = context_->parseFilterOffset(primitives[index + 1]);
    auto color = context_->parseFilterColorMatrix(primitives[index + 3]);
    auto* innerShadow = createInnerShadow(offsetX, offsetY, 0.0f, 0.0f, color, shadowOnly);
    context_->registerFilterAnimationTarget(innerShadow, nullptr, primitives[index + 1]);
    filters.push_back(innerShadow);
    return 4;
  }

  // feColorMatrix(SourceAlpha) -> feOffset -> feGaussianBlur -> feColorMatrix
  if (index + 3 < size && primitives[index + 1]->name == "feOffset" &&
      primitives[index + 2]->name == "feGaussianBlur" &&
      primitives[index + 3]->name == "feColorMatrix") {
    auto [offsetX, offsetY] = context_->parseFilterOffset(primitives[index + 1]);
    auto [blurX, blurY] = context_->parseFilterBlur(primitives[index + 2]);
    auto color = context_->parseFilterColorMatrix(primitives[index + 3]);
    auto* filter = context_->createDropShadow(offsetX, offsetY, blurX, blurY, color, shadowOnly);
    context_->registerFilterAnimationTarget(filter, primitives[index + 2], primitives[index + 1]);
    filters.push_back(filter);
    return 4;
  }

  // feColorMatrix(SourceAlpha) -> feOffset -> feColorMatrix (solid shadow without blur)
  if (index + 2 < size && primitives[index + 1]->name == "feOffset" &&
      primitives[index + 2]->name == "feColorMatrix") {
    auto [offsetX, offsetY] = context_->parseFilterOffset(primitives[index + 1]);
    auto color = context_->parseFilterColorMatrix(primitives[index + 2]);
    auto* filter = context_->createDropShadow(offsetX, offsetY, 0.0f, 0.0f, color, shadowOnly);
    context_->registerFilterAnimationTarget(filter, nullptr, primitives[index + 1]);
    filters.push_back(filter);
    return 3;
  }

  return 0;
}

size_t SVGFilterParser::parseCurrentResultShadow(
    const std::vector<std::shared_ptr<DOMNode>>& primitives, const std::vector<Primitive>& graph,
    size_t index, std::vector<LayerFilter*>& filters) {
  const size_t size = primitives.size();
  if (index + 3 >= size || primitives[index + 1]->name != "feGaussianBlur" ||
      primitives[index + 2]->name != "feOffset" || primitives[index + 3]->name != "feColorMatrix" ||
      graph[index + 1].input != graph[index].output ||
      graph[index + 2].input != graph[index + 1].output ||
      graph[index + 3].input != graph[index + 2].output) {
    return 0;
  }
  const bool hasMerge = index + 4 < size && primitives[index + 4]->name == "feMerge";
  if (hasMerge) {
    const auto shadowOutput = graph[index + 3].output;
    const auto sourceInput = graph[index].input;
    bool hasShadow = false;
    bool hasSource = false;
    for (auto child = primitives[index + 4]->getFirstChild(); child != nullptr;
         child = child->getNextSibling()) {
      if (child->name != "feMergeNode") {
        continue;
      }
      const auto input = context_->getAttribute(child, "in");
      hasShadow |= input == shadowOutput;
      hasSource |= input == sourceInput;
    }
    if (!hasShadow || !hasSource) {
      return 0;
    }
  }

  auto [blurX, blurY] = context_->parseFilterBlur(primitives[index + 1]);
  auto [offsetX, offsetY] = context_->parseFilterOffset(primitives[index + 2]);
  auto color = context_->parseFilterColorMatrix(primitives[index + 3]);
  auto* filter = context_->createDropShadow(offsetX, offsetY, blurX, blurY, color, !hasMerge);
  context_->registerFilterAnimationTarget(filter, primitives[index + 1], primitives[index + 2]);
  filters.push_back(filter);
  return hasMerge ? 5 : 4;
}

size_t SVGFilterParser::parseBlurFirstShadow(
    const std::vector<std::shared_ptr<DOMNode>>& primitives, size_t index, bool shadowOnly,
    std::vector<LayerFilter*>& filters) {
  const size_t size = primitives.size();
  if (index + 1 >= size || primitives[index + 1]->name != "feOffset") {
    return 0;
  }
  if (index + 2 < size && primitives[index + 2]->name == "feFlood") {
    return 0;
  }

  const bool hasComposite = index + 2 < size && primitives[index + 2]->name == "feComposite";
  const bool innerShadow = hasComposite && isInnerShadowComposite(primitives[index + 2]);
  if (hasComposite && !innerShadow) {
    // Arithmetic with positive coefficients is a glow, which PAGX cannot represent here; other
    // operators (out/over/in) still produce a drop shadow from the offset blur.
    if (context_->getAttribute(primitives[index + 2], "operator") == "arithmetic") {
      return 0;
    }
  }

  auto [blurX, blurY] = context_->parseFilterBlur(primitives[index]);
  auto [offsetX, offsetY] = context_->parseFilterOffset(primitives[index + 1]);
  size_t colorIndex = index + 2 + (hasComposite ? 1 : 0);
  Color color = {0.0f, 0.0f, 0.0f, 1.0f};
  const bool hasColor = colorIndex < size && primitives[colorIndex]->name == "feColorMatrix";
  if (hasColor) {
    color = context_->parseFilterColorMatrix(primitives[colorIndex]);
  }

  LayerFilter* filter = nullptr;
  if (innerShadow) {
    filter = createInnerShadow(offsetX, offsetY, blurX, blurY, color, shadowOnly);
  } else {
    filter = context_->createDropShadow(offsetX, offsetY, blurX, blurY, color, shadowOnly);
  }
  context_->registerFilterAnimationTarget(filter, primitives[index], primitives[index + 1]);
  filters.push_back(filter);
  return 2 + (hasComposite ? 1u : 0u) + (hasColor ? 1u : 0u);
}

size_t SVGFilterParser::parseOffsetShadow(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                                          size_t index, bool shadowOnly,
                                          std::vector<LayerFilter*>& filters,
                                          std::vector<LayerStyle*>& styles) {
  const size_t size = primitives.size();
  const auto& node = primitives[index];
  const std::string in = context_->getAttribute(node, "in");
  const bool alphaInput = in == "SourceAlpha";
  const bool sourceInput = in.empty() || in == "SourceGraphic";
  if (!alphaInput && !sourceInput) {
    return 0;
  }

  float spread = 0.0f;
  bool morphologyInput = false;
  if (sourceInput && index > 0 && primitives[index - 1]->name == "feMorphology") {
    morphologyInput = isMorphologyInput(primitives[index - 1], &spread);
  }
  if (sourceInput && !morphologyInput && !isOffsetSourceInput(primitives, index)) {
    return 0;
  }

  if (index + 1 >= size || primitives[index + 1]->name != "feGaussianBlur") {
    return 0;
  }
  if (index + 2 < size && primitives[index + 2]->name == "feFlood") {
    return 0;
  }

  auto [offsetX, offsetY] = context_->parseFilterOffset(node);
  auto [blurX, blurY] = context_->parseFilterBlur(primitives[index + 1]);
  Color color = {0.0f, 0.0f, 0.0f, 1.0f};
  const size_t colorIndex = index + 2;
  const bool hasColor = colorIndex < size && primitives[colorIndex]->name == "feColorMatrix";
  if (hasColor) {
    color = context_->parseFilterColorMatrix(primitives[colorIndex]);
  }

  if (morphologyInput) {
    // DropShadowFilter has no spread; represent the feMorphology dilation as a layer style so
    // the spread survives instead of being dropped silently.
    auto* style = context_->_document->makeNode<DropShadowStyle>();
    style->offsetX = offsetX;
    style->offsetY = offsetY;
    style->blurX = blurX;
    style->blurY = blurY;
    style->spread = spread;
    style->color = color;
    styles.push_back(style);
  } else {
    auto* filter = context_->createDropShadow(offsetX, offsetY, blurX, blurY, color, shadowOnly);
    context_->registerFilterAnimationTarget(filter, primitives[index + 1], node);
    filters.push_back(filter);
  }
  return 2 + (hasColor ? 1u : 0u);
}

SVGFilterParser::BlurAxisEvidence SVGFilterParser::readBlurAxisEvidence(
    const std::shared_ptr<DOMNode>& node) const {
  BlurAxisEvidence evidence = {};
  if (node == nullptr || node->name != "feGaussianBlur") {
    return evidence;
  }
  const std::string staticValue = context_->getAttribute(node, "stdDeviation", "0");
  float staticX = 0.0f;
  float staticY = 0.0f;
  if (!ParseBlurPairLiteral(staticValue, &staticX, &staticY)) {
    return evidence;
  }
  evidence.blurX = staticX;
  evidence.blurY = staticY;
  bool zeroX = staticX == 0.0f;
  bool zeroY = staticY == 0.0f;
  auto child = node->getFirstChild();
  while (child) {
    if (child->type != DOMNodeType::Element || child->name.empty()) {
      child = child->getNextSibling();
      continue;
    }
    const std::string& name = child->name;
    const bool isAnimate = name == "animate";
    const bool isSet = name == "set";
    const bool isUnknownSmil = name == "animateTransform" || name == "animateMotion" ||
                               (name.size() > 7 && name.compare(0, 7, "animate") == 0);
    if (!isAnimate && !isSet && !isUnknownSmil) {
      child = child->getNextSibling();
      continue;
    }
    const std::string childId = context_->getAttribute(child, "id");
    const std::string childHref = context_->getHrefAttribute(child);
    const std::string attributeName = context_->getAttribute(child, "attributeName");
    const std::string attributeType = context_->getAttribute(child, "attributeType");
    // A self-targeting visibility clock host is a timing resource, not stdDeviation evidence.
    if (isAnimate && !childId.empty() && childHref == "#" + childId &&
        attributeName != "stdDeviation") {
      child = child->getNextSibling();
      continue;
    }
    if (!isAnimate && !isSet) {
      return {};
    }
    if (!childHref.empty() || attributeName != "stdDeviation" ||
        (!attributeType.empty() && attributeType != "XML")) {
      return {};
    }
    if (isSet) {
      if (!context_->getAttribute(child, "values").empty() ||
          !context_->getAttribute(child, "from").empty() ||
          !context_->getAttribute(child, "by").empty()) {
        return {};
      }
      float literalX = 0.0f;
      float literalY = 0.0f;
      if (!ParseBlurPairLiteral(context_->getAttribute(child, "to"), &literalX, &literalY)) {
        return {};
      }
      zeroX = zeroX && literalX == 0.0f;
      zeroY = zeroY && literalY == 0.0f;
      child = child->getNextSibling();
      continue;
    }
    const std::string values = context_->getAttribute(child, "values");
    const std::string from = context_->getAttribute(child, "from");
    const std::string to = context_->getAttribute(child, "to");
    const std::string by = context_->getAttribute(child, "by");
    const bool hasValues = !values.empty();
    const bool hasFrom = !from.empty();
    const bool hasTo = !to.empty();
    const bool hasBy = !by.empty();
    const bool supported = hasValues
                               ? (!hasFrom && !hasTo && !hasBy)
                               : ((hasFrom && hasTo && !hasBy) || (hasFrom && hasBy && !hasTo) ||
                                  (!hasFrom && hasTo && !hasBy) || (!hasFrom && !hasTo && hasBy));
    if (!supported) {
      return {};
    }
    if (hasValues) {
      std::vector<std::pair<float, float>> pairs = {};
      if (!ParseBlurPairValueList(values, &pairs)) {
        return {};
      }
      for (const auto& pair : pairs) {
        zeroX = zeroX && pair.first == 0.0f;
        zeroY = zeroY && pair.second == 0.0f;
      }
    } else {
      const std::string literals[3] = {from, to, by};
      for (const auto& literal : literals) {
        if (literal.empty()) {
          continue;
        }
        float literalX = 0.0f;
        float literalY = 0.0f;
        if (!ParseBlurPairLiteral(literal, &literalX, &literalY)) {
          return {};
        }
        zeroX = zeroX && literalX == 0.0f;
        zeroY = zeroY && literalY == 0.0f;
      }
    }
    child = child->getNextSibling();
  }
  evidence.zeroX = zeroX;
  evidence.zeroY = zeroY;
  evidence.valid = true;
  return evidence;
}

bool SVGFilterParser::blurOutputHasOtherUse(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                                            const std::vector<Primitive>& graph, size_t firstIndex,
                                            size_t secondIndex) const {
  if (firstIndex >= graph.size() || secondIndex >= graph.size()) {
    return true;
  }
  const std::string& output = graph[firstIndex].output;
  if (output.empty()) {
    return true;
  }
  for (size_t index = 0; index < graph.size(); ++index) {
    if (index == secondIndex) {
      if (graph[index].input2 == output) {
        return true;
      }
      continue;
    }
    if (graph[index].input == output || graph[index].input2 == output) {
      return true;
    }
  }
  for (size_t index = 0; index < primitives.size() && index < graph.size(); ++index) {
    const auto& node = primitives[index];
    if (node == nullptr || node->name != "feMerge") {
      continue;
    }
    const std::string previous = index > 0 ? graph[index - 1].output : std::string("SourceGraphic");
    auto child = node->getFirstChild();
    while (child) {
      if (child->name == "feMergeNode") {
        std::string input = context_->getAttribute(child, "in");
        if (input.empty()) {
          input = previous;
        }
        if (input == output) {
          return true;
        }
      }
      child = child->getNextSibling();
    }
  }
  return false;
}

// Only fold two adjacent connected blurs when their static values and supported inline stdDeviation
// literals prove complementary constant-zero axes without any other consumer of the first output.
SVGFilterParser::SplitBlurProof SVGFilterParser::proveSplitBlurPair(
    const std::vector<std::shared_ptr<DOMNode>>& primitives, const std::vector<Primitive>& graph,
    size_t index) const {
  SplitBlurProof proof = {};
  if (index + 1 >= primitives.size() || index + 1 >= graph.size()) {
    return proof;
  }
  const auto& first = primitives[index];
  const auto& second = primitives[index + 1];
  if (first == nullptr || second == nullptr || first->name != "feGaussianBlur" ||
      second->name != "feGaussianBlur") {
    return proof;
  }
  const auto& firstGraph = graph[index];
  const auto& secondGraph = graph[index + 1];
  if (secondGraph.input != firstGraph.output || !secondGraph.input2.empty() ||
      secondGraph.output == firstGraph.output) {
    return proof;
  }
  if (blurOutputHasOtherUse(primitives, graph, index, index + 1)) {
    return proof;
  }
  const BlurAxisEvidence firstEvidence = readBlurAxisEvidence(first);
  const BlurAxisEvidence secondEvidence = readBlurAxisEvidence(second);
  if (!firstEvidence.valid || !secondEvidence.valid) {
    return proof;
  }
  const bool firstXOnly = firstEvidence.zeroY && !firstEvidence.zeroX;
  const bool firstYOnly = firstEvidence.zeroX && !firstEvidence.zeroY;
  const bool secondXOnly = secondEvidence.zeroY && !secondEvidence.zeroX;
  const bool secondYOnly = secondEvidence.zeroX && !secondEvidence.zeroY;
  if (firstXOnly && secondYOnly) {
    proof.valid = true;
    proof.blurX = firstEvidence.blurX;
    proof.blurY = secondEvidence.blurY;
    proof.firstAxis = 1;
    proof.secondAxis = 2;
  } else if (firstYOnly && secondXOnly) {
    proof.valid = true;
    proof.blurX = secondEvidence.blurX;
    proof.blurY = firstEvidence.blurY;
    proof.firstAxis = 2;
    proof.secondAxis = 1;
  }
  return proof;
}

size_t SVGFilterParser::parseForegroundBlur(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                                            const std::vector<Primitive>& graph, size_t index,
                                            bool blurMergesWithSource,
                                            const std::string& currentFilterResult,
                                            std::vector<LayerFilter*>& filters) {
  const auto& node = graph[index].node;
  bool sourceGraphic = graph[index].input == currentFilterResult;
  if (!sourceGraphic && index > 0 && primitives[index - 1]->name == "feBlend") {
    sourceGraphic = isBlendOfSourceGraphic(primitives, index - 1);
  }
  if (!sourceGraphic || blurMergesWithSource) {
    return 0;
  }

  auto [blurX, blurY] = context_->parseFilterBlur(node);
  std::shared_ptr<DOMNode> secondBlurNode = nullptr;
  int firstAxis = 0;
  int secondAxis = 0;
  size_t consumed = 1;
  const SplitBlurProof proof = proveSplitBlurPair(primitives, graph, index);
  if (proof.valid) {
    blurX = proof.blurX;
    blurY = proof.blurY;
    secondBlurNode = primitives[index + 1];
    firstAxis = proof.firstAxis;
    secondAxis = proof.secondAxis;
    consumed = 2;
  }
  auto* blurFilter = context_->_document->makeNode<BlurFilter>();
  blurFilter->blurX = blurX;
  blurFilter->blurY = blurY;
  registerFilterAnimationTargets(blurFilter, node, firstAxis, secondBlurNode, secondAxis, nullptr,
                                 nullptr);
  filters.push_back(blurFilter);
  return consumed;
}

bool SVGFilterParser::isShadowSourceInput(const std::string& input,
                                          const std::string& currentFilterResult) const {
  return input == "SourceAlpha" || input == "SourceGraphic" || input == currentFilterResult;
}

bool SVGFilterParser::shadowKnocksOutSource(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                                            const std::vector<Primitive>& graph, size_t nextIndex,
                                            const std::string& coloredOutput) const {
  if (nextIndex >= primitives.size() || nextIndex >= graph.size() ||
      primitives[nextIndex] == nullptr || primitives[nextIndex]->name != "feComposite") {
    return false;
  }
  if (context_->getAttribute(primitives[nextIndex], "operator") != "out") {
    return false;
  }
  if (graph[nextIndex].input != coloredOutput || graph[nextIndex].input2.empty() ||
      graph[nextIndex].input2 == coloredOutput) {
    return false;
  }
  return true;
}

bool SVGFilterParser::inputShowsSource(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                                       const std::vector<Primitive>& graph,
                                       const std::unordered_map<std::string, size_t>& outputIndex,
                                       std::unordered_map<std::string, bool>* memo,
                                       const std::string& input, int depth) const {
  if (input == "SourceGraphic") {
    return true;
  }
  if (input.empty() || input == "SourceAlpha" || input == "BackgroundImage" ||
      input == "BackgroundAlpha" || input == "FillPaint" || input == "StrokePaint") {
    return false;
  }
  if (memo != nullptr) {
    auto found = memo->find(input);
    if (found != memo->end()) {
      return found->second;
    }
  }
  auto it = outputIndex.find(input);
  if (it == outputIndex.end()) {
    return false;
  }
  return primitiveShowsSource(primitives, graph, outputIndex, memo, it->second, depth + 1);
}

bool SVGFilterParser::primitiveShowsSource(
    const std::vector<std::shared_ptr<DOMNode>>& primitives, const std::vector<Primitive>& graph,
    const std::unordered_map<std::string, size_t>& outputIndex,
    std::unordered_map<std::string, bool>* memo, size_t index, int depth) const {
  if (index >= primitives.size() || index >= graph.size() || primitives[index] == nullptr ||
      depth > 32) {
    return false;
  }
  const std::string& output = graph[index].output;
  if (memo != nullptr) {
    auto found = memo->find(output);
    if (found != memo->end()) {
      return found->second;
    }
    (*memo)[output] = false;
  }
  const auto& node = primitives[index];
  const auto& primitive = graph[index];
  bool result = false;
  if (node->name == "feMerge") {
    const std::string previous = index > 0 && index - 1 < graph.size()
                                     ? graph[index - 1].output
                                     : std::string("SourceGraphic");
    auto child = node->getFirstChild();
    while (child && !result) {
      if (child->name == "feMergeNode") {
        std::string childInput = context_->getAttribute(child, "in");
        if (childInput.empty()) {
          childInput = previous;
        }
        result = inputShowsSource(primitives, graph, outputIndex, memo, childInput, depth + 1);
      }
      child = child->getNextSibling();
    }
  } else if (node->name == "feFlood" || node->name == "feTurbulence" || node->name == "feImage") {
    result = false;
  } else if (node->name == "feBlend") {
    result = inputShowsSource(primitives, graph, outputIndex, memo, primitive.input, depth + 1) ||
             inputShowsSource(primitives, graph, outputIndex, memo, primitive.input2, depth + 1);
  } else if (node->name == "feComposite") {
    const std::string operation = context_->getAttribute(node, "operator", "over");
    const bool inA =
        inputShowsSource(primitives, graph, outputIndex, memo, primitive.input, depth + 1);
    const bool inB =
        inputShowsSource(primitives, graph, outputIndex, memo, primitive.input2, depth + 1);
    if (operation == "arithmetic") {
      const float k1 = ParseFloatOr(context_->getAttribute(node, "k1"), 0.0f);
      const float k2 = ParseFloatOr(context_->getAttribute(node, "k2"), 0.0f);
      const float k3 = ParseFloatOr(context_->getAttribute(node, "k3"), 0.0f);
      result = (k2 != 0.0f && inA) || (k3 != 0.0f && inB) || (k1 != 0.0f && inA && inB);
    } else if (operation == "dst-in" || operation == "dst-out" || operation == "dst-over" ||
               operation == "dst-atop") {
      result = inB;
    } else if (operation == "over" || operation == "xor" || operation == "lighter" ||
               operation == "multiply" || operation == "screen" || operation == "darken" ||
               operation == "lighten") {
      result = inA || inB;
    } else {
      result = inA;
    }
  } else if (node->name == "feColorMatrix") {
    if (isAlphaExtractMatrix(node) || context_->getAttribute(node, "type") == "luminanceToAlpha") {
      result = false;
    } else {
      const auto values = ParseFloatList(context_->getAttribute(node, "values"));
      bool usesSourceColor = values.size() < 19;
      if (!usesSourceColor) {
        static const size_t colorIndices[] = {0, 1, 2, 5, 6, 7, 10, 11, 12};
        for (const auto coefficient : colorIndices) {
          if (std::isfinite(values[coefficient]) && std::fabs(values[coefficient]) > 1e-6f) {
            usesSourceColor = true;
            break;
          }
        }
      }
      result = usesSourceColor &&
               inputShowsSource(primitives, graph, outputIndex, memo, primitive.input, depth + 1);
    }
  } else if (!primitive.input.empty()) {
    result = inputShowsSource(primitives, graph, outputIndex, memo, primitive.input, depth + 1);
  }
  if (memo != nullptr) {
    (*memo)[output] = result;
  }
  return result;
}

bool SVGFilterParser::filterGraphShowsSource(
    const std::vector<std::shared_ptr<DOMNode>>& primitives,
    const std::vector<Primitive>& graph) const {
  if (graph.empty()) {
    return false;
  }
  std::unordered_map<std::string, size_t> outputIndex = {};
  for (size_t index = 0; index < graph.size(); ++index) {
    outputIndex[graph[index].output] = index;
  }
  std::unordered_map<std::string, bool> memo = {};
  return inputShowsSource(primitives, graph, outputIndex, &memo, graph.back().output, 0);
}

size_t SVGFilterParser::parseStandardShadow(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                                            const std::vector<Primitive>& graph, size_t index,
                                            const std::string& currentFilterResult,
                                            std::vector<LayerFilter*>& filters,
                                            std::vector<LayerStyle*>& styles) {
  const size_t size = primitives.size();
  if (index >= size || index >= graph.size() || primitives[index] == nullptr) {
    return 0;
  }
  const auto& first = primitives[index];
  std::string alphaResult = {};
  size_t cursor = index;
  if (first->name == "feColorMatrix" && isAlphaExtractMatrix(first) &&
      isShadowSourceInput(graph[index].input, currentFilterResult)) {
    alphaResult = graph[index].output;
    cursor = index + 1;
  } else if ((first->name == "feGaussianBlur" || first->name == "feOffset" ||
              first->name == "feMorphology") &&
             isShadowSourceInput(graph[index].input, currentFilterResult)) {
    alphaResult = graph[index].input;
  } else {
    return 0;
  }

  float offsetX = 0.0f;
  float offsetY = 0.0f;
  float blurX = 0.0f;
  float blurY = 0.0f;
  float spread = 0.0f;
  struct BlurBinding {
    std::shared_ptr<DOMNode> node = nullptr;
    int axis = 0;
  };
  BlurBinding blurBindings[2] = {};
  int blurBindingCount = 0;
  bool hasMorphology = false;
  bool hasBlur = false;
  bool hasOffset = false;
  size_t stageCount = 0;
  std::shared_ptr<DOMNode> offsetNode = nullptr;
  while (cursor < size && cursor < graph.size()) {
    const auto& node = primitives[cursor];
    if (node == nullptr || graph[cursor].input != alphaResult) {
      break;
    }
    if (node->name == "feMorphology") {
      if (hasMorphology) {
        return 0;
      }
      const auto radiusValues = ParseFloatList(context_->getAttribute(node, "radius", "0"));
      if (radiusValues.empty() || !std::isfinite(radiusValues[0]) || radiusValues[0] < 0.0f) {
        return 0;
      }
      const bool erode = context_->getAttribute(node, "operator") == "erode";
      if (radiusValues[0] > 0.0f) {
        spread = erode ? -radiusValues[0] : radiusValues[0];
        hasMorphology = true;
      }
      alphaResult = graph[cursor].output;
      ++cursor;
      ++stageCount;
      continue;
    }
    if (node->name == "feGaussianBlur") {
      if (hasBlur) {
        return 0;
      }
      const SplitBlurProof proof = proveSplitBlurPair(primitives, graph, cursor);
      if (proof.valid) {
        blurX = proof.blurX;
        blurY = proof.blurY;
        blurBindings[0] = {node, proof.firstAxis};
        blurBindings[1] = {primitives[cursor + 1], proof.secondAxis};
        blurBindingCount = 2;
        hasBlur = true;
        alphaResult = graph[cursor + 1].output;
        cursor += 2;
        stageCount += 2;
        continue;
      }
      auto blur = context_->parseFilterBlur(node);
      if (!std::isfinite(blur.first) || !std::isfinite(blur.second) || blur.first < 0.0f ||
          blur.second < 0.0f) {
        return 0;
      }
      blurX = blur.first;
      blurY = blur.second;
      blurBindings[0] = {node, 0};
      blurBindingCount = 1;
      hasBlur = true;
      alphaResult = graph[cursor].output;
      ++cursor;
      ++stageCount;
      continue;
    }
    if (node->name == "feOffset") {
      if (hasOffset) {
        return 0;
      }
      auto offset = context_->parseFilterOffset(node);
      if (!std::isfinite(offset.first) || !std::isfinite(offset.second)) {
        return 0;
      }
      offsetX = offset.first;
      offsetY = offset.second;
      hasOffset = true;
      offsetNode = node;
      alphaResult = graph[cursor].output;
      ++cursor;
      ++stageCount;
      continue;
    }
    break;
  }
  if (stageCount == 0 || cursor >= size || cursor >= graph.size() ||
      primitives[cursor] == nullptr || primitives[cursor]->name != "feFlood") {
    return 0;
  }
  const auto floodNode = primitives[cursor];
  const auto floodResult = graph[cursor].output;
  const float floodOpacity = ParseFloatOr(context_->getAttribute(floodNode, "flood-opacity"), 1.0f);
  if (!std::isfinite(floodOpacity)) {
    return 0;
  }
  Color color = context_->parseColor(context_->getAttribute(floodNode, "flood-color", "black"));
  if (!std::isfinite(color.red) || !std::isfinite(color.green) || !std::isfinite(color.blue) ||
      !std::isfinite(color.alpha)) {
    return 0;
  }
  color.alpha = std::clamp(color.alpha * floodOpacity, 0.0f, 1.0f);
  ++cursor;
  if (cursor >= size || cursor >= graph.size() || primitives[cursor] == nullptr ||
      primitives[cursor]->name != "feComposite") {
    return 0;
  }
  const auto operation = context_->getAttribute(primitives[cursor], "operator", "over");
  if (operation != "in" && operation != "out") {
    return 0;
  }
  const auto& maskGraph = graph[cursor];
  const bool feedsFromFlood = (maskGraph.input == floodResult && maskGraph.input2 == alphaResult) ||
                              (maskGraph.input == alphaResult && maskGraph.input2 == floodResult);
  if (!feedsFromFlood) {
    return 0;
  }
  const bool inner = operation == "out";
  const std::string coloredResult = maskGraph.output;
  ++cursor;
  const size_t consumed = cursor - index;
  const bool shadowOnly = !filterGraphShowsSource(primitives, graph);

  if (hasMorphology) {
    if (inner) {
      auto* style = context_->_document->makeNode<InnerShadowStyle>();
      style->offsetX = offsetX;
      style->offsetY = offsetY;
      style->blurX = blurX;
      style->blurY = blurY;
      style->spread = spread;
      style->color = color;
      styles.push_back(style);
    } else {
      auto* style = context_->_document->makeNode<DropShadowStyle>();
      style->offsetX = offsetX;
      style->offsetY = offsetY;
      style->blurX = blurX;
      style->blurY = blurY;
      style->spread = spread;
      style->color = color;
      style->showBehindLayer = !shadowKnocksOutSource(primitives, graph, cursor, coloredResult);
      styles.push_back(style);
    }
    return consumed;
  }

  LayerFilter* filter = nullptr;
  if (inner) {
    filter = createInnerShadow(offsetX, offsetY, blurX, blurY, color, shadowOnly);
  } else {
    filter = context_->createDropShadow(offsetX, offsetY, blurX, blurY, color, shadowOnly);
  }
  registerFilterAnimationTargets(filter, blurBindings[0].node, blurBindings[0].axis,
                                 blurBindingCount > 1 ? blurBindings[1].node : nullptr,
                                 blurBindingCount > 1 ? blurBindings[1].axis : 0, offsetNode,
                                 floodNode);
  filters.push_back(filter);
  return consumed;
}

bool SVGFilterParser::reachesSourceGraphicMerge(const std::vector<Primitive>& graph,
                                                size_t blurIndex) const {
  if (blurIndex >= graph.size()) {
    return false;
  }
  std::unordered_set<std::string> outputs = {};
  outputs.insert(graph[blurIndex].output);
  bool changed = true;
  while (changed) {
    changed = false;
    for (size_t index = blurIndex + 1; index < graph.size(); ++index) {
      const auto& primitive = graph[index];
      if (outputs.count(primitive.output) != 0) {
        continue;
      }
      bool consumesOutput = false;
      bool mergesSourceGraphic = false;
      if (primitive.node->name == "feMerge") {
        for (auto child = primitive.node->getFirstChild(); child != nullptr;
             child = child->getNextSibling()) {
          if (child->name != "feMergeNode") {
            continue;
          }
          const auto input = context_->getAttribute(child, "in");
          consumesOutput |= outputs.count(input) != 0;
          mergesSourceGraphic |= input == "SourceGraphic";
        }
      } else {
        consumesOutput = outputs.count(primitive.input) != 0 ||
                         (!primitive.input2.empty() && outputs.count(primitive.input2) != 0);
      }
      if (!consumesOutput) {
        continue;
      }
      if (primitive.node->name == "feMerge" && mergesSourceGraphic) {
        return true;
      }
      outputs.insert(primitive.output);
      changed = true;
    }
  }
  return false;
}

size_t SVGFilterParser::parseTexture(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                                     const std::vector<Primitive>& graph, size_t index,
                                     const std::string& currentFilterResult,
                                     std::vector<LayerFilter*>& filters) {
  const auto& displacement = graph[index];
  const auto& input = displacement.input;
  if (input != currentFilterResult) {
    return 0;
  }

  const auto& noiseResult = displacement.input2;
  std::shared_ptr<DOMNode> turbulence;
  for (size_t noiseIndex = 0; noiseIndex < index; ++noiseIndex) {
    if (IsSVGTextureNoiseNode(graph[noiseIndex].node) && graph[noiseIndex].output == noiseResult) {
      turbulence = graph[noiseIndex].node;
    }
  }
  if (!turbulence) {
    return 0;
  }

  auto attributes = ReadSVGTextureFilterAttributes(turbulence, displacement.node, false);
  auto parsed = ParseSVGTextureFilterAttributes(attributes);
  if (!parsed.matched) {
    ReportTextureWarnings(context_->_document, parsed, turbulence, displacement.node);
    return 0;
  }

  bool clipToShape = false;

  size_t consumed = 1;
  std::string displacedResult = displacement.output;
  std::shared_ptr<DOMNode> transfer;
  if (index + consumed < primitives.size() &&
      primitives[index + consumed]->name == "feComponentTransfer" &&
      graph[index + consumed].input == displacedResult) {
    if (!IsIdentityAlphaTransfer(primitives[index + consumed])) {
      return 0;
    }
    transfer = primitives[index + consumed];
    displacedResult = graph[index + consumed].output;
    ++consumed;
  }
  std::shared_ptr<DOMNode> composite;
  if (index + consumed < primitives.size() && primitives[index + consumed]->name == "feComposite" &&
      graph[index + consumed].input == displacedResult) {
    if (context_->getAttribute(primitives[index + consumed], "operator") != "atop" ||
        graph[index + consumed].input2 != input) {
      return 0;
    }
    clipToShape = true;
    composite = primitives[index + consumed];
    ++consumed;
  }

  auto* texture = context_->_document->makeNode<TextureFilter>();
  texture->sizeX = parsed.params.sizeX;
  texture->sizeY = parsed.params.sizeY;
  texture->radius = parsed.params.radius;
  texture->seed = parsed.params.seed;
  texture->clipToShape = clipToShape;
  context_->registerFilterAnimationTarget(texture, turbulence, displacement.node);
  context_->registerFeAnimationTarget(transfer, texture);
  context_->registerFeAnimationTarget(composite, texture);
  ReportTextureWarnings(context_->_document, parsed, turbulence, displacement.node);
  filters.push_back(texture);
  return consumed;
}

size_t SVGFilterParser::parseNoise(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                                   std::vector<LayerFilter*>& filters) {
  std::shared_ptr<DOMNode> turbulence;
  bool hasShadowPrimitive = false;
  bool hasRgbTransfer = false;
  bool hasDensity = false;
  bool hasOpacity = false;
  float density = 0.5f;
  float opacity = 0.0f;
  std::vector<Color> floodColors;

  for (const auto& primitive : primitives) {
    if (!primitive) {
      continue;
    }
    if (primitive->name == "feDisplacementMap") {
      return 0;
    }
    if (primitive->name == "feTurbulence") {
      turbulence = primitive;
    } else if (primitive->name == "feOffset" || primitive->name == "feGaussianBlur" ||
               primitive->name == "feMorphology") {
      hasShadowPrimitive = true;
    } else if (primitive->name == "feFlood") {
      const float floodOpacity =
          ParseFloatOr(context_->getAttribute(primitive, "flood-opacity"), 1.0f);
      if (floodOpacity <= 0.0f) {
        continue;
      }
      auto color = context_->parseColor(context_->getAttribute(primitive, "flood-color", "black"));
      color.alpha = std::clamp(color.alpha * floodOpacity, 0.0f, 1.0f);
      floodColors.push_back(color);
    } else if (primitive->name == "feComponentTransfer") {
      auto child = primitive->getFirstChild();
      while (child) {
        if (child->name == "feFuncR" || child->name == "feFuncG" || child->name == "feFuncB") {
          hasRgbTransfer = true;
        } else if (child->name == "feFuncA") {
          const auto type = context_->getAttribute(child, "type");
          auto values = ParseFloatList(context_->getAttribute(child, "tableValues"));
          if (type == "discrete" && !values.empty() && !hasDensity) {
            size_t visible = 0;
            for (float value : values) {
              if (value > 0.5f) {
                ++visible;
              }
            }
            const float coverage = static_cast<float>(visible) / static_cast<float>(values.size());
            density = NoiseCoverageToDensity(coverage);
            hasDensity = true;
          } else if (type == "table" && values.size() == 2 && !hasOpacity) {
            opacity = std::clamp(values[1], 0.0f, 1.0f);
            hasOpacity = true;
          }
        }
        child = child->getNextSibling();
      }
    } else if (primitive->name == "feColorMatrix" && !hasOpacity) {
      auto values = ParseFloatList(context_->getAttribute(primitive, "values"));
      // Only the exporter's identity-RGB/alpha-opacity matrix carries Multi noise opacity;
      // luminanceToAlpha matrices also have 20 entries but must not zero the opacity.
      if (values.size() >= 19 && values[0] == 1.0f && values[6] == 1.0f && values[12] == 1.0f) {
        opacity = std::clamp(values[18], 0.0f, 1.0f);
        hasOpacity = true;
      }
    }
  }

  if (!turbulence || hasShadowPrimitive) {
    return 0;
  }
  // PAGX noise is always fractal Perlin noise with three octaves and stitched tiling. Both SVG
  // turbulence types, other octave counts and anisotropic base frequencies are approximated.
  const std::string type = context_->getAttribute(turbulence, "type", "turbulence");
  if (type != "fractalNoise" && type != "turbulence") {
    return 0;
  }
  if (floodColors.empty() && !hasRgbTransfer) {
    return 0;
  }

  auto baseFrequency = ParseFloatList(context_->getAttribute(turbulence, "baseFrequency", "0"));
  if (baseFrequency.empty()) {
    return 0;
  }
  const float frequency = baseFrequency[0];
  if (!IsFinitePositive(frequency)) {
    return 0;
  }

  auto* noise = context_->_document->makeNode<NoiseFilter>();
  noise->size = std::clamp(1.0f / frequency, 0.01f, 1000.0f);
  const float seed = ParseFloatOr(context_->getAttribute(turbulence, "seed"), 0.0f);
  noise->seed = std::isfinite(seed) ? seed : 0.0f;
  if (hasDensity) {
    noise->density = density;
  }

  if (floodColors.size() >= 2) {
    noise->mode = NoiseMode::Duo;
    noise->firstColor = floodColors[0];
    noise->secondColor = floodColors[1];
  } else if (hasRgbTransfer) {
    noise->mode = NoiseMode::Multi;
    if (hasOpacity) {
      noise->opacity = opacity;
    }
  } else {
    noise->mode = NoiseMode::Mono;
    noise->color = floodColors[0];
  }

  filters.push_back(noise);
  return primitives.size();
}

}  // namespace pagx
