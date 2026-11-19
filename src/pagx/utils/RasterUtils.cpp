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

#include "pagx/utils/RasterUtils.h"
#include <cmath>
#include <vector>
#include "base/utils/Log.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/types/TileMode.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "renderer/ToTGFX.h"
#include "rendering/gpu/Devices.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/Canvas.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/Image.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Paint.h"
#include "tgfx/core/Pixmap.h"
#include "tgfx/core/Shader.h"
#include "tgfx/core/Surface.h"
#include "tgfx/layers/DisplayList.h"
#include "tgfx/layers/vectors/ImagePattern.h"

namespace pagx {

// Shared tail for off-screen render helpers: reads the surface contents into a
// tightly packed pixmap and encodes it as PNG. Returns nullptr if the backing
// bitmap could not be allocated or the surface read failed.
static std::shared_ptr<tgfx::Data> EncodeSurfaceToPNG(const std::shared_ptr<tgfx::Surface>& surface,
                                                      int width, int height) {
  tgfx::Bitmap bitmap(width, height, false, false);
  if (bitmap.isEmpty()) {
    return nullptr;
  }
  tgfx::Pixmap pixmap(bitmap);
  if (!surface->readPixels(pixmap.info(), pixmap.writablePixels())) {
    return nullptr;
  }
  return tgfx::ImageCodec::Encode(pixmap, tgfx::EncodedFormat::PNG, 100);
}

// Common skeleton shared by every off-screen GPU render path in this file.
// Validates the requested size, allocates a Surface at `width * pixelScale` by
// `height * pixelScale` pixels, pre-applies a matching scale on the Canvas so
// that drawer commands can stay in the caller's logical coordinate space, then
// encodes the surface as PNG. The encoded PNG is the scaled pixel size — the
// caller is responsible for placing it at the original logical extent so that
// the consumer stretches the higher-density bitmap back over the same visible
// area. `Drawer` must be callable as `drawer(tgfx::Canvas*)`; named functors
// defined below supply the actual draw logic (the project forbids lambdas).
template <typename Drawer>
static std::shared_ptr<tgfx::Data> RenderToPNG(tgfx::Context* context, int width, int height,
                                               float pixelScale, Drawer drawer) {
  if (width <= 0 || height <= 0 || pixelScale <= 0.0f) {
    return nullptr;
  }
  // Compute in double and cap the pixel dimensions: an extreme transform (e.g. a 1e7 scale) would
  // otherwise overflow the int conversion or attempt a boundless allocation. The caller's vector
  // fallback keeps the layer vector output.
  double pixelWidthD = std::ceil(static_cast<double>(width) * pixelScale);
  double pixelHeightD = std::ceil(static_cast<double>(height) * pixelScale);
  constexpr double MAX_BAKE_PIXELS_PER_SIDE = 8192.0;
  if (pixelWidthD > MAX_BAKE_PIXELS_PER_SIDE || pixelHeightD > MAX_BAKE_PIXELS_PER_SIDE) {
    LOGE("RasterUtils: bake size %.0fx%.0f exceeds the %d px limit, keeping vector output.",
         pixelWidthD, pixelHeightD, static_cast<int>(MAX_BAKE_PIXELS_PER_SIDE));
    return nullptr;
  }
  int pixelWidth = static_cast<int>(pixelWidthD);
  int pixelHeight = static_cast<int>(pixelHeightD);
  if (pixelWidth <= 0 || pixelHeight <= 0) {
    return nullptr;
  }
  auto surface = tgfx::Surface::Make(context, pixelWidth, pixelHeight);
  if (surface == nullptr) {
    return nullptr;
  }
  auto* canvas = surface->getCanvas();
  canvas->scale(pixelScale, pixelScale);
  drawer(canvas);
  return EncodeSurfaceToPNG(surface, pixelWidth, pixelHeight);
}

namespace {

// Inserts a content-free parent in the exporter-owned tree so normal child compositing applies
// the target's transform, alpha, mask and scrollRect exactly once. The original tree is restored
// before returning to the exporter.
class RasterLayerParent {
 public:
  explicit RasterLayerParent(const std::shared_ptr<tgfx::Layer>& target)
      : target(target), parent(target->parent()), wrapper(tgfx::Layer::Make()) {
    if (parent != nullptr) {
      parent->replaceChild(target, wrapper);
    }
    wrapper->addChild(target);
  }

