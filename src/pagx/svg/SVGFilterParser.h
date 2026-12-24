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

#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "pagx/svg/SVGParserContext.h"

namespace pagx {

/**
 * Converts an SVG <filter> element into PAGX layer filters and styles. The parser walks the
 * primitive list once; each pattern helper returns the number of primitives it consumed so the
 * main loop never has to duplicate cursor arithmetic.
 */
class SVGFilterParser {
 public:
  explicit SVGFilterParser(SVGParserContext* context);

  bool parse(const std::shared_ptr<DOMNode>& filterElement, std::vector<LayerFilter*>& filters,
             std::vector<LayerStyle*>& styles, ShadowOnlyType* outShadowOnlyType);

 private:
  struct Primitive {
    std::shared_ptr<DOMNode> node = nullptr;
    std::string input = {};
    std::string input2 = {};
    std::string output = {};
  };

  std::vector<Primitive> resolvePrimitives(
      const std::vector<std::shared_ptr<DOMNode>>& primitives) const;
  size_t parseNoise(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                    std::vector<LayerFilter*>& filters);
  size_t parseColorMatrixShadow(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                                size_t index, bool shadowOnly, std::vector<LayerFilter*>& filters);
  size_t parseBlurFirstShadow(const std::vector<std::shared_ptr<DOMNode>>& primitives, size_t index,
                              bool shadowOnly, std::vector<LayerFilter*>& filters);
  size_t parseOffsetShadow(const std::vector<std::shared_ptr<DOMNode>>& primitives, size_t index,
                           bool shadowOnly, std::vector<LayerFilter*>& filters,
                           std::vector<LayerStyle*>& styles);
  size_t parseForegroundBlur(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                             const std::vector<Primitive>& graph, size_t index,
                             bool blurMergesWithSource, const std::string& currentFilterResult,
                             std::vector<LayerFilter*>& filters);
  size_t parseTexture(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                      const std::vector<Primitive>& graph, size_t index,
                      const std::string& currentFilterResult, std::vector<LayerFilter*>& filters);
  size_t parseCurrentResultShadow(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                                  const std::vector<Primitive>& graph, size_t index,
                                  std::vector<LayerFilter*>& filters);
  size_t parseStandardShadow(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                             const std::vector<Primitive>& graph, size_t index,
                             const std::string& currentFilterResult,
                             std::vector<LayerFilter*>& filters, std::vector<LayerStyle*>& styles);
  struct BlurAxisEvidence {
    bool valid = false;
    bool zeroX = false;
    bool zeroY = false;
    float blurX = 0.0f;
    float blurY = 0.0f;
  };
  struct SplitBlurProof {
    bool valid = false;
    float blurX = 0.0f;
    float blurY = 0.0f;
    int firstAxis = 0;
    int secondAxis = 0;
  };
  BlurAxisEvidence readBlurAxisEvidence(const std::shared_ptr<DOMNode>& node) const;
  bool blurOutputHasOtherUse(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                             const std::vector<Primitive>& graph, size_t firstIndex,
                             size_t secondIndex) const;
  SplitBlurProof proveSplitBlurPair(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                                    const std::vector<Primitive>& graph, size_t index) const;
  bool isShadowSourceInput(const std::string& input,
                           const std::string& currentFilterResult) const;
  bool filterGraphShowsSource(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                              const std::vector<Primitive>& graph) const;
  bool primitiveShowsSource(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                            const std::vector<Primitive>& graph,
                            const std::unordered_map<std::string, size_t>& outputIndex,
                            std::unordered_map<std::string, bool>* memo, size_t index,
                            int depth) const;
  bool inputShowsSource(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                        const std::vector<Primitive>& graph,
                        const std::unordered_map<std::string, size_t>& outputIndex,
                        std::unordered_map<std::string, bool>* memo, const std::string& input,
                        int depth) const;
  bool shadowKnocksOutSource(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                             const std::vector<Primitive>& graph, size_t nextIndex,
                             const std::string& coloredOutput) const;

  bool isInnerShadowComposite(const std::shared_ptr<DOMNode>& node) const;
  bool isAlphaExtractMatrix(const std::shared_ptr<DOMNode>& node) const;
  bool isMorphologyInput(const std::shared_ptr<DOMNode>& node, float* spread) const;
  bool isBlendOfSourceGraphic(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                              size_t blendIndex) const;
  bool isOffsetSourceInput(const std::vector<std::shared_ptr<DOMNode>>& primitives,
                           size_t offsetIndex) const;
  bool reachesSourceGraphicMerge(const std::vector<Primitive>& graph, size_t blurIndex) const;

  InnerShadowFilter* createInnerShadow(float offsetX, float offsetY, float blurX, float blurY,
                                       const Color& color, bool shadowOnly);
  void registerFilterAnimationTargets(LayerFilter* filter, const std::shared_ptr<DOMNode>& blurNode,
                                      int blurAxis, const std::shared_ptr<DOMNode>& blurNode2,
                                      int blurAxis2, const std::shared_ptr<DOMNode>& offsetNode,
                                      const std::shared_ptr<DOMNode>& floodNode) const;
  void setFilterBlurAxis(LayerFilter* filter, const std::shared_ptr<DOMNode>& node, int axis) const;

  SVGParserContext* context_ = nullptr;
};

}  // namespace pagx
