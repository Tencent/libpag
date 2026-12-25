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

#pragma once

#include <memory>
#include <vector>
#include "pagx/utils/ImageFormatUtils.h"
#include "rendering/gpu/Devices.h"
#include "tgfx/core/Rect.h"

namespace tgfx {
class Context;
class Data;
class Device;
class Layer;
}  // namespace tgfx

namespace pagx {

class ImagePattern;
class SVGExportBudget;
class GPUContext;

/** Pixel-grid layout computed without allocating a Surface or rounding logical sizes twice. */
struct RasterRegionLayout {
  int sampleWidth = 0;
  int sampleHeight = 0;
  int outputWidth = 0;
  int outputHeight = 0;
  int cropX = 0;
  int cropY = 0;
  double sampleLeft = 0;
  double sampleTop = 0;
};

/** Aligns halo sampling to the replacement pixel grid while retaining fractional logical extents. */
bool ComputeRasterRegionLayout(const tgfx::Rect& replacementRegion,
                               const tgfx::Rect& samplingRegion, float pixelScale, size_t maxEdge,
                               RasterRegionLayout* result);

/** Draws a source-owned tree with its real masks/effects, sampling halo before cropping replacement. */
ResourceResult RenderOwnedLayerRegion(GPUContext* gpu, const std::shared_ptr<tgfx::Layer>& root,
                                      const tgfx::Layer* coordinateSpace,
                                      const tgfx::Rect& replacementRegion,
                                      const tgfx::Rect& samplingRegion,
                                      const tgfx::Rect& sourceViewport, float pixelScale,
                                      const std::shared_ptr<SVGExportBudget>& budget);

/**
 * Controls whether a rasterized target that is also used as another layer's mask remains attached
 * to that owner while it is drawn on its own.
 */
enum class ExternalMaskMode {
  Preserve,
  Release,
};

/**
 * Manages a lazily-created GPU device and context for off-screen rendering.
 * Reuse a single instance across multiple render calls to avoid repeated GL context creation
 * (each Devices::MakeDefault() on the GL backend builds a brand-new GL context, which would make
 * per-pattern bakes in SVG/PPT export repeatedly recompile shaders).
 * The context lock is non-recursive: lockContext()/unlock() pairs must not nest, and callers
 * must not already hold the device's context lock.
 */
class GPUContext {
 public:
  ~GPUContext();

  GPUContext(const GPUContext&) = delete;
  GPUContext& operator=(const GPUContext&) = delete;
  GPUContext() = default;

  tgfx::Context* lockContext();
  void unlock();

