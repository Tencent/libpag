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
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "pagx/html/HTMLTextureFilterRenderer.h"
#include <memory>
#include <unordered_set>
#include <utility>
#include <vector>
#include "pagx/PAGXDocument.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/nodes/BackgroundBlurStyle.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/GlassStyle.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/TextureFilter.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/RasterUtils.h"
#include "pagx/utils/TextureFilterUtils.h"
#include "renderer/LayerBuilder.h"

namespace pagx {

namespace {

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

bool HasEffectiveTextureFilter(const Layer* layer) {
  for (const auto* filter : layer->filters) {
    if (filter == nullptr || filter->nodeType() != NodeType::TextureFilter) {
      continue;
    }
    auto* texture = static_cast<const TextureFilter*>(filter);
    if (!IsTextureFilterIdentity(texture->sizeX, texture->sizeY, texture->radius)) {
      return true;
    }
  }
  return false;
}

bool LayerStylesNeedBackdrop(const Layer* layer) {
  for (const auto* style : layer->styles) {
    if (style == nullptr) {
      continue;
    }
    if (style->nodeType() == NodeType::BackgroundBlurStyle) {
      auto* blur = static_cast<const BackgroundBlurStyle*>(style);
      if ((blur->blurX + blur->blurY) * 0.5f > 0.0f) {
        return true;
      }
    } else if (style->nodeType() == NodeType::GlassStyle) {
      return true;
    }
  }
  return false;
}

bool PrepareTextureFilterBake(const std::vector<Layer*>& layers, int depth,
                              const std::unordered_set<const Layer*>& maskReferenceLayers,
                              std::unordered_set<const Composition*>* activeCompositions,
                              std::unordered_set<const Layer*>* backdropSubtrees,
                              std::vector<const Layer*>* backdropFallbacks, bool* hasBakeCandidate,
                              bool allowBake) {
  if (depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return false;
  }
  bool subtreeNeedsBackdrop = false;
  for (const auto* layer : layers) {
    if (layer == nullptr || !layer->visible) {
      continue;
    }
    bool layerAllowsBake = allowBake && maskReferenceLayers.count(layer) == 0;
    bool layerNeedsBackdrop = LayerStylesNeedBackdrop(layer);
    layerNeedsBackdrop |= PrepareTextureFilterBake(
        layer->children, depth + 1, maskReferenceLayers, activeCompositions, backdropSubtrees,
        backdropFallbacks, hasBakeCandidate, layerAllowsBake);
    auto* composition = layer->composition;
    if (composition != nullptr && activeCompositions->insert(composition).second) {
      layerNeedsBackdrop |= PrepareTextureFilterBake(
          composition->layers, depth + 1, maskReferenceLayers, activeCompositions, backdropSubtrees,
          backdropFallbacks, hasBakeCandidate, layerAllowsBake);
      activeCompositions->erase(composition);
    }
    if (layerNeedsBackdrop) {
      backdropSubtrees->insert(layer);
    }
    if (layerAllowsBake && HasEffectiveTextureFilter(layer)) {
      if (!layerNeedsBackdrop) {
        *hasBakeCandidate = true;
      } else {
        backdropFallbacks->push_back(layer);
      }
    }
    subtreeNeedsBackdrop |= layerNeedsBackdrop;
  }
  return subtreeNeedsBackdrop;
}

// Bake the highest effective TextureFilter in each visible path. A successful parent image already
// contains its descendants, so lower texture layers are visited only when the parent is identity,
// unsupported, or intentionally left on the HTML approximation path.
class TextureLayerBakePass {
 public:
  TextureLayerBakePass(HTMLWriterContext* context, LayerBuildResult* buildResult, float rasterScale,
                       std::unordered_map<const Layer*, BakedTextureLayer>* out,
                       const std::unordered_set<const Layer*>* backdropSubtrees,
                       const std::unordered_set<const Layer*>* maskReferenceLayers)
      : _context(context), _buildResult(buildResult), _rasterScale(rasterScale), _out(out),
        _backdropSubtrees(backdropSubtrees), _maskReferenceLayers(maskReferenceLayers) {
  }

  void run(const std::vector<Layer*>& layers) {
    visitLayers(layers, 0);
  }

 private:
  void visitLayers(const std::vector<Layer*>& layers, int depth) {
    if (depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
      return;
    }
    for (auto* layer : layers) {
      visitLayer(layer, depth);
    }
  }

