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
#include <algorithm>
#include <cctype>
#include "pagx/html/HTMLResourceLocator.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/d2c/D2CConverter.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "tgfx/core/UTF.h"

namespace pagx::d2c {
namespace {

bool IsSpace(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
}

std::string_view TrimSpace(std::string_view value) {
  while (!value.empty() && IsSpace(value.front())) value.remove_prefix(1);
  while (!value.empty() && IsSpace(value.back())) value.remove_suffix(1);
  return value;
}

bool IsNameChar(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
         c == '_' || c >= 0x80;
}

// A var() fallback is a CSS token stream. In particular, var(--x, #ff) is valid while
// its fallback is not a valid color when --x is undefined. Preserve that distinction.
// Permit one color token or a numeric color function, never arbitrary CSS declarations.
bool IsColorFallback(std::string_view fallback) {
  if (fallback.empty()) return false;
  if (fallback.front() == '#') {
    return fallback.size() > 1 &&
           std::all_of(fallback.begin() + 1, fallback.end(),
                       [](unsigned char c) { return std::isxdigit(c) != 0; });
  }
  auto open = fallback.find('(');
  if (open == std::string_view::npos) {
    // A single CSS identifier (named/keyword/system color); the browser resolves it.
    return std::all_of(fallback.begin(), fallback.end(), [](unsigned char c) {
      return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    });
  }
  auto function = fallback.substr(0, open);
  if (function != "rgb" && function != "rgba" && function != "hsl" && function != "hsla" &&
      function != "hwb" && function != "lab" && function != "lch" && function != "oklab" &&
      function != "oklch" && function != "color")
    return false;
  if (fallback.back() != ')') return false;
  auto args = TrimSpace(fallback.substr(open + 1, fallback.size() - open - 2));
  return !args.empty() && std::all_of(args.begin(), args.end(), [](unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           IsSpace(c) || c == '.' || c == ',' || c == '%' || c == '+' || c == '-' || c == '/';
  }) && args.find("/*") == std::string_view::npos;
}

bool IsVariable(std::string_view value, unsigned depth = 0) {
  if (depth >= 32 || value.size() < 8 || value.substr(0, 4) != "var(" || value.back() != ')') {
    return false;
  }
  auto args = TrimSpace(value.substr(4, value.size() - 5));
  auto comma = args.find(',');
  auto name = TrimSpace(args.substr(0, comma));
  if (name.size() <= 2 || name.substr(0, 2) != "--" ||
      !std::all_of(name.begin() + 2, name.end(), IsNameChar)) {
    return false;
  }
  if (comma == std::string_view::npos) return true;
  auto fallback = TrimSpace(args.substr(comma + 1));
  return IsColorFallback(fallback) || IsVariable(fallback, depth + 1);
}

ColorBinding ParseBinding(const std::string& raw, const Color* color) {
  auto text = TrimSpace(raw);
  if (text.size() > 4096) return {};
  auto colon = text.find(':');
  std::string_view name, declaration;
  auto value = text;
  if (colon != std::string_view::npos) {
    name = TrimSpace(text.substr(0, colon));
    if (name != "color" && name != "background-color" && name != "fill" && name != "stroke" &&
        name != "stop-color")
      return {};
    if (text.back() == ';') text.remove_suffix(1);
    declaration = text;
    value = TrimSpace(text.substr(colon + 1));
  }
  if (!IsVariable(value)) return {};
  ColorBinding binding{std::string(value), std::string(declaration), std::string(name)};
  // A validated chain ends in either a bare variable or an authored color fallback.
  // SVG and CSS can emit the full declaration, so keep both forms in sync.
  auto inner = value.rfind("var(");
  if (color && value.find(',', inner) == std::string_view::npos) {
    auto end = value.find(')', inner);
    auto fallback = ", " + ColorToRGBA(*color);
    binding.expression.insert(end, fallback);
    if (!declaration.empty())
      binding.declaration.insert(declaration.find("var(") + end, fallback);
  }
  return binding;
}

const Color* ResolvedColor(const Node* node) {
  if (node && node->nodeType() == NodeType::Fill) node = static_cast<const Fill*>(node)->color;
  if (node && node->nodeType() == NodeType::Stroke) node = static_cast<const Stroke*>(node)->color;
  if (!node) return nullptr;
  if (node->nodeType() == NodeType::SolidColor) return &static_cast<const SolidColor*>(node)->color;
  if (node->nodeType() == NodeType::ColorStop) return &static_cast<const ColorStop*>(node)->color;
  return nullptr;
}

// Match the editor's grouped variable names. Skip Chinese group names, but never
// substitute a parent group when the leaf itself is unusable.
std::string VariableName(std::string_view name) {
  if (name.empty() || name.size() > 4096) return {};
  name = TrimSpace(name);
  if (name.substr(0, 2) == "--") name.remove_prefix(2);
  std::string result, part;
  bool space = false, skip = false;
  auto ptr = name.data(), end = ptr + name.size();
  while (ptr < end) {
    auto c = tgfx::UTF::NextUTF8(&ptr, end);
    if (c < 0) return {};
    if (c == '/') {
      if (!skip && !part.empty()) result += part + "-";
      part.clear();
      space = skip = false;
    } else if ((c >= 0x3000 && c <= 0x303f) || (c >= 0x3400 && c <= 0x4dbf) ||
               (c >= 0x4e00 && c <= 0x9fff) || (c >= 0xff00 && c <= 0xffef) ||
               (c >= 0x20000 && c <= 0x2ffff)) {
      skip = true;
    } else if (c < 128) {
      if (IsSpace(static_cast<char>(c))) {
        space = !part.empty();
      } else if (IsNameChar(static_cast<unsigned char>(c))) {
        if (space) part += '-';
        part += static_cast<char>(c);
        space = false;
      } else if (c == ';' || c == ':' || c == '{' || c == '}') {
        return {};
      }
    }
  }
  return skip || part.empty() ? std::string{} : result + part;
}

ColorBinding NamedBinding(const Node* node, ColorBinding binding) {
  // A public name can be shared across libraries. Allow independent overrides without
  // exporting raw library identifiers or losing the original public name and fallback.
  const auto& ref = Metadata(node, "color-var-ref");
  if (ref.empty() || ref.size() > 4096) return binding;
  auto value = "var(--pagx-" + StableId(ref) + ", " + binding.expression + ")";
  if (!binding.declaration.empty())
    binding.declaration.replace(binding.declaration.find("var("), binding.expression.size(), value);
  binding.expression = std::move(value);
  return binding;
}

ColorBinding LegacyBinding(const Node* node, const Color& color) {
  const auto& web = Metadata(node, "color-var-web");
  if (auto binding = ParseBinding(web, &color)) return binding;
  auto name = VariableName(Metadata(node, "color-var-name"));
  if (name.empty()) return {};
  return NamedBinding(node, {"var(--" + name + ", " + ColorToRGBA(color) + ")", {}, {}});
}

}  // namespace

ColorBinding ColorBinding::Read(const Node* owner, const Node* source) {
  for (auto* node : {owner, source}) {
    if (!node || node->customData.empty()) continue;
    auto* color = ResolvedColor(source ? source : node);
    auto it = node->customData.find("css-color");
    if (it != node->customData.end()) {
      if (auto binding = ParseBinding(it->second, color)) {
        if (Metadata(node, "css-color-source") == "name")
          return NamedBinding(node, std::move(binding));
        return binding;
      }
    }
    if (color) {
      if (auto binding = LegacyBinding(node, *color)) return binding;
    }
  }
  return {};
}

bool ColorBinding::HasBoundStop(const Gradient* gradient) {
  return gradient && std::any_of(gradient->colorStops.begin(), gradient->colorStops.end(),
                                 [](const auto* stop) { return bool(Read(stop)); });
}

std::string ColorBinding::cssValue(float paintAlpha) const {
  if (paintAlpha >= 1.0f) return expression;
  // Apply only the independent painter opacity. The variable supplies its own RGBA alpha.
  return "color-mix(in srgb, " + expression + " " +
         Alpha(std::max(0.0f, paintAlpha) * 100.0f) + "%, transparent)";
}

std::string ColorBinding::withFallback(const std::string& color, float alpha) const {
  // Read() has validated this grammar. Preserve each variable in a nested chain and use
  // this particular painter's actual color when none of the variables resolve.
  std::string_view value = expression;
  std::string result;
  size_t levels = 0;
  while (value.substr(0, 4) == "var(") {
    value = TrimSpace(value.substr(4, value.size() - 5));
    auto comma = value.find(',');
    result += "var(" + std::string(TrimSpace(value.substr(0, comma))) + ",";
    ++levels;
    if (comma == std::string_view::npos) break;
    value = TrimSpace(value.substr(comma + 1));
  }
  result += color + std::string(levels, ')');
  if (alpha < 1)
    result = "color-mix(in srgb, " + result + " " + Alpha(std::max(0.f, alpha) * 100) +
             "%, transparent)";
  return result;
}

std::pair<std::string, std::string> ColorBinding::cssProperty(std::string_view name,
                                                              float alpha) const {
  if (name == property && alpha == 1) {
    auto colon = declaration.find(':');
    return {std::string(declaration.substr(0, colon)), std::string(declaration.substr(colon + 1))};
  }
  return {std::string(name), cssValue(alpha)};
}
}  // namespace pagx::d2c