 private:
  std::shared_ptr<tgfx::Device> _device = {};
  std::vector<std::unique_ptr<pag::DeviceLockScope>> _lockStack = {};
};

/**
 * Returns the rectangle (in `root`'s coordinate space) that the rasterization helpers below use
 * as both the surface size and the on-slide placement of a baked layer. This is the layer's
 * tight global bounds intersected with the layer's own scrollRect (mapped to `root`) when one is
 * present, so callers and renderers agree on a single, scrollRect-clipped extent. Returns an
 * empty rect when the intersection is empty.
 */
tgfx::Rect ComputeRasterizedLayerBounds(const std::shared_ptr<tgfx::Layer>& root,
                                        const std::shared_ptr<tgfx::Layer>& targetLayer);

/**
 * Generalised version of ComputeRasterizedLayerBounds that resolves the bounds in an arbitrary
 * coordinate space (e.g. the target layer's parent for the SVG `<image>` placement path) instead
 * of the document root. Pass nullptr for `coordinateSpace` to use the layer's own world space.
 * Like the root-based variant, the bounds are intersected with the layer's own scrollRect window
 * (mapped to the same coordinate space) when present, so the rasterized PNG and the `<image>`
 * placement agree on a single scrollRect-clipped extent. Returns an empty rect when the
 * intersection is empty.
 */
tgfx::Rect ComputeRasterizedLayerBoundsInSpace(const std::shared_ptr<tgfx::Layer>& targetLayer,
                                               const tgfx::Layer* coordinateSpace);

/**
 * Rasterizes a tgfx layer (including any masks) to a PNG-encoded Data object. `pixelScale` is the
 * ratio of the desired output pixel density to the layer's logical coordinate space (e.g. 2.0 for
 * 2x density). The encoded PNG has dimensions ceil(logicalSize * pixelScale); callers keep using
 * the logical bounds when placing the PNG so that consumers scale it back up on display.
 * The target is composited through a temporary parent in the exporter-owned tree, applying its
 * matrix, alpha, mask and scrollRect once. The original parent and child order are restored.
 * A scrollRect clips and sizes the output to its visible window in `root`'s coordinates.
 * Returns nullptr if the layer has zero bounds or rasterization fails.
 */
std::shared_ptr<tgfx::Data> RenderMaskedLayer(GPUContext* gpu,
                                              const std::shared_ptr<tgfx::Layer>& root,
                                              const std::shared_ptr<tgfx::Layer>& targetLayer,
                                              float pixelScale);

/**
 * Rasterizes a tgfx layer (including any masks) to a PNG-encoded Data object using a custom
 * coordinate space for both the surface sizing (via the target layer's AABB in that space) and
 * the orientation of the rendered pixels. Pass the target layer's parent as
 * `targetCoordinateSpace` when the PNG is nested inside a group whose transform already matches
 * the parent's coordinate space (e.g. SVG `<image>` emitted inside a parent `<g transform=...>`).
 * Passing nullptr falls back to using `root` as the coordinate space. Like the 4-arg overload,
 * the layer's own scrollRect is auto-applied to both the bounds (so the PNG is sized to the
 * visible window) and the canvas (so pixels outside the window are clipped) — the SVG path can
 * therefore place the resulting `<image>` without an extra `clip-path` wrapper.
 * This overload remains the coordinate-space convenience path used by internal callers such as
 * PAGXUtilsTest; it is not an obsolete wrapper. Production exporters that must place the PNG from
 * precomputed integer bounds use the bounds overload below.
 * Returns nullptr if the layer has zero bounds or rasterization fails.
 */
std::shared_ptr<tgfx::Data> RenderMaskedLayer(GPUContext* gpu,
                                              const std::shared_ptr<tgfx::Layer>& root,
                                              const std::shared_ptr<tgfx::Layer>& targetLayer,
                                              const tgfx::Layer* targetCoordinateSpace,
                                              float pixelScale);

/**
 * Rasterizes a tgfx layer into the supplied logical bounds. The bounds must already be aligned to
 * integer logical pixels; the encoded PNG then has dimensions ceil(bounds.size * pixelScale) and
 * callers can place it at the same integer logical bounds without resampling.
 */
std::shared_ptr<tgfx::Data> RenderMaskedLayer(GPUContext* gpu,
                                              const std::shared_ptr<tgfx::Layer>& root,
                                              const std::shared_ptr<tgfx::Layer>& targetLayer,
                                              const tgfx::Layer* targetCoordinateSpace,
                                              const tgfx::Rect& bounds, float pixelScale);

/**
 * Bounds-based overload that can temporarily release an external mask owner. Use Release only
 * when the target itself is being rasterized as a mask source; the default Preserve behavior keeps
 * the target attached for normal layer baking.
 */
std::shared_ptr<tgfx::Data> RenderMaskedLayer(GPUContext* gpu,
                                              const std::shared_ptr<tgfx::Layer>& root,
                                              const std::shared_ptr<tgfx::Layer>& targetLayer,
                                              const tgfx::Layer* targetCoordinateSpace,
                                              const tgfx::Rect& bounds, float pixelScale,
                                              ExternalMaskMode externalMaskMode);

/**
 * Rasterizes the full scene rooted at `root`, clipped to `clipBounds` and placed at `bounds`, to
 * a PNG-encoded Data object. Unlike RenderMaskedLayer (which draws only the target against an
 * empty canvas), this renders every layer from `root` downward so that backdrop pixels
 * participate in the composite. Use when the target layer's visual result depends on pixels
 * drawn below it — e.g. a non-Normal `Layer.blendMode` that must blend against the backdrop.
 * `bounds` must already be aligned to integer logical pixels; `clipBounds` is the exact scene-space
 * clip (normally the unrounded bounds that `bounds` was rounded out from), so the padding introduced
 * by integer alignment stays transparent instead of re-compositing the backdrop.
 * Returns nullptr if the target has zero bounds or rasterization fails.
 */
std::shared_ptr<tgfx::Data> RenderLayerCompositeWithBackdrop(
    GPUContext* gpu, const std::shared_ptr<tgfx::Layer>& root,
    const std::shared_ptr<tgfx::Layer>& targetLayer, const tgfx::Rect& bounds,
    const tgfx::Rect& clipBounds, float pixelScale);

/**
 * Rasterizes the resolved pattern with runtime sampling and fit semantics into outputBounds.
 * innerBounds defines the geometry fit in the same coordinate space; pixelScale sets pixel density.
 * context must be locked. Invalid inputs and allocation/readback failures remain distinct states.
 */
ResourceResult RenderTiledPattern(tgfx::Context* context, const ImagePattern* pattern,
                                  const ResourceResult& resource, const tgfx::Rect& innerBounds,
                                  const tgfx::Rect& outputBounds, float pixelScale,
                                  const ImageResourceLimits& limits);

}  // namespace pagx