  void visitLayer(Layer* layer, int depth) {
    if (layer == nullptr || !layer->visible || _out->find(layer) != _out->end() ||
        _maskReferenceLayers->count(layer) != 0) {
      return;
    }
    if (HasEffectiveTextureFilter(layer)) {
      if (_backdropSubtrees->count(layer) == 0 && bake(layer)) {
        return;
      }
    }
    visitLayers(layer->children, depth + 1);
    auto* composition = layer->composition;
    if (composition == nullptr || !_activeCompositions.insert(composition).second) {
      return;
    }
    visitLayers(composition->layers, depth + 1);
    _activeCompositions.erase(composition);
  }

  bool bake(const Layer* layer) {
    auto runtimeLayer = _buildResult->getLayer(layer);
    if (runtimeLayer == nullptr) {
      _context->textureFallbackReasons[layer] = "has no tgfx mapping";
      return false;
    }

    RuntimeLayerStateGuard state(runtimeLayer);
    state.prepareForLocalRender();
    auto bounds = ComputeRasterizedLayerBoundsInSpace(runtimeLayer, runtimeLayer.get());
    auto png = RenderMaskedLayer(&_gpu, _buildResult->root, runtimeLayer, runtimeLayer.get(),
                                 _rasterScale);
    if (bounds.isEmpty() || png == nullptr) {
      _context->textureFallbackReasons[layer] = "could not be rasterized";
      return false;
    }

    BakedTextureLayer baked = {};
    baked.bounds.x = bounds.x();
    baked.bounds.y = bounds.y();
    baked.bounds.width = bounds.width();
    baked.bounds.height = bounds.height();
    if (_context->zipWriter == nullptr) {
      std::string fileName;
      do {
        fileName = "texture_" + std::to_string(_index++) + ".png";
      } while (!_context->claimResourceName(fileName));
      std::string error;
      if (!_context->writeResource(fileName, png->bytes(), png->size(), &error)) {
        _context->textureFallbackReasons[layer] = "PNG could not be written";
        return false;
      }
      baked.imageSrc = _context->staticImgUrlPrefix + fileName;
    } else {
      baked.imageSrc = "data:image/png;base64," + Base64Encode(png->bytes(), png->size());
    }
    (*_out)[layer] = std::move(baked);
    _context->addWarning("HTMLExporter: TextureFilter on layer '" + LayerDescription(layer) +
                         "' was rasterized to preserve native PAGX pixels.");
    return true;
  }

  HTMLWriterContext* _context = nullptr;
  LayerBuildResult* _buildResult = nullptr;
  float _rasterScale = 1.0f;
  std::unordered_map<const Layer*, BakedTextureLayer>* _out = nullptr;
  std::unordered_set<const Composition*> _activeCompositions = {};
  const std::unordered_set<const Layer*>* _backdropSubtrees = nullptr;
  const std::unordered_set<const Layer*>* _maskReferenceLayers = nullptr;
  GPUContext _gpu = {};
  int _index = 0;
};

}  // namespace

void HTMLTextureFilterRenderer::RenderAll(
    PAGXDocument& document, HTMLWriterContext* context, float rasterScale,
    std::unordered_map<const Layer*, BakedTextureLayer>* out) {
  if (context == nullptr || out == nullptr || rasterScale <= 0.0f) {
    return;
  }

  // RenderMaskedLayer isolates a target from the scene backdrop. Mark every layer whose subtree
  // samples that backdrop so the preflight does not build a tgfx tree that cannot be used for an
  // exact bake.
  std::unordered_set<const Layer*> backdropSubtrees = {};
  std::unordered_set<const Composition*> activeCompositions = {};
  std::vector<const Layer*> backdropFallbacks = {};
  bool hasBakeCandidate = false;
  PrepareTextureFilterBake(document.layers, 0, context->maskReferenceLayers, &activeCompositions,
                           &backdropSubtrees, &backdropFallbacks, &hasBakeCandidate, true);
  for (const auto* layer : backdropFallbacks) {
    context->textureFallbackReasons[layer] =
        "has a backdrop-sampling style in its subtree and cannot be isolated";
  }
  if (!hasBakeCandidate) {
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

  TextureLayerBakePass pass(context, &buildResult, rasterScale, out, &backdropSubtrees,
                            &context->maskReferenceLayers);
  pass.run(document.layers);
}

}  // namespace pagx
