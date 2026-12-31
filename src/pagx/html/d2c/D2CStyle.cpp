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
#include <regex>
#include "pagx/html/HTMLBuilder.h"
#include "pagx/html/HTMLResourceLocator.h"
#include "pagx/html/d2c/D2CEmitter.h"

namespace pagx::d2c {
namespace {
constexpr auto BaseFont = "\"PingFang SC\",\"Microsoft YaHei\",\"Helvetica Neue\",Arial,sans-serif";
bool SystemFont(std::string family) {
  for (auto& c : family)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  static const std::set<std::string> system = {
      "pingfang sc", "microsoft yahei", "helvetica neue", "helvetica",
      "arial",       "sans-serif",      "system-ui",      "-apple-system",
      "sf pro",      "sf pro text",     "sf pro display", "hiragino sans gb"};
  return system.count(family) > 0;
}
const char* Align(Alignment value) {
  switch (value) {
    case Alignment::Start:
      return "flex-start";
    case Alignment::End:
      return "flex-end";
    case Alignment::Center:
      return "center";
    case Alignment::Stretch:
      return "stretch";
  }
}
const char* Justify(Arrangement value) {
  switch (value) {
    case Arrangement::Start:
      return "flex-start";
    case Arrangement::End:
      return "flex-end";
    case Arrangement::Center:
      return "center";
    case Arrangement::SpaceBetween:
      return "space-between";
    case Arrangement::SpaceAround:
      return "space-around";
    case Arrangement::SpaceEvenly:
      return "space-evenly";
  }
}
Style SizeStyle(const D2CNode& n, bool parentRow, bool parentStretch) {
  Style css;
  if (n.staticAnchor || !n.flow) {
    if (n.staticAnchor) {
      css["position"] = "relative";
      if (std::abs(n.box.x) >= 0.005) css["margin-left"] = Pixels(n.box.x);
    } else {
      css["position"] = "absolute";
      if (n.layout && n.layout->gridRightInset)
        css["right"] = Pixels(*n.layout->gridRightInset);
      else
        css["left"] = Pixels(n.box.x);
      css["top"] = Pixels(n.box.y);
    }
    if (n.widthType != Sizing::Hug) css["width"] = Pixels(n.box.width);
    if (n.heightType != Sizing::Hug) css["height"] = Pixels(n.box.height);
  } else {
    auto axis = [&](const char* prop, Sizing size, float value, bool main) {
      bool width = main == parentRow;
      auto* layer = n.source;
      bool native = n.nativeSizing && layer;
      float percent = layer ? (width ? layer->percentWidth : layer->percentHeight) : NAN;
      bool specified =
          layer && (std::isfinite(width ? layer->width : layer->height) || std::isfinite(percent));
      if (main && ((n.grow > 0 && !(native && specified)) || size == Sizing::Fill)) {
        css["flex"] = Number(n.grow > 0 ? n.grow : 1, 4) + " 1 0";
        css[std::string("min-") + prop] = "0";
      } else if (native && std::isfinite(percent))
        css[prop] = "round(up," + Number(percent, 4) + "%,1px)";
      else if (!main && (n.stretch || size == Sizing::Fill ||
                         (native && !specified && parentStretch && n.kind == Kind::Slot)))
        css["align-self"] = "stretch";
      else if (size == Sizing::Fixed)
        css[prop] = Pixels(value);
    };
    axis("width", n.widthType, n.box.width, parentRow);
    axis("height", n.heightType, n.box.height, !parentRow);
    if (n.alignSelf) css["align-self"] = Align(*n.alignSelf);
    if (n.gridRow || n.gridColumn) {
      css["grid-column"] = n.gridColumn ? std::to_string(n.gridColumn) : "1";
      css["grid-row"] = n.gridRow ? std::to_string(n.gridRow) : "1";
    }
    if (std::abs(n.marginTop) >= 0.005) css["margin-top"] = Pixels(n.marginTop);
    if (std::abs(n.marginLeft) >= 0.005) css["margin-left"] = Pixels(n.marginLeft);
  }
  return css;
}
void LayoutCSS(Style& css, const Layout& l) {
  if (!l.gridRows.empty() || !l.gridColumns.empty()) {
    css["display"] = "grid";
    css["place-items"] = "start";
    const bool row = !l.gridColumns.empty();
    if (!row) css["grid-template-columns"] = "100%";
    auto& tracks = css[row ? "grid-template-columns" : "grid-template-rows"];
    for (auto extent : row ? l.gridColumns : l.gridRows) {
      if (!tracks.empty()) tracks += " ";
      tracks += row ? "minmax(" + Pixels(extent) + ",max-content)" : Pixels(extent);
    }
    return;
  }
  css["display"] = "flex";
  if (l.reverse) css["flex-direction"] = l.row ? "row-reverse" : "column-reverse";
  else if (!l.row)
    css["flex-direction"] = "column";
  if (l.wrap) css["flex-wrap"] = "wrap";
  auto gap = std::max(0.f, l.gap);
  auto rg = std::max(0.f, l.rowGap);
  if (l.wrap && rg != gap) css["gap"] = Pixels(rg) + " " + Pixels(gap);
  else if (gap)
    css["gap"] = Pixels(gap);
  auto p = l.padding;
  if (!p.isZero()) {
    auto pad = Pixels(p.top);
    if (p.top != p.bottom || p.left != p.right)
      pad += " " + Pixels(p.right) + " " + Pixels(p.bottom) + " " + Pixels(p.left);
    else if (p.top != p.right)
      pad += " " + Pixels(p.right);
    css["padding"] = pad;
  }
  if (l.align != Alignment::Stretch) css["align-items"] = Align(l.align);
  auto justify = l.justify;
  if (l.reverse) {
    if (justify == Arrangement::Start) justify = Arrangement::End;
    else if (justify == Arrangement::End)
      justify = Arrangement::Start;
  }
  if (justify != Arrangement::Start) css["justify-content"] = Justify(justify);
}
void MinHeight(Style& css) {
  if (auto it = css.find("height"); it != css.end()) {
    css["min-height"] = it->second;
    css.erase(it);
  }
}
std::string Units(const std::string& s, bool rem, const std::string& unit) {
  // Values are generated CSS. Quoted path geometry and matrix() arguments stay in their native units.
  static const std::regex tokens(R"re("[^"]*"|'[^']*'|(-?[0-9]*\.?[0-9]+)px)re");
  std::string out;
  size_t start = 0;
  for (std::sregex_iterator it(s.begin(), s.end(), tokens), end; it != end; ++it) {
    auto& m = *it;
    if (!m[1].matched) continue;
    auto pos = static_cast<size_t>(m.position());
    if (pos && (std::isalnum(static_cast<unsigned char>(s[pos - 1])) || s[pos - 1] == '#' ||
                s[pos - 1] == '_'))
      continue;
    out.append(s, start, pos - start);
    auto value = m[1].str();
    out += rem ? Number(std::stod(value) / 100, 4) + "rem" : "calc(" + value + " * var(" + unit + "))";
    start = pos + static_cast<size_t>(m.length());
  }
  return out + s.substr(start);
}
// Apply layout and palette rewrites only to generated CSS. A var() and its entire
// fallback belong to the author, including any nested functions or units in its name.
template <typename Transform>
std::string OutsideVariables(const std::string& value, Transform transform) {
  auto start = value.find("var(");
  if (start == std::string::npos) return transform(value);
  std::string out;
  size_t last = 0;
  while (start != std::string::npos) {
    out += transform(value.substr(last, start - last));
    auto end = start + 4;
    size_t depth = 1;
    while (end < value.size() && depth) {
      char c = value[end++];
      if (c == '(') ++depth;
      else if (c == ')') --depth;
    }
    out.append(value, start, end - start);
    last = end;
    start = value.find("var(", last);
  }
  return out + transform(value.substr(last));
}
std::string Declarations(const Style& s) {
  std::string out;
  for (auto& kv : s) {
    if (!out.empty()) out += ';';
    out += kv.first + ":" + kv.second;
  }
  return out;
}
}  // namespace
std::string Emitter::font(const TextRun& r) {
  std::string fam;
  for (unsigned char c : r.family)
    if (c >= 32 && c != 127 &&
        std::string("\"'\\;{}<>").find(static_cast<char>(c)) == std::string::npos)
      fam += static_cast<char>(c);
  if (fam.empty()) return {};
  auto base = SlugClass(fam);
  if (base.empty()) base = "f";
  auto key = base;
  for (size_t i = 2; (fonts.count(key) && fonts[key] != fam) || authoredVariables.count("--ff-" + key); ++i)
    key = base + "-" + std::to_string(i);
  fonts[key] = fam;
  weights[fam].insert(r.weight);
  return "var(--ff-" + key + ")";
}
Style Emitter::nodeStyle(const D2CNode& n, bool parentRow, bool image, bool parentStretch) {
  auto css = SizeStyle(n, parentRow, parentStretch);
  if (n.kind == Kind::Slot) {
    css["pointer-events"] = "none";
    return css;
  }
  if (!n.blend.empty()) css["mix-blend-mode"] = n.blend;
  const bool stretch = css.count("align-self") && css.at("align-self") == "stretch";
  const bool flexHeight = n.flow && (parentRow ? stretch : css.count("flex") != 0);
  bool leaf = n.kind == Kind::Shape || n.kind == Kind::Placeholder;
  if (n.backgroundLayer)
    css = {{"position", "absolute"},
           {"left", "0"},
           {"top", "0"},
           {"width", "100%"},
           {"height", "100%"}};
  else if (leaf || (n.kind == Kind::Box && !n.layout)) {
    if (!n.flow || !(parentRow ? css.count("flex") : stretch))
      css.try_emplace("width", Pixels(n.box.width));
    if (!flexHeight) css.try_emplace("height", Pixels(n.box.height));
    if (leaf && !n.inkBounds && (!n.svg || n.box.isEmpty())) {
      if (n.box.width < 1 && css.count("width")) css["width"] = "1px";
      if (n.box.height < 1 && css.count("height")) css["height"] = "1px";
    }
  }
  if (n.kind == Kind::Text || n.kind == Kind::Input) {
    if (n.fixedHeight && !flexHeight) {
      css.try_emplace("height", Pixels(*n.fixedHeight));
    } else if (!flexHeight && n.flow && n.source && n.source->children.empty() &&
               n.heightType == Sizing::Fixed && std::isfinite(n.source->height) &&
               n.source->height > 0 && Metadata(n.source, "text-auto-resize").empty() &&
               !First<TextBox>(n.source->contents, NodeType::TextBox)) {
      // A bare Text can occupy a taller layer than its font. Preserve the space used
      // to measure subsequent flow gaps without forcing a particular line height.
      MinHeight(css);
    } else {
      css.erase("height");
    }
    bool fixedWidth = n.flow && n.nativeSizing && n.source &&
                      (std::isfinite(n.source->width) || std::isfinite(n.source->percentWidth));
    if (!fixedWidth) css.erase("width");
    bool fill = css.count("flex") || stretch;
    if (!fill && n.fixedWidth && !fixedWidth)
      css[n.wrap || n.maxLines ? "width" : "min-width"] = Pixels(*n.fixedWidth);
    if (n.kind == Kind::Text) {
      if (n.maxLines) {
        css["min-width"] = "0";
        if (n.flow && !fill) css["max-width"] = "100%";
        if (n.flow && parentRow && !css.count("flex")) css["flex-shrink"] = "1";
        css["overflow"] = "hidden";
        if (n.maxLines == 1) {
          css["white-space"] = "nowrap";
          css["text-overflow"] = "ellipsis";
        } else {
          css["display"] = "-webkit-box";
          css["-webkit-box-orient"] = "vertical";
          css["-webkit-line-clamp"] = std::to_string(n.maxLines);
          css["overflow-wrap"] = "anywhere";
          if (n.newline) css["white-space"] = "pre-line";
        }
      } else if (n.newline)
        css["white-space"] = n.wrap || fill ? "pre-line" : "pre";
      else if (!n.wrap && !fill)
        css["white-space"] = "nowrap";
    }
    if (n.centeredText && !n.flow && !n.staticAnchor) {
      css["left"] = Pixels(n.box.x + n.box.width / 2);
      css["transform"] = "translateX(-50%)";
    }
    for (auto& kv : n.textStyle) css[kv.first] = kv.second;
    auto& r = n.runs[n.baseRun];
    auto family = font(r);
    if (!family.empty() && r.family != dominant) css["font-family"] = family;
    return css;
  }
  if (n.kind == Kind::Box) {
    if (!n.clip && ((n.layout && n.flowText && n.fits) || n.paddingTop)) MinHeight(css);
    if (n.paddingTop && *n.paddingTop) css["padding-top"] = Pixels(*n.paddingTop);
    if (n.paddingBottom) css["padding-bottom"] = Pixels(n.paddingBottom);
    if (n.flow && (!n.layout || std::any_of(n.children.begin(), n.children.end(),
                                            [](auto& c) { return !c.flow; })))
      css["position"] = "relative";
    if (n.layout) {
      LayoutCSS(css, *n.layout);
      if (n.flow && n.layout->row && n.widthType == Sizing::Hug &&
          std::any_of(n.children.begin(), n.children.end(),
                      [](auto& c) { return c.flow && c.maxLines; }))
        css["max-width"] = "100%";
    }
    if (n.clip) css["overflow"] = "hidden";
  }
  if (!n.transform.empty()) {
    css["transform"] = n.transform;
    css["transform-origin"] = "0 0";
  }
  if (n.opacity < 1 && (n.kind != Kind::Placeholder || image)) css["opacity"] = Alpha(n.opacity);
  if (image) {
    switch (n.scaleMode) {
      case ScaleMode::None:
        css["object-fit"] = "none";
        break;
      case ScaleMode::Stretch:
        css["object-fit"] = "fill";
        break;
      case ScaleMode::LetterBox:
        css["object-fit"] = "contain";
        break;
      case ScaleMode::Zoom:
        css["object-fit"] = "cover";
        break;
    }
  }
  if (!n.inkBounds)
    for (auto& kv : n.paint) css[kv.first] = kv.second;
  return css;
}
std::string Emitter::stylesheet(const Style& root, const std::string& selector, float w) const {
  std::string prefix = selector.empty() ? "" : selector + " ";
  auto target = selector.empty() ? ":root" : selector;
  auto fit = report.fit;
  bool rem = fit == HTMLD2CFit::Rem;
  bool units = rem || fit == HTMLD2CFit::Vw;
  auto cap = w > 750 ? 1.f : std::max(1.f, 750.f / w);
  std::string css;
  if (selector.empty())
    css = "*{box-sizing:border-box;margin:0;padding:0}\nbody{background:#F5F5F5;font-family:" +
          std::string(BaseFont) + ";-webkit-font-smoothing:antialiased}\n";
  else
    css = selector + "{display:block;container-type:inline-size;font-family:" + BaseFont +
          ";-webkit-font-smoothing:antialiased}\n" + selector + "," + prefix +
          "*{box-sizing:border-box;margin:0;padding:0}\n";
  css +=
      prefix + "h1," + prefix + "h2," + prefix + "h3{font-size:inherit;font-weight:400}\n" +
      prefix +
      "button{font:inherit;color:inherit;background:none;border:0;cursor:pointer;text-align:"
      "inherit}\n" +
      prefix +
      "input{font:inherit;color:inherit;background:transparent;border:0;outline:0;min-width:0}\n" +
      prefix + "input::placeholder{color:inherit;opacity:1}\n" + prefix +
      ".page *{flex-shrink:0}\n" + prefix + ".page svg," + prefix +
      ".page img{display:block;overflow:visible}\n" + prefix +
      ".sprite{position:absolute;width:0;height:0;overflow:hidden}\n" + prefix +
      ".ph{display:block;background:rgba(8,168,156,.08);outline:1px dashed "
      "rgba(8,168,156,.5);outline-offset:-1px}\n" +
      prefix + ".ph-icon{border-radius:4px}\n";
  // CSS drops the last empty line. End the last styled run (or the paragraph itself) with a
  // generated break so that authored newlines still produce line boxes after textContent edits.
  css += prefix +
         ".pagx-lines:not(:empty):not(:has(>.pagx-lines:not(:empty)))::after"
         "{content:\"\\a\";white-space:pre}\n";
  if (fit == HTMLD2CFit::Scale)
    css += prefix + ".page-wrap{overflow:hidden}\n" + prefix + ".page{transform-origin:0 0}\n";
  Style variables;
  if (units) {
    if (rem && selector.empty())
      css += "html{font-size:min(" + Pixels(cap * 100) + ",calc(100vw / " + Number(w / 100, 4) +
             "))}\n";
    else
      variables[unitVariable] = "min(" + Pixels(cap) + ",calc(" +
                         std::string(selector.empty() ? "100vw" : "100cqw") + " / " + Number(w) +
                         "))";
  }
  for (auto& kv : fonts)
    variables["--ff-" + kv.first] =
        SystemFont(kv.second) ? BaseFont : "\"" + kv.second + "\"," + BaseFont;
  std::vector<std::pair<std::string, std::string>> decls = {{".page", Declarations(root)}};
  for (auto& kv : rules) decls.emplace_back("." + kv.first, Declarations(kv.second));
  static const std::regex color(R"(#[0-9A-F]{6}\b|rgba\(\d+,\d+,\d+,[\d.]+\))");
  std::map<std::string, size_t> counts;
  for (auto& kv : decls) {
    OutsideVariables(kv.second, [&](const std::string& part) {
      for (std::sregex_iterator it(part.begin(), part.end(), color), end; it != end; ++it)
        ++counts[it->str()];
      return std::string{};
    });
  }
  std::map<std::string, std::string> tokens;
  size_t nextColor = 0;
  for (auto& kv : counts)
    if (kv.second >= 3) {
      std::string key;
      do { key = "--c" + std::to_string(++nextColor); } while (authoredVariables.count(key));
      tokens[kv.first] = "var(" + key + ")";
      variables[key] = kv.first;
    }
  if (!variables.empty()) css += target + "{" + Declarations(variables) + "}\n";
  auto generated = [&](const std::string& part) {
    std::string sub;
    size_t last = 0;
    for (std::sregex_iterator i(part.begin(), part.end(), color), e; i != e; ++i) {
      auto it = tokens.find(i->str());
      if (it == tokens.end()) continue;
      size_t pos = static_cast<size_t>(i->position());
      sub.append(part, last, pos - last);
      sub += it->second;
      last = pos + static_cast<size_t>(i->length());
    }
    sub += part.substr(last);
    return units ? Units(sub, rem && selector.empty(), unitVariable) : sub;
  };
  for (const auto& kv : decls)
    css += prefix + kv.first + "{" + OutsideVariables(kv.second, generated) + "}\n";
  return css;
}
std::string Emitter::headLinks() const {
  return FontLinks(options, weights);
}
}  // namespace pagx::d2c

namespace pagx {
std::string FontLinks(const HTMLD2COptions& options,
                      const std::map<std::string, std::set<int>>& weights) {
  std::string links;
  if (options.googleFonts)
    for (auto& kv : weights)
      if (!d2c::SystemFont(kv.first)) {
        for (auto weight : kv.second)
          links += "<link rel=\"stylesheet\" href=\"https://fonts.googleapis.com/css2?family=" +
                   URLSegment(kv.first) + ":wght@" + std::to_string(weight) +
                   "&amp;display=swap\"/>\n";
      }
  if (!options.fontCSS.empty())
    links +=
        "<link rel=\"stylesheet\" href=\"" + HTMLBuilder::EscapeAttr(options.fontCSS) + "\"/>\n";
  return links;
}
}  // namespace pagx