  ~RasterLayerParent() {
    if (parent != nullptr) {
      parent->replaceChild(wrapper, target);
    } else {
      target->removeFromParent();
    }
  }

  std::shared_ptr<tgfx::Layer> layer() const {
    return wrapper;
  }

 private:
  std::shared_ptr<tgfx::Layer> target;
  tgfx::Layer* parent = nullptr;
  std::shared_ptr<tgfx::Layer> wrapper;
};

struct MaskedLayerDrawer {
  const std::shared_ptr<tgfx::Layer>& root;
  const std::shared_ptr<tgfx::Layer>& targetLayer;
  const tgfx::Layer* coordinateSpace;
  const tgfx::Rect& bounds;

  void operator()(tgfx::Canvas* canvas) const {
    canvas->translate(-bounds.left, -bounds.top);
    if (targetLayer == root) {
      root->draw(canvas);
      return;
    }
    RasterLayerParent parent(targetLayer);
    auto wrapper = parent.layer();
    canvas->concat(wrapper->getRelativeMatrix(coordinateSpace));
    wrapper->draw(canvas);
  }
};

// Hides every layer that the BackdropCompositeDrawer must NOT bake into the PNG, restoring the
// original visibility flags on destruction. The drawer needs the target layer's backdrop (i.e.
// the pixels of layers drawn before it under the same root) but must exclude the target's later-
// drawn siblings as well as anything painted on top of the target itself — otherwise the bake
// captures content that the surrounding writeLayer recursion will also emit natively, producing
// duplicated / overlapping output.
//
// The mask is built by walking the chain root -> ... -> targetLayer's parent. At each ancestor,
// every child whose draw order is at-or-after the next link in the chain is hidden. The target
// itself is excluded from the hide set because the drawer still needs to paint it on top of the
// backdrop (that is, after all, the whole point of the backdrop composite).
class BackdropSiblingMask {
 public:
  BackdropSiblingMask(const std::shared_ptr<tgfx::Layer>& root,
                      const std::shared_ptr<tgfx::Layer>& targetLayer) {
    if (!root || !targetLayer || root.get() == targetLayer.get()) {
      return;
    }
    std::vector<tgfx::Layer*> chain;
    for (auto* current = targetLayer.get(); current != nullptr; current = current->parent()) {
      chain.push_back(current);
      if (current == root.get()) {
        break;
      }
    }
    if (chain.empty() || chain.back() != root.get()) {
      // targetLayer is not a descendant of root; defensive bail-out.
      return;
    }
    for (size_t i = chain.size() - 1; i > 0; --i) {
      auto* ancestor = chain[i];
      auto* nextInChain = chain[i - 1];
      bool seenChainLink = false;
      for (const auto& child : ancestor->children()) {
        if (child.get() == nextInChain) {
          seenChainLink = true;
          continue;
        }
        if (!seenChainLink) {
          continue;
        }
        if (!child->visible()) {
          continue;
        }
        _hidden.push_back(child);
        child->setVisible(false);
      }
    }
  }

  ~BackdropSiblingMask() {
    for (const auto& layer : _hidden) {
      layer->setVisible(true);
    }
  }

  BackdropSiblingMask(const BackdropSiblingMask&) = delete;
  BackdropSiblingMask& operator=(const BackdropSiblingMask&) = delete;

