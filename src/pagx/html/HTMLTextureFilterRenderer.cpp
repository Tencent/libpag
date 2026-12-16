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
#include "pagx/nodes/ColorSource.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/GlassStyle.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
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
        _blendMode(layer->blendMode()), _visible(layer->visible()) {
  }

  ~RuntimeLayerStateGuard() {
    if (_clearedScrollRect) {
      _layer->setScrollRect(_scrollRect);
    }
    _layer->setMatrix3D(_matrix);
    _layer->setAlpha(_alpha);
    _layer->setBlendMode(_blendMode);
    _layer->setVisible(_visible);
  }

  void prepareForLocalRender() {
    _layer->setMatrix3D(tgfx::Matrix3D::I());
    _layer->setAlpha(1.0f);
    _layer->setBlendMode(tgfx::BlendMode::SrcOver);
    _layer->setVisible(true);
  }

  void prepareForMaskRender() {
    _scrollRect = _layer->scrollRect();
    if (!_scrollRect.isEmpty()) {
      _layer->setScrollRect(tgfx::Rect::MakeEmpty());
      _clearedScrollRect = true;
    }
    _layer->setMatrix3D(tgfx::Matrix3D::I());
    _layer->setBlendMode(tgfx::BlendMode::SrcOver);
    _layer->setVisible(true);
  }

 private:
  std::shared_ptr<tgfx::Layer> _layer;
  tgfx::Matrix3D _matrix;
  float _alpha = 1.0f;
  tgfx::BlendMode _blendMode = tgfx::BlendMode::SrcOver;
  bool _visible = true;
  tgfx::Rect _scrollRect = {};
  bool _clearedScrollRect = false;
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

bool IsVisibleForTextureBake(const Layer* layer, const HTMLWriterContext& context) {
  return layer->visible || context.animation.visibleLayers.count(layer) != 0;
}

bool ContainsAnimatedElement(const Element* element,
                             const std::unordered_set<const Node*>& animatedNodes, int depth) {
  if (element == nullptr || depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return false;
  }
  if (animatedNodes.count(element) != 0) {
    return true;
  }
  switch (element->nodeType()) {
    case NodeType::Fill: {
      auto* fill = static_cast<const Fill*>(element);
      if (fill->color == nullptr) {
        return false;
      }
      if (animatedNodes.count(fill->color) != 0) {
        return true;
      }
      if (fill->color->nodeType() == NodeType::ImagePattern) {
        auto* pattern = static_cast<const ImagePattern*>(fill->color);
        return pattern->image != nullptr && animatedNodes.count(pattern->image) != 0;
      }
      if (fill->color->nodeType() == NodeType::LinearGradient ||
          fill->color->nodeType() == NodeType::RadialGradient ||
          fill->color->nodeType() == NodeType::ConicGradient ||
          fill->color->nodeType() == NodeType::DiamondGradient) {
        auto* gradient = static_cast<const Gradient*>(fill->color);
        for (const auto* stop : gradient->colorStops) {
          if (stop != nullptr && animatedNodes.count(stop) != 0) {
            return true;
          }
        }
      }
      return false;
    }
    case NodeType::Stroke: {
      auto* stroke = static_cast<const Stroke*>(element);
      if (stroke->color == nullptr) {
        return false;
      }
      if (animatedNodes.count(stroke->color) != 0) {
        return true;
      }
      if (stroke->color->nodeType() == NodeType::ImagePattern) {
        auto* pattern = static_cast<const ImagePattern*>(stroke->color);
        return pattern->image != nullptr && animatedNodes.count(pattern->image) != 0;
      }
      if (stroke->color->nodeType() == NodeType::LinearGradient ||
          stroke->color->nodeType() == NodeType::RadialGradient ||
          stroke->color->nodeType() == NodeType::ConicGradient ||
          stroke->color->nodeType() == NodeType::DiamondGradient) {
        auto* gradient = static_cast<const Gradient*>(stroke->color);
        for (const auto* stop : gradient->colorStops) {
          if (stop != nullptr && animatedNodes.count(stop) != 0) {
            return true;
          }
        }
      }
      return false;
    }
    case NodeType::Group:
    case NodeType::TextBox: {
      auto* group = static_cast<const Group*>(element);
      for (const auto* child : group->elements) {
        if (ContainsAnimatedElement(child, animatedNodes, depth + 1)) {
          return true;
        }
      }
      return false;
    }
    case NodeType::TextModifier: {
      auto* modifier = static_cast<const TextModifier*>(element);
      for (const auto* selector : modifier->selectors) {
        if (selector != nullptr && animatedNodes.count(selector) != 0) {
          return true;
        }
      }
      return false;
    }
    case NodeType::TextPath: {
      auto* textPath = static_cast<const TextPath*>(element);
      return textPath->path != nullptr && animatedNodes.count(textPath->path) != 0;
    }
    default:
      return false;
  }
}

