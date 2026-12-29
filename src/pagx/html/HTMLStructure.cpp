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

#include "pagx/html/HTMLStructure.h"
#include "pagx/html/HTMLResourceLocator.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include "pagx/html/HTMLTextBox.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Text.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/StringParser.h"
#include "tgfx/core/UTF.h"

namespace pagx {
namespace {
using d2c::Metadata;
using d2c::Pixels;

bool Protected(const Layer* l) {
  return l->hasScrollRect || l->clipToBounds || l->mask || l->composition || l->externalDoc ||
         !l->filters.empty() || !l->styles.empty() || l->blendMode != BlendMode::Normal ||
         HasLayer3DTransform(l) || !d2c::Translation(BuildLayerMatrix(l));
}

// One logical character per independently positioned glyph. Complex scripts, directional
// controls, combining marks, variation selectors and ligatures stay with the original writer.
bool SimpleCharacter(uint32_t cp) {
  return (cp >= 0x20 && cp <= 0x7e) || (cp >= 0x2010 && cp <= 0x201f) ||
         (cp >= 0x3000 && cp <= 0x303f) || (cp >= 0x3400 && cp <= 0x9fff) ||
         (cp >= 0xff01 && cp <= 0xff60);
}

bool ReadText(const std::vector<Element*>& elements, const Text*& text, const Fill*& fill,
              const TextBox*& box, bool& ownsTextBox) {
  for (auto* e : elements) {
    switch (e->nodeType()) {
      case NodeType::Text:
        if (text) return false;
        text = static_cast<const Text*>(e);
        break;
      case NodeType::Fill:
        if (fill) return false;
        fill = static_cast<const Fill*>(e);
        if (!fill->color || fill->color->nodeType() != NodeType::SolidColor ||
            fill->blendMode != BlendMode::Normal)
          return false;
        break;
      case NodeType::TextBox:
      case NodeType::Group: {
        auto* group = static_cast<const Group*>(e);
        const auto* previousText = text;
        if (e->nodeType() == NodeType::TextBox) {
          if (box) return false;
          box = static_cast<const TextBox*>(e);
          if (box->writingMode != WritingMode::Horizontal || box->rotation != 0 || box->skew != 0 ||
              box->anchor != Point{} || box->scale != Point{1, 1})
            return false;
        } else if (!BuildGroupMatrix(group).isIdentity() || !group->padding.isZero()) {
          return false;
        }
        if (group->alpha != 1 || !ReadText(group->elements, text, fill, box, ownsTextBox))
          return false;
        if (group == box) {
          ownsTextBox = text != previousText;
          if (!ownsTextBox && (!BuildGroupMatrix(group).isIdentity() || !group->padding.isZero()))
            return false;
        }
        break;
      }
      default:
        return false;
    }
  }
  return true;
}

std::string Attribute(const std::string& name, const std::string& value) {
  return " " + name + "=\"" + HTMLBuilder::EscapeAttr(value) + "\"";
}

// CSS percentages and opposing edges must continue to resolve against the outer layer after a
// resize. LayoutNode rounds allocated extents up to whole pixels.
void AppendTextBoxAxis(std::string& css, const char* extent, const char* start, const char* end,
                       float percent, float leading, float trailing) {
  const std::string prefix = std::string(";") + extent + ":";
  if (std::isfinite(leading) && std::isfinite(trailing)) {
    css += std::string(";") + start + ":" + Pixels(std::round(leading));
    css += std::string(";") + end + ":" + Pixels(trailing);
    const auto inset = leading + trailing;
    const auto size = inset == 0 ? "100%" : "calc(100% - " + Pixels(inset) + ")";
    css += prefix + "round(up," + size + ",1px)";
  } else {
    if (std::isfinite(percent)) {
      const auto size = FloatToString(percent) + "%";
      css += prefix + "round(up," + size + ",1px)";
    }
    if (std::isfinite(trailing)) {
      css += std::string(";") + start + ":auto;" + end + ":" + Pixels(trailing);
    }
  }
}
}  // namespace

bool HTMLStructure::Enabled(const HTMLExportRequest& o) {
  return o.text != HTMLTextMode::Preserve || o.layout == HTMLLayoutMode::Infer || o.semantics ||
         o.controls || o.templates || o.cullOccluded || o.graphics == HTMLGraphicsMode::Handoff ||
         o.names || o.colorBindings || o.svgIcons || o.googleFonts || o.fit != HTMLD2CFit::None;
}

HTMLStructure::HTMLStructure(PAGXDocument& doc, const d2c::Frame& frame, const HTMLExportRequest& o,
                             d2c::Converter* cv, HTMLWriterContext& context)
    : options(o), ctx(context) {
  if (cv && (o.semantics || o.controls || o.graphics == HTMLGraphicsMode::Handoff)) {
    HTMLD2CFrameReport hints;
    auto tree = cv->buildPage(frame, hints);
    std::function<void(const d2c::D2CNode&)> visit = [&](const auto& n) {
      if (n.source && !n.partialLayerPaint) {
        if (o.semantics && !n.tag.empty()) roles.try_emplace(n.source, n.tag);
        if (o.controls && n.kind == d2c::Kind::Input) {
          roles[n.source] = "input";
          if (n.email) emailFields.insert(n.source);
        }
        if (o.controls && n.tag == "button") roles[n.source] = "button";
        if (o.graphics == HTMLGraphicsMode::Handoff && n.canExport() &&
            !(n.useImageAsset && ctx.resources->imageBytes(n.image, &ctx.resourceError))) {
          slots[n.source] = n.largeImage || n.image ? "png" : "svg";
          if (n.useImageAsset && n.image) slotImages[n.source] = n.image->filePath;
        }
      }
      for (const auto& c : n.children) visit(c);
    };
    visit(tree);
  }
  std::vector<const Layer*> order;
  std::set<const Layer*> seen;
  std::function<void(const Layer*)> walk = [&](const Layer* l) {
    if (!l || !seen.insert(l).second) return;
    if (cv && cv->omitted(l)) excludedFromFlow.insert(l);
    if (cv && o.cullOccluded && o.text == HTMLTextMode::Preserve && cv->omitted(l) &&
        std::string(cv->omitted(l)) == "covered")
      covered.insert(l);
    if (l->composition)
      for (auto* c : l->composition->layers) walk(c);
    for (auto* c : l->children) walk(c);
    order.push_back(l);
  };
  if (frame.layer) walk(frame.layer);
  else
    for (auto* l : doc.layers) walk(l);
  std::function<bool(const std::vector<Element*>&)> collectText = [&](const auto& elements) {
    bool found = false;
    for (auto* e : elements) {
      if (e->nodeType() == NodeType::Text) {
        found = true;
        auto* t = static_cast<const Text*>(e);
        if (o.googleFonts && !t->fontFamily.empty())
          fontWeights[t->fontFamily].insert(ParseFontStyleToCSS(t->fontStyle).weight);
      } else if (e->nodeType() == NodeType::Group || e->nodeType() == NodeType::TextBox) {
        found |= collectText(static_cast<const Group*>(e)->elements);
      }
    }
    return found;
  };
  for (auto* l : order) {
    if (l->visible && (o.googleFonts || o.text != HTMLTextMode::Preserve || o.controls) &&
        collectText(l->contents)) {
      textLayers.insert(l);
      auto role = roles.find(l);
      if (!slots.count(l) && (o.text != HTMLTextMode::Preserve ||
                              (o.controls && role != roles.end() && role->second == "input")))
        paragraph(l);
    }
    if (o.layout == HTMLLayoutMode::Infer && cv && cv->canReflow()) {
      infer(l, l->children);
      collectGrowth(l);
    }
  }
  if (!frame.layer && cv && cv->canReflow() && o.layout == HTMLLayoutMode::Infer)
    infer(nullptr, doc.layers);
}

bool HTMLStructure::paragraph(const Layer* l) {
  if (!l->children.empty() || Protected(l) || l->alpha != 1 || !l->padding.isZero()) return false;
  Paragraph p;
  if (!ReadText(l->contents, p.text, p.fill, p.box, p.ownsTextBox) || !p.text ||
      p.text->text.empty())
    return false;
  if (p.box && !p.ownsTextBox) {
    const auto bounds = l->layoutBounds();
    // Flex and percent allocations round up. A fractional design descriptor can represent
    // that same allocation, while an independently authored fixed extent is exact.
    auto matches = [](float descriptor, float authored, float allocated) {
      return !std::isfinite(descriptor) || descriptor == allocated ||
             (authored != allocated && std::ceil(descriptor) == allocated);
    };
    if (p.box->hasConstraints() || !matches(p.box->width, l->width, bounds.width) ||
        !matches(p.box->height, l->height, bounds.height))
      return false;
  }
  // A sibling TextBox without text is a layout descriptor for positioned design glyphs.
  // A TextBox containing the text is a distinct coordinate system and owns its line breaks.
  if (p.ownsTextBox &&
      (std::find(l->contents.begin(), l->contents.end(), p.box) == l->contents.end() ||
       !std::isnan(p.box->centerX) || !std::isnan(p.box->centerY) ||
       p.box->paragraphAlign != ParagraphAlign::Near || !p.text->glyphRuns.empty() ||
       (l->contentsPadding && !l->contentsPadding->isZero())))
    return false;
  auto* t = p.text;
  if (t->fontSize <= 0 || !std::isfinite(t->fontSize)) return false;
  p.flexible = Metadata(l, "text-auto-resize") == "height" ||
               Metadata(l, "cocraft-height-size-type") == "hug" ||
               (std::isnan(l->height) && (!p.box || std::isnan(p.box->height)));
  if (p.ownsTextBox && (std::isfinite(p.box->height) || std::isfinite(p.box->percentHeight) ||
                        (std::isfinite(p.box->top) && std::isfinite(p.box->bottom)))) {
    p.flexible = false;
  }
  p.lineHeight = p.box ? p.box->lineHeight : 0;
  if (options.text == HTMLTextMode::Editable && t->glyphRuns.empty()) {
    // Runtime-shaped text can already be emitted as Unicode by the fidelity writer. Keep its
    // original host whenever the browser paragraph cannot reproduce the author's placement.
    const auto origin = t->renderPosition();
    if (origin.x != 0 || origin.y != 0 || t->renderFontSize() != t->fontSize ||
        t->baseline != TextBaseline::LineBox || t->textAnchor != TextAnchor::Start || t->fauxBold ||
        t->fauxItalic || (p.box && p.box->paragraphAlign != ParagraphAlign::Near))
      return false;
  }
  if (options.text == HTMLTextMode::Editable && !t->glyphRuns.empty()) {
    if (t->fauxItalic || t->fauxBold) return false;
    auto origin = t->renderPosition();
    for (auto* run : t->glyphRuns) {
      if (!run || !run->font || run->font->unitsPerEm == 0 || run->fontSize != t->fontSize ||
          !run->rotations.empty() || !run->skews.empty() || !run->scales.empty() ||
          (p.font && p.font != run->font))
        return false;
      p.font = run->font;
      float advance = 0;
      for (size_t i = 0; i < run->glyphs.size(); ++i) {
        auto gid = run->glyphs[i];
        if (!gid || gid > p.font->glyphs.size()) return false;
        auto* glyph = p.font->glyphs[gid - 1];
        if (!glyph || glyph->image) return false;
        float x = run->x + origin.x, y = run->y + origin.y;
        if (run->positions.empty() && run->xOffsets.empty()) x += advance;
        if (i < run->xOffsets.size()) x += run->xOffsets[i];
        if (i < run->positions.size()) {
          x += run->positions[i].x;
          y += run->positions[i].y;
        }
        if (!std::isfinite(x) || !std::isfinite(y)) return false;
        p.glyphs.push_back({0, gid, x, y, {}});
        advance += glyph->advance * run->fontSize / p.font->unitsPerEm;
      }
    }
    // The export format allows glyphs to be grouped by font or atlas order across lines.
    std::stable_sort(p.glyphs.begin(), p.glyphs.end(), [](const auto& a, const auto& b) {
      auto ay = std::round(a.y * 64), by = std::round(b.y * 64);
      return ay == by ? a.x < b.x : ay < by;
    });
    std::map<uint32_t, uint16_t> mapping;
    auto ptr = t->text.data(), end = ptr + t->text.size();
    auto& existing = fonts[p.font];
    for (auto& g : p.glyphs) {
      if (ptr == end) return false;
      auto start = ptr;
      auto cp = tgfx::UTF::NextUTF8(&ptr, end);
      if (cp < 0 || !SimpleCharacter(cp)) return false;
      g.character = static_cast<uint32_t>(cp);
      g.value.assign(start, ptr);
      auto [it, added] = mapping.emplace(cp, g.glyph);
      if ((!added && it->second != g.glyph) || (existing.count(cp) && existing.at(cp) != g.glyph))
        return false;
    }
    if (ptr != end || p.glyphs.empty()) return false;
    existing.insert(mapping.begin(), mapping.end());
  }
  if (p.lineHeight <= 0)
    p.lineHeight = p.glyphs.empty()
                       ? t->fontSize * 1.2f
                       : (p.glyphs.back().y == p.glyphs.front().y ? l->layoutBounds().height
                                                                  : t->fontSize * 1.2f);
  paragraphs.emplace(l, std::move(p));
  return true;
}

const std::map<uint32_t, uint16_t>* HTMLStructure::aliases(const Font* f) const {
  auto it = fonts.find(f);
  return it == fonts.end() ? nullptr : &it->second;
}

bool HTMLStructure::editable(const Layer* l) const {
  auto it = paragraphs.find(l);
  return it != paragraphs.end() && (!it->second.font || ctx.woff2Fonts.count(it->second.font));
}

void HTMLStructure::infer(const Layer* l, const std::vector<Layer*>& children) {
  if ((l && (l->layout != LayoutMode::None || Protected(l))) || children.size() < 2) return;
  auto integral = [](float v) { return std::isfinite(v) && v == std::round(v); };
  std::vector<std::optional<Rect>> boxes;
  for (auto* child : children) {
    auto r = child->layoutBounds();
    auto m = BuildLayerMatrix(child);
    // Browser flex layout rounds subpixels before painting. Keep fractional artwork and its
    // original transform together. Children with an effect, mask or dynamic reference end a run.
    if (!excludedFromFlow.count(child) && child->visible && child->includeInLayout &&
        !Protected(child) && r.width > 0 && r.height > 0 && m.tx >= 0 && m.ty >= 0 &&
        integral(r.width) && integral(r.height) && integral(m.tx) && integral(m.ty))
      boxes.push_back(Rect{m.tx, m.ty, r.width, r.height});
    else
      boxes.push_back({});
  }
  auto endOf = [&](size_t start, bool row) {
    size_t end = start + 1;
    while (end < boxes.size() && boxes[end]) {
      const auto &previous = *boxes[end - 1], &next = *boxes[end];
      if (row ? next.x < d2c::Right(previous) : next.y < d2c::Bottom(previous)) break;
      ++end;
    }
    return end;
  };
  for (size_t first = 0; first + 1 < boxes.size();) {
    if (!boxes[first]) {
      ++first;
      continue;
    }
    auto horizontal = endOf(first, true), vertical = endOf(first, false);
    bool row = horizontal >= vertical;
    auto end = std::max(horizontal, vertical);
    if (end == first + 1) {
      ++first;
      continue;
    }
    bool whole =
        l && first == 0 && end == boxes.size() && l->contents.empty() && l->composition == nullptr;
    std::string direction = row ? "row" : "column";
    Point origin = {};
    if (whole) inferred[l] = direction;
    else {
      origin = {boxes[first]->x, boxes[first]->y};
      float right = 0, bottom = 0;
      for (size_t i = first; i < end; ++i) {
        const auto& r = *boxes[i];
        origin.x = std::min(origin.x, r.x);
        origin.y = std::min(origin.y, r.y);
        right = std::max(right, d2c::Right(r));
        bottom = std::max(bottom, d2c::Bottom(r));
      }
      runs[l].push_back({first, end - 1,
                         "position:absolute;display:flex;align-items:flex-start;pointer-events:"
                         "none;flex-direction:" +
                             direction + ";left:" + Pixels(origin.x) + ";top:" + Pixels(origin.y) +
                             ";width:" + Pixels(right - origin.x) +
                             ";min-height:" + Pixels(bottom - origin.y)});
    }
    float edge = row ? origin.x : origin.y;
    for (size_t i = first; i < end; ++i) {
      const auto& b = *boxes[i];
      auto* child = children[i];
      auto& style = margins[child];
      style = ";position:relative;left:0;top:0;flex:none;transform:";
      style += child->matrix.isIdentity() ? "none" : "translate(0)";
      style += ";margin-left:" + Pixels(b.x - (row ? edge : origin.x)) +
               ";margin-top:" + Pixels(b.y - (row ? origin.y : edge));
      if (!whole) style += ";pointer-events:auto";
      edge = row ? d2c::Right(b) : d2c::Bottom(b);
    }
    diagnostic(l, "inferred " + direction + " [" + std::to_string(first) + "," +
                      std::to_string(end) + ")");
    first = end;
  }
}

void HTMLStructure::beginChild(HTMLBuilder& out, const Layer* parent, size_t index) const {
  auto it = runs.find(parent);
  if (it == runs.end()) return;
  for (const auto& run : it->second)
    if (run.first == index) {
      out.openTag("div");
      out.addAttr("data-pagx-layout", "group");
      out.addAttr("style", run.style);
      out.closeTagStart();
      return;
    }
}
void HTMLStructure::endChild(HTMLBuilder& out, const Layer* parent, size_t index) const {
  auto it = runs.find(parent);
  if (it != runs.end() && std::any_of(it->second.begin(), it->second.end(),
                                      [index](const FlexRun& run) { return run.last == index; }))
    out.closeTag();
}

bool HTMLStructure::collectGrowth(const Layer* l) {
  if (Protected(l)) return false;
  if (auto it = paragraphs.find(l); it != paragraphs.end() && it->second.flexible) {
    growth[l] = "text";
    return true;
  }
  if (std::none_of(l->children.begin(), l->children.end(), [&](auto* c) { return grows(c); }))
    return false;
  // An explicit native height remains a fixed viewport. Design wrappers can carry the measured
  // height of a flow; accept it only when the growing child fits inside the measured bounds.
  if (!std::isnan(l->height) && Metadata(l, "node-type").empty() &&
      Metadata(l, "cocraft-height-size-type").empty() && l->layout == LayoutMode::None)
    return false;
  if (l->layout != LayoutMode::None)
    growth[l] = l->layout == LayoutMode::Vertical ? "column" : "row";
  else if (inferred.count(l))
    growth[l] = inferred.at(l);
  else if (l->children.size() == 1) {
    auto* child = l->children.front();
    auto m = BuildLayerMatrix(child);
    if (m.ty < 0 || m.ty + child->layoutBounds().height > l->layoutBounds().height + .5f)
      return false;
    growth[l] = "child";
  }
  return grows(l);
}

bool HTMLStructure::grows(const Layer* l) const {
  return growth.count(l);
}
bool HTMLStructure::omitted(const Layer* l) const {
  return covered.count(l);
}
const char* HTMLStructure::textTag(const Layer* l) const {
  auto it = roles.find(l);
  if (it != roles.end() && (it->second == "h1" || it->second == "h2" || it->second == "h3"))
    return it->second.c_str();
  if (it != roles.end() && it->second == "input" && options.controls) return "input";
  return options.semantics ? "p" : "div";
}
const char* HTMLStructure::tag(const Layer* l) const {
  auto it = roles.find(l);
  if (editable(l)) {
    return paragraphs.at(l).ownsTextBox ? "div" : textTag(l);
  }
  if (it != roles.end() && (it->second == "section" || it->second == "header" ||
                            it->second == "footer" || it->second == "nav" || it->second == "main"))
    return it->second.c_str();
  return "div";
}
void HTMLStructure::diagnostic(const Layer* l, const std::string& msg) const {
  if (!ctx.report) return;
  std::string path;
  for (auto* instance : ctx.instances) path += instance->id + "/";
  ctx.report->diagnostics.push_back(msg + ": " + path + (l ? l->id : "page"));
}
void HTMLStructure::host(HTMLBuilder& out, const Layer* l, std::string& style, float alpha) {
  const auto bounds = l->layoutBounds();
  if (ctx.report && options.text != HTMLTextMode::Preserve && textLayers.count(l))
    diagnostic(l, editable(l) ? "editable text" : "preserved text (shaping, paint or placement)");

  if (auto role = roles.find(l); role != roles.end() && !editable(l)) {
    if (role->second == "button") {
      out.addAttr("role", "button");
      if (options.controls) out.addAttr("tabindex", "0");
    }
    if (role->second == "h1" || role->second == "h2" || role->second == "h3") {
      out.addAttr("role", "heading");
      out.addAttr("aria-level", role->second.substr(1));
    }
  }
  if (options.names) out.addAttr("data-po", Metadata(l, "page-offset"));
  if (!ctx.sources) out.addAttr("data-comp-id", Metadata(l, "component-id"));
  if (inferred.count(l)) {
    style += ";display:flex;align-items:flex-start;flex-direction:" + inferred.at(l);
    out.addAttr("data-pagx-layout", inferred.at(l));
  }
  if (margins.count(l) && l != ctx.pageRoot) style += margins.at(l);

  if (!growth.empty()) {
    out.addAttr("data-pagx-height", d2c::Number(bounds.height, 4));
    if (!l->includeInLayout) out.addAttr("data-pagx-out-of-flow", "true");
    if (grows(l)) out.addAttr("data-pagx-reflow", growth.at(l));
  }
  if (auto slot = slots.find(l); slot != slots.end()) {
    out.addAttr("class", slot->second == "svg" ? "ph ph-icon" : "ph ph-img");
    out.addAttr("data-ph", l->name);
    out.addAttr("data-export", slot->second);
    if (slotImages.count(l)) out.addAttr("data-src", slotImages.at(l));
    if (ctx.report) ++ctx.report->placeholders;
    return;
  }
  if (!editable(l)) return;
  if (paragraphs.at(l).ownsTextBox) {
    out.addAttr("data-pagx-textbox-host", "1");
    return;
  }
  styleParagraph(out, l, style, alpha);
}

void HTMLStructure::styleParagraph(HTMLBuilder& out, const Layer* l, std::string& style,
                                   float alpha) {
  const auto& p = paragraphs.at(l);
  auto* t = p.text;
  out.addAttr("data-pagx-font-family", t->fontFamily);
  out.addAttr("data-pagx-font-style", t->fontStyle);
  const float width = p.ownsTextBox
                          ? p.box->layoutBounds().width - p.box->padding.left - p.box->padding.right
                          : l->layoutBounds().width;
  out.addAttr("data-pagx-editable", d2c::Number(std::max(0.f, width), 4));
  if (p.flexible) out.addAttr("data-pagx-auto-height", "true");
  auto family = "'" + EscapeCssFontFamily(t->fontFamily) + "',sans-serif";
  if (p.font) family = "'" + ctx.woff2Fonts.at(p.font).familyName + "'," + family;
  auto font = ParseFontStyleToCSS(t->fontStyle);
  // Reset user-agent paragraph/heading margins before the measured flex-item offsets. Use
  // longhands so style extraction also preserves the authored left and top independently.
  style.insert(0, "margin-top:0;margin-right:0;margin-bottom:0;margin-left:0;");
  style += ";padding:0;border:0;box-sizing:border-box;font-family:" + family +
           ";font-size:" + Pixels(t->fontSize) +
           ";font-weight:" + std::to_string(p.font ? 400 : font.weight) +
           ";line-height:" + Pixels(p.lineHeight) + ";white-space:pre-wrap;overflow-wrap:anywhere";
  if (font.italic && !p.font) style += ";font-style:italic";
  if (t->letterSpacing) style += ";letter-spacing:" + Pixels(t->letterSpacing);
  if (p.fill) {
    auto* c = static_cast<const SolidColor*>(p.fill->color);
    style += ctx.colorDeclaration("color", p.fill, c, c->color, p.fill->alpha * alpha);
  }
  if (p.box) {
    if (p.box->textAlign == TextAlign::Center) style += ";text-align:center";
    if (p.box->textAlign == TextAlign::End) style += ";text-align:right";
    if (!p.flexible && p.box->overflow == Overflow::Hidden) style += ";overflow:hidden";
    if (!p.box->wordWrap) style += ";white-space:pre";
  }
  if (std::string_view(textTag(l)) == "input") {
    out.addAttr("type", emailFields.count(l) ? "email" : "text");
    out.addAttr("aria-label", t->text);
    out.addAttr("placeholder", t->text);
    style += ";appearance:none;background:transparent";
  }
}

void HTMLStructure::openTextBox(HTMLBuilder& out, const Layer* l, const Paragraph& p, float alpha) {
  const auto& box = *p.box;
  out.openTag(textTag(l));
  if (!box.id.empty()) {
    auto id = ctx.scope.empty() ? box.id : ctx.scope + "-" + box.id;
    if (!ctx.scope.empty() && !ctx.instances.empty()) id += "-" + ctx.nextId("instance");
    out.addAttr("id", id);
  }
  for (const auto& field : HTMLTextBoxDimensions) {
    const float value = box.*field.value;
    if (std::isfinite(value)) out.addAttr(field.attribute, FloatToString(value));
  }
  if (box.position != Point{})
    out.addAttr("data-pagx-box-position",
                FloatToString(box.position.x) + "," + FloatToString(box.position.y));
  if (!box.padding.isZero()) out.addAttr("data-pagx-box-padding", PaddingToString(box.padding));
  if (box.lineHeight > 0) out.addAttr("data-pagx-box-line-height", FloatToString(box.lineHeight));
  if (box.textAlign != TextAlign::Start)
    out.addAttr("data-pagx-box-align", TextAlignToString(box.textAlign));
  if (!box.wordWrap) out.addAttr("data-pagx-box-wrap", "false");
  if (box.overflow == Overflow::Hidden) out.addAttr("data-pagx-box-overflow", "hidden");
  std::string style;
  styleParagraph(out, l, style, alpha);
  style += ";" + TextBoxLayoutCSS(&box);
  AppendTextBoxAxis(style, "width", "left", "right", box.percentWidth, box.left, box.right);
  AppendTextBoxAxis(style, "height", "top", "bottom", box.percentHeight, box.top, box.bottom);
  if (!box.wordWrap || box.width == 0 ||
      (std::isnan(box.width) && std::isnan(box.percentWidth) &&
       (std::isnan(box.left) || std::isnan(box.right))))
    style += ";white-space:pre";
  if (box.lineHeight <= 0) style += ";line-height:normal";
  if (TextStartsWithRTL(p.text->text)) style += ";direction:rtl";
  out.addAttr("style", style);
}

bool HTMLStructure::writeLeaf(HTMLBuilder& out, const Layer* l, float alpha) {
  if (slots.count(l)) {
    out.closeTagWithHTML("");
    return true;
  }
  if (!editable(l)) return false;
  const auto& p = paragraphs.at(l);
  if (p.ownsTextBox) {
    out.closeTagStart();
    openTextBox(out, l, p, alpha);
  }
  if (std::string_view(textTag(l)) == "input") {
    out.closeTagSelfClosing();
  } else if (p.glyphs.empty()) {
    out.closeTagWithHTML(HTMLBuilder::EscapeHTML(p.text->text));
  } else {
    std::string contents;
    for (auto& g : p.glyphs) {
      contents += "<span style=\"position:absolute;line-height:1;left:" + CssFloatToString(g.x) +
                  "px" + ";top:" + CssFloatToString(g.y - p.text->fontSize) + "px" + "\">" +
                  HTMLBuilder::EscapeHTML(g.value) + "</span>";
    }
    out.closeTagWithHTML(contents);
  }
  if (p.ownsTextBox) out.closeTag();
  return true;
}
std::string HTMLStructure::component(const Layer* l) const {
  return options.templates ? Metadata(l, "component-id") : "";
}
void HTMLStructure::recordComponent(const std::string& id, const HTMLBuilder& out, size_t start) {
  auto& component = components[id];
  if (++component.first == 1) component.second = out.since(start);
}
std::string HTMLStructure::finish() {
  std::string html;
  for (auto& [id, component] : components)
    if (component.first >= 2) {
      html += "<template" + Attribute("data-comp", id) + ">" + component.second + "</template>";
      if (ctx.report) ++ctx.report->templates;
    }
  if (paragraphs.empty()) return html;
  // Keep the author's positioned glyphs at the design width. An edit or a width change
  // releases the same Unicode paragraph to normal browser line breaking.
  return html + R"js(<script>//<![CDATA[
(function(){
const host=document.currentScript.parentElement;
const root=Array.from(host.children).find(e=>e.hasAttribute('data-pagx-version'));
if(!root)return;
const texts=Array.from(root.querySelectorAll('[data-pagx-editable]')), states=new Map();
const blocks=Array.from(root.querySelectorAll('[data-pagx-reflow]')).reverse();
const originalHeight=new Map(blocks.map(e=>[e,e.style.height]));
const baseHeight=root.offsetHeight;
let scheduled=false;
function schedule(){if(!scheduled){scheduled=true;queueMicrotask(update)}}
function update(){
 scheduled=false;
 const changes=new Map();
 for(const e of texts){
  const s=states.get(e), value=e.textContent;
  const width=s.owner===e?e.clientWidth:contentWidth(e);
  const design=value===s.text && Math.abs(width-s.width)<1;
  if(s.positioned && design && !e.firstElementChild)e.replaceChildren(...s.glyphs.map(n=>n.cloneNode(true)));
  if(s.positioned && !design && e.firstElementChild)e.textContent=value;
  if(e.hasAttribute('data-pagx-auto-height')){
   e.style.height=design?s.height:'auto';
   const delta=design?0:e.offsetHeight-s.base;
   if(s.owner!==e)s.owner.style.height=delta?(s.ownerBase+delta)+'px':s.ownerHeight;
   changes.set(s.owner,delta);
  }
 }
 for(const e of blocks){
  const kind=e.dataset.pagxReflow;
  if(kind==='text')continue;
  const items=Array.from(e.children).filter(c=>c.hasAttribute('data-pagx-height') &&
     (kind==='child'||!c.hasAttribute('data-pagx-out-of-flow')));
  let delta=0;
  if(kind==='row' && items.length){
   const base=c=>Number(c.dataset.pagxHeight);
   delta=Math.max(...items.map(c=>base(c)+(changes.get(c)||0)))-Math.max(...items.map(base));
  }else for(const c of items)delta+=changes.get(c)||0;
  const h=Number(e.dataset.pagxHeight)+delta;
  e.style.height=delta?h+'px':originalHeight.get(e);
  changes.set(e,delta);
 }
 const delta=Array.from(root.children).reduce((v,c)=>Math.max(v,changes.get(c)||0),0);
 if(delta!==0||root.dataset.pagxBaseHeight){
  if(!root.dataset.pagxBaseHeight)root.dataset.pagxBaseHeight=String(baseHeight);
  root.style.height=Number(root.dataset.pagxBaseHeight)+delta+'px';
 }
}
const resize=window.ResizeObserver?new ResizeObserver(schedule):null;
const observer=new MutationObserver(schedule);
function contentWidth(e){
 const style=getComputedStyle(e);
 return e.clientWidth-parseFloat(style.paddingLeft)-parseFloat(style.paddingRight);
}
for(const e of texts){
 const glyphs=Array.from(e.children);
 const owner=e.parentElement.hasAttribute('data-pagx-textbox-host')?e.parentElement:e;
 states.set(e,{text:e.textContent,glyphs:glyphs.map(n=>n.cloneNode(true)),positioned:glyphs.length>0,
  width:Number(e.dataset.pagxEditable),base:Number(e.dataset.pagxHeight)||e.offsetHeight,height:e.style.height,
  owner,ownerBase:owner.offsetHeight,ownerHeight:owner.style.height});
 observer.observe(e,{childList:true,characterData:true,subtree:true});
 if(resize)resize.observe(e);
}
update();
})();
//]]></script>)js";
}
}  // namespace pagx
