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
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>
#include "base/utils/Log.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/types/TileMode.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "pagx/utils/RasterLayerParent.h"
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
// area. `Drawer` must be callable as `bool drawer(tgfx::Canvas*)` and return false on failure.
// Named functors defined below supply the actual draw logic (the project forbids lambdas).
// Logical extents remain fractional until their final pixel conversion.
template <typename Drawer>
static std::shared_ptr<tgfx::Data> RenderToPNG(tgfx::Context* context, double width, double height,
                                               float pixelScale, Drawer drawer) {
  if (context == nullptr || !std::isfinite(width) || !std::isfinite(height) ||
      !std::isfinite(pixelScale) || width <= 0 || height <= 0 || pixelScale <= 0) {
    return nullptr;
  }
  double pixelWidthD = std::ceil(width * pixelScale);
  double pixelHeightD = std::ceil(height * pixelScale);
  constexpr double MAX_BAKE_PIXELS_PER_SIDE = 8192;
  if (!std::isfinite(pixelWidthD) || !std::isfinite(pixelHeightD) ||
      pixelWidthD > MAX_BAKE_PIXELS_PER_SIDE || pixelHeightD > MAX_BAKE_PIXELS_PER_SIDE ||
      pixelWidthD < 1 || pixelHeightD < 1) {
    LOGE("RasterUtils: bake dimensions exceed the finite pixel limit.");
    return nullptr;
  }
  int pixelWidth = static_cast<int>(pixelWidthD);
  int pixelHeight = static_cast<int>(pixelHeightD);
  ImageResourceLimits limits = {};
  if (!CheckImageResourceBudget(pixelWidth, pixelHeight, limits, true)) return nullptr;
  auto surface = tgfx::Surface::Make(context, pixelWidth, pixelHeight);
  if (surface == nullptr) {
    return nullptr;
  }
  auto* canvas = surface->getCanvas();
  canvas->scale(pixelScale, pixelScale);
  if (!drawer(canvas)) {
    return nullptr;
  }
  return EncodeSurfaceToPNG(surface, pixelWidth, pixelHeight);
}

namespace {

struct MaskedLayerDrawer {
  const std::shared_ptr<tgfx::Layer>& root;
  const std::shared_ptr<tgfx::Layer>& targetLayer;
  const tgfx::Layer* coordinateSpace;
  const tgfx::Rect& bounds;
  ExternalMaskMode externalMaskMode;