bool LayerNeedsLiveAnimation(const Layer* layer, const HTMLWriterContext& context,
                             bool allowOuterLayerAnimation, int depth,
                             std::unordered_set<const Layer*>* visitedLayers) {
  if (layer == nullptr || depth >= HTMLWriterContext::MAX_RECURSION_DEPTH ||
      !visitedLayers->insert(layer).second) {
    return false;
  }
  const auto& animation = context.animation;
  if (allowOuterLayerAnimation) {
    if (animation.textureBakeUnsafeNodes.count(layer) != 0) {
      return true;
    }
  } else if (animation.textureBakeAnimatedNodes.count(layer) != 0) {
    return true;
  }
  for (const auto* filter : layer->filters) {
    if (filter != nullptr && animation.textureBakeAnimatedNodes.count(filter) != 0) {
      return true;
    }
  }
  for (const auto* style : layer->styles) {
    if (style != nullptr && animation.textureBakeAnimatedNodes.count(style) != 0) {
      return true;
    }
  }
  for (const auto* element : layer->contents) {
    if (ContainsAnimatedElement(element, animation.textureBakeAnimatedNodes, depth + 1)) {
      return true;
    }
  }
  if (layer->mask != nullptr &&
      LayerNeedsLiveAnimation(layer->mask, context, false, depth + 1, visitedLayers)) {
    return true;
  }
  for (const auto* child : layer->children) {
    if (LayerNeedsLiveAnimation(child, context, false, depth + 1, visitedLayers)) {
      return true;
    }
  }
  if (layer->composition != nullptr) {
    for (const auto* child : layer->composition->layers) {
      if (LayerNeedsLiveAnimation(child, context, false, depth + 1, visitedLayers)) {
        return true;
      }
    }
  }
  return false;
}

bool LayerNeedsLiveAnimation(const Layer* layer, const HTMLWriterContext& context,
                             bool allowOuterLayerAnimation) {
  std::unordered_set<const Layer*> visitedLayers = {};
  return LayerNeedsLiveAnimation(layer, context, allowOuterLayerAnimation, 0, &visitedLayers);
}

