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
#include <limits>
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/d2c/D2CColorBinding.h"
#include "pagx/html/d2c/D2CConverter.h"
#include "pagx/nodes/BackgroundBlurStyle.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/ColorMatrixFilter.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/utils/StringParser.h"

namespace pagx::d2c {
namespace {
void Append(std::string& out, const std::string& value, const char* delimiter = ", ") {
  if (value.empty()) return;
  if (!out.empty()) out += delimiter;
  out += value;
}
const Gradient* AsGradient(const ColorSource* c) {
  if (c && (c->nodeType() == NodeType::LinearGradient || c->nodeType() == NodeType::RadialGradient))
    return static_cast<const Gradient*>(c);
  return nullptr;
}

std::string Radii(std::array<float, 4> radii, float cap) {
  for (auto& r : radii) r = std::clamp(r, 0.f, std::max(0.f, cap));
  auto range = std::minmax_element(radii.begin(), radii.end());
  if (*range.second == 0) return {};
  if (*range.second - *range.first < 0.005f) return Pixels(radii[0]);
  std::string result;
  for (float r : radii) Append(result, Pixels(r), " ");
  return result;
}

// nullopt means arbitrary path. An engaged empty string is a square-corner rectangle.
std::optional<std::string> RoundRect(const Path* path, float w, float h) {
  if (!path->data) return {};
  auto& pts = path->data->points();
  auto& verbs = path->data->verbs();
  const float tol = 0.01f;
  if (verbs.size() > 18 || pts.empty() || verbs.empty() || verbs.back() != PathVerb::Close)
    return {};
  auto smoothing = ParseFloatList(Metadata(path, "corner-smoothing"));
  if (!smoothing.empty() && smoothing.front() > 0) return {};
  for (auto p : pts) {
    if (p.x <= -tol || p.x >= w + tol || p.y <= -tol || p.y >= h + tol ||
        std::min({std::abs(p.x), std::abs(p.x - w), std::abs(p.y), std::abs(p.y - h)}) >= tol)
      return {};
  }
  std::vector<Point> ends;
  size_t index = 0;
  for (auto verb : verbs) {
    if (verb == PathVerb::Close) continue;
    if (verb == PathVerb::Quad || (verb == PathVerb::Move && index > 0)) return {};
    index += verb == PathVerb::Cubic ? 3 : 1;
    if (index > pts.size()) return {};
    if (verb == PathVerb::Line && !ends.empty() &&
        std::abs(ends.back().x - pts[index - 1].x) > tol &&
        std::abs(ends.back().y - pts[index - 1].y) > tol)
      return {};
    ends.push_back(pts[index - 1]);
  }
  if (ends.size() < 4 || ends.size() > 16) return {};
  if (std::abs(ends.front().x - ends.back().x) > tol &&
      std::abs(ends.front().y - ends.back().y) > tol)
    return {};
  std::array<float, 4> radii = {};
  size_t i = 0;
  for (Point corner : {Point{0, 0}, Point{w, 0}, Point{w, h}, Point{0, h}}) {
    float r = INFINITY;
    for (auto p : ends)
      if (std::abs(p.y - corner.y) < tol) r = std::min(r, std::abs(p.x - corner.x));
    radii[i++] = std::isfinite(r) && r >= tol ? r : 0;
  }
  return Radii(radii, std::min(w, h) / 2);
}

// Fallback geometry for stars and polygons can carry the same size and corner
// metadata. Require a single perimeter with straight sides and corner-local
// curves. Smoothed corners can use several cubics and overshoot a side slightly.
bool CornerContour(const Path* path, float w, float h, const std::array<float, 4>& radii,
                   float smoothing) {
  if (!path->data || path->renderScale() != 1) return false;
  const auto& verbs = path->data->verbs();
  const auto& pts = path->data->points();
  if (pts.empty() || verbs.size() < 4 || verbs.size() > 18 ||
      verbs.front() != PathVerb::Move || verbs.back() != PathVerb::Close)
    return false;
  const auto origin = path->renderPosition();
  const float tol = 0.01f + std::min(w, h) * 0.003f;
  if (std::abs(origin.x) > tol || std::abs(origin.y) > tol) return false;
  const Point corners[] = {{0, 0}, {w, 0}, {w, h}, {0, h}};
  auto onSide = [tol](float a, float b, float end) {
    return (std::abs(a) <= tol && std::abs(b) <= tol) ||
           (std::abs(a - end) <= tol && std::abs(b - end) <= tol);
  };
  std::array<bool, 4> rounded = {};
  float dx = 0, dy = 0;
  size_t next = 1;
  for (size_t i = 1; i < verbs.size(); ++i) {
    const auto verb = verbs[i];
    if (verb == PathVerb::Move || (verb == PathVerb::Close && i + 1 != verbs.size())) return false;
    const size_t start = next - 1;
    if (verb != PathVerb::Close)
      next += verb == PathVerb::Cubic ? 3 : verb == PathVerb::Quad ? 2 : 1;
    if (next > pts.size()) return false;
    const auto a = pts[start];
    const auto b = verb == PathVerb::Close ? pts.front() : pts[next - 1];
    dx += std::abs(a.x - b.x);
    dy += std::abs(a.y - b.y);
    if (verb == PathVerb::Line || verb == PathVerb::Close) {
      if (a != b && !onSide(a.x, b.x, w) && !onSide(a.y, b.y, h)) return false;
      continue;
    }
    size_t c = 0;
    for (; c < radii.size(); ++c) {
      const auto span = radii[c] * (1 + smoothing) + tol;
      if (radii[c] > 0 && std::all_of(pts.begin() + start, pts.begin() + next, [&](Point p) {
            return p.x >= -tol && p.x <= w + tol && p.y >= -tol && p.y <= h + tol &&
                   std::abs(p.x - corners[c].x) <= span && std::abs(p.y - corners[c].y) <= span;
          }))
        break;
    }
    if (c == radii.size()) return false;
    rounded[c] = true;
  }
  for (size_t c = 0; c < radii.size(); ++c)
    if (radii[c] > 0 && !rounded[c]) return false;
  // The endpoints of a rounded rectangle traverse each axis twice.
  return next == pts.size() && std::abs(dx - 2 * w) <= tol && std::abs(dy - 2 * h) <= tol;
}

std::string MetadataRadius(const Path* path, const Node* node, float w, float h) {
  auto numbers = ParseFloatList(Metadata(path, "size"));
  if (numbers.empty() && path != node) numbers = ParseFloatList(Metadata(node, "size"));
  if (numbers.size() != 2 || !(numbers[0] > 0 && numbers[1] > 0) ||
      std::abs(numbers[0] - w) > 1.5f || std::abs(numbers[1] - h) > 1.5f)
    return {};
  auto value = ParseFloatList(Metadata(node, "corner-radius"));
  std::array<float, 4> radii;
  radii.fill(value.size() == 1 && std::isfinite(value[0]) ? value[0] : 0.f);
  if (Metadata(node, "rectangle-corner-radii-independent") == "true") {
    int i = 0;
    for (auto key : {"top-left", "top-right", "bottom-right", "bottom-left"}) {
      auto v = ParseFloatList(Metadata(node, std::string("rectangle-") + key + "-corner-radius"));
      if (v.size() == 1 && std::isfinite(v.front()) && v.front() >= 0) radii[i] = v.front();
      ++i;
    }
  }
  auto smoothing = ParseFloatList(Metadata(node, "corner-smoothing"));
  if (!CornerContour(path, numbers[0], numbers[1], radii,
                     smoothing.empty() ? 0 : std::clamp(smoothing.front(), 0.f, 1.f)))
    return {};
  // CSS scales overlapping pairs together. A single corner can exceed half the short edge.
  return Radii(radii, std::min(numbers[0], numbers[1]));
}
struct LinearProjection {
  double angle;
  double start;
  double step;
};

// A maps gradient coordinates into local pixels. The CSS gradient line is normal to
// equal-color lines, so its direction transforms by inverse transpose, not by A.
std::optional<LinearProjection> ProjectLinear(const LinearGradient& g, const Rect& box) {
  if (!(box.width > 0 && box.height > 0)) return {};
  const auto& m = g.matrix;
  const double sx = g.fitsToGeometry ? std::max(box.width, 1.f / 16) : 1;
  const double sy = g.fitsToGeometry ? std::max(box.height, 1.f / 16) : 1;
  const double a = sx * m.a, b = sy * m.b, c = sx * m.c, d = sy * m.d;
  const double det = a * d - b * c;
  if (std::abs(det) <=
      std::numeric_limits<double>::epsilon() * (std::abs(a * d) + std::abs(b * c))) {
    return {};
  }
  const double vx = static_cast<double>(g.endPoint.x) - g.startPoint.x;
  const double vy = static_cast<double>(g.endPoint.y) - g.startPoint.y;
  const double lengthSquared = vx * vx + vy * vy;
  if (lengthSquared <= 1.0 / (32768.0 * 32768.0)) return {};
  const double qx = (d * vx - b * vy) / (det * lengthSquared);
  const double qy = (a * vy - c * vx) / (det * lengthSquared);
  // Non-fitted gradients share their layer's coordinate system across paint boxes.
  const double x =
      a * g.startPoint.x + c * g.startPoint.y + sx * m.tx - (g.fitsToGeometry ? 0 : box.x);
  const double y =
      b * g.startPoint.x + d * g.startPoint.y + sy * m.ty - (g.fitsToGeometry ? 0 : box.y);
  const double center = qx * (box.width * 0.5 - x) + qy * (box.height * 0.5 - y);
  const double span = std::abs(qx) * box.width + std::abs(qy) * box.height;
  if (!(span > 0) || !std::isfinite(span) || !std::isfinite(center)) return {};
  const auto angle = std::atan2(qx, -qy) * 180 / 3.141592653589793;
  return LinearProjection{std::fmod(angle + 360, 360), 0.5 - center / span, 1 / span};
}

void Fills(const std::vector<Element*>& elements, const Rect& box, HTMLD2CFrameReport* report,
           std::vector<std::string>& backgrounds) {
  for (auto* e : elements)
    if (e->nodeType() == NodeType::Fill) {
      auto* f = static_cast<const Fill*>(e);
      auto color = PaintValue(f, f->color, f->alpha, box, report);
      if (!color.empty()) backgrounds.push_back(std::move(color));
    }
}
void GroupPaint(const Group* group, const Rect& box, HTMLD2CFrameReport* report,
                std::vector<std::string>& backgrounds,
                std::string& radius, std::string& edges) {
  const Element* geometry = nullptr;
  for (auto* e : group->elements)
    if (IsGeometry(e->nodeType())) {
      if (geometry) return;
      geometry = e;
    }
  if (!geometry) return;
  auto rect = GeometryBounds(geometry);
  if (!rect) return;
  if (geometry->nodeType() == NodeType::Path) {
    auto* p = static_cast<const Path*>(geometry);
    auto* f = First<Fill>(group->elements, NodeType::Fill);
    if (f) {
      auto color = FirstColor(f, f->color, f->alpha);
      std::string offset;
      if (rect->height <= 2 && rect->x <= 1 && Right(*rect) >= box.width - 1) {
        if (std::abs(Bottom(*rect) - box.height) <= 1) offset = "0 " + Pixels(-rect->height);
        else if (std::abs(rect->y) <= 1)
          offset = "0 " + Pixels(rect->height);
      } else if (rect->width <= 2 && rect->y <= 1 && Bottom(*rect) >= box.height - 1) {
        if (std::abs(Right(*rect) - box.width) <= 1) offset = Pixels(-rect->width) + " 0";
        else if (std::abs(rect->x) <= 1)
          offset = Pixels(rect->width) + " 0";
      }
      if (!offset.empty() && !color.empty()) {
        Append(edges, "inset " + offset + " 0 0 " + color);
        return;
      }
    }
    auto rounded = RoundRect(p, box.width, box.height);
    auto corners = rounded ? *rounded : MetadataRadius(p, p, box.width, box.height);
    if (!rounded && corners.empty()) return;
    if (radius.empty()) radius = corners;
  } else if (geometry->nodeType() == NodeType::Rectangle && std::abs(rect->x) <= 1 &&
             std::abs(rect->y) <= 1 && std::abs(rect->width - box.width) <= 1 &&
             std::abs(rect->height - box.height) <= 1) {
    auto r = static_cast<const Rectangle*>(geometry)->roundness;
    if (r > 0 && radius.empty()) radius = Pixels(std::min({r, box.width / 2, box.height / 2}));
  } else
    return;
  Fills(group->elements, box, report, backgrounds);
}
template <typename Shadow>
std::string ShadowValue(const Shadow* s) {
  auto color = PaintColor(s->color);
  if (color.empty()) return {};
  return Pixels(s->offsetX) + " " + Pixels(s->offsetY) + " " +
         Pixels(2 * BlurRadius(s->blurX, s->blurY)) +
         (s->spread != 0 ? " " + Pixels(s->spread) : "") + " " + color;
}
void AddLayerEffects(Style& css, const Layer* l, const Layer* src, std::string shadows) {
  std::string filters;
  for (auto* layer : {l, src}) {
    for (auto* e : layer->styles) {
      if (e->nodeType() == NodeType::DropShadowStyle)
        Append(shadows, ShadowValue(static_cast<const DropShadowStyle*>(e)));
      if (e->nodeType() == NodeType::InnerShadowStyle) {
        auto value = ShadowValue(static_cast<const InnerShadowStyle*>(e));
        if (!value.empty()) Append(shadows, "inset " + value);
      }
      if (e->nodeType() == NodeType::BackgroundBlurStyle) {
        auto* b = static_cast<const BackgroundBlurStyle*>(e);
        auto r = BlurRadius(b->blurX, b->blurY);
        if (r > 0) css["backdrop-filter"] = "blur(" + Pixels(r) + ")";
      }
    }
    for (auto* e : layer->filters) {
      if (e->nodeType() == NodeType::BlurFilter) {
        auto* b = static_cast<const BlurFilter*>(e);
        auto r = BlurRadius(b->blurX, b->blurY);
        if (r > 0) Append(filters, "blur(" + Pixels(r) + ")", " ");
      } else if (e->nodeType() == NodeType::ColorMatrixFilter) {
        auto& m = static_cast<const ColorMatrixFilter*>(e)->matrix;
        bool brightness = true;
        for (size_t i = 0; i < m.size(); ++i) {
          auto expected = (i == 0 || i == 6 || i == 12) ? m[0] : i == 18 ? 1.f : 0.f;
          brightness = brightness && std::abs(m[i] - expected) < 0.001f;
        }
        if (brightness && std::abs(m[0] - 1) > 0.001f)
          Append(filters, "brightness(" + Number(m[0], 3) + ")", " ");
      }
    }
    if (l == src) break;
  }
  if (!shadows.empty()) css["box-shadow"] = std::move(shadows);
  if (!filters.empty()) css["filter"] = std::move(filters);
}
}  // namespace

const Layer* PaintSource(const Layer* l) {
  if (l->composition && !l->composition->layers.empty() && l->contents.empty())
    return l->composition->layers.front();
  return l;
}
bool IsGeometry(NodeType type) {
  return type == NodeType::Rectangle || type == NodeType::Ellipse || type == NodeType::Path;
}
const Element* FirstGeometry(const Layer* l) {
  for (auto* e : l->contents)
    if (IsGeometry(e->nodeType())) return e;
  return nullptr;
}
float BlurRadius(float x, float y) {
  return x > 0 && y > 0 ? (x + y) / 2 : std::max(x, y);
}
std::string PaintColor(const Color& color, float alpha) {
  float a = color.alpha * alpha;
  if (a <= 0) return {};
  if (color.colorSpace != ColorSpace::SRGB) return ColorToRGBA(color, alpha);
  if (a >= 1) return ColorToHexString(color);
  int r, g, b;
  ColorToRGB(color, r, g, b);
  return "rgba(" + std::to_string(r) + "," + std::to_string(g) + "," + std::to_string(b) + "," +
         Alpha(a) + ")";
}
std::string FirstColor(const Node* owner, const ColorSource* c, float alpha) {
  if (auto binding = ColorBinding::Read(owner, c)) return binding.cssValue(alpha);
  if (!c) return {};
  if (c->nodeType() == NodeType::SolidColor)
    return PaintColor(static_cast<const SolidColor*>(c)->color, alpha);
  auto* grad = AsGradient(c);
  if (grad && !grad->colorStops.empty()) {
    auto* stop = grad->colorStops.front();
    auto binding = ColorBinding::Read(stop);
    return binding ? binding.cssValue(alpha) : PaintColor(stop->color, alpha);
  }
  return {};
}
std::string PaintValue(const Node* owner, const ColorSource* c, float alpha, const Rect& box,
                       HTMLD2CFrameReport* report) {
  if (auto binding = ColorBinding::Read(owner, c)) return binding.cssValue(alpha);
  auto* g = AsGradient(c);
  if (!g) return FirstColor(owner, c, alpha);
  if (g->colorStops.empty()) {
    if (report) report->diagnostics.push_back("empty gradient: " + g->id);
    return {};
  }
  if (g->colorStops.size() == 1) return FirstColor(owner, c, alpha);
  auto w = box.width, h = box.height;
  float sx = g->fitsToGeometry ? w : 1.f, sy = g->fitsToGeometry ? h : 1.f;
  double start = 0, step = 1;
  std::string desc;
  if (c->nodeType() == NodeType::LinearGradient) {
    auto projection = ProjectLinear(*static_cast<const LinearGradient*>(g), box);
    if (!projection) {
      if (report) report->diagnostics.push_back("degenerate linear gradient: " + g->id);
      return FirstColor(owner, c, alpha);
    }
    start = projection->start;
    step = projection->step;
    desc = "linear-gradient(" + Number(projection->angle, 4) + "deg";
  } else {
    auto* radial = static_cast<const RadialGradient*>(g);
    auto p = g->matrix.mapPoint(radial->center);
    auto rx = std::hypot(g->matrix.a, g->matrix.b) * radial->radius * sx;
    auto ry = std::hypot(g->matrix.c, g->matrix.d) * radial->radius * sy;
    desc = "radial-gradient(" + Pixels(std::max(1.f, rx)) + " " + Pixels(std::max(1.f, ry)) +
           " at " + Pixels(p.x * sx) + " " + Pixels(p.y * sy);
  }
  for (auto* stop : g->colorStops) {
    auto binding = ColorBinding::Read(stop);
    auto color = binding ? binding.cssValue(alpha) : PaintColor(stop->color, alpha);
    const double percent = 100 * (start + stop->offset * step);
    if (!std::isfinite(percent)) {
      if (report) report->diagnostics.push_back("invalid gradient offset: " + g->id);
      return FirstColor(owner, c, alpha);
    }
    desc += ", " + (color.empty() ? "transparent" : color) + " " +
            Number(percent, c->nodeType() == NodeType::LinearGradient ? 4 : 1) + "%";
  }
  return desc + ")";
}

Style Converter::containerPaint(const Layer* l, const Rect& bounds, bool separatePaint) {
  if (!separatePaint) return paint(l, bounds, false);
  Style css;
  AddLayerEffects(css, l, l, {});
  return css;
}

Style Converter::paint(const Layer* l, const Rect& box, bool shape) {
  auto* src = PaintSource(l);
  Style css;
  std::string shadows, edges, radius, clip;
  std::vector<std::string> backgrounds;
  auto w = box.width, h = box.height;
  bool line = shape && std::min(w, h) <= 2;
  auto* geo = FirstGeometry(src);
  const auto hasStroke = std::any_of(src->contents.begin(), src->contents.end(), [](auto* e) {
    return e->nodeType() == NodeType::Stroke && static_cast<const Stroke*>(e)->width > 0;
  });
  if (geo) {
    if (geo->nodeType() == NodeType::Ellipse) radius = "50%";
    else if (geo->nodeType() == NodeType::Rectangle) {
      auto r = static_cast<const Rectangle*>(geo)->roundness;
      if (r > 0) radius = Pixels(std::min({r, w / 2, h / 2}));
    } else if (!line) {
      auto* p = static_cast<const Path*>(geo);
      auto round = RoundRect(p, w, h);
      if (round) radius = *round;
      else {
        // A shadow follows the CSS box, not the clip path. Let SVG or the host
        // paint the stroke around the actual path.
        if (shape && hasStroke) return {};
        auto d = GetPathSVGString(p);
        if (shape) {
          if (d.empty() || d.size() >= 6000) return {};
          auto* fill = First<Fill>(src->contents, NodeType::Fill);
          clip = fill && fill->fillRule == FillRule::EvenOdd ? "path(evenodd, \"" : "path(\"";
          clip += d + "\")";
        } else {
          const Node* owner = p;
          if (Metadata(p, "corner-radius").empty() &&
              Metadata(p, "rectangle-corner-radii-independent").empty())
            owner = src;
          // localBounds can describe just the children of a hugging container.
          // The resolved host includes layout padding and the layer's own path.
          auto host = l->layoutBounds();
          if (!std::isfinite(l->width) && host.width > 0) w = host.width;
          if (!std::isfinite(l->height) && host.height > 0) h = host.height;
          radius = MetadataRadius(p, owner, w, h);
          auto smoothing = ParseFloatList(Metadata(owner, "corner-smoothing"));
          if (!radius.empty() && !smoothing.empty() && smoothing.front() > 0 && diagnostics)
            diagnostics->diagnostics.push_back("smoothed corners approximated by border-radius: " +
                                                l->id);
        }
      }
    }
  }
  Fills(src->contents, box, diagnostics, backgrounds);
  if (!geo && !shape)
    for (auto* e : src->contents)
      if (e->nodeType() == NodeType::Group)
        GroupPaint(static_cast<const Group*>(e), localBounds(l), diagnostics, backgrounds, radius,
                   edges);
  for (size_t i = backgrounds.size(); i > 0; --i) {
    const auto& bg = backgrounds[i - 1];
    Append(css["background"], i == 1 || bg.find("gradient(") != std::string::npos
                                  ? bg
                                  : "linear-gradient(" + bg + "," + bg + ")");
  }
  if (auto* fill = First<Fill>(src->contents, NodeType::Fill); fill && backgrounds.size() == 1) {
    auto binding = ColorBinding::Read(fill, fill->color);
    if (binding.property == "background-color") {
      css.erase("background");
      css.insert(binding.cssProperty("background-color", fill->alpha));
    }
  }
  for (auto it = src->contents.rbegin(); it != src->contents.rend(); ++it)
    if ((*it)->nodeType() == NodeType::Stroke) {
      auto* s = static_cast<const Stroke*>(*it);
      auto color = FirstColor(s, s->color, s->alpha);
      if (color.empty() || s->width <= 0) continue;
      if (line) css.emplace("background", color);
      else if (!s->dashes.empty() && !css.count("outline")) {
        css["outline"] = Pixels(s->width) + " dashed " + color;
        css["outline-offset"] = Pixels(s->align == StrokeAlign::Outside  ? 0
                                       : s->align == StrokeAlign::Center ? -s->width / 2
                                                                         : -s->width);
      } else {
        auto width = s->align == StrokeAlign::Center ? s->width / 2 : s->width;
        auto edge = "0 0 0 " + Pixels(width) + " " + color;
        if (s->align != StrokeAlign::Outside) Append(shadows, "inset " + edge);
        if (s->align != StrokeAlign::Inside) Append(shadows, edge);
      }
    }
  Append(edges, shadows);
  AddLayerEffects(css, l, src, std::move(edges));
  if (!css.empty()) {
    if (!radius.empty()) css["border-radius"] = radius;
    if (!clip.empty()) css["clip-path"] = clip;
  }
  return css;
}

}  // namespace pagx::d2c
