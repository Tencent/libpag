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
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/ModifierResolver.h"
#include "pagx/utils/StringParser.h"

namespace pagx::d2c {
namespace {
std::string Attr(const char* key, const std::string& value) {
  return " " + std::string(key) + "=\"" + value + "\"";
}
std::string Attr(const char* key, float value) {
  return Attr(key, Number(value, 4));
}
std::string RectAttrs(const Rect& r) {
  return Attr("x", r.x) + Attr("y", r.y) + Attr("width", r.width) + Attr("height", r.height);
}
class SvgWriter {
 public:
  explicit SvgWriter(Converter& converter) : converter(converter) {
  }
  std::optional<SvgContent> write(const Layer* root, std::optional<MaskType> mask = {}) {
    auto m = converter.placement(root);
    auto box = converter.parentBounds(root);
    Point origin = Translation(m) ? Point{m.tx, m.ty} : Point{};
    auto body = layer(root, mask, origin);
    if (failed || body.empty()) return {};
    box.x -= origin.x;
    box.y -= origin.y;
    box.width = std::max(box.width, 0.01f);
    box.height = std::max(box.height, 0.01f);
    return SvgContent{box, (defs.empty() ? "" : "<defs>" + defs + "</defs>") + body};
  }

 private:
  Converter& converter;
  size_t count = 0, ids = 0;
  bool failed = false;
  std::string defs;
  std::unordered_set<const Layer*> active;
  std::shared_ptr<PAGXDocument> scratch = {};
  bool tick() {
    if (++count > 1500) failed = true;
    return !failed;
  }
  std::string id() {
    return "__ID" + std::to_string(++ids) + "__";
  }
  std::string geometry(const Element* e) {
    auto b = GeometryBounds(e);
    if (!b) return {};
    if (e->nodeType() == NodeType::Rectangle) {
      float radius =
          std::min({static_cast<const Rectangle*>(e)->roundness, b->width / 2, b->height / 2});
      return "<rect" + RectAttrs(*b) + (radius > 0 ? Attr("rx", radius) : "");
    }
    if (e->nodeType() == NodeType::Ellipse)
      return "<ellipse" + Attr("cx", b->x + b->width / 2) + Attr("cy", b->y + b->height / 2) +
             Attr("rx", b->width / 2) + Attr("ry", b->height / 2);
    auto d = GetPathSVGString(static_cast<const Path*>(e));
    return d.empty() ? "" : "<path" + Attr("d", d);
  }
  std::string source(const ColorSource* color) {
    if (!color) return {};
    if (color->nodeType() == NodeType::SolidColor) {
      auto value = PaintColor(static_cast<const SolidColor*>(color)->color);
      return value.empty() ? "transparent" : value;
    }
    std::string tag, attrs;
    if (color->nodeType() == NodeType::LinearGradient) {
      auto* g = static_cast<const LinearGradient*>(color);
      tag = "linearGradient";
      attrs = Attr("x1", g->startPoint.x) + Attr("y1", g->startPoint.y) +
              Attr("x2", g->endPoint.x) + Attr("y2", g->endPoint.y);
    } else if (color->nodeType() == NodeType::RadialGradient) {
      auto* g = static_cast<const RadialGradient*>(color);
      tag = "radialGradient";
      attrs = Attr("cx", g->center.x) + Attr("cy", g->center.y) + Attr("r", g->radius);
    } else {
      failed = true;
      return {};
    }
    auto* g = static_cast<const Gradient*>(color);
    auto gid = id();
    std::string stops;
    for (auto* stop : g->colorStops) {
      if (auto binding = ColorBinding::Read(stop)) {
        stops += "<stop" + Attr("offset", std::clamp(stop->offset, 0.f, 1.f)) +
                 (binding.property == "stop-color" ? Attr("style", std::string(binding.declaration))
                                                   : Attr("stop-color", binding.cssValue())) + "/>";
        continue;
      }
      auto c = stop->color;
      c.alpha = 1;
      stops += "<stop" + Attr("offset", std::clamp(stop->offset, 0.f, 1.f)) +
               Attr("stop-color", PaintColor(c)) + Attr("stop-opacity", Alpha(stop->color.alpha)) +
               "/>";
    }
    if (!g->matrix.isIdentity()) attrs += Attr("gradientTransform", MatrixCSS(g->matrix));
    defs += "<" + tag + Attr("id", gid) +
            Attr("gradientUnits", g->fitsToGeometry ? "objectBoundingBox" : "userSpaceOnUse") +
            attrs + ">" + stops + "</" + tag + ">";
    return "url(#" + gid + ")";
  }
  std::string painter(const Element* e, bool contour) {
    if (e->nodeType() == NodeType::Fill) {
      auto* f = static_cast<const Fill*>(e);
      auto binding = contour ? ColorBinding{} : ColorBinding::Read(f, f->color);
      auto col = contour ? "white" : binding ? binding.cssValue() : source(f->color);
      if (col.empty()) return {};
      return (binding.property == "fill" ? Attr("style", std::string(binding.declaration))
                                         : Attr("fill", col)) +
             (contour || f->alpha >= 1 ? "" : Attr("fill-opacity", Alpha(f->alpha))) +
             (f->fillRule == FillRule::EvenOdd ? Attr("fill-rule", "evenodd") : "");
    }
    auto* s = static_cast<const Stroke*>(e);
    auto binding = contour ? ColorBinding{} : ColorBinding::Read(s, s->color);
    auto col = contour ? "white" : binding ? binding.cssValue() : source(s->color);
    if (col.empty() || s->width <= 0) return {};
    std::string attrs =
        Attr("fill", "none") +
        (binding.property == "stroke" ? Attr("style", std::string(binding.declaration))
                                      : Attr("stroke", col)) +
        Attr("stroke-width", s->align == StrokeAlign::Center ? s->width : 2 * s->width);
    if (!contour && s->alpha < 1) attrs += Attr("stroke-opacity", Alpha(s->alpha));
    if (!s->dashes.empty()) {
      std::string d;
      for (auto v : s->dashes) {
        if (!d.empty()) d += ' ';
        d += Number(v, 3);
      }
      attrs += Attr("stroke-dasharray", d);
      if (s->dashOffset) attrs += Attr("stroke-dashoffset", s->dashOffset);
    }
    return attrs + Attr("stroke-linecap", LineCapToString(s->cap)) +
           Attr("stroke-linejoin", LineJoinToString(s->join)) +
           Attr("stroke-miterlimit", s->miterLimit);
  }
  // As in the native renderer, expand a non-centered stroke to twice its width and keep
  // only the requested side of the original path. The cutout must leave paints below intact.
  std::string strokeClip(const Element* element, const std::string& shape, const Stroke* stroke) {
    if (!stroke || stroke->align == StrokeAlign::Center) return {};
    auto key = id();
    if (stroke->align == StrokeAlign::Inside) {
      defs += "<clipPath" + Attr("id", key) + ">" + shape + "/></clipPath>";
      return Attr("clip-path", "url(#" + key + ")");
    }
    // geometry() only emits elements with known bounds.
    auto bounds = *GeometryBounds(element);
    auto pad = stroke->width * std::max(2.f, stroke->miterLimit);
    auto region = RectAttrs(
        {bounds.x - pad, bounds.y - pad, bounds.width + pad * 2, bounds.height + pad * 2});
    defs += "<mask" + Attr("id", key) + Attr("maskUnits", "userSpaceOnUse") +
            Attr("mask-type", "luminance") + region + "><rect" + region + Attr("fill", "white") +
            "/>" + shape + Attr("fill", "black") + "/></mask>";
    return Attr("mask", "url(#" + key + ")");
  }
  // Unpainted groups contribute paths to the following parent painter or boolean operation.
  // Resolve modifiers in a scratch document so separate instances retain their original geometry.
  bool collectGeometry(const Group* group, const Matrix& parent, ModifierResolver& resolver,
                       std::vector<Element*>& out, bool geometryOnly) {
    if (!tick()) return false;
    auto matrix = parent * BuildGroupMatrix(group);
    std::vector<Element*> contents;
    for (auto* e : group->elements) {
      if (!tick()) return false;
      if (e->nodeType() == NodeType::Group) {
        if (!collectGeometry(static_cast<const Group*>(e), Matrix{}, resolver, contents,
                             geometryOnly))
          return false;
      } else if (geometryOnly &&
                 (e->nodeType() == NodeType::Fill || e->nodeType() == NodeType::Stroke)) {
        continue;
      } else if (IsGeometry(e->nodeType()) || e->nodeType() == NodeType::Polystar ||
                 e->nodeType() == NodeType::MergePath || e->nodeType() == NodeType::RoundCorner ||
                 e->nodeType() == NodeType::TrimPath)
        contents.push_back(e);
      else
        return false;
    }
    for (auto* e : resolver.resolve(contents))
      if (IsGeometry(e->nodeType())) out.push_back(resolver.transformGeometry(e, matrix));
    return true;
  }
  std::string scope(const std::vector<Element*>& elements, bool contour) {
    bool modifiers = std::any_of(elements.begin(), elements.end(), [](auto* e) {
      auto t = e->nodeType();
      return t == NodeType::MergePath || t == NodeType::RoundCorner || t == NodeType::TrimPath ||
             t == NodeType::Polystar;
    });
    if (!modifiers) return paintScope(elements, contour);
    if (!scratch) scratch = PAGXDocument::Make(1, 1);
    ModifierResolver resolver(scratch.get());
    std::vector<Element*> flat;
    for (auto* e : elements) {
      if (!tick() || e->nodeType() == NodeType::Repeater) {
        failed = true;
        return {};
      }
      if (e->nodeType() != NodeType::Group) flat.push_back(e);
      else if (!collectGeometry(static_cast<const Group*>(e), Matrix{}, resolver, flat, false)) {
        failed = true;
        return {};
      }
    }
    return paintScope(resolver.resolve(flat), contour);
  }
  std::string paintScope(const std::vector<Element*>& elements, bool contour) {
    auto paintersLeft = std::count_if(elements.begin(), elements.end(), [](auto* e) {
      return e->nodeType() == NodeType::Fill || e->nodeType() == NodeType::Stroke;
    });
    std::vector<std::pair<const Element*, std::string>> paths;
    std::string body;
    for (auto* e : elements) {
      if (failed) return {};
      if (IsGeometry(e->nodeType())) {
        if (!tick()) return {};
        auto g = geometry(e);
        if (!g.empty()) paths.emplace_back(e, std::move(g));
      } else if (e->nodeType() == NodeType::Group) {
        if (!tick()) return {};
        auto* g = static_cast<const Group*>(e);
        auto inner = scope(g->elements, contour);
        auto m = BuildGroupMatrix(g);
        std::string attrs;
        if (!m.isIdentity()) attrs += Attr("transform", MatrixCSS(m));
        if (!contour && g->alpha < 1) attrs += Attr("opacity", Alpha(g->alpha));
        if (!inner.empty()) body += attrs.empty() ? inner : "<g" + attrs + ">" + inner + "</g>";
        // VectorGroup passes transformed geometry to following parent painters. Group opacity
        // affects the group's own painters, while its geometry remains available to the parent.
        if (paintersLeft > 0) {
          if (!scratch) scratch = PAGXDocument::Make(1, 1);
          ModifierResolver resolver(scratch.get());
          std::vector<Element*> inherited;
          if (!collectGeometry(g, Matrix{}, resolver, inherited, true)) {
            failed = true;
            return {};
          }
          for (auto* element : inherited) {
            auto path = geometry(element);
            if (!path.empty()) paths.emplace_back(element, std::move(path));
          }
        }
      } else if (e->nodeType() == NodeType::Fill || e->nodeType() == NodeType::Stroke) {
        --paintersLeft;
        if (paths.empty()) continue;
        auto p = painter(e, contour);
        if (p.empty()) continue;
        auto* stroke = e->nodeType() == NodeType::Stroke ? static_cast<const Stroke*>(e) : nullptr;
        for (auto& [element, shape] : paths) {
          if (!tick()) return {};
          body += shape + p + strokeClip(element, shape, stroke) + "/>";
        }
      } else {
        failed = true;
        return {};
      }
    }
    return body;
  }
  std::string layer(const Layer* l, std::optional<MaskType> mask, Point origin = {},
                    bool flow = false) {
    if (!tick() || !active.insert(l).second ||
        (mask && (l->mask || !l->styles.empty() || !l->filters.empty()))) {
      failed = true;
      return {};
    }
    auto body = scope(l->contents, mask == MaskType::Contour);
    if (l->composition)
      for (auto* c : l->composition->layers)
        if (converter.visible(c)) body += layer(c, mask, {});
    for (auto* c : l->children)
      if (converter.visible(c))
        body += layer(c, mask, {},
                      l->layout != LayoutMode::None && FlowItem(c) && !std::isfinite(c->left) &&
                          !std::isfinite(c->top));
    if (l->hasScrollRect && !body.empty()) {
      auto cid = id();
      defs += "<clipPath" + Attr("id", cid) + "><rect" + RectAttrs(l->scrollRect) + "/></clipPath>";
      body = "<g" + Attr("clip-path", "url(#" + cid + ")") + ">" + body + "</g>";
      if (l->scrollRect.x != 0 || l->scrollRect.y != 0)
        body = "<g" +
               Attr("transform", MatrixCSS(Matrix::Translate(-l->scrollRect.x, -l->scrollRect.y))) +
               ">" + body + "</g>";
    }
    auto m = flow ? BuildLayerMatrix(l) : converter.placement(l);
    m.tx -= origin.x;
    m.ty -= origin.y;
    std::string attrs;
    if (!m.isIdentity()) attrs += Attr("transform", MatrixCSS(m));
    if (l->alpha < 1 && mask != MaskType::Contour) attrs += Attr("opacity", Alpha(l->alpha));
    if (auto blend = BlendModeToMixBlendMode(l->blendMode);
        blend && !mask && l->blendMode != BlendMode::Normal)
      attrs += Attr("style", std::string("mix-blend-mode:") + blend);
    if (!attrs.empty() && !body.empty()) body = "<g" + attrs + ">" + body + "</g>";
    if (l->mask && !mask && !body.empty()) {
      auto inner = layer(l->mask, l->maskType, origin);
      auto mid = id();
      if (inner.empty()) body.clear();
      else {
        defs += "<mask" + Attr("id", mid) +
                " maskUnits=\"userSpaceOnUse\" x=\"-100000\" y=\"-100000\" width=\"200000\" "
                "height=\"200000\"" +
                Attr("mask-type", l->maskType == MaskType::Luminance ? "luminance" : "alpha") +
                ">" + inner + "</mask>";
        body = "<g" + Attr("mask", "url(#" + mid + ")") + ">" + body + "</g>";
      }
    }
    active.erase(l);
    return body;
  }
};
}  // namespace
std::optional<SvgContent> Converter::svg(const Layer* l) {
  return SvgWriter(*this).write(l);
}

// A CSS image keeps the mask independent of the editable DOM below it. Pin the painted
// rectangle in the parent's coordinate system so it neither tiles nor scales with its host.
Style Converter::maskStyle(const Layer* layer, const Rect& bounds) {
  auto* mask = layer->mask;
  auto content = SvgWriter(*this).write(mask, layer->maskType);
  if (!content) return {};
  auto& view = content->bounds;
  auto xml = "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"" + Number(view.x, 4) + " " +
             Number(view.y, 4) + " " + Number(view.width, 4) + " " + Number(view.height, 4) +
             "\">" + content->body + "</svg>";
  auto image = "url('data:image/svg+xml;base64," +
               Base64Encode(reinterpret_cast<const uint8_t*>(xml.data()), xml.size()) + "')";
  auto box = parentBounds(mask);
  Style style;
  for (std::string key : {"mask-", "-webkit-mask-"}) {
    style[key + "image"] = image;
    style[key + "mode"] = layer->maskType == MaskType::Luminance ? "luminance" : "alpha";
    style[key + "position"] = Pixels(box.x - bounds.x) + " " + Pixels(box.y - bounds.y);
    style[key + "size"] = Pixels(box.width) + " " + Pixels(box.height);
    style[key + "repeat"] = "no-repeat";
  }
  return style;
}
}  // namespace pagx::d2c