  bool operator()(tgfx::Canvas* canvas) const {
    canvas->translate(-bounds.left, -bounds.top);
    if (targetLayer == root) {
      root->draw(canvas);
      return true;
    }
    RasterLayerParent parent;
    if (!parent.prepare(root, targetLayer, externalMaskMode == ExternalMaskMode::Release)) {
      return false;
    }
    const auto& wrapper = parent.layer();
    canvas->concat(wrapper->getRelativeMatrix(coordinateSpace));
    wrapper->draw(canvas);
    return true;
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
  const tgfx::Rect& surfaceBounds;
  const tgfx::Rect& clipBounds;

  bool operator()(tgfx::Canvas* canvas) const {
    canvas->save();
    canvas->translate(-surfaceBounds.left, -surfaceBounds.top);
    canvas->clipRect(clipBounds);
    root->draw(canvas);
    canvas->restore();
    return true;
  }
};

// Fills the entire canvas with a pre-built image shader to rasterize a tiled
// pattern into a PNG tile.
struct TiledPatternDrawer {
  std::shared_ptr<tgfx::Shader> shader;
  int width;
  int height;
  bool operator()(tgfx::Canvas* canvas) const {
    tgfx::Paint paint;
    paint.setShader(shader);
    canvas->drawRect(tgfx::Rect::MakeWH(width, height), paint);
    return true;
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
  constexpr float MAX_BAKE_LOGICAL_DIMENSION = 1.0e8f;
  if (!std::isfinite(bounds.left) || !std::isfinite(bounds.top) || !std::isfinite(bounds.right) ||
      !std::isfinite(bounds.bottom) || !std::isfinite(bounds.width()) ||
      !std::isfinite(bounds.height()) || bounds.width() > MAX_BAKE_LOGICAL_DIMENSION ||
      bounds.height() > MAX_BAKE_LOGICAL_DIMENSION) {
    LOGE("RasterUtils: bake bounds %.0fx%.0f are not renderable.",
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
  double width = globalBounds.width();
  double height = globalBounds.height();
  auto result = RenderToPNG(
      context, width, height, pixelScale,
      MaskedLayerDrawer{root, targetLayer, root.get(), globalBounds, ExternalMaskMode::Preserve});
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
  return RenderMaskedLayer(gpu, root, targetLayer, coordinateSpace, bounds, pixelScale);
}

std::shared_ptr<tgfx::Data> RenderMaskedLayer(GPUContext* gpu,
                                              const std::shared_ptr<tgfx::Layer>& root,
                                              const std::shared_ptr<tgfx::Layer>& targetLayer,
                                              const tgfx::Layer* targetCoordinateSpace,
                                              const tgfx::Rect& bounds, float pixelScale) {
  return RenderMaskedLayer(gpu, root, targetLayer, targetCoordinateSpace, bounds, pixelScale,
                           ExternalMaskMode::Preserve);
}

std::shared_ptr<tgfx::Data> RenderMaskedLayer(GPUContext* gpu,
                                              const std::shared_ptr<tgfx::Layer>& root,
                                              const std::shared_ptr<tgfx::Layer>& targetLayer,
                                              const tgfx::Layer* targetCoordinateSpace,
                                              const tgfx::Rect& bounds, float pixelScale,
                                              ExternalMaskMode externalMaskMode) {
  if (bounds.isEmpty() || bounds.width() <= 0 || bounds.height() <= 0) {
    return nullptr;
  }
  auto coordinateSpace = targetCoordinateSpace != nullptr ? targetCoordinateSpace : root.get();
  auto context = gpu->lockContext();
  if (context == nullptr) {
    return nullptr;
  }
  double width = bounds.width();
  double height = bounds.height();
  auto result =
      RenderToPNG(context, width, height, pixelScale,
                  MaskedLayerDrawer{root, targetLayer, coordinateSpace, bounds, externalMaskMode});
  gpu->unlock();
  return result;
}

std::shared_ptr<tgfx::Data> RenderLayerCompositeWithBackdrop(
    GPUContext* gpu, const std::shared_ptr<tgfx::Layer>& root,
    const std::shared_ptr<tgfx::Layer>& targetLayer, const tgfx::Rect& bounds,
    const tgfx::Rect& clipBounds, float pixelScale) {
  if (bounds.isEmpty() || bounds.width() <= 0 || bounds.height() <= 0) {
    return nullptr;
  }
  auto context = gpu->lockContext();
  if (context == nullptr) {
    return nullptr;
  }
  double width = bounds.width();
  double height = bounds.height();
  // Hide every layer that is drawn after the target along its ancestor chain so the bake captures
  // only the target plus its true backdrop (pixels drawn before it). Without this guard the
  // surrounding writer would re-emit those siblings on top of the PNG, double-painting them.
  BackdropSiblingMask hideMask(root, targetLayer);
  auto result = RenderToPNG(context, width, height, pixelScale,
                            BackdropCompositeDrawer{root, bounds, clipBounds});
  gpu->unlock();
  return result;
}

static bool FiniteRasterRect(const tgfx::Rect& rect) {
  return std::isfinite(rect.left) && std::isfinite(rect.top) && std::isfinite(rect.right) &&
         std::isfinite(rect.bottom) && std::isfinite(rect.width()) && std::isfinite(rect.height());
}

bool ComputeRasterRegionLayout(const tgfx::Rect& replacementRegion,
                               const tgfx::Rect& samplingRegion, float pixelScale, size_t maxEdge,
                               RasterRegionLayout* result) {
  if (result == nullptr || !FiniteRasterRect(replacementRegion) ||
      !FiniteRasterRect(samplingRegion) || replacementRegion.isEmpty() ||
      samplingRegion.isEmpty() || !std::isfinite(pixelScale) || pixelScale <= 0 || maxEdge == 0 ||
      samplingRegion.left > replacementRegion.left || samplingRegion.top > replacementRegion.top ||
      samplingRegion.right < replacementRegion.right ||
      samplingRegion.bottom < replacementRegion.bottom)
    return false;
  const auto outputWidth = std::ceil(static_cast<double>(replacementRegion.width()) * pixelScale);
  const auto outputHeight = std::ceil(static_cast<double>(replacementRegion.height()) * pixelScale);
  const auto left =
      std::floor((static_cast<double>(samplingRegion.left) - replacementRegion.left) * pixelScale);
  const auto top =
      std::floor((static_cast<double>(samplingRegion.top) - replacementRegion.top) * pixelScale);
  const auto right =
      std::ceil((static_cast<double>(samplingRegion.right) - replacementRegion.left) * pixelScale);
  const auto bottom =
      std::ceil((static_cast<double>(samplingRegion.bottom) - replacementRegion.top) * pixelScale);
  const auto sampleWidth = right - left, sampleHeight = bottom - top;
  const auto limit =
      static_cast<double>(std::min(maxEdge, static_cast<size_t>(std::numeric_limits<int>::max())));
  if (!std::isfinite(sampleWidth) || !std::isfinite(sampleHeight) || !std::isfinite(outputWidth) ||
      !std::isfinite(outputHeight) || sampleWidth < 1 || sampleHeight < 1 || outputWidth < 1 ||
      outputHeight < 1 || sampleWidth > limit || sampleHeight > limit || outputWidth > limit ||
      outputHeight > limit || left > 0 || top > 0 || -left + outputWidth > sampleWidth ||
      -top + outputHeight > sampleHeight)
    return false;
  RasterRegionLayout layout = {};
  layout.sampleWidth = static_cast<int>(sampleWidth);
  layout.sampleHeight = static_cast<int>(sampleHeight);
  layout.outputWidth = static_cast<int>(outputWidth);
  layout.outputHeight = static_cast<int>(outputHeight);
  layout.cropX = static_cast<int>(-left);
  layout.cropY = static_cast<int>(-top);
  layout.sampleLeft = replacementRegion.left + left / pixelScale;
  layout.sampleTop = replacementRegion.top + top / pixelScale;
  if (!std::isfinite(layout.sampleLeft) || !std::isfinite(layout.sampleTop) ||
      std::fabs(layout.sampleLeft) > std::numeric_limits<float>::max() ||
      std::fabs(layout.sampleTop) > std::numeric_limits<float>::max())
    return false;
  *result = layout;
  return true;
}

static ResourceResult RasterRegionError(ResourceState state, const std::string& reason,
                                        const std::shared_ptr<SVGExportBudget>& budget) {
  ResourceResult result = {};
  result.state = state;
  result.reason = reason;
  if (budget != nullptr && state == ResourceState::Failed) budget->reject(reason);
  return result;
}

ResourceResult RenderOwnedLayerRegion(GPUContext* gpu, const std::shared_ptr<tgfx::Layer>& root,
                                      const tgfx::Layer* coordinateSpace,
                                      const tgfx::Rect& replacementRegion,
                                      const tgfx::Rect& samplingRegion,
                                      const tgfx::Rect& sourceViewport, float pixelScale,
                                      const std::shared_ptr<SVGExportBudget>& budget) {
  if (root == nullptr || gpu == nullptr || budget == nullptr || budget->failed()) {
    return RasterRegionError(ResourceState::Failed,
                             "Closed raster source or budget is unavailable.", budget);
  }
  if (!FiniteRasterRect(replacementRegion) || !FiniteRasterRect(samplingRegion) ||
      !FiniteRasterRect(sourceViewport)) {
    return RasterRegionError(ResourceState::Failed, "Closed raster coverage is non-finite.",
                             budget);
  }
  if (replacementRegion.isEmpty()) {
    return RasterRegionError(ResourceState::ValidEmpty, "Closed raster replacement is empty.",
                             budget);
  }
  RasterRegionLayout layout = {};
  if (!ComputeRasterRegionLayout(replacementRegion, samplingRegion, pixelScale,
                                 budget->limits.maxRasterEdge, &layout)) {
    return RasterRegionError(ResourceState::Failed,
                             "Closed raster grid exceeds its finite dimension limit.", budget);
  }
  if (static_cast<size_t>(layout.sampleWidth) >
          std::numeric_limits<size_t>::max() / static_cast<size_t>(layout.sampleHeight) ||
      static_cast<size_t>(layout.outputWidth) >
          std::numeric_limits<size_t>::max() / static_cast<size_t>(layout.outputHeight)) {
    return RasterRegionError(ResourceState::Failed, "Closed raster pixel reservation overflows.",
                             budget);
  }
  const auto samplePixels =
      static_cast<size_t>(layout.sampleWidth) * static_cast<size_t>(layout.sampleHeight);
  const auto outputPixels =
      static_cast<size_t>(layout.outputWidth) * static_cast<size_t>(layout.outputHeight);
  size_t pngBound = 0;
  if (!GetImagePNGEncodingBound(layout.outputWidth, layout.outputHeight, &pngBound) ||
      !budget->consume(SVGBudgetKind::RasterPixels, samplePixels) ||
      !budget->consume(SVGBudgetKind::RasterPixels, outputPixels) ||
      !budget->consume(SVGBudgetKind::EncodedBytes, pngBound)) {
    return RasterRegionError(ResourceState::Failed,
                             "Closed raster Surface or PNG reservation failed.", budget);
  }
  auto* context = gpu->lockContext();
  if (context == nullptr) {
    return RasterRegionError(ResourceState::Failed,
                             "Closed raster source needs a locked GPU context.", budget);
  }
  auto surface = tgfx::Surface::Make(context, layout.sampleWidth, layout.sampleHeight);
  if (surface == nullptr) {
    gpu->unlock();
    return RasterRegionError(ResourceState::Failed, "Closed raster Surface creation failed.",
                             budget);
  }
  tgfx::DisplayList displayList = {};
  displayList.setRenderMode(tgfx::RenderMode::Direct);
  displayList.root()->addChild(root);
  tgfx::Matrix coordinateInverse = tgfx::Matrix::I();
  if (coordinateSpace != nullptr &&
      !coordinateSpace->getRelativeMatrix(displayList.root()).invert(&coordinateInverse)) {
    gpu->unlock();
    return RasterRegionError(ResourceState::Failed,
                             "Closed raster coordinate space is not invertible.", budget);
  }
  auto* canvas = surface->getCanvas();
  canvas->scale(pixelScale, pixelScale);
  canvas->translate(static_cast<float>(-layout.sampleLeft), static_cast<float>(-layout.sampleTop));
  canvas->concat(coordinateInverse);
  if (!canvas->getMatrix().isFinite()) {
    gpu->unlock();
    return RasterRegionError(ResourceState::Failed,
                             "Closed raster coordinate transform is non-finite.", budget);
  }
  if (!sourceViewport.isEmpty()) {
    auto matrix = root->getRelativeMatrix(displayList.root());
    if (!matrix.isFinite()) {
      gpu->unlock();
      return RasterRegionError(ResourceState::Failed,
                               "Closed raster viewport transform is non-finite.", budget);
    }
    tgfx::Path viewport = {};
    viewport.addRect(sourceViewport);
    viewport.transform(matrix);
    canvas->clipPath(viewport);
  }
  displayList.root()->draw(canvas);
  if (budget->failed()) {
    gpu->unlock();
    return RasterRegionError(ResourceState::Failed,
                             "Closed raster source preparation exceeded its shared budget.",
                             budget);
  }
  tgfx::Bitmap bitmap(layout.outputWidth, layout.outputHeight, false, false, surface->colorSpace());
  if (bitmap.isEmpty()) {
    gpu->unlock();
    return RasterRegionError(ResourceState::Failed, "Closed raster readback allocation failed.",
                             budget);
  }
  tgfx::Pixmap pixels(bitmap);
  if (!surface->readPixels(pixels.info(), pixels.writablePixels(), layout.cropX, layout.cropY)) {
    gpu->unlock();
    return RasterRegionError(ResourceState::Failed, "Closed raster readback failed.", budget);
  }
  auto encoded = tgfx::ImageCodec::Encode(pixels, tgfx::EncodedFormat::PNG, 100);
  if (encoded == nullptr || encoded->size() > pngBound) {
    gpu->unlock();
    return RasterRegionError(ResourceState::Failed, "Closed raster PNG encoding failed.", budget);
  }
  budget->release(SVGBudgetKind::EncodedBytes, pngBound - encoded->size());
  auto image = tgfx::Image::MakeFrom(bitmap.makeBuffer());
  gpu->unlock();
  if (image == nullptr) {
    return RasterRegionError(ResourceState::Failed,
                             "Closed raster owned pixels could not be retained.", budget);
  }
  ResourceResult result = {};
  result.state = ResourceState::Ready;
  result.encodedData = std::move(encoded);
  result.decodedImage = std::move(image);
  result.width = layout.outputWidth;
  result.height = layout.outputHeight;
  result.colorSpace = bitmap.colorSpace();
  result.mimeType = "image/png";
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
