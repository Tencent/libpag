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

#include "pagx/html/d2c/D2CColorBinding.h"
#include "pagx/html/d2c/D2CConverter.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/utils/ExporterUtils.h"

namespace pagx::d2c {
namespace {
bool TransparentWrapper(const Layer* l) {
  return l->alpha == 1 && l->blendMode == BlendMode::Normal && !l->composition &&
         l->styles.empty() && l->filters.empty() && Metadata(l, "component-id").empty() &&
         !HasLayer3DTransform(l) && BuildLayerMatrix(l).isIdentity();
}
bool LayoutWrapper(const Layer* l) {
  return l->name == "__layout" && l->layout != LayoutMode::None && l->contents.empty() &&
         !l->mask && !l->hasScrollRect && !l->clipToBounds && TransparentWrapper(l);
}
bool ClipWrapper(const Layer* l) {
  return l && l->name == "__clip" && l->mask && l->mask != l && l->contents.empty() &&
         Metadata(l, "node-id").empty() && Metadata(l, "node-type").empty() &&
         TransparentWrapper(l);
}
bool Big(const Layer* l) {
  return l->width >= 320 && l->height >= 320;
}

bool OpaquePaint(const ColorSource* source) {
  if (!source || ColorBinding::Read(source)) return false;
  if (source->nodeType() == NodeType::SolidColor)
    return static_cast<const SolidColor*>(source)->color.alpha == 1;
  if (source->nodeType() != NodeType::LinearGradient &&
      source->nodeType() != NodeType::RadialGradient)
    return false;
  const auto& stops = static_cast<const Gradient*>(source)->colorStops;
  return !ColorBinding::HasBoundStop(static_cast<const Gradient*>(source)) && !stops.empty() &&
         std::all_of(stops.begin(), stops.end(), [](auto* s) { return s && s->color.alpha == 1; });
}

// Return only area for which the actual painter proves full coverage. Layer bounds can
// extend beyond its geometry (including transparent corners, masks and effects).
std::optional<Rect> Cover(const Layer* l) {
  if (l->alpha != 1 || l->blendMode != BlendMode::Normal || l->mask || !l->filters.empty() ||
      !l->styles.empty() || HasLayer3DTransform(l))
    return {};
  auto* source = l;
  if (l->composition && l->contents.empty() && l->composition->layers.size() == 1) {
    source = l->composition->layers.front();
    if (!source || !source->visible || source->alpha != 1 || source->mask ||
        source->hasScrollRect || !source->styles.empty() || !source->filters.empty() ||
        source->blendMode != BlendMode::Normal || !BuildLayerMatrix(source).isIdentity())
      return {};
  }
  if (source->contents.size() != 2 || source->contents[0]->nodeType() != NodeType::Rectangle ||
      source->contents[1]->nodeType() != NodeType::Fill)
    return {};
  auto* rect = static_cast<const Rectangle*>(source->contents[0]);
  auto* fill = static_cast<const Fill*>(source->contents[1]);
  if (l->hasConstraints() || rect->hasConstraints() || rect->roundness != 0 || fill->alpha != 1 ||
      fill->blendMode != BlendMode::Normal || ColorBinding::Read(fill) || !OpaquePaint(fill->color))
    return {};
  auto area = rect->layoutBounds();
  if (l->hasScrollRect) {
    if (l->scrollRect.x != 0 || l->scrollRect.y != 0) return {};
    area = Rect::MakeLTRB(std::max(area.x, 0.f), std::max(area.y, 0.f),
                          std::min(Right(area), Right(l->scrollRect)),
                          std::min(Bottom(area), Bottom(l->scrollRect)));
  }
  if (l->clipToBounds &&
      (!std::isfinite(l->width) || !std::isfinite(l->height) ||
       !Contains({0, 0, l->width, l->height}, area)))
    return {};
  return area;
}

enum class PixelGrid { Aligned, Translated, UnknownScale };

bool PixelAligned(float x) {
  return std::isfinite(x) && x == std::floor(x);
}

// In a fixed pixel grid the outer paint can only guarantee its fully opaque pixels.
// The lower layer can contribute to every pixel touched by its geometry.
bool Covers(const Rect& outer, const Rect& inner, PixelGrid grid) {
  if (grid == PixelGrid::UnknownScale) return false;
  if (grid == PixelGrid::Translated) {
    // A translation can shift the shared grid by any fraction of one CSS pixel.
    return inner.x - outer.x >= 1 && inner.y - outer.y >= 1 &&
           Right(outer) - Right(inner) >= 1 && Bottom(outer) - Bottom(inner) >= 1;
  }
  return std::ceil(outer.x) <= std::floor(inner.x) &&
         std::ceil(outer.y) <= std::floor(inner.y) &&
         std::floor(Right(outer)) >= std::ceil(Right(inner)) &&
         std::floor(Bottom(outer)) >= std::ceil(Bottom(inner));
}
}  // namespace

Converter::Converter(const PAGXDocument& document, const HTMLD2COptions& config, float minScale)
    : doc(document), options(config), minimumScale(minScale) {
  CollectMaskReferenceLayers(doc, &masks);
  std::vector<const Layer*> pending(doc.layers.begin(), doc.layers.end());
  while (!pending.empty()) {
    auto* l = pending.back();
    pending.pop_back();
    if (!l) continue;
    design = design || !Metadata(l, "node-type").empty() || LayoutWrapper(l);
    pending.insert(pending.end(), l->children.begin(), l->children.end());
  }
  staticLayout = doc.animations.empty() && doc.dataBinds.empty() && !doc.viewModel;
  auto recordParents = [&](const Node* parent, const std::vector<Layer*>& children) {
    for (auto* child : children) {
      auto [it, inserted] = sourceParents.emplace(child, parent);
      // A shared layer without an unambiguous parent cannot join a reconstructed sibling run.
      if (!inserted) it->second = child;
    }
  };
  recordParents(nullptr, doc.layers);
  for (auto& n : doc.nodes) {
    auto type = n->nodeType();
    if (type == NodeType::Composition) {
      recordParents(n.get(), static_cast<const Composition*>(n.get())->layers);
      if (doc.isMountedComposition(n.get())) staticLayout = false;
    }
    if (type == NodeType::ViewModel || type == NodeType::Animation || type == NodeType::DataBind ||
        type == NodeType::StateMachine)
      staticLayout = false;
    if (type != NodeType::Layer) continue;
    auto* l = static_cast<const Layer*>(n.get());
    recordParents(l, l->children);
    if (!l->timelines.empty() || l->externalDoc || !l->vmContext.empty()) staticLayout = false;
    if (!l->includeInLayout && Metadata(l, "stack-positioning") == "auto") ++conflicts;
  }
}

bool Converter::visible(const Layer* layer) const {
  return layer && !omitted(layer);
}

const char* Converter::omitted(const Layer* layer) const {
  if (!layer->visible) return "hidden";
  if (layer->alpha <= 0) return "zero-opacity";
  if (masks.count(layer)) return "mask";
  return occluded.count(layer) ? "covered" : nullptr;
}

const Expanded& Converter::expand(const Layer* l) {
  if (auto it = expanded.find(l); it != expanded.end()) return it->second;
  Expanded result;
  result.layout = l->layout != LayoutMode::None ? l : nullptr;
  result.clip = l->hasScrollRect || l->clipToBounds;
  for (auto* c : l->children) {
    if (!visible(c)) {
      if (c && result.layout == l && c->includeInLayout && FlowItem(c)) result.children.push_back({c, true});
      continue;
    }
    if (design && LayoutWrapper(c)) {
      result.layout = c;
      for (auto* g : c->children)
        if (g && (visible(g) || (g->includeInLayout && FlowItem(g)))) result.children.push_back({g, true});
    } else if (design && c->name == "__clip" && !c->mask && TransparentWrapper(c) &&
               (!c->hasScrollRect || (c->scrollRect.x == 0 && c->scrollRect.y == 0)) &&
               (c->hasScrollRect || c->clipToBounds ||
                (c->id.find("__clip") != std::string::npos && !c->children.empty()))) {
      result.clip = true;
      const auto& next = expand(c);
      if (!result.layout) result.layout = next.layout;
      result.children.insert(result.children.end(), next.children.begin(), next.children.end());
    } else
      result.children.push_back({c, l->layout != LayoutMode::None});
  }
  return expanded.emplace(l, std::move(result)).first->second;
}

// Only a fully opaque, untransformed rectangle coinciding with the target can be
// implemented by clipping the target's own border box. Luminance also depends on color.
bool Converter::isBoxMask(const Layer* layer, const Rect& bounds) {
  auto* mask = layer->mask;
  if (!mask || layer->maskType == MaskType::Luminance || !mask->children.empty() ||
      mask->composition || !Translation(placement(mask)) || !Translation(placement(layer)))
    return false;
  auto coverage = Cover(mask);
  return coverage && MapBounds(placement(mask), *coverage) == bounds;
}

void Converter::resetPage() {
  pageRoot.reset();
  occluded.clear();
  candidates.clear();
  coverageNotes.clear();
  expanded.clear();
  bounds.clear();
  extents.clear();
  statistics.clear();
}

void Converter::selectPage(const Layer* root) {
  if (!options.cullOccluded || !staticLayout || (pageRoot && *pageRoot == root)) return;
  resetPage();
  pageRoot = root;
  cull(root);
}

void Converter::cull(const Layer* root) {
  std::unordered_set<const Layer*> marks;
  std::unordered_map<const Layer*, std::optional<Rect>> measured;
  // Compute a proven outer bound for lower siblings. A mask bounds the entire painted
  // subtree even when its enclosed text, strokes or filters extend beyond the viewport.
  std::function<std::optional<Rect>(const Layer*)> painted =
      [&](const Layer* l) -> std::optional<Rect> {
    if (auto it = measured.find(l); it != measured.end()) return it->second;
    measured.emplace(l, std::nullopt);
    if (l->hasConstraints() || !l->styles.empty() || !l->filters.empty() || HasLayer3DTransform(l) ||
        (design && placement(l) != BuildLayerMatrix(l)))
      return {};
    if (l->mask) return measured[l] = painted(l->mask);
    if (l->hasScrollRect)
      return measured[l] =
                 MapBounds(placement(l), {0, 0, l->scrollRect.width, l->scrollRect.height});
    if (l->clipToBounds && std::isfinite(l->width) && std::isfinite(l->height))
      return measured[l] = MapBounds(placement(l), {0, 0, l->width, l->height});
    if (l->composition) return {};
    std::optional<Rect> box;
    auto add = [&](Rect b) {
      if (!box) box = b;
      else
        box = Rect::MakeLTRB(std::min(box->x, b.x), std::min(box->y, b.y),
                             std::max(Right(*box), Right(b)), std::max(Bottom(*box), Bottom(b)));
    };
    for (auto* e : l->contents) {
      if (e->nodeType() == NodeType::Fill) continue;
      auto type = e->nodeType();
      if (type != NodeType::Rectangle && type != NodeType::Ellipse && type != NodeType::Path)
        return {};
      add(LayoutNode::AsLayoutNode(e)->layoutBounds());
    }
    for (auto* c : l->children)
      if (visible(c)) {
        auto b = painted(c);
        if (!b) return {};
        add(*b);
      }
    if (box) measured[l] = MapBounds(placement(l), *box);
    return measured[l];
  };
  std::unordered_map<const Layer*, bool> barriers;
  std::function<bool(const Layer*)> backdrop = [&](const Layer* l) {
    if (auto it = barriers.find(l); it != barriers.end()) return it->second;
    barriers[l] = true;  // Cyclic references are indeterminate.
    if (l->blendMode != BlendMode::Normal ||
        std::any_of(l->styles.begin(), l->styles.end(),
                    [](auto* style) { return style->nodeType() == NodeType::BackgroundBlurStyle; }))
      return true;
    for (auto* child : l->children)
      if (visible(child) && backdrop(child)) return true;
    if (l->composition)
      for (auto* child : l->composition->layers)
        if (visible(child) && backdrop(child)) return true;
    return barriers[l] = false;
  };
  std::unordered_set<const Layer*> maskContents;
  std::vector<const Layer*> pending(masks.begin(), masks.end());
  while (!pending.empty()) {
    auto* l = pending.back();
    pending.pop_back();
    if (!l || !maskContents.insert(l).second) continue;
    pending.insert(pending.end(), l->children.begin(), l->children.end());
    if (l->composition)
      pending.insert(pending.end(), l->composition->layers.begin(), l->composition->layers.end());
  }
  // Placement inside a reused definition is instance-dependent. Never mark a definition
  // as covered using only one instance's transform. Likewise, flow can move an entire stack.
  auto pixelGrid = [&](const Layer* parent) {
    // A responsive host has no declared minimum width. Even a whole design pixel of
    // clearance can become a fraction of one pixel on the screen.
    if (options.fit != HTMLD2CFit::None && minimumScale <= 0) return PixelGrid::UnknownScale;
    auto grid = PixelGrid::Aligned;
    for (auto* l = parent; l;) {
      if (l->hasScrollRect && (!PixelAligned(l->scrollRect.x) || !PixelAligned(l->scrollRect.y)))
        grid = PixelGrid::Translated;
      if (l == root) {
        auto origin = localBounds(l);
        if (!PixelAligned(origin.x) || !PixelAligned(origin.y)) grid = PixelGrid::Translated;
        break;
      }
      auto m = placement(l);
      if (HasLayer3DTransform(l) || (l->hasConstraints() && !LayoutWrapper(l)) ||
          m.a != 1 || m.d != 1 || m.b != 0 || m.c != 0)
        return PixelGrid::UnknownScale;
      if (l->hasConstraints() || !PixelAligned(m.tx) || !PixelAligned(m.ty) ||
          m != BuildLayerMatrix(l))
        grid = PixelGrid::Translated;
      auto* owner = sourceParents.at(l);
      if (!owner) break;
      if (owner == l || owner->nodeType() != NodeType::Layer) return PixelGrid::UnknownScale;
      auto* next = static_cast<const Layer*>(owner);
      if (FlowItem(l) && (next->layout != LayoutMode::None || !Metadata(next, "stack-mode").empty()))
        grid = PixelGrid::Translated;
      l = next;
    }
    return grid;
  };
  std::unordered_map<const Layer*, size_t> retained;
  auto siblings = [&](const std::vector<Layer*>& children, const Layer* l) {
    if (children.size() < 2) return;
    auto grid = pixelGrid(l);
    bool flowParent = l && (l->layout != LayoutMode::None || !Metadata(l, "stack-mode").empty());
    for (size_t j = 1; j < children.size(); ++j) {
      auto* upper = children[j];
      if (!visible(upper) || maskContents.count(upper) || (flowParent && FlowItem(upper))) continue;
      const auto m = placement(upper);
      // Flex may reproduce a design placement in the browser instead of the stored transform.
      if (design && m != BuildLayerMatrix(upper)) continue;
      // Axis-aligned reflections, scales and quarter-turns also preserve rectangular coverage.
      if (!((m.b == 0 && m.c == 0) || (m.a == 0 && m.d == 0))) continue;
      auto cover = Cover(upper);
      if (!cover || cover->isEmpty()) continue;
      auto area = MapBounds(m, *cover);
      Rect clip = {};
      if (l && l->hasScrollRect) clip = l->scrollRect;
      else if (l && l->clipToBounds)
        clip = {0, 0, l->width, l->height};
      bool clipped = clip.width > 0 && clip.height > 0;
      bool coversViewport = clipped && Contains(area, clip);
      // Even a fully opaque background is not a barrier to descendants sampling the backdrop.
      if (backdrop(upper)) {
        if (coversViewport && !upper->children.empty())
          coverageNotes.push_back("kept preceding layers under " + upper->id +
                                  " (backdrop sampling or blend)");
        continue;
      }
      for (size_t i = j; i > 0; --i) {
        auto* lower = children[i - 1];
        if (!visible(lower)) continue;
        if (backdrop(lower)) break;
        if (lower == root || HasInteraction(lower) || sourceParents.at(lower) == lower ||
            maskContents.count(lower) || lower->hasConstraints() || (flowParent && FlowItem(lower)))
          continue;
        const bool boundedPair = options.fit != HTMLD2CFit::None && minimumScale > 0 &&
                                 grid != PixelGrid::UnknownScale && i == j &&
                                 !lower->composition && !upper->composition && !HasInteraction(upper) &&
                                 !lower->mask && !upper->mask;
        // The whole group may extend outside the cover. Defer its individual paints to the
        // final CSS tree, where we can check their positions without changing layout inference.
        if (boundedPair && !lower->children.empty()) {
          candidates.emplace(lower, CoverageCandidate{upper, std::nullopt});
        }
        auto extent = coversViewport ? std::optional<Rect>(clip) : painted(lower);
        if (!extent) continue;
        auto box = *extent;
        if (clipped && !coversViewport) {
          box = Rect::MakeLTRB(std::max(box.x, clip.x), std::max(box.y, clip.y),
                               std::min(Right(box), Right(clip)),
                               std::min(Bottom(box), Bottom(clip)));
        }
        if (box.isEmpty() || !Contains(area, box)) continue;
        if (options.fit == HTMLD2CFit::None && Covers(area, box, grid)) {
          marks.insert(lower);
        } else if (!marks.count(lower) && retained.emplace(lower, coverageNotes.size()).second) {
          if (boundedPair && lower->children.empty() && Cover(lower)) {
            candidates.emplace(lower, CoverageCandidate{upper, coverageNotes.size()});
          }
          std::string reason = options.fit != HTMLD2CFit::None ? "responsive fit"
                               : grid == PixelGrid::UnknownScale ? "ancestor transform"
                                                                 : "fractional edge";
          coverageNotes.push_back("kept " + lower->id + " under " + upper->id + " (" + reason +
                                  ", " + (coversViewport ? "clip " : "paint ") + Number(box.x) +
                                  "," + Number(box.y) + "," + Number(box.width) + "," +
                                  Number(box.height) + ")");
        }
      }
    }
  };
  std::unordered_set<const Layer*> visited;
  // A shared composition does not have one page-space origin. Its instances may be
  // covered as whole siblings, but a mark inside it would affect every occurrence.
  if (root) pending.push_back(root);
  else {
    siblings(doc.layers, nullptr);
    pending.assign(doc.layers.begin(), doc.layers.end());
  }
  while (!pending.empty()) {
    auto* layer = pending.back();
    pending.pop_back();
    if (!visible(layer) || maskContents.count(layer) || !visited.insert(layer).second) continue;
    siblings(layer->children, layer);
    pending.insert(pending.end(), layer->children.begin(), layer->children.end());
  }
  for (auto* layer : marks)
    if (auto it = retained.find(layer); it != retained.end()) coverageNotes[it->second].clear();
  coverageNotes.erase(std::remove(coverageNotes.begin(), coverageNotes.end(), std::string{}),
                      coverageNotes.end());
  occluded = std::move(marks);
}

// Only follow fixed CSS translations. A wrapper can have visible paint of its own even if
// some descendants are covered. Never drop the wrapper or a slot that participates in flow.
void Converter::cullScaled(D2CNode& parent) {
  if (!parent.instances.empty() || !parent.transform.empty() || !parent.blend.empty() ||
      parent.paint.count("filter") || parent.paint.count("backdrop-filter") || parent.boundedColumn)
    return;
  auto fixed = [](const D2CNode& n) {
    const auto& r = n.box;
    if (n.layout && (n.inferred || std::any_of(n.children.begin(), n.children.end(),
                                               [](const auto& child) {
                                                 return child.flow || child.staticAnchor;
                                               })))
      return false;
    return n.source && !n.flow && !n.staticAnchor && !n.backgroundLayer && !n.partialLayerPaint &&
           n.instances.empty() && !n.componentSource && n.component.empty() && !n.inkBounds &&
           n.transform.empty() && n.blend.empty() && !n.semanticContext && n.tag.empty() &&
           !n.source->mask && !n.source->composition && !n.source->hasConstraints() &&
           !HasInteraction(n.source) && !HasLayer3DTransform(n.source) &&
           n.source->filters.empty() && n.source->styles.empty() &&
           n.widthType == Sizing::Fixed && n.heightType == Sizing::Fixed &&
           r.width >= 1 && r.height >= 1 && PixelAligned(r.x) && PixelAligned(r.y) &&
           PixelAligned(r.width) && PixelAligned(r.height);
  };
  // Cover checks the actual source, including all gradient stops and theme bindings. Check
  // the emitted style separately: no rounded corners, outlines, masks or split paint phases.
  auto rectangle = [&](const D2CNode& n) {
    if (n.opacity != 1 || n.paint.size() != 1 || !n.paint.count("background") ||
        n.paint.at("background").empty())
      return false;
    // An explicit layer size may be larger than its painted rectangle.
    auto cover = Cover(n.source);
    return cover && *cover == localBounds(n.source) && cover->width == n.box.width &&
           cover->height == n.box.height;
  };
  auto removeCovered = [&](std::vector<D2CNode>& nodes) {
    nodes.erase(std::remove_if(nodes.begin(), nodes.end(),
                               [&](const auto& n) { return n.source && occluded.count(n.source); }),
                nodes.end());
  };
  auto& nodes = parent.children;
  for (auto& child : nodes)
    if (!child.children.empty()) cullScaled(child);
  for (size_t i = 1; i < nodes.size(); ++i) {
    auto& lower = nodes[i - 1];
    const auto& upper = nodes[i];
    auto it = candidates.find(lower.source);
    if (it == candidates.end() || it->second.upper != upper.source ||
        lower.sourceParent != upper.sourceParent || !fixed(upper) || !rectangle(upper) ||
        (upper.kind != Kind::Shape && upper.kind != Kind::Box))
      continue;
    const auto& note = it->second.note;
    auto visit = [&](auto& self, D2CNode& n, Rect cover) -> void {
      if (!fixed(n)) return;
      const auto& a = n.box;
      if (n.kind == Kind::Box) {
        if (!n.paint.empty() && !rectangle(n)) return;
        cover.x -= a.x;
        cover.y -= a.y;
        // Never mark a shared definition or an instance-expanded paint by source pointer.
        for (auto& child : n.children)
          if (child.sourceParent == n.source) self(self, child, cover);
        removeCovered(n.children);
        return;
      }
      if (n.kind != Kind::Shape || !n.source->children.empty() || !rectangle(n)) return;
      auto inset = std::min({a.x - cover.x, a.y - cover.y, Right(cover) - Right(a),
                             Bottom(cover) - Bottom(a)});
      // Leave one pixel for fractional edge coverage and another for compositing the scaled page.
      if (inset * static_cast<double>(std::min(1.f, minimumScale)) < 2) {
        if (note)
          coverageNotes[*note] += " insufficient raster margin at scale " + Number(minimumScale, 6);
        return;
      }
      occluded.insert(n.source);
      auto message = "covered " + n.sourceId + " under " + upper.sourceId + " (inset " +
                     Number(inset) + ", minimum raster scale " + Number(minimumScale, 6) + ")";
      if (note) coverageNotes[*note] = std::move(message);
      else coverageNotes.push_back(std::move(message));
    };
    visit(visit, lower, upper.box);
  }
  removeCovered(nodes);
}

// A real design layer can also be named __clip. Only an anonymous viewport with a sibling
// mask and an unambiguous owner can inherit that owner's paint or design identity.
const Layer* Converter::clipOwner(const Layer* layer) const {
  auto it = sourceParents.find(layer);
  if (it == sourceParents.end() || !it->second || it->second->nodeType() != NodeType::Layer)
    return nullptr;
  auto* owner = static_cast<const Layer*>(it->second);
  auto mask = sourceParents.find(layer->mask);
  if (owner == layer || owner->composition || !owner->visible || mask == sourceParents.end() ||
      mask->second != owner)
    return nullptr;
  for (auto* sibling : owner->children) {
    if (!sibling || sibling == layer || sibling == layer->mask) continue;
    if (Metadata(sibling, "node-type") == "15" ||
        (!masks.count(sibling) && sibling->visible && sibling->alpha > 0))
      return nullptr;
  }
  return owner;
}

Frame Converter::drawingFrame(const Frame& frame) const {
  auto result = frame;
  if (ClipWrapper(frame.layer)) {
    if (auto* owner = clipOwner(frame.layer)) result.layer = owner;
  }
  return result;
}

const Layer* Converter::sourceRoot(const Layer* root, HTMLD2CFrameReport& report) const {
  // Source traversal may span several wrappers. Never change the selected viewport or
  // re-run occlusion on the expanded metadata scope.
  std::unordered_set<const Layer*> seen;
  while (ClipWrapper(root)) {
    auto* owner = clipOwner(root);
    if (!owner || !seen.insert(root).second) {
      report.diagnostics.push_back("unresolved clip owner: " + root->id);
      break;
    }
    root = owner;
  }
  return root;
}

// Validate only the selected paint graph. A hidden mask or a shared composition can
// still supply geometry, while an unrelated board or unused resource must not block export.
bool Converter::validatePaths(const Layer* root, std::string* error) const {
  std::unordered_set<const Layer*> seen;
  std::unordered_set<const Element*> groups;
  std::vector<const Layer*> layers;
  auto append = [&](const std::vector<Layer*>& children) {
    for (auto* child : children)
      if (visible(child)) layers.push_back(child);
  };
  if (root) layers.push_back(root);
  else append(doc.layers);
  std::vector<const Element*> elements;
  while (!layers.empty()) {
    auto* layer = layers.back();
    layers.pop_back();
    if (!seen.insert(layer).second) continue;
    append(layer->children);
    if (layer->composition) append(layer->composition->layers);
    if (layer->mask) layers.push_back(layer->mask);
    elements.assign(layer->contents.begin(), layer->contents.end());
    while (!elements.empty()) {
      auto* e = elements.back();
      elements.pop_back();
      if (!e) continue;
      auto type = e->nodeType();
      if (type == NodeType::Group || type == NodeType::TextBox) {
        if (!groups.insert(e).second) continue;
        const auto& children = static_cast<const Group*>(e)->elements;
        elements.insert(elements.end(), children.begin(), children.end());
        continue;
      }
      if (type != NodeType::Path && type != NodeType::TextPath) continue;
      auto* path = type == NodeType::Path ? static_cast<const Path*>(e) : nullptr;
      auto* data = path ? path->data : static_cast<const TextPath*>(e)->path;
      if (!data || data->isEmpty()) continue;
      auto finite = [](Point p) { return std::isfinite(p.x) && std::isfinite(p.y); };
      if ((!path || finite(path->position)) &&
          std::all_of(data->points().begin(), data->points().end(), finite))
        continue;
      if (error) {
        auto id = Metadata(layer, "node-id");
        if (id.empty()) id = layer->id.empty() ? layer->name : layer->id;
        *error = "non-finite path coordinate in layer '" + id + "'";
        if (!e->id.empty()) *error += ", path '" + e->id + "'";
        if (e->sourceLine > 0) *error += " at line " + std::to_string(e->sourceLine);
      }
      return false;
    }
  }
  return true;
}

std::vector<Frame> Converter::frames(std::string* error) {
  if (pageRoot) resetPage();
  std::vector<const Layer*> candidates;
  auto level = [&](const std::vector<Layer*>& children) {
    std::vector<const Layer*> out;
    for (auto* l : children)
      if (visible(l)) {
        if (LayoutWrapper(l)) {
          for (auto* c : l->children)
            if (visible(c)) out.push_back(c);
        } else
          out.push_back(l);
      }
    return out;
  };
  if (design) {
    std::unordered_set<const Layer*> seen;
    std::function<void(const std::vector<Layer*>&)> scan = [&](const auto& children) {
      auto nodes = level(children);
      bool marked = std::any_of(nodes.begin(), nodes.end(),
                                [](auto* l) { return Metadata(l, "node-type") == "15"; });
      if (marked)
        for (auto* l : nodes) {
          auto& type = Metadata(l, "node-type");
          if ((type == "15" || (Big(l) && (type == "4" || type == "16"))) && seen.insert(l).second)
            candidates.push_back(l);
        }
      for (auto* l : nodes) scan(l->children);
    };
    scan(doc.layers);
    if (candidates.empty()) {
      auto top = level(doc.layers);
      while (top.size() == 1) {
        auto next = level(top.front()->children);
        if (next.empty() || !std::all_of(next.begin(), next.end(), Big)) break;
        top = std::move(next);
      }
      for (auto* l : top)
        if (Metadata(l, "node-type") != "13") candidates.push_back(l);
    }
  }
  if (candidates.empty() && (!design || std::any_of(doc.layers.begin(), doc.layers.end(),
                                                    [&](auto* l) { return visible(l); })))
    candidates.push_back(nullptr);
  std::vector<Frame> selected;
  for (size_t i = 0; i < candidates.size(); ++i) {
    auto* l = candidates[i];
    auto name = l ? l->name : "page";
    if ((!options.frameName.empty() && name != options.frameName) ||
        (options.frameIndex && options.frameIndex != i + 1))
      continue;
    if (!validatePaths(l, error)) return {};
    auto box = l ? localBounds(l) : Rect{0, 0, doc.width, doc.height};
    if (!std::isfinite(box.width) || !std::isfinite(box.height) || box.isEmpty()) {
      if (error)
        *error = "invalid dimensions for frame " + std::to_string(i + 1) + " '" + name + "'";
      return {};
    }
    selected.push_back({l, name, box, i + 1});
  }
  if (selected.empty() && error) *error = "no matching D2C frame";
  return selected;
}

}  // namespace pagx::d2c
