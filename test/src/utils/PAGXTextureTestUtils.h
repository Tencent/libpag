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
//  license is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. See the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/TextureFilter.h"

namespace pag {

struct TextureTestDocumentOptions {
  int width = 200;
  int height = 200;
  float rectX = 100;
  float rectY = 100;
  float rectWidth = 80;
  float rectHeight = 80;
  float sizeX = 10;
  float sizeY = 10;
  float radius = 4;
  uint32_t seed = 0;
  bool clipToShape = false;
  bool addRect = true;
  bool addFill = true;
  pagx::Color color = {0.2f, 0.4f, 0.8f, 1.0f};
  std::string layerId = {};
  std::string rectId = {};
  std::string textureId = {};
};

struct TextureTestDocument {
  std::shared_ptr<pagx::PAGXDocument> document = nullptr;
  pagx::Layer* layer = nullptr;
  pagx::TextureFilter* texture = nullptr;
};

inline TextureTestDocument MakeTextureTestDocument(const TextureTestDocumentOptions& options = {}) {
  TextureTestDocument result = {};
  result.document = pagx::PAGXDocument::Make(options.width, options.height);
  result.layer = result.document->makeNode<pagx::Layer>(options.layerId);
  result.layer->width = options.width;
  result.layer->height = options.height;
  if (options.addRect) {
    auto* rect = result.document->makeNode<pagx::Rectangle>(options.rectId);
    rect->position = {options.rectX, options.rectY};
    rect->size = {options.rectWidth, options.rectHeight};
    result.layer->contents.push_back(rect);
  }
  if (options.addFill) {
    auto* fill = result.document->makeNode<pagx::Fill>();
    auto* color = result.document->makeNode<pagx::SolidColor>();
    color->color = options.color;
    fill->color = color;
    result.layer->contents.push_back(fill);
  }
  result.texture = result.document->makeNode<pagx::TextureFilter>(options.textureId);
  result.texture->sizeX = options.sizeX;
  result.texture->sizeY = options.sizeY;
  result.texture->radius = options.radius;
  result.texture->seed = options.seed;
  result.texture->clipToShape = options.clipToShape;
  result.layer->filters = {result.texture};
  result.document->layers = {result.layer};
  return result;
}

inline pagx::TextureFilter* FindTextureFilter(pagx::PAGXDocument& document) {
  for (auto& node : document.nodes) {
    if (node->nodeType() == pagx::NodeType::TextureFilter) {
      return static_cast<pagx::TextureFilter*>(node.get());
    }
  }
  return nullptr;
}

inline const pagx::TextureFilter* FindTextureFilter(const pagx::PAGXDocument& document) {
  for (const auto& node : document.nodes) {
    if (node->nodeType() == pagx::NodeType::TextureFilter) {
      return static_cast<const pagx::TextureFilter*>(node.get());
    }
  }
  return nullptr;
}

inline bool HasWarningContaining(const std::vector<std::string>& warnings,
                                 const std::string& text) {
  return std::any_of(warnings.begin(), warnings.end(), [&](const std::string& warning) {
    return warning.find(text) != std::string::npos;
  });
}

inline int CountChangedPixels(const std::vector<uint8_t>& lhs, const std::vector<uint8_t>& rhs) {
  if (lhs.size() != rhs.size() || lhs.size() % 4 != 0) {
    return -1;
  }
  int count = 0;
  for (size_t offset = 0; offset < lhs.size(); offset += 4) {
    if (lhs[offset] != rhs[offset] || lhs[offset + 1] != rhs[offset + 1] ||
        lhs[offset + 2] != rhs[offset + 2] || lhs[offset + 3] != rhs[offset + 3]) {
      count++;
    }
  }
  return count;
}

inline int CountVisiblePixels(const std::vector<uint8_t>& pixels, uint8_t threshold = 8) {
  if (pixels.size() % 4 != 0) {
    return -1;
  }
  int count = 0;
  for (size_t offset = 3; offset < pixels.size(); offset += 4) {
    if (pixels[offset] > threshold) {
      count++;
    }
  }
  return count;
}

}  // namespace pag