 private:
  std::vector<std::shared_ptr<tgfx::Layer>> _hidden;
};

// Draws the entire scene from `root` downward into the off-screen canvas,
// clipped to the target layer's global bounds. Used when the target layer's
// visual result depends on the backdrop pixels below it — e.g. a non-Normal
// `Layer.blendMode`, which the tgfx renderer composites against whatever has
// already been drawn underneath. Drawing only the target against an empty
// canvas (as MaskedLayerDrawer does) would blend it with transparent-black
// and lose the intended composite; drawing `root` with a clip preserves it.
//
// `targetLayer` is the layer whose composite is being baked. The caller must arrange (via
// BackdropSiblingMask) for any ancestor sibling drawn AFTER the target chain to be invisible
// before this drawer runs, so the PNG only contains the backdrop + target instead of the
// surrounding native content the writer will emit separately.
struct BackdropCompositeDrawer {
  const std::shared_ptr<tgfx::Layer>& root;
  const tgfx::Rect& globalBounds;
  void operator()(tgfx::Canvas* canvas) const {
    canvas->translate(-globalBounds.left, -globalBounds.top);
    canvas->clipRect(globalBounds);
    root->draw(canvas);
  }
};

}  // namespace

GPUContext::~GPUContext() = default;

tgfx::Context* GPUContext::lockContext() {
  // Cache the device across sequential rasterizations so creating a new GL context for each
  // asset does not repeatedly discard the shader and resource caches.
  if (_device == nullptr) {
    _device = pag::Devices::MakeDefault();
    if (_device == nullptr) {
      return nullptr;
    }
  }
  auto scope = std::make_unique<pag::DeviceLockScope>(_device);
  if (!*scope) {
    return nullptr;
  }
  auto* context = scope->context();
  _lockStack.push_back(std::move(scope));
  return context;
}

void GPUContext::unlock() {
  if (!_lockStack.empty()) {
    _lockStack.pop_back();
  }
}

tgfx::Rect ComputeRasterizedLayerBoundsInSpace(const std::shared_ptr<tgfx::Layer>& targetLayer,
                                               const tgfx::Layer* coordinateSpace) {
  auto bounds = targetLayer->getBounds(coordinateSpace, true);
  // A huge or non-finite extent (e.g. from an extreme matrix3D scale) would overflow the int
  // conversions below; reject it before any of that, so the callers keep the vector output.
  constexpr float MAX_BAKE_LOGICAL_DIMENSION = 1.0e8f;
  if (!std::isfinite(bounds.width()) || !std::isfinite(bounds.height()) ||
      bounds.width() > MAX_BAKE_LOGICAL_DIMENSION || bounds.height() > MAX_BAKE_LOGICAL_DIMENSION) {
    LOGE("RasterUtils: bake bounds %.0fx%.0f are not renderable, keeping vector output.",
         static_cast<double>(bounds.width()), static_cast<double>(bounds.height()));
    return tgfx::Rect::MakeEmpty();
  }
  auto scrollRect = targetLayer->scrollRect();
  if (!scrollRect.isEmpty()) {
    // getRelativeMatrix already folds in scrollRect's preTranslate (see tgfx
    // Layer::getMatrixWithScrollRect), so mapping the scrollRect through it
    // yields the visible window in the target coordinate space regardless of
    // the layer's matrix or scroll offsets. getBounds however does not
    // intersect the layer's own scrollRect with its own bounds (only child
    // scrollRects are intersected during traversal), so we apply the clip here
    // to keep the rasterized extent in sync with what will actually be drawn.
    auto windowInSpace = targetLayer->getRelativeMatrix(coordinateSpace).mapRect(scrollRect);
    if (!bounds.intersect(windowInSpace)) {
      return tgfx::Rect::MakeEmpty();
    }
  }
  return bounds;
}

tgfx::Rect ComputeRasterizedLayerBounds(const std::shared_ptr<tgfx::Layer>& root,
                                        const std::shared_ptr<tgfx::Layer>& targetLayer) {
  return ComputeRasterizedLayerBoundsInSpace(targetLayer, root.get());
}

std::shared_ptr<tgfx::Data> RenderMaskedLayer(GPUContext* gpu,
                                              const std::shared_ptr<tgfx::Layer>& root,
                                              const std::shared_ptr<tgfx::Layer>& targetLayer,
                                              float pixelScale) {
  auto globalBounds = ComputeRasterizedLayerBounds(root, targetLayer);
  if (globalBounds.isEmpty()) {
    return nullptr;
  }
  auto context = gpu->lockContext();
  if (context == nullptr) {
    return nullptr;
  }
  int width = static_cast<int>(ceilf(globalBounds.width()));
  int height = static_cast<int>(ceilf(globalBounds.height()));
  auto result = RenderToPNG(context, width, height, pixelScale,
                            MaskedLayerDrawer{root, targetLayer, root.get(), globalBounds});
  gpu->unlock();
  return result;
}

std::shared_ptr<tgfx::Data> RenderMaskedLayer(GPUContext* gpu,
                                              const std::shared_ptr<tgfx::Layer>& root,
                                              const std::shared_ptr<tgfx::Layer>& targetLayer,
                                              const tgfx::Layer* targetCoordinateSpace,
                                              float pixelScale) {
  auto coordinateSpace = targetCoordinateSpace != nullptr ? targetCoordinateSpace : root.get();
  auto bounds = ComputeRasterizedLayerBoundsInSpace(targetLayer, coordinateSpace);
  if (bounds.isEmpty() || bounds.width() <= 0 || bounds.height() <= 0) {
    return nullptr;
  }
  auto context = gpu->lockContext();
  if (context == nullptr) {
    return nullptr;
  }
  int width = static_cast<int>(ceilf(bounds.width()));
  int height = static_cast<int>(ceilf(bounds.height()));
  auto result = RenderToPNG(context, width, height, pixelScale,
                            MaskedLayerDrawer{root, targetLayer, coordinateSpace, bounds});
  gpu->unlock();
  return result;
}

std::shared_ptr<tgfx::Data> RenderLayerCompositeWithBackdrop(
    GPUContext* gpu, const std::shared_ptr<tgfx::Layer>& root,
    const std::shared_ptr<tgfx::Layer>& targetLayer, float pixelScale) {
  auto globalBounds = ComputeRasterizedLayerBounds(root, targetLayer);
  if (globalBounds.isEmpty()) {
    return nullptr;
  }
  auto context = gpu->lockContext();
  if (context == nullptr) {
    return nullptr;
  }
  int width = static_cast<int>(ceilf(globalBounds.width()));
  int height = static_cast<int>(ceilf(globalBounds.height()));
  // Hide every layer that is drawn after the target along its ancestor chain so the bake captures
  // only the target plus its true backdrop (pixels drawn before it). Without this guard the
  // surrounding writer would re-emit those siblings on top of the PNG, double-painting them.
  BackdropSiblingMask hideMask(root, targetLayer);
  auto result =
      RenderToPNG(context, width, height, pixelScale, BackdropCompositeDrawer{root, globalBounds});
  gpu->unlock();
  return result;
}

static ResourceResult PatternResourceError(ResourceState state, const char* reason) {
  ResourceResult result = {};
  result.state = state;
  result.reason = reason;
  return result;
}

static bool IsFinitePatternRect(const tgfx::Rect& rect) {
  return std::isfinite(rect.left) && std::isfinite(rect.top) && std::isfinite(rect.right) &&
         std::isfinite(rect.bottom) && std::isfinite(rect.width()) && std::isfinite(rect.height());
}

ResourceResult RenderTiledPattern(tgfx::Context* context, const ImagePattern* pattern,
                                  const ResourceResult& resource, const tgfx::Rect& innerBounds,
                                  const tgfx::Rect& outputBounds, float pixelScale,
                                  const ImageResourceLimits& limits) {
  if (pattern == nullptr) {
    return PatternResourceError(ResourceState::Invalid, "Image pattern is unavailable.");
  }
  if (resource.state != ResourceState::Ready) {
    return resource;
  }
  if (resource.decodedImage == nullptr) {
    return PatternResourceError(ResourceState::Invalid, "Image pattern has no resolved pixels.");
  }
  if (!IsFinitePatternRect(innerBounds) || !IsFinitePatternRect(outputBounds) ||
      !std::isfinite(pixelScale) || pixelScale <= 0) {
    return PatternResourceError(ResourceState::Invalid, "Image pattern raster bounds are invalid.");
  }
  if (innerBounds.isEmpty() || outputBounds.isEmpty()) {
    return PatternResourceError(ResourceState::ValidEmpty,
                                "Image pattern raster bounds are empty.");
  }
  auto pixelWidth = std::ceil(static_cast<double>(outputBounds.width()) * pixelScale);
  auto pixelHeight = std::ceil(static_cast<double>(outputBounds.height()) * pixelScale);
  constexpr double MAX_PATTERN_DIMENSION = 8192;
  if (!std::isfinite(pixelWidth) || !std::isfinite(pixelHeight) ||
      pixelWidth > MAX_PATTERN_DIMENSION || pixelHeight > MAX_PATTERN_DIMENSION || pixelWidth < 1 ||
      pixelHeight < 1) {
    return PatternResourceError(ResourceState::Failed,
                                "Image pattern raster dimension limit exceeded.");
  }
  auto width = static_cast<int>(pixelWidth);
  auto height = static_cast<int>(pixelHeight);
  if (!CheckImageResourceBudget(width, height, limits, true)) {
    return PatternResourceError(ResourceState::Failed, "Image pattern raster budget exceeded.");
  }
  auto sourceMatrix = ToTGFX(pattern->matrix);
  tgfx::Matrix inverse = {};
  if (!sourceMatrix.isFinite() || !sourceMatrix.invert(&inverse)) {
    return PatternResourceError(ResourceState::Invalid, "Image pattern matrix is not invertible.");
  }
  if (context == nullptr) {
    return PatternResourceError(ResourceState::Failed,
                                "Image pattern raster needs a locked context.");
  }
  auto textureImage = resource.decodedImage->makeTextureImage(context);
  if (textureImage == nullptr) {
    return PatternResourceError(ResourceState::Failed, "Image pattern context is incompatible.");
  }
  auto sampling = tgfx::SamplingOptions(ToTGFX(pattern->filterMode), ToTGFX(pattern->mipmapMode));
  auto runtimePattern = tgfx::ImagePattern::Make(textureImage, ToTGFX(pattern->tileModeX),
                                                 ToTGFX(pattern->tileModeY), sampling);
  if (runtimePattern == nullptr) {
    return PatternResourceError(ResourceState::Failed, "Image pattern source creation failed.");
  }
  runtimePattern->setMatrix(sourceMatrix);
  runtimePattern->setScaleMode(ToTGFX(pattern->scaleMode));
  auto shader = runtimePattern->getShader();
  if (shader == nullptr) {
    return PatternResourceError(ResourceState::Failed, "Image pattern shader creation failed.");
  }
  if (runtimePattern->fitsToGeometry()) {
    auto fitMatrix = runtimePattern->getFitMatrix(innerBounds);
    if (!fitMatrix.isFinite() || !fitMatrix.invert(&inverse)) {
      return PatternResourceError(ResourceState::Invalid, "Image pattern fit matrix is invalid.");
    }
    shader = shader->makeWithMatrix(fitMatrix);
    if (shader == nullptr) {
      return PatternResourceError(ResourceState::Failed,
                                  "Image pattern fit shader creation failed.");
    }
  }
  auto surface =
      tgfx::Surface::Make(context, width, height, false, 1, false, 0, resource.colorSpace);
  if (surface == nullptr) {
    return PatternResourceError(ResourceState::Failed,
                                "Image pattern raster surface creation failed.");
  }
  auto canvas = surface->getCanvas();
  canvas->scale(pixelScale, pixelScale);
  canvas->translate(-outputBounds.left, -outputBounds.top);
  tgfx::Paint paint;
  paint.setShader(std::move(shader));
  canvas->drawRect(outputBounds, paint);
  return SnapshotSurfaceResource(surface, limits);
}

}  // namespace pagx
