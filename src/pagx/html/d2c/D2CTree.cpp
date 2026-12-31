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

#include <algorithm>
#include <cmath>
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/d2c/D2CColorBinding.h"
#include "pagx/html/d2c/D2CConverter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/LayerTransformUtils.h"
#include "pagx/utils/StringParser.h"

namespace pagx::d2c {
namespace {
Sizing SizeType(const std::string& type) {
  if (type == "hug") return Sizing::Hug;
  return type == "fill" ? Sizing::Fill : Sizing::Fixed;
}
void SetSizing(D2CNode& n, const Layer* l, bool design) {
  n.nativeSizing = !design;
  n.grow = std::max(l->flex, std::strtof(Metadata(l, "stack-child-primary-grow").c_str(), nullptr));
  n.stretch = Metadata(l, "stack-child-align-self") == "stretch";
  n.widthType = SizeType(Metadata(l, "cocraft-width-size-type"));
  n.heightType = SizeType(Metadata(l, "cocraft-height-size-type"));
}
Layout ReadLayout(const Layer* layer) {
  Layout l;
  l.row = layer->layout == LayoutMode::Horizontal;
  l.gap = layer->gap;
  l.padding = layer->padding;
  l.align = layer->alignment;
  l.justify = layer->arrangement;
  return l;
}
const ImagePattern* FindImage(const std::vector<Element*>& elements) {
  for (auto* e : elements) {
    if (e->nodeType() == NodeType::Fill) {
      auto* f = static_cast<const Fill*>(e);
      if (f->alpha > 0 && f->color && f->color->nodeType() == NodeType::ImagePattern)
        return static_cast<const ImagePattern*>(f->color);
    } else if (e->nodeType() == NodeType::Stroke) {
      auto* s = static_cast<const Stroke*>(e);
      if (s->width > 0 && s->alpha > 0 && s->color &&
          s->color->nodeType() == NodeType::ImagePattern)
        return static_cast<const ImagePattern*>(s->color);
    } else if (e->nodeType() == NodeType::Group) {
      auto* group = static_cast<const Group*>(e);
      if (group->alpha <= 0) continue;
      if (auto* pattern = FindImage(group->elements)) return pattern;
    }
  }
  return nullptr;
}
float TextSize(const std::vector<Element*>& elements) {
  float size = 0;
  for (auto* e : elements) {
    if (e->nodeType() == NodeType::Text)
      size = std::max(size, static_cast<const Text*>(e)->fontSize);
    if (e->nodeType() == NodeType::Group || e->nodeType() == NodeType::TextBox)
      size = std::max(size, TextSize(static_cast<const Group*>(e)->elements));
  }
  return size;
}
bool HasPaint(const std::vector<Element*>& elements) {
  for (auto* e : elements) {
    if (e->nodeType() == NodeType::Fill) {
      auto* f = static_cast<const Fill*>(e);
      if ((f->color || ColorBinding::Read(f)) && f->alpha > 0) return true;
    }
    if (e->nodeType() == NodeType::Stroke) {
      auto* s = static_cast<const Stroke*>(e);
      if ((s->color || ColorBinding::Read(s)) && s->alpha > 0 && s->width > 0) return true;
    }
    if (e->nodeType() == NodeType::Group && HasPaint(static_cast<const Group*>(e)->elements))
      return true;
  }
  return false;
}

// The children and font metrics stay in local units. Keep the placement in CSS lengths
// (which scale with rem/vw) and apply only the linear transform around the local origin.
void LocalTransform(D2CNode& n, Matrix matrix, const Rect& local, Point offset) {
  auto origin = matrix.mapPoint({local.x, local.y});
  n.box = {origin.x + offset.x, origin.y + offset.y, local.width, local.height};
  matrix.tx = matrix.ty = 0;
  n.transform = MatrixCSS(matrix);
}

bool SimpleShape(const Layer* l) {
  if (!l->composition && !FirstGeometry(l)) return false;
  if (l->composition && l->composition->layers.size() != 1) return false;
  auto* source = PaintSource(l);
  bool hasGeometry = false;
  for (auto* e : source->contents) {
    auto t = e->nodeType();
    if (IsGeometry(t)) {
      if (hasGeometry) return false;
      hasGeometry = true;
    } else if (t != NodeType::Fill && t != NodeType::Stroke)
      return false;
  }
  return hasGeometry;
}

// A single butt-capped segment has rectangular ink. Its centerline can be
// offset even when the layer has zero height or width. Preserve both facts.
bool SetLineInk(Converter& converter, D2CNode& node, const Layer* layer, const Rect& slot) {
  auto* src = PaintSource(layer);
  if (src->contents.size() != 2 || src->contents[0]->nodeType() != NodeType::Path ||
      src->contents[1]->nodeType() != NodeType::Stroke)
    return false;
  if (layer->composition &&
      (layer->composition->layers.size() != 1 || src == layer || src->composition ||
       !converter.visible(src) || src->alpha != 1 || src->blendMode != BlendMode::Normal ||
       HasInteraction(src) || !converter.placement(src).isIdentity()))
    return false;
  for (auto* l : {layer, src})
    if (!l->children.empty() || l->mask || l->hasScrollRect || l->clipToBounds ||
        !l->styles.empty() || !l->filters.empty() || HasLayer3DTransform(l))
      return false;
  auto* path = static_cast<const Path*>(src->contents[0]);
  auto* stroke = static_cast<const Stroke*>(src->contents[1]);
  if (!path->data || path->data->verbs().size() != 2 ||
      path->data->verbs()[0] != PathVerb::Move || path->data->verbs()[1] != PathVerb::Line ||
      stroke->align != StrokeAlign::Center || stroke->cap != LineCap::Butt ||
      !stroke->dashes.empty() || stroke->blendMode != BlendMode::Normal ||
      !(stroke->width > 0) || !std::isfinite(stroke->width) ||
      (stroke->color && stroke->color->nodeType() != NodeType::SolidColor))
    return false;
  auto ink = path->layoutBounds();
  const bool horizontal = ink.width > 0 && ink.height == 0;
  if (!horizontal && !(ink.height > 0 && ink.width == 0)) return false;
  auto color = FirstColor(stroke, stroke->color, stroke->alpha);
  if (color.empty()) return false;
  // Absolute nodes include the local bounds origin in their own position.
  // In flow the flex item starts at the layer origin instead.
  if (!node.flow) {
    ink.x -= slot.x;
    ink.y -= slot.y;
  }
  if (horizontal) {
    ink.y -= stroke->width / 2;
    ink.height = stroke->width;
    if (ink.x == 0 && ink.width == slot.width) node.inkSpan = InkSpan::Width;
  } else {
    ink.x -= stroke->width / 2;
    ink.width = stroke->width;
    if (ink.y == 0 && ink.height == slot.height) node.inkSpan = InkSpan::Height;
  }
  node.kind = Kind::Shape;
  node.inkBounds = ink;
  // Browsers snap solid backgrounds to whole CSS pixels before device scaling.
  // Extend only the paint with border-image-outset, then clip to the fractional
  // stroke. Padding would also extend the scroll area of an ancestor.
  auto start = horizontal ? ink.y : ink.x;
  if (start != std::floor(start) || stroke->width != std::floor(stroke->width)) {
    node.paint["color"] = std::move(color);
    node.paint["border-image"] = "linear-gradient(currentColor,currentColor) 0 fill / 0 / 1px";
    node.paint["clip-path"] = "inset(0)";
  } else
    node.paint["background"] = std::move(color);
  return true;
}

// Two box shadows overlap at a fractional edge. A single SVG stroke keeps the
// centerline and coverage intact. Only replace fixed, standalone shape paints:
// a CSS border on a resizable container must still follow the container.
bool NeedsVectorStroke(const Layer* layer, const Rect& box) {
  if (layer->composition || layer->hasScrollRect || layer->clipToBounds || !layer->styles.empty() ||
      !layer->filters.empty() || HasInteraction(layer) || box.isEmpty() || layer->contents.empty())
    return false;
  auto* shape = layer->contents.front();
  if ((shape->nodeType() != NodeType::Rectangle && shape->nodeType() != NodeType::Ellipse) ||
      GeometryBounds(shape) != box)
    return false;
  bool fractional = false;
  for (auto* e : layer->contents) {
    if (e->nodeType() == NodeType::Stroke) {
      auto* stroke = static_cast<const Stroke*>(e);
      if (stroke->blendMode != BlendMode::Normal || stroke->align != StrokeAlign::Center)
        return false;
      const float spread = stroke->width * 0.5f;
      if (spread > 0 && spread != std::floor(spread)) fractional = true;
    } else if (e->nodeType() == NodeType::Fill &&
               static_cast<const Fill*>(e)->blendMode != BlendMode::Normal)
      return false;
  }
  return fractional;
}

bool HasFlowText(const D2CNode& n) {
  // Text laid out inside fixed paint bounds cannot make the host a height anchor in its
  // parent. A scroll viewport can be larger than that parent's measured content.
  if (n.inferred && !n.fits) return false;
  return std::any_of(n.children.begin(), n.children.end(),
                     [](const auto& k) { return k.flow && (k.kind == Kind::Text || k.flowText); });
}
bool Fits(const D2CNode& n) {
  if (!n.layout || n.inferred || n.layout->wrap) return true;
  const auto& l = *n.layout;
  float need = 0;
  size_t count = 0;
  for (auto& c : n.children)
    if (c.flow) {
      need = l.row ? std::max(need, c.box.height) : need + c.box.height;
      ++count;
    }
  if (!count) return true;
  return need + l.padding.top + l.padding.bottom + (l.row ? 0 : l.gap * (count - 1)) <=
         n.box.height + 0.5f;
}
D2CNode Collapse(D2CNode n) {
  if (n.kind != Kind::Box || !n.paint.empty() || n.clip || n.opacity < 1 || !n.blend.empty() ||
      !n.transform.empty() || n.children.size() != 1 || n.inferred ||
      (n.layout && !n.layout->padding.isZero()))
    return n;
  auto& c = n.children.front();
  if ((!n.component.empty() && !c.component.empty() && n.component != c.component) ||
      c.kind == Kind::Slot || (n.layout && !c.flow) ||
      (!n.layout && (std::abs(c.box.x) > 0.5f || std::abs(c.box.y) > 0.5f)) ||
      (n.widthType != Sizing::Hug && std::abs(n.box.width - c.box.width) > 1) ||
      (n.heightType != Sizing::Hug && std::abs(n.box.height - c.box.height) > 1) ||
      (c.kind == Kind::Box && !c.layout &&
       (n.flow || n.widthType == Sizing::Hug || n.heightType == Sizing::Hug)))
    return n;
  c.box.x = n.box.x + (n.layout ? 0 : c.box.x);
  c.box.y = n.box.y + (n.layout ? 0 : c.box.y);
  c.flow = n.flow;
  c.grow = n.grow;
  c.stretch = n.stretch;
  c.staticAnchor = false;
  if (c.component.empty()) {
    c.component = n.component;
    c.componentName = n.componentName;
    c.componentSource = n.componentSource;
  }
  if (n.widthType != Sizing::Hug) c.widthType = n.widthType;
  if (n.heightType != Sizing::Hug) c.heightType = n.heightType;
  return std::move(c);
}
bool HasBinding(const std::vector<Element*>& elements) {
  for (auto* e : elements) {
    const ColorSource* color = nullptr;
    if (e->nodeType() == NodeType::Fill)
      color = static_cast<const Fill*>(e)->color;
    else if (e->nodeType() == NodeType::Stroke)
      color = static_cast<const Stroke*>(e)->color;
    else if (e->nodeType() == NodeType::Group || e->nodeType() == NodeType::TextBox) {
      if (HasBinding(static_cast<const Group*>(e)->elements)) return true;
      continue;
    } else
      continue;
    if (ColorBinding::Read(e, color)) return true;
    if (color && (color->nodeType() == NodeType::LinearGradient ||
                  color->nodeType() == NodeType::RadialGradient) &&
        ColorBinding::HasBoundStop(static_cast<const Gradient*>(color)))
      return true;
  }
  return false;
}

// A layout slot or generated mask group has no independent editor identity. Traverse its
// actual children instead of substituting the first child's ID for the whole group.
bool Synthetic(const Layer* l) {
  return Metadata(l, "node-id").empty() &&
         (l->customData.count("layout-slot") || l->id.rfind("__mask_group_", 0) == 0 ||
          (l->id.size() >= 6 && l->id.compare(l->id.size() - 6, 6, "__slot") == 0));
}
}  // namespace

bool HasInteraction(const Layer* l) {
  return !Metadata(l, "role").empty() || !Metadata(l, "action").empty() ||
         !Metadata(l, "href").empty() || Metadata(l, "interactive") == "true";
}

D2CNode Converter::base(const Layer* l, Kind kind, bool flow, Point offset) {
  D2CNode n;
  n.name = l->name;
  n.source = l;
  if (auto parent = sourceParents.find(l); parent != sourceParents.end())
    n.sourceParent = parent->second;
  n.instances = instances;
  auto id = l->customData.find("node-id");
  n.sourceId = id == l->customData.end() ? l->id : id->second;
  n.kind = kind;
  n.flow = flow;
  if (Synthetic(l)) n.sourceId.clear();
  n.box = parentBounds(l);
  n.box.x += offset.x;
  n.box.y += offset.y;
  SetSizing(n, l, design);
  n.opacity = l->alpha;
  if (auto blend = BlendModeToMixBlendMode(l->blendMode);
      blend && l->blendMode != BlendMode::Normal)
    n.blend = blend;
  n.component = Metadata(l, "component-id");
  if (!n.component.empty()) {
    n.componentSource = l;
    n.componentName = Metadata(l, "component-name");
  }
  auto po = ParseFloatList(Metadata(l, "page-offset"));
  if (po.size() == 2) n.pageOffset = Point{po[0], po[1]};
  return n;
}

Stats Converter::stats(const Layer* l) {
  if (!visible(l)) return {};
  if (auto it = statistics.find(l); it != statistics.end()) return it->second;
  // Do not turn a cycle into a supposedly self-contained image. build() reports the cycle.
  Stats st;
  st.keepStructure = true;
  statistics.emplace(l, st);
  auto& ex = expand(l);
  st.text = Metadata(l, "node-type") == "13" || First<TextBox>(l->contents, NodeType::TextBox) ||
            TextSize(l->contents) > 0;
  st.images = FindImage(l->contents) != nullptr;
  st.graphics = l->composition || FirstGeometry(l) || First<Group>(l->contents, NodeType::Group) ||
                First<Element>(l->contents, NodeType::Polystar);
  st.themed = HasBinding(l->contents);
  st.keepStructure = l->mask || ex.layout || HasInteraction(l) || !staticLayout ||
                     std::any_of(l->styles.begin(), l->styles.end(), [](auto* style) {
                       return style->nodeType() == NodeType::BackgroundBlurStyle;
                     });
  auto include = [&](const Layer* child) {
    auto nested = stats(child);
    st.text |= nested.text;
    st.images |= nested.images;
    st.graphics |= nested.graphics;
    st.themed |= nested.themed;
    st.keepStructure |= nested.keepStructure;
  };
  for (auto child : ex.children) include(child.layer);
  if (l->composition)
    for (auto* child : l->composition->layers) include(child);
  statistics[l] = st;
  return st;
}

bool Converter::paintsPixels(const Layer* l, size_t depth) {
  if (!visible(l) || depth > 80) return false;
  if (!l->styles.empty() || HasPaint(l->contents)) return true;
  if (l->composition)
    for (auto* c : l->composition->layers)
      if (visible(c) && paintsPixels(c, depth + 1)) return true;
  for (auto child : expand(l).children)
    if (paintsPixels(child.layer, depth + 1)) return true;
  return false;
}

bool Converter::imageSlot(const Layer* l, const Stats& counts) {
  if (counts.text || !counts.images) return false;
  bool found = false;
  for (auto c : expand(l).children)
    if (paintsPixels(c.layer)) {
      if (!(c.layer->mask && c.layer->name.rfind("__masked_by", 0) == 0) &&
          !(stats(c.layer).images && expand(c.layer).children.empty()))
        return false;
      found = true;
    }
  return found;
}
void Converter::imageSource(D2CNode& n, const Layer* l) {
  if (!visible(l)) return;
  const auto* p = FindImage(l->contents);
  if (!p && !design) p = FindImage(PaintSource(l)->contents);
  if (!p) return;
  n.image = p->image;
  n.scaleMode = p->scaleMode;
}

bool Converter::graphic(D2CNode& n, const Layer* l, const Stats& counts, Point offset) {
  auto& kids = expand(l).children;
  bool decor = (l->alpha < 0.7 && !(kids.empty() && SimpleShape(l))) ||
               l->blendMode != BlendMode::Normal ||
               std::any_of(l->filters.begin(), l->filters.end(),
                           [](auto* f) { return f->nodeType() == NodeType::BlurFilter; });
  if (counts.images || (decor && !n.flow && !options.keepDecor)) {
    if (!counts.images && !paintsPixels(l)) return false;
    n.kind = Kind::Placeholder;
    n.largeImage = true;
    if (counts.images) {
      imageSource(n, l);
      // A raw bitmap cannot stand in for the composited appearance of a mask, overlay or filter.
      auto* f = First<Fill>(l->contents, NodeType::Fill);
      auto* pattern = FindImage(l->contents);
      auto* geometry = FirstGeometry(l);
      auto bounds = localBounds(l);
      auto ink = GeometryBounds(geometry);
      bool coversBox = ink && std::abs(ink->x - bounds.x) < 0.01f &&
                       std::abs(ink->y - bounds.y) < 0.01f &&
                       std::abs(ink->width - bounds.width) < 0.01f &&
                       std::abs(ink->height - bounds.height) < 0.01f;
      bool clipFits = !l->hasScrollRect || (l->scrollRect.x == 0 && l->scrollRect.y == 0 &&
                                            Contains(l->scrollRect, bounds));
      n.useImageAsset =
          geometry && coversBox && !HasLayer3DTransform(l) && (!n.flow || Translation(placement(l))) &&
          (geometry->nodeType() == NodeType::Rectangle ||
           geometry->nodeType() == NodeType::Ellipse) &&
          kids.empty() && !l->mask && !l->composition && l->filters.empty() && l->styles.empty() &&
          clipFits && l->contents.size() == 2 && f && f->alpha == 1 &&
          f->blendMode == BlendMode::Normal && pattern && pattern->scaleMode != ScaleMode::None &&
          pattern->matrix.isIdentity() &&
          pattern->tileModeX == TileMode::Decal && pattern->tileModeY == TileMode::Decal &&
          std::none_of(pattern->customData.begin(), pattern->customData.end(),
                       [](const auto& kv) { return kv.first.rfind("paint-filter", 0) == 0; });
    }
  } else if (kids.empty() && !l->mask && SimpleShape(l)) {
    n.kind = Kind::Shape;
    auto r = localBounds(l);
    if (design && r.width < 1 && r.height < 1 && !std::isfinite(l->width) &&
        !std::isfinite(l->height)) {
      auto ink = GeometryBounds(FirstGeometry(PaintSource(l)));
      if (ink && (ink->width >= 1 || ink->height >= 1)) n.inkBounds = ink;
    }
    if (options.svgIcons && !n.flow && n.widthType == Sizing::Fixed &&
        n.heightType == Sizing::Fixed && sourceParents.count(l) && Translation(placement(l)) &&
        NeedsVectorStroke(l, r)) {
      n.assetBounds = parentBounds(l);
      if (auto vector = svg(l, n.assetBounds)) {
        n.kind = Kind::Placeholder;
        n.svg = std::move(vector);
        return true;
      }
    }
    n.paint = paint(l, n.inkBounds.value_or(r), true);
    if (!n.paint.empty()) {
      auto m = placement(l);
      if (!Translation(m) && !n.flow) {
        m.tx += offset.x;
        m.ty += offset.y;
        n.transform = MatrixCSS(m);
        if (!n.inkBounds && l->filters.empty() && l->styles.empty() &&
            !First<Stroke>(PaintSource(l)->contents, NodeType::Stroke))
          n.transformedBounds = MapBounds(m, {0, 0, r.width, r.height});
        n.box = {0, 0, r.width, r.height};
      }
      return true;
    }
    if (!paintsPixels(l)) return false;
    n.inkBounds.reset();
    n.kind = Kind::Placeholder;
    n.largeImage = std::max(n.box.width, n.box.height) > options.iconMax;
  } else {
    if (!counts.graphics || !paintsPixels(l)) return false;
    n.kind = Kind::Placeholder;
    n.largeImage = std::max(n.box.width, n.box.height) > options.iconMax;
  }
  n.paintLayer = l;
  n.assetBounds = parentBounds(l);
  // Whole-node assets already include their paint and filters. Only raw images need the
  // original clipping geometry. Backdrop sampling belongs to the HTML host.
  auto style = paint(l, n.box, false);
  if (auto it = style.find("backdrop-filter"); it != style.end()) n.paint.insert(*it);
  if (n.useImageAsset) {
    // Object-fit operates in the untransformed box. The original bitmap does not
    // include the layer's rotation or reflection, unlike a host-composited asset.
    auto matrix = placement(l);
    if (!Translation(matrix)) {
      n.transformedBounds = n.box;
      LocalTransform(n, matrix, localBounds(l), offset);
    }
    if (auto it = style.find("border-radius"); it != style.end()) n.paint.insert(*it);
    auto* g = FirstGeometry(l);
    if (g->nodeType() == NodeType::Ellipse) n.paint["border-radius"] = "50%";
    else if (auto r = static_cast<const Rectangle*>(g)->roundness; r > 0)
      n.paint["border-radius"] = Pixels(r);
  }
  if (!counts.images && (options.svgIcons || counts.themed) && !(decor && !n.flow && !options.keepDecor)) {
    n.svg = svg(l, n.assetBounds);
    if (n.svg) {
      n.paint.clear();
      if (n.box.isEmpty() && !n.assetBounds.isEmpty()) {
        n.box = n.assetBounds;
        n.box.x += offset.x;
        n.box.y += offset.y;
      }
    } else {
      ++diagnostics->svgFallbacks;
      diagnostics->diagnostics.push_back("vector export fallback: " + l->id);
    }
  }
  return true;
}

// An ordinary PAGX layer may contain both painters and child layers. Keep original resources
// and resolved element geometry, splitting its paint list at the same two phases as HTMLWriter.
namespace {
std::optional<LayerPlacement> PainterPlacement(const Element* e) {
  if (e->nodeType() == NodeType::Fill) return static_cast<const Fill*>(e)->placement;
  if (e->nodeType() == NodeType::Stroke) return static_cast<const Stroke*>(e)->placement;
  return {};
}

bool SelectPaint(PAGXDocument& scratch, const std::vector<Element*>& elements, LayerPlacement phase,
                 std::vector<Element*>& selected, std::optional<LayerPlacement> consumer = {}) {
  // A painter consumes the preceding geometry in its own scope. A later enclosing painter
  // can also consume a group's geometry, while a painter inside that group cannot reach out.
  bool implicitText = !consumer && phase == LayerPlacement::Background &&
                      std::none_of(elements.begin(), elements.end(),
                                   [](auto* e) { return PainterPlacement(e).has_value(); });
  bool paints = false;
  for (auto it = elements.rbegin(); it != elements.rend(); ++it) {
    auto* e = *it;
    const auto type = e->nodeType();
    if (auto placement = PainterPlacement(e)) {
      if (!consumer || placement == phase) consumer = placement;
      if (placement != phase) continue;
      paints = true;
    } else if (type == NodeType::Group || type == NodeType::TextBox) {
      auto* group = static_cast<Group*>(e);
      std::vector<Element*> children;
      bool childPaint = SelectPaint(scratch, group->elements, phase, children, consumer);
      if (children.empty() || (!childPaint && consumer != phase)) continue;
      Group* view;
      if (type == NodeType::TextBox) {
        auto* tb = scratch.makeNode<TextBox>();
        *tb = *static_cast<TextBox*>(e);
        view = tb;
      } else {
        view = scratch.makeNode<Group>();
        *view = *group;
      }
      view->elements = std::move(children);
      e = view;
      paints |= childPaint;
    } else if (IsGeometry(type) || type == NodeType::Polystar || type == NodeType::Text) {
      bool paintText = implicitText && type == NodeType::Text;
      if (consumer != phase && !paintText) continue;
      paints |= paintText;
    }
    selected.push_back(e);
  }
  std::reverse(selected.begin(), selected.end());
  return paints;
}

bool SingleFullShape(const Layer* view, const Rect& host) {
  auto* shape = view->contents.front();
  return (shape->nodeType() == NodeType::Rectangle || shape->nodeType() == NodeType::Ellipse) &&
         SimpleShape(view) && GeometryBounds(shape) == Rect{0, 0, host.width, host.height};
}

// A theme color under a normal image can stay editable. Remove it from the paint view so
// a translucent base is applied exactly once. Preserve all other stacks for native compositing.
std::string TakeImageBase(std::vector<Element*>& paints) {
  if (paints.size() != 3 || paints[1]->nodeType() != NodeType::Fill ||
      paints[2]->nodeType() != NodeType::Fill)
    return {};
  auto* base = static_cast<const Fill*>(paints[1]);
  auto* image = static_cast<const Fill*>(paints[2]);
  if (base->blendMode != BlendMode::Normal || image->blendMode != BlendMode::Normal ||
      !base->color || base->color->nodeType() != NodeType::SolidColor)
    return {};
  auto binding = ColorBinding::Read(base, base->color);
  if (!binding) return {};
  paints.erase(paints.begin() + 1);
  return binding.cssValue(base->alpha);
}
}  // namespace
void Converter::buildPaintPhase(D2CNode& host, const Layer* l, LayerPlacement phase, Point offset) {
  auto& out = host.children;
  if (!paintScopes) paintScopes = PAGXDocument::Make(1, 1);
  std::vector<Element*> selected;
  if (!SelectPaint(*paintScopes, l->contents, phase, selected)) return;
  auto* view = paintScopes->makeNode<Layer>();
  view->name = l->name;
  view->id = l->id;
  // With only one group left in this phase, its transform belongs to this paint node.
  // Keep padded or translucent scopes intact for their own layout and compositing.
  while (selected.size() == 1 && selected.front()->nodeType() == NodeType::Group) {
    auto* group = static_cast<const Group*>(selected.front());
    if (!group->padding.isZero() || group->alpha != 1) break;
    view->matrix = view->matrix * BuildGroupMatrix(group);
    selected = group->elements;
  }
  view->contents = std::move(selected);
  measurePaintPhase(view);
  if (FindImage(view->contents)) {
    // For a compound path without a single measurable box the host supplies the actual
    // raster extent. Use its local viewport as the reference for positioning that raster.
    if (localBounds(view).isEmpty() && view->matrix.isIdentity() && !host.box.isEmpty())
      bounds[view] = {0, 0, host.box.width, host.box.height};
    auto& paints = view->contents;
    if (phase == LayerPlacement::Background && view->matrix.isIdentity() && offset.x == 0 &&
        offset.y == 0 && SingleFullShape(view, host.box)) {
      if (auto color = TakeImageBase(paints); !color.empty())
        host.paint["background-color"] = color;
      if (!host.paint.empty()) {
        if (paints.front()->nodeType() == NodeType::Ellipse) host.paint["border-radius"] = "50%";
        else if (auto radius = static_cast<const Rectangle*>(paints.front())->roundness; radius > 0)
          host.paint["border-radius"] = Pixels(radius);
      }
    }
    if (HasBinding(paints))
      diagnostics->diagnostics.push_back("image paint requires compositing color bindings: " +
                                         l->id);
  }
  auto first = out.size();
  build(out, view, false, offset, host.box.width);
  // A stroke overlays its host with a transparent interior. Keep that interior clickable
  // even when inference is disabled. Filled shapes, text and asset slots retain hit testing.
  const bool strokeOnly = phase == LayerPlacement::Foreground &&
                          First<Stroke>(view->contents, NodeType::Stroke) &&
                          !First<Fill>(view->contents, NodeType::Fill);
  for (size_t i = first; i < out.size(); ++i) {
    out[i].source = l;
    out[i].partialLayerPaint = l->composition || !l->children.empty();
    if (strokeOnly) out[i].passThrough = true;
  }
}
void Converter::build(std::vector<D2CNode>& out, const Layer* l, bool flow, Point offset,
                      float pw) {
  if (!visible(l)) {
    if (l && flow && l->includeInLayout) {
      D2CNode slot;
      slot.kind = Kind::Slot;
      slot.source = l;
      slot.flow = true;
      SetSizing(slot, l, design);
      slot.box = l->layoutBounds();
      // A paintless slot has no intrinsic content to size a CSS hug dimension.
      if (slot.widthType == Sizing::Hug) slot.widthType = Sizing::Fixed;
      if (slot.heightType == Sizing::Hug) slot.heightType = Sizing::Fixed;
      out.push_back(std::move(slot));
    }
    return;
  }
  if (building.size() >= 512 || !building.insert(l).second) {
    diagnostics->diagnostics.push_back("cyclic or excessively deep layer: " + l->id);
    return;
  }
  struct Leave {
    std::unordered_set<const Layer*>& set;
    const Layer* layer;
    ~Leave() {
      set.erase(layer);
    }
  } leave{building, l};

  const auto first = out.size();
  const bool transformed = !Translation(placement(l)) && !HasLayer3DTransform(l);
  if (transformed && ((design && flow) || l->mask)) {
    // CSS transforms do not affect flex sizing. A sibling mask also lives in this parent
    // space and must not receive the target's transform. Use one slot for both purposes.
    auto projected = parentBounds(l);
    D2CNode slot;
    slot.flow = flow;
    slot.box = projected;
    slot.box.x += offset.x;
    slot.box.y += offset.y;
    SetSizing(slot, l, design);
    if (slot.widthType == Sizing::Hug) slot.widthType = Sizing::Fixed;
    if (slot.heightType == Sizing::Hug) slot.heightType = Sizing::Fixed;
    buildLayer(slot.children, l, false, {-projected.x, -projected.y}, projected.width);
    if (slot.children.empty()) return;
    // A whole-layer vector or raster already contains its mask and projected dimensions.
    if (slot.children.size() == 1 && slot.children[0].kind == Kind::Placeholder &&
        !slot.children[0].useImageAsset) {
      auto& asset = slot.children.front();
      if (asset.svg && projected.isEmpty()) {
        // The SVG measured its own extent in slot coordinates, including the mask.
        asset.box.x += slot.box.x;
        asset.box.y += slot.box.y;
      } else
        asset.box = slot.box;
      asset.flow = flow;
      SetSizing(asset, l, design);
      out.push_back(std::move(asset));
    } else
      out.push_back(std::move(slot));
  } else
    buildLayer(out, l, flow, offset, pw);
  if (out.size() == first) return;
  auto& node = out.back();
  if (l->mask) {
    auto bounds = node.box;
    bounds.x -= offset.x;
    bounds.y -= offset.y;
    // Placement strips generated flow offsets. Restore them only to compare coordinates
    // with an independently positioned sibling mask, never to position the CSS flex item.
    if (design && flow && l->includeInLayout) {
      auto placed = MapBounds(BuildLayerMatrix(l), localBounds(l));
      bounds.x = placed.x;
      bounds.y = placed.y;
    }
    if (!applyMask(node, l, bounds)) node = maskedAsset(l, flow, offset);
  }
  // Unmeasured flow artwork can overflow its slot. A measured drawing must not change
  // the flex basis or move following text. The vector already contains any sibling mask.
  if (flow && node.flow && node.svg && parentBounds(l).isEmpty()) {
    D2CNode slot;
    slot.box = parentBounds(l);
    slot.box.x += offset.x;
    slot.box.y += offset.y;
    slot.flow = true;
    SetSizing(slot, l, design);
    node.flow = false;
    node.box.x -= slot.box.x;
    node.box.y -= slot.box.y;
    // Even an explicitly zero-sized stroke needs a positive SVG viewport.
    // Match the viewBox to it so the browser does not center the path half
    // a pixel away from its authored coordinates. Only the slot enters flex.
    if (node.box.width <= 0) node.box.width = node.svg->bounds.width = 1;
    if (node.box.height <= 0) node.box.height = node.svg->bounds.height = 1;
    slot.children.push_back(std::move(node));
    node = std::move(slot);
  }
}

bool Converter::applyMask(D2CNode& n, const Layer* l, const Rect& bounds) {
  auto owner = sourceParents.find(l);
  auto mask = sourceParents.find(l->mask);
  if (owner == sourceParents.end() || mask == sourceParents.end() ||
      owner->second != mask->second || owner->second == l || HasLayer3DTransform(l) ||
      HasLayer3DTransform(l->mask))
    return false;
  if (n.kind == Kind::Placeholder) return true;
  if (n.kind == Kind::Box && isBoxMask(l, bounds)) {
    n.clip = true;
    return true;
  }
  auto style = maskStyle(l, bounds);
  if (style.empty()) return false;
  auto& css = n.kind == Kind::Text ? n.textStyle : n.paint;
  css.insert(style.begin(), style.end());
  return true;
}

D2CNode Converter::maskedAsset(const Layer* l, bool flow, Point offset) {
  // Unsupported paint or coordinate spaces require a composited asset. Never reveal
  // the original pixels through an approximate rectangular clip.
  diagnostics->diagnostics.push_back("mask requires compositing: " + l->id);
  auto asset = base(l, Kind::Placeholder, flow, offset);
  asset.paintLayer = l;
  asset.assetBounds = parentBounds(l);
  return asset;
}

void Converter::buildLayer(std::vector<D2CNode>& out, const Layer* l, bool flow, Point offset,
                           float pw) {
  auto n = base(l, Kind::Box, flow, offset);
  auto& ex = expand(l);
  auto r = localBounds(l);
  auto m = placement(l);
  auto ownText = TextSize(l->contents) > 0;
  bool pureText = Metadata(l, "node-type") == "13" ||
                  First<TextBox>(l->contents, NodeType::TextBox) ||
                  (ownText && !FirstGeometry(l));
  if (pureText && l->children.empty() && !l->composition && textNode(n, l, pw)) {
    if ((design || l->mask) && !flow && !Translation(m)) {
      LocalTransform(n, m, r, offset);
      n.centeredText = false;
      n.textStyle["transform"] = n.transform;
      n.textStyle["transform-origin"] = "0 0";
    }
    out.push_back(std::move(n));
    return;
  }
  if (Translation(m) && (!l->composition || (design && staticLayout)) &&
      SetLineInk(*this, n, l, r)) {
    out.push_back(std::move(n));
    return;
  }
  auto counts = stats(l);
  // Complexity and font size cannot establish that a subtree is disposable artwork.
  const bool preserve = counts.text || counts.keepStructure || counts.themed || n.sourceId.empty();
  // A one-shape composition can stay a CSS shape, including its own backdrop filter.
  // Expanding that shape into another container would prevent background recognition.
  const bool cssShape = l->composition && preserve && staticLayout && !counts.images &&
                        !counts.text && ex.children.empty() && SimpleShape(l) &&
                        PaintSource(l)->children.empty() && !HasInteraction(PaintSource(l)) &&
                        !PaintSource(l)->mask && placement(PaintSource(l)).isIdentity() &&
                        !paint(l, r, true).empty();
  const bool expandComposition = l->composition && !l->composition->layers.empty() &&
                                 (!design || (preserve && !cssShape) || !ex.children.empty());
  // Container CSS cannot represent an image paint stack. Split the layer's own painters
  // without baking its children into the image. counts.images also includes descendants.
  const bool splitPaint = !l->contents.empty() && (expandComposition || !ex.children.empty()) &&
                          (!design || ownText || expandComposition ||
                           HasForegroundPainter(l->contents) || FindImage(l->contents));
  if (!expandComposition && !splitPaint && !counts.text && (ex.children.empty() || !preserve)) {
    bool panel =
        !ex.children.empty() && FirstGeometry(PaintSource(l)) && !paint(l, r, false).empty();
    bool nativeContainer = !design && !ex.children.empty();
    if (imageSlot(l, counts) || (!panel && !nativeContainer)) {
      if (graphic(n, l, counts, offset)) out.push_back(std::move(n));
      return;
    }
  }
  n.paint = containerPaint(l, r, splitPaint || expandComposition);
  // A viewport pinned on both sides of an axis can be larger than its children.
  // Keep the scroll origin separate from the local origin used for child placement.
  if (design && l->hasScrollRect && !l->scrollRect.isEmpty() && Translation(m)) {
    if (!std::isfinite(l->width) && !std::isfinite(l->percentWidth) && std::isfinite(l->left) &&
        std::isfinite(l->right)) {
      r.x = 0;
      n.box.x = offset.x + m.tx;
      n.box.width = l->scrollRect.width;
      n.clip = true;
    }
    if (!std::isfinite(l->height) && !std::isfinite(l->percentHeight) && std::isfinite(l->top) &&
        std::isfinite(l->bottom)) {
      r.y = 0;
      n.box.y = offset.y + m.ty;
      n.box.height = l->scrollRect.height;
      n.clip = true;
    }
    // Enlarging a transparent viewport must not introduce a hit target over its siblings.
    if (n.clip && l->contents.empty() && !l->composition && !HasInteraction(l) &&
        n.component.empty() && n.paint.empty())
      n.passThrough = true;
  }
  auto clipBounds = l->hasScrollRect ? l->scrollRect : r;
  if (ex.clip) {
    for (auto child : ex.children)
      if (!Contains(clipBounds, subtreeExtent(child.layer), 1)) {
        n.clip = true;
        break;
      }
    n.clip = n.clip || (l->hasScrollRect && (l->scrollRect.x != 0 || l->scrollRect.y != 0));
  }
  if (!flow && !ex.layout && n.paint.empty() && !n.clip && !l->mask && n.blend.empty() &&
      n.opacity == 1 && Translation(m) && n.component.empty() && !ownText && !expandComposition &&
      !HasInteraction(l) && !splitPaint) {
    for (auto c : ex.children) build(out, c.layer, false, {offset.x + m.tx, offset.y + m.ty}, pw);
    return;
  }
  if (ex.layout) n.layout = ReadLayout(ex.layout);
  else {
    n.widthType = n.heightType = Sizing::Fixed;
    n.grow = 0;
    n.stretch = false;
  }
  Point childOffset = {-r.x, -r.y};
  if (l->mask && !flow && !ex.layout && !ex.clip && !expandComposition && l->contents.empty() &&
      Translation(m)) {
    // An otherwise empty mask group may have no size or a union larger than the mask.
    // Moving its viewport must not move any child in parent space.
    auto box = parentBounds(l->mask);
    if (!box.isEmpty()) {
      n.box = {offset.x + box.x, offset.y + box.y, box.width, box.height};
      childOffset = {m.tx - box.x, m.ty - box.y};
    }
  }
  if (n.clip && l->hasScrollRect && (l->scrollRect.x != 0 || l->scrollRect.y != 0)) {
    childOffset = {-l->scrollRect.x, -l->scrollRect.y};
    n.box.width = l->scrollRect.width;
    n.box.height = l->scrollRect.height;
  }
  if (design && !Translation(m) && !flow) {
    auto local = n.clip && l->hasScrollRect ? l->scrollRect : r;
    LocalTransform(n, m, local, offset);
  } else if (!design && !Translation(m) && !flow) {
    n.box = {0, 0, r.width, r.height};
    m.tx += offset.x;
    m.ty += offset.y;
    n.transform = MatrixCSS(m);
  }
  buildContents(n, l, childOffset, splitPaint, expandComposition);
  if (n.children.empty() && n.paint.empty()) return;
  n.flowText = HasFlowText(n);
  if (staticLayout && !l->mask && !n.layout && !splitPaint && !expandComposition)
    Flowify(n, false, *diagnostics);
  n.fits = n.fits && Fits(n);
  out.push_back(l->mask || HasInteraction(l) ? std::move(n) : Collapse(std::move(n)));
}

void Converter::buildContents(D2CNode& n, const Layer* l, Point childOffset, bool splitPaint,
                              bool expandComposition) {
  if (splitPaint) buildPaintPhase(n, l, LayerPlacement::Background, childOffset);
  if (expandComposition) {
    // The instance owns positioning. Its referenced layers retain their composition-local coordinates.
    instances.push_back(l);
    for (auto* c : l->composition->layers) build(n.children, c, false, childOffset, n.box.width);
    instances.pop_back();
  }
  if (!splitPaint && TextSize(l->contents) > 0) {
    auto r = localBounds(l);
    auto t = base(l, Kind::Text, false, {});
    t.box = {0, 0, r.width, r.height};
    t.component.clear();
    t.componentName.clear();
    t.opacity = 1;
    if (textNode(t, l, n.box.width)) n.children.push_back(std::move(t));
  }
  const auto& ex = expand(l);
  auto wrapRow = [](Child c) {
    return c.inLayout && FlowItem(c.layer) && c.layer->name.rfind("__wrap_row", 0) == 0 &&
           c.layer->layout == LayoutMode::Horizontal;
  };
  auto rows = std::count_if(ex.children.begin(), ex.children.end(), wrapRow);
  bool wrap = n.layout && rows > 0 &&
              rows == std::count_if(ex.children.begin(), ex.children.end(),
                                    [](Child c) { return c.inLayout && FlowItem(c.layer); });
  if (wrap) {
    n.layout->row = n.layout->wrap = true;
    n.layout->rowGap = n.layout->gap;
    n.layout->gap = std::find_if(ex.children.begin(), ex.children.end(), wrapRow)->layer->gap;
  }
  const auto first = n.children.size();
  for (auto c : ex.children) {
    if (wrap && wrapRow(c)) {
      for (auto* g : c.layer->children) build(n.children, g, FlowItem(g), {}, n.box.width);
    } else
      build(n.children, c.layer, n.layout && c.inLayout && FlowItem(c.layer), childOffset,
            n.box.width);
  }
  reconcileLayout(n, ex, first);
  if (!splitPaint) return;
  const auto end = n.children.size();
  buildPaintPhase(n, l, LayerPlacement::Foreground, childOffset);
  // A full-size image behind live content follows the host without contributing a flex
  // item. A lone paint can collapse into the host and must keep its placement and hit area.
  if (first == 1 && end > first && !expandComposition) {
    auto& bg = n.children.front();
    if (bg.image && bg.partialLayerPaint && bg.transform.empty() &&
        bg.box == Rect::MakeXYWH(0, 0, n.box.width, n.box.height)) {
      bg.backgroundLayer = true;
      bg.passThrough = true;
    }
  }
  if (n.layout || end - first < 2) return;
  std::string reason;
  if (!staticLayout) reason = "dynamic layout";
  else if (expandComposition || TextSize(l->contents) > 0)
    reason = "mixed text or composition";
  else
    reason = flowPaintedContent(n, ex, first, end);
  if (!reason.empty()) diagnostics->diagnostics.push_back(l->id + ": " + reason);
}

D2CNode Converter::buildPage(const Frame& frame, HTMLD2CFrameReport& report) {
  selectPage(frame.layer);
  diagnostics = &report;
  report.name = frame.name;
  report.sourceId = frame.layer ? frame.layer->id : "";
  report.width = frame.bounds.width;
  report.height = frame.bounds.height;
  D2CNode page;
  page.name = frame.name;
  page.box = {0, 0, frame.bounds.width, frame.bounds.height};
  Point offset = {-frame.bounds.x, -frame.bounds.y};
  bool canInferLayout = true;
  if (frame.layer) {
    auto* l = frame.layer;
    auto source = base(l, Kind::Box, false, {});
    page.source = l;
    page.component = source.component;
    page.componentSource = source.componentSource;
    page.componentName = source.componentName;
    page.pageOffset = source.pageOffset;
    page.opacity = source.opacity;
    page.blend = source.blend;
    const auto& ex = expand(l);
    if (ex.layout) page.layout = ReadLayout(ex.layout);
    // A single full-frame fill can be painted on the page itself without becoming a flex item.
    bool background = l->contents.size() == 2 && l->contents[0]->nodeType() == NodeType::Rectangle &&
                      static_cast<const Rectangle*>(l->contents[0])->layoutBounds() == frame.bounds &&
                      l->contents[1]->nodeType() == NodeType::Fill && !FindImage(l->contents) &&
                      !HasForegroundPainter(l->contents);
    bool splitPaint = !l->contents.empty() && !background;
    page.paint = containerPaint(l, frame.bounds, splitPaint || (l->composition && !background));
    if (l->mask && (!Translation(placement(l)) || !applyMask(page, l, parentBounds(l)))) {
      auto asset = maskedAsset(l, false, {});
      asset.box = page.box;
      page.paint.clear();
      page.layout.reset();
      page.opacity = 1;
      page.blend.clear();
      page.children.push_back(std::move(asset));
      canInferLayout = false;
    } else {
      building.insert(l);
      buildContents(page, l, offset, splitPaint, l->composition != nullptr);
      building.erase(l);
      canInferLayout = !splitPaint && !l->composition && !l->mask;
    }
  } else
    for (auto* l : doc.layers) build(page.children, l, false, offset, page.box.width);
  page.flowText = HasFlowText(page);
  if (staticLayout && !page.layout && canInferLayout) Flowify(page, true, report);
  Annotate(page);
  if (!candidates.empty() && PageFit(options.fit, page.box.width) == HTMLD2CFit::Scale)
    cullScaled(page);
  diagnostics = nullptr;
  return page;
}
}  // namespace pagx::d2c
