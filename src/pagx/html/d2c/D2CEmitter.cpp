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

#include "pagx/html/d2c/D2CEmitter.h"
#include <algorithm>
#include <regex>
#include "pagx/html/HTMLBuilder.h"
#include "pagx/html/HTMLResourceLocator.h"
#include "pagx/nodes/Image.h"
#include "tgfx/core/UTF.h"

namespace pagx::d2c {
namespace {
std::string Attr(const char* name, const std::string& value) {
  return " " + std::string(name) + "=\"" + HTMLBuilder::EscapeAttr(value) + "\"";
}
std::string ViewBox(const Rect& box) {
  return Number(box.x, 3) + " " + Number(box.y, 3) + " " + Number(box.width, 3) + " " +
         Number(box.height, 3);
}
bool Space(int32_t c) {
  return (c >= 9 && c <= 13) || c == 32 || c == 0xa0 || c == 0x1680 ||
         (c >= 0x2000 && c <= 0x200a) || c == 0x2028 || c == 0x2029 || c == 0x202f || c == 0x205f ||
         c == 0x3000 || c == 0xfeff;
}
// Some design text boxes use NBSP for every word boundary. Keep the original code points in
// textContent and retain the soft wrap opportunities of the exported, width-constrained box.
std::string WrappedHTML(const std::string& text) {
  if (text.find("\xC2\xA0") == std::string::npos) return HTMLBuilder::EscapeHTML(text);
  std::string result;
  auto ptr = text.data(), end = ptr + text.size();
  auto chunk = ptr;
  int32_t prev = ' ';
  while (ptr < end) {
    auto cp = tgfx::UTF::NextUTF8(&ptr, end);
    if (cp < 0) return HTMLBuilder::EscapeHTML(text);
    auto lookahead = ptr;
    if (cp == 0xa0 && !Space(prev) && ptr < end && !Space(tgfx::UTF::NextUTF8(&lookahead, end))) {
      result += HTMLBuilder::EscapeHTML(std::string(chunk, ptr)) + "<wbr>";
      chunk = ptr;
    }
    prev = cp;
  }
  return result + HTMLBuilder::EscapeHTML(std::string(chunk, end));
}
std::string FitScript(HTMLD2CFit fit, float width, bool fragment) {
  if (fit != HTMLD2CFit::Scale && fit != HTMLD2CFit::Zoom) return {};
  std::string js =
      "<script>(function(){const "
      "host=document.currentScript.parentElement,p=host.querySelector('.page'),r=p.parentElement;"
      "function fit(){const k=Math.min(1,";
  js += fragment ? "host.clientWidth" : "document.documentElement.clientWidth";
  js += "/" + Number(width) + ");";
  js +=
      fit == HTMLD2CFit::Zoom
          ? "p.style.zoom=k;"
          : "p.style.transform=k<1?'scale('+k+')':'';r.style.height=k<1?p.offsetHeight*k+'px':'';";
  js += "}fit();if(window.ResizeObserver){const obs=new ResizeObserver(fit);obs.observe(";
  js += fragment ? "host" : "document.documentElement";
  js += ");obs.observe(p)}else{addEventListener('resize',fit)}})();</script>\n";
  return js;
}
}  // namespace
void Emitter::prepare(const D2CNode& page) {
  std::map<std::string, size_t> counts;
  std::vector<std::string> order;
  auto reserveVariables = [&](const std::string& css) {
    if (css.find("var(") == std::string::npos) return;
    static const std::regex variable(R"(var\(\s*(--[A-Za-z_0-9-]+))");
    for (std::sregex_iterator it(css.begin(), css.end(), variable), end; it != end; ++it)
      authoredVariables.insert((*it)[1].str());
  };
  std::function<void(const D2CNode&)> visit = [&](const D2CNode& n) {
    for (const auto& kv : n.paint) reserveVariables(kv.second);
    for (const auto& run : n.runs) {
      reserveVariables(run.color);
      for (const auto& kv : run.decoration) reserveVariables(kv.second);
    }
    if (n.svg) reserveVariables(n.svg->body);
    if (!n.runs.empty()) {
      auto& family = n.runs[n.baseRun].family;
      if (!family.empty() && ++counts[family] == 1) order.push_back(family);
    }
    if (!n.component.empty() && (n.kind == Kind::Box || n.kind == Kind::Placeholder))
      ++components[n.component];
    for (auto& c : n.children) visit(c);
  };
  visit(page);
  for (size_t i = 2; authoredVariables.count(unitVariable); ++i) unitVariable = "--u" + std::to_string(i);
  size_t best = 0;
  for (auto& f : order)
    if (counts[f] > best) {
      best = counts[f];
      dominant = f;
    }
  origin = page.pageOffset;
}
std::string Emitter::classFor(const std::string& hint, const Style& style, bool before) {
  if (style.empty()) return {};
  auto [entry, inserted] = names.emplace(style, "");
  if (!inserted) return entry->second;
  auto base = SlugClass(hint);
  if (base.empty()) base = "x";
  static const std::set<std::string> reserved = {"page",   "page-wrap", "pagx-lines", "ph",
                                                 "ph-img", "ph-icon",   "sprite"};
  if (reserved.count(base)) base = "c-" + base;
  auto& count = suffix[base];
  std::string name;
  do {
    ++count;
    name = count == 1 ? base : base + "-" + std::to_string(count);
  } while (!usedNames.insert(name).second);
  entry->second = name;
  rules.emplace_back(before ? name + "::before" : name, style);
  return name;
}
std::string Emitter::symbol(const SvgContent& svg) {
  auto vb = ViewBox(svg.bounds);
  auto key = vb + "|" + svg.body;
  auto [it, added] = symbols.emplace(key, "");
  if (!added) return it->second;
  auto id = "i" + (options.scopeId.empty() ? std::string{} : options.scopeId + "-") + StableId(key);
  auto body = std::regex_replace(svg.body, std::regex("__ID([0-9]+)__"), id + "-$1");
  sprite += "<symbol" + Attr("id", id) + Attr("viewBox", vb) + " style=\"overflow:visible\">" +
            body + "</symbol>";
  return it->second = id;
}
std::string Emitter::runHTML(const D2CNode& n) {
  std::string out;
  auto& base = n.runs[n.baseRun];
  size_t end = n.runs.size();
  while (end > 0 && n.runs[end - 1].text.empty()) --end;
  for (size_t i = 0; i < end; ++i) {
    const auto& r = n.runs[i];
    Style s;
    if (r.size != base.size) s["font-size"] = Pixels(r.size);
    if (r.weight != base.weight) s["font-weight"] = std::to_string(r.weight);
    if (r.spacing != base.spacing) s["letter-spacing"] = Pixels(r.spacing);
    if (r.color != base.color || r.colorProperty != base.colorProperty)
      s[r.colorProperty] = r.color;
    if (r.family != base.family && !r.family.empty()) {
      auto f = font(r);
      if (!f.empty()) s["font-family"] = f;
    } else if (r.weight != base.weight)
      font(r);
    for (auto& kv : r.decoration)
      if (!n.textStyle.count(kv.first) || n.textStyle.at(kv.first) != kv.second)
        s[kv.first] = kv.second;
    for (auto& kv : base.decoration)
      if (n.textStyle.count(kv.first) && !r.decoration.count(kv.first)) {
        static const Style resets = {
            {"text-transform", "none"},        {"font-variant", "normal"},
            {"text-decoration", "none"},       {"background", "none"},
            {"background-clip", "border-box"}, {"-webkit-background-clip", "border-box"}};
        auto it = resets.find(kv.first);
        s[kv.first] = kv.first == "color" ? r.color : it == resets.end() ? "initial" : it->second;
      }
    auto txt = n.wrap && n.multiline ? WrappedHTML(r.text) : HTMLBuilder::EscapeHTML(r.text);
    if (s.empty()) {
      out += txt;
    } else {
      // With an explicit line height the paragraph's strut owns the line box. A different
      // inline font can otherwise enlarge it even when both runs inherit the same line height.
      if (n.textStyle.count("line-height")) s["line-height"] = "0";
      auto name = classFor("hl", s);
      if (n.newline && i + 1 == end) name += " pagx-lines";
      out += "<span" + Attr("class", name) + ">" + txt + "</span>";
    }
  }
  return out;
}
void Emitter::emitChildren(const D2CNode& n, std::string& out) {
  bool mixed = std::any_of(n.children.begin(), n.children.end(),
                           [](auto& c) { return !c.flow && !c.staticAnchor; });
  bool hadFlow = false;
  for (auto& c : n.children) {
    bool neg = hadFlow && c.flow && n.layout && !n.layout->wrap && n.layout->gap < 0;
    emit(c, n, mixed && c.flow, neg, out);
    hadFlow |= c.flow;
  }
}
void Emitter::emit(const D2CNode& n, const D2CNode& parent, bool relative, bool negativeGap,
                   std::string& out) {
  auto start = out.size();
  auto url = n.useImageAsset && !n.svg && !n.raster ? assets.resolve(n.image) : std::string{};
  bool row = parent.layout && parent.layout->row;
  auto css =
      nodeStyle(n, row, !url.empty(), parent.layout && parent.layout->align == Alignment::Stretch);
  if (n.passThrough) css["pointer-events"] = "none";
  else if (parent.passThrough)
    css["pointer-events"] = "auto";
  if (parent.boundedColumn) {
    if (n.kind == Kind::Slot) {
      css["flex"] = "0 1 " + Pixels(n.box.height);
      css["min-height"] = "0";
    } else {
      css["position"] = "relative";
      css["min-height"] = Pixels(n.box.height);
      if (n.wrap) css["overflow-wrap"] = "anywhere";
    }
  }
  if (negativeGap) css[row ? "margin-left" : "margin-top"] = Pixels(parent.layout->gap);
  if (relative) css.try_emplace("position", "relative");
  if (n.inkBounds || n.raster) css.try_emplace("position", "relative");
  std::string name = classFor(n.hint, css), tag = n.tag, attrs;
  if (n.inkBounds) {
    auto ink = n.paint;
    const auto& r = *n.inkBounds;
    ink["content"] = "\"\"";
    ink["position"] = "absolute";
    ink["left"] = Pixels(r.x);
    ink["top"] = Pixels(r.y);
    ink["width"] = n.inkSpan == InkSpan::Width ? "100%" : Pixels(r.width);
    ink["height"] = n.inkSpan == InkSpan::Height ? "100%" : Pixels(r.height);
    ink["pointer-events"] = "none";
    name += " " + classFor("ink", ink, true);
  }
  if (!n.component.empty()) {
    attrs += Attr("data-comp-id", n.component);
    if (!n.componentName.empty()) attrs += Attr("data-comp-name", n.componentName);
  }
  std::string content;
  switch (n.kind) {
    case Kind::Box:
      if (tag.empty()) tag = "div";
      if (n.boundedColumn) {
        attrs += Attr("data-pagx-layout", "bounded-column");
        hasBoundedColumns = true;
      }
      if (tag == "button") attrs += Attr("type", "button");
      if (options.names) {
        if (!n.source && !n.passThrough) attrs += Attr("data-name", n.name);
        if (origin && n.pageOffset)
          attrs += Attr("data-po", Number(n.pageOffset->x - origin->x) + "," +
                                       Number(n.pageOffset->y - origin->y));
      }
      break;
    case Kind::Text:
      if (tag.empty()) tag = "p";
      if (n.newline) name += " pagx-lines";
      content = runHTML(n);
      break;
    case Kind::Input:
      tag = "input";
      attrs += Attr("type", n.email ? "email" : "text") + Attr("placeholder", n.plainText());
      break;
    case Kind::Slot:
      tag = "div";
      attrs += Attr("aria-hidden", "true");
      break;
    case Kind::Shape:
      tag = "div";
      break;
    case Kind::Placeholder:
      if (n.svg) {
        tag = "svg";
        attrs += Attr("viewBox", ViewBox(n.svg->body.find("var(") != std::string::npos ? n.svg->bounds :
                                           Rect{0, 0, n.svg->bounds.width, n.svg->bounds.height})) +
                 Attr("aria-hidden", "true");
        if (n.svg->body.find("var(") != std::string::npos) {
          // Paint servers inherit from their defining SVG. Place themed stops inside the instance.
          auto id = "v" + options.scopeId + "-" + std::to_string(++inlineVectors);
          content = std::regex_replace(n.svg->body, std::regex("__ID([0-9]+)__"), id + "-$1");
        } else
          content = "<use" + Attr("href", "#" + symbol(*n.svg)) + "/>";
      } else if (n.raster) {
        // Keep the inferred layout, source and blend mode on the host. The bitmap already
        // contains the layer alpha and can extend past the host's box in either direction.
        tag = "div";
        const auto& r = n.raster->bounds;
        const auto& b = n.assetBounds;
        auto percent = [](float v) { return Number(v * 100, 5) + "%"; };
        Style img = {{"position", "absolute"},
                     {"pointer-events", "none"},
                     {"max-width", "none"},
                     {"left", percent((r.x - b.x) / b.width)},
                     {"top", percent((r.y - b.y) / b.height)},
                     {"width", percent(r.width / b.width)},
                     {"height", percent(r.height / b.height)}};
        content = "<img" + Attr("class", classFor("art", img)) +
                  Attr("src", assets.rasterURL(n.raster->png.get())) + Attr("alt", n.name) + ">";
      } else if (!url.empty()) {
        tag = "img";
        attrs += Attr("src", url) + Attr("alt", n.name);
      } else {
        tag = n.largeImage ? "div" : "i";
        name = std::string("ph ") + (n.largeImage ? "ph-img " : "ph-icon ") + name;
        attrs += Attr("data-ph", n.name);
        if (n.useImageAsset && n.image && !n.image->filePath.empty())
          attrs += Attr("data-src", n.image->filePath);
        if (n.canExport()) {
          attrs += Attr("data-export", n.largeImage || n.image ? "png" : "svg");
          attrs += Attr("data-pagx-asset-width", Number(n.box.width)) +
                   Attr("data-pagx-asset-height", Number(n.box.height));
        } else
          report.diagnostics.push_back("placeholder without whole-layer export: " + n.name);
        ++report.placeholders;
      }
      break;
  }
  attrs += sources.attributes(n, n.kind == Kind::Placeholder && !n.svg && !n.raster && url.empty());
  ++report.tags[tag];
  out += "<" + tag + Attr("class", name) + attrs + ">";
  if (n.kind == Kind::Box && !n.children.empty()) {
    out += '\n';
    emitChildren(n, out);
  } else
    out += content;
  if (tag != "input" && tag != "img") out += "</" + tag + ">";
  out += '\n';
  if (options.templates && !n.component.empty() && components[n.component] >= 2 &&
      templated.insert(n.component).second)
    templates += "<template" + Attr("data-comp", n.component) + Attr("data-name", n.name) + ">\n" +
                 out.substr(start) + "</template>\n";
}
HTMLPageContent Emitter::content(const D2CNode& page, HTMLOutputMode mode) {
  prepare(page);
  bool fragment = mode == HTMLOutputMode::Fragment;
  report.fit = PageFit(options.fit, page.box.width);
  auto root = nodeStyle(page, false, false);
  root.erase("left");
  root.erase("top");
  if (auto it = root.find("height"); it != root.end()) {
    root["min-height"] = it->second;
    root.erase(it);
  }
  root["position"] = "relative";
  root["margin"] = "0 auto";
  root["overflow"] = "hidden";
  std::string body = "<div class=\"page\"";
  if (!page.component.empty()) {
    body += Attr("data-comp-id", page.component);
    if (!page.componentName.empty()) body += Attr("data-comp-name", page.componentName);
  }
  body += sources.attributes(page) + ">\n";
  emitChildren(page, body);
  body += "</div>\n";
  if (!dominant.empty())
    for (auto& kv : fonts)
      if (kv.second == dominant) {
        root["font-family"] = "var(--ff-" + kv.first + ")";
        break;
      }
  if (report.fit == HTMLD2CFit::Scale) body = "<div class=\"page-wrap\">\n" + body + "</div>\n";
  body += templates + sources.html() + FitScript(report.fit, page.box.width, fragment);
  // A permanent scroll layer changes subpixel rasterization even without overflow.
  // Only scroll a bounded column once its inferred gaps are exhausted.
  if (hasBoundedColumns) {
    body += R"(<script>(function(){
const root=document.currentScript.parentElement;
for(const col of root.querySelectorAll('.page [data-pagx-layout="bounded-column"]')){
  const update=()=>{
    const over=col.scrollHeight>col.clientHeight;
    col.style.overflowY=over?'auto':'';
    col.style.pointerEvents=over?'auto':'';
  };
  if(window.ResizeObserver){
    const observer=new ResizeObserver(update);
    observer.observe(col);
    for(const item of col.children)observer.observe(item);
  }
  update();
}
})();</script>
)";
  }
  auto id = options.scopeId;
  if (fragment && id.empty()) {
    id = "p" + StableId(sprite + body + stylesheet(root, "", page.box.width));
    // Namespace symbol definitions and their local references within automatically scoped fragments.
    if (inlineVectors) {
      static const std::regex reference(R"re(( id="|url\(#)v-)re");
      body = std::regex_replace(body, reference, "$1v" + id + "-");
    }
    if (!sprite.empty()) {
      static const std::regex definition(R"re(( id="|url\(#)i)re");
      static const std::regex use(R"re(<use href="#i)re");
      sprite = std::regex_replace(sprite, definition, "$1" + id + "-i");
      body = std::regex_replace(body, use, "<use href=\"#" + id + "-i");
    }
  }
  if (!sprite.empty())
    body = "<svg class=\"sprite\" aria-hidden=\"true\">" + sprite + "</svg>\n" + body;
  report.cssClasses = rules.size();
  report.svgSymbols = symbols.size();
  report.templates = templated.size();
  auto selector = fragment ? "[data-pagx-d2c=\"" + id + "\"]" : "";
  return {
      std::string(fragment ? "" : "<title>" + HTMLBuilder::EscapeHTML(page.name) + "</title>\n") +
          headLinks() + "<style>\n" + stylesheet(root, selector, page.box.width) + "</style>",
      std::move(body), "zh-CN", fragment ? Attr("data-pagx-d2c", id) : ""};
}
}  // namespace pagx::d2c
