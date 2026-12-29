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

#include "pagx/html/HTMLPlusDarkerRenderer.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <unordered_set>
#include <vector>
#include "base/utils/MathUtil.h"
#include "pagx/HTMLD2COptions.h"
#include "pagx/PAGXDocument.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/nodes/Layer.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ExporterUtils.h"
#include "renderer/LayerBuilder.h"
#include "rendering/gpu/Devices.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Matrix.h"
#include "tgfx/core/Pixmap.h"
#include "tgfx/layers/DisplayList.h"

namespace pagx {

using pag::FloatNearlyZero;

namespace {

// Rejects layers whose semantics the feImage+arithmetic filter cannot express faithfully. These
// fall back to the existing mix-blend-mode: darken approximation.
bool CanHandle(const Layer* layer) {
  if (!layer->filters.empty()) {
    return false;
  }
  if (layer->mask != nullptr) {
    return false;
  }
  if (layer->hasScrollRect) {
    return false;
  }
  if (HasLayer3DTransform(layer)) {
    return false;
  }
  // Only pure translation is supported; rotation/scale/skew would require transforming the filter
  // region into the target coordinate system.
  const auto& m = layer->matrix;
  if (!FloatNearlyZero(m.a - 1.0f) || !FloatNearlyZero(m.d - 1.0f) || !FloatNearlyZero(m.b) ||
      !FloatNearlyZero(m.c)) {
    return false;
  }
  return true;
}

// LayerBuilder builds the whole document, including layers outside the chosen frame.
bool CyclicReferences(const PAGXDocument& document) {
  std::unordered_set<const Layer*> visited, active;
  std::function<bool(const Layer*)> visit = [&](const Layer* layer) {
    if (!layer || visited.count(layer)) return false;
    if (!active.insert(layer).second) return true;
    const auto hasCycle = [&](const auto& layers) {
      return std::any_of(layers.begin(), layers.end(), visit);
    };
    if (hasCycle(layer->children) || (layer->composition && hasCycle(layer->composition->layers)) ||
        (layer->externalDoc && hasCycle(layer->externalDoc->layers)))
      return true;
    active.erase(layer);
    visited.insert(layer);
    return false;
  };
  return std::any_of(document.layers.begin(), document.layers.end(), visit);
}

bool RenderCroppedBackdrop(const std::shared_ptr<tgfx::Layer>& layer, tgfx::Context* ctx, float bx,
                           float by, float bw, float bh, float rasterScale,
                           std::shared_ptr<tgfx::Data>* outEncoded) {
  if (bw <= 0 || bh <= 0) {
    return false;
  }
  int pxW = static_cast<int>(std::ceil(bw * rasterScale));
  int pxH = static_cast<int>(std::ceil(bh * rasterScale));
  if (pxW <= 0 || pxH <= 0) {
    return false;
  }
  // Apply (scale by rasterScale) composed with (translate by -bx,-by). Order matters: we want
  // the world-space point (bx, by) to land at Surface pixel (0, 0), then scale up.
  tgfx::Matrix transform = tgfx::Matrix::MakeScale(rasterScale);
  transform.preTranslate(-bx, -by);

  auto surface = tgfx::Surface::Make(ctx, pxW, pxH);
  if (!surface) {
    return false;
  }
  tgfx::DisplayList displayList;
  auto crop = tgfx::Layer::Make();
  crop->setMatrix(transform);
  crop->addChild(layer);
  displayList.root()->addChild(crop);
  displayList.render(surface.get(), false);

  tgfx::Bitmap bitmap(pxW, pxH, false, false);
  if (bitmap.isEmpty()) {
    return false;
  }
  tgfx::Pixmap pixmap(bitmap);
  if (!surface->readPixels(pixmap.info(), pixmap.writablePixels())) {
    return false;
  }
  auto encoded = tgfx::ImageCodec::Encode(pixmap, tgfx::EncodedFormat::PNG, 100);
  if (!encoded) {
    return false;
  }
  *outEncoded = encoded;
  return true;
}

}  // namespace

void HTMLPlusDarkerRenderer::RenderAll(PAGXDocument& doc, HTMLWriterContext* ctx) {
  struct Candidate {
    const Layer* layer;
    std::vector<const Layer*> path;
    bool compatible;
  };
  std::vector<Candidate> candidates;
  std::vector<const Layer*> path;
  std::unordered_set<const Layer*> active;
  std::function<void(const Layer*, bool)> collect = [&](const Layer* l, bool compatible) {
    if (!l || !l->visible || !active.insert(l).second) return;
    if (l->blendMode == BlendMode::PlusDarker)
      candidates.push_back({l, path, compatible && CanHandle(l)});
    compatible = compatible && CanHandle(l) && l->alpha == 1 &&
                 std::all_of(l->styles.begin(), l->styles.end(),
                             [](const LayerStyle* s) {
                               return s->nodeType() == NodeType::DropShadowStyle &&
                                      s->blendMode == BlendMode::Normal;
                             }) &&
                 l->blendMode == BlendMode::Normal && !HasForegroundPainter(l->contents);
    if (l->composition) {
      path.push_back(l);
      for (auto* c : l->composition->layers) collect(c, compatible);
      path.pop_back();
    }
    for (auto* c : l->children) collect(c, compatible);
    active.erase(l);
  };
  if (ctx->pageRoot) collect(ctx->pageRoot, true);
  else
    for (auto* layer : doc.layers) collect(layer, true);
  if (candidates.empty()) return;
  auto warn = [&](const Layer* l, const char* reason) {
    if (ctx->report)
      ctx->report->diagnostics.push_back("PlusDarker fallback: " + l->id + " (" + reason + ")");
  };
  if (CyclicReferences(doc)) {
    for (auto& c : candidates) warn(c.layer, "cyclic layer reference");
    return;
  }
  pag::DeviceLockScope deviceLock;
  if (!deviceLock) {
    for (auto& c : candidates) warn(c.layer, "render device unavailable");
    return;
  }
  LayerBuilder::LayerInstanceMap instances;
  auto page = LayerBuilder::Build(&doc, &instances);
  if (!page) return;
  if (ctx->pageRoot) {
    const auto& roots = instances[ctx->pageRoot];
    if (roots.empty()) return;
    page = roots.front();
    page->removeFromParent();
    page->setMatrix(tgfx::Matrix::I());
  }
  size_t idx = 0;
  for (auto& c : candidates) {
    if (!c.compatible) {
      warn(c.layer, "dependent ancestor or transform");
      continue;
    }
    // Match the complete chain of composition instances inside this page.
    std::shared_ptr<tgfx::Layer> target;
    for (const auto& copy : instances[c.layer]) {
      size_t remaining = c.path.size();
      auto* ancestor = copy.get();
      while (ancestor) {
        if (remaining) {
          const auto& owners = instances[c.path[remaining - 1]];
          if (std::any_of(owners.begin(), owners.end(),
                          [&](auto& p) { return p.get() == ancestor; }))
            --remaining;
        }
        if (ancestor == page.get()) break;
        ancestor = ancestor->parent();
      }
      if (ancestor == page.get() && remaining == 0) {
        target = copy;
        break;
      }
    }
    if (!target) {
      warn(c.layer, "unresolved instance");
      continue;
    }
    auto relative = target->getRelativeMatrix(page.get());
    if (!relative.isTranslate()) {
      warn(c.layer, "transformed backdrop");
      continue;
    }
    auto bounds = c.layer->layoutBounds();
    float bx = relative.getTranslateX(), by = relative.getTranslateY();
    float bw = bounds.width, bh = bounds.height;
    if (bw <= 0 || bh <= 0) continue;
    struct Visibility {
      std::vector<tgfx::Layer*> hidden;
      void hide(tgfx::Layer* l) {
        if (l->visible()) {
          l->setVisible(false);
          hidden.push_back(l);
        }
      }
      ~Visibility() {
        for (auto* l : hidden) l->setVisible(true);
      }
    } visibility;
    visibility.hide(target.get());
    for (auto* child = target.get(); child != page.get();) {
      auto* parent = child->parent();
      if (!parent) break;
      const auto& children = parent->children();
      auto it =
          std::find_if(children.begin(), children.end(), [&](auto& p) { return p.get() == child; });
      for (; it != children.end(); ++it)
        if (it->get() != child) visibility.hide(it->get());
      child = parent;
    }
    std::string fileName = "pd_" + std::to_string(idx) + ".png";
    std::shared_ptr<tgfx::Data> encoded;
    if (!RenderCroppedBackdrop(page, deviceLock.context(), bx, by, bw, bh, ctx->rasterScale,
                               &encoded)) {
      warn(c.layer, "backdrop render failed");
      continue;
    }

    // The HTML consumes backdropDataURL (base64); the pd_N.png file is written
    // only on the legacy ToHTML path so the on-disk layout stays unchanged.
    if (ctx->zipWriter == nullptr) {
      std::string error;
      if (!ctx->writeResource(fileName, encoded->bytes(), encoded->size(), &error)) {
        // Match the legacy behavior: a failed backdrop write drops this entry so
        // the caller falls back to the mix-blend-mode approximation.
        continue;
      }
    }

    PlusDarkerBackdrop entry;
    entry.filterId =
        (ctx->scope.empty() ? "" : ctx->scope + "-") + "pagx_pd_" + std::to_string(idx);
    entry.backdropDataURL =
        "data:image/png;base64," + Base64Encode(encoded->bytes(), encoded->size());
    entry.cropLeft = bx;
    entry.cropTop = by;
    entry.cropWidth = bw;
    entry.cropHeight = bh;
    auto key = c.path;
    key.push_back(c.layer);
    ctx->plusDarkerBackdrops.emplace(std::move(key), std::move(entry));
    idx++;
  }
}

}  // namespace pagx