void CollectAnimatedTextureLayersInLayers(
    const std::vector<Layer*>& layers, HTMLWriterContext* context,
    std::unordered_set<const Composition*>& activeCompositions, int depth) {
  if (depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return;
  }
  for (const auto* layer : layers) {
    if (layer == nullptr) {
      continue;
    }
    if (HasEffectiveTextureFilter(layer) && LayerNeedsLiveAnimation(layer, *context, true)) {
      context->animation.textureBakeAnimatedLayers.insert(layer);
    }
    CollectAnimatedTextureLayersInLayers(layer->children, context, activeCompositions, depth + 1);
    auto* composition = layer->composition;
    if (composition != nullptr && activeCompositions.insert(composition).second) {
      CollectAnimatedTextureLayersInLayers(composition->layers, context, activeCompositions,
                                           depth + 1);
      activeCompositions.erase(composition);
    }
  }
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

void CollectMaskTextureBakeCandidates(const std::vector<Layer*>& layers,
                                      const std::unordered_set<const Layer*>& maskReferenceLayers,
                                      std::unordered_set<const Composition*>* activeCompositions,
                                      std::unordered_set<const Layer*>* maskBakeCandidates,
                                      int depth) {
  if (depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return;
  }
  for (const auto* layer : layers) {
    if (layer == nullptr) {
      continue;
    }
    if (layer->mask != nullptr && layer->maskType != MaskType::Contour &&
        maskReferenceLayers.count(layer->mask) != 0 && HasEffectiveTextureFilter(layer->mask)) {
      maskBakeCandidates->insert(layer->mask);
    }
    CollectMaskTextureBakeCandidates(layer->children, maskReferenceLayers, activeCompositions,
                                     maskBakeCandidates, depth + 1);
    auto* composition = layer->composition;
    if (composition != nullptr && activeCompositions->insert(composition).second) {
      CollectMaskTextureBakeCandidates(composition->layers, maskReferenceLayers, activeCompositions,
                                       maskBakeCandidates, depth + 1);
      activeCompositions->erase(composition);
    }
  }
}

bool PrepareTextureFilterBake(const std::vector<Layer*>& layers, int depth,
                              HTMLWriterContext* context,
                              const std::unordered_set<const Layer*>& maskReferenceLayers,
                              const std::unordered_set<const Layer*>& maskBakeCandidates,
                              std::unordered_set<const Composition*>* activeCompositions,
                              std::unordered_set<const Layer*>* backdropSubtrees,
                              std::vector<const Layer*>* backdropFallbacks, bool* hasBakeCandidate,
                              bool allowBake) {
  if (depth >= HTMLWriterContext::MAX_RECURSION_DEPTH) {
    return false;
  }
  bool subtreeNeedsBackdrop = false;
  for (const auto* layer : layers) {
    if (layer == nullptr) {
      continue;
    }
    bool isMaskCandidate = maskBakeCandidates.count(layer) != 0;
    if (!IsVisibleForTextureBake(layer, *context) && !isMaskCandidate) {
      continue;
    }
    bool isMaskReference = maskReferenceLayers.count(layer) != 0;
    bool layerAllowsBake = allowBake && (!isMaskReference || isMaskCandidate);
    bool sharedMaskBlocksBake = context->sharedMaskSubtrees.count(layer) != 0;
    bool layerNeedsBackdrop = LayerStylesNeedBackdrop(layer);
    layerNeedsBackdrop |= PrepareTextureFilterBake(
        layer->children, depth + 1, context, maskReferenceLayers, maskBakeCandidates,
        activeCompositions, backdropSubtrees, backdropFallbacks, hasBakeCandidate, layerAllowsBake);
    auto* composition = layer->composition;
    if (composition != nullptr && activeCompositions->insert(composition).second) {
      layerNeedsBackdrop |=
          PrepareTextureFilterBake(composition->layers, depth + 1, context, maskReferenceLayers,
                                   maskBakeCandidates, activeCompositions, backdropSubtrees,
                                   backdropFallbacks, hasBakeCandidate, layerAllowsBake);
      activeCompositions->erase(composition);
    }
    if (layerNeedsBackdrop) {
      backdropSubtrees->insert(layer);
    }
    if (sharedMaskBlocksBake &&
        (isMaskCandidate || (layerAllowsBake && HasEffectiveTextureFilter(layer)))) {
      context->textureFallbackReasons[layer] =
          "shares a mask layer that cannot be isolated for native rasterization";
      context->animation.textureBakeBlockedLayers.insert(layer);
    }
    const bool hasLiveAnimation =
        (isMaskCandidate || (layerAllowsBake && HasEffectiveTextureFilter(layer))) &&
        LayerNeedsLiveAnimation(layer, *context, !isMaskCandidate);
    if (isMaskCandidate) {
      if (sharedMaskBlocksBake) {
        // The shared-mask fallback reason and bake block were recorded above.
      } else if (!layerNeedsBackdrop) {
        if (hasLiveAnimation) {
          context->textureFallbackReasons[layer] =
              "contains an animation that cannot survive mask rasterization";
          context->animation.textureBakeBlockedLayers.insert(layer);
          context->animation.textureBakeAnimatedLayers.insert(layer);
        } else {
          *hasBakeCandidate = true;
        }
      } else {
        backdropFallbacks->push_back(layer);
      }
    } else if (layerAllowsBake && HasEffectiveTextureFilter(layer)) {
      if (sharedMaskBlocksBake) {
        // The shared-mask fallback reason and bake block were recorded above.
      } else if (!layerNeedsBackdrop) {
        if (hasLiveAnimation) {
          context->textureFallbackReasons[layer] =
              "contains an animation that cannot survive layer rasterization";
          context->animation.textureBakeBlockedLayers.insert(layer);
          context->animation.textureBakeAnimatedLayers.insert(layer);
        } else {
          *hasBakeCandidate = true;
        }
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
                       const std::unordered_set<const Layer*>* maskReferenceLayers,
                       const std::unordered_set<const Layer*>* maskBakeCandidates)
      : _context(context), _buildResult(buildResult), _rasterScale(rasterScale), _out(out),
        _backdropSubtrees(backdropSubtrees), _maskReferenceLayers(maskReferenceLayers),
        _maskBakeCandidates(maskBakeCandidates) {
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
    if (layer == nullptr || _out->find(layer) != _out->end()) {
      return;
    }
    bool isMaskCandidate = _maskBakeCandidates->count(layer) != 0;
    if ((!IsVisibleForTextureBake(layer, *_context) && !isMaskCandidate) ||
        (_maskReferenceLayers->count(layer) != 0 && !isMaskCandidate)) {
      return;
    }
    if (isMaskCandidate) {
      if (_backdropSubtrees->count(layer) == 0 &&
          _context->animation.textureBakeBlockedLayers.count(layer) == 0) {
        bake(layer, true);
      }
      return;
    }
    if (_context->animation.textureBakeBlockedLayers.count(layer) == 0 &&
        HasEffectiveTextureFilter(layer)) {
      if (_backdropSubtrees->count(layer) == 0 && bake(layer, false)) {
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

  bool bake(const Layer* layer, bool forMask) {
    auto runtimeLayer = _buildResult->getLayer(layer);
    if (runtimeLayer == nullptr) {
      _context->textureFallbackReasons[layer] = "has no tgfx mapping";
      return false;
    }

    RuntimeLayerStateGuard state(runtimeLayer);
    if (forMask) {
      state.prepareForMaskRender();
    } else {
      state.prepareForLocalRender();
    }
    auto bounds = ComputeRasterizedLayerBoundsInSpace(runtimeLayer, runtimeLayer.get());
    if (bounds.isEmpty()) {
      _context->textureFallbackReasons[layer] = "could not be rasterized";
      return false;
    }
    bounds.roundOut();
    auto png = RenderMaskedLayer(&_gpu, _buildResult->root, runtimeLayer, runtimeLayer.get(),
                                 bounds, _rasterScale,
                                 forMask ? ExternalMaskMode::Release : ExternalMaskMode::Preserve);
    if (png == nullptr) {
      _context->textureFallbackReasons[layer] = "could not be rasterized";
      return false;
    }

    BakedTextureLayer baked = {};
    baked.bounds.x = bounds.x();
    baked.bounds.y = bounds.y();
    baked.bounds.width = bounds.width();
    baked.bounds.height = bounds.height();
    if (forMask) {
      baked.imageSrc = "data:image/png;base64," + Base64Encode(png->bytes(), png->size());
    } else if (_context->zipWriter == nullptr) {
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
    _context->addWarning("HTMLExporter: warning: TextureFilter on layer '" +
                         LayerDescription(layer) +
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
  const std::unordered_set<const Layer*>* _maskBakeCandidates = nullptr;
  GPUContext _gpu = {};
  int _index = 0;
};

}  // namespace

void HTMLTextureFilterRenderer::CollectAnimatedTextureLayers(const PAGXDocument& document,
                                                             HTMLWriterContext* context) {
  if (context == nullptr) {
    return;
  }
  std::unordered_set<const Composition*> activeCompositions = {};
  CollectAnimatedTextureLayersInLayers(document.layers, context, activeCompositions, 0);
}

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
  std::unordered_set<const Layer*> maskBakeCandidates = {};
  std::unordered_set<const Composition*> activeCompositions = {};
  std::vector<const Layer*> backdropFallbacks = {};
  bool hasBakeCandidate = false;
  CollectMaskTextureBakeCandidates(document.layers, context->maskReferenceLayers,
                                   &activeCompositions, &maskBakeCandidates, 0);
  PrepareTextureFilterBake(document.layers, 0, context, context->maskReferenceLayers,
                           maskBakeCandidates, &activeCompositions, &backdropSubtrees,
                           &backdropFallbacks, &hasBakeCandidate, true);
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
        "HTMLExporter: warning: failed to build the tgfx layer tree for TextureFilter "
        "rasterization; using the HTML feTurbulence approximation.");
    return;
  }

  TextureLayerBakePass pass(context, &buildResult, rasterScale, out, &backdropSubtrees,
                            &context->maskReferenceLayers, &maskBakeCandidates);
  pass.run(document.layers);
}

}  // namespace pagx
