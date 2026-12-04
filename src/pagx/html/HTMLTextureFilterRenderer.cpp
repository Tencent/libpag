/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2026 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file
//  except in compliance with the License. You may obtain a copy of the License at
//
//      https://opensource.org/licenses/BSD-3-Clause
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/html/HTMLTextureFilterRenderer.h"
#include <algorithm>
#include <memory>
#include <unordered_set>
#include <utility>
#include <vector>
#include "pagx/PAGXDocument.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/TextureFilter.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/RasterUtils.h"
#include "renderer/LayerBuilder.h"

namespace pagx {

namespace {

void CollectTextureLayers(const std::vector<Layer*>& layers,
                          std::unordered_set<const Composition*>* visitedCompositions,
                          std::vector<Layer*>* out) {
  for (auto* layer : layers) {
    if (layer == nullptr || !layer->visible) {
      continue;
    }
    for (const auto* filter : layer->filters) {
      if (filter != nullptr && filter->nodeType() == NodeType::TextureFilter) {
        out->push_back(layer);
        break;
      }
    }
    CollectTextureLayers(layer->children, visitedCompositions, out);
    if (layer->composition != nullptr && visitedCompositions->insert(layer->composition).second) {
      CollectTextureLayers(layer->composition->layers, visitedCompositions, out);
    }
  }
}

class RuntimeLayerStateGuard {
 public:
  explicit RuntimeLayerStateGuard(const std::shared_ptr<tgfx::Layer>& layer)
      : _layer(layer), _matrix(layer->matrix3D()), _alpha(layer->alpha()),
        _blendMode(layer->blendMode()) {
  }

  ~RuntimeLayerStateGuard() {
    _layer->setMatrix3D(_matrix);
    _layer->setAlpha(_alpha);
    _layer->setBlendMode(_blendMode);
  }

  void prepareForLocalRender() {
    _layer->setMatrix3D(tgfx::Matrix3D::I());
    _layer->setAlpha(1.0f);
    _layer->setBlendMode(tgfx::BlendMode::SrcOver);
  }

 private:
  std::shared_ptr<tgfx::Layer> _layer;
  tgfx::Matrix3D _matrix;
  float _alpha = 1.0f;
  tgfx::BlendMode _blendMode = tgfx::BlendMode::SrcOver;
};

std::string LayerDescription(const Layer* layer) {
  return layer != nullptr && !layer->id.empty() ? layer->id : std::string("(unnamed)");
}

}  // namespace

void HTMLTextureFilterRenderer::RenderAll(
    PAGXDocument& document, HTMLWriterContext* context, float rasterScale,
    std::unordered_map<const Layer*, BakedTextureLayer>* out) {
  if (context == nullptr || out == nullptr || rasterScale <= 0.0f) {
    return;
  }
  std::vector<Layer*> candidates = {};
  std::unordered_set<const Composition*> visitedCompositions = {};
  CollectTextureLayers(document.layers, &visitedCompositions, &candidates);
  if (candidates.empty()) {
    return;
  }

  if (context->layerBuildResult == nullptr) {
    context->layerBuildResult =
        std::make_shared<LayerBuildResult>(LayerBuilder::BuildWithMap(&document));
  }
  auto& buildResult = *context->layerBuildResult;
  if (buildResult.root == nullptr) {
    context->addWarning(
        "HTMLExporter: failed to build the tgfx layer tree for TextureFilter "
        "rasterization; using native approximation.");
    return;
  }

  GPUContext gpu;
  int index = 0;
  for (auto* layer : candidates) {
    auto runtimeLayer = buildResult.getLayer(layer);
    if (runtimeLayer == nullptr) {
      context->addWarning("HTMLExporter: TextureFilter layer '" + LayerDescription(layer) +
                          "' has no tgfx mapping; using native approximation.");
      continue;
    }

    RuntimeLayerStateGuard state(runtimeLayer);
    state.prepareForLocalRender();
    auto bounds = ComputeRasterizedLayerBoundsInSpace(runtimeLayer, runtimeLayer.get());
    auto png =
        RenderMaskedLayer(&gpu, buildResult.root, runtimeLayer, runtimeLayer.get(), rasterScale);
    if (bounds.isEmpty() || png == nullptr) {
      context->addWarning("HTMLExporter: TextureFilter layer '" + LayerDescription(layer) +
                          "' could not be rasterized; using native approximation.");
      continue;
    }

    BakedTextureLayer baked = {};
    baked.bounds.x = bounds.x();
    baked.bounds.y = bounds.y();
    baked.bounds.width = bounds.width();
    baked.bounds.height = bounds.height();
    std::string fileName = "texture_" + std::to_string(index++) + ".png";
    if (context->zipWriter == nullptr) {
      std::string error;
      if (!context->writeResource(fileName, png->bytes(), png->size(), &error)) {
        context->addWarning("HTMLExporter: TextureFilter layer '" + LayerDescription(layer) +
                            "' PNG could not be written; using native approximation.");
        continue;
      }
      baked.imageSrc = context->staticImgUrlPrefix + fileName;
    } else {
      baked.imageSrc = "data:image/png;base64," + Base64Encode(png->bytes(), png->size());
    }
    (*out)[layer] = std::move(baked);
    context->addWarning("HTMLExporter: TextureFilter on layer '" + LayerDescription(layer) +
                        "' was rasterized to preserve native PAGX pixels.");
  }
}

}  // namespace pagx
