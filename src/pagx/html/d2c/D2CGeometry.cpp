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
#include <cstdio>
#include <iomanip>
#include <locale>
#include <sstream>
#include "pagx/html/d2c/D2CConverter.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Text.h"
#include "pagx/utils/ExporterUtils.h"

namespace pagx::d2c {
namespace {
Rect Union(const Rect& a, const Rect& b) {
  return Rect::MakeLTRB(std::min(a.x, b.x), std::min(a.y, b.y), std::max(Right(a), Right(b)),
                        std::max(Bottom(a), Bottom(b)));
}

std::optional<Rect> SingleGeometry(const std::vector<Element*>& elements, bool linearOnly = false) {
  std::optional<Rect> result;
  for (auto* e : elements) {
    if (linearOnly && e->nodeType() == NodeType::Path) {
      auto* p = static_cast<const Path*>(e);
      if (p->data && std::any_of(p->data->verbs().begin(), p->data->verbs().end(), [](auto v) {
            return v == PathVerb::Cubic || v == PathVerb::Quad;
          }))
        return {};
    }
    auto box = GeometryBounds(e);
    if (!box) continue;
    if (result) return {};
    result = box;
  }
  return result;
}

void MeasureText(const std::vector<Element*>& elements, Rect* size) {
  for (auto* e : elements) {
    if (e->nodeType() == NodeType::Group || e->nodeType() == NodeType::TextBox) {
      MeasureText(static_cast<Group*>(e)->elements, size);
    } else if (e->nodeType() == NodeType::Text) {
      auto* t = static_cast<Text*>(e);
      auto box = t->layoutBounds();
      if (t->glyphRuns.empty()) {
        size->width = std::max(size->width, box.width);
        size->height = std::max(size->height, box.height);
      }
      for (auto* run : t->glyphRuns) {
        size->width = std::max(size->width, run->bounds.width);
        size->height = std::max(size->height, run->bounds.height);
      }
    }
  }
}
}  // namespace

const std::string& Metadata(const Node* node, const std::string& key) {
  static const std::string empty;
  auto it = node->customData.find(key);
  return it == node->customData.end() ? empty : it->second;
}

std::string Number(double value, int precision) {
  if (!std::isfinite(value)) return "0";
  std::ostringstream stream;
  stream.imbue(std::locale::classic());
  stream << std::fixed << std::setprecision(precision) << value;
  auto result = stream.str();
  if (precision > 0) {
    result.erase(result.find_last_not_of('0') + 1);
    if (result.back() == '.') result.pop_back();
  }
  return result == "-0" ? "0" : result;
}

std::string Pixels(double value) {
  return std::abs(value) < 0.005 ? "0" : Number(value) + "px";
}

std::string Alpha(float value) {
  // Preserve positive subpixel alpha and values immediately below one.
  char out[32];
  std::snprintf(out, sizeof(out), "%.9g", static_cast<double>(value));
  return out;
}
std::string MatrixCSS(const Matrix& m) {
  return "matrix(" + Number(m.a, 4) + "," + Number(m.b, 4) + "," + Number(m.c, 4) + "," +
         Number(m.d, 4) + "," + Number(m.tx, 4) + "," + Number(m.ty, 4) + ")";
}

bool FlowItem(const Layer* layer) {
  const auto& value = Metadata(layer, "stack-positioning");
  if (value == "auto") return true;
  if (value == "absolute") return false;
  return layer->includeInLayout;
}

bool Translation(const Matrix& m) {
  return std::abs(m.a - 1) < 0.001f && std::abs(m.d - 1) < 0.001f && std::abs(m.b) < 0.001f &&
         std::abs(m.c) < 0.001f;
}

Rect MapBounds(const Matrix& m, const Rect& r) {
  auto p = m.mapPoint({r.x, r.y});
  Rect box = {p.x, p.y, 0, 0};
  for (auto point : {Point{Right(r), r.y}, Point{r.x, Bottom(r)}, Point{Right(r), Bottom(r)}}) {
    p = m.mapPoint(point);
    box = Union(box, {p.x, p.y, 0, 0});
  }
  return box;
}

std::optional<Rect> GeometryBounds(const Element* e) {
  if (!e) return {};
  Point center;
  Size size;
  if (e->nodeType() == NodeType::Rectangle) {
    auto* r = static_cast<const Rectangle*>(e);
    center = r->position;
    size = r->size;
  } else if (e->nodeType() == NodeType::Ellipse) {
    auto* r = static_cast<const Ellipse*>(e);
    center = r->position;
    size = r->size;
  } else if (e->nodeType() == NodeType::Path) {
    auto* p = static_cast<const Path*>(e);
    if (!p->data) return {};
    auto box = p->data->getBounds();
    box.x += p->position.x;
    box.y += p->position.y;
    return box;
  } else
    return {};
  return Rect{std::isfinite(center.x) ? center.x - size.width / 2 : 0,
              std::isfinite(center.y) ? center.y - size.height / 2 : 0, size.width, size.height};
}

Matrix Converter::placement(const Layer* layer) const {
  auto m = BuildLayerMatrix(layer);
  if (design) {
    // Frozen design children use constraints relative to the actual padding inset. Keep
    // the resolved translation, including referencePadding and the local subpixel offset.
    if (!layer->includeInLayout && staticLayout) {
      const auto& positioning = Metadata(layer, "stack-positioning");
      if (positioning == "auto" || positioning == "absolute") return m;
    }
    // Ardot records layout offsets separately from authored transforms. Flow positions
    // are produced again by CSS. Only incorporate placement authored on this axis.
    auto generated = layer->layoutPosition();
    if (std::isfinite(generated.x)) m.tx -= generated.x;
    if (std::isfinite(generated.y)) m.ty -= generated.y;
    if (std::isfinite(layer->left)) m.tx += layer->left;
    else if ((std::isfinite(layer->right) || std::isfinite(layer->centerX)) &&
             std::isfinite(generated.x))
      m.tx += generated.x;
    if (std::isfinite(layer->top)) m.ty += layer->top;
    else if ((std::isfinite(layer->bottom) || std::isfinite(layer->centerY)) &&
             std::isfinite(generated.y))
      m.ty += generated.y;
  }
  return m;
}

void Converter::measurePaintPhase(const Layer* view) {
  // A split painter has no layout box of its own. Its geometry (including a curved path)
  // defines the paint origin and size independently of the container's layout.
  if (auto box = SingleGeometry(view->contents)) bounds.emplace(view, *box);
}

Rect Converter::localBounds(const Layer* l) {
  if (auto it = bounds.find(l); it != bounds.end()) return it->second;
  const auto resolved = l->layoutBounds();
  float w = std::isfinite(l->percentWidth) ? resolved.width : l->width;
  float h = std::isfinite(l->percentHeight) ? resolved.height : l->height;
  Rect box = {};
  std::optional<Rect> compGeometry;
  if (l->composition && l->composition->layers.size() == 1) {
    auto* source = l->composition->layers.front();
    if (source && placement(source).isIdentity())
      compGeometry = SingleGeometry(source->contents, design);
  }
  if (std::isfinite(w) && std::isfinite(h)) {
    box = {0, 0, w, h};
    auto m = placement(l);
    if (design && compGeometry && !Translation(m)) {
      auto world = MapBounds(m, *compGeometry);
      if (std::abs(world.width - w) < 1 && std::abs(world.height - h) < 1) box = *compGeometry;
    }
  } else {
    auto* tb = First<TextBox>(l->contents, NodeType::TextBox);
    std::optional<Rect> geometry;
    for (auto* e : l->contents) {
      if (e->nodeType() == NodeType::Rectangle || e->nodeType() == NodeType::Ellipse) {
        geometry = GeometryBounds(e);
        break;
      }
    }
    if (!geometry) {
      auto* group = First<Group>(l->contents, NodeType::Group);
      if (group)
        for (auto* e : group->elements) {
          if (e->nodeType() == NodeType::Rectangle || e->nodeType() == NodeType::Ellipse) {
            geometry = GeometryBounds(e);
            break;
          }
        }
    }
    if (geometry) box = *geometry;
    else if (tb || Metadata(l, "node-type") == "13" || First<Text>(l->contents, NodeType::Text)) {
      MeasureText(l->contents, &box);
      if (tb && std::isfinite(tb->width)) box.width = tb->width;
      if (tb && std::isfinite(tb->height)) box.height = tb->height;
    } else {
      bool first = true;
      for (auto child : expand(l).children) {
        auto b = parentBounds(child.layer, true);
        box = first ? b : Union(box, b);
        first = false;
      }
      if (box.width < 1 && box.height < 1) {
        auto simple = compGeometry ? compGeometry : SingleGeometry(l->contents, design);
        if (simple) box = *simple;
        else if (!design)
          box = {0, 0, resolved.width, resolved.height};
      }
    }
    if (std::isfinite(w)) box.width = w;
    if (std::isfinite(h)) box.height = h;
  }
  bounds.emplace(l, box);
  return box;
}

Rect Converter::parentBounds(const Layer* l, bool maskAware) {
  if (maskAware && l->mask && l->name.rfind("__masked_by", 0) == 0) l = l->mask;
  return MapBounds(placement(l), localBounds(l));
}

Rect Converter::subtreeExtent(const Layer* l) {
  if (auto it = extents.find(l); it != extents.end()) return it->second;
  auto r = parentBounds(l, true);
  auto& children = expand(l);
  if (!children.clip) {
    for (auto child : children.children)
      r = Union(r, MapBounds(placement(l), subtreeExtent(child.layer)));
  }
  extents.emplace(l, r);
  return r;
}
}  // namespace pagx::d2c
