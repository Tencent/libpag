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
#include <regex>
#include "pagx/html/d2c/D2CConverter.h"

namespace pagx::d2c {
std::string SlugClass(const std::string& name) {
  std::string out;
  bool separator = false;
  for (char c : name) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      if (separator && !out.empty()) out += '-';
      out += c;
      separator = false;
    } else
      separator = true;
  }
  if (!out.empty() && out[0] >= '0' && out[0] <= '9') out = "x-" + out;
  return out;
}
namespace {
std::string Meaningful(const std::string& name) {
  static const std::regex allowed("[A-Za-z][A-Za-z0-9 _-]*");
  static const std::regex generic(
      R"(^(frame|group|rectangle|rect|vector|ellipse|mask|layer|union|subtract|intersect|exclude|path|line|image|img|component|instance|polygon|star|shape|container|auto layout|copy|clip)\b|\d{3,})",
      std::regex::icase);
  return name.size() <= 24 && std::regex_match(name, allowed) && !std::regex_search(name, generic)
             ? SlugClass(name)
             : "";
}
bool Button(const D2CNode& n) {
  if (n.kind != Kind::Box || !n.tag.empty() || n.children.size() > 3 || n.box.height > 64 ||
      n.box.width > 480)
    return false;
  size_t texts = 0;
  for (auto& c : n.children) {
    if (c.kind == Kind::Text && !c.multiline) ++texts;
    else if (c.kind != Kind::Placeholder && c.kind != Kind::Shape)
      return false;
  }
  static const std::regex named("按钮|button|btn", std::regex::icase);
  return texts == 1 && ((n.paint.count("border-radius") &&
                         (n.paint.count("background") || n.paint.count("box-shadow") ||
                          n.paint.count("outline"))) ||
                        std::regex_search(n.name, named));
}
struct Entry {
  D2CNode* node;
  size_t parent;
  size_t end;
  size_t texts;
  bool copyright;
};
size_t Index(D2CNode& n, size_t parent, std::vector<Entry>& nodes) {
  static const std::regex copyright("©|copyright|版权所有|all rights reserved", std::regex::icase);
  size_t i = nodes.size();
  bool text = n.kind == Kind::Text || n.kind == Kind::Input;
  nodes.push_back(
      {&n, parent, 0, text ? 1u : 0u, text && std::regex_search(n.plainText(), copyright)});
  for (auto& c : n.children) {
    auto j = Index(c, i, nodes);
    nodes[i].texts += nodes[j].texts;
    nodes[i].copyright |= nodes[j].copyright;
  }
  nodes[i].end = nodes.size();
  return i;
}
void Context(D2CNode& n, const char* tag, std::string role) {
  n.tag = tag;
  n.role = std::move(role);
  n.semanticContext = true;
}
}  // namespace
void Annotate(D2CNode& page) {
  std::vector<Entry> nodes;
  Index(page, 0, nodes);
  auto ancestor = [&](size_t i, const char* a, const char* b = "") {
    while (i) {
      i = nodes[i].parent;
      auto& tag = nodes[i].node->tag;
      if (tag == a || (*b && tag == b)) return true;
    }
    return false;
  };
  float maxSize = 0;
  for (size_t i = 0; i < nodes.size(); ++i) {
    auto& n = *nodes[i].node;
    if (Button(n) && !ancestor(i, "button")) Context(n, "button", "btn");
    if (n.kind == Kind::Text) maxSize = std::max(maxSize, n.runs[n.baseRun].size);
  }
  size_t title = 0;
  for (size_t i = 0; i < nodes.size(); ++i) {
    auto& n = *nodes[i].node;
    if (n.kind != Kind::Text) continue;
    auto& r = n.runs[n.baseRun];
    if (ancestor(i, "button", "label")) {
      n.tag = "span";
      n.role = "text";
    } else if (!title && r.size == maxSize && r.size >= 28) {
      title = i;
      n.tag = "h1";
      n.role = "title";
    } else if (r.size >= 28) {
      n.tag = "h2";
      n.role = "title";
    } else if (r.size >= 20 && r.weight >= 500) {
      n.tag = "h3";
      n.role = "subtitle";
    } else {
      n.tag = "p";
      n.role = "text";
    }
  }
  size_t tried = 0;
  for (size_t i = 1; i < nodes.size() && tried < 3; i = nodes[i].end) {
    if (nodes[i].node->kind != Kind::Box || nodes[i].node->backgroundLayer) continue;
    ++tried;
    auto j = i;
    while (nodes[j].node->inferred && nodes[j].node->paint.empty() &&
           !nodes[j].node->children.empty() && nodes[j + 1].node->kind == Kind::Box &&
           nodes[j].node->box.height > 120)
      ++j;
    auto& h = *nodes[j].node;
    if (h.box.height > 120 || h.box.width < 0.9f * page.box.width || h.box.y > 1 ||
        !nodes[j].texts || !h.tag.empty())
      continue;
    Context(h, "header", "header");
    for (size_t k = j + 1; k < nodes[j].end; ++k) {
      auto& nav = *nodes[k].node;
      if (nav.kind != Kind::Box || !nav.layout || !nav.layout->row || nav.children.size() < 3 ||
          !nav.tag.empty())
        continue;
      bool all = true;
      for (size_t c = k + 1; c < nodes[k].end; c = nodes[c].end) all &= nodes[c].texts > 0;
      if (all) {
        Context(nav, "nav", "nav");
        break;
      }
    }
    break;
  }
  size_t last = 0, footer = 0;
  do {
    size_t parent = last;
    for (size_t c = parent + 1; c < nodes[parent].end; c = nodes[c].end)
      if (nodes[c].node->kind == Kind::Box && !nodes[c].node->backgroundLayer) last = c;
    if (last == parent) break;
    if (nodes[last].texts >= 8 && nodes[last].copyright) footer = last;
  } while (true);
  if (footer && nodes[footer].node->tag.empty()) Context(*nodes[footer].node, "footer", "footer");
  std::vector<size_t> sections;
  for (size_t i = 1; i < nodes.size(); ++i) {
    auto& n = *nodes[i].node;
    if (n.kind == Kind::Box && n.tag.empty() && n.box.width >= 0.95f * page.box.width &&
        n.box.height >= 200 && !ancestor(i, "header", "footer"))
      sections.push_back(i);
  }
  for (size_t j = 0; j < sections.size(); ++j) {
    auto i = sections[j];
    auto& n = *nodes[i].node;
    if ((j + 1 < sections.size() && sections[j + 1] < nodes[i].end) ||
        (footer > i && footer < nodes[i].end))
      continue;
    auto role = (title > i && title < nodes[i].end) ? std::string("hero") : Meaningful(n.name);
    Context(n, "section", role.empty() ? "section" : role);
  }
  std::vector<std::string> contexts(nodes.size());
  for (size_t i = 1; i < nodes.size(); ++i) {
    auto& n = *nodes[i].node;
    if (n.role.empty()) {
      switch (n.kind) {
        case Kind::Box:
          if (n.stacked) n.role = "stack";
          else if (n.paint.count("background") && n.paint.count("border-radius") &&
                   nodes[i].texts) {
            n.role = "card";
            n.semanticContext = true;
          } else
            n.role = n.layout ? (n.layout->row ? "row" : "col") : "box";
          break;
        case Kind::Slot:
          n.role = "spacer";
          break;
        case Kind::Input:
          n.role = "input";
          break;
        case Kind::Placeholder: {
          auto nm = Meaningful(n.name);
          n.role = n.largeImage ? "img" : "icon";
          if (!nm.empty()) n.role += "-" + nm;
          break;
        }
        case Kind::Shape:
          n.role = std::min(n.box.width, n.box.height) <= 2 ? "line" : "shape";
          break;
        case Kind::Text:
          n.role = "text";
          break;
      }
    }
    auto& context = contexts[nodes[i].parent];
    bool named = n.kind == Kind::Placeholder && n.role.find('-') != std::string::npos;
    n.hint = (!n.semanticContext && !context.empty() && !named && n.role.rfind(context, 0) != 0)
                 ? context + "-" + n.role
                 : n.role;
    contexts[i] = n.semanticContext ? n.role : context;
  }
}
}  // namespace pagx::d2c
