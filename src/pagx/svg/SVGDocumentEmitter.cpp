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

#include "pagx/svg/SVGDocumentEmitter.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <variant>
#include "base/utils/MathUtil.h"
#include "pagx/PAGXChannelTable.h"
#include "pagx/PAGXDocument.h"
#include "pagx/TextLayout.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/ConicGradient.h"
#include "pagx/nodes/DiamondGradient.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/MergePath.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/svg/SVGAnimationWriter.h"
#include "pagx/svg/SVGBlendMode.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/svg/SVGTrackCompiler.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "pagx/utils/ModifierResolver.h"
#include "pagx/utils/PolystarPath.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/TextPaintUtils.h"
#include "pagx/utils/TextPathUtils.h"
#include "pagx/utils/TextSelectorUtils.h"
#include "pagx/utils/TextUtils.h"
#include "pagx/utils/VectorGeometryUtils.h"
#include "pagx/utils/Woff2FontGenerator.h"
#include "pagx/xml/XMLBuilder.h"
#include "renderer/LayerBuilder.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/Font.h"
#include "tgfx/core/Path.h"
#include "tgfx/core/PathEffect.h"
#include "tgfx/core/PathGeometry.h"
#include "vector/RepeaterGeometry.h"
#include "vector/VectorLayout.h"
#include "vector/VectorScope.h"

namespace pagx {

using pag::FloatNearlyZero;

std::string FormatSVGDocumentDrawIdentity(const SVGDocumentDrawIdentityParts& parts) {
  std::string identity =
      parts.layerPath + "/source" + parts.sourcePath + "/painter" + parts.painterPath;
  for (const auto& origin : parts.origins) {
    identity += "/origin" + origin.path;
    for (const auto& copy : origin.copies) {
      identity += "/from" + copy.path + "/copy[" + std::to_string(copy.copyIndex) + "]";
    }
  }
  for (const auto& copy : parts.repeats) {
    identity += "/repeat" + copy.path + "/copy[" + std::to_string(copy.copyIndex) + "]";
  }
  identity += "/glyph[" + std::to_string(parts.glyphOrdinal) + "]";
  identity += parts.overlay ? "/overlay" : "/base";
  return identity;
}

namespace {

bool DecodeSVGUtf8CodePoint(const std::string& value, size_t* index, uint32_t* codePoint) {
  auto lead = static_cast<unsigned char>(value[*index]);
  if (lead < 0x80) {
    *codePoint = lead;
    *index += 1;
    return true;
  }
  size_t length = 0;
  uint32_t result = 0;
  uint32_t minimum = 0;
  if ((lead & 0xE0) == 0xC0) {
    length = 2;
    result = lead & 0x1F;
    minimum = 0x80;
  } else if ((lead & 0xF0) == 0xE0) {
    length = 3;
    result = lead & 0x0F;
    minimum = 0x800;
  } else if ((lead & 0xF8) == 0xF0) {
    length = 4;
    result = lead & 0x07;
    minimum = 0x10000;
  } else {
    return false;
  }
  if (*index + length > value.size()) {
    return false;
  }
  for (size_t offset = 1; offset < length; ++offset) {
    auto next = static_cast<unsigned char>(value[*index + offset]);
    if ((next & 0xC0) != 0x80) {
      return false;
    }
    result = (result << 6) | (next & 0x3F);
  }
  if (result < minimum || result > 0x10FFFF || (result >= 0xD800 && result <= 0xDFFF)) {
    return false;
  }
  *codePoint = result;
  *index += length;
  return true;
}

bool IsXMLNameStartChar(uint32_t codePoint) {
  if (codePoint == ':' || codePoint == '_' || (codePoint >= 'A' && codePoint <= 'Z') ||
      (codePoint >= 'a' && codePoint <= 'z')) {
    return true;
  }
  return (codePoint >= 0xC0 && codePoint <= 0xD6) || (codePoint >= 0xD8 && codePoint <= 0xF6) ||
         (codePoint >= 0xF8 && codePoint <= 0x2FF) || (codePoint >= 0x370 && codePoint <= 0x37D) ||
         (codePoint >= 0x37F && codePoint <= 0x1FFF) ||
         (codePoint >= 0x200C && codePoint <= 0x200D) ||
         (codePoint >= 0x2070 && codePoint <= 0x218F) ||
         (codePoint >= 0x2C00 && codePoint <= 0x2FEF) ||
         (codePoint >= 0x3001 && codePoint <= 0xD7FF) ||
         (codePoint >= 0xF900 && codePoint <= 0xFDCF) ||
         (codePoint >= 0xFDF0 && codePoint <= 0xFFFD) ||
         (codePoint >= 0x10000 && codePoint <= 0xEFFFF);
}

bool IsXMLNameChar(uint32_t codePoint) {
  if (IsXMLNameStartChar(codePoint)) {
    return true;
  }
  if (codePoint == '-' || codePoint == '.' || (codePoint >= '0' && codePoint <= '9') ||
      codePoint == 0xB7) {
    return true;
  }
  return (codePoint >= 0x300 && codePoint <= 0x36F) || (codePoint >= 0x203F && codePoint <= 0x2040);
}

std::string TrimFamilyName(const std::string& value) {
  auto start = value.find_first_not_of(" \t\r\n");
  if (start == std::string::npos) {
    return {};
  }
  auto end = value.find_last_not_of(" \t\r\n");
  return value.substr(start, end - start + 1);
}

std::string FoldFamilyKey(const std::string& value) {
  std::string key = TrimFamilyName(value);
  for (auto& character : key) {
    character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
  }
  return key;
}

std::string QuoteFamilyName(const std::string& rawFamily) {
  auto family = TrimFamilyName(rawFamily);
  if (family.empty()) {
    return {};
  }
  bool plain = !std::isdigit(static_cast<unsigned char>(family.front()));
  for (unsigned char character : family) {
    plain = plain && (std::isalnum(character) != 0 || character == ' ' || character == '-' ||
                      character == '_');
  }
  if (plain) {
    return family;
  }
  return "'" + EscapeCssFontFamily(family) + "'";
}

std::string FormatFamilyList(const std::string& primaryFamily, const std::string& fallbackFamily) {
  std::string value = QuoteFamilyName(primaryFamily);
  const std::string primaryKey = FoldFamilyKey(primaryFamily);
  const std::string fallbackKey = FoldFamilyKey(fallbackFamily);
  if (!fallbackKey.empty() && fallbackKey != primaryKey) {
    if (!value.empty()) {
      value += ", ";
    }
    value += QuoteFamilyName(fallbackFamily);
  }
  return value;
}

struct SVGTextFontStyle {
  std::string weight = {};
  std::string style = {};
};

SVGTextFontStyle ResolveSVGTextFontStyle(const std::string& fontStyle, bool fauxBold,
                                         bool fauxItalic) {
  SVGTextFontStyle result = {};
  const auto face = ParseCSSFontFaceStyle(fontStyle);
  result.weight = FormatCSSFontWeight(face.weight);
  if (result.weight.empty() && fauxBold) {
    result.weight = "bold";
  }
  result.style = FormatCSSFontStyle(face.italic || fauxItalic);
  return result;
}

void WriteSVGFontStyle(XMLBuilder& out, const SVGTextFontStyle& fontStyle) {
  out.addAttribute("font-weight", fontStyle.weight);
  out.addAttribute("font-style", fontStyle.style);
}

void WriteSVGTextAttributes(XMLBuilder& out, const std::string& family,
                            const std::string& fallbackFamily, float fontSize,
                            const SVGTextFontStyle& fontStyle, float letterSpacing) {
  out.addAttribute("font-family", FormatFamilyList(family, fallbackFamily));
  out.addRequiredAttribute("font-size", fontSize);
  out.addRequiredAttribute("font-kerning", "none");
  out.addRequiredAttribute("font-variant-ligatures", "none");
  WriteSVGFontStyle(out, fontStyle);
  if (std::isfinite(letterSpacing) && letterSpacing != 0.0f) {
    out.addAttribute("letter-spacing", FloatToString(letterSpacing));
  }
}

void WriteTextRunSpan(XMLBuilder& out, const SVGNativeTextRunSpec& run, bool includeFamily,
                      bool spanSpace, float hostFontSize, const SVGTextFontStyle& hostFontStyle) {
  out.openElement("tspan");
  if (includeFamily) {
    out.addAttribute("font-family", run.family);
  }
  out.addRequiredAttribute("x", run.xList);
  out.addRequiredAttribute("y", run.yList);
  if (std::fabs(run.fontSize - hostFontSize) > 1e-4f * std::max(1.0f, hostFontSize)) {
    out.addRequiredAttribute("font-size", run.fontSize);
  }
  if (run.weight != hostFontStyle.weight) {
    out.addRequiredAttribute("font-weight", run.weight.empty() ? "normal" : run.weight);
  }
  if (run.style != hostFontStyle.style) {
    out.addRequiredAttribute("font-style", run.style.empty() ? "normal" : run.style);
  }
  if (spanSpace && run.text.find_first_of(" \t\n\r") != std::string::npos) {
    out.addAttribute("xml:space", "preserve");
  }
  out.closeElementWithText(run.text);
}

std::string ElementPathFor(const std::vector<Element*>& elements, const Element* target,
                           const std::string& prefix) {
  if (target == nullptr) {
    return {};
  }
  for (size_t index = 0; index < elements.size(); ++index) {
    const auto* element = elements[index];
    if (element == nullptr) {
      continue;
    }
    std::string path = prefix + "/element[" + std::to_string(index) + "]";
    if (element == target) {
      return path;
    }
    if (element->nodeType() == NodeType::Group) {
      auto nested = ElementPathFor(static_cast<const Group*>(element)->elements, target, path);
      if (!nested.empty()) {
        return nested;
      }
    } else if (element->nodeType() == NodeType::TextBox) {
      auto nested = ElementPathFor(static_cast<const TextBox*>(element)->elements, target, path);
      if (!nested.empty()) {
        return nested;
      }
    }
  }
  return {};
}

bool HasDirectGlyphStyle(const GlyphPaintStyle& style) {
  return style.fillColor.alpha > 0.0f || style.strokeColor.alpha > 0.0f ||
         style.strokeWidth != 0.0f || style.strokeWidthFactor != 0.0f || style.alpha != 1.0f;
}

bool HasGlyphPaintOverrides(const std::vector<GlyphPaintStyle>& styles) {
  for (const auto& style : styles) {
    if (HasDirectGlyphStyle(style)) {
      return true;
    }
  }
  return false;
}

bool IsPrivateUseCodePoint(uint32_t codePoint) {
  return (codePoint >= 0xE000u && codePoint <= 0xF8FFu) ||
         (codePoint >= 0xF0000u && codePoint <= 0xFFFFDu) ||
         (codePoint >= 0x100000u && codePoint <= 0x10FFFDu);
}

bool ContainsPrivateUse(const std::string& text) {
  size_t index = 0;
  while (index < text.size()) {
    uint32_t codePoint = 0;
    if (!DecodeSVGUtf8CodePoint(text, &index, &codePoint)) {
      ++index;
      continue;
    }
    if (IsPrivateUseCodePoint(codePoint)) {
      return true;
    }
  }
  return false;
}

bool ContainsBidiReorderingCodePoint(const std::string& text) {
  size_t index = 0;
  while (index < text.size()) {
    uint32_t codePoint = 0;
    if (!DecodeSVGUtf8CodePoint(text, &index, &codePoint)) {
      ++index;
      continue;
    }
    if ((codePoint >= 0x0590u && codePoint <= 0x08FFu) ||
        (codePoint >= 0xFB1Du && codePoint <= 0xFDFFu) ||
        (codePoint >= 0xFE70u && codePoint <= 0xFEFFu) ||
        (codePoint >= 0x200Eu && codePoint <= 0x200Fu) ||
        (codePoint >= 0x202Au && codePoint <= 0x202Eu) ||
        (codePoint >= 0x2066u && codePoint <= 0x2069u)) {
      return true;
    }
  }
  return false;
}

bool CanEmitPuaFallbackText(const Text* text) {
  if (text == nullptr || text->text.empty() || ContainsPrivateUse(text->text)) {
    return false;
  }
  size_t codePoints = 0;
  size_t index = 0;
  while (index < text->text.size()) {
    uint32_t codePoint = 0;
    if (!DecodeSVGUtf8CodePoint(text->text, &index, &codePoint)) {
      return false;
    }
    ++codePoints;
  }
  size_t glyphCount = 0;
  for (const auto* run : text->glyphRuns) {
    if (run == nullptr) {
      return false;
    }
    glyphCount += run->glyphs.size();
  }
  return glyphCount > 0 && codePoints == glyphCount;
}

bool HasShapeModifierScope(const std::vector<Element*>& elements) {
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    auto type = element->nodeType();
    if (type == NodeType::TrimPath || type == NodeType::RoundCorner ||
        type == NodeType::MergePath) {
      return true;
    }
    if (type == NodeType::Group &&
        HasShapeModifierScope(static_cast<const Group*>(element)->elements)) {
      return true;
    }
    if (type == NodeType::TextBox &&
        HasShapeModifierScope(static_cast<const TextBox*>(element)->elements)) {
      return true;
    }
  }
  return false;
}

bool IsWhitespaceOnlyText(const std::string& text) {
  for (char value : text) {
    if (value != ' ' && value != '\t' && value != '\r' && value != '\n') {
      return false;
    }
  }
  return true;
}

bool HasMultipleTextBaselines(const Text* text) {
  if (text == nullptr || text->glyphRuns.size() < 2) {
    return false;
  }
  float baseline = text->glyphRuns.front() == nullptr ? 0.0f : text->glyphRuns.front()->y;
  for (const auto* run : text->glyphRuns) {
    if (run != nullptr && std::fabs(run->y - baseline) > 0.5f) {
      return true;
    }
  }
  return false;
}

bool GlyphHasLocalTransform(const GlyphRun* run, size_t index) {
  if (run == nullptr) {
    return false;
  }
  if (index < run->rotations.size() && run->rotations[index] != 0.0f) {
    return true;
  }
  if (index < run->skews.size() && run->skews[index] != 0.0f) {
    return true;
  }
  if (index < run->scales.size() &&
      (run->scales[index].x != 1.0f || run->scales[index].y != 1.0f)) {
    return true;
  }
  if (index < run->anchors.size() &&
      (run->anchors[index].x != 0.0f || run->anchors[index].y != 0.0f)) {
    return true;
  }
  return false;
}

bool HasValidGlyphTransform(const std::vector<GlyphTransformOverride>& transforms) {
  for (const auto& transform : transforms) {
    if (transform.valid) {
      return true;
    }
  }
  return false;
}

bool GlyphTransformMatchesScale(const Matrix& matrix, float scale) {
  constexpr float tolerance = 1e-5f;
  const float limit = tolerance * std::fabs(scale);
  return std::fabs(matrix.a - scale) <= limit && std::fabs(matrix.d - scale) <= limit &&
         std::fabs(matrix.b) <= limit && std::fabs(matrix.c) <= limit;
}

void AppendUtf8CodePoint(std::string* result, uint32_t codePoint) {
  if (result == nullptr) {
    return;
  }
  if (codePoint <= 0x7F) {
    result->push_back(static_cast<char>(codePoint));
    return;
  }
  if (codePoint <= 0x7FF) {
    result->push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
    result->push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    return;
  }
  if (codePoint <= 0xFFFF) {
    result->push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
    result->push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
    result->push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    return;
  }
  result->push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
  result->push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
  result->push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
  result->push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
}

// XML 1.0 cannot carry plane-end noncharacters, and PUA glyph slots must not pose as authored text.
bool IsDirectUnicode(uint32_t codePoint) {
  if (codePoint < 0x20 || codePoint == 0x7F || codePoint > 0x10FFFF ||
      (codePoint >= 0xD800 && codePoint <= 0xDFFF) || (codePoint & 0xFFFFu) >= 0xFFFEu) {
    return false;
  }
  return !IsPrivateUseCodePoint(codePoint);
}

}  // namespace

bool IsValidSVGId(const std::string& value) {
  if (value.empty()) {
    return false;
  }
  size_t index = 0;
  uint32_t codePoint = 0;
  if (!DecodeSVGUtf8CodePoint(value, &index, &codePoint) || !IsXMLNameStartChar(codePoint)) {
    return false;
  }
  while (index < value.size()) {
    if (!DecodeSVGUtf8CodePoint(value, &index, &codePoint) || !IsXMLNameChar(codePoint)) {
      return false;
    }
  }
  return true;
}

namespace {

std::string JoinFloats(const float* values, size_t count, char separator) {
  std::string result;
  if (count == 0) {
    return result;
  }
  result.reserve(count * 12);
  for (size_t i = 0; i < count; i++) {
    if (i > 0) {
      result += separator;
    }
    result += FloatToString(values[i]);
  }
  return result;
}

std::string ColorToSVGString(const Color& color) {
  float channels[3] = {color.red, color.green, color.blue};
  bool byteExact = true;
  int bytes[3] = {};
  for (size_t i = 0; i < 3; ++i) {
    float scaled = channels[i] * 255.0f;
    float rounded = std::round(scaled);
    if (std::fabs(scaled - rounded) > 1e-3f || rounded < 0.0f || rounded > 255.0f) {
      byteExact = false;
      break;
    }
    bytes[i] = static_cast<int>(rounded);
  }
  if (byteExact) {
    char buf[8];
    snprintf(buf, sizeof(buf), "#%02X%02X%02X", bytes[0], bytes[1], bytes[2]);
    return buf;
  }
  return "rgb(" + FloatToString(color.red * 100.0f) + "%," + FloatToString(color.green * 100.0f) +
         "%," + FloatToString(color.blue * 100.0f) + "%)";
}

std::string ColorToDisplayP3String(const Color& color) {
  float channels[3] = {color.red, color.green, color.blue};
  return "color(display-p3 " + JoinFloats(channels, 3, ' ') + ")";
}

std::string MatrixToSVGTransform(const Matrix& matrix) {
  if (matrix.isIdentity()) {
    return {};
  }
  float values[6] = {matrix.a, matrix.b, matrix.c, matrix.d, matrix.tx, matrix.ty};
  return "matrix(" + JoinFloats(values, 6, ' ') + ")";
}

void AppendStyleEntry(std::string& style, const char* name, const std::string& value) {
  style += name;
  style += ':';
  style += value;
  style += ';';
}

void AppendBlendModeStyle(std::string& styleStr, BlendMode mode) {
  if (mode == BlendMode::Normal) {
    return;
  }
  auto blendStr = BlendModeToSVGString(mode);
  if (blendStr == nullptr) {
    return;
  }
  AppendStyleEntry(styleStr, "mix-blend-mode", blendStr);
}

void AppendP3ColorStyle(std::string& styleStr, const char* property, const ColorSource* colorSource,
                        const std::string& srgbHex, float effectiveAlpha) {
  if (colorSource == nullptr || colorSource->nodeType() != NodeType::SolidColor) {
    return;
  }
  auto* solid = static_cast<const SolidColor*>(colorSource);
  if (solid->color.colorSpace != ColorSpace::DisplayP3) {
    return;
  }
  AppendStyleEntry(styleStr, property, srgbHex);
  AppendStyleEntry(styleStr, property, ColorToDisplayP3String(solid->color));
  std::string opacityProp = property;
  opacityProp += "-opacity";
  AppendStyleEntry(styleStr, opacityProp.c_str(), CssFloatToString(effectiveAlpha));
}

bool IsGradientSource(const ColorSource* source) {
  if (source == nullptr) {
    return false;
  }
  switch (source->nodeType()) {
    case NodeType::LinearGradient:
    case NodeType::RadialGradient:
    case NodeType::ConicGradient:
    case NodeType::DiamondGradient:
      return true;
    default:
      return false;
  }
}

struct StrokeDashPattern {
  DashPatternResult result = DashPatternResult::Invalid;
  DashPattern pattern = {};
};

StrokeDashPattern BuildStrokeDashPattern(const Stroke* stroke) {
  StrokeDashPattern resolved = {};
  if (stroke == nullptr) {
    resolved.result = DashPatternResult::NoDash;
    return resolved;
  }
  resolved.result =
      ResolveDashPattern(stroke->dashes, stroke->width, stroke->cap == LineCap::Square,
                         stroke->dashAdaptive, &resolved.pattern);
  if (resolved.result == DashPatternResult::Invalid || std::isfinite(stroke->dashOffset)) {
    return resolved;
  }
  resolved.result = DashPatternResult::Invalid;
  resolved.pattern = {};
  return resolved;
}

bool StrokeHasDashOffsetAnimation(const SVGAnimationWriter* animator, const Stroke* stroke) {
  return animator != nullptr && stroke != nullptr &&
         animator->FindBinding(stroke, "dashOffset") != nullptr;
}

void ApplyStrokeShapeAttributes(XMLBuilder& out, const Stroke* stroke,
                                const DashPattern& dashPattern, float strokeWidth,
                                float lengthScale) {
  if (strokeWidth != 1.0f) {
    out.addAttribute("stroke-width", FloatToString(strokeWidth));
  }
  if (stroke->cap == LineCap::Round) {
    out.addAttribute("stroke-linecap", "round");
  } else if (stroke->cap == LineCap::Square) {
    out.addAttribute("stroke-linecap", "square");
  }
  if (stroke->join == LineJoin::Round) {
    out.addAttribute("stroke-linejoin", "round");
  } else if (stroke->join == LineJoin::Bevel) {
    out.addAttribute("stroke-linejoin", "bevel");
  }
  if (stroke->join == LineJoin::Miter && stroke->miterLimit != 4.0f) {
    out.addAttribute("stroke-miterlimit", FloatToString(stroke->miterLimit));
  }
  if (dashPattern.mode == DashMode::Fixed && !dashPattern.intervals.empty()) {
    if (lengthScale == 1.0f) {
      out.addAttribute("stroke-dasharray",
                       JoinFloats(dashPattern.intervals.data(), dashPattern.intervals.size(), ','));
    } else {
      std::vector<float> scaled = {};
      scaled.reserve(dashPattern.intervals.size());
      for (const auto value : dashPattern.intervals) {
        scaled.push_back(value * lengthScale);
      }
      out.addAttribute("stroke-dasharray", JoinFloats(scaled.data(), scaled.size(), ','));
    }
  }
  if (std::isfinite(stroke->dashOffset) && stroke->dashOffset != 0.0f) {
    out.addAttribute("stroke-dashoffset", FloatToString(stroke->dashOffset * lengthScale));
  }
}

std::shared_ptr<tgfx::PathEffect> MakeDashEffect(const Stroke* stroke, const DashPattern& pattern) {
  if (stroke == nullptr || pattern.mode == DashMode::None || pattern.intervals.empty()) {
    return nullptr;
  }
  return tgfx::PathEffect::MakeDash(pattern.intervals.data(),
                                    static_cast<int>(pattern.intervals.size()), stroke->dashOffset,
                                    pattern.mode == DashMode::Adaptive);
}

bool ApplyDashPatternToPath(tgfx::Path* path, const Stroke* stroke, const DashPattern& pattern) {
  if (path == nullptr) {
    return false;
  }
  auto effect = MakeDashEffect(stroke, pattern);
  return effect != nullptr && effect->filterPath(path);
}

bool HasAdaptiveGlyphStroke(const FillStrokeInfo& fs) {
  if (fs.stroke == nullptr || !(fs.stroke->width > 0.0f)) {
    return false;
  }
  const auto dash = BuildStrokeDashPattern(fs.stroke);
  return dash.result == DashPatternResult::Pattern && dash.pattern.mode == DashMode::Adaptive;
}

// Adaptive glyph dashes and animated aligned glyph strokes both require glyph geometry output
// (materialized dash paths or native clip/mask bands) instead of SVG text.
bool GlyphStrokeNeedsOutline(const FillStrokeInfo& fs, const SVGAnimationWriter* animator) {
  if (HasAdaptiveGlyphStroke(fs)) {
    return true;
  }
  return fs.stroke != nullptr && fs.stroke->width > 0.0f &&
         fs.stroke->align != StrokeAlign::Center && animator != nullptr &&
         animator->HasPainterAnimates(nullptr, fs.stroke);
}

bool AdaptiveDashWidthChangesPattern(const Stroke* stroke, const SVGAnimationWriter* animator) {
  if (stroke == nullptr || animator == nullptr) {
    return false;
  }
  return animator->ClassifyStrokeDashWidth(stroke) == SVGStrokeDashWidthChange::AdaptiveConflict;
}

bool TryInvertAffineMatrix(const Matrix& matrix, Matrix* result) {
  double determinant =
      static_cast<double>(matrix.a) * matrix.d - static_cast<double>(matrix.b) * matrix.c;
  if (determinant == 0 || !std::isfinite(determinant)) {
    return false;
  }
  double inverse = 1 / determinant;
  result->a = static_cast<float>(matrix.d * inverse);
  result->b = static_cast<float>(-matrix.b * inverse);
  result->c = static_cast<float>(-matrix.c * inverse);
  result->d = static_cast<float>(matrix.a * inverse);
  result->tx = -(result->a * matrix.tx + result->c * matrix.ty);
  result->ty = -(result->b * matrix.tx + result->d * matrix.ty);
  return std::isfinite(result->a) && std::isfinite(result->b) && std::isfinite(result->c) &&
         std::isfinite(result->d) && std::isfinite(result->tx) && std::isfinite(result->ty);
}

bool IsFiniteRectBounds(const Rect& rect) {
  return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
         std::isfinite(rect.height) && rect.width >= 0.0f && rect.height >= 0.0f;
}

Rect UnionFiniteRects(const Rect& first, const Rect& second) {
  if (!IsFiniteRectBounds(first)) {
    return second;
  }
  if (!IsFiniteRectBounds(second)) {
    return first;
  }
  Rect result = {};
  if (!MakeOutwardRect(std::min(static_cast<double>(first.x), static_cast<double>(second.x)),
                       std::min(static_cast<double>(first.y), static_cast<double>(second.y)),
                       std::max(static_cast<double>(first.x) + first.width,
                                static_cast<double>(second.x) + second.width),
                       std::max(static_cast<double>(first.y) + first.height,
                                static_cast<double>(second.y) + second.height),
                       &result)) {
    result.x = std::numeric_limits<float>::quiet_NaN();
    result.y = std::numeric_limits<float>::quiet_NaN();
    result.width = std::numeric_limits<float>::quiet_NaN();
    result.height = std::numeric_limits<float>::quiet_NaN();
  }
  return result;
}

bool ComputePlacedImageRectSVG(const ImagePattern* pattern, int imgW, int imgH,
                               const Rect& shapeBounds, Rect* result) {
  const auto& M = pattern->matrix;
  if (std::fabs(M.b) > 1e-6f || std::fabs(M.c) > 1e-6f) {
    return false;
  }
  if (M.a <= 0 || M.d <= 0) {
    return false;
  }
  float transformedW = static_cast<float>(imgW) * M.a;
  float transformedH = static_cast<float>(imgH) * M.d;
  if (transformedW <= 0 || transformedH <= 0) {
    return false;
  }
  if (pattern->scaleMode == ScaleMode::None) {
    *result = Rect::MakeXYWH(M.tx, M.ty, transformedW, transformedH);
    return true;
  }
  if (shapeBounds.isEmpty()) {
    return false;
  }
  float sx = shapeBounds.width / transformedW;
  float sy = shapeBounds.height / transformedH;
  switch (pattern->scaleMode) {
    case ScaleMode::Stretch:
      *result = Rect::MakeXYWH(shapeBounds.x, shapeBounds.y, shapeBounds.width, shapeBounds.height);
      return true;
    case ScaleMode::LetterBox: {
      float s = std::min(sx, sy);
      float w = transformedW * s;
      float h = transformedH * s;
      *result = Rect::MakeXYWH(shapeBounds.x + (shapeBounds.width - w) / 2.0f,
                               shapeBounds.y + (shapeBounds.height - h) / 2.0f, w, h);
      return true;
    }
    case ScaleMode::Zoom: {
      float s = std::max(sx, sy);
      float w = transformedW * s;
      float h = transformedH * s;
      *result = Rect::MakeXYWH(shapeBounds.x + (shapeBounds.width - w) / 2.0f,
                               shapeBounds.y + (shapeBounds.height - h) / 2.0f, w, h);
      return true;
    }
    case ScaleMode::None:
      break;
  }
  return false;
}

Rect TransformBoundsToLayer(const Rect& bounds, const Matrix& matrix) {
  if (bounds.isEmpty() || matrix.isIdentity()) {
    return bounds;
  }
  Point corners[4] = {{bounds.x, bounds.y},
                      {bounds.x + bounds.width, bounds.y},
                      {bounds.x + bounds.width, bounds.y + bounds.height},
                      {bounds.x, bounds.y + bounds.height}};
  float minX = std::numeric_limits<float>::max();
  float minY = std::numeric_limits<float>::max();
  float maxX = std::numeric_limits<float>::lowest();
  float maxY = std::numeric_limits<float>::lowest();
  for (const auto& corner : corners) {
    auto mapped = matrix.mapPoint(corner);
    minX = std::min(minX, mapped.x);
    minY = std::min(minY, mapped.y);
    maxX = std::max(maxX, mapped.x);
    maxY = std::max(maxY, mapped.y);
  }
  if (!(maxX > minX) || !(maxY > minY)) {
    return {};
  }
  return Rect::MakeLTRB(minX, minY, maxX, maxY);
}

tgfx::Stroke MakeTGFXStroke(const Stroke* stroke) {
  tgfx::Stroke result = {};
  if (stroke == nullptr) {
    return result;
  }
  result.width = stroke->width;
  result.cap = stroke->cap == LineCap::Round
                   ? tgfx::LineCap::Round
                   : (stroke->cap == LineCap::Square ? tgfx::LineCap::Square : tgfx::LineCap::Butt);
  result.join =
      stroke->join == LineJoin::Round
          ? tgfx::LineJoin::Round
          : (stroke->join == LineJoin::Bevel ? tgfx::LineJoin::Bevel : tgfx::LineJoin::Miter);
  result.miterLimit = stroke->miterLimit;
  return result;
}

tgfx::StrokeAlign ToTGFXStrokeAlign(StrokeAlign align) {
  switch (align) {
    case StrokeAlign::Inside:
      return tgfx::StrokeAlign::Inside;
    case StrokeAlign::Outside:
      return tgfx::StrokeAlign::Outside;
    case StrokeAlign::Center:
    default:
      return tgfx::StrokeAlign::Center;
  }
}

bool ResolveStrokeAlignmentPlan(const Stroke* stroke, tgfx::StrokeAlignmentPlan* outPlan) {
  if (stroke == nullptr || outPlan == nullptr) {
    return false;
  }
  return tgfx::PlanStrokeAlignment(stroke->width, ToTGFXStrokeAlign(stroke->align), outPlan);
}

bool IsEvenOddFillType(tgfx::PathFillType fillType) {
  return fillType == tgfx::PathFillType::EvenOdd || fillType == tgfx::PathFillType::InverseEvenOdd;
}

enum class AlignedBandStatus : uint8_t {
  Built,
  Empty,
  InvalidDash,
  DashMaterializeFailed,
  AlignmentFailed,
};

AlignedBandStatus BuildAlignedStrokeBand(const tgfx::Path& geometry, const Stroke* stroke,
                                         tgfx::Path* band) {
  if (band == nullptr || stroke == nullptr || geometry.isEmpty()) {
    return AlignedBandStatus::Empty;
  }
  const auto dash = BuildStrokeDashPattern(stroke);
  if (dash.result == DashPatternResult::Invalid) {
    return AlignedBandStatus::InvalidDash;
  }
  std::shared_ptr<tgfx::PathEffect> dashEffect = nullptr;
  if (dash.result == DashPatternResult::Pattern) {
    dashEffect = MakeDashEffect(stroke, dash.pattern);
    if (dashEffect == nullptr) {
      return AlignedBandStatus::DashMaterializeFailed;
    }
  }
  const auto status = tgfx::BuildStrokeCoveragePath(
      MakeTGFXStroke(stroke), geometry, dashEffect.get(), ToTGFXStrokeAlign(stroke->align), band);
  if (status == tgfx::StrokeCoverageResult::Built) {
    return AlignedBandStatus::Built;
  }
  if (status == tgfx::StrokeCoverageResult::Empty) {
    return AlignedBandStatus::Empty;
  }
  return dashEffect != nullptr ? AlignedBandStatus::DashMaterializeFailed
                               : AlignedBandStatus::AlignmentFailed;
}

bool ScopeHasAnimatedRepeaterCopies(const std::vector<Element*>& elements,
                                    const SVGAnimationWriter* writer) {
  if (writer == nullptr) {
    return false;
  }
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::Repeater &&
        writer->HasRepeaterCopiesAnimates(static_cast<const Repeater*>(element))) {
      return true;
    }
    if (element->nodeType() == NodeType::Group || element->nodeType() == NodeType::TextBox) {
      const auto& children = static_cast<const Group*>(element)->elements;
      if (ScopeHasAnimatedRepeaterCopies(children, writer)) {
        return true;
      }
    }
  }
  return false;
}

bool ScopeHasAnimatedPainter(const std::vector<Element*>& elements,
                             const SVGAnimationWriter* writer) {
  if (writer == nullptr) {
    return false;
  }
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::Fill) {
      if (writer->HasPainterAnimates(static_cast<const Fill*>(element), nullptr)) {
        return true;
      }
    } else if (element->nodeType() == NodeType::Stroke) {
      if (writer->HasPainterAnimates(nullptr, static_cast<const Stroke*>(element))) {
        return true;
      }
    } else if (element->nodeType() == NodeType::Group || element->nodeType() == NodeType::TextBox) {
      const auto& children = static_cast<const Group*>(element)->elements;
      if (ScopeHasAnimatedPainter(children, writer)) {
        return true;
      }
    }
  }
  return false;
}

float RoundnessForSVG(float roundness, float x, float y, float w, float h) {
  (void)x;
  (void)y;
  if (!std::isfinite(roundness) || roundness <= 0.0f) {
    return 0.0f;
  }
  return std::min(roundness, std::min(w, h) * 0.5f);
}

tgfx::Path BuildRectangleOutlinePath(float x, float y, float w, float h, float roundness,
                                     bool reversed) {
  float radius = RoundnessForSVG(roundness, x, y, w, h);
  std::array<float, 4> cornerRoundness = {radius, radius, radius, radius};
  tgfx::Path path = {};
  if (!tgfx::MakeRectangleOutline(tgfx::Point::Make(x + w * 0.5f, y + h * 0.5f),
                                  tgfx::Size::Make(w, h), cornerRoundness, reversed, &path)) {
    return {};
  }
  return path;
}

bool SerializeOutlinePath(const tgfx::Path& path, std::string* data) {
  if (data == nullptr || path.isEmpty()) {
    return false;
  }
  std::string result = {};
  if (!TGFXPathToSVGString(path, &result, 200000, 0.01f) || result.empty()) {
    return false;
  }
  *data = std::move(result);
  return true;
}

bool HasStaticDashPathHost(const Stroke* stroke, const StrokeDashPattern& dash,
                           const SVGAnimationWriter* animator, bool shapeGeometryAnimated) {
  if (stroke == nullptr || shapeGeometryAnimated || stroke->width <= 0.0f) {
    return false;
  }
  if (dash.result != DashPatternResult::Pattern || dash.pattern.mode != DashMode::Fixed) {
    return false;
  }
  return animator == nullptr || !animator->HasPainterAnimates(nullptr, stroke);
}

struct RuntimeGlyphItems {
  std::shared_ptr<PAGXDocument> document = {};
  std::vector<GlyphDrawItem> items = {};
};

// Runtime-shaped text indexes selectors by layout run glyphs; authored runs keep their own domain.
bool ResolveTextGlyphCount(const Text* text, size_t* count) {
  if (text == nullptr || count == nullptr) {
    return false;
  }
  if (!text->glyphRuns.empty()) {
    size_t total = 0;
    for (const auto* run : text->glyphRuns) {
      if (run == nullptr) {
        continue;
      }
      if (run->glyphs.size() > std::numeric_limits<size_t>::max() - total) {
        return false;
      }
      total += run->glyphs.size();
    }
    *count = total;
    return true;
  }
  const auto* layoutRuns = LayerBuilder::GetLayoutGlyphRuns(text);
  if (layoutRuns == nullptr) {
    *count = 0;
    return true;
  }
  size_t total = 0;
  for (const auto& run : *layoutRuns) {
    if (run.glyphs.size() > std::numeric_limits<size_t>::max() - total) {
      return false;
    }
    total += run.glyphs.size();
  }
  *count = total;
  return true;
}

struct TextModifierScopeEntry {
  const TextModifier* modifier = nullptr;
  size_t totalGlyphs = 0;
};

struct TextModifierScopeMatch {
  size_t baseIndex = 0;
  std::vector<TextModifierScopeEntry> modifiers = {};
};

// Mirrors the modifier scope order: only preceding sibling texts and following modifiers in one
// vector scope share the selector glyph domain.
bool MatchTextModifierScope(const std::vector<Element*>& elements, const Text* targetText,
                            TextModifierScopeMatch* match) {
  if (targetText == nullptr || match == nullptr) {
    return false;
  }
  size_t targetIndex = elements.size();
  for (size_t index = 0; index < elements.size(); ++index) {
    if (elements[index] == targetText) {
      targetIndex = index;
      break;
    }
  }
  if (targetIndex == elements.size()) {
    for (const auto* element : elements) {
      if (element == nullptr ||
          (element->nodeType() != NodeType::Group && element->nodeType() != NodeType::TextBox)) {
        continue;
      }
      if (MatchTextModifierScope(static_cast<const Group*>(element)->elements, targetText, match)) {
        return true;
      }
    }
    return false;
  }
  size_t totalGlyphs = 0;
  for (size_t index = 0; index < targetIndex; ++index) {
    const auto* element = elements[index];
    if (element == nullptr || element->nodeType() != NodeType::Text) {
      continue;
    }
    size_t count = 0;
    if (!ResolveTextGlyphCount(static_cast<const Text*>(element), &count) ||
        count > std::numeric_limits<size_t>::max() - totalGlyphs) {
      return false;
    }
    totalGlyphs += count;
  }
  match->baseIndex = totalGlyphs;
  size_t targetCount = 0;
  if (!ResolveTextGlyphCount(targetText, &targetCount) ||
      targetCount > std::numeric_limits<size_t>::max() - totalGlyphs) {
    return false;
  }
  totalGlyphs += targetCount;
  for (size_t index = targetIndex + 1; index < elements.size(); ++index) {
    const auto* element = elements[index];
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::Text) {
      size_t count = 0;
      if (!ResolveTextGlyphCount(static_cast<const Text*>(element), &count) ||
          count > std::numeric_limits<size_t>::max() - totalGlyphs) {
        return false;
      }
      totalGlyphs += count;
    } else if (element->nodeType() == NodeType::TextModifier) {
      match->modifiers.push_back({static_cast<const TextModifier*>(element), totalGlyphs});
    }
  }
  return true;
}

bool BuildLayoutGlyphDrawItems(const std::vector<TextLayoutGlyphRun>& runs, float originX,
                               float originY, const std::vector<GlyphTransformOverride>& transforms,
                               RuntimeGlyphItems* out) {
  if (out == nullptr) {
    return false;
  }
  out->document = {};
  out->items.clear();
  size_t totalGlyphs = 0;
  for (const auto& run : runs) {
    if (run.glyphs.size() > std::numeric_limits<size_t>::max() - totalGlyphs) {
      return false;
    }
    totalGlyphs += run.glyphs.size();
  }
  out->items.reserve(totalGlyphs);
  size_t glyphIndex = 0;
  for (const auto& run : runs) {
    const bool hasXforms = !run.xforms.empty();
    for (size_t index = 0; index < run.glyphs.size(); ++index, ++glyphIndex) {
      auto glyphID = run.glyphs[index];
      if (glyphID == 0) {
        continue;
      }
      tgfx::Path path = {};
      if (!run.font.getPath(glyphID, &path) || path.isEmpty()) {
        continue;
      }
      Matrix placement = {};
      if (hasXforms && index < run.xforms.size()) {
        const auto& xf = run.xforms[index];
        placement.a = xf.scos;
        placement.b = xf.ssin;
        placement.c = -xf.ssin;
        placement.d = xf.scos;
        placement.tx = xf.tx;
        placement.ty = xf.ty;
      } else if (index < run.positions.size()) {
        placement = Matrix::Translate(run.positions[index].x, run.positions[index].y);
      } else {
        continue;
      }
      placement = Matrix::Translate(originX, originY) * placement;
      if (glyphIndex < transforms.size() && transforms[glyphIndex].valid) {
        placement = transforms[glyphIndex].transform;
      }
      path.transform(ToTGFX(placement));
      std::string data = {};
      if (!TGFXPathToSVGString(path, &data, 200000, 0.01f) || data.empty()) {
        continue;
      }
      PathData pathData = PathDataFromSVGString(data);
      if (pathData.isEmpty()) {
        continue;
      }
      if (out->document == nullptr) {
        out->document = PAGXDocument::Make(0, 0);
      }
      auto* storedPath = out->document->makeNode<PathData>();
      *storedPath = pathData;
      GlyphDrawItem item = {};
      item.pathData = storedPath;
      item.transform = Matrix::Identity();
      item.glyphIndex = glyphIndex;
      out->items.push_back(std::move(item));
    }
  }
  return !out->items.empty();
}

void CollectTextModifierNodes(const std::vector<Element*>& elements,
                              std::vector<const TextModifier*>* modifiers) {
  if (modifiers == nullptr) {
    return;
  }
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::TextModifier) {
      modifiers->push_back(static_cast<const TextModifier*>(element));
    } else if (element->nodeType() == NodeType::Group || element->nodeType() == NodeType::TextBox) {
      CollectTextModifierNodes(static_cast<const Group*>(element)->elements, modifiers);
    }
  }
}

double EvaluateTextBinding(const SVGAnimationWriter* animator, const Node* node,
                           const char* channelName, double timeSeconds, double fallback,
                           bool* animated) {
  if (animator == nullptr || node == nullptr) {
    return fallback;
  }
  const auto* binding = animator->FindBinding(node, channelName);
  if (binding == nullptr || binding->channel == nullptr || binding->animation == nullptr ||
      !binding->playing) {
    return fallback;
  }
  if (animated != nullptr) {
    *animated = true;
  }
  double fps = binding->animation->frameRate > 0.0f ? binding->animation->frameRate : 60.0;
  double period = static_cast<double>(binding->animation->duration) / fps;
  double localSeconds = timeSeconds;
  if (binding->animation->loop == LoopMode::Loop && period > 0.0) {
    localSeconds = std::fmod(timeSeconds, period);
    if (localSeconds < 0) {
      localSeconds += period;
    }
  }
  double frame = localSeconds * fps;
  auto value = SVGTrackCompiler::Evaluate(binding->channel, frame);
  if (auto* number = std::get_if<float>(&value)) {
    return static_cast<double>(*number);
  }
  return fallback;
}

void CollectTextAnimationBindings(const SVGAnimationWriter* animator, const Node* node,
                                  const char* const* names, size_t nameCount,
                                  std::vector<const SVGAnimationBinding*>* bindings) {
  if (animator == nullptr || node == nullptr || bindings == nullptr) {
    return;
  }
  for (size_t i = 0; i < nameCount; ++i) {
    const auto* binding = animator->FindBinding(node, names[i]);
    if (binding != nullptr && binding->channel != nullptr && binding->animation != nullptr &&
        binding->playing) {
      bindings->push_back(binding);
    }
  }
}

bool TextModifierAnimationChangesLength(const SVGAnimationWriter* animator,
                                        const std::vector<const TextModifier*>& modifiers) {
  if (animator == nullptr) {
    return false;
  }
  static const char* lengthChannels[] = {"scale.x", "scale.y", "skew", "skewAxis"};
  static const char* selectorChannels[] = {"start", "end", "offset", "easeIn", "easeOut", "weight"};
  for (const auto* modifier : modifiers) {
    if (modifier == nullptr) {
      continue;
    }
    std::vector<const SVGAnimationBinding*> bindings = {};
    CollectTextAnimationBindings(animator, modifier, lengthChannels,
                                 sizeof(lengthChannels) / sizeof(lengthChannels[0]), &bindings);
    if (!bindings.empty()) {
      return true;
    }
    const bool staticLengthChange =
        modifier->scale.x != 1.0f || modifier->scale.y != 1.0f || modifier->skew != 0.0f;
    if (!staticLengthChange) {
      continue;
    }
    for (const auto* selector : modifier->selectors) {
      if (selector == nullptr) {
        continue;
      }
      bindings.clear();
      CollectTextAnimationBindings(animator, selector, selectorChannels,
                                   sizeof(selectorChannels) / sizeof(selectorChannels[0]),
                                   &bindings);
      if (!bindings.empty()) {
        return true;
      }
    }
  }
  return false;
}

float EvaluateTextSelectorFactor(const SVGAnimationWriter* animator,
                                 const std::vector<TextSelector*>& selectors, size_t index,
                                 size_t count, double timeSeconds, bool* animated) {
  if (selectors.empty()) {
    return 1.0f;
  }
  static const char* selectorNames[] = {"start", "end", "offset", "easeIn", "easeOut", "weight"};
  std::vector<std::shared_ptr<tgfx::TextSelector>> converted = {};
  converted.reserve(selectors.size());
  for (const auto* selector : selectors) {
    if (selector == nullptr || selector->nodeType() != NodeType::RangeSelector) {
      continue;
    }
    const auto* range = static_cast<const RangeSelector*>(selector);
    auto result = std::make_shared<tgfx::RangeSelector>();
    result->setStart(static_cast<float>(EvaluateTextBinding(animator, range, selectorNames[0],
                                                            timeSeconds, range->start, animated)));
    result->setEnd(static_cast<float>(
        EvaluateTextBinding(animator, range, selectorNames[1], timeSeconds, range->end, animated)));
    result->setOffset(static_cast<float>(EvaluateTextBinding(
        animator, range, selectorNames[2], timeSeconds, range->offset, animated)));
    result->setEaseIn(static_cast<float>(EvaluateTextBinding(
        animator, range, selectorNames[3], timeSeconds, range->easeIn, animated)));
    result->setEaseOut(static_cast<float>(EvaluateTextBinding(
        animator, range, selectorNames[4], timeSeconds, range->easeOut, animated)));
    result->setWeight(static_cast<float>(EvaluateTextBinding(
        animator, range, selectorNames[5], timeSeconds, range->weight, animated)));
    result->setUnit(ToTGFX(range->unit));
    result->setShape(ToTGFX(range->shape));
    result->setMode(ToTGFX(range->mode));
    result->setRandomOrder(range->randomOrder);
    result->setRandomSeed(static_cast<uint16_t>(range->randomSeed));
    converted.push_back(std::move(result));
  }
  return tgfx::TextSelector::CalculateCombinedFactor(converted, index, count);
}

struct TextGlyphAnimationValue {
  Matrix matrix = {};
  float opacity = 1.0f;
};

bool TextModifierBakesStaticGeometry(const TextModifier* modifier) {
  if (modifier == nullptr || modifier->skewAxis != 0.0f) {
    return false;
  }
  return modifier->position.x != 0.0f || modifier->position.y != 0.0f ||
         modifier->rotation != 0.0f || modifier->scale.x != 1.0f || modifier->scale.y != 1.0f ||
         modifier->skew != 0.0f || modifier->anchor.x != 0.0f || modifier->anchor.y != 0.0f;
}

tgfx::Matrix BuildTextModifierMatrix(const Point& glyphAnchor, float factor, float anchorX,
                                     float anchorY, float positionX, float positionY,
                                     float rotation, float scaleX, float scaleY) {
  float pivotX = glyphAnchor.x + anchorX * factor;
  float pivotY = glyphAnchor.y + anchorY * factor;
  tgfx::Matrix transform = tgfx::Matrix::I();
  transform.postTranslate(-pivotX, -pivotY);
  transform.postScale((scaleX - 1.0f) * factor + 1.0f, (scaleY - 1.0f) * factor + 1.0f);
  transform.postRotate(rotation * factor);
  transform.postTranslate(pivotX, pivotY);
  transform.postTranslate(positionX * factor, positionY * factor);
  return transform;
}

bool InvertTGFXMatrix(const tgfx::Matrix& matrix, tgfx::Matrix* inverse) {
  if (inverse == nullptr) {
    return false;
  }
  return matrix.invert(inverse) && inverse->isFinite();
}

struct TextGlyphAnimationSampler {
  const SVGAnimationWriter* animator = nullptr;
  const std::vector<const TextModifier*>* modifiers = nullptr;
  const Fill* fill = nullptr;
  const Stroke* stroke = nullptr;
  size_t glyphIndex = 0;
  size_t glyphCount = 0;
  Point glyphAnchor = {};
  Matrix baseTransform = {};
  double periodSeconds = 1.0;

  TextGlyphAnimationValue Evaluate(double timeSeconds) const {
    tgfx::Matrix modifierMatrix = tgfx::Matrix::I();
    double opacity = 1.0;
    if (modifiers != nullptr) {
      for (const auto* modifier : *modifiers) {
        if (modifier == nullptr) {
          continue;
        }
        float factor = EvaluateTextSelectorFactor(animator, modifier->selectors, glyphIndex,
                                                  glyphCount, timeSeconds, nullptr);
        bool staticGeometry = TextModifierBakesStaticGeometry(modifier);
        float staticFactor = 0.0f;
        if (staticGeometry) {
          TextSelectorEvaluator staticEvaluator(modifier->selectors, glyphCount);
          staticFactor = staticEvaluator.weight(glyphIndex);
        }
        tgfx::Matrix staticTransform = tgfx::Matrix::I();
        tgfx::Matrix staticInverse = tgfx::Matrix::I();
        bool hasStaticInverse = false;
        if (staticGeometry && staticFactor != 0.0f) {
          staticTransform = BuildTextModifierMatrix(glyphAnchor, staticFactor, modifier->anchor.x,
                                                    modifier->anchor.y, modifier->position.x,
                                                    modifier->position.y, modifier->rotation,
                                                    modifier->scale.x, modifier->scale.y);
          hasStaticInverse = InvertTGFXMatrix(staticTransform, &staticInverse);
        }
        if (factor == 0.0f) {
          if (hasStaticInverse) {
            modifierMatrix.preConcat(staticInverse);
          }
          continue;
        }
        float absFactor = std::fabs(factor);
        auto alphaValue = static_cast<float>(EvaluateTextBinding(
            animator, modifier, "alpha", timeSeconds, modifier->alpha, nullptr));
        opacity *= std::max(0.0, static_cast<double>((alphaValue - 1.0f) * absFactor + 1.0f));
        auto anchorX = static_cast<float>(EvaluateTextBinding(
            animator, modifier, "anchor.x", timeSeconds, modifier->anchor.x, nullptr));
        auto anchorY = static_cast<float>(EvaluateTextBinding(
            animator, modifier, "anchor.y", timeSeconds, modifier->anchor.y, nullptr));
        auto positionX = static_cast<float>(EvaluateTextBinding(
            animator, modifier, "position.x", timeSeconds, modifier->position.x, nullptr));
        auto positionY = static_cast<float>(EvaluateTextBinding(
            animator, modifier, "position.y", timeSeconds, modifier->position.y, nullptr));
        auto rotation = static_cast<float>(EvaluateTextBinding(
            animator, modifier, "rotation", timeSeconds, modifier->rotation, nullptr));
        auto scaleX = static_cast<float>(EvaluateTextBinding(
            animator, modifier, "scale.x", timeSeconds, modifier->scale.x, nullptr));
        auto scaleY = static_cast<float>(EvaluateTextBinding(
            animator, modifier, "scale.y", timeSeconds, modifier->scale.y, nullptr));
        tgfx::Matrix transform = BuildTextModifierMatrix(
            glyphAnchor, factor, anchorX, anchorY, positionX, positionY, rotation, scaleX, scaleY);
        if (hasStaticInverse) {
          transform = transform * staticInverse;
        }
        modifierMatrix.preConcat(transform);
      }
    }
    double painterAlpha = 1.0;
    if (fill != nullptr) {
      painterAlpha *=
          EvaluateTextBinding(animator, fill, "alpha", timeSeconds, fill->alpha, nullptr);
    }
    if (stroke != nullptr) {
      painterAlpha *=
          EvaluateTextBinding(animator, stroke, "alpha", timeSeconds, stroke->alpha, nullptr);
    }
    tgfx::Matrix base = ToTGFX(baseTransform);
    tgfx::Matrix total = modifierMatrix * base;
    TextGlyphAnimationValue result = {};
    result.matrix = FromTGFX(total);
    result.opacity = static_cast<float>(std::clamp(opacity * painterAlpha, 0.0, 1.0));
    return result;
  }
};

std::string FormatTextTrackNumber(double value) {
  if (!std::isfinite(value)) {
    return "0";
  }
  char buffer[48] = {};
  snprintf(buffer, sizeof(buffer), "%.6g", value);
  return buffer;
}

std::string FormatTextTrackMatrix(const Matrix& matrix) {
  return "matrix(" + FormatTextTrackNumber(matrix.a) + " " + FormatTextTrackNumber(matrix.b) + " " +
         FormatTextTrackNumber(matrix.c) + " " + FormatTextTrackNumber(matrix.d) + " " +
         FormatTextTrackNumber(matrix.tx) + " " + FormatTextTrackNumber(matrix.ty) + ")";
}

std::string FormatTextTrackDuration(double seconds) {
  return FormatTextTrackNumber(seconds) + "s";
}

bool TextGlyphValuesEqual(const TextGlyphAnimationValue& a, const TextGlyphAnimationValue& b,
                          double matrixTolerance, double alphaTolerance) {
  if (std::fabs(a.opacity - b.opacity) > alphaTolerance) {
    return false;
  }
  const double valuesA[] = {a.matrix.a, a.matrix.b,  a.matrix.c,
                            a.matrix.d, a.matrix.tx, a.matrix.ty};
  const double valuesB[] = {b.matrix.a, b.matrix.b,  b.matrix.c,
                            b.matrix.d, b.matrix.tx, b.matrix.ty};
  for (size_t i = 0; i < 6; ++i) {
    if (std::fabs(valuesA[i] - valuesB[i]) > matrixTolerance) {
      return false;
    }
  }
  return true;
}

bool RefineTextGlyphInterval(const TextGlyphAnimationSampler& sampler, double startTime,
                             double endTime, const TextGlyphAnimationValue& startValue,
                             const TextGlyphAnimationValue& endValue, int depth,
                             std::vector<double>* times,
                             std::vector<TextGlyphAnimationValue>* values) {
  if (times == nullptr || values == nullptr) {
    return false;
  }
  double midTime = (startTime + endTime) * 0.5;
  auto midValue = sampler.Evaluate(midTime);
  TextGlyphAnimationValue average = {};
  average.matrix.a = (startValue.matrix.a + endValue.matrix.a) * 0.5f;
  average.matrix.b = (startValue.matrix.b + endValue.matrix.b) * 0.5f;
  average.matrix.c = (startValue.matrix.c + endValue.matrix.c) * 0.5f;
  average.matrix.d = (startValue.matrix.d + endValue.matrix.d) * 0.5f;
  average.matrix.tx = (startValue.matrix.tx + endValue.matrix.tx) * 0.5f;
  average.matrix.ty = (startValue.matrix.ty + endValue.matrix.ty) * 0.5f;
  average.opacity = (startValue.opacity + endValue.opacity) * 0.5f;
  bool flat = std::fabs(midValue.opacity - average.opacity) <= 0.01f &&
              std::fabs(midValue.matrix.a - average.matrix.a) <= 0.005f &&
              std::fabs(midValue.matrix.b - average.matrix.b) <= 0.005f &&
              std::fabs(midValue.matrix.c - average.matrix.c) <= 0.005f &&
              std::fabs(midValue.matrix.d - average.matrix.d) <= 0.005f &&
              std::fabs(midValue.matrix.tx - average.matrix.tx) <= 0.005f &&
              std::fabs(midValue.matrix.ty - average.matrix.ty) <= 0.005f;
  if (flat || depth >= 4) {
    return true;
  }
  if (!RefineTextGlyphInterval(sampler, startTime, midTime, startValue, midValue, depth + 1, times,
                               values)) {
    return false;
  }
  times->push_back(midTime);
  values->push_back(midValue);
  return RefineTextGlyphInterval(sampler, midTime, endTime, midValue, endValue, depth + 1, times,
                                 values);
}

// Matches SVGTrackClock::resolve's int64 microsecond range; 2^63 itself is outside int64.
bool MicrosecondsToInt64Checked(double microseconds, int64_t* out) {
  if (out == nullptr || !std::isfinite(microseconds) || microseconds < -0x1p63 ||
      microseconds >= 0x1p63) {
    return false;
  }
  *out = static_cast<int64_t>(std::llround(microseconds));
  return true;
}

int64_t GcdInt64(int64_t a, int64_t b) {
  while (b != 0) {
    int64_t temp = a % b;
    a = b;
    b = temp;
  }
  return a < 0 ? -a : a;
}

bool IsTextGlyphSelectorChannel(const std::string& name) {
  return name == "start" || name == "end" || name == "offset" || name == "easeIn" ||
         name == "easeOut" || name == "weight";
}

bool IsTextGlyphNonlinearTransformChannel(const std::string& name) {
  return name == "rotation" || name == "scale.x" || name == "scale.y" || name == "skew" ||
         name == "skewAxis";
}

bool CollectTextGlyphSampleEvents(const SVGAnimationWriter* animator,
                                  const std::vector<const SVGAnimationBinding*>& bindings,
                                  int64_t basePeriodUs, std::vector<double>* events) {
  if (animator == nullptr || events == nullptr || basePeriodUs <= 0) {
    return false;
  }
  events->clear();
  SVGTrackBudget local = animator->TrackBudget();
  local.shared = nullptr;
  local.failed = false;
  local.failureReason.clear();
  local.totalSamples = 0;
  const size_t eventLimit = local.maxSamplesPerTrack;
  if (eventLimit == 0) {
    return false;
  }
  constexpr double Tolerance = 1e-9;
  const double basePeriodSeconds = static_cast<double>(basePeriodUs) / 1000000.0;
  for (const auto* binding : bindings) {
    if (binding == nullptr || binding->channel == nullptr || binding->animation == nullptr ||
        binding->channel->valueType() != ChannelValueType::Float) {
      return false;
    }
    const Animation* animation = binding->animation;
    const double fps =
        animation->frameRate > 0.0f ? static_cast<double>(animation->frameRate) : 60.0;
    if (!std::isfinite(fps) || fps <= 0.0) {
      return false;
    }
    const double periodSeconds = static_cast<double>(animation->duration) / fps;
    if (!std::isfinite(periodSeconds) || periodSeconds <= 0.0) {
      return false;
    }
    const double periodMicroseconds = periodSeconds * 1000000.0;
    int64_t periodUs = 0;
    if (!MicrosecondsToInt64Checked(periodMicroseconds, &periodUs) || periodUs <= 0 ||
        std::fabs(static_cast<double>(periodUs) - periodMicroseconds) > 1e-3) {
      return false;
    }
    SVGTrackClock clock = SVGTrackCompiler::Clock(*binding);
    // The glyph sampler starts every binding at time zero and wraps only Loop clocks; embedded
    // offsets and per-binding PingPong mirrors are outside its single forward pass.
    clock.hasResolvedOffset = true;
    clock.resolvedOffsetUs = 0;
    clock.evaluationOffset = 0;
    clock.playing = true;
    clock.repeatStartUs = 0;
    if (clock.loop == LoopMode::PingPong) {
      clock.loop = LoopMode::Once;
    }
    int64_t durationUs = 0;
    int64_t offsetUs = 0;
    if (!clock.resolve(&durationUs, &offsetUs) || offsetUs != 0 || durationUs != periodUs) {
      return false;
    }
    const auto* typed = static_cast<const TypedChannel<float>*>(binding->channel);
    for (const auto& key : typed->keyframes) {
      if (key.time < 0 || key.time > animation->duration) {
        return false;
      }
    }
    std::vector<double> keyFrames = {};
    if (!SVGTrackCompiler::CollectFrames(binding->channel, static_cast<double>(animation->duration),
                                         &keyFrames) ||
        keyFrames.empty()) {
      return false;
    }
    for (double frame : keyFrames) {
      if (!std::isfinite(frame) || frame < 0 || frame > static_cast<double>(animation->duration)) {
        return false;
      }
      if (clock.loop == LoopMode::Loop) {
        double second = std::fmod(frame / fps, periodSeconds);
        if (second < 0) {
          second += periodSeconds;
        }
        if (second >= periodSeconds - Tolerance) {
          second = 0;
        }
        while (second <= basePeriodSeconds + Tolerance) {
          if (events->size() >= eventLimit) {
            return false;
          }
          events->push_back(second);
          double next = second + periodSeconds;
          if (!(next > second)) {
            return false;
          }
          second = next;
        }
      } else {
        const double second = frame / fps;
        if (second <= basePeriodSeconds + Tolerance) {
          if (events->size() >= eventLimit) {
            return false;
          }
          events->push_back(second);
        }
      }
    }
    std::vector<double> ticks = {};
    if (!SVGTrackCompiler::CollectClockFrames(binding->channel, clock, basePeriodUs, &local,
                                              &ticks)) {
      return false;
    }
    for (double tick : ticks) {
      if (!std::isfinite(tick) || tick < 0 || tick > static_cast<double>(basePeriodUs)) {
        return false;
      }
      if (events->size() >= eventLimit) {
        return false;
      }
      events->push_back(tick / 1000000.0);
    }
  }
  return true;
}

size_t CountTextGlyphAddedSamples(const std::vector<double>& times, double basePeriod,
                                  const std::vector<double>& events) {
  if (times.size() <= 2 || !std::isfinite(basePeriod) || basePeriod <= 0.0) {
    return 0;
  }
  constexpr double Tolerance = 1e-9;
  std::vector<double> sortedEvents = events;
  std::sort(sortedEvents.begin(), sortedEvents.end());
  size_t added = 0;
  for (size_t index = 1; index + 1 < times.size(); ++index) {
    const double time = times[index];
    if (!std::isfinite(time) || time <= Tolerance || time >= basePeriod - Tolerance) {
      continue;
    }
    const auto event = std::lower_bound(sortedEvents.begin(), sortedEvents.end(), time);
    const bool isSourceEvent =
        (event != sortedEvents.end() && std::fabs(*event - time) <= Tolerance) ||
        (event != sortedEvents.begin() && std::fabs(*(event - 1) - time) <= Tolerance);
    if (!isSourceEvent) {
      ++added;
    }
  }
  return added;
}

std::string BuildTextGlyphSampledReason(bool transformOutput, bool nonlinearGlyphTransform,
                                        bool dynamicSelector, bool multiProperty) {
  std::string causes = {};
  if (transformOutput && nonlinearGlyphTransform) {
    causes = "nonlinear glyph transform";
  }
  if (dynamicSelector) {
    if (!causes.empty()) {
      causes += " and ";
    }
    causes += "dynamic selector";
  }
  if (multiProperty) {
    if (!causes.empty()) {
      causes += " and ";
    }
    causes += "multiple animated glyph properties";
  }
  if (causes.empty()) {
    causes = "derived glyph property";
  }
  return std::string("glyph ") + (transformOutput ? "transform" : "opacity") +
         " is adaptively sampled from " + causes;
}

std::string ReportName(const Node* node) {
  if (node == nullptr || node->id.empty()) {
    return "(unnamed)";
  }
  return node->id;
}

bool AnimatedNode(const SVGAnimationWriter* writer, const Node* node);

bool AnimatedLayer(const SVGAnimationWriter* writer, const Layer* layer) {
  if (layer == nullptr) {
    return false;
  }
  if (AnimatedNode(writer, layer->mask)) {
    return true;
  }
  for (const auto* element : layer->contents) {
    if (AnimatedNode(writer, element)) {
      return true;
    }
  }
  for (const auto* child : layer->children) {
    if (AnimatedNode(writer, child)) {
      return true;
    }
  }
  if (layer->composition != nullptr) {
    for (const auto* compositionLayer : layer->composition->layers) {
      if (AnimatedNode(writer, compositionLayer)) {
        return true;
      }
    }
  }
  return false;
}

bool AnimatedNode(const SVGAnimationWriter* writer, const Node* node) {
  if (writer == nullptr || node == nullptr) {
    return false;
  }
  if (writer->BindingsFor(node) != nullptr) {
    return true;
  }
  switch (node->nodeType()) {
    case NodeType::Layer:
      return AnimatedLayer(writer, static_cast<const Layer*>(node));
    case NodeType::Group:
    case NodeType::TextBox: {
      for (const auto* element : static_cast<const Group*>(node)->elements) {
        if (AnimatedNode(writer, element)) {
          return true;
        }
      }
      return false;
    }
    case NodeType::Fill:
      return AnimatedNode(writer, static_cast<const Fill*>(node)->color);
    case NodeType::Stroke:
      return AnimatedNode(writer, static_cast<const Stroke*>(node)->color);
    case NodeType::LinearGradient:
    case NodeType::RadialGradient:
    case NodeType::ConicGradient:
    case NodeType::DiamondGradient: {
      for (const auto* stop : static_cast<const Gradient*>(node)->colorStops) {
        if (AnimatedNode(writer, stop)) {
          return true;
        }
      }
      return false;
    }
    case NodeType::Text: {
      for (const auto* run : static_cast<const Text*>(node)->glyphRuns) {
        if (AnimatedNode(writer, run)) {
          return true;
        }
      }
      return false;
    }
    case NodeType::TextModifier: {
      for (const auto* selector : static_cast<const TextModifier*>(node)->selectors) {
        if (AnimatedNode(writer, selector)) {
          return true;
        }
      }
      return false;
    }
    case NodeType::TextPath:
      return AnimatedNode(writer, static_cast<const TextPath*>(node)->path);
    default:
      return false;
  }
}

Rect MapRectByMatrix(const Rect& rect, const Matrix& matrix) {
  const float xs[4] = {rect.x, rect.x + rect.width, rect.x + rect.width, rect.x};
  const float ys[4] = {rect.y, rect.y, rect.y + rect.height, rect.y + rect.height};
  float minX = std::numeric_limits<float>::infinity();
  float minY = std::numeric_limits<float>::infinity();
  float maxX = -std::numeric_limits<float>::infinity();
  float maxY = -std::numeric_limits<float>::infinity();
  for (size_t index = 0; index < 4; ++index) {
    const float x = matrix.a * xs[index] + matrix.c * ys[index] + matrix.tx;
    const float y = matrix.b * xs[index] + matrix.d * ys[index] + matrix.ty;
    minX = std::min(minX, x);
    minY = std::min(minY, y);
    maxX = std::max(maxX, x);
    maxY = std::max(maxY, y);
  }
  return Rect::MakeLTRB(minX, minY, maxX, maxY);
}

}  // namespace

SVGDocumentEmitter::SVGDocumentEmitter(XMLBuilder* defs, SVGDocumentEmitterHost* host,
                                       PAGXDocument* document, const SVGExportOptions& options,
                                       bool rejectUnsupported, bool bakeUnsupported,
                                       std::shared_ptr<SVGExportBudget> budget,
                                       size_t maxGeneratedElements, int indentSpaces)
    : _defs(defs), _host(host), _rejectUnsupported(rejectUnsupported),
      _bakeUnsupported(bakeUnsupported), _embedFontsAsWoff2(options.embedFontsAsWoff2),
      _outlineTextAsLayer(options.outlineTextAsLayer),
      _includeProvenance(options.includeProvenance), _textMode(options.textMode),
      _budget(std::move(budget)), _maxGeneratedElements(maxGeneratedElements),
      _indentSpaces(indentSpaces), _document(document) {
  if (document != nullptr) {
    _resolver = std::make_unique<ModifierResolver>(document, maxGeneratedElements);
  }
}

SVGDocumentEmitter::~SVGDocumentEmitter() = default;

void SVGDocumentEmitter::setBaseTransform(const Matrix& matrix) {
  _baseTransform = matrix;
}

void SVGDocumentEmitter::setFoldedLayerId(const std::string& layerId) {
  if (!layerId.empty() && layerId == _foldedLayerId) {
    return;
  }
  _foldedLayerId = layerId;
  _foldedIdPending = !layerId.empty();
}

void SVGDocumentEmitter::setClipPathContent(bool clipPathContent) {
  _clipPathContent = clipPathContent;
}

void SVGDocumentEmitter::setDefinitionBody(bool definitionBody) {
  _definitionBody = definitionBody;
}

void SVGDocumentEmitter::setInstancePath(const std::string& instancePath) {
  _instancePath = instancePath;
}

const std::string& SVGDocumentEmitter::instancePath() const {
  return _instancePath;
}

void SVGDocumentEmitter::setAnimationWriter(SVGAnimationWriter* writer) {
  _animator = writer;
}

void SVGDocumentEmitter::setLayerContents(const std::vector<Element*>* contents) {
  _layerContents = contents;
}

void SVGDocumentEmitter::setLayerPath(const std::string& layerPath) {
  _layerPath = layerPath;
}

void SVGDocumentEmitter::setEffectSourceInputs(const SVGDocumentEffectSourceInputs& inputs) {
  _effectSourceInputs = inputs;
}

bool SVGDocumentEmitter::failed() const {
  if (_rejected || budgetFailed()) {
    return true;
  }
  return _defs != nullptr && _defs->failed();
}

const std::string& SVGDocumentEmitter::failureReason() const {
  return _failureReason;
}

bool SVGDocumentEmitter::budgetFailed() const {
  return _budget != nullptr && _budget->failed();
}

void SVGDocumentEmitter::report(const std::string& message, const char* reasonCode,
                                SVGDiagnosticAction action, const Node* source) {
  if (_host != nullptr) {
    _host->addWarning(message, reasonCode, action, source);
  }
  if (action == SVGDiagnosticAction::Rejected) {
    _rejected = true;
    if (_failureReason.empty()) {
      _failureReason = message;
    }
  }
}

bool SVGDocumentEmitter::animationIsStrict() const {
  return _animator == nullptr || _animator->TrackBudget().strict;
}

bool SVGDocumentEmitter::reportAdaptiveDashAnimationConflict(const std::string& message,
                                                             const Node* source, bool drop) {
  if (animationIsStrict()) {
    report(message, "stroke-dash-materialize", SVGDiagnosticAction::Rejected, source);
    return true;
  }
  if (drop) {
    report(message + " BestEffort drops the dashed stroke and keeps the remaining content.",
           "stroke-dash-materialize", SVGDiagnosticAction::Dropped, source);
  } else {
    report(message + " BestEffort freezes the dashed stroke at the template pose.",
           "stroke-dash-materialize", SVGDiagnosticAction::Frozen, source);
  }
  return false;
}

bool SVGDocumentEmitter::reportAdaptiveDashMaterializeFailure(const std::string& message,
                                                              const Node* source) {
  if (_rejectUnsupported || _bakeUnsupported) {
    report(message, "stroke-dash-materialize", SVGDiagnosticAction::Rejected, source);
    return true;
  }
  report(message + " BestEffort drops the adaptive dashed stroke.", "stroke-dash-materialize",
         SVGDiagnosticAction::Dropped, source);
  return false;
}

bool SVGDocumentEmitter::CanEmitSingleElement(const std::vector<Element*>& contents) {
  const Element* geometry = nullptr;
  size_t painterCount = 0;
  for (const auto* element : contents) {
    if (element == nullptr) {
      continue;
    }
    switch (element->nodeType()) {
      case NodeType::Rectangle:
      case NodeType::Ellipse:
      case NodeType::Path:
      case NodeType::Polystar:
        if (geometry != nullptr) {
          return false;
        }
        geometry = element;
        break;
      case NodeType::Fill:
      case NodeType::Stroke:
        ++painterCount;
        break;
      case NodeType::TrimPath:
      case NodeType::RoundCorner:
      case NodeType::MergePath:
        break;
      default:
        return false;
    }
    if (painterCount > 1) {
      return false;
    }
  }
  return geometry != nullptr && painterCount == 1;
}

void SVGDocumentEmitter::writeLayerContents(XMLBuilder& out, const Layer* layer,
                                            const Matrix& transform, float alpha,
                                            LayerPlacement targetPlacement,
                                            bool acceptAnyPlacement) {
  if (layer == nullptr || layer->contents.empty() || failed()) {
    return;
  }
  if (ScopeHasAnimatedRepeaterCopies(layer->contents, _animator) &&
      ScopeHasAnimatedPainter(layer->contents, _animator)) {
    report("repeater copies animation cannot combine with an animated painter.", "repeater-copies",
           SVGDiagnosticAction::Rejected, layer);
    return;
  }
  auto* previousContents = _layerContents;
  _layerContents = &layer->contents;
  writeElements(out, layer->contents, transform, alpha, alpha, nullptr, targetPlacement,
                acceptAnyPlacement);
  _layerContents = previousContents;
}

void SVGDocumentEmitter::writeMaskLayerContents(XMLBuilder& out, const Layer* layer,
                                                const Matrix& transform) {
  if (layer == nullptr || layer->contents.empty() || failed()) {
    return;
  }
  _foldedIdPending = false;
  auto* previousContents = _layerContents;
  _layerContents = &layer->contents;
  writeElements(out, layer->contents, transform, 1.0f, 1.0f, nullptr, LayerPlacement::Background,
                true);
  _layerContents = previousContents;
}

void SVGDocumentEmitter::writeClipPathLayerContents(XMLBuilder& out, const Layer* layer,
                                                    const Matrix& transform) {
  if (layer == nullptr || layer->contents.empty() || failed()) {
    return;
  }
  _foldedIdPending = false;
  auto* previousContents = _layerContents;
  _layerContents = &layer->contents;
  writeElements(out, layer->contents, transform, 1.0f, 1.0f, nullptr, LayerPlacement::Background,
                true);
  _layerContents = previousContents;
}

std::string SVGDocumentEmitter::writeLayerEffectDefs(const Layer* layer, bool boundsInParentSpace) {
  if (layer == nullptr || _host == nullptr || _defs == nullptr ||
      (layer->filters.empty() && layer->styles.empty())) {
    return {};
  }
  SVGDocumentEffectContext context = {};
  context.scope = !_layerPath.empty() ? _layerPath : _instancePath;
  context.instancePath = _instancePath;
  context.filterId = _host->generateId("filter");
  context.sourceInputId = "SourceGraphic";
  context.policy = _rejectUnsupported
                       ? SVGStaticExportPolicy::VectorOnly
                       : (_bakeUnsupported ? SVGStaticExportPolicy::PreserveAppearance
                                           : SVGStaticExportPolicy::BestEffort);
  context.animation = _animator;
  context.inputs = _effectSourceInputs;
  if (context.inputs.contentId.empty()) {
    context.inputs.contentId = "SourceGraphic";
  }
  if (context.inputs.contourId.empty()) {
    context.inputs.contourId = "SourceAlpha";
  }
  Rect bounds = {};
  bool complete = false;
  bool hasBounds = ResolveSVGDocumentEffectBounds(*layer, &bounds, &complete);
  if (hasBounds && !boundsInParentSpace) {
    const Matrix layerMatrix = BuildLayerMatrix(layer);
    if (!layerMatrix.isIdentity()) {
      Matrix inverse = {};
      if (TryInvertAffineMatrix(layerMatrix, &inverse)) {
        bounds = MapRectByMatrix(bounds, inverse);
      } else {
        hasBounds = false;
        complete = false;
      }
    }
  }
  context.fullTimeBounds = bounds;
  context.scale = 1;
  context.maxDocumentScale = 1;
  context.compiledGeometryMaxResidual = 0;
  const bool contentAnimated = AnimatedNode(_animator, layer);
  context.contentAnimated = contentAnimated;
  context.inputs.fullTimeComplete = hasBounds && complete && !contentAnimated;
  context.inputs.channelResidual = 0;
  auto plan = BuildSVGDocumentLayerEffectPlan(*layer, context, _budget);
  const std::string layerName = ReportName(layer);
  const bool fallback = plan.capability == SVGDocumentEffectCapability::Baked ||
                        plan.capability == SVGDocumentEffectCapability::Unsupported;
  if (fallback) {
    const std::string reason = plan.reason.empty()
                                   ? std::string("Layer effects require a closed composite.")
                                   : plan.reason;
    const std::string message =
        "layer '" + layerName + "' effects are not provably native: " + reason;
    if (_rejectUnsupported) {
      report(message + " The static policy rejects the layer.", "effect-plan-unsupported",
             SVGDiagnosticAction::Rejected, layer);
      for (const auto& diagnostic : plan.diagnostics) {
        report(diagnostic.message, diagnostic.reasonCode.c_str(), diagnostic.action,
               diagnostic.source);
      }
      return {};
    }
    if (budgetFailed()) {
      for (const auto& diagnostic : plan.diagnostics) {
        report(diagnostic.message, diagnostic.reasonCode.c_str(), diagnostic.action,
               diagnostic.source);
      }
      return {};
    }
    const bool strictAnimation = _animator != nullptr && _animator->TrackBudget().strict;
    if (layer->styles.empty()) {
      report(message + " The legacy aggregated filter is kept as an explicit approximation.",
             "effect-plan-unsupported", SVGDiagnosticAction::Approximated, layer);
    }
    std::string filterId = _host->writeDocumentFilterAndStyleDefs(layer->filters, layer->styles,
                                                                  layer, context.filterId);
    for (const auto& diagnostic : plan.diagnostics) {
      auto action = diagnostic.action;
      if (action == SVGDiagnosticAction::Rejected) {
        const bool animationDiagnostic = diagnostic.reasonCode == "animation-rejected";
        if (!animationDiagnostic || (!strictAnimation && !filterId.empty())) {
          action = SVGDiagnosticAction::Approximated;
        }
      }
      report(diagnostic.message, diagnostic.reasonCode.c_str(), action, diagnostic.source);
    }
    return filterId;
  }
  if (!layer->styles.empty()) {
    report("layer '" + layerName +
               "' effects are not provably native: styles are emitted through the aggregated "
               "SVG filter approximation.",
           "effect-plan-unsupported", SVGDiagnosticAction::Approximated, layer);
  }
  for (const auto& diagnostic : plan.diagnostics) {
    report(diagnostic.message, diagnostic.reasonCode.c_str(), diagnostic.action, diagnostic.source);
  }
  if (failed() || budgetFailed()) {
    return {};
  }
  if (plan.noOp) {
    return {};
  }
  if (!EmitSVGDocumentEffectPlan(*_defs, plan, _animator, _budget)) {
    report("layer '" + layerName + "' effect definitions failed their emission contract.",
           "effect-plan-emit", SVGDiagnosticAction::Rejected, layer);
    return {};
  }
  if (_animator != nullptr && _animator->failed()) {
    report("layer '" + layerName + "' effect attribute animation failed.", "animation-rejected",
           SVGDiagnosticAction::Rejected, layer);
    return {};
  }
  if (failed()) {
    return {};
  }
  return plan.filterId;
}

namespace {

bool SharedVectorIsFinitePAGXMatrix(const Matrix& matrix) {
  return std::isfinite(matrix.a) && std::isfinite(matrix.b) && std::isfinite(matrix.c) &&
         std::isfinite(matrix.d) && std::isfinite(matrix.tx) && std::isfinite(matrix.ty);
}

tgfx::vector::Matrix SharedVectorToVectorMatrix(const Matrix& matrix) {
  tgfx::vector::Matrix result = {};
  result.scaleX = matrix.a;
  result.skewX = matrix.c;
  result.translateX = matrix.tx;
  result.skewY = matrix.b;
  result.scaleY = matrix.d;
  result.translateY = matrix.ty;
  return result;
}

Matrix SharedVectorFromVectorMatrix(const tgfx::vector::Matrix& matrix) {
  Matrix result = {};
  result.a = matrix.scaleX;
  result.b = matrix.skewY;
  result.c = matrix.skewX;
  result.d = matrix.scaleY;
  result.tx = matrix.translateX;
  result.ty = matrix.translateY;
  return result;
}

// Shared scopes express stroke lengths and fitted-gradient bounds in the painter binding space;
// the generic resolver fallback keeps its frame-matrix paint space.
struct SharedVectorPaintSpace {
  Matrix transform = {};
  float lengthScale = 1.0f;
  bool lengthResolved = false;
};

bool SharedVectorResolvePaintSpace(const tgfx::vector::Matrix& binding,
                                   SharedVectorPaintSpace* out) {
  if (out == nullptr || !std::isfinite(binding.scaleX) || !std::isfinite(binding.skewX) ||
      !std::isfinite(binding.translateX) || !std::isfinite(binding.skewY) ||
      !std::isfinite(binding.scaleY) || !std::isfinite(binding.translateY)) {
    return false;
  }
  out->transform = SharedVectorFromVectorMatrix(binding);
  out->lengthScale = 1.0f;
  out->lengthResolved = false;
  const double a = out->transform.a;
  const double b = out->transform.b;
  const double c = out->transform.c;
  const double d = out->transform.d;
  const double firstLength = a * a + b * b;
  const double secondLength = c * c + d * d;
  const double dot = a * c + b * d;
  if (!(firstLength > 0.0) || !(secondLength > 0.0) || !std::isfinite(firstLength) ||
      !std::isfinite(secondLength) || !std::isfinite(dot)) {
    return true;
  }
  constexpr double Tolerance = 1e-5;
  if (std::fabs(firstLength - secondLength) > Tolerance * std::max(firstLength, secondLength) ||
      std::fabs(dot) > Tolerance * std::sqrt(firstLength * secondLength)) {
    return true;
  }
  const double scale = std::sqrt(firstLength);
  if (!std::isfinite(scale) || !(scale > 0.0)) {
    return true;
  }
  const float lengthScale = static_cast<float>(1.0 / scale);
  if (!std::isfinite(lengthScale) || !(lengthScale > 0.0f)) {
    return true;
  }
  out->lengthScale = lengthScale;
  out->lengthResolved = true;
  return true;
}

bool SharedVectorTextModifierHasPaintChannels(const TextModifier* modifier) {
  return modifier != nullptr &&
         (modifier->fillColor.has_value() || modifier->strokeColor.has_value() ||
          modifier->strokeWidth.has_value() || modifier->alpha < 1.0f);
}

bool SharedVectorTextModifierHasGeometryChannels(const TextModifier* modifier) {
  if (modifier == nullptr) {
    return false;
  }
  return modifier->position.x != 0.0f || modifier->position.y != 0.0f ||
         modifier->rotation != 0.0f || modifier->scale.x != 1.0f || modifier->scale.y != 1.0f ||
         modifier->skew != 0.0f || modifier->anchor.x != 0.0f || modifier->anchor.y != 0.0f;
}

tgfx::PathOp SharedVectorMergeModeToPathOp(MergePathMode mode) {
  switch (mode) {
    case MergePathMode::Union:
      return tgfx::PathOp::Union;
    case MergePathMode::Difference:
      return tgfx::PathOp::Difference;
    case MergePathMode::Intersect:
      return tgfx::PathOp::Intersect;
    case MergePathMode::Xor:
      return tgfx::PathOp::XOR;
    case MergePathMode::Append:
    default:
      return tgfx::PathOp::Append;
  }
}

bool SharedVectorCheckedAdd(size_t left, size_t right, size_t* out) {
  if (out == nullptr || left > std::numeric_limits<size_t>::max() - right) {
    return false;
  }
  *out = left + right;
  return true;
}

bool SharedVectorCheckedMul(size_t left, size_t right, size_t* out) {
  if (out == nullptr || (left != 0 && right > std::numeric_limits<size_t>::max() / left)) {
    return false;
  }
  *out = left * right;
  return true;
}

tgfx::evaluation::RepeaterCopyValues SharedVectorRepeaterValues(const Repeater* repeater) {
  tgfx::evaluation::RepeaterCopyValues values = {};
  if (repeater == nullptr) {
    return values;
  }
  values.copies = repeater->copies;
  values.offset = repeater->offset;
  values.anchorX = repeater->anchor.x;
  values.anchorY = repeater->anchor.y;
  values.positionX = repeater->position.x;
  values.positionY = repeater->position.y;
  values.rotation = repeater->rotation;
  values.scaleX = repeater->scale.x;
  values.scaleY = repeater->scale.y;
  values.startAlpha = repeater->startAlpha;
  values.endAlpha = repeater->endAlpha;
  return values;
}

PolystarGeometry SharedVectorPolystarGeometry(const Polystar* polystar) {
  PolystarGeometry geometry = {};
  PolystarSample sample = SamplePolystar(polystar);
  geometry.polygon = sample.polygon;
  geometry.pointCount = sample.pointCount;
  geometry.rotation = sample.rotation;
  geometry.outerRadius = sample.outerRadius;
  geometry.outerRoundness = sample.outerRoundness;
  geometry.innerRadius = sample.innerRadius;
  geometry.innerRoundness = sample.innerRoundness;
  geometry.reversed = sample.reversed;
  geometry.center.x = sample.center.x;
  geometry.center.y = sample.center.y;
  geometry.scale = sample.scale;
  geometry.forceCurves = sample.forceCurves;
  return geometry;
}

bool SharedVectorPolystarSupported(const Polystar* polystar) {
  if (polystar == nullptr) {
    return false;
  }
  const PolystarGeometry geometry = SharedVectorPolystarGeometry(polystar);
  return ValidatePolystarGeometry(geometry) && ValidatePolystarDerivedGeometry(geometry);
}

bool SharedVectorRectanglePath(const Rectangle* rect, tgfx::Path* outPath) {
  if (rect == nullptr || outPath == nullptr) {
    return false;
  }
  const Point renderPos = rect->renderPosition();
  const Size renderSize = rect->renderSize();
  if (!std::isfinite(renderPos.x) || !std::isfinite(renderPos.y) ||
      !std::isfinite(renderSize.width) || !std::isfinite(renderSize.height) ||
      !std::isfinite(rect->roundness)) {
    return false;
  }
  constexpr float kMicroExtent = 5e-3f;
  if (renderSize.width < kMicroExtent || renderSize.height < kMicroExtent) {
    return false;
  }
  const float x = renderPos.x - renderSize.width * 0.5f;
  const float y = renderPos.y - renderSize.height * 0.5f;
  tgfx::Path outline = BuildRectangleOutlinePath(x, y, renderSize.width, renderSize.height,
                                                 rect->roundness, rect->reversed);
  if (outline.isEmpty()) {
    return false;
  }
  *outPath = std::move(outline);
  return true;
}

bool SharedVectorEllipsePath(const Ellipse* ellipse, tgfx::Path* outPath) {
  if (ellipse == nullptr || outPath == nullptr) {
    return false;
  }
  const Point renderPos = ellipse->renderPosition();
  const Size renderSize = ellipse->renderSize();
  if (!std::isfinite(renderPos.x) || !std::isfinite(renderPos.y) ||
      !std::isfinite(renderSize.width) || !std::isfinite(renderSize.height)) {
    return false;
  }
  tgfx::Size extent = {};
  if (!tgfx::ResolveEllipseExtent(tgfx::Size::Make(renderSize.width, renderSize.height), &extent)) {
    return false;
  }
  if (extent.width != renderSize.width || extent.height != renderSize.height) {
    return false;
  }
  tgfx::Path outline = {};
  if (!tgfx::MakeEllipseOutline(tgfx::Point::Make(renderPos.x, renderPos.y),
                                tgfx::Size::Make(extent.width, extent.height), ellipse->reversed,
                                &outline) ||
      outline.isEmpty()) {
    return false;
  }
  *outPath = std::move(outline);
  return true;
}

bool SharedVectorFreeformPath(const Path* path, tgfx::Path* outPath) {
  if (path == nullptr || path->data == nullptr || path->data->isEmpty() || outPath == nullptr) {
    return false;
  }
  const Point renderPos = path->renderPosition();
  const float scale = path->renderScale();
  if (!std::isfinite(renderPos.x) || !std::isfinite(renderPos.y) || !std::isfinite(scale)) {
    return false;
  }
  const bool needsBaking = renderPos.x != 0.0f || renderPos.y != 0.0f || scale != 1.0f;
  PathData baked = PathDataFromSVGString("");
  if (needsBaking) {
    baked = *path->data;
    const Matrix bakeMatrix =
        Matrix::Translate(renderPos.x, renderPos.y) * Matrix::Scale(scale, scale);
    baked.transform(bakeMatrix);
  }
  tgfx::Path outline = ToTGFX(needsBaking ? baked : *path->data);
  if (path->reversed) {
    outline.reverse();
  }
  if (outline.isEmpty()) {
    return false;
  }
  *outPath = std::move(outline);
  return true;
}

bool SharedVectorShapePath(const Element* element, tgfx::Path* outPath) {
  if (element == nullptr || outPath == nullptr) {
    return false;
  }
  switch (element->nodeType()) {
    case NodeType::Rectangle:
      return SharedVectorRectanglePath(static_cast<const Rectangle*>(element), outPath);
    case NodeType::Ellipse:
      return SharedVectorEllipsePath(static_cast<const Ellipse*>(element), outPath);
    case NodeType::Path:
      return SharedVectorFreeformPath(static_cast<const Path*>(element), outPath);
    default:
      return false;
  }
}

bool SharedVectorShapeIsReversed(const Element* element) {
  if (element == nullptr) {
    return false;
  }
  switch (element->nodeType()) {
    case NodeType::Rectangle:
      return static_cast<const Rectangle*>(element)->reversed;
    case NodeType::Ellipse:
      return static_cast<const Ellipse*>(element)->reversed;
    case NodeType::Path:
      return static_cast<const Path*>(element)->reversed;
    default:
      return false;
  }
}

bool BuildSharedVectorBasePath(const Element* element, tgfx::Path* outPath) {
  if (element == nullptr || outPath == nullptr) {
    return false;
  }
  if (element->nodeType() == NodeType::Polystar) {
    *outPath = PolystarToTGFXPath(SamplePolystar(static_cast<const Polystar*>(element)));
    return true;
  }
  return SharedVectorShapePath(element, outPath);
}

bool ApplySharedVectorTrimSteps(tgfx::Path* path,
                                const std::vector<tgfx::vector::TrimStep>& trims) {
  if (path == nullptr) {
    return false;
  }
  for (const auto& step : trims) {
    switch (step.action) {
      case tgfx::evaluation::TrimSlotAction::Keep:
        continue;
      case tgfx::evaluation::TrimSlotAction::Drop:
        *path = {};
        continue;
      case tgfx::evaluation::TrimSlotAction::Apply: {
        if (step.reverseInput) {
          path->reverse();
        }
        tgfx::Path trimmed = {};
        const auto result = TrimTGFXPathByLength(*path, step.localStart, step.localEnd, &trimmed);
        if (result == VectorPathTrimResult::Invalid) {
          return false;
        }
        if (result == VectorPathTrimResult::Empty) {
          *path = {};
        } else if (result == VectorPathTrimResult::Path) {
          *path = std::move(trimmed);
        }
        break;
      }
      default:
        return false;
    }
  }
  return true;
}

bool BuildSharedVectorPath(const Element* element, const std::vector<tgfx::vector::TrimStep>& trims,
                           tgfx::Path* outPath) {
  if (outPath == nullptr) {
    return false;
  }
  tgfx::Path path = {};
  if (!BuildSharedVectorBasePath(element, &path) || !ApplySharedVectorTrimSteps(&path, trims)) {
    return false;
  }
  *outPath = std::move(path);
  return true;
}

bool SharedVectorFillSupported(const Fill* fill) {
  return fill != nullptr && std::isfinite(fill->alpha);
}

// A non-positive or non-finite width emits explicit stroke="none" or rejects the plan in the
// SVG writer; omitting its token would drop that painter state, so it stays on the fallback.
bool SharedVectorStrokeSupported(const Stroke* stroke) {
  if (stroke == nullptr || !std::isfinite(stroke->alpha) || !std::isfinite(stroke->width) ||
      !(stroke->width > 0.0f)) {
    return false;
  }
  switch (stroke->align) {
    case StrokeAlign::Center:
    case StrokeAlign::Inside:
    case StrokeAlign::Outside:
      return true;
  }
  return false;
}

bool SharedVectorTrimKind(TrimType type, tgfx::vector::TrimKind* outKind) {
  if (outKind == nullptr) {
    return false;
  }
  switch (type) {
    case TrimType::Separate:
      *outKind = tgfx::vector::TrimKind::Separate;
      return true;
    case TrimType::Continuous:
      *outKind = tgfx::vector::TrimKind::Continuous;
      return true;
  }
  return false;
}

bool SharedVectorTrimSupported(const TrimPath* trim, tgfx::vector::TrimKind* outKind) {
  if (trim == nullptr || outKind == nullptr || !SharedVectorTrimKind(trim->type, outKind)) {
    return false;
  }
  const float offset = trim->offset / 360.0f;
  const float start = trim->start + offset;
  const float end = trim->end + offset;
  if (!std::isfinite(offset) || !std::isfinite(start) || !std::isfinite(end)) {
    return false;
  }
  return std::isfinite(end - start);
}

bool SharedVectorRepeaterOrder(RepeaterOrder order, tgfx::evaluation::RepeaterOrder* outOrder) {
  if (outOrder == nullptr) {
    return false;
  }
  switch (order) {
    case RepeaterOrder::BelowOriginal:
      *outOrder = tgfx::evaluation::RepeaterOrder::BelowOriginal;
      return true;
    case RepeaterOrder::AboveOriginal:
      *outOrder = tgfx::evaluation::RepeaterOrder::AboveOriginal;
      return true;
  }
  return false;
}

bool SharedVectorRepeaterSupported(const Repeater* repeater) {
  if (repeater == nullptr) {
    return false;
  }
  tgfx::evaluation::RepeaterOrder order = {};
  if (!SharedVectorRepeaterOrder(repeater->order, &order)) {
    return false;
  }
  return tgfx::evaluation::RepeaterCopyValuesAreFinite(SharedVectorRepeaterValues(repeater));
}

bool SharedVectorGroupTransform(const Group* group, Matrix* outMatrix) {
  if (group == nullptr || outMatrix == nullptr || !std::isfinite(group->alpha)) {
    return false;
  }
  const Matrix matrix = BuildGroupMatrix(group);
  if (!SharedVectorIsFinitePAGXMatrix(matrix)) {
    return false;
  }
  *outMatrix = matrix;
  return true;
}

bool SharedVectorNodeHasAnyBinding(const Node* node, const SVGAnimationWriter* animator) {
  if (animator == nullptr || node == nullptr) {
    return false;
  }
  const auto* bindings = animator->BindingsFor(node);
  return bindings != nullptr && !bindings->empty();
}

bool SharedVectorNodeHasBindings(const Element* element, const SVGAnimationWriter* animator) {
  if (element == nullptr || animator == nullptr) {
    return false;
  }
  if (SharedVectorNodeHasAnyBinding(element, animator)) {
    return true;
  }
  if (element->nodeType() == NodeType::TextModifier) {
    // Selector range and modifier length tracks bind to the modifier and its selector nodes.
    const auto* modifier = static_cast<const TextModifier*>(element);
    for (const auto* selector : modifier->selectors) {
      if (SharedVectorNodeHasAnyBinding(selector, animator)) {
        return true;
      }
    }
  } else if (element->nodeType() == NodeType::TextPath) {
    const auto* textPath = static_cast<const TextPath*>(element);
    if (textPath->path != nullptr && SharedVectorNodeHasAnyBinding(textPath->path, animator)) {
      return true;
    }
  }
  return false;
}

bool SharedVectorElementsMatch(const std::vector<Element*>& elements,
                               const SVGAnimationWriter* animator, size_t depth);

bool SharedVectorElementMatch(const Element* element, const SVGAnimationWriter* animator,
                              size_t depth) {
  if (element == nullptr || SharedVectorNodeHasBindings(element, animator)) {
    return false;
  }
  switch (element->nodeType()) {
    case NodeType::Polystar:
      return SharedVectorPolystarSupported(static_cast<const Polystar*>(element));
    case NodeType::Rectangle:
    case NodeType::Ellipse:
    case NodeType::Path: {
      tgfx::Path path = {};
      return SharedVectorShapePath(element, &path);
    }
    case NodeType::Fill:
      return SharedVectorFillSupported(static_cast<const Fill*>(element));
    case NodeType::Stroke:
      return SharedVectorStrokeSupported(static_cast<const Stroke*>(element));
    case NodeType::TrimPath: {
      tgfx::vector::TrimKind kind = {};
      return SharedVectorTrimSupported(static_cast<const TrimPath*>(element), &kind);
    }
    case NodeType::Repeater:
      return SharedVectorRepeaterSupported(static_cast<const Repeater*>(element));
    case NodeType::Text:
    case NodeType::TextPath:
    case NodeType::TextModifier:
    case NodeType::MergePath:
      return true;
    case NodeType::RoundCorner: {
      const auto* corner = static_cast<const RoundCorner*>(element);
      return std::isfinite(corner->radius);
    }
    case NodeType::Group: {
      if (depth + 1 >= tgfx::evaluation::MaxVectorScopeDepth) {
        return false;
      }
      const auto* group = static_cast<const Group*>(element);
      Matrix matrix = {};
      if (!SharedVectorGroupTransform(group, &matrix)) {
        return false;
      }
      return SharedVectorElementsMatch(group->elements, animator, depth + 1);
    }
    default:
      return false;
  }
}

// Supported scope: static geometry (Polystar, Rectangle, Ellipse, Path, Text), static painters
// (Fill, Stroke), static TrimPath/Repeater/RoundCorner/MergePath/TextPath/TextModifier modifiers
// and nested static Groups. Degenerate shapes, empty Paths, TextBox and animated nodes stay on the
// emitter fallback.
bool SharedVectorElementsMatch(const std::vector<Element*>& elements,
                               const SVGAnimationWriter* animator, size_t depth) {
  for (const auto* element : elements) {
    if (!SharedVectorElementMatch(element, animator, depth)) {
      return false;
    }
  }
  return true;
}

struct SharedVectorScopeFeatures {
  bool hasText = false;
  bool hasTrimPath = false;
  bool hasRoundCorner = false;
  bool hasMergePath = false;
  bool hasTextPath = false;
  bool hasGeometryTextModifier = false;
};

void SharedVectorCollectFeatures(const std::vector<Element*>& elements,
                                 SharedVectorScopeFeatures* features) {
  if (features == nullptr) {
    return;
  }
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    switch (element->nodeType()) {
      case NodeType::Text:
        features->hasText = true;
        break;
      case NodeType::TrimPath:
        features->hasTrimPath = true;
        break;
      case NodeType::RoundCorner:
        features->hasRoundCorner = true;
        break;
      case NodeType::MergePath:
        features->hasMergePath = true;
        break;
      case NodeType::TextPath:
        features->hasTextPath = true;
        break;
      case NodeType::TextModifier:
        if (SharedVectorTextModifierHasGeometryChannels(
                static_cast<const TextModifier*>(element))) {
          features->hasGeometryTextModifier = true;
        }
        break;
      case NodeType::Group:
      case NodeType::TextBox:
        SharedVectorCollectFeatures(static_cast<const Group*>(element)->elements, features);
        break;
      default:
        break;
    }
  }
}

bool SharedVectorScopeMatches(const std::vector<Element*>& elements,
                              const SVGAnimationWriter* animator) {
  SharedVectorScopeFeatures features = {};
  SharedVectorCollectFeatures(elements, &features);
  if (features.hasText &&
      (features.hasTrimPath || features.hasRoundCorner || features.hasMergePath)) {
    return false;
  }
  // Geometry-channel TextModifier baking stays with ModifierResolver; shared scopes keep
  // paint-only TextModifier behavior.
  if (features.hasGeometryTextModifier) {
    return false;
  }
  return SharedVectorElementsMatch(elements, animator, 0);
}

struct SharedVectorRecipeKey {
  uint64_t geometryId = 0;
  std::vector<tgfx::vector::TrimStep> trims = {};

  bool operator<(const SharedVectorRecipeKey& other) const {
    if (geometryId != other.geometryId) {
      return geometryId < other.geometryId;
    }
    const size_t count = std::min(trims.size(), other.trims.size());
    for (size_t index = 0; index < count; ++index) {
      const auto& left = trims[index];
      const auto& right = other.trims[index];
      if (left.modifierId != right.modifierId) {
        return left.modifierId < right.modifierId;
      }
      if (left.action != right.action) {
        return left.action < right.action;
      }
      if (left.reverseInput != right.reverseInput) {
        return left.reverseInput < right.reverseInput;
      }
      if (left.localStart != right.localStart) {
        return left.localStart < right.localStart;
      }
      if (left.localEnd != right.localEnd) {
        return left.localEnd < right.localEnd;
      }
    }
    return trims.size() < other.trims.size();
  }
};

struct SharedVectorCachedPath {
  bool failed = false;
  tgfx::Path path = {};
  size_t pointCount = 0;
};

struct SharedVectorGeometryRecord {
  const Element* element = nullptr;
  const Element* source = nullptr;
  std::vector<const Element*> sources = {};
  std::vector<GlyphPaintStyle> glyphStyles = {};
  std::vector<GlyphTransformOverride> glyphTransforms = {};
  std::vector<const TextModifier*> appliedTextModifiers = {};
  float alpha = 1.0f;
  bool textModifierApplied = false;
  bool textPathApplied = false;
};

struct SharedVectorPathCache {
  bool converted = false;
  const Path* path = nullptr;
};

bool SharedVectorIsFiniteVectorMatrix(const tgfx::vector::Matrix& matrix) {
  return std::isfinite(matrix.scaleX) && std::isfinite(matrix.skewX) &&
         std::isfinite(matrix.translateX) && std::isfinite(matrix.skewY) &&
         std::isfinite(matrix.scaleY) && std::isfinite(matrix.translateY);
}

bool SharedVectorPathSegmentsFinite(const tgfx::Path& path) {
  for (const auto& segment : path) {
    size_t pointCount = 0;
    switch (segment.verb) {
      case tgfx::PathVerb::Move:
        pointCount = 1;
        break;
      case tgfx::PathVerb::Line:
        pointCount = 2;
        break;
      case tgfx::PathVerb::Quad:
      case tgfx::PathVerb::Conic:
        pointCount = 3;
        break;
      case tgfx::PathVerb::Cubic:
        pointCount = 4;
        break;
      case tgfx::PathVerb::Close:
      case tgfx::PathVerb::Done:
        break;
    }
    for (size_t index = 0; index < pointCount; ++index) {
      if (!std::isfinite(segment.points[index].x) || !std::isfinite(segment.points[index].y)) {
        return false;
      }
    }
  }
  return true;
}

}  // namespace

struct SVGDocumentEmitter::SharedVectorScopeBuilder : public tgfx::vector::GeometryEvaluator {
  tgfx::vector::VectorLayout* context = nullptr;
  const SVGAnimationWriter* animator = nullptr;
  const PAGXDocument* document = nullptr;
  LayerPlacement targetPlacement = LayerPlacement::Background;
  uint64_t nextId = 1;
  bool failed = false;
  bool unsupported = false;
  bool budgetExceeded = false;
  // Remaining generated-node and path-segment quota for derived and converted pieces.
  size_t remainingGeneratedElements = 0;
  size_t remainingGeneratedSegments = 0;
  size_t generatedExtras = 0;
  // Any TrimPath in the scope emits converted Path elements instead of native shape elements.
  bool hasTrimModifier = false;
  float currentAlpha = 1.0f;
  Matrix currentMatrix = {};
  std::shared_ptr<PAGXDocument> derivedStorage = {};
  std::unordered_map<uint64_t, const Element*> elementsById = {};
  std::unordered_map<uint64_t, SharedVectorGeometryRecord> geometriesById = {};
  std::unordered_map<uint64_t, tgfx::Path> derivedPaths = {};
  // GeometryEvaluator::measureLength is const, so lazy recipe evaluation updates this cache.
  mutable std::map<SharedVectorRecipeKey, SharedVectorCachedPath> pathCache = {};

  uint64_t NextId(const Element* element) {
    if (nextId == std::numeric_limits<uint64_t>::max()) {
      failed = true;
      return 0;
    }
    const uint64_t id = nextId;
    nextId += 1;
    if (element != nullptr) {
      elementsById[id] = element;
    }
    return id;
  }

  bool RecordStatus(tgfx::vector::VectorStatus status) {
    if (status == tgfx::vector::VectorStatus::Ok) {
      return true;
    }
    if (status == tgfx::vector::VectorStatus::InvalidInput ||
        status == tgfx::vector::VectorStatus::GroupDepthExceeded ||
        status == tgfx::vector::VectorStatus::InvalidState) {
      unsupported = true;
      return false;
    }
    if (status == tgfx::vector::VectorStatus::EvaluationFailed) {
      if (budgetExceeded) {
        failed = true;
      } else {
        unsupported = true;
      }
      return false;
    }
    failed = true;
    return false;
  }

  const SharedVectorCachedPath* CachedPath(uint64_t geometryId,
                                           const std::vector<tgfx::vector::TrimStep>& trims) const {
    SharedVectorRecipeKey key = {};
    key.geometryId = geometryId;
    key.trims = trims;
    const auto found = pathCache.find(key);
    if (found != pathCache.end()) {
      return &found->second;
    }
    SharedVectorCachedPath entry = {};
    const auto recordIt = geometriesById.find(geometryId);
    const auto derivedIt = derivedPaths.find(geometryId);
    if (derivedIt != derivedPaths.end()) {
      entry.path = derivedIt->second;
      if (ApplySharedVectorTrimSteps(&entry.path, trims)) {
        entry.pointCount = CountTGFXPathPoints(entry.path);
      } else {
        entry.failed = true;
      }
    } else if (recordIt == geometriesById.end() || recordIt->second.element == nullptr ||
               recordIt->second.element->nodeType() == NodeType::Text) {
      entry.failed = true;
    } else if (BuildSharedVectorPath(recordIt->second.element, trims, &entry.path)) {
      entry.pointCount = CountTGFXPathPoints(entry.path);
    } else {
      entry.failed = true;
    }
    const auto inserted = pathCache.emplace(std::move(key), std::move(entry));
    return &inserted.first->second;
  }

  bool measureLength(tgfx::vector::GeometryId geometryId,
                     const std::vector<tgfx::vector::TrimStep>& trims,
                     float* outLength) const override {
    if (outLength == nullptr) {
      return false;
    }
    const auto* cached = CachedPath(geometryId, trims);
    if (cached == nullptr || cached->failed) {
      return false;
    }
    return MeasureTGFXPathLength(cached->path, outLength);
  }

  bool EnsureDerivedStorage() {
    if (derivedStorage != nullptr) {
      return true;
    }
    if (document == nullptr) {
      return false;
    }
    derivedStorage = PAGXDocument::Make(document->width, document->height);
    return derivedStorage != nullptr;
  }

  bool ConvertPath(const tgfx::Path& path, PAGXDocument* storage, Path** outNode) {
    if (outNode == nullptr || storage == nullptr) {
      return false;
    }
    *outNode = nullptr;
    if (remainingGeneratedElements == 0) {
      budgetExceeded = true;
      return false;
    }
    if (path.isInverseFillType() || !SharedVectorPathSegmentsFinite(path)) {
      return false;
    }
    if (!path.isEmpty() && remainingGeneratedSegments == 0) {
      budgetExceeded = true;
      return false;
    }
    auto* data = storage->makeNode<PathData>();
    if (data == nullptr) {
      return false;
    }
    if (!TGFXPathToPathData(path, data, remainingGeneratedSegments, 0.25f)) {
      budgetExceeded = true;
      return false;
    }
    const size_t segmentCount = data->verbs().size();
    if (segmentCount > remainingGeneratedSegments) {
      budgetExceeded = true;
      return false;
    }
    auto* node = storage->makeNode<Path>();
    if (node == nullptr) {
      return false;
    }
    size_t nextExtras = 0;
    if (!SharedVectorCheckedAdd(generatedExtras, 1, &nextExtras)) {
      budgetExceeded = true;
      return false;
    }
    node->data = data;
    node->position = {0.0f, 0.0f};
    node->updateSize(nullptr);
    remainingGeneratedElements -= 1;
    remainingGeneratedSegments -= segmentCount;
    generatedExtras = nextExtras;
    *outNode = node;
    return true;
  }

  Path* MakeDerivedPath(const tgfx::Path& path) {
    if (!EnsureDerivedStorage()) {
      return nullptr;
    }
    Path* node = nullptr;
    if (!ConvertPath(path, derivedStorage.get(), &node)) {
      return nullptr;
    }
    return node;
  }

  bool AddShapeRecord(uint64_t id, const Element* element, size_t pointCount,
                      tgfx::vector::GeometryRole role) {
    const tgfx::vector::Matrix identity = {};
    if (!RecordStatus(context->addGeometry(id, identity, pointCount, role))) {
      return false;
    }
    SharedVectorGeometryRecord record = {};
    record.element = element;
    record.source = element;
    record.sources = {element};
    record.alpha = currentAlpha;
    geometriesById[id] = std::move(record);
    return true;
  }

  bool BuildPolystar(const Polystar* polystar) {
    if (!SharedVectorPolystarSupported(polystar)) {
      unsupported = true;
      return false;
    }
    const PolystarGeometry geometry = SharedVectorPolystarGeometry(polystar);
    size_t pointCount = 0;
    if (!ComputePolystarPointUpperBound(geometry, &pointCount)) {
      unsupported = true;
      return false;
    }
    const uint64_t id = NextId(polystar);
    if (failed) {
      return false;
    }
    return AddShapeRecord(id, polystar, pointCount, tgfx::vector::GeometryRole::Shape);
  }

  bool BuildShapeGeometry(const Element* element) {
    tgfx::Path outline = {};
    if (element == nullptr || !SharedVectorShapePath(element, &outline)) {
      unsupported = true;
      return false;
    }
    const size_t pointCount = CountTGFXPathPoints(outline);
    if (pointCount == std::numeric_limits<size_t>::max()) {
      failed = true;
      return false;
    }
    const uint64_t id = NextId(element);
    if (failed) {
      return false;
    }
    return AddShapeRecord(id, element, pointCount, tgfx::vector::GeometryRole::Shape);
  }

  bool BuildText(const Text* text) {
    if (text == nullptr) {
      unsupported = true;
      return false;
    }
    const uint64_t id = NextId(text);
    if (failed) {
      return false;
    }
    return AddShapeRecord(id, text, 0, tgfx::vector::GeometryRole::Text);
  }

  bool BuildFill(const Fill* fill) {
    if (!SharedVectorFillSupported(fill)) {
      unsupported = true;
      return false;
    }
    if (fill->placement != targetPlacement) {
      return true;
    }
    tgfx::vector::StyleToken token = {};
    token.styleId = NextId(fill);
    if (failed) {
      return false;
    }
    token.alpha = 1.0f;
    return RecordStatus(context->addStyle(token));
  }

  bool BuildStroke(const Stroke* stroke) {
    if (!SharedVectorStrokeSupported(stroke)) {
      unsupported = true;
      return false;
    }
    if (stroke->placement != targetPlacement) {
      return true;
    }
    tgfx::vector::StyleToken token = {};
    token.styleId = NextId(stroke);
    if (failed) {
      return false;
    }
    token.alpha = 1.0f;
    return RecordStatus(context->addStyle(token));
  }

  bool BuildTrim(const TrimPath* trim) {
    tgfx::vector::TrimKind kind = {};
    if (trim == nullptr || !SharedVectorTrimSupported(trim, &kind)) {
      unsupported = true;
      return false;
    }
    hasTrimModifier = true;
    const uint64_t id = NextId(trim);
    if (failed) {
      return false;
    }
    return RecordStatus(context->trimPath(trim->start, trim->end, trim->offset, kind, id, this));
  }

  bool BuildRepeater(const Repeater* repeater) {
    if (!SharedVectorRepeaterSupported(repeater)) {
      unsupported = true;
      return false;
    }
    tgfx::evaluation::RepeaterOrder order = {};
    if (!SharedVectorRepeaterOrder(repeater->order, &order)) {
      unsupported = true;
      return false;
    }
    const uint64_t id = NextId(repeater);
    if (failed) {
      return false;
    }
    const tgfx::evaluation::RepeaterCopyValues values = SharedVectorRepeaterValues(repeater);
    return RecordStatus(context->repeat(values, order, id));
  }

  bool BuildRoundCorner(const RoundCorner* corner);
  bool BuildTextPath(const TextPath* textPath);
  bool BuildTextModifier(const TextModifier* modifier);
  bool BuildMergePath(const MergePath* merge);

  bool BuildCopies(const tgfx::vector::VectorVisitCopy& copy,
                   const std::vector<tgfx::vector::RepeaterCopyStep>& steps,
                   std::vector<SVGDocumentRepeaterCopy>* outCopies) const {
    if (outCopies == nullptr) {
      return false;
    }
    outCopies->clear();
    if (copy.hasRepeat) {
      const auto found = elementsById.find(copy.repeaterId);
      if (found == elementsById.end() || found->second == nullptr ||
          found->second->nodeType() != NodeType::Repeater) {
        return false;
      }
      SVGDocumentRepeaterCopy entry = {};
      entry.repeater = static_cast<const Repeater*>(found->second);
      entry.copyIndex = copy.copyIndex;
      outCopies->push_back(entry);
    }
    for (const auto& step : steps) {
      const auto found = elementsById.find(step.repeaterId);
      if (found == elementsById.end() || found->second == nullptr ||
          found->second->nodeType() != NodeType::Repeater) {
        return false;
      }
      SVGDocumentRepeaterCopy entry = {};
      entry.repeater = static_cast<const Repeater*>(found->second);
      entry.copyIndex = step.copyIndex;
      outCopies->push_back(entry);
    }
    return true;
  }

  bool BuildElements(const std::vector<Element*>& elements, size_t depth) {
    for (auto* element : elements) {
      if (element == nullptr || SharedVectorNodeHasBindings(element, animator)) {
        unsupported = true;
        return false;
      }
      switch (element->nodeType()) {
        case NodeType::Polystar:
          if (!BuildPolystar(static_cast<const Polystar*>(element))) {
            return false;
          }
          break;
        case NodeType::Rectangle:
        case NodeType::Ellipse:
        case NodeType::Path:
          if (!BuildShapeGeometry(element)) {
            return false;
          }
          break;
        case NodeType::Text:
          if (!BuildText(static_cast<const Text*>(element))) {
            return false;
          }
          break;
        case NodeType::Fill:
          if (!BuildFill(static_cast<const Fill*>(element))) {
            return false;
          }
          break;
        case NodeType::Stroke:
          if (!BuildStroke(static_cast<const Stroke*>(element))) {
            return false;
          }
          break;
        case NodeType::TrimPath:
          if (!BuildTrim(static_cast<const TrimPath*>(element))) {
            return false;
          }
          break;
        case NodeType::Repeater:
          if (!BuildRepeater(static_cast<const Repeater*>(element))) {
            return false;
          }
          break;
        case NodeType::RoundCorner:
          if (!BuildRoundCorner(static_cast<const RoundCorner*>(element))) {
            return false;
          }
          break;
        case NodeType::TextPath:
          if (!BuildTextPath(static_cast<const TextPath*>(element))) {
            return false;
          }
          break;
        case NodeType::TextModifier:
          if (!BuildTextModifier(static_cast<const TextModifier*>(element))) {
            return false;
          }
          break;
        case NodeType::MergePath:
          if (!BuildMergePath(static_cast<const MergePath*>(element))) {
            return false;
          }
          break;
        case NodeType::Group: {
          if (depth + 1 >= tgfx::evaluation::MaxVectorScopeDepth) {
            unsupported = true;
            return false;
          }
          const auto* group = static_cast<const Group*>(element);
          Matrix groupMatrix = {};
          if (!SharedVectorGroupTransform(group, &groupMatrix)) {
            unsupported = true;
            return false;
          }
          const float savedAlpha = currentAlpha;
          const float groupScopeAlpha = currentAlpha * group->alpha;
          if (!std::isfinite(groupScopeAlpha)) {
            unsupported = true;
            return false;
          }
          const Matrix savedMatrix = currentMatrix;
          currentAlpha = groupScopeAlpha;
          currentMatrix = savedMatrix * groupMatrix;
          if (!RecordStatus(
                  context->beginGroup(SharedVectorToVectorMatrix(groupMatrix), group->alpha))) {
            currentAlpha = savedAlpha;
            currentMatrix = savedMatrix;
            return false;
          }
          const bool built = BuildElements(group->elements, depth + 1);
          currentAlpha = savedAlpha;
          currentMatrix = savedMatrix;
          if (!built) {
            return false;
          }
          if (!RecordStatus(context->endGroup())) {
            return false;
          }
          break;
        }
        default:
          unsupported = true;
          return false;
      }
    }
    return true;
  }
};

struct SVGDocumentEmitter::SharedVectorModifierHost : public tgfx::vector::VectorModifierHost {
  enum class Kind : uint8_t { RoundCorner, TextModifier, TextPath };

  SharedVectorScopeBuilder* builder = nullptr;
  Kind kind = Kind::RoundCorner;
  const RoundCorner* corner = nullptr;
  const TextModifier* textModifier = nullptr;
  const TextPath* textPath = nullptr;

  bool evaluate(const std::vector<tgfx::vector::VectorModifierInput>& inputs,
                std::vector<tgfx::vector::VectorModifierResult>* outputs) const override {
    if (builder == nullptr || outputs == nullptr) {
      return false;
    }
    outputs->assign(inputs.size(), tgfx::vector::VectorModifierResult{});
    switch (kind) {
      case Kind::RoundCorner:
        return EvaluateRoundCorner(inputs, outputs);
      case Kind::TextModifier:
        return EvaluateTextModifier(inputs, outputs);
      case Kind::TextPath:
        return EvaluateTextPath(inputs, outputs);
    }
    return false;
  }

 private:
  bool Unsupported() const {
    if (builder != nullptr) {
      builder->unsupported = true;
    }
    return false;
  }

  bool BudgetExceeded() const {
    if (builder != nullptr) {
      builder->budgetExceeded = true;
      builder->failed = true;
    }
    return false;
  }

  bool EvaluateRoundCorner(const std::vector<tgfx::vector::VectorModifierInput>& inputs,
                           std::vector<tgfx::vector::VectorModifierResult>* outputs) const {
    if (corner == nullptr || !std::isfinite(corner->radius)) {
      return Unsupported();
    }
    const float radius = corner->radius;
    for (size_t index = 0; index < inputs.size(); ++index) {
      const auto& input = inputs[index];
      const auto recordIt = builder->geometriesById.find(input.geometryId);
      if (recordIt == builder->geometriesById.end() || recordIt->second.element == nullptr) {
        return Unsupported();
      }
      if (input.role == tgfx::vector::GeometryRole::Text ||
          recordIt->second.element->nodeType() == NodeType::Text) {
        return Unsupported();
      }
      if (!(radius > 0.0f)) {
        continue;
      }
      const std::vector<tgfx::vector::TrimStep> emptyTrims = {};
      const auto& trims = input.trims != nullptr ? *input.trims : emptyTrims;
      const auto* cached = builder->CachedPath(input.geometryId, trims);
      if (cached == nullptr || cached->failed) {
        return Unsupported();
      }
      if (cached->path.isEmpty()) {
        continue;
      }
      tgfx::Path path = cached->path;
      auto effect = tgfx::PathEffect::MakeCorner(radius);
      if (effect == nullptr) {
        continue;
      }
      if (!effect->filterPath(&path)) {
        return Unsupported();
      }
      auto* node = builder->MakeDerivedPath(path);
      if (node == nullptr) {
        return builder->budgetExceeded ? BudgetExceeded() : Unsupported();
      }
      SharedVectorGeometryRecord derived = recordIt->second;
      derived.element = node;
      const uint64_t newId = builder->NextId(nullptr);
      if (builder->failed) {
        return false;
      }
      builder->geometriesById[newId] = std::move(derived);
      builder->derivedPaths[newId] = path;
      (*outputs)[index].outcome = tgfx::vector::VectorModifierOutcome::Replaced;
      (*outputs)[index].geometryId = newId;
      (*outputs)[index].role = tgfx::vector::GeometryRole::Shape;
    }
    return true;
  }

  bool EvaluateTextModifier(const std::vector<tgfx::vector::VectorModifierInput>& inputs,
                            std::vector<tgfx::vector::VectorModifierResult>* outputs) const {
    if (textModifier == nullptr) {
      return Unsupported();
    }
    if (inputs.empty()) {
      return true;
    }
    const bool paintChannels = SharedVectorTextModifierHasPaintChannels(textModifier);
    const bool geometryChannels = SharedVectorTextModifierHasGeometryChannels(textModifier);
    if (geometryChannels) {
      return Unsupported();
    }
    if (!paintChannels) {
      return true;
    }
    struct Target {
      size_t baseIndex = 0;
      size_t glyphCount = 0;
      const SharedVectorGeometryRecord* record = nullptr;
    };
    std::vector<Target> targets = {};
    targets.reserve(inputs.size());
    size_t totalGlyphs = 0;
    for (const auto& input : inputs) {
      if (input.role != tgfx::vector::GeometryRole::Text) {
        return Unsupported();
      }
      const auto recordIt = builder->geometriesById.find(input.geometryId);
      if (recordIt == builder->geometriesById.end() || recordIt->second.element == nullptr ||
          recordIt->second.element->nodeType() != NodeType::Text) {
        return Unsupported();
      }
      size_t count = 0;
      if (!ResolveTextGlyphCount(static_cast<const Text*>(recordIt->second.element), &count) ||
          count > std::numeric_limits<size_t>::max() - totalGlyphs) {
        return Unsupported();
      }
      Target target = {};
      target.baseIndex = totalGlyphs;
      target.glyphCount = count;
      target.record = &recordIt->second;
      targets.push_back(target);
      totalGlyphs += count;
    }
    for (size_t index = 0; index < targets.size(); ++index) {
      const auto& target = targets[index];
      SharedVectorGeometryRecord derived = *target.record;
      if (derived.glyphStyles.size() != target.glyphCount) {
        derived.glyphStyles.resize(target.glyphCount);
      }
      ApplyTextModifierPaint(*textModifier, target.baseIndex, totalGlyphs, &derived.glyphStyles);
      derived.textModifierApplied = true;
      derived.appliedTextModifiers.push_back(textModifier);
      const uint64_t newId = builder->NextId(nullptr);
      if (builder->failed) {
        return false;
      }
      builder->geometriesById[newId] = std::move(derived);
      (*outputs)[index].outcome = tgfx::vector::VectorModifierOutcome::Replaced;
      (*outputs)[index].geometryId = newId;
      (*outputs)[index].role = tgfx::vector::GeometryRole::Text;
    }
    return true;
  }

  bool EvaluateTextPath(const std::vector<tgfx::vector::VectorModifierInput>& inputs,
                        std::vector<tgfx::vector::VectorModifierResult>* outputs) const {
    if (textPath == nullptr) {
      return Unsupported();
    }
    if (inputs.empty()) {
      return true;
    }
    struct ScopeGlyphs {
      size_t inputIndex = 0;
      Point origin = {};
      std::vector<GlyphPlacement> placements = {};
    };
    const Matrix frameMatrix = builder->currentMatrix;
    Matrix frameInverse = {};
    const bool frameInvertible = TryInvertAffineMatrix(frameMatrix, &frameInverse);
    std::vector<ScopeGlyphs> scopeGlyphs = {};
    scopeGlyphs.reserve(inputs.size());
    std::vector<TextPathGlyphInput> glyphInputs = {};
    for (size_t index = 0; index < inputs.size(); ++index) {
      const auto& input = inputs[index];
      if (input.role != tgfx::vector::GeometryRole::Text) {
        return Unsupported();
      }
      const auto recordIt = builder->geometriesById.find(input.geometryId);
      if (recordIt == builder->geometriesById.end() || recordIt->second.element == nullptr ||
          recordIt->second.element->nodeType() != NodeType::Text) {
        return Unsupported();
      }
      if (input.trims != nullptr && !input.trims->empty()) {
        return Unsupported();
      }
      const Matrix entryTransform = frameMatrix * SharedVectorFromVectorMatrix(input.matrix);
      Matrix entryInverse = {};
      if (!frameInvertible || !TryInvertAffineMatrix(entryTransform, &entryInverse)) {
        return Unsupported();
      }
      const bool sameScope = entryTransform == frameMatrix;
      const Matrix relative = sameScope ? Matrix{} : frameInverse * entryTransform;
      const Matrix inverseRelative = sameScope ? Matrix{} : entryInverse * frameMatrix;
      const auto* text = static_cast<const Text*>(recordIt->second.element);
      const auto origin = text->renderPosition();
      const Matrix parentTransform = relative * Matrix::Translate(origin.x, origin.y);
      const Matrix inverseParentTransform =
          Matrix::Translate(-origin.x, -origin.y) * inverseRelative;
      const Matrix toGlyphLocal = Matrix::Translate(-origin.x, -origin.y);
      ScopeGlyphs glyphs = {};
      glyphs.inputIndex = index;
      glyphs.origin = origin;
      glyphs.placements =
          ComputeGlyphPlacements(*text, origin.x, origin.y, recordIt->second.glyphTransforms);
      for (const auto& placement : glyphs.placements) {
        TextPathGlyphInput glyphInput = {toGlyphLocal * placement.transform, placement.anchor,
                                         placement.advance, parentTransform,
                                         inverseParentTransform};
        glyphInputs.push_back(glyphInput);
      }
      scopeGlyphs.push_back(std::move(glyphs));
    }
    std::vector<Matrix> pathOutputs = {};
    const bool applied = !glyphInputs.empty() &&
                         ApplyTextPathToGlyphs(*textPath, glyphInputs, &pathOutputs) &&
                         pathOutputs.size() == glyphInputs.size();
    size_t cursor = 0;
    for (const auto& glyphs : scopeGlyphs) {
      const auto& input = inputs[glyphs.inputIndex];
      const auto recordIt = builder->geometriesById.find(input.geometryId);
      if (recordIt == builder->geometriesById.end()) {
        return Unsupported();
      }
      SharedVectorGeometryRecord derived = recordIt->second;
      derived.textPathApplied = true;
      const auto* text = static_cast<const Text*>(derived.element);
      if (applied) {
        derived.glyphTransforms.resize(TextGlyphCount(*text));
        const Matrix toEntryLocal = Matrix::Translate(glyphs.origin.x, glyphs.origin.y);
        for (const auto& placement : glyphs.placements) {
          if (placement.glyphIndex >= derived.glyphTransforms.size()) {
            return Unsupported();
          }
          auto& transform = derived.glyphTransforms[placement.glyphIndex];
          transform.transform = toEntryLocal * pathOutputs[cursor++];
          transform.valid = true;
        }
      }
      const uint64_t newId = builder->NextId(nullptr);
      if (builder->failed) {
        return false;
      }
      builder->geometriesById[newId] = std::move(derived);
      (*outputs)[glyphs.inputIndex].outcome = tgfx::vector::VectorModifierOutcome::Replaced;
      (*outputs)[glyphs.inputIndex].geometryId = newId;
      (*outputs)[glyphs.inputIndex].role = tgfx::vector::GeometryRole::Text;
    }
    return true;
  }
};

struct SVGDocumentEmitter::SharedVectorMergeHost : public tgfx::vector::VectorMergeHost {
  SharedVectorScopeBuilder* builder = nullptr;
  const MergePath* merge = nullptr;

  bool evaluate(const std::vector<tgfx::vector::VectorModifierInput>& inputs,
                tgfx::vector::VectorMergeResult* result) const override {
    if (builder == nullptr || merge == nullptr || result == nullptr) {
      return false;
    }
    *result = {};
    result->outcome = tgfx::vector::VectorMergeOutcome::NoGeometry;
    if (inputs.empty()) {
      return true;
    }
    const tgfx::PathOp op = SharedVectorMergeModeToPathOp(merge->mode);
    const std::vector<tgfx::vector::TrimStep> emptyTrims = {};
    std::vector<const Element*> sources = {};
    tgfx::Path combined = {};
    bool firstPath = true;
    for (const auto& input : inputs) {
      const auto recordIt = builder->geometriesById.find(input.geometryId);
      if (recordIt == builder->geometriesById.end() || recordIt->second.element == nullptr) {
        builder->unsupported = true;
        return false;
      }
      if (input.role == tgfx::vector::GeometryRole::Text ||
          recordIt->second.element->nodeType() == NodeType::Text) {
        builder->unsupported = true;
        return false;
      }
      const auto& record = recordIt->second;
      const auto& trims = input.trims != nullptr ? *input.trims : emptyTrims;
      const auto* cached = builder->CachedPath(input.geometryId, trims);
      if (cached == nullptr || cached->failed) {
        builder->unsupported = true;
        return false;
      }
      if (cached->path.isEmpty()) {
        continue;
      }
      for (const auto* source : record.sources) {
        if (source == nullptr) {
          continue;
        }
        if (std::find(sources.begin(), sources.end(), source) == sources.end()) {
          sources.push_back(source);
        }
      }
      tgfx::Path path = cached->path;
      path.transform(ToTGFX(SharedVectorFromVectorMatrix(input.matrix)));
      if (firstPath) {
        combined = path;
        firstPath = false;
      } else if (!combined.addPath(path, op)) {
        builder->unsupported = true;
        return false;
      }
    }
    if (firstPath) {
      result->outcome = tgfx::vector::VectorMergeOutcome::ReplaceEmpty;
      return true;
    }
    if (IsEvenOddFillType(combined.getFillType())) {
      builder->unsupported = true;
      return false;
    }
    auto* node = builder->MakeDerivedPath(combined);
    if (node == nullptr) {
      if (builder->budgetExceeded) {
        builder->failed = true;
      } else {
        builder->unsupported = true;
      }
      return false;
    }
    const uint64_t newId = builder->NextId(nullptr);
    if (builder->failed) {
      return false;
    }
    SharedVectorGeometryRecord record = {};
    record.element = node;
    record.source = sources.size() == 1 ? sources.front() : nullptr;
    record.sources = std::move(sources);
    record.alpha = builder->currentAlpha;
    builder->geometriesById[newId] = std::move(record);
    builder->derivedPaths[newId] = combined;
    result->outcome = tgfx::vector::VectorMergeOutcome::Replace;
    result->geometryId = newId;
    result->role = tgfx::vector::GeometryRole::Shape;
    return true;
  }
};

bool SVGDocumentEmitter::SharedVectorScopeBuilder::BuildRoundCorner(const RoundCorner* corner) {
  if (corner == nullptr || !std::isfinite(corner->radius)) {
    unsupported = true;
    return false;
  }
  const uint64_t id = NextId(corner);
  if (failed) {
    return false;
  }
  SharedVectorModifierHost host = {};
  host.builder = this;
  host.kind = SharedVectorModifierHost::Kind::RoundCorner;
  host.corner = corner;
  return RecordStatus(
      context->applyModifier(id, tgfx::vector::VectorModifierSelection::LiveGeometry, &host));
}

bool SVGDocumentEmitter::SharedVectorScopeBuilder::BuildTextPath(const TextPath* textPath) {
  if (textPath == nullptr) {
    unsupported = true;
    return false;
  }
  const uint64_t id = NextId(textPath);
  if (failed) {
    return false;
  }
  SharedVectorModifierHost host = {};
  host.builder = this;
  host.kind = SharedVectorModifierHost::Kind::TextPath;
  host.textPath = textPath;
  return RecordStatus(
      context->applyModifier(id, tgfx::vector::VectorModifierSelection::TextOnly, &host));
}

bool SVGDocumentEmitter::SharedVectorScopeBuilder::BuildTextModifier(const TextModifier* modifier) {
  if (modifier == nullptr) {
    unsupported = true;
    return false;
  }
  const uint64_t id = NextId(modifier);
  if (failed) {
    return false;
  }
  SharedVectorModifierHost host = {};
  host.builder = this;
  host.kind = SharedVectorModifierHost::Kind::TextModifier;
  host.textModifier = modifier;
  return RecordStatus(
      context->applyModifier(id, tgfx::vector::VectorModifierSelection::TextOnly, &host));
}

bool SVGDocumentEmitter::SharedVectorScopeBuilder::BuildMergePath(const MergePath* merge) {
  if (merge == nullptr) {
    unsupported = true;
    return false;
  }
  const uint64_t id = NextId(merge);
  if (failed) {
    return false;
  }
  SharedVectorMergeHost host = {};
  host.builder = this;
  host.merge = merge;
  return RecordStatus(context->mergePath(id, &host));
}

struct SVGDocumentEmitter::SharedVectorCopyCountHost {
  SharedVectorScopeBuilder* builder = nullptr;
  const std::unordered_map<uint64_t, size_t>* baseInstanceIndices = nullptr;
  std::map<SharedVectorRecipeKey, SharedVectorPathCache>* convertedPathCache = nullptr;
  std::shared_ptr<PAGXDocument>* storage = nullptr;
  size_t totalGeometries = 0;
  size_t totalStyles = 0;
  size_t maxCopyBindings = 0;
  size_t maxCopyStyles = 0;
  size_t totalPoints = 0;
  bool unsupported = false;
  bool failed = false;

  bool visitCopy(const tgfx::vector::VectorVisitCopy& copy,
                 const std::vector<tgfx::vector::VectorGeometryEntry>& geometries,
                 const std::vector<tgfx::vector::VectorStyleEntry>& styles) {
    if (failed || unsupported || builder == nullptr || baseInstanceIndices == nullptr ||
        convertedPathCache == nullptr || storage == nullptr) {
      unsupported = true;
      return false;
    }
    if (!std::isfinite(copy.copyAlpha) || !SharedVectorIsFiniteVectorMatrix(copy.copyMatrix)) {
      unsupported = true;
      return false;
    }
    if (copy.hasRepeat) {
      const auto repeaterIt = builder->elementsById.find(copy.repeaterId);
      if (repeaterIt == builder->elementsById.end() || repeaterIt->second == nullptr ||
          repeaterIt->second->nodeType() != NodeType::Repeater) {
        unsupported = true;
        return false;
      }
    }
    if (geometries.size() > std::numeric_limits<size_t>::max() - totalGeometries ||
        styles.size() > std::numeric_limits<size_t>::max() - totalStyles) {
      failed = true;
      return false;
    }
    totalGeometries += geometries.size();
    totalStyles += styles.size();
    size_t copyBindings = 0;
    for (const auto& style : styles) {
      const auto styleIt = builder->elementsById.find(style.styleId);
      if (styleIt == builder->elementsById.end() || styleIt->second == nullptr) {
        unsupported = true;
        return false;
      }
      const auto styleType = styleIt->second->nodeType();
      if (styleType != NodeType::Fill && styleType != NodeType::Stroke) {
        unsupported = true;
        return false;
      }
      const float styleOpacity = copy.mapOpacity(style.opacity);
      if (!std::isfinite(styleOpacity)) {
        unsupported = true;
        return false;
      }
      if (!SharedVectorCheckedAdd(copyBindings, style.bindings.size(), &copyBindings)) {
        failed = true;
        return false;
      }
      const bool strokeStyle = styleType == NodeType::Stroke &&
                               static_cast<const Stroke*>(styleIt->second)->width > 0.0f;
      for (const auto& binding : style.bindings) {
        if (!SharedVectorIsFiniteVectorMatrix(binding.bindingMatrix) ||
            !SharedVectorIsFiniteVectorMatrix(binding.finalMatrix)) {
          unsupported = true;
          return false;
        }
        if (copy.hasRepeat && !SharedVectorIsFiniteVectorMatrix(copy.mapMatrix(binding.finalMatrix))) {
          unsupported = true;
          return false;
        }
        const auto instanceIt = baseInstanceIndices->find(binding.instanceId);
        if (instanceIt == baseInstanceIndices->end() || instanceIt->second >= geometries.size()) {
          unsupported = true;
          return false;
        }
        const auto& geometryEntry = geometries[instanceIt->second];
        const auto recordIt = builder->geometriesById.find(geometryEntry.geometryId);
        if (recordIt == builder->geometriesById.end() || recordIt->second.element == nullptr) {
          unsupported = true;
          return false;
        }
        for (const auto& step : geometryEntry.copies) {
          const auto repeaterIt = builder->elementsById.find(step.repeaterId);
          if (repeaterIt == builder->elementsById.end() || repeaterIt->second == nullptr ||
              repeaterIt->second->nodeType() != NodeType::Repeater) {
            unsupported = true;
            return false;
          }
        }
        if (recordIt->second.element->nodeType() == NodeType::Text) {
          if (!geometryEntry.trims.empty() || geometryEntry.dropped) {
            unsupported = true;
            return false;
          }
          continue;
        }
        SharedVectorPaintSpace paintSpace = {};
        if (!SharedVectorResolvePaintSpace(binding.bindingMatrix, &paintSpace)) {
          unsupported = true;
          return false;
        }
        if (!paintSpace.lengthResolved) {
          if (strokeStyle) {
            unsupported = true;
            return false;
          }
        } else if (std::fabs(paintSpace.lengthScale - 1.0f) > 1e-6f && strokeStyle) {
          const auto dash = BuildStrokeDashPattern(static_cast<const Stroke*>(styleIt->second));
          if (dash.result == DashPatternResult::Pattern &&
              dash.pattern.mode == DashMode::Adaptive) {
            unsupported = true;
            return false;
          }
        }
        const auto* cached = builder->CachedPath(geometryEntry.geometryId, geometryEntry.trims);
        if (cached == nullptr || cached->failed) {
          unsupported = true;
          return false;
        }
        if (cached->path.isEmpty()) {
          continue;
        }
        if (cached->pointCount == std::numeric_limits<size_t>::max() ||
            cached->pointCount > std::numeric_limits<size_t>::max() - totalPoints) {
          failed = true;
          return false;
        }
        totalPoints += cached->pointCount;
        const auto elementType = recordIt->second.element->nodeType();
        const bool nativeShape =
            !builder->hasTrimModifier && geometryEntry.trims.empty() && !geometryEntry.dropped &&
            (elementType == NodeType::Rectangle || elementType == NodeType::Ellipse ||
             elementType == NodeType::Path) &&
            !SharedVectorShapeIsReversed(recordIt->second.element);
        if (nativeShape) {
          continue;
        }
        SharedVectorRecipeKey recipeKey = {};
        recipeKey.geometryId = geometryEntry.geometryId;
        recipeKey.trims = geometryEntry.trims;
        if (convertedPathCache->find(recipeKey) != convertedPathCache->end()) {
          continue;
        }
        if (builder->document == nullptr) {
          unsupported = true;
          return false;
        }
        if (*storage == nullptr) {
          *storage = PAGXDocument::Make(builder->document->width, builder->document->height);
          if (*storage == nullptr) {
            unsupported = true;
            return false;
          }
        }
        Path* node = nullptr;
        if (!builder->ConvertPath(cached->path, storage->get(), &node) || node == nullptr) {
          if (builder->budgetExceeded) {
            failed = true;
          } else {
            unsupported = true;
          }
          return false;
        }
        SharedVectorPathCache cache = {};
        cache.converted = true;
        cache.path = node;
        convertedPathCache->emplace(std::move(recipeKey), cache);
      }
    }
    maxCopyBindings = std::max(maxCopyBindings, copyBindings);
    maxCopyStyles = std::max(maxCopyStyles, styles.size());
    return true;
  }
};

struct SVGDocumentEmitter::SharedVectorCopyEmitHost {
  SVGDocumentEmitter* emitter = nullptr;
  size_t maxCopyBindings = 0;
  const SharedVectorScopeBuilder* builder = nullptr;
  const std::unordered_map<uint64_t, size_t>* baseInstanceIndices = nullptr;
  const std::map<SharedVectorRecipeKey, SharedVectorPathCache>* convertedPathCache = nullptr;
  XMLBuilder* out = nullptr;
  float outerAlpha = 1.0f;
  bool failed = false;

  bool visitCopy(const tgfx::vector::VectorVisitCopy& copy,
                 const std::vector<tgfx::vector::VectorGeometryEntry>& geometries,
                 const std::vector<tgfx::vector::VectorStyleEntry>& styles) {
    if (emitter == nullptr || builder == nullptr || out == nullptr || failed ||
        baseInstanceIndices == nullptr || convertedPathCache == nullptr) {
      failed = true;
      return false;
    }
    if (emitter->failed()) {
      failed = true;
      return false;
    }
    std::vector<AccumulatedGeometry> accumulator = {};
    accumulator.reserve(maxCopyBindings);
    std::vector<PendingOutput> pendingOutputs = {};
    pendingOutputs.reserve(styles.size());
    for (const auto& style : styles) {
      const auto styleIt = builder->elementsById.find(style.styleId);
      if (styleIt == builder->elementsById.end() || styleIt->second == nullptr) {
        failed = true;
        return false;
      }
      FillStrokeInfo fs = {};
      if (styleIt->second->nodeType() == NodeType::Fill) {
        fs.fill = static_cast<const Fill*>(styleIt->second);
      } else if (styleIt->second->nodeType() == NodeType::Stroke) {
        fs.stroke = static_cast<const Stroke*>(styleIt->second);
      } else {
        failed = true;
        return false;
      }
      const float styleOpacity = copy.mapOpacity(style.opacity);
      if (!std::isfinite(styleOpacity)) {
        failed = true;
        return false;
      }
      const size_t begin = accumulator.size();
      for (const auto& binding : style.bindings) {
        const auto instanceIt = baseInstanceIndices->find(binding.instanceId);
        if (instanceIt == baseInstanceIndices->end() || instanceIt->second >= geometries.size()) {
          failed = true;
          return false;
        }
        const auto& geometryEntry = geometries[instanceIt->second];
        const auto recordIt = builder->geometriesById.find(geometryEntry.geometryId);
        if (recordIt == builder->geometriesById.end() || recordIt->second.element == nullptr) {
          failed = true;
          return false;
        }
        const auto& record = recordIt->second;
        const auto finalMatrix = copy.mapMatrix(binding.finalMatrix);
        if (!SharedVectorIsFiniteVectorMatrix(finalMatrix) ||
            !SharedVectorIsFiniteVectorMatrix(binding.bindingMatrix)) {
          failed = true;
          return false;
        }
        AccumulatedGeometry entry = {};
        entry.source = record.source;
        entry.sources = record.sources;
        entry.glyphStyles = record.glyphStyles;
        entry.glyphTransforms = record.glyphTransforms;
        entry.appliedTextModifiers = record.appliedTextModifiers;
        entry.textModifierApplied = record.textModifierApplied;
        entry.textPathApplied = record.textPathApplied;
        entry.transform = SharedVectorFromVectorMatrix(finalMatrix);
        entry.alpha = record.alpha;
        entry.outerAlpha = outerAlpha;
        if (!builder->BuildCopies(copy, geometryEntry.copies, &entry.copies)) {
          failed = true;
          return false;
        }
        if (record.element->nodeType() == NodeType::Text) {
          entry.bindingTransform = entry.transform;
          entry.paintLengthScale = 1.0f;
          entry.element = record.element;
          accumulator.push_back(std::move(entry));
          continue;
        }
        const auto* cached = builder->CachedPath(geometryEntry.geometryId, geometryEntry.trims);
        if (cached == nullptr || cached->failed) {
          failed = true;
          return false;
        }
        if (cached->path.isEmpty()) {
          continue;
        }
        const auto elementType = record.element->nodeType();
        const bool nativeShape =
            !builder->hasTrimModifier && geometryEntry.trims.empty() && !geometryEntry.dropped &&
            (elementType == NodeType::Rectangle || elementType == NodeType::Ellipse ||
             elementType == NodeType::Path) &&
            !SharedVectorShapeIsReversed(record.element);
        if (nativeShape) {
          entry.element = record.element;
        } else {
          SharedVectorRecipeKey recipeKey = {};
          recipeKey.geometryId = geometryEntry.geometryId;
          recipeKey.trims = geometryEntry.trims;
          const auto cacheIt = convertedPathCache->find(recipeKey);
          if (cacheIt == convertedPathCache->end() || cacheIt->second.path == nullptr) {
            failed = true;
            return false;
          }
          entry.element = cacheIt->second.path;
        }
        SharedVectorPaintSpace paintSpace = {};
        if (!SharedVectorResolvePaintSpace(binding.bindingMatrix, &paintSpace)) {
          failed = true;
          return false;
        }
        entry.bindingTransform = paintSpace.transform;
        entry.paintLengthScale = paintSpace.lengthResolved ? paintSpace.lengthScale : 1.0f;
        accumulator.push_back(std::move(entry));
      }
      const size_t end = accumulator.size();
      if (begin == end) {
        continue;
      }
      PendingOutput pending = {};
      pending.fs = fs;
      pending.begin = begin;
      pending.end = end;
      pending.alpha = styleOpacity;
      pending.paintGroupStepCount = 0;
      pendingOutputs.push_back(pending);
    }
    if (failed) {
      return false;
    }
    emitter->_pendingOutputs = std::move(pendingOutputs);
    emitter->flushPendingOutputs(*out, accumulator);
    if (emitter->failed()) {
      failed = true;
      return false;
    }
    return !failed;
  }
};

std::vector<Element*> SVGDocumentEmitter::resolveElements(const std::vector<Element*>& elements) {
  if (_resolver == nullptr) {
    return elements;
  }
  if (_animator != nullptr && _animator->plan() != nullptr && _document != nullptr) {
    for (const auto& node : _document->nodes) {
      if (node == nullptr || node->nodeType() != NodeType::Repeater) {
        continue;
      }
      const auto* repeater = static_cast<const Repeater*>(node.get());
      float maxCopies = _animator->plan()->MaxRepeaterCopies(_instancePath, repeater);
      if (maxCopies >= 0.0f && maxCopies > repeater->copies) {
        _resolver->setRepeaterCopiesOverride(repeater, maxCopies);
      }
    }
  }
  auto resolved = _resolver->resolve(elements);
  if (_resolver->status() == ResolveStatus::Failed) {
    report(
        "modifier resolution exceeded maxGeneratedElements or its geometry quota; the layer "
        "has no complete vector output.",
        "budget-exceeded", SVGDiagnosticAction::Rejected);
    return {};
  }
  return resolved;
}

void SVGDocumentEmitter::reportSharedVectorScopeFailure() {
  report(
      "modifier resolution exceeded maxGeneratedElements or its geometry quota; the layer "
      "has no complete vector output.",
      "budget-exceeded", SVGDiagnosticAction::Rejected);
}

bool SVGDocumentEmitter::writeSharedVectorScope(XMLBuilder& out,
                                                const std::vector<Element*>& elements,
                                                const Matrix& transform, float alpha,
                                                float outerAlpha, LayerPlacement targetPlacement,
                                                bool acceptAnyPlacement) {
  if (failed()) {
    return true;
  }
  if (_resolver == nullptr || _document == nullptr || _clipPathContent || _definitionBody ||
      acceptAnyPlacement || elements.empty()) {
    return false;
  }
  if (!SharedVectorIsFinitePAGXMatrix(transform) || !std::isfinite(alpha) ||
      !std::isfinite(outerAlpha)) {
    return false;
  }
  if (!SharedVectorScopeMatches(elements, _animator)) {
    return false;
  }
  tgfx::vector::VectorBudget budget = {};
  size_t sharedGenerated = budget.maxSlotCount;
  size_t sharedPoints = budget.maxGeometryPointCount;
  if (_budget != nullptr) {
    sharedGenerated = _budget->remaining(SVGBudgetKind::GeneratedElements);
    sharedPoints = _budget->remaining(SVGBudgetKind::GeometryPoints);
  }
  const size_t generatedLimit =
      _budget != nullptr ? std::min(_maxGeneratedElements, sharedGenerated) : _maxGeneratedElements;
  budget.maxSlotCount = std::min({budget.maxSlotCount, _maxGeneratedElements, sharedGenerated});
  budget.maxStyleCount = std::min({budget.maxStyleCount, _maxGeneratedElements, sharedGenerated});
  budget.maxBindingCount =
      std::min({budget.maxBindingCount, _maxGeneratedElements, sharedGenerated});
  budget.maxGeometryPointCount =
      std::min({budget.maxGeometryPointCount, _maxGeneratedElements, sharedPoints});
  tgfx::vector::VectorLayout context(budget);
  SharedVectorScopeBuilder builder = {};
  builder.context = &context;
  builder.animator = _animator;
  builder.document = _document;
  builder.remainingGeneratedElements = generatedLimit;
  builder.remainingGeneratedSegments = generatedLimit;
  builder.targetPlacement = targetPlacement;
  builder.currentAlpha = alpha;
  builder.currentMatrix = transform;
  if (!builder.BuildElements(elements, 0)) {
    if (!builder.failed && builder.unsupported) {
      return false;
    }
    reportSharedVectorScopeFailure();
    return true;
  }
  tgfx::vector::VectorLayoutResult result =
      context.finish(SharedVectorToVectorMatrix(transform), alpha);
  if (!result.ok()) {
    if (!builder.failed && builder.unsupported) {
      return false;
    }
    reportSharedVectorScopeFailure();
    return true;
  }
  std::unordered_map<uint64_t, size_t> baseInstanceIndices = {};
  baseInstanceIndices.reserve(result.geometries.size());
  for (size_t index = 0; index < result.geometries.size(); ++index) {
    baseInstanceIndices[result.geometries[index].instanceId] = index;
  }
  std::map<SharedVectorRecipeKey, SharedVectorPathCache> convertedPathCache = {};
  std::shared_ptr<PAGXDocument> storage = nullptr;
  SharedVectorCopyCountHost countHost = {};
  countHost.builder = &builder;
  countHost.baseInstanceIndices = &baseInstanceIndices;
  countHost.convertedPathCache = &convertedPathCache;
  countHost.storage = &storage;
  if (!tgfx::vector::VisitVectorLayoutResult(result, &countHost)) {
    if (!countHost.failed && countHost.unsupported) {
      return false;
    }
    reportSharedVectorScopeFailure();
    return true;
  }
  size_t generatedCount = 0;
  if (!SharedVectorCheckedAdd(countHost.totalGeometries, countHost.totalStyles, &generatedCount) ||
      !SharedVectorCheckedAdd(generatedCount, builder.generatedExtras, &generatedCount) ||
      generatedCount > _maxGeneratedElements) {
    reportSharedVectorScopeFailure();
    return true;
  }
  if (_budget != nullptr && !_budget->consume(SVGBudgetKind::GeneratedElements, generatedCount)) {
    reportSharedVectorScopeFailure();
    return true;
  }
  std::unique_ptr<AllocationReservation> workingReservation = nullptr;
  if (_budget != nullptr) {
    size_t accumulatorBytes = 0;
    size_t pendingBytes = 0;
    size_t workingBytes = 0;
    // These buffers are rebuilt and released for each copy. Generated output and geometry points
    // are still charged across all copies.
    if (!SharedVectorCheckedMul(countHost.maxCopyBindings, sizeof(AccumulatedGeometry),
                                &accumulatorBytes) ||
        !SharedVectorCheckedMul(countHost.maxCopyStyles, sizeof(PendingOutput), &pendingBytes) ||
        !SharedVectorCheckedAdd(accumulatorBytes, pendingBytes, &workingBytes)) {
      reportSharedVectorScopeFailure();
      return true;
    }
    workingReservation =
        std::make_unique<AllocationReservation>(_budget, AllocationKind::WorkingBytes);
    if (!workingReservation->grow(workingBytes)) {
      reportSharedVectorScopeFailure();
      return true;
    }
  }
  if (_budget != nullptr &&
      !_budget->consume(SVGBudgetKind::GeometryPoints, countHost.totalPoints)) {
    reportSharedVectorScopeFailure();
    return true;
  }
  auto savedOutputs = std::move(_pendingOutputs);
  _pendingOutputs.clear();
  auto savedGroupSteps = std::move(_groupSteps);
  _groupSteps.clear();
  auto xmlBudget = out.budget();
  XMLBuilder staged(true, _indentSpaces, 0, 4096, xmlBudget);
  SharedVectorCopyEmitHost emitHost = {};
  emitHost.emitter = this;
  emitHost.maxCopyBindings = countHost.maxCopyBindings;
  emitHost.builder = &builder;
  emitHost.baseInstanceIndices = &baseInstanceIndices;
  emitHost.convertedPathCache = &convertedPathCache;
  emitHost.out = &staged;
  emitHost.outerAlpha = outerAlpha;
  const bool emitted = tgfx::vector::VisitVectorLayoutResult(result, &emitHost);
  _pendingOutputs = std::move(savedOutputs);
  _groupSteps = std::move(savedGroupSteps);
  if (!emitted || emitHost.failed) {
    if (!failed()) {
      report("shared vector layout emission failed.", "unsupported-feature",
             SVGDiagnosticAction::Rejected);
    } else if (!_rejected && budgetFailed()) {
      reportSharedVectorScopeFailure();
    }
    return true;
  }
  if (failed()) {
    if (!_rejected && budgetFailed()) {
      reportSharedVectorScopeFailure();
    }
    return true;
  }
  if (staged.failed()) {
    reportSharedVectorScopeFailure();
    return true;
  }
  std::string body = staged.release();
  if (!body.empty()) {
    out.writeRawLine(body);
    if (out.failed() || failed()) {
      if (!_rejected) {
        reportSharedVectorScopeFailure();
      }
      return true;
    }
  }
  return true;
}

void SVGDocumentEmitter::writeElements(XMLBuilder& out, const std::vector<Element*>& elements,
                                       const Matrix& transform, float alpha, float outerAlpha,
                                       const TextBox* parentTextBox, LayerPlacement targetPlacement,
                                       bool acceptAnyPlacement) {
  if (failed()) {
    return;
  }
  if (writeSharedVectorScope(out, elements, transform, alpha, outerAlpha, targetPlacement,
                             acceptAnyPlacement)) {
    return;
  }
  const std::vector<Element*> walked = resolveElements(elements);
  if (failed()) {
    return;
  }
  std::vector<AccumulatedGeometry> accumulator = {};
  accumulator.reserve(walked.size());
  auto savedOutputs = std::move(_pendingOutputs);
  _pendingOutputs.clear();
  auto savedGroupSteps = std::move(_groupSteps);
  _groupSteps.clear();
  ScopeEntryHost scopeHost = {};
  const auto frame =
      tgfx::evaluation::OpenVectorScopeFrame(&scopeHost, accumulator, transform, alpha);
  processVectorScope(out, walked, frame, outerAlpha, parentTextBox, accumulator, targetPlacement,
                     acceptAnyPlacement);
  flushPendingOutputs(out, accumulator);
  _pendingOutputs = std::move(savedOutputs);
  _groupSteps = std::move(savedGroupSteps);
}

tgfx::evaluation::VectorScopeRole SVGDocumentEmitter::ScopeEntryHost::scopeRole(
    const AccumulatedGeometry& entry) const {
  if (entry.element == nullptr) {
    return tgfx::evaluation::VectorScopeRole::Other;
  }
  switch (entry.element->nodeType()) {
    case NodeType::Text:
      return tgfx::evaluation::VectorScopeRole::Text;
    case NodeType::Rectangle:
    case NodeType::Ellipse:
    case NodeType::Path:
      return tgfx::evaluation::VectorScopeRole::Shape;
    default:
      return tgfx::evaluation::VectorScopeRole::Other;
  }
}

bool SVGDocumentEmitter::ScopeTextCollector::visit(size_t index, const AccumulatedGeometry&) {
  indices.push_back(index);
  return true;
}

void SVGDocumentEmitter::processVectorScope(XMLBuilder& out, const std::vector<Element*>& elements,
                                            const ScopeFrame& frame, float outerAlpha,
                                            const TextBox* parentTextBox,
                                            std::vector<AccumulatedGeometry>& accumulator,
                                            LayerPlacement targetPlacement,
                                            bool acceptAnyPlacement) {
  ScopeEntryHost scopeHost = {};
  const TextBox* localTextBox = FindModifierTextBox(elements);
  if (localTextBox == nullptr) {
    localTextBox = parentTextBox;
  }
  for (auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    auto type = element->nodeType();
    switch (type) {
      case NodeType::Fill:
      case NodeType::Stroke: {
        FillStrokeInfo painterFs = {};
        LayerPlacement painterPlacement = LayerPlacement::Background;
        if (type == NodeType::Fill) {
          auto* fill = static_cast<const Fill*>(element);
          painterFs.fill = fill;
          painterPlacement = fill->placement;
        } else {
          auto* stroke = static_cast<const Stroke*>(element);
          painterFs.stroke = stroke;
          painterPlacement = stroke->placement;
        }
        if (!acceptAnyPlacement && painterPlacement != targetPlacement) {
          break;
        }
        const auto capture =
            tgfx::evaluation::CaptureVectorScope(accumulator, frame.begin, frame.alpha, &scopeHost);
        if (capture.empty()) {
          break;
        }
        PendingOutput pending = {};
        pending.fs = painterFs;
        pending.begin = capture.begin;
        pending.end = capture.end;
        pending.alpha = capture.alpha;
        pending.paintGroupStepCount = _groupSteps.size();
        _pendingOutputs.push_back(std::move(pending));
        break;
      }
      case NodeType::Rectangle:
      case NodeType::Ellipse:
      case NodeType::Path:
      case NodeType::Text: {
        AccumulatedGeometry entry = {};
        entry.element = element;
        if (_resolver != nullptr) {
          entry.source = _resolver->sourceOf(element);
          entry.sources = _resolver->sourcesOf(element);
        }
        if (entry.sources.empty()) {
          entry.source = element;
          entry.sources.push_back(element);
        } else if (entry.source == nullptr && entry.sources.size() == 1) {
          entry.source = entry.sources.front();
        }
        entry.transform = frame.matrix;
        entry.bindingTransform = frame.matrix;
        entry.alpha = frame.alpha;
        entry.outerAlpha = outerAlpha;
        entry.textBox = localTextBox;
        entry.copies = _activeCopies;
        entry.groupSteps = _groupSteps;
        accumulator.push_back(std::move(entry));
        break;
      }
      case NodeType::TextBox: {
        auto* box = static_cast<const TextBox*>(element);
        if (box->elements.empty()) {
          break;
        }
        const Element* authored = _resolver == nullptr ? nullptr : _resolver->sourceOf(element);
        const Group* stepGroup = authored != nullptr && (authored->nodeType() == NodeType::Group ||
                                                         authored->nodeType() == NodeType::TextBox)
                                     ? static_cast<const Group*>(authored)
                                     : box;
        SVGGroupTransformStep step = {};
        step.group = stepGroup;
        step.prefix = frame.matrix;
        _groupSteps.push_back(step);
        const auto boxFrame = tgfx::evaluation::EnterVectorChildScope(
            &scopeHost, accumulator, frame, BuildGroupMatrix(box), box->alpha);
        processVectorScope(out, box->elements, boxFrame, outerAlpha, box, accumulator,
                           targetPlacement, acceptAnyPlacement);
        _groupSteps.pop_back();
        break;
      }
      case NodeType::TextModifier: {
        auto* modifier = static_cast<const TextModifier*>(element);
        ScopeTextCollector collector = {};
        tgfx::evaluation::VisitVectorScopeSlots(accumulator, frame.begin,
                                                tgfx::evaluation::VectorScopeSelection::TextOnly,
                                                &scopeHost, &collector);
        size_t totalGlyphs = 0;
        bool validGlyphCounts = true;
        for (const auto index : collector.indices) {
          auto* accumulated = accumulator[index].element;
          size_t count = 0;
          if (!ResolveTextGlyphCount(static_cast<const Text*>(accumulated), &count) ||
              count > std::numeric_limits<size_t>::max() - totalGlyphs) {
            validGlyphCounts = false;
            break;
          }
          totalGlyphs += count;
        }
        if (!validGlyphCounts) {
          break;
        }
        size_t baseIndex = 0;
        for (const auto index : collector.indices) {
          auto& entry = accumulator[index];
          auto* text = static_cast<const Text*>(entry.element);
          size_t count = 0;
          if (!ResolveTextGlyphCount(text, &count)) {
            break;
          }
          if (entry.glyphStyles.size() != count) {
            entry.glyphStyles.resize(count);
          }
          ApplyTextModifierPaint(*modifier, baseIndex, totalGlyphs, &entry.glyphStyles);
          entry.textModifierApplied = true;
          entry.appliedTextModifiers.push_back(modifier);
          baseIndex += count;
        }
        break;
      }
      case NodeType::TextPath: {
        auto* textPath = static_cast<const TextPath*>(element);
        struct ScopeGlyphs {
          size_t entryIndex = 0;
          Point origin = {};
          std::vector<GlyphPlacement> placements = {};
        };
        ScopeTextCollector collector = {};
        tgfx::evaluation::VisitVectorScopeSlots(accumulator, frame.begin,
                                                tgfx::evaluation::VectorScopeSelection::TextOnly,
                                                &scopeHost, &collector);
        std::vector<ScopeGlyphs> scopeGlyphs = {};
        std::vector<TextPathGlyphInput> inputs = {};
        Matrix frameInverse = {};
        const bool frameInvertible = TryInvertAffineMatrix(frame.matrix, &frameInverse);
        bool usable = true;
        for (const auto index : collector.indices) {
          if (!usable) {
            break;
          }
          auto& entry = accumulator[index];
          entry.textPathApplied = true;
          Matrix entryInverse = {};
          if (!frameInvertible || !TryInvertAffineMatrix(entry.transform, &entryInverse)) {
            report("TextPath '" + ReportName(textPath) +
                       "' spans a singular Text transform; the glyphs are left unplaced.",
                   "text-path-singular",
                   (_rejectUnsupported || _bakeUnsupported) ? SVGDiagnosticAction::Rejected
                                                            : SVGDiagnosticAction::Dropped,
                   textPath);
            usable = false;
            break;
          }
          const bool sameScope = entry.transform == frame.matrix;
          const Matrix relative = sameScope ? Matrix{} : frameInverse * entry.transform;
          const Matrix inverseRelative = sameScope ? Matrix{} : entryInverse * frame.matrix;
          auto* text = static_cast<const Text*>(entry.element);
          auto origin = text->renderPosition();
          if (entry.textBox != nullptr) {
            origin.x += entry.textBox->padding.left;
            origin.y += entry.textBox->padding.top;
          }
          // Path sampling stays in the TextPath scope: strip frame.matrix from the text parent and
          // keep the text origin in the parent matrix, as TGFX does for Text::position.
          const Matrix parentTransform = relative * Matrix::Translate(origin.x, origin.y);
          const Matrix inverseParentTransform =
              Matrix::Translate(-origin.x, -origin.y) * inverseRelative;
          const Matrix toGlyphLocal = Matrix::Translate(-origin.x, -origin.y);
          ScopeGlyphs glyphs = {};
          glyphs.entryIndex = index;
          glyphs.origin = origin;
          glyphs.placements =
              ComputeGlyphPlacements(*text, origin.x, origin.y, entry.glyphTransforms);
          for (const auto& placement : glyphs.placements) {
            inputs.push_back({toGlyphLocal * placement.transform, placement.anchor,
                              placement.advance, parentTransform, inverseParentTransform});
          }
          scopeGlyphs.push_back(std::move(glyphs));
        }
        std::vector<Matrix> outputs = {};
        if (usable && !inputs.empty() && ApplyTextPathToGlyphs(*textPath, inputs, &outputs) &&
            outputs.size() == inputs.size()) {
          size_t cursor = 0;
          for (auto& glyphs : scopeGlyphs) {
            auto& entry = accumulator[glyphs.entryIndex];
            auto* text = static_cast<const Text*>(entry.element);
            entry.glyphTransforms.resize(TextGlyphCount(*text));
            // Shared placement cancels the parent transform, including the origin translation.
            const Matrix toEntryLocal = Matrix::Translate(glyphs.origin.x, glyphs.origin.y);
            for (const auto& placement : glyphs.placements) {
              auto& transform = entry.glyphTransforms[placement.glyphIndex];
              transform.transform = toEntryLocal * outputs[cursor++];
              transform.valid = true;
            }
          }
        }
        break;
      }
      case NodeType::Group: {
        auto* group = static_cast<const Group*>(element);
        const Repeater* copyRepeater = nullptr;
        size_t copyIndex = 0;
        const bool isCopy =
            _resolver != nullptr && _resolver->repeaterCopyOf(group, &copyRepeater, &copyIndex);
        bool animatedCopyAlpha = isCopy && _animator != nullptr && copyRepeater != nullptr &&
                                 _animator->HasRepeaterCopiesAnimates(copyRepeater);
        const float groupAlpha = animatedCopyAlpha ? 1.0f : group->alpha;
        const Element* authored =
            isCopy || _resolver == nullptr ? nullptr : _resolver->sourceOf(element);
        const Group* stepGroup = authored != nullptr && (authored->nodeType() == NodeType::Group ||
                                                         authored->nodeType() == NodeType::TextBox)
                                     ? static_cast<const Group*>(authored)
                                     : group;
        SVGGroupTransformStep step = {};
        step.group = stepGroup;
        step.prefix = frame.matrix;
        if (isCopy) {
          step.repeater = copyRepeater;
          step.copyIndex = copyIndex;
          _activeCopies.push_back({copyRepeater, copyIndex});
        }
        _groupSteps.push_back(step);
        const auto groupFrame = tgfx::evaluation::EnterVectorChildScope(
            &scopeHost, accumulator, frame, BuildGroupMatrix(group), groupAlpha);
        processVectorScope(out, group->elements, groupFrame, outerAlpha, localTextBox, accumulator,
                           targetPlacement, acceptAnyPlacement);
        _groupSteps.pop_back();
        if (isCopy) {
          _activeCopies.pop_back();
        }
        break;
      }
      default:
        break;
    }
  }
}

bool SVGDocumentEmitter::canMergeOutlineText(const AccumulatedGeometry& entry,
                                             const FillStrokeInfo& fs) const {
  if (!_outlineTextAsLayer || _textMode != SVGTextExportMode::Fidelity || fs.stroke != nullptr ||
      fs.fill == nullptr || fs.fill->color == nullptr ||
      fs.fill->color->nodeType() != NodeType::SolidColor || entry.element == nullptr ||
      entry.element->nodeType() != NodeType::Text) {
    return false;
  }
  const auto* solid = static_cast<const SolidColor*>(fs.fill->color);
  // The merged compound path writes one nonzero sRGB fill without blend style, so other paints
  // stay per-glyph.
  if (solid->color.alpha < 1.0f || fs.fill->alpha < 1.0f ||
      solid->color.colorSpace != ColorSpace::SRGB || fs.fill->blendMode != BlendMode::Normal ||
      fs.fill->fillRule != FillRule::Winding) {
    return false;
  }
  if (HasGlyphPaintOverrides(entry.glyphStyles)) {
    return false;
  }
  const auto* text = static_cast<const Text*>(entry.element);
  if (_animator != nullptr && _animator->HasTextContentAnimates(text)) {
    return false;
  }
  return true;
}

void SVGDocumentEmitter::writeMergedOutlineText(
    XMLBuilder& out, const std::vector<const AccumulatedGeometry*>& entries,
    const FillStrokeInfo& fs, float alpha) {
  if (entries.empty() || fs.fill == nullptr) {
    return;
  }
  tgfx::Path combined = {};
  for (const auto* entry : entries) {
    if (entry == nullptr || entry->element == nullptr ||
        entry->element->nodeType() != NodeType::Text) {
      continue;
    }
    const auto* text = static_cast<const Text*>(entry->element);
    if (_animator != nullptr && _animator->HasTextContentAnimates(text)) {
      continue;
    }
    auto renderPos = text->renderPosition();
    if (!text->glyphRuns.empty() && entry->textBox != nullptr) {
      renderPos.x += entry->textBox->padding.left;
      renderPos.y += entry->textBox->padding.top;
    }
    std::vector<GlyphDrawItem> items = {};
    RuntimeGlyphItems runtimeItems = {};
    if (text->glyphRuns.empty()) {
      const auto* layoutRuns = LayerBuilder::GetLayoutGlyphRuns(text);
      if (layoutRuns == nullptr || layoutRuns->empty() ||
          !BuildLayoutGlyphDrawItems(*layoutRuns, renderPos.x, renderPos.y, entry->glyphTransforms,
                                     &runtimeItems)) {
        continue;
      }
      items = runtimeItems.items;
    } else {
      items = ComputeGlyphDrawItems(*text, renderPos.x, renderPos.y, entry->glyphTransforms);
    }
    for (const auto& item : items) {
      if (item.pathData == nullptr || item.pathData->isEmpty()) {
        continue;
      }
      tgfx::Path glyphPath = ToTGFX(*item.pathData);
      Matrix transform = _baseTransform * entry->transform * item.transform;
      glyphPath.transform(ToTGFX(transform));
      combined.addPath(glyphPath, tgfx::PathOp::Append);
    }
  }
  if (combined.isEmpty()) {
    return;
  }
  std::string data = {};
  if (!TGFXPathToSVGString(combined, &data, 200000, 0.01f) || data.empty()) {
    return;
  }
  auto* savedEntry = _currentEntry;
  _currentEntry = entries.front();
  out.openElement("path");
  applyElementIdentity(out, _currentEntry->source, fs);
  out.addAttribute("d", data);
  out.addAttribute("fill-rule", "nonzero");
  out.addAttribute("fill", ColorToSVGString(static_cast<const SolidColor*>(fs.fill->color)->color));
  out.addAttribute("fill-opacity", CssFloatToString(std::clamp(alpha, 0.0f, 1.0f)));
  out.addAttribute("stroke", "none");
  out.closeElementSelfClosing();
  _currentEntry = savedEntry;
}

bool SVGDocumentEmitter::canMergeNativeTextFillStroke(
    const std::vector<PendingOutput>& outputs, size_t index,
    const std::vector<AccumulatedGeometry>& accumulator) const {
  if (index + 1 >= outputs.size()) {
    return false;
  }
  const auto& fillPending = outputs[index];
  const auto& strokePending = outputs[index + 1];
  if (fillPending.fs.fill == nullptr || fillPending.fs.stroke != nullptr ||
      strokePending.fs.fill != nullptr || strokePending.fs.stroke == nullptr) {
    return false;
  }
  if (fillPending.begin != strokePending.begin || fillPending.end != strokePending.end ||
      fillPending.begin + 1 != fillPending.end || fillPending.begin >= accumulator.size()) {
    return false;
  }
  if (fillPending.alpha != strokePending.alpha) {
    return false;
  }
  if (fillPending.fs.fill->blendMode != BlendMode::Normal ||
      strokePending.fs.stroke->blendMode != BlendMode::Normal) {
    return false;
  }
  if (_animator == nullptr) {
    return true;
  }
  if (_animator->HasPainterAnimates(fillPending.fs.fill, strokePending.fs.stroke)) {
    return false;
  }
  const auto& steps = accumulator[fillPending.begin].groupSteps;
  const size_t fillStepCount = std::min(fillPending.paintGroupStepCount, steps.size());
  const size_t strokeStepCount = std::min(strokePending.paintGroupStepCount, steps.size());
  if (_animator->HasElementOpacityAnimates(steps.data(), fillStepCount) ||
      _animator->HasElementOpacityAnimates(steps.data(), strokeStepCount)) {
    return false;
  }
  return true;
}

bool SVGDocumentEmitter::fillPendingNeedsGlyphOutline(
    const std::vector<PendingOutput>& outputs, size_t index,
    const std::vector<AccumulatedGeometry>& accumulator) const {
  if (index + 1 >= outputs.size()) {
    return false;
  }
  const auto& fillPending = outputs[index];
  const auto& strokePending = outputs[index + 1];
  if (fillPending.fs.fill == nullptr || fillPending.fs.stroke != nullptr ||
      strokePending.fs.fill != nullptr || strokePending.fs.stroke == nullptr) {
    return false;
  }
  if (fillPending.begin + 1 != fillPending.end || fillPending.begin >= accumulator.size() ||
      fillPending.begin != strokePending.begin || fillPending.end != strokePending.end) {
    return false;
  }
  const auto& entry = accumulator[fillPending.begin];
  if (entry.element == nullptr || entry.element->nodeType() != NodeType::Text) {
    return false;
  }
  return GlyphStrokeNeedsOutline(strokePending.fs, _animator);
}

void SVGDocumentEmitter::flushPendingOutputs(XMLBuilder& out,
                                             const std::vector<AccumulatedGeometry>& accumulator) {
  if (_pendingOutputs.empty()) {
    return;
  }
  auto outputs = std::move(_pendingOutputs);
  _pendingOutputs.clear();
  for (size_t outputIndex = 0; outputIndex < outputs.size(); ++outputIndex) {
    const auto& pending = outputs[outputIndex];
    if (pending.begin >= accumulator.size() || pending.begin >= pending.end) {
      continue;
    }
    const bool forceGlyphOutline = fillPendingNeedsGlyphOutline(outputs, outputIndex, accumulator);
    const bool nativeTextCapture =
        pending.begin + 1 == pending.end && pending.end <= accumulator.size() &&
        _textMode == SVGTextExportMode::Native && accumulator[pending.begin].element != nullptr &&
        accumulator[pending.begin].element->nodeType() == NodeType::Text &&
        !HasGlyphPaintOverrides(accumulator[pending.begin].glyphStyles);
    if (nativeTextCapture) {
      if (canMergeNativeTextFillStroke(outputs, outputIndex, accumulator)) {
        FillStrokeInfo merged = pending.fs;
        merged.stroke = outputs[outputIndex + 1].fs.stroke;
        emitGeometryWithFs(out, accumulator[pending.begin], merged, pending.alpha,
                           pending.paintGroupStepCount, forceGlyphOutline);
        ++outputIndex;
        continue;
      }
      emitGeometryWithFs(out, accumulator[pending.begin], pending.fs, pending.alpha,
                         pending.paintGroupStepCount, forceGlyphOutline);
      continue;
    }
    size_t i = pending.begin;
    while (i < pending.end && i < accumulator.size()) {
      if (canMergeOutlineText(accumulator[i], pending.fs)) {
        std::vector<const AccumulatedGeometry*> batch = {};
        size_t next = i;
        while (next < pending.end && next < accumulator.size() &&
               canMergeOutlineText(accumulator[next], pending.fs)) {
          batch.push_back(&accumulator[next]);
          ++next;
        }
        writeMergedOutlineText(out, batch, pending.fs, pending.alpha);
        i = next;
        continue;
      }
      emitGeometryWithFs(out, accumulator[i], pending.fs, pending.alpha,
                         pending.paintGroupStepCount, forceGlyphOutline);
      ++i;
    }
  }
}

std::string SVGDocumentEmitter::elementSlotPath(const Element* element) const {
  if (_layerContents == nullptr || element == nullptr) {
    return {};
  }
  return ElementPathFor(*_layerContents, element, "");
}

void SVGDocumentEmitter::applyElementIdentity(XMLBuilder& out, const Element* source,
                                              const FillStrokeInfo& fs, size_t glyphOrdinal,
                                              bool glyphOverlay) {
  if (!_definitionBody && _foldedIdPending && !_foldedLayerId.empty()) {
    out.addAttribute("id", _foldedLayerId);
    _foldedIdPending = false;
  }
  if (!_includeProvenance || _currentEntry == nullptr) {
    return;
  }
  const Element* resolvedSource = source != nullptr ? source : _currentEntry->source;
  const Element* painter = fs.fill != nullptr ? static_cast<const Element*>(fs.fill)
                                              : static_cast<const Element*>(fs.stroke);
  std::string sourcePath = elementSlotPath(resolvedSource);
  if (sourcePath.empty() && !_currentEntry->sources.empty()) {
    sourcePath = elementSlotPath(_currentEntry->sources.front());
  }
  std::string painterPath = elementSlotPath(painter);
  if (sourcePath.empty() || painterPath.empty()) {
    return;
  }
  if (_layerPath.empty()) {
    return;
  }
  SVGDocumentDrawIdentityParts parts = {};
  parts.layerPath = _layerPath;
  parts.sourcePath = sourcePath;
  parts.painterPath = painterPath;
  for (const auto* current : _currentEntry->sources) {
    std::string path = elementSlotPath(current);
    if (path.empty()) {
      continue;
    }
    bool duplicate = false;
    for (const auto& origin : parts.origins) {
      duplicate = duplicate || origin.path == path;
    }
    if (duplicate) {
      continue;
    }
    SVGDocumentProvenanceOriginRef origin = {};
    origin.path = std::move(path);
    parts.origins.push_back(std::move(origin));
  }
  if (parts.origins.empty()) {
    SVGDocumentProvenanceOriginRef origin = {};
    origin.path = sourcePath;
    parts.origins.push_back(std::move(origin));
  }
  for (const auto& copy : _currentEntry->copies) {
    SVGDocumentProvenanceCopyRef repeat = {};
    repeat.path = elementSlotPath(copy.repeater);
    repeat.copyIndex = copy.copyIndex;
    if (!repeat.path.empty()) {
      parts.repeats.push_back(std::move(repeat));
    }
  }
  parts.glyphOrdinal = glyphOrdinal;
  parts.overlay = glyphOverlay;
  out.addAttribute("data-pagx-draw-id", FormatSVGDocumentDrawIdentity(parts));
  out.addRequiredAttribute("data-glyph", static_cast<int>(glyphOrdinal));
  out.addAttribute("data-role", glyphOverlay ? "overlay" : "base");
  out.addRequiredAttribute("data-origins", static_cast<int>(parts.origins.size()));
  if (!_currentEntry->copies.empty()) {
    std::string copies = {};
    for (const auto& copy : _currentEntry->copies) {
      if (!copies.empty()) {
        copies += '/';
      }
      copies += std::to_string(copy.copyIndex);
    }
    out.addRequiredAttribute("data-copies", copies);
  }
}

bool SVGDocumentEmitter::prepareGroupTransformAnimation(XMLBuilder& out,
                                                        const AccumulatedGeometry& entry) {
  _currentGroupPlan = {};
  _currentGroupHostIds.clear();
  _currentGroupHosted = false;
  _currentGroupTransformActive = false;
  _currentGroupTransformWritten = false;
  if (_animator == nullptr || entry.groupSteps.empty() ||
      !_animator->HasElementTransformAnimates(entry.groupSteps.data(), entry.groupSteps.size())) {
    return true;
  }
  if (!_animator->BuildElementTransformPlan(entry.groupSteps.data(), entry.groupSteps.size(),
                                            entry.transform, &_currentGroupPlan)) {
    report("group transform animation cannot be represented by the animation writer.",
           "animation-rejected",
           _rejectUnsupported ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Dropped,
           entry.source);
    return false;
  }
  if (_currentGroupPlan.parts.empty()) {
    return true;
  }
  _currentGroupTransformActive = true;
  if (_currentGroupPlan.parts.size() > 1) {
    if (_host == nullptr) {
      return false;
    }
    for (size_t index = 0; index < _currentGroupPlan.parts.size(); ++index) {
      _currentGroupHostIds.push_back(_host->generateId("transformHost"));
    }
    Matrix effective = _baseTransform * entry.transform;
    std::string base = MatrixToSVGTransform(effective);
    if (!_animator->OpenTransformHostElements(out, _currentGroupPlan, base, _currentGroupHostIds)) {
      report("group transform hosts could not be opened.", "animation-rejected",
             _rejectUnsupported ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Dropped,
             entry.source);
      return false;
    }
    _currentGroupHosted = true;
  }
  return true;
}

bool SVGDocumentEmitter::writeGroupTransformAnimates(XMLBuilder& out) {
  if (_animator == nullptr || !_currentGroupTransformActive) {
    return true;
  }
  if (_currentGroupHosted) {
    if (_currentGroupTransformWritten) {
      return true;
    }
    _currentGroupTransformWritten = true;
    if (!_animator->WriteTransformHostAnimates(out, _currentGroupPlan, _currentGroupHostIds)) {
      report("group transform host animation failed.", "animation-rejected",
             _rejectUnsupported ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Dropped,
             _currentEntry == nullptr ? nullptr : _currentEntry->source);
      return false;
    }
    return true;
  }
  if (!_animator->WriteElementTransformPlan(out, _currentGroupPlan)) {
    report("group transform animation failed.", "animation-rejected",
           _rejectUnsupported ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Dropped,
           _currentEntry == nullptr ? nullptr : _currentEntry->source);
    return false;
  }
  return true;
}

bool SVGDocumentEmitter::hasPendingElementAnimates(const FillStrokeInfo& fs,
                                                   const Element* shapeSource,
                                                   bool shapeGeometryAnimated) const {
  if (_animator == nullptr || _currentEntry == nullptr) {
    return false;
  }
  if (_currentGroupTransformActive) {
    return true;
  }
  if (shapeGeometryAnimated && shapeSource != nullptr &&
      _animator->HasShapeGeometryAnimates(shapeSource)) {
    return true;
  }
  if (_animator->HasPainterAnimates(fs.fill, fs.stroke)) {
    return true;
  }
  const auto& steps = _currentEntry->groupSteps;
  const size_t stepCount = std::min(_currentPaintGroupStepCount, steps.size());
  if (_animator->HasElementOpacityAnimates(steps.data(), stepCount)) {
    return true;
  }
  for (const auto& copy : _currentEntry->copies) {
    if (copy.repeater != nullptr && _animator->HasRepeaterCopiesAnimates(copy.repeater)) {
      return true;
    }
  }
  return false;
}

bool SVGDocumentEmitter::canHostGroupOpacityOnElement(const AccumulatedGeometry& entry,
                                                      const FillStrokeInfo& fs,
                                                      size_t paintGroupStepCount,
                                                      float* staticOpacity) const {
  if (_animator == nullptr || entry.element == nullptr || fs.fill == nullptr ||
      fs.stroke != nullptr || !entry.copies.empty() || fs.fill->blendMode != BlendMode::Normal) {
    return false;
  }
  const auto type = entry.element->nodeType();
  if (type != NodeType::Rectangle && type != NodeType::Ellipse && type != NodeType::Path) {
    return false;
  }
  const size_t stepCount = std::min(paintGroupStepCount, entry.groupSteps.size());
  if (stepCount == 0 || !_animator->HasElementOpacityAnimates(entry.groupSteps.data(), stepCount) ||
      !_animator->HasPainterOpacityAnimates(fs.fill, nullptr)) {
    return false;
  }
  // Only a single fill layer yields the same product whether group alpha is applied on the element
  // or on its fill paint; adding another group would change blend and overlap composition.
  float product = 1.0f;
  for (size_t index = 0; index < stepCount; ++index) {
    product *= entry.groupSteps[index].group->alpha;
  }
  *staticOpacity = product;
  return true;
}

bool SVGDocumentEmitter::writePendingElementAnimates(XMLBuilder& out, const FillStrokeInfo& fs,
                                                     float alpha, const Element* shapeSource,
                                                     bool shapeGeometryAnimated) {
  if (_animator == nullptr || _currentEntry == nullptr) {
    return true;
  }
  if (!writeGroupTransformAnimates(out)) {
    return false;
  }
  const auto& entry = *_currentEntry;
  const auto& steps = entry.groupSteps;
  const size_t opacityStepCount = std::min(_currentPaintGroupStepCount, steps.size());
  if (_animator->HasElementOpacityAnimates(steps.data(), opacityStepCount)) {
    bool wroteOpacity = false;
    if (_elementGroupOpacityHosted) {
      if (!_animator->WriteElementOpacityAnimates(out, steps.data(), opacityStepCount, 1.0f,
                                                  "opacity")) {
        report("group opacity animation failed.", "animation-rejected",
               _rejectUnsupported ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Dropped,
               entry.source);
        return false;
      }
      wroteOpacity = true;
    } else {
      if (fs.fill != nullptr) {
        float fillColorAlpha = 1.0f;
        if (fs.fill->color != nullptr && fs.fill->color->nodeType() == NodeType::SolidColor) {
          fillColorAlpha = static_cast<const SolidColor*>(fs.fill->color)->color.alpha;
        }
        if (!_animator->WriteElementOpacityAnimates(
                out, steps.data(), opacityStepCount,
                entry.outerAlpha * fs.fill->alpha * fillColorAlpha, "fill-opacity")) {
          report("group opacity animation failed.", "animation-rejected",
                 _rejectUnsupported ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Dropped,
                 entry.source);
          return false;
        }
        wroteOpacity = true;
      }
      if (fs.stroke != nullptr) {
        float strokeColorAlpha = 1.0f;
        if (fs.stroke->color != nullptr && fs.stroke->color->nodeType() == NodeType::SolidColor) {
          strokeColorAlpha = static_cast<const SolidColor*>(fs.stroke->color)->color.alpha;
        }
        if (!_animator->WriteElementOpacityAnimates(
                out, steps.data(), opacityStepCount,
                entry.outerAlpha * fs.stroke->alpha * strokeColorAlpha, "stroke-opacity")) {
          report("group opacity animation failed.", "animation-rejected",
                 _rejectUnsupported ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Dropped,
                 entry.source);
          return false;
        }
        wroteOpacity = true;
      }
    }
    if (!wroteOpacity) {
      if (!_animator->WriteElementOpacityAnimates(out, steps.data(), opacityStepCount,
                                                  entry.outerAlpha, "opacity")) {
        report("group opacity animation failed.", "animation-rejected",
               _rejectUnsupported ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Dropped,
               entry.source);
        return false;
      }
    }
  }
  if (shapeGeometryAnimated && shapeSource != nullptr &&
      _animator->HasShapeGeometryAnimates(shapeSource)) {
    if (!_animator->WriteShapeGeometryAnimates(out, shapeSource,
                                               _animatedAlignedStrokeHost ? nullptr : fs.stroke)) {
      report("shape geometry animation failed.", "animation-rejected",
             _rejectUnsupported ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Dropped,
             shapeSource);
      return false;
    }
  }
  for (const auto& copy : entry.copies) {
    if (copy.repeater == nullptr || !_animator->HasRepeaterCopiesAnimates(copy.repeater)) {
      continue;
    }
    float fillBase = fs.fill == nullptr ? 0.0f : fs.fill->alpha * alpha;
    float strokeBase = fs.stroke == nullptr ? 0.0f : fs.stroke->alpha * alpha;
    if (!_animator->WriteRepeaterCopyOpacityAnimates(out, copy.repeater, copy.copyIndex, fillBase,
                                                     strokeBase, fs.fill != nullptr,
                                                     fs.stroke != nullptr)) {
      report("repeater copy opacity animation failed.", "animation-rejected",
             _rejectUnsupported ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Dropped,
             entry.source);
      return false;
    }
    break;
  }
  if (_animator->HasPainterAnimates(fs.fill, fs.stroke)) {
    if (!_animator->WritePainterAnimates(out, fs.fill, fs.stroke, alpha)) {
      report("painter animation failed.", "animation-rejected",
             _rejectUnsupported ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Dropped,
             entry.source);
      return false;
    }
  }
  return true;
}

void SVGDocumentEmitter::emitGeometryWithFs(XMLBuilder& out, const AccumulatedGeometry& entry,
                                            const FillStrokeInfo& fs, float alpha,
                                            size_t paintGroupStepCount, bool forceGlyphOutline) {
  if (entry.element == nullptr) {
    return;
  }
  FillStrokeInfo localFs = fs;
  if (localFs.textBox == nullptr) {
    localFs.textBox = entry.textBox;
  }
  _currentEntry = &entry;
  const size_t savedPaintGroupStepCount = _currentPaintGroupStepCount;
  _currentPaintGroupStepCount = paintGroupStepCount;
  const Matrix savedPaintSpace = _currentPaintSpace;
  const float savedPaintLengthScale = _paintLengthScale;
  _currentPaintSpace = entry.bindingTransform;
  _paintLengthScale = entry.paintLengthScale;
  _currentShapeGeometryAnimated = false;
  bool hostOpened = false;
  bool textBoxWrapOpened = false;
  size_t textBoxHostCount = 0;
  if (entry.element->nodeType() == NodeType::Text && entry.textBox != nullptr &&
      _animator != nullptr && !entry.groupSteps.empty()) {
    const auto& step = entry.groupSteps.back();
    if (step.group != nullptr && step.group->nodeType() == NodeType::TextBox &&
        _animator->HasElementTransformAnimates(entry.groupSteps.data(), entry.groupSteps.size())) {
      out.openElement("g");
      out.closeElementStart();
      Matrix staticMatrix = BuildGroupMatrix(step.group);
      if (!_animator->WriteWrapTransformHosts(out, step.group, Matrix{}, staticMatrix,
                                              &textBoxHostCount)) {
        report("group transform animation cannot be represented by the animation writer.",
               "animation-rejected",
               _rejectUnsupported ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Dropped,
               entry.source);
        out.closeElement();
        _currentEntry = nullptr;
        _currentPaintGroupStepCount = savedPaintGroupStepCount;
        _currentPaintSpace = savedPaintSpace;
        _paintLengthScale = savedPaintLengthScale;
        return;
      }
      textBoxWrapOpened = true;
    }
  }
  if (!textBoxWrapOpened) {
    if (!prepareGroupTransformAnimation(out, entry)) {
      _currentEntry = nullptr;
      _currentPaintGroupStepCount = savedPaintGroupStepCount;
      _currentPaintSpace = savedPaintSpace;
      _paintLengthScale = savedPaintLengthScale;
      return;
    }
    hostOpened = _currentGroupHosted;
    _suppressElementTransform = _currentGroupHosted;
  } else {
    _suppressElementTransform = false;
  }
  float hostedGroupOpacity = 1.0f;
  const bool hostElementOpacity =
      canHostGroupOpacityOnElement(entry, localFs, paintGroupStepCount, &hostedGroupOpacity);
  const float paintAlpha = hostElementOpacity ? entry.outerAlpha : alpha;
  _elementGroupOpacityHosted = hostElementOpacity;
  _hostedGroupOpacity = hostedGroupOpacity;
  switch (entry.element->nodeType()) {
    case NodeType::Rectangle:
      writeRectangle(out, static_cast<const Rectangle*>(entry.element), localFs, entry.transform,
                     paintAlpha);
      break;
    case NodeType::Ellipse:
      writeEllipse(out, static_cast<const Ellipse*>(entry.element), localFs, entry.transform,
                   paintAlpha);
      break;
    case NodeType::Path:
      writePath(out, static_cast<const Path*>(entry.element), localFs, entry.transform, paintAlpha);
      break;
    case NodeType::Text:
      writeText(out, static_cast<const Text*>(entry.element), localFs, entry.transform, paintAlpha,
                entry.glyphStyles, entry.glyphTransforms, forceGlyphOutline);
      break;
    default:
      break;
  }
  _elementGroupOpacityHosted = false;
  _hostedGroupOpacity = 1.0f;
  if (textBoxWrapOpened) {
    for (size_t index = 0; index < textBoxHostCount; ++index) {
      out.closeElement();
    }
    out.closeElement();
  }
  if (hostOpened) {
    for (size_t index = 0; index < _currentGroupHostIds.size(); ++index) {
      out.closeElement();
    }
  }
  _suppressElementTransform = false;
  _currentShapeGeometryAnimated = false;
  _currentGroupTransformActive = false;
  _currentGroupHosted = false;
  _currentGroupTransformWritten = false;
  _currentEntry = nullptr;
  _currentPaintGroupStepCount = savedPaintGroupStepCount;
  _currentPaintSpace = savedPaintSpace;
  _paintLengthScale = savedPaintLengthScale;
}

void SVGDocumentEmitter::applyPaintColor(XMLBuilder& out, const char* paintAttr,
                                         const ColorSource* color, float painterAlpha,
                                         BlendMode blendMode, const Rect& shapeBounds,
                                         float alphaMultiplier, std::string* p3Style) {
  float alpha = 1.0f;
  std::string paintStr =
      color != nullptr ? getColorSourceRef(color, &alpha, shapeBounds) : "#000000";
  out.addAttribute(paintAttr, paintStr);
  float effectiveAlpha = alpha * painterAlpha * alphaMultiplier;
  std::string opacityAttr = paintAttr;
  opacityAttr += "-opacity";
  if (effectiveAlpha < 1.0f) {
    out.addAttribute(opacityAttr.c_str(), CssFloatToString(effectiveAlpha));
  } else if (std::string(paintAttr) == "fill" && _currentEntry != nullptr &&
             _currentEntry->alpha != 1.0f) {
    out.addAttribute(opacityAttr.c_str(), "1");
  }
  if (p3Style != nullptr) {
    AppendP3ColorStyle(*p3Style, paintAttr, color, paintStr, effectiveAlpha);
    AppendBlendModeStyle(*p3Style, blendMode);
  }
}

void SVGDocumentEmitter::applyFillAttributes(XMLBuilder& out, const Fill* fill,
                                             const Rect& shapeBounds, std::string* p3Style,
                                             float alphaMultiplier) {
  if (fill == nullptr) {
    out.addAttribute("fill", "none");
    return;
  }
  applyPaintColor(out, "fill", fill->color, fill->alpha, fill->blendMode, shapeBounds,
                  alphaMultiplier, p3Style);
  if (fill->fillRule == FillRule::EvenOdd) {
    out.addAttribute(_clipPathContent ? "clip-rule" : "fill-rule", "evenodd");
  }
}

void SVGDocumentEmitter::applyStrokeAttributes(XMLBuilder& out, const Stroke* stroke,
                                               const Rect& shapeBounds, std::string* p3Style,
                                               float alphaMultiplier) {
  if (stroke == nullptr) {
    return;
  }
  if (stroke->width <= 0.0f) {
    out.addAttribute("stroke", "none");
    return;
  }
  const float displayWidth = stroke->width * _strokeWidthScale * _paintLengthScale;
  if (!std::isfinite(displayWidth) || !(displayWidth > 0.0f)) {
    report("stroke alignment plan is invalid.", "stroke-align-invalid",
           SVGDiagnosticAction::Rejected,
           _currentEntry == nullptr ? nullptr : _currentEntry->source);
    return;
  }
  applyPaintColor(out, "stroke", stroke->color, stroke->alpha, stroke->blendMode, shapeBounds,
                  alphaMultiplier, p3Style);
  const auto dash = BuildStrokeDashPattern(stroke);
  if (dash.result == DashPatternResult::Invalid) {
    report("stroke dash pattern is invalid.", "stroke-dash-invalid", SVGDiagnosticAction::Rejected,
           _currentEntry == nullptr ? nullptr : _currentEntry->source);
  } else if (dash.result == DashPatternResult::Pattern && dash.pattern.mode == DashMode::Adaptive) {
    if (_rejectUnsupported || _bakeUnsupported) {
      report("adaptive stroke dash was not materialized.", "stroke-dash-materialize",
             SVGDiagnosticAction::Rejected,
             _currentEntry == nullptr ? nullptr : _currentEntry->source);
    } else {
      report("adaptive stroke dash was not materialized; stroke dropped.",
             "stroke-dash-materialize", SVGDiagnosticAction::Dropped,
             _currentEntry == nullptr ? nullptr : _currentEntry->source);
      out.addAttribute("stroke", "none");
      return;
    }
  }
  ApplyStrokeShapeAttributes(out, stroke, dash.pattern, displayWidth, _paintLengthScale);
}

void SVGDocumentEmitter::applyPainters(XMLBuilder& out, const FillStrokeInfo& fs,
                                       const Rect& shapeBounds, float alpha) {
  auto savedBounds = _gradientUserSpaceBounds;
  if (!shapeBounds.isEmpty()) {
    _gradientUserSpaceBounds = TransformBoundsToLayer(shapeBounds, _currentPaintMatrix);
  }
  std::string p3Style = {};
  applyFillAttributes(out, fs.fill, shapeBounds, &p3Style, alpha);
  applyStrokeAttributes(out, fs.stroke, shapeBounds, &p3Style, alpha);
  if (_elementGroupOpacityHosted && _hostedGroupOpacity != 1.0f) {
    out.addAttribute("opacity", CssFloatToString(_hostedGroupOpacity));
  }
  applyP3Style(out, p3Style);
  _gradientUserSpaceBounds = savedBounds;
}

void SVGDocumentEmitter::applyP3Style(XMLBuilder& out, const std::string& p3Style) {
  if (!p3Style.empty()) {
    out.addAttribute("style", p3Style);
  }
}

void SVGDocumentEmitter::finishShapeElement(XMLBuilder& out, const FillStrokeInfo& fs,
                                            float alpha) {
  const Element* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
  if (!hasPendingElementAnimates(fs, source, _currentShapeGeometryAnimated)) {
    out.closeElementSelfClosing();
    return;
  }
  out.closeElementStart();
  writePendingElementAnimates(out, fs, alpha, source, _currentShapeGeometryAnimated);
  out.closeElement();
}

void SVGDocumentEmitter::writePathShapeElement(XMLBuilder& out, const std::string& data,
                                               const Rect& bounds, const Matrix& m,
                                               const FillStrokeInfo& fs, float alpha) {
  out.openElement("path");
  applyElementIdentity(out, _currentEntry == nullptr ? nullptr : _currentEntry->source, fs);
  std::string transform =
      _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  if (!_currentClipPathId.empty()) {
    out.addAttribute("clip-path", "url(#" + _currentClipPathId + ")");
  }
  if (!_currentMaskId.empty()) {
    out.addAttribute("mask", "url(#" + _currentMaskId + ")");
  }
  out.addAttribute("d", data);
  if (fs.fill == nullptr || fs.fill->fillRule != FillRule::EvenOdd) {
    out.addAttribute(_clipPathContent ? "clip-rule" : "fill-rule", "nonzero");
  }
  _currentPaintMatrix = _baseTransform * _currentPaintSpace;
  applyPainters(out, fs, bounds, alpha);
  finishShapeElement(out, fs, alpha);
}

void SVGDocumentEmitter::writeRectangleElement(XMLBuilder& out, float x, float y, float w, float h,
                                               float roundness, const Matrix& m,
                                               const FillStrokeInfo& fs, float alpha,
                                               bool forcePath, bool reversed) {
  bool emitPath = forcePath || (roundness > 0.0f && !_currentShapeGeometryAnimated);
  if (emitPath) {
    std::string data = {};
    if (SerializeOutlinePath(BuildRectangleOutlinePath(x, y, w, h, roundness, reversed), &data)) {
      writePathShapeElement(out, data, Rect::MakeXYWH(x, y, w, h), m, fs, alpha);
      return;
    }
  }
  std::string transform =
      _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
  out.openElement("rect");
  applyElementIdentity(out, _currentEntry == nullptr ? nullptr : _currentEntry->source, fs);
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  if (!_currentClipPathId.empty()) {
    out.addAttribute("clip-path", "url(#" + _currentClipPathId + ")");
  }
  if (!_currentMaskId.empty()) {
    out.addAttribute("mask", "url(#" + _currentMaskId + ")");
  }
  if (x != 0.0f) {
    out.addAttribute("x", CssFloatToString(x));
  }
  if (y != 0.0f) {
    out.addAttribute("y", CssFloatToString(y));
  }
  out.addRequiredAttribute("width", CssFloatToString(w));
  out.addRequiredAttribute("height", CssFloatToString(h));
  if (roundness > 0) {
    out.addAttribute("rx", CssFloatToString(RoundnessForSVG(roundness, x, y, w, h)));
    out.addAttribute("ry", CssFloatToString(RoundnessForSVG(roundness, x, y, w, h)));
  }
  Rect bounds = Rect::MakeXYWH(x, y, w, h);
  _currentPaintMatrix = _baseTransform * _currentPaintSpace;
  applyPainters(out, fs, bounds, alpha);
  finishShapeElement(out, fs, alpha);
}

void SVGDocumentEmitter::openStrokeTransformHost(XMLBuilder& out, const Matrix& m,
                                                 StrokeTransformHost* host) {
  if (host == nullptr) {
    return;
  }
  host->savedSuppress = _suppressElementTransform;
  host->savedGroupActive = _currentGroupTransformActive;
  host->savedGroupHosted = _currentGroupHosted;
  host->savedGroupTransformWritten = _currentGroupTransformWritten;
  std::string transform =
      _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
  out.openElement("g");
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  out.closeElementStart();
  if (_currentGroupTransformActive) {
    writeGroupTransformAnimates(out);
  }
  _currentGroupTransformActive = false;
  _currentGroupHosted = false;
  _currentGroupTransformWritten = false;
  _suppressElementTransform = true;
  host->wrapped = true;
}

void SVGDocumentEmitter::closeStrokeTransformHost(XMLBuilder& out, StrokeTransformHost* host) {
  if (host == nullptr || !host->wrapped) {
    return;
  }
  _suppressElementTransform = host->savedSuppress;
  _currentGroupTransformActive = host->savedGroupActive;
  _currentGroupHosted = host->savedGroupHosted;
  _currentGroupTransformWritten = host->savedGroupTransformWritten;
  out.closeElement();
  host->wrapped = false;
}

void SVGDocumentEmitter::writeAlignedStrokeBand(XMLBuilder& out, const tgfx::Path& geometry,
                                                const Stroke* stroke, const Matrix& m,
                                                const FillStrokeInfo& fs, float alpha,
                                                const Node* shapeSource) {
  if (stroke == nullptr) {
    return;
  }
  const auto dash = BuildStrokeDashPattern(stroke);
  if (dash.result == DashPatternResult::Invalid) {
    report("stroke dash pattern is invalid.", "stroke-dash-invalid", SVGDiagnosticAction::Rejected,
           _currentEntry == nullptr ? nullptr : _currentEntry->source);
    return;
  }
  tgfx::Path band = {};
  const auto status = BuildAlignedStrokeBand(geometry, stroke, &band);
  if (status == AlignedBandStatus::InvalidDash) {
    report("stroke dash pattern is invalid.", "stroke-dash-invalid", SVGDiagnosticAction::Rejected,
           _currentEntry == nullptr ? nullptr : _currentEntry->source);
    return;
  }
  if (status == AlignedBandStatus::DashMaterializeFailed) {
    if (reportAdaptiveDashMaterializeFailure(
            "stroke dash pattern could not be materialized for an aligned band.",
            _currentEntry == nullptr ? nullptr : _currentEntry->source)) {
      return;
    }
    return;
  }
  if (status == AlignedBandStatus::AlignmentFailed) {
    report("stroke alignment plan is invalid.", "stroke-align-invalid",
           SVGDiagnosticAction::Rejected,
           _currentEntry == nullptr ? nullptr : _currentEntry->source);
    return;
  }
  if (status != AlignedBandStatus::Built) {
    return;
  }
  float scaleX = std::sqrt(m.a * m.a + m.b * m.b);
  float scaleY = std::sqrt(m.c * m.c + m.d * m.d);
  float scale = std::max({scaleX, scaleY, 1e-6f});
  std::string data = {};
  if (!TGFXPathToSVGString(band, &data, 200000, 0.01f / scale) || data.empty()) {
    report("aligned stroke band could not be serialized.", "stroke-align-invalid",
           (_rejectUnsupported || animationIsStrict()) ? SVGDiagnosticAction::Rejected
                                                       : SVGDiagnosticAction::Dropped,
           _currentEntry == nullptr ? nullptr : _currentEntry->source);
    return;
  }
  const bool translateShape = shapeSource != nullptr && _animator != nullptr &&
                              _animator->HasShapeTranslationAnimates(shapeSource);
  StrokeTransformHost host = {};
  bool translateWritten = true;
  if (translateShape) {
    openStrokeTransformHost(out, m, &host);
    out.openElement("g");
    out.closeElementStart();
    if (!_animator->WriteShapeTranslationAnimates(out, shapeSource)) {
      report("shape geometry animation failed.", "animation-rejected",
             _rejectUnsupported ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Dropped,
             shapeSource);
      translateWritten = false;
    }
  }
  if (!translateShape || translateWritten) {
    out.openElement("path");
    applyElementIdentity(out, _currentEntry == nullptr ? nullptr : _currentEntry->source, fs);
    std::string transform =
        _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
    out.addAttribute("d", data);
    out.addAttribute("fill-rule", IsEvenOddFillType(band.getFillType()) ? "evenodd" : "nonzero");
    std::string p3Style = {};
    applyPaintColor(out, "fill", stroke->color, stroke->alpha, stroke->blendMode,
                    FromTGFX(band.getBounds()), alpha, &p3Style);
    applyP3Style(out, p3Style);
    out.closeElementSelfClosing();
  }
  if (translateShape) {
    out.closeElement();
    closeStrokeTransformHost(out, &host);
  }
}

bool SVGDocumentEmitter::resolveAlignedStrokeMaskWindow(const Rect* geometryBounds,
                                                        const Stroke* stroke, float widthScale,
                                                        Rect* outWindow) {
  if (stroke == nullptr || outWindow == nullptr || !std::isfinite(widthScale) ||
      !(widthScale > 0.0f)) {
    return false;
  }
  bool reachProved = std::isfinite(stroke->width) && stroke->width >= 0.0f;
  double maxWidth = reachProved ? static_cast<double>(stroke->width) : 0.0;
  const SVGAnimationBinding* widthBinding =
      _animator == nullptr ? nullptr : _animator->FindBinding(stroke, "width");
  if (widthBinding != nullptr) {
    if (widthBinding->channel == nullptr || widthBinding->animation == nullptr) {
      reachProved = false;
    } else {
      SVGInterval range = {};
      if (!SVGAnimationWriter::ChannelValueRange(
              widthBinding->channel, static_cast<double>(widthBinding->animation->duration),
              &range)) {
        reachProved = false;
      } else {
        maxWidth = std::max(maxWidth, std::max(0.0, range.high));
      }
    }
  }
  double joinFactor = 1.0;
  if (stroke->join == LineJoin::Miter) {
    double miterLimit = 1.0;
    if (!std::isfinite(stroke->miterLimit)) {
      reachProved = false;
    } else {
      miterLimit = static_cast<double>(stroke->miterLimit);
    }
    const SVGAnimationBinding* miterBinding =
        _animator == nullptr ? nullptr : _animator->FindBinding(stroke, "miterLimit");
    if (miterBinding != nullptr) {
      if (miterBinding->channel == nullptr || miterBinding->animation == nullptr) {
        reachProved = false;
      } else {
        SVGInterval range = {};
        if (!SVGAnimationWriter::ChannelValueRange(
                miterBinding->channel, static_cast<double>(miterBinding->animation->duration),
                &range)) {
          reachProved = false;
        } else {
          miterLimit = std::max(miterLimit, range.high);
        }
      }
    }
    joinFactor = std::max(1.0, miterLimit);
  }
  const double capFactor = stroke->cap == LineCap::Square ? 1.41421356237309504880 : 1.0;
  double reach = 0.0;
  if (reachProved) {
    reach = maxWidth * static_cast<double>(widthScale) * static_cast<double>(_paintLengthScale) *
            0.5 * std::max(joinFactor, capFactor);
    if (!std::isfinite(reach) || reach < 0.0) {
      reachProved = false;
    }
  }
  constexpr double MaskWindowSlack = 1e-3;
  // Mask regions stay explicit userSpaceOnUse windows: objectBoundingBox omits stroke reach,
  // and the union window covers every animated geometry frame plus the widest stroke reach.
  if (geometryBounds == nullptr || !IsFiniteRectBounds(*geometryBounds) || !reachProved) {
    return false;
  }
  const double left = geometryBounds->x;
  const double top = geometryBounds->y;
  const double right = left + geometryBounds->width;
  const double bottom = top + geometryBounds->height;
  const double pad = reach + MaskWindowSlack;
  return MakeOutwardRect(left - pad, top - pad, right + pad, bottom + pad, outWindow);
}

// Inside clips the doubled stroke to the authored outline; Outside masks its interior out.
void SVGDocumentEmitter::writeAlignedStrokeHost(XMLBuilder& out, const Rect& localRect,
                                                float roundness, const Matrix& m,
                                                const FillStrokeInfo& fs, float alpha,
                                                bool isEllipse) {
  const Element* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
  if (fs.stroke == nullptr) {
    return;
  }
  tgfx::StrokeAlignmentPlan plan = {};
  if (!ResolveStrokeAlignmentPlan(fs.stroke, &plan) ||
      plan.clipMode == tgfx::StrokeClipMode::None || !(plan.widthScale > 0.0f)) {
    report("stroke alignment plan is invalid.", "stroke-align-invalid",
           SVGDiagnosticAction::Rejected, source);
    return;
  }
  const float displayStrokeWidth = fs.stroke->width * plan.widthScale * _paintLengthScale;
  if (!std::isfinite(displayStrokeWidth) || !(displayStrokeWidth > 0.0f)) {
    report("stroke alignment plan is invalid.", "stroke-align-invalid",
           SVGDiagnosticAction::Rejected, source);
    return;
  }
  auto rx = localRect.width * 0.5f;
  auto ry = localRect.height * 0.5f;
  if (isEllipse) {
    tgfx::Size extent = {};
    if (!tgfx::ResolveEllipseExtent(tgfx::Size::Make(localRect.width, localRect.height), &extent)) {
      report("animated aligned stroke ellipse extent is invalid.", "stroke-align-invalid",
             (_rejectUnsupported || animationIsStrict()) ? SVGDiagnosticAction::Rejected
                                                         : SVGDiagnosticAction::Dropped,
             source);
      return;
    }
    rx = extent.width * 0.5f;
    ry = extent.height * 0.5f;
  }
  auto cx = localRect.x + rx;
  auto cy = localRect.y + ry;
  if (fs.fill != nullptr) {
    FillStrokeInfo fillOnly = {};
    fillOnly.fill = fs.fill;
    if (isEllipse) {
      writeEllipseElement(out, cx, cy, rx, ry, localRect.x, localRect.y, localRect.width,
                          localRect.height, m, fillOnly, alpha);
    } else {
      writeRectangleElement(out, localRect.x, localRect.y, localRect.width, localRect.height,
                            roundness, m, fillOnly, alpha);
    }
  }
  const bool useMask = plan.clipMode == tgfx::StrokeClipMode::ClipInverseOriginal;
  const bool shapeGeometryAnimated =
      source != nullptr && _animator != nullptr && _animator->HasShapeGeometryAnimates(source);
  Rect maskWindow = {};
  if (useMask) {
    Rect geometryBounds = localRect;
    bool geometryProved = IsFiniteRectBounds(localRect);
    if (geometryProved && shapeGeometryAnimated) {
      Rect shapeBounds = {};
      if (_animator->ShapeAnimationBounds(source, &shapeBounds)) {
        geometryBounds = UnionFiniteRects(geometryBounds, shapeBounds);
      } else {
        geometryProved = false;
      }
    }
    if (!resolveAlignedStrokeMaskWindow(geometryProved ? &geometryBounds : nullptr, fs.stroke,
                                        plan.widthScale, &maskWindow)) {
      report("animated aligned stroke mask bounds cannot be proved.", "animation-rejected",
             (_rejectUnsupported || animationIsStrict()) ? SVGDiagnosticAction::Rejected
                                                         : SVGDiagnosticAction::Dropped,
             source);
      return;
    }
  }
  std::string defId = {};
  if (useMask) {
    defId = _host->generateId("mask");
    _defs->openElement("mask");
    _defs->addAttribute("id", defId);
    _defs->addAttribute("maskUnits", "userSpaceOnUse");
    _defs->addRequiredAttribute("x", maskWindow.x);
    _defs->addRequiredAttribute("y", maskWindow.y);
    _defs->addRequiredAttribute("width", maskWindow.width);
    _defs->addRequiredAttribute("height", maskWindow.height);
    _defs->closeElementStart();
    _defs->openElement("rect");
    _defs->addRequiredAttribute("x", maskWindow.x);
    _defs->addRequiredAttribute("y", maskWindow.y);
    _defs->addRequiredAttribute("width", maskWindow.width);
    _defs->addRequiredAttribute("height", maskWindow.height);
    _defs->addAttribute("fill", "#FFFFFF");
    _defs->closeElementSelfClosing();
  } else {
    defId = _host->generateId("clip");
    _defs->openElement("clipPath");
    _defs->addAttribute("id", defId);
    _defs->closeElementStart();
  }
  if (isEllipse) {
    _defs->openElement("ellipse");
    _defs->addRequiredAttribute("cx", cx);
    _defs->addRequiredAttribute("cy", cy);
    _defs->addRequiredAttribute("rx", rx);
    _defs->addRequiredAttribute("ry", ry);
    if (useMask) {
      _defs->addAttribute("fill", "#000000");
    }
  } else {
    _defs->openElement("rect");
    _defs->addAttributeIfNonZero("x", localRect.x);
    _defs->addAttributeIfNonZero("y", localRect.y);
    _defs->addRequiredAttribute("width", localRect.width);
    _defs->addRequiredAttribute("height", localRect.height);
    if (roundness > 0) {
      _defs->addAttribute("rx", RoundnessForSVG(roundness, localRect.x, localRect.y,
                                                localRect.width, localRect.height));
      _defs->addAttribute("ry", RoundnessForSVG(roundness, localRect.x, localRect.y,
                                                localRect.width, localRect.height));
    }
    if (useMask) {
      _defs->addAttribute("fill", "#000000");
    }
  }
  if (_animator != nullptr) {
    _defs->closeElementStart();
    _animator->WriteShapeGeometryAnimates(*_defs, source, nullptr);
    _defs->closeElement();
  } else {
    _defs->closeElementSelfClosing();
  }
  _defs->closeElement();
  FillStrokeInfo strokeOnly = {};
  strokeOnly.stroke = fs.stroke;
  auto savedClip = _currentClipPathId;
  auto savedMask = _currentMaskId;
  if (useMask) {
    _currentMaskId = defId;
  } else {
    _currentClipPathId = defId;
  }
  bool savedAlignedHost = _animatedAlignedStrokeHost;
  float savedStrokeWidthScale = _strokeWidthScale;
  _animatedAlignedStrokeHost = true;
  _strokeWidthScale = plan.widthScale;
  if (isEllipse) {
    writeEllipseElement(out, cx, cy, rx, ry, localRect.x, localRect.y, localRect.width,
                        localRect.height, m, strokeOnly, alpha);
  } else {
    writeRectangleElement(out, localRect.x, localRect.y, localRect.width, localRect.height,
                          roundness, m, strokeOnly, alpha);
  }
  _strokeWidthScale = savedStrokeWidthScale;
  _animatedAlignedStrokeHost = savedAlignedHost;
  _currentClipPathId = savedClip;
  _currentMaskId = savedMask;
}

void SVGDocumentEmitter::writeRectangle(XMLBuilder& out, const Rectangle* rect,
                                        const FillStrokeInfo& fs, const Matrix& m, float alpha) {
  _currentShapeGeometryAnimated = _animator != nullptr && _currentEntry != nullptr &&
                                  _currentEntry->source != nullptr &&
                                  _currentEntry->source->nodeType() == NodeType::Rectangle &&
                                  _animator->HasShapeGeometryAnimates(_currentEntry->source);
  auto renderPos = rect->renderPosition();
  auto renderSize = rect->renderSize();
  float x = renderPos.x - renderSize.width / 2.0f;
  float y = renderPos.y - renderSize.height / 2.0f;
  float w = renderSize.width;
  float h = renderSize.height;
  float roundness = rect->roundness;
  constexpr float MICRO_EXTENT = 5e-3f;
  bool degenerate = w < MICRO_EXTENT || h < MICRO_EXTENT;
  if (degenerate) {
    if (fs.stroke == nullptr || fs.stroke->width <= 0.0f) {
      return;
    }
    float targetW = std::max(w, MICRO_EXTENT);
    float targetH = std::max(h, MICRO_EXTENT);
    float left = renderPos.x - targetW * 0.5f;
    float right = left + targetW;
    float top = renderPos.y - targetH * 0.5f;
    float bottom = top + targetH;
    x = left;
    y = top;
    w = right - left;
    h = bottom - top;
    roundness = std::min(roundness, std::min(w, h) / 2.0f);
  }

  const bool strokePositive = fs.stroke != nullptr && fs.stroke->width > 0.0f;
  const auto strokeDash = BuildStrokeDashPattern(fs.stroke);
  if (strokePositive && strokeDash.result == DashPatternResult::Invalid) {
    report("stroke dash pattern is invalid.", "stroke-dash-invalid", SVGDiagnosticAction::Rejected,
           _currentEntry == nullptr ? nullptr : _currentEntry->source);
    return;
  }
  const bool adaptiveDash = strokePositive && strokeDash.result == DashPatternResult::Pattern &&
                            strokeDash.pattern.mode == DashMode::Adaptive;
  const bool alignedStroke = strokePositive && fs.stroke->align != StrokeAlign::Center;
  const bool strokeAnimated =
      _animator != nullptr && _animator->HasPainterAnimates(nullptr, fs.stroke);
  const auto dashWidthChange = !adaptiveDash && strokePositive && _animator != nullptr
                                   ? _animator->ClassifyStrokeDashWidth(fs.stroke)
                                   : SVGStrokeDashWidthChange::None;
  if ((dashWidthChange == SVGStrokeDashWidthChange::FixedUnsupported ||
       dashWidthChange == SVGStrokeDashWidthChange::AdaptiveConflict) &&
      reportAdaptiveDashAnimationConflict(
          dashWidthChange == SVGStrokeDashWidthChange::FixedUnsupported
              ? "fixed dashed stroke width crosses square-cap dash thresholds without a provable "
                "discrete stroke-dasharray."
              : "adaptive dashed stroke cannot be materialized without freezing animation.",
          _currentEntry == nullptr ? nullptr : _currentEntry->source, false)) {
    return;
  }
  const bool dashPathHost =
      HasStaticDashPathHost(fs.stroke, strokeDash, _animator, _currentShapeGeometryAnimated);
  if (adaptiveDash && !alignedStroke) {
    const Node* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
    const bool translationAnimated = _currentShapeGeometryAnimated && _animator != nullptr &&
                                     source != nullptr &&
                                     _animator->HasShapeTranslationAnimates(source);
    const bool geometryConflict = _currentShapeGeometryAnimated && !translationAnimated;
    const bool strokeConflict = StrokeHasDashOffsetAnimation(_animator, fs.stroke) ||
                                AdaptiveDashWidthChangesPattern(fs.stroke, _animator);
    if (geometryConflict) {
      if (reportAdaptiveDashAnimationConflict(
              "adaptive dashed stroke cannot be materialized while shape geometry is animated.",
              source, true)) {
        return;
      }
      if (fs.fill != nullptr) {
        FillStrokeInfo fillOnly = {};
        fillOnly.fill = fs.fill;
        writeRectangleElement(out, x, y, w, h, roundness, m, fillOnly, alpha, false,
                              rect->reversed);
      }
      return;
    }
    if (strokeConflict &&
        reportAdaptiveDashAnimationConflict(
            "adaptive dashed stroke cannot be materialized without freezing animation.", source,
            false)) {
      return;
    }
    tgfx::Path dashedPath = BuildRectangleOutlinePath(x, y, w, h, roundness, rect->reversed);
    bool materialized = !dashedPath.isEmpty();
    if (materialized && !ApplyDashPatternToPath(&dashedPath, fs.stroke, strokeDash.pattern)) {
      if (reportAdaptiveDashMaterializeFailure("adaptive stroke dash could not be materialized.",
                                               source)) {
        return;
      }
      materialized = false;
    } else if (materialized && dashedPath.isEmpty()) {
      materialized = false;
    }
    if (fs.fill != nullptr) {
      FillStrokeInfo fillOnly = {};
      fillOnly.fill = fs.fill;
      writeRectangleElement(out, x, y, w, h, roundness, m, fillOnly, alpha, false, rect->reversed);
    }
    if (materialized) {
      writeDashedStrokePath(out, dashedPath, m, fs.stroke, alpha, !strokeConflict,
                            translationAnimated ? source : nullptr);
    }
    return;
  }
  if (alignedStroke) {
    tgfx::StrokeAlignmentPlan plan = {};
    if (!ResolveStrokeAlignmentPlan(fs.stroke, &plan) || !(plan.widthScale > 0.0f)) {
      report("stroke alignment plan is invalid.", "stroke-align-invalid",
             SVGDiagnosticAction::Rejected,
             _currentEntry == nullptr ? nullptr : _currentEntry->source);
      return;
    }
    if (adaptiveDash) {
      const Node* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
      const bool translationAnimated = _currentShapeGeometryAnimated && _animator != nullptr &&
                                       source != nullptr &&
                                       _animator->HasShapeTranslationAnimates(source);
      if (_currentShapeGeometryAnimated && !translationAnimated) {
        if (reportAdaptiveDashAnimationConflict(
                "adaptive dashed stroke cannot be materialized while shape geometry is animated.",
                source, true)) {
          return;
        }
        if (fs.fill != nullptr) {
          FillStrokeInfo fillOnly = {};
          fillOnly.fill = fs.fill;
          writeRectangleElement(out, x, y, w, h, roundness, m, fillOnly, alpha, false,
                                rect->reversed);
        }
        return;
      }
      if ((strokeAnimated || StrokeHasDashOffsetAnimation(_animator, fs.stroke)) &&
          reportAdaptiveDashAnimationConflict(
              "adaptive dashed stroke cannot be materialized without freezing animation.", source,
              false)) {
        return;
      }
      if (fs.fill != nullptr) {
        FillStrokeInfo fillOnly = {};
        fillOnly.fill = fs.fill;
        writeRectangleElement(out, x, y, w, h, roundness, m, fillOnly, alpha, false,
                              rect->reversed);
      }
      tgfx::Path geometry = BuildRectangleOutlinePath(x, y, w, h, roundness, rect->reversed);
      if (!geometry.isEmpty()) {
        writeAlignedStrokeBand(out, geometry, fs.stroke, m, fs, alpha,
                               translationAnimated ? source : nullptr);
      }
      return;
    }
    writeAlignedStrokeHost(out, Rect::MakeXYWH(x, y, w, h), roundness, m, fs, alpha, false);
    return;
  }

  writeRectangleElement(out, x, y, w, h, roundness, m, fs, alpha, dashPathHost, rect->reversed);
}

void SVGDocumentEmitter::writeDashedStrokePath(XMLBuilder& out, const tgfx::Path& path,
                                               const Matrix& m, const Stroke* stroke, float alpha,
                                               bool animateStroke, const Node* shapeSource) {
  float scaleX = std::sqrt(m.a * m.a + m.b * m.b);
  float scaleY = std::sqrt(m.c * m.c + m.d * m.d);
  float scale = std::max({scaleX, scaleY, 1e-6f});
  std::string pathData = {};
  if (!TGFXPathToSVGString(path, &pathData, 200000, 0.25f / scale) || pathData.empty()) {
    return;
  }
  const bool translateShape = shapeSource != nullptr && _animator != nullptr &&
                              _animator->HasShapeTranslationAnimates(shapeSource);
  Stroke dashed = *stroke;
  dashed.dashes.clear();
  dashed.dashOffset = 0.0f;
  FillStrokeInfo fs = {};
  fs.stroke = &dashed;
  FillStrokeInfo identityFs = {};
  identityFs.stroke = stroke;
  FillStrokeInfo animFs = {};
  const Element* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
  if (animateStroke) {
    animFs.stroke = stroke;
  }
  const bool savedShapeAnimation = _currentShapeGeometryAnimated;
  _currentShapeGeometryAnimated = false;
  StrokeTransformHost host = {};
  bool translateWritten = true;
  if (translateShape) {
    openStrokeTransformHost(out, m, &host);
    out.openElement("g");
    out.closeElementStart();
    if (!_animator->WriteShapeTranslationAnimates(out, shapeSource)) {
      report("shape geometry animation failed.", "animation-rejected",
             _rejectUnsupported ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Dropped,
             shapeSource);
      translateWritten = false;
    }
  }
  if (!translateShape || translateWritten) {
    out.openElement("path");
    applyElementIdentity(out, source, identityFs);
    out.addAttribute("d", pathData);
    auto transform =
        _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
    _currentPaintMatrix = _baseTransform * _currentPaintSpace;
    applyPainters(out, fs, FromTGFX(path.getBounds()), alpha);
    if (!hasPendingElementAnimates(animFs, source, false)) {
      out.closeElementSelfClosing();
    } else {
      out.closeElementStart();
      writePendingElementAnimates(out, animFs, alpha, source, false);
      out.closeElement();
    }
  }
  if (translateShape) {
    out.closeElement();
    closeStrokeTransformHost(out, &host);
  }
  _currentShapeGeometryAnimated = savedShapeAnimation;
}

void SVGDocumentEmitter::writeAlignmentDefsPath(XMLBuilder& out, const std::string& data,
                                                const char* fill,
                                                const SVGSampledDataTrack* dataTrack,
                                                bool directPath, bool directPolystar) {
  const bool hasAnimation =
      _animator != nullptr && _currentEntry != nullptr &&
      (directPath || directPolystar || (dataTrack != nullptr && dataTrack->values.size() >= 2));
  out.openElement("path");
  out.addAttribute("d", data);
  if (fill != nullptr) {
    out.addAttribute("fill", fill);
  }
  if (!hasAnimation) {
    out.closeElementSelfClosing();
    return;
  }
  const SVGSampledDataTrack emptyTrack = {};
  const SVGSampledDataTrack& resolvedTrack = dataTrack != nullptr ? *dataTrack : emptyTrack;
  out.closeElementStart();
  writePathDataAnimates(out, *_currentEntry, resolvedTrack, directPath, directPolystar);
  out.closeElement();
}

std::string SVGDocumentEmitter::writeStrokeAlignmentDefs(const std::string& geometryData,
                                                         const Rect* geometryBounds,
                                                         const Stroke* stroke, float widthScale,
                                                         tgfx::StrokeClipMode clipMode,
                                                         const SVGSampledDataTrack* dataTrack,
                                                         bool directPath, bool directPolystar) {
  if (clipMode == tgfx::StrokeClipMode::None) {
    return {};
  }
  if (clipMode == tgfx::StrokeClipMode::ClipOriginal) {
    auto id = _host->generateId("clip");
    _defs->openElement("clipPath");
    _defs->addAttribute("id", id);
    _defs->closeElementStart();
    writeAlignmentDefsPath(*_defs, geometryData, nullptr, dataTrack, directPath, directPolystar);
    _defs->closeElement();
    return id;
  }
  Rect window = {};
  if (!resolveAlignedStrokeMaskWindow(geometryBounds, stroke, widthScale, &window)) {
    report("animated aligned stroke mask bounds cannot be proved.", "animation-rejected",
           (_rejectUnsupported || animationIsStrict()) ? SVGDiagnosticAction::Rejected
                                                       : SVGDiagnosticAction::Dropped,
           _currentEntry == nullptr ? nullptr : _currentEntry->source);
    return {};
  }
  auto id = _host->generateId("mask");
  _defs->openElement("mask");
  _defs->addAttribute("id", id);
  _defs->addAttribute("maskUnits", "userSpaceOnUse");
  _defs->addRequiredAttribute("x", window.x);
  _defs->addRequiredAttribute("y", window.y);
  _defs->addRequiredAttribute("width", window.width);
  _defs->addRequiredAttribute("height", window.height);
  _defs->closeElementStart();
  _defs->openElement("rect");
  _defs->addRequiredAttribute("x", window.x);
  _defs->addRequiredAttribute("y", window.y);
  _defs->addRequiredAttribute("width", window.width);
  _defs->addRequiredAttribute("height", window.height);
  _defs->addAttribute("fill", "#FFFFFF");
  _defs->closeElementSelfClosing();
  writeAlignmentDefsPath(*_defs, geometryData, "#000000", dataTrack, directPath, directPolystar);
  _defs->closeElement();
  return id;
}

void SVGDocumentEmitter::writeEllipseStart(XMLBuilder& out, float cx, float cy, float rx, float ry,
                                           const Matrix& m) {
  std::string transform =
      _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
  if (!_currentShapeGeometryAnimated && FloatNearlyZero(rx - ry)) {
    out.openElement("circle");
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
    out.addRequiredAttribute("cx", CssFloatToString(cx));
    out.addRequiredAttribute("cy", CssFloatToString(cy));
    out.addRequiredAttribute("r", CssFloatToString(rx));
  } else {
    out.openElement("ellipse");
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
    out.addRequiredAttribute("cx", CssFloatToString(cx));
    out.addRequiredAttribute("cy", CssFloatToString(cy));
    out.addRequiredAttribute("rx", CssFloatToString(rx));
    out.addRequiredAttribute("ry", CssFloatToString(ry));
  }
}

void SVGDocumentEmitter::writeEllipseElement(XMLBuilder& out, float cx, float cy, float rx,
                                             float ry, float x, float y, float w, float h,
                                             const Matrix& m, const FillStrokeInfo& fs, float alpha,
                                             bool forcePath, bool reversed) {
  if (forcePath) {
    Rect bounds = Rect::MakeXYWH(x, y, w, h);
    tgfx::Path oval = {};
    if (tgfx::MakeEllipseOutline(tgfx::Point::Make(cx, cy), tgfx::Size::Make(w, h), reversed,
                                 &oval)) {
      std::string data = {};
      if (SerializeOutlinePath(oval, &data)) {
        writePathShapeElement(out, data, bounds, m, fs, alpha);
        return;
      }
    }
  }
  writeEllipseStart(out, cx, cy, rx, ry, m);
  applyElementIdentity(out, _currentEntry == nullptr ? nullptr : _currentEntry->source, fs);
  if (!_currentClipPathId.empty()) {
    out.addAttribute("clip-path", "url(#" + _currentClipPathId + ")");
  }
  if (!_currentMaskId.empty()) {
    out.addAttribute("mask", "url(#" + _currentMaskId + ")");
  }
  Rect bounds = Rect::MakeXYWH(x, y, w, h);
  _currentPaintMatrix = _baseTransform * _currentPaintSpace;
  applyPainters(out, fs, bounds, alpha);
  finishShapeElement(out, fs, alpha);
}

void SVGDocumentEmitter::writeEllipse(XMLBuilder& out, const Ellipse* ellipse,
                                      const FillStrokeInfo& fs, const Matrix& m, float alpha) {
  _currentShapeGeometryAnimated = _animator != nullptr && _currentEntry != nullptr &&
                                  _currentEntry->source != nullptr &&
                                  _currentEntry->source->nodeType() == NodeType::Ellipse &&
                                  _animator->HasShapeGeometryAnimates(_currentEntry->source);
  auto renderSize = ellipse->renderSize();
  auto renderPos = ellipse->renderPosition();
  tgfx::Size extent = {};
  if (!tgfx::ResolveEllipseExtent(tgfx::Size::Make(renderSize.width, renderSize.height), &extent)) {
    report("ellipse extent is invalid.", "unsupported-feature",
           (_rejectUnsupported || animationIsStrict()) ? SVGDiagnosticAction::Rejected
                                                       : SVGDiagnosticAction::Dropped,
           _currentEntry == nullptr ? nullptr : _currentEntry->source);
    return;
  }
  bool degenerate = extent.width != renderSize.width || extent.height != renderSize.height;
  if (degenerate && !_currentShapeGeometryAnimated &&
      (fs.stroke == nullptr || fs.stroke->width <= 0.0f)) {
    return;
  }
  float w = extent.width;
  float h = extent.height;
  float rx = w * 0.5f;
  float ry = h * 0.5f;
  float cx = renderPos.x;
  float cy = renderPos.y;
  float x = cx - rx;
  float y = cy - ry;

  const bool strokePositive = fs.stroke != nullptr && fs.stroke->width > 0.0f;
  const auto strokeDash = BuildStrokeDashPattern(fs.stroke);
  if (strokePositive && strokeDash.result == DashPatternResult::Invalid) {
    report("stroke dash pattern is invalid.", "stroke-dash-invalid", SVGDiagnosticAction::Rejected,
           _currentEntry == nullptr ? nullptr : _currentEntry->source);
    return;
  }
  const bool adaptiveDash = strokePositive && strokeDash.result == DashPatternResult::Pattern &&
                            strokeDash.pattern.mode == DashMode::Adaptive;
  const bool alignedStroke = strokePositive && fs.stroke->align != StrokeAlign::Center;
  const bool strokeAnimated =
      _animator != nullptr && _animator->HasPainterAnimates(nullptr, fs.stroke);
  const auto dashWidthChange = !adaptiveDash && strokePositive && _animator != nullptr
                                   ? _animator->ClassifyStrokeDashWidth(fs.stroke)
                                   : SVGStrokeDashWidthChange::None;
  if ((dashWidthChange == SVGStrokeDashWidthChange::FixedUnsupported ||
       dashWidthChange == SVGStrokeDashWidthChange::AdaptiveConflict) &&
      reportAdaptiveDashAnimationConflict(
          dashWidthChange == SVGStrokeDashWidthChange::FixedUnsupported
              ? "fixed dashed stroke width crosses square-cap dash thresholds without a provable "
                "discrete stroke-dasharray."
              : "adaptive dashed stroke cannot be materialized without freezing animation.",
          _currentEntry == nullptr ? nullptr : _currentEntry->source, false)) {
    return;
  }
  const bool dashPathHost =
      HasStaticDashPathHost(fs.stroke, strokeDash, _animator, _currentShapeGeometryAnimated);
  if (adaptiveDash && !alignedStroke) {
    const Node* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
    const bool translationAnimated = _currentShapeGeometryAnimated && _animator != nullptr &&
                                     source != nullptr &&
                                     _animator->HasShapeTranslationAnimates(source);
    const bool geometryConflict = _currentShapeGeometryAnimated && !translationAnimated;
    const bool strokeConflict = StrokeHasDashOffsetAnimation(_animator, fs.stroke) ||
                                AdaptiveDashWidthChangesPattern(fs.stroke, _animator);
    if (geometryConflict) {
      if (reportAdaptiveDashAnimationConflict(
              "adaptive dashed stroke cannot be materialized while shape geometry is animated.",
              source, true)) {
        return;
      }
      if (fs.fill != nullptr) {
        FillStrokeInfo fillOnly = {};
        fillOnly.fill = fs.fill;
        writeEllipseElement(out, cx, cy, rx, ry, x, y, w, h, m, fillOnly, alpha);
      }
      return;
    }
    if (strokeConflict &&
        reportAdaptiveDashAnimationConflict(
            "adaptive dashed stroke cannot be materialized without freezing animation.", source,
            false)) {
      return;
    }
    tgfx::Path dashedPath = {};
    bool materialized = tgfx::MakeEllipseOutline(tgfx::Point::Make(cx, cy), tgfx::Size::Make(w, h),
                                                 ellipse->reversed, &dashedPath) &&
                        !dashedPath.isEmpty();
    if (materialized && !ApplyDashPatternToPath(&dashedPath, fs.stroke, strokeDash.pattern)) {
      if (reportAdaptiveDashMaterializeFailure("adaptive stroke dash could not be materialized.",
                                               source)) {
        return;
      }
      materialized = false;
    } else if (materialized && dashedPath.isEmpty()) {
      materialized = false;
    }
    if (fs.fill != nullptr) {
      FillStrokeInfo fillOnly = {};
      fillOnly.fill = fs.fill;
      writeEllipseElement(out, cx, cy, rx, ry, x, y, w, h, m, fillOnly, alpha);
    }
    if (materialized) {
      writeDashedStrokePath(out, dashedPath, m, fs.stroke, alpha, !strokeConflict,
                            translationAnimated ? source : nullptr);
    }
    return;
  }
  if (alignedStroke) {
    tgfx::StrokeAlignmentPlan plan = {};
    if (!ResolveStrokeAlignmentPlan(fs.stroke, &plan) || !(plan.widthScale > 0.0f)) {
      report("stroke alignment plan is invalid.", "stroke-align-invalid",
             SVGDiagnosticAction::Rejected,
             _currentEntry == nullptr ? nullptr : _currentEntry->source);
      return;
    }
    if (adaptiveDash) {
      const Node* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
      const bool translationAnimated = _currentShapeGeometryAnimated && _animator != nullptr &&
                                       source != nullptr &&
                                       _animator->HasShapeTranslationAnimates(source);
      if (_currentShapeGeometryAnimated && !translationAnimated) {
        if (reportAdaptiveDashAnimationConflict(
                "adaptive dashed stroke cannot be materialized while shape geometry is animated.",
                source, true)) {
          return;
        }
        if (fs.fill != nullptr) {
          FillStrokeInfo fillOnly = {};
          fillOnly.fill = fs.fill;
          writeEllipseElement(out, cx, cy, rx, ry, x, y, w, h, m, fillOnly, alpha);
        }
        return;
      }
      if ((strokeAnimated || StrokeHasDashOffsetAnimation(_animator, fs.stroke)) &&
          reportAdaptiveDashAnimationConflict(
              "adaptive dashed stroke cannot be materialized without freezing animation.", source,
              false)) {
        return;
      }
      if (fs.fill != nullptr) {
        FillStrokeInfo fillOnly = {};
        fillOnly.fill = fs.fill;
        writeEllipseElement(out, cx, cy, rx, ry, x, y, w, h, m, fillOnly, alpha);
      }
      tgfx::Path oval = {};
      if (tgfx::MakeEllipseOutline(tgfx::Point::Make(cx, cy), tgfx::Size::Make(w, h),
                                   ellipse->reversed, &oval)) {
        writeAlignedStrokeBand(out, oval, fs.stroke, m, fs, alpha,
                               translationAnimated ? source : nullptr);
      }
      return;
    }
    writeAlignedStrokeHost(out, Rect::MakeXYWH(x, y, w, h), 0.0f, m, fs, alpha, true);
    return;
  }
  writeEllipseElement(out, cx, cy, rx, ry, x, y, w, h, m, fs, alpha, dashPathHost,
                      ellipse->reversed);
}

bool SVGDocumentEmitter::hasPathDataAnimation(const AccumulatedGeometry& entry,
                                              SVGSampledDataTrack* track, bool* directPath,
                                              bool* directPolystar) {
  *directPath = false;
  *directPolystar = false;
  if (_animator == nullptr || entry.element == nullptr ||
      entry.element->nodeType() != NodeType::Path) {
    return false;
  }
  const Element* source = entry.source;
  if (source == nullptr && entry.sources.size() == 1) {
    source = entry.sources.front();
  }
  const bool scopeHasModifiers =
      _layerContents != nullptr && HasShapeModifierScope(*_layerContents);
  if (!scopeHasModifiers && source != nullptr) {
    if (source == entry.element && source->nodeType() == NodeType::Path &&
        _animator->HasPathPointAnimates(source)) {
      *directPath = true;
      return true;
    }
    if (source->nodeType() == NodeType::Polystar && entry.sources.size() <= 1 &&
        _animator->HasPolystarDataAnimates(source)) {
      *directPolystar = true;
      return true;
    }
  }
  if (_layerContents == nullptr) {
    return false;
  }
  bool animatedScope = _animator->HasAnimatedModifierScope(*_layerContents);
  bool animatedSource = source != nullptr && _animator->HasBakedShapeAnimates(source);
  if (animatedSource && (entry.sources.size() == 1)) {
    animatedScope = true;
  }
  if (!animatedScope) {
    for (const auto* current : entry.sources) {
      if (current != nullptr && current != source && _animator->HasBakedShapeAnimates(current)) {
        animatedScope = true;
        break;
      }
    }
  }
  if (!animatedScope && !animatedSource) {
    return false;
  }
  bool merged = entry.sources.size() > 1 || source == nullptr;
  bool built = false;
  if (!merged && source != nullptr) {
    built = _animator->BuildShapeDataTrack(source, *_layerContents, _resolver.get(), track);
  }
  if (!built) {
    built = _animator->BuildBakedShapeDataTrack(static_cast<const Path*>(entry.element),
                                                _resolver.get(), *_layerContents, track);
  }
  return built && track != nullptr && track->values.size() >= 2;
}

void SVGDocumentEmitter::writePathDataAnimates(XMLBuilder& out, const AccumulatedGeometry& entry,
                                               const SVGSampledDataTrack& track, bool directPath,
                                               bool directPolystar) {
  if (_animator == nullptr) {
    return;
  }
  if (directPath && entry.source != nullptr && entry.source->nodeType() == NodeType::Path) {
    const auto* source = static_cast<const Path*>(entry.source);
    _animator->WritePathDataAnimates(out, source, source->renderPosition(), source->renderScale());
    return;
  }
  if (directPolystar) {
    const Element* source = entry.source != nullptr ? entry.source : entry.sources.front();
    if (source != nullptr) {
      _animator->WritePolystarDataAnimates(out, source);
    }
    return;
  }
  if (track.values.size() >= 2) {
    _animator->WriteSampledDataAnimates(out, track);
  }
}

void SVGDocumentEmitter::writePolystarPointCountBranches(XMLBuilder& out, const Polystar* star,
                                                         const FillStrokeInfo& fs, const Matrix& m,
                                                         float alpha) {
  if (star == nullptr || _animator == nullptr) {
    return;
  }
  const auto* binding = _animator->FindBinding(star, "pointCount");
  if (binding == nullptr || binding->channel == nullptr || binding->animation == nullptr) {
    return;
  }
  struct Branch {
    int count = 0;
    double startFrame = 0;
    double endFrame = 0;
  };
  double durationFrames = static_cast<double>(binding->animation->duration);
  double fps = binding->animation->frameRate > 0.0f ? binding->animation->frameRate : 60.0;
  if (!(durationFrames > 0.0)) {
    return;
  }
  std::vector<Branch> branches = {};
  int lastCount = -1;
  for (double frame = 0; frame <= durationFrames + 1e-6; frame += 1.0) {
    auto value = SVGTrackCompiler::Evaluate(binding->channel, frame);
    const auto* number = std::get_if<float>(&value);
    float pointCount = number == nullptr ? star->pointCount : std::max(0.0f, *number);
    int count = static_cast<int>(std::ceil(pointCount));
    if (branches.empty() || count != lastCount) {
      if (!branches.empty()) {
        branches.back().endFrame = frame;
      }
      branches.push_back({count, frame, durationFrames});
      lastCount = count;
    }
  }
  if (branches.empty()) {
    return;
  }
  branches.back().endFrame = durationFrames;
  const Element* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
  std::string transform =
      _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
  for (size_t branchIndex = 0; branchIndex < branches.size(); ++branchIndex) {
    const auto& branch = branches[branchIndex];
    double startSeconds = branch.startFrame / fps;
    double endSeconds = branch.endFrame / fps;
    double spanSeconds = std::max(0.0, endSeconds - startSeconds);
    Polystar snapshot = *star;
    auto value = SVGTrackCompiler::Evaluate(binding->channel, branch.startFrame);
    const auto* number = std::get_if<float>(&value);
    snapshot.pointCount = number == nullptr ? star->pointCount : std::max(0.0f, *number);
    PolystarSample sample = SamplePolystar(&snapshot);
    sample.forceCurves = true;
    PathData startData = PathDataFromSVGString("");
    if (!TGFXPathToPathData(PolystarToTGFXPath(sample), &startData, 200000, 0.25f) ||
        startData.isEmpty()) {
      continue;
    }
    std::string startPath = PathDataToSVGString(startData);
    std::string endPath = {};
    bool hasAnimation =
        spanSeconds > 1e-6 && branch.endFrame > branch.startFrame + 0.5 && branches.size() > 1;
    if (hasAnimation) {
      Polystar endSnapshot = *star;
      auto endValue = SVGTrackCompiler::Evaluate(binding->channel, branch.endFrame);
      const auto* endNumber = std::get_if<float>(&endValue);
      endSnapshot.pointCount = endNumber == nullptr ? star->pointCount : std::max(0.0f, *endNumber);
      PolystarSample endSample = SamplePolystar(&endSnapshot);
      endSample.forceCurves = true;
      PathData endData = PathDataFromSVGString("");
      if (TGFXPathToPathData(PolystarToTGFXPath(endSample), &endData, 200000, 0.25f) &&
          !endData.isEmpty()) {
        endPath = PathDataToSVGString(endData);
      }
      if (endPath.empty() || endPath == startPath) {
        hasAnimation = false;
      }
    }
    out.openElement("path");
    applyElementIdentity(out, source, fs);
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
    out.addAttribute("d", startPath);
    out.addAttribute("visibility", "hidden");
    Rect bounds = startData.getBounds();
    _currentPaintMatrix = _baseTransform * m;
    applyPainters(out, fs, bounds, alpha);
    out.closeElementStart();
    if (spanSeconds > 1e-6) {
      out.openElement("set");
      out.addAttribute("attributeName", "visibility");
      out.addAttribute("to", "visible");
      out.addRequiredAttribute("begin", FormatTextTrackDuration(startSeconds));
      out.addRequiredAttribute("dur", FormatTextTrackDuration(spanSeconds));
      out.addAttribute("fill", "remove");
      out.closeElementSelfClosing();
    }
    if (hasAnimation) {
      out.openElement("animate");
      out.addAttribute("attributeName", "d");
      out.addAttribute("values", startPath + ";" + endPath);
      out.addAttribute("keyTimes", "0;1");
      out.addAttribute("calcMode", "linear");
      out.addRequiredAttribute("dur", FormatTextTrackDuration(spanSeconds));
      out.addAttribute("fill", "remove");
      out.closeElementSelfClosing();
    }
    out.closeElement();
  }
}

namespace {

void UnionRectBounds(const Rect& rect, bool* hasBounds, double* minX, double* minY, double* maxX,
                     double* maxY) {
  if (hasBounds == nullptr || minX == nullptr || minY == nullptr || maxX == nullptr ||
      maxY == nullptr || !IsFiniteRectBounds(rect)) {
    return;
  }
  const double left = static_cast<double>(rect.x);
  const double top = static_cast<double>(rect.y);
  const double right = left + static_cast<double>(rect.width);
  const double bottom = top + static_cast<double>(rect.height);
  if (!*hasBounds) {
    *minX = left;
    *minY = top;
    *maxX = right;
    *maxY = bottom;
    *hasBounds = true;
    return;
  }
  *minX = std::min(*minX, left);
  *minY = std::min(*minY, top);
  *maxX = std::max(*maxX, right);
  *maxY = std::max(*maxY, bottom);
}

bool ComputeDirectPathBounds(const Path* path, const SVGAnimationWriter* animator,
                             Rect* outBounds) {
  if (path == nullptr || path->data == nullptr || animator == nullptr || outBounds == nullptr) {
    return false;
  }
  const auto& points = path->data->points();
  if (points.empty()) {
    return false;
  }
  std::vector<const SVGAnimationBinding*> xBindings(points.size(), nullptr);
  std::vector<const SVGAnimationBinding*> yBindings(points.size(), nullptr);
  auto* list = animator->BindingsFor(path);
  if (list != nullptr) {
    for (const auto& binding : *list) {
      if (binding.channel == nullptr || binding.channel->valueType() != ChannelValueType::Float) {
        continue;
      }
      size_t index = 0;
      bool isX = false;
      if (!ParsePathPointChannel(binding.channel->name, &index, &isX) || index >= points.size()) {
        continue;
      }
      if (isX) {
        xBindings[index] = &binding;
      } else {
        yBindings[index] = &binding;
      }
    }
  }
  const Point position = path->renderPosition();
  const float scale = path->renderScale();
  if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(scale)) {
    return false;
  }
  double minX = 0;
  double minY = 0;
  double maxX = 0;
  double maxY = 0;
  bool hasBounds = false;
  for (size_t index = 0; index < points.size(); ++index) {
    const double baseX = static_cast<double>(points[index].x) * scale + position.x;
    const double baseY = static_cast<double>(points[index].y) * scale + position.y;
    double pointMinX = baseX;
    double pointMaxX = baseX;
    double pointMinY = baseY;
    double pointMaxY = baseY;
    const SVGAnimationBinding* bindings[2] = {xBindings[index], yBindings[index]};
    for (int axis = 0; axis < 2; ++axis) {
      const auto* binding = bindings[axis];
      if (binding == nullptr) {
        continue;
      }
      if (binding->animation == nullptr || binding->channel == nullptr) {
        return false;
      }
      SVGInterval range = {};
      if (!SVGAnimationWriter::ChannelValueRange(
              binding->channel, static_cast<double>(binding->animation->duration), &range)) {
        return false;
      }
      const double offset = axis == 0 ? position.x : position.y;
      const double first = range.low * scale + offset;
      const double second = range.high * scale + offset;
      if (!std::isfinite(first) || !std::isfinite(second)) {
        return false;
      }
      if (axis == 0) {
        pointMinX = std::min(pointMinX, std::min(first, second));
        pointMaxX = std::max(pointMaxX, std::max(first, second));
      } else {
        pointMinY = std::min(pointMinY, std::min(first, second));
        pointMaxY = std::max(pointMaxY, std::max(first, second));
      }
    }
    Rect pointRect = {};
    if (!MakeOutwardRect(pointMinX, pointMinY, pointMaxX, pointMaxY, &pointRect)) {
      return false;
    }
    UnionRectBounds(pointRect, &hasBounds, &minX, &minY, &maxX, &maxY);
  }
  if (!hasBounds) {
    return false;
  }
  return MakeOutwardRect(minX, minY, maxX, maxY, outBounds);
}

bool ComputeDirectPolystarBounds(const Polystar* star, const SVGAnimationWriter* animator,
                                 Rect* outBounds) {
  if (star == nullptr || animator == nullptr || outBounds == nullptr) {
    return false;
  }
  const auto* list = animator->BindingsFor(star);
  if (list == nullptr || list->empty()) {
    return false;
  }
  if (star->hasConstraints() || std::isfinite(star->width) || std::isfinite(star->height)) {
    return false;
  }
  if (!std::isfinite(star->pointCount) || !(star->pointCount > 0.0f) ||
      !std::isfinite(star->outerRadius) || !std::isfinite(star->innerRadius) ||
      !std::isfinite(star->outerRoundness) || !std::isfinite(star->innerRoundness) ||
      !std::isfinite(star->rotation)) {
    return false;
  }
  const bool isStar = star->type != PolystarType::Polygon;
  double pointLowerBound = std::floor(static_cast<double>(star->pointCount));
  if (isStar) {
    if (star->pointCount < 1.0f) {
      return false;
    }
    pointLowerBound = std::max(1.0, pointLowerBound);
  } else if (pointLowerBound < 3.0) {
    return false;
  }
  const Rect layout = star->layoutBounds();
  if (!IsFiniteRectBounds(layout) || !(layout.width > 0.0f) || !(layout.height > 0.0f)) {
    return false;
  }
  const float staticScale = star->renderScale();
  if (!std::isfinite(staticScale) || !(staticScale > 0.0f)) {
    return false;
  }
  const char* const names[] = {"position.x",     "position.y",     "outerRadius", "innerRadius",
                               "outerRoundness", "innerRoundness", "rotation"};
  constexpr size_t ChannelCount = sizeof(names) / sizeof(names[0]);
  bool bound[ChannelCount] = {};
  SVGInterval ranges[ChannelCount] = {};
  for (const auto& binding : *list) {
    if (binding.channel == nullptr || binding.animation == nullptr ||
        binding.channel->valueType() != ChannelValueType::Float) {
      return false;
    }
    size_t channelIndex = ChannelCount;
    for (size_t i = 0; i < ChannelCount; ++i) {
      if (binding.channel->name == names[i]) {
        channelIndex = i;
        break;
      }
    }
    if (channelIndex == ChannelCount) {
      return false;
    }
    SVGInterval range = {};
    if (!SVGAnimationWriter::ChannelValueRange(
            binding.channel, static_cast<double>(binding.animation->duration), &range) ||
        !std::isfinite(range.low) || !std::isfinite(range.high) || range.high < range.low) {
      return false;
    }
    bound[channelIndex] = true;
    ranges[channelIndex] = range;
  }
  bool hasPositionX = false;
  bool hasPositionY = false;
  double positionMinX = 0.0;
  double positionMaxX = 0.0;
  double positionMinY = 0.0;
  double positionMaxY = 0.0;
  if (std::isfinite(star->position.x)) {
    hasPositionX = true;
    positionMinX = positionMaxX = static_cast<double>(star->position.x);
  }
  if (std::isfinite(star->position.y)) {
    hasPositionY = true;
    positionMinY = positionMaxY = static_cast<double>(star->position.y);
  }
  if (bound[0]) {
    if (hasPositionX) {
      positionMinX = std::min(positionMinX, ranges[0].low);
      positionMaxX = std::max(positionMaxX, ranges[0].high);
    } else {
      positionMinX = ranges[0].low;
      positionMaxX = ranges[0].high;
      hasPositionX = true;
    }
  }
  if (bound[1]) {
    if (hasPositionY) {
      positionMinY = std::min(positionMinY, ranges[1].low);
      positionMaxY = std::max(positionMaxY, ranges[1].high);
    } else {
      positionMinY = ranges[1].low;
      positionMaxY = ranges[1].high;
      hasPositionY = true;
    }
  }
  double rawRadiusMax = 0.0;
  for (size_t i = 2; i < 4; ++i) {
    if (!isStar && i == 3) {
      continue;
    }
    const double base = static_cast<double>(i == 2 ? star->outerRadius : star->innerRadius);
    double low = base;
    double high = base;
    if (bound[i]) {
      low = std::min(low, ranges[i].low);
      high = std::max(high, ranges[i].high);
    }
    const double negativeTolerance = 1e-4 * std::max(1.0, std::fabs(high));
    if (low < -negativeTolerance) {
      return false;
    }
    rawRadiusMax = std::max({rawRadiusMax, std::fabs(low), std::fabs(high)});
  }
  double roundnessMax = 0.0;
  for (size_t i = 4; i < 6; ++i) {
    if (!isStar && i == 5) {
      continue;
    }
    const double base = static_cast<double>(i == 4 ? star->outerRoundness : star->innerRoundness);
    double low = base;
    double high = base;
    if (bound[i]) {
      low = std::min(low, ranges[i].low);
      high = std::max(high, ranges[i].high);
    }
    roundnessMax = std::max({roundnessMax, std::fabs(low), std::fabs(high)});
  }
  // Roundness offsets use angleStep * 0.5 for stars and angleStep * 0.25 for polygons; the
  // floored point count is a conservative lower bound for the angular step.
  const float pi = 3.14159265358979323846f;
  const float angleStep = isStar ? pi / static_cast<float>(pointLowerBound)
                                 : (2.0f * pi) / static_cast<float>(pointLowerBound);
  const double maxHalfAngleStep =
      static_cast<double>(angleStep) * (isStar ? 0.5 : 0.25) * (1.0 + 1e-5);
  const double controlFactor = roundnessMax * maxHalfAngleStep;
  if (!std::isfinite(controlFactor)) {
    return false;
  }
  // Every snapshot's scaled content box is centered in the fixed layout box, so the layout box
  // plus the cubic control offset bounds all rotations/radii at the base centre; the animated
  // position channel range covers the static render scale placement as well.
  constexpr double MinExtent = 5e-3;
  const double layoutWidth = static_cast<double>(layout.width);
  const double layoutHeight = static_cast<double>(layout.height);
  const double layoutCenterX = static_cast<double>(layout.x) + layoutWidth * 0.5;
  const double layoutCenterY = static_cast<double>(layout.y) + layoutHeight * 0.5;
  double layoutHalfX = 0.0;
  double layoutHalfY = 0.0;
  const bool fractionalStar = isStar && std::floor(star->pointCount) != star->pointCount;
  if (fractionalStar) {
    const double baseRadius = std::max(std::fabs(static_cast<double>(star->outerRadius)),
                                       std::fabs(static_cast<double>(star->innerRadius)));
    const double fallbackHalf = (baseRadius + MinExtent) * (4.0 + 3.0 * controlFactor);
    if (!std::isfinite(fallbackHalf)) {
      return false;
    }
    layoutHalfX = fallbackHalf;
    layoutHalfY = fallbackHalf;
  } else {
    layoutHalfX = layoutWidth * 0.5 + MinExtent + controlFactor * std::max(layoutHeight, MinExtent);
    layoutHalfY = layoutHeight * 0.5 + MinExtent + controlFactor * std::max(layoutWidth, MinExtent);
  }
  double minX = layoutCenterX - layoutHalfX;
  double maxX = layoutCenterX + layoutHalfX;
  double minY = layoutCenterY - layoutHalfY;
  double maxY = layoutCenterY + layoutHalfY;
  if (hasPositionX && hasPositionY) {
    const double scaledRadiusMax =
        std::max(rawRadiusMax * static_cast<double>(staticScale), MinExtent);
    const double positionHalf = scaledRadiusMax * (1.0 + controlFactor);
    if (!std::isfinite(scaledRadiusMax) || !std::isfinite(positionHalf)) {
      return false;
    }
    minX = std::min(minX, positionMinX - positionHalf);
    maxX = std::max(maxX, positionMaxX + positionHalf);
    minY = std::min(minY, positionMinY - positionHalf);
    maxY = std::max(maxY, positionMaxY + positionHalf);
  }
  return MakeOutwardRect(minX, minY, maxX, maxY, outBounds);
}

bool ComputeAnimatedPathBounds(const Element* entrySource,
                               const std::vector<const Element*>& entrySources,
                               const SVGSampledDataTrack& track, bool directPath,
                               bool directPolystar, const SVGAnimationWriter* animator,
                               Rect* outBounds) {
  if (outBounds == nullptr) {
    return false;
  }
  double minX = 0;
  double minY = 0;
  double maxX = 0;
  double maxY = 0;
  bool hasBounds = false;
  if (!track.values.empty()) {
    // PathData::getBounds is the control-point box; SMIL interpolates the sampled d control
    // points linearly between keyed values, so the union bounds every intermediate frame.
    for (const auto& value : track.values) {
      PathData data = PathDataFromSVGString(value);
      if (data.isEmpty()) {
        return false;
      }
      Rect bounds = data.getBounds();
      UnionRectBounds(bounds, &hasBounds, &minX, &minY, &maxX, &maxY);
    }
    if (!hasBounds) {
      return false;
    }
    return MakeOutwardRect(minX, minY, maxX, maxY, outBounds);
  }
  const Element* source = entrySource;
  if (source == nullptr && entrySources.size() == 1) {
    source = entrySources.front();
  }
  if (directPath && source != nullptr && source->nodeType() == NodeType::Path) {
    return ComputeDirectPathBounds(static_cast<const Path*>(source), animator, outBounds);
  }
  if (directPolystar && source != nullptr && source->nodeType() == NodeType::Polystar) {
    return ComputeDirectPolystarBounds(static_cast<const Polystar*>(source), animator, outBounds);
  }
  return false;
}

}  // namespace

void SVGDocumentEmitter::writePathFillElement(XMLBuilder& out, const std::string& data,
                                              const Rect& bounds, const Matrix& m,
                                              const FillStrokeInfo& fs, float alpha,
                                              const Element* source, bool dataAnimated,
                                              const SVGSampledDataTrack& dataTrack, bool directPath,
                                              bool directPolystar) {
  FillStrokeInfo fillOnly = {};
  fillOnly.fill = fs.fill;
  out.openElement("path");
  applyElementIdentity(out, source, fillOnly);
  std::string transform =
      _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  out.addAttribute("d", data);
  _currentPaintMatrix = _baseTransform * _currentPaintSpace;
  applyPainters(out, fillOnly, bounds, alpha);
  const bool childrenNeeded = hasPendingElementAnimates(fillOnly, source, false) || dataAnimated;
  if (!childrenNeeded) {
    out.closeElementSelfClosing();
    return;
  }
  out.closeElementStart();
  writePendingElementAnimates(out, fillOnly, alpha, source, false);
  if (dataAnimated && _currentEntry != nullptr) {
    writePathDataAnimates(out, *_currentEntry, dataTrack, directPath, directPolystar);
  }
  out.closeElement();
}

void SVGDocumentEmitter::writePath(XMLBuilder& out, const Path* path, const FillStrokeInfo& fs,
                                   const Matrix& m, float alpha) {
  if (path == nullptr || path->data == nullptr || path->data->isEmpty()) {
    return;
  }
  if (_animator != nullptr && _currentEntry != nullptr && _currentEntry->source != nullptr &&
      _currentEntry->source->nodeType() == NodeType::Polystar) {
    const auto* binding = _animator->FindBinding(_currentEntry->source, "pointCount");
    if (binding != nullptr && binding->channel != nullptr && binding->animation != nullptr &&
        binding->playing) {
      writePolystarPointCountBranches(out, static_cast<const Polystar*>(_currentEntry->source), fs,
                                      m, alpha);
      return;
    }
  }
  auto renderPos = path->renderPosition();
  float scale = path->renderScale();
  bool needsBaking = (renderPos.x != 0.0f || renderPos.y != 0.0f || scale != 1.0f);

  PathData baked = PathDataFromSVGString("");
  if (needsBaking) {
    baked = *path->data;
    Matrix bakeMatrix = Matrix::Translate(renderPos.x, renderPos.y) * Matrix::Scale(scale, scale);
    baked.transform(bakeMatrix);
  }
  PathData& emitted = needsBaking ? baked : *path->data;
  std::string originalPathData = PathDataToSVGString(emitted);
  std::string pathData = originalPathData;

  const bool strokePositive = fs.stroke != nullptr && fs.stroke->width > 0.0f;
  const auto strokeDash = BuildStrokeDashPattern(fs.stroke);
  if (strokePositive && strokeDash.result == DashPatternResult::Invalid) {
    report("stroke dash pattern is invalid.", "stroke-dash-invalid", SVGDiagnosticAction::Rejected,
           _currentEntry == nullptr ? nullptr : _currentEntry->source);
    return;
  }
  const bool adaptiveDash = strokePositive && strokeDash.result == DashPatternResult::Pattern &&
                            strokeDash.pattern.mode == DashMode::Adaptive;
  const bool alignedStroke = strokePositive && fs.stroke->align != StrokeAlign::Center;
  const bool strokeAnimated =
      _animator != nullptr && _animator->HasPainterAnimates(nullptr, fs.stroke);
  _currentShapeGeometryAnimated = false;
  SVGSampledDataTrack dataTrack = {};
  bool directPath = false;
  bool directPolystar = false;
  bool dataAnimated =
      _currentEntry != nullptr &&
      hasPathDataAnimation(*_currentEntry, &dataTrack, &directPath, &directPolystar);
  const Element* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
  const auto dashWidthChange = !adaptiveDash && strokePositive && _animator != nullptr
                                   ? _animator->ClassifyStrokeDashWidth(fs.stroke)
                                   : SVGStrokeDashWidthChange::None;
  if ((dashWidthChange == SVGStrokeDashWidthChange::FixedUnsupported ||
       dashWidthChange == SVGStrokeDashWidthChange::AdaptiveConflict) &&
      reportAdaptiveDashAnimationConflict(
          dashWidthChange == SVGStrokeDashWidthChange::FixedUnsupported
              ? "fixed dashed stroke width crosses square-cap dash thresholds without a provable "
                "discrete stroke-dasharray."
              : "adaptive dashed stroke cannot be materialized without freezing animation.",
          source, false)) {
    return;
  }
  const Rect pathBounds = needsBaking ? baked.getBounds() : path->data->getBounds();
  if (dataAnimated && adaptiveDash) {
    if (reportAdaptiveDashAnimationConflict(
            "adaptive dashed stroke cannot be materialized while path data is animated.", source,
            true)) {
      return;
    }
    if (fs.fill != nullptr) {
      writePathFillElement(out, originalPathData, pathBounds, m, fs, alpha, source, dataAnimated,
                           dataTrack, directPath, directPolystar);
    }
    return;
  }
  if (alignedStroke && adaptiveDash &&
      (dataAnimated || strokeAnimated || StrokeHasDashOffsetAnimation(_animator, fs.stroke))) {
    if (reportAdaptiveDashAnimationConflict(
            "adaptive dashed stroke cannot be materialized without freezing animation.", source,
            false)) {
      return;
    }
    if (fs.fill != nullptr) {
      writePathFillElement(out, originalPathData, pathBounds, m, fs, alpha, source, false,
                           dataTrack, directPath, directPolystar);
    }
    tgfx::Path geometry = ToTGFX(emitted);
    writeAlignedStrokeBand(out, geometry, fs.stroke, m, fs, alpha);
    return;
  }
  const bool nativeAligned = alignedStroke && !adaptiveDash;
  if (alignedStroke && !nativeAligned) {
    if (fs.fill != nullptr) {
      writePathFillElement(out, originalPathData, pathBounds, m, fs, alpha, source, false,
                           dataTrack, directPath, directPolystar);
    }
    tgfx::Path geometry = ToTGFX(emitted);
    writeAlignedStrokeBand(out, geometry, fs.stroke, m, fs, alpha);
    return;
  }
  if (nativeAligned) {
    tgfx::StrokeAlignmentPlan plan = {};
    if (!ResolveStrokeAlignmentPlan(fs.stroke, &plan) ||
        plan.clipMode == tgfx::StrokeClipMode::None || !(plan.widthScale > 0.0f)) {
      report("stroke alignment plan is invalid.", "stroke-align-invalid",
             SVGDiagnosticAction::Rejected, source);
      return;
    }
    const float displayStrokeWidth = fs.stroke->width * plan.widthScale * _paintLengthScale;
    if (!std::isfinite(displayStrokeWidth) || !(displayStrokeWidth > 0.0f)) {
      report("stroke alignment plan is invalid.", "stroke-align-invalid",
             SVGDiagnosticAction::Rejected, source);
      return;
    }
    if (fs.fill != nullptr) {
      writePathFillElement(out, originalPathData, pathBounds, m, fs, alpha, source, dataAnimated,
                           dataTrack, directPath, directPolystar);
    }
    Rect alignmentBounds = emitted.getBounds();
    bool alignmentBoundsProved = IsFiniteRectBounds(alignmentBounds);
    if (dataAnimated && _currentEntry != nullptr) {
      Rect animatedBounds = {};
      alignmentBoundsProved =
          ComputeAnimatedPathBounds(_currentEntry->source, _currentEntry->sources, dataTrack,
                                    directPath, directPolystar, _animator, &animatedBounds);
      if (alignmentBoundsProved) {
        alignmentBounds = animatedBounds;
      }
    }
    const Matrix elementTransform = _baseTransform * m;
    const std::string defId = writeStrokeAlignmentDefs(
        originalPathData, alignmentBoundsProved ? &alignmentBounds : nullptr, fs.stroke,
        plan.widthScale, plan.clipMode, dataAnimated ? &dataTrack : nullptr, directPath,
        directPolystar);
    if (defId.empty()) {
      return;
    }
    FillStrokeInfo strokeFs = fs;
    strokeFs.fill = nullptr;
    out.openElement("path");
    applyElementIdentity(out, source, strokeFs);
    std::string transform =
        _suppressElementTransform ? std::string() : MatrixToSVGTransform(elementTransform);
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
    if (plan.clipMode == tgfx::StrokeClipMode::ClipOriginal) {
      out.addAttribute("clip-path", "url(#" + defId + ")");
    } else {
      out.addAttribute("mask", "url(#" + defId + ")");
    }
    out.addAttribute("d", pathData);
    _currentPaintMatrix = _baseTransform * _currentPaintSpace;
    const float savedStrokeWidthScale = _strokeWidthScale;
    const bool savedAlignedHost = _animatedAlignedStrokeHost;
    _strokeWidthScale = plan.widthScale;
    _animatedAlignedStrokeHost = true;
    applyPainters(out, strokeFs, pathBounds, alpha);
    _animatedAlignedStrokeHost = savedAlignedHost;
    _strokeWidthScale = savedStrokeWidthScale;
    const bool childrenNeeded = hasPendingElementAnimates(strokeFs, source, false) || dataAnimated;
    if (!childrenNeeded) {
      out.closeElementSelfClosing();
      return;
    }
    out.closeElementStart();
    writePendingElementAnimates(out, strokeFs, alpha, source, false);
    if (dataAnimated && _currentEntry != nullptr) {
      writePathDataAnimates(out, *_currentEntry, dataTrack, directPath, directPolystar);
    }
    out.closeElement();
    return;
  }
  if (adaptiveDash) {
    const bool strokeConflict = StrokeHasDashOffsetAnimation(_animator, fs.stroke) ||
                                AdaptiveDashWidthChangesPattern(fs.stroke, _animator);
    if (strokeConflict &&
        reportAdaptiveDashAnimationConflict(
            "adaptive dashed stroke cannot be materialized without freezing animation.", source,
            false)) {
      return;
    }
    tgfx::Path tgfxPath = ToTGFX(emitted);
    bool materialized = true;
    bool strokeEmpty = false;
    std::string dashedData = {};
    if (!tgfxPath.isEmpty()) {
      if (!ApplyDashPatternToPath(&tgfxPath, fs.stroke, strokeDash.pattern)) {
        if (reportAdaptiveDashMaterializeFailure("adaptive stroke dash could not be materialized.",
                                                 source)) {
          return;
        }
        materialized = false;
      } else if (tgfxPath.isEmpty()) {
        strokeEmpty = true;
      } else if (!TGFXPathToSVGString(tgfxPath, &dashedData, 200000,
                                      0.25f / std::max(scale, 1e-6f))) {
        if (reportAdaptiveDashMaterializeFailure("adaptive stroke dash could not be materialized.",
                                                 source)) {
          return;
        }
        materialized = false;
      }
    } else {
      strokeEmpty = true;
    }
    if (fs.fill != nullptr) {
      writePathFillElement(out, originalPathData, pathBounds, m, fs, alpha, source, false,
                           dataTrack, directPath, directPolystar);
    }
    if (!materialized || strokeEmpty) {
      return;
    }
    Stroke frozenStroke = *fs.stroke;
    FillStrokeInfo strokeAnimFs = {};
    strokeAnimFs.stroke = fs.stroke;
    if (strokeConflict) {
      strokeAnimFs.stroke = &frozenStroke;
    }
    FillStrokeInfo identityFs = {};
    identityFs.stroke = fs.stroke;
    std::string transform =
        _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
    out.openElement("path");
    applyElementIdentity(out, source, identityFs);
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
    out.addAttribute("d", dashedData);
    _currentPaintMatrix = _baseTransform * _currentPaintSpace;
    Stroke clearedStroke = *fs.stroke;
    clearedStroke.dashes.clear();
    clearedStroke.dashOffset = 0.0f;
    FillStrokeInfo clearedFs = {};
    clearedFs.stroke = &clearedStroke;
    applyPainters(out, clearedFs, pathBounds, alpha);
    if (!hasPendingElementAnimates(strokeAnimFs, source, false)) {
      out.closeElementSelfClosing();
      return;
    }
    out.closeElementStart();
    writePendingElementAnimates(out, strokeAnimFs, alpha, source, false);
    out.closeElement();
    return;
  }
  bool childrenNeeded = hasPendingElementAnimates(fs, source, false) || dataAnimated;
  out.openElement("path");
  applyElementIdentity(out, source, fs);
  std::string transform =
      _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  out.addAttribute("d", pathData);
  _currentPaintMatrix = _baseTransform * _currentPaintSpace;
  applyPainters(out, fs, pathBounds, alpha);
  if (!childrenNeeded) {
    out.closeElementSelfClosing();
    return;
  }
  out.closeElementStart();
  writePendingElementAnimates(out, fs, alpha, source, false);
  if (dataAnimated && _currentEntry != nullptr) {
    writePathDataAnimates(out, *_currentEntry, dataTrack, directPath, directPolystar);
  }
  out.closeElement();
}

bool SVGDocumentEmitter::canEmitNativeText(const Text* text) const {
  if (text == nullptr || text->text.empty() || text->fontFamily.empty() ||
      ContainsPrivateUse(text->text)) {
    return false;
  }
  if (text->text.find('\n') != std::string::npos || text->text.find('\t') != std::string::npos ||
      HasRTLParagraphBase(text->text)) {
    return false;
  }
  if (text->glyphRuns.empty()) {
    const auto* layoutRuns = LayerBuilder::GetLayoutGlyphRuns(text);
    if (layoutRuns == nullptr || layoutRuns->size() != 1) {
      return false;
    }
    const auto& run = layoutRuns->front();
    if (!run.xforms.empty() || run.font.getTypeface() == nullptr ||
        !std::isfinite(run.font.getSize()) || run.font.getSize() <= 0.0f) {
      return false;
    }
    return !run.glyphs.empty() && run.positions.size() >= run.glyphs.size();
  }
  if (HasMultipleTextBaselines(text)) {
    return false;
  }
  for (const auto* run : text->glyphRuns) {
    if (run == nullptr || run->font == nullptr || run->glyphs.empty() ||
        run->font->unitsPerEm <= 0) {
      return false;
    }
    if (!std::isfinite(run->fontSize) || run->fontSize <= 0.0f) {
      return false;
    }
    float scale = run->fontSize / static_cast<float>(run->font->unitsPerEm);
    float penX = 0.0f;
    for (size_t index = 0; index < run->glyphs.size(); ++index) {
      if (GlyphHasLocalTransform(run, index)) {
        return false;
      }
      auto glyphID = run->glyphs[index];
      const Glyph* glyph = nullptr;
      if (glyphID != 0 && glyphID <= run->font->glyphs.size()) {
        glyph = run->font->glyphs[glyphID - 1];
      }
      float advance = glyph == nullptr ? 0.0f : glyph->advance * scale;
      if (index < run->positions.size()) {
        if (std::fabs(run->positions[index].x - penX) > 0.01f ||
            std::fabs(run->positions[index].y) > 0.01f) {
          return false;
        }
      }
      penX += advance;
    }
  }
  return true;
}

namespace {

bool SliceUtf8ByCodepointCounts(const std::string& text, const std::vector<size_t>& counts,
                                std::vector<std::string>* slices) {
  if (slices == nullptr) {
    return false;
  }
  slices->clear();
  slices->reserve(counts.size());
  size_t index = 0;
  for (auto count : counts) {
    size_t start = index;
    for (size_t i = 0; i < count; ++i) {
      uint32_t codePoint = 0;
      if (index >= text.size() || !DecodeSVGUtf8CodePoint(text, &index, &codePoint)) {
        return false;
      }
    }
    slices->push_back(text.substr(start, index - start));
  }
  return index == text.size();
}

void ApplyGlyphStrokeGeometryAttributes(XMLBuilder& out, const Stroke* stroke, float width) {
  if (width != 1.0f) {
    out.addAttribute("stroke-width", FloatToString(width));
  }
  if (stroke->cap == LineCap::Round) {
    out.addAttribute("stroke-linecap", "round");
  } else if (stroke->cap == LineCap::Square) {
    out.addAttribute("stroke-linecap", "square");
  }
  if (stroke->join == LineJoin::Round) {
    out.addAttribute("stroke-linejoin", "round");
  } else if (stroke->join == LineJoin::Bevel) {
    out.addAttribute("stroke-linejoin", "bevel");
  }
  if (stroke->join == LineJoin::Miter && stroke->miterLimit != 4.0f) {
    out.addAttribute("stroke-miterlimit", FloatToString(stroke->miterLimit));
  }
}

bool BuildAdaptiveGlyphStrokeData(const GlyphDrawItem& item, const Stroke* stroke,
                                  const DashPattern& pattern, std::string* data, bool* empty) {
  if (data == nullptr || empty == nullptr || stroke == nullptr || item.pathData == nullptr) {
    return false;
  }
  *empty = true;
  data->clear();
  tgfx::Path path = ToTGFX(*item.pathData);
  path.transform(ToTGFX(item.transform));
  if (path.isEmpty()) {
    return true;
  }
  if (!ApplyDashPatternToPath(&path, stroke, pattern)) {
    return false;
  }
  if (path.isEmpty()) {
    return true;
  }
  if (!TGFXPathToSVGString(path, data, 200000, 0.01f) || data->empty()) {
    return false;
  }
  *empty = false;
  return true;
}

void AddNativeStrokeAttributes(XMLBuilder& out, const FillStrokeInfo& fs, float alpha) {
  if (fs.stroke == nullptr || fs.stroke->width <= 0.0f) {
    return;
  }
  if (fs.stroke->join == LineJoin::Miter) {
    out.addAttribute("stroke-linejoin", "miter");
  }
  float colorAlpha = 1.0f;
  if (fs.stroke->color != nullptr && fs.stroke->color->nodeType() == NodeType::SolidColor) {
    colorAlpha = static_cast<const SolidColor*>(fs.stroke->color)->color.alpha;
  }
  float effective = fs.stroke->alpha * alpha * colorAlpha;
  if (effective >= 1.0f) {
    out.addAttribute("stroke-opacity", "1");
  }
}

bool CanEmitVariantNativeText(const Text* text, const std::string& content,
                              const std::vector<TextLayoutGlyphRun>& layoutRuns) {
  if (text == nullptr || content.empty() || text->fontFamily.empty() ||
      ContainsPrivateUse(content)) {
    return false;
  }
  if (content.find('\n') != std::string::npos || content.find('\t') != std::string::npos ||
      HasRTLParagraphBase(content)) {
    return false;
  }
  if (layoutRuns.size() != 1) {
    return false;
  }
  const auto& run = layoutRuns.front();
  if (!run.xforms.empty() || run.font.getTypeface() == nullptr ||
      !std::isfinite(run.font.getSize()) || run.font.getSize() <= 0.0f || run.glyphs.empty() ||
      run.positions.size() < run.glyphs.size()) {
    return false;
  }
  size_t codePointCount = 0;
  size_t index = 0;
  while (index < content.size()) {
    uint32_t codePoint = 0;
    if (!DecodeSVGUtf8CodePoint(content, &index, &codePoint)) {
      return false;
    }
    ++codePointCount;
  }
  return codePointCount == run.glyphs.size();
}

bool BuildRuntimeNativeRunSpec(const Text* text, const std::string& content,
                               const std::vector<TextLayoutGlyphRun>& layoutRuns,
                               const Point& renderPos, SVGNativeTextRunSpec* spec) {
  if (text == nullptr || spec == nullptr || layoutRuns.size() != 1) {
    return false;
  }
  const auto& layoutRun = layoutRuns.front();
  SVGNativeTextRunSpec result = {};
  result.text = content;
  const size_t count = std::min(layoutRun.glyphs.size(), layoutRun.positions.size());
  for (size_t i = 0; i < count; ++i) {
    auto p = layoutRun.positions[i];
    if (i > 0) {
      result.xList += ' ';
      result.yList += ' ';
    }
    result.xList += FloatToString(renderPos.x + p.x);
    result.yList += FloatToString(renderPos.y + p.y);
  }
  if (result.xList.empty()) {
    return false;
  }
  auto fontSize = layoutRun.font.getSize();
  if (!std::isfinite(fontSize) || fontSize <= 0.0f) {
    fontSize = text->renderFontSize();
  }
  if (!std::isfinite(fontSize) || fontSize <= 0.0f) {
    return false;
  }
  auto fontStyle = ResolveSVGTextFontStyle(text->fontStyle, text->fauxBold, text->fauxItalic);
  result.fontSize = fontSize;
  result.family = text->fontFamily;
  result.weight = std::move(fontStyle.weight);
  result.style = std::move(fontStyle.style);
  *spec = std::move(result);
  return true;
}

}  // namespace

void SVGDocumentEmitter::writeNativeText(XMLBuilder& out, const Text* text,
                                         const FillStrokeInfo& fs, const Matrix& m, float alpha,
                                         const std::vector<GlyphTransformOverride>& transforms,
                                         bool* handled) {
  *handled = false;
  if (HasValidGlyphTransform(transforms) || !canEmitNativeText(text)) {
    return;
  }
  if (fs.textBox != nullptr && (fs.textBox->writingMode == WritingMode::Vertical ||
                                fs.textBox->textAlign == TextAlign::Justify)) {
    return;
  }
  auto renderPos = text->renderPosition();
  std::vector<SVGNativeTextRunSpec> runs = {};
  if (text->glyphRuns.empty()) {
    const auto* layoutRuns = LayerBuilder::GetLayoutGlyphRuns(text);
    if (layoutRuns == nullptr || layoutRuns->empty()) {
      return;
    }
    SVGNativeTextRunSpec spec = {};
    if (!BuildRuntimeNativeRunSpec(text, text->text, *layoutRuns, renderPos, &spec)) {
      return;
    }
    runs.push_back(std::move(spec));
  } else {
    if (fs.textBox != nullptr) {
      renderPos.x += fs.textBox->padding.left;
      renderPos.y += fs.textBox->padding.top;
    }
    const bool singleRun = text->glyphRuns.size() == 1;
    std::vector<size_t> counts = {};
    counts.reserve(text->glyphRuns.size());
    for (const auto* run : text->glyphRuns) {
      counts.push_back(run == nullptr ? 0 : run->glyphs.size());
    }
    std::vector<std::string> slices = {};
    if (!singleRun && !SliceUtf8ByCodepointCounts(text->text, counts, &slices)) {
      return;
    }
    for (size_t runIndex = 0; runIndex < text->glyphRuns.size(); ++runIndex) {
      const auto* run = text->glyphRuns[runIndex];
      if (run == nullptr || run->font == nullptr || run->glyphs.empty()) {
        return;
      }
      SVGNativeTextRunSpec spec = {};
      spec.text = singleRun ? text->text : slices[runIndex];
      spec.fontSize = run->fontSize > 0.0f ? run->fontSize : text->renderFontSize();
      if (!std::isfinite(spec.fontSize) || spec.fontSize <= 0.0f) {
        return;
      }
      auto fontStyle = ResolveSVGTextFontStyle(text->fontStyle, text->fauxBold, text->fauxItalic);
      spec.weight = std::move(fontStyle.weight);
      spec.style = std::move(fontStyle.style);
      float scale = run->fontSize / static_cast<float>(run->font->unitsPerEm);
      float cursorX = run->x;
      for (size_t index = 0; index < run->glyphs.size(); ++index) {
        auto glyphID = run->glyphs[index];
        float advance = 0.0f;
        if (glyphID != 0 && glyphID <= run->font->glyphs.size() &&
            run->font->glyphs[glyphID - 1] != nullptr) {
          advance = run->font->glyphs[glyphID - 1]->advance * scale;
        }
        auto placement = ResolveGlyphRunPlacement(*run, index, advance, cursorX);
        cursorX += advance;
        if (index > 0) {
          spec.xList += ' ';
          spec.yList += ' ';
        }
        spec.xList += FloatToString(renderPos.x + placement.transform.tx);
        spec.yList += FloatToString(renderPos.y + placement.transform.ty);
      }
      spec.family = text->fontFamily;
      runs.push_back(std::move(spec));
    }
  }
  if (!emitNativeTextRuns(out, text, runs, fs, m, alpha)) {
    return;
  }
  *handled = true;
}

bool SVGDocumentEmitter::emitNativeTextRuns(XMLBuilder& out, const Text* text,
                                            const std::vector<SVGNativeTextRunSpec>& runs,
                                            const FillStrokeInfo& fs, const Matrix& m,
                                            float alpha) {
  if (runs.empty()) {
    return false;
  }
  const float hostFontSize = runs.front().fontSize;
  SVGTextFontStyle hostFontStyle = {};
  hostFontStyle.weight = runs.front().weight;
  hostFontStyle.style = runs.front().style;
  const bool multiRun = runs.size() > 1;
  out.openElement("text");
  applyElementIdentity(out, _currentEntry == nullptr ? nullptr : _currentEntry->source, fs);
  std::string transform =
      _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  if (!multiRun) {
    out.addRequiredAttribute("x", runs.front().xList);
    out.addRequiredAttribute("y", runs.front().yList);
  }
  WriteSVGTextAttributes(out, runs.front().family, {}, hostFontSize, hostFontStyle,
                         text->letterSpacing);
  std::string allText = {};
  for (const auto& run : runs) {
    allText += run.text;
  }
  if (allText.find_first_of(" \t\n\r") != std::string::npos) {
    out.addAttribute("xml:space", "preserve");
  }
  applyPainters(out, fs, {}, alpha);
  AddNativeStrokeAttributes(out, fs, alpha);
  if (!textNeedsChildAnimates(text, fs)) {
    if (!multiRun) {
      out.closeElementWithText(runs.front().text);
    } else {
      out.beginInline();
      out.closeElementStart();
      for (const auto& run : runs) {
        WriteTextRunSpan(out, run, false, false, hostFontSize, hostFontStyle);
      }
      out.closeElement();
      out.endInline(true);
    }
    return true;
  }
  out.beginInline();
  out.closeElementStart();
  const Element* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
  writePendingElementAnimates(out, fs, alpha, source, false);
  if (_animator != nullptr && _animator->HasTextPositionAnimates(text)) {
    _animator->WriteTextPositionAnimates(out, text);
  }
  if (!multiRun) {
    out.addTextContent(runs.front().text);
  } else {
    for (const auto& run : runs) {
      WriteTextRunSpan(out, run, false, false, hostFontSize, hostFontStyle);
    }
  }
  out.closeElement();
  out.endInline(true);
  return true;
}

bool SVGDocumentEmitter::writeAuthoredNativeText(
    XMLBuilder& out, const Text* text, const FillStrokeInfo& fs, const Matrix& m, float alpha,
    const std::vector<GlyphTransformOverride>& transforms) {
  if (text == nullptr || text->text.empty() || ContainsPrivateUse(text->text) ||
      HasValidGlyphTransform(transforms)) {
    return false;
  }
  auto renderPos = text->renderPosition();
  if (fs.textBox != nullptr) {
    renderPos.x += fs.textBox->padding.left;
    renderPos.y += fs.textBox->padding.top;
  }
  float fontSize = text->renderFontSize();
  if (!std::isfinite(fontSize) || fontSize <= 0.0f) {
    fontSize = text->fontSize;
  }
  if (!std::isfinite(fontSize) || fontSize <= 0.0f) {
    return false;
  }
  const auto fontStyle = ResolveSVGTextFontStyle(text->fontStyle, text->fauxBold, text->fauxItalic);
  float lineHeight = fontSize * 1.2f;
  size_t lineStart = 0;
  size_t lineIndex = 0;
  bool emitted = false;
  while (lineStart <= text->text.size()) {
    size_t lineEnd = text->text.find('\n', lineStart);
    std::string lineText = text->text.substr(
        lineStart, lineEnd == std::string::npos ? std::string::npos : lineEnd - lineStart);
    if (!lineText.empty() && lineText.back() == '\r') {
      lineText.pop_back();
    }
    if (!lineText.empty()) {
      out.openElement("text");
      applyElementIdentity(out, _currentEntry == nullptr ? nullptr : _currentEntry->source, fs);
      std::string transform =
          _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
      if (!transform.empty()) {
        out.addAttribute("transform", transform);
      }
      if (fs.textBox != nullptr && fs.textBox->writingMode == WritingMode::Vertical) {
        out.addAttribute("writing-mode", "vertical-rl");
      }
      out.addRequiredAttribute("x", FloatToString(renderPos.x));
      out.addRequiredAttribute(
          "y", FloatToString(renderPos.y + static_cast<float>(lineIndex) * lineHeight));
      WriteSVGTextAttributes(out, text->fontFamily, {}, fontSize, fontStyle, text->letterSpacing);
      if (lineText.find_first_of(" \t\n\r") != std::string::npos) {
        out.addAttribute("xml:space", "preserve");
      }
      applyPainters(out, fs, {}, alpha);
      AddNativeStrokeAttributes(out, fs, alpha);
      finishTextElement(out, text, fs, alpha, lineText);
      emitted = true;
    }
    if (lineEnd == std::string::npos) {
      break;
    }
    lineStart = lineEnd + 1;
    ++lineIndex;
  }
  return emitted;
}

void SVGDocumentEmitter::writeWoff2Text(XMLBuilder& out, const Text* text, const FillStrokeInfo& fs,
                                        const Matrix& m, float alpha,
                                        const std::vector<GlyphTransformOverride>& transforms,
                                        bool* handled) {
  *handled = false;
  // Bidi reordering cannot be reproduced by positional <text> glyphs, so those layouts stay on
  // the vector outline path.
  if (text == nullptr || text->text.empty() || text->glyphRuns.empty() || _host == nullptr ||
      ContainsBidiReorderingCodePoint(text->text)) {
    return;
  }
  auto renderPos = text->renderPosition();
  if (fs.textBox != nullptr) {
    renderPos.x += fs.textBox->padding.left;
    renderPos.y += fs.textBox->padding.top;
  }
  std::vector<SVGNativeTextRunSpec> runs = {};
  size_t glyphOrdinal = 0;
  // Provenance pins unmapped glyph runs to the generated face's PUA cmap so the DOM text keeps
  // one character per source glyph.
  const bool puaFallbackAllowed = _includeProvenance && CanEmitPuaFallbackText(text);
  bool usedPuaFallback = false;
  for (const auto* run : text->glyphRuns) {
    if (run == nullptr || run->font == nullptr || run->glyphs.empty()) {
      return;
    }
    const auto* result = _host->matchedWoff2Font(run->font);
    if (result == nullptr || result->unitsPerEm == 0 || result->designScale <= 0.0f ||
        run->font->unitsPerEm <= 0) {
      return;
    }
    const float scale = run->fontSize / static_cast<float>(run->font->unitsPerEm);
    const float fontSize = scale * static_cast<float>(result->unitsPerEm) / result->designScale;
    if (!std::isfinite(fontSize) || fontSize <= 0.0f) {
      return;
    }
    SVGNativeTextRunSpec spec = {};
    spec.fontSize = fontSize;
    spec.family = result->familyName;
    spec.overrideFamily = true;
    auto fontStyle = ResolveSVGTextFontStyle(text->fontStyle, text->fauxBold, text->fauxItalic);
    spec.weight = std::move(fontStyle.weight);
    spec.style = std::move(fontStyle.style);
    float cursorX = run->x;
    for (size_t index = 0; index < run->glyphs.size(); ++index) {
      uint16_t glyphID = run->glyphs[index];
      if (glyphID == 0 || GlyphHasLocalTransform(run, index) ||
          glyphID > run->font->glyphs.size() || run->font->glyphs[glyphID - 1] == nullptr) {
        return;
      }
      uint32_t mappedCodePoint = 0;
      auto mapped = result->glyphToUnicode.find(glyphID);
      if (mapped != result->glyphToUnicode.end() && IsDirectUnicode(mapped->second)) {
        mappedCodePoint = mapped->second;
      } else if (puaFallbackAllowed && glyphID <= 0xF900u - 0xE000u) {
        mappedCodePoint = 0xE000u + static_cast<uint32_t>(glyphID) - 1u;
        usedPuaFallback = true;
      } else {
        return;
      }
      const Glyph* glyph = run->font->glyphs[glyphID - 1];
      float advance = glyph->advance * scale;
      auto placement = ResolveGlyphRunPlacement(*run, index, advance, cursorX);
      cursorX += advance;
      // The embedded face bakes Glyph.offset into each outline, so x/y only carries the pen
      // position; adding the offset again would translate the glyph twice.
      float x = renderPos.x + placement.position.x;
      float y = renderPos.y + placement.position.y;
      const size_t absoluteGlyph = glyphOrdinal + index;
      if (absoluteGlyph < transforms.size() && transforms[absoluteGlyph].valid) {
        const auto& override = transforms[absoluteGlyph].transform;
        // The x/y list only moves the pen; rotated, skewed or differently scaled glyph bases
        // cannot be carried by the shared font-size.
        if (!GlyphTransformMatchesScale(override, scale)) {
          return;
        }
        x = override.tx;
        y = override.ty;
      }
      if (!std::isfinite(x) || !std::isfinite(y)) {
        return;
      }
      AppendUtf8CodePoint(&spec.text, mappedCodePoint);
      if (index > 0) {
        spec.xList += ' ';
        spec.yList += ' ';
      }
      spec.xList += FloatToString(x);
      spec.yList += FloatToString(y);
    }
    if (spec.text.empty()) {
      glyphOrdinal += run->glyphs.size();
      continue;
    }
    runs.push_back(std::move(spec));
    glyphOrdinal += run->glyphs.size();
  }
  if (runs.empty()) {
    return;
  }
  std::string mappedText = {};
  for (const auto& run : runs) {
    mappedText += run.text;
  }
  if (!usedPuaFallback && mappedText != text->text) {
    return;
  }
  const bool multiRun = runs.size() > 1;
  const float hostFontSize = runs.front().fontSize;
  SVGTextFontStyle hostFontStyle = {};
  hostFontStyle.weight = runs.front().weight;
  hostFontStyle.style = runs.front().style;
  out.openElement("text");
  applyElementIdentity(out, _currentEntry == nullptr ? nullptr : _currentEntry->source, fs);
  std::string transform =
      _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  if (fs.textBox != nullptr && fs.textBox->writingMode == WritingMode::Vertical) {
    out.addAttribute("writing-mode", "vertical-rl");
  }
  if (!multiRun) {
    out.addRequiredAttribute("x", runs.front().xList);
    out.addRequiredAttribute("y", runs.front().yList);
  }
  WriteSVGTextAttributes(out, runs.front().family, text->fontFamily, hostFontSize, hostFontStyle,
                         text->letterSpacing);
  if (!multiRun && runs.front().text.find_first_of(" \t\n\r") == std::string::npos) {
    // Preserve authored spaces in multi-run text as well.
  } else {
    out.addAttribute("xml:space", "preserve");
  }
  applyPainters(out, fs, {}, alpha);
  AddNativeStrokeAttributes(out, fs, alpha);
  if (!textNeedsChildAnimates(text, fs)) {
    if (!multiRun) {
      out.closeElementWithText(runs.front().text);
    } else {
      out.beginInline();
      out.closeElementStart();
      for (const auto& run : runs) {
        WriteTextRunSpan(out, run, true, true, hostFontSize, hostFontStyle);
      }
      out.closeElement();
      out.endInline(true);
    }
    *handled = true;
    return;
  }
  out.beginInline();
  out.closeElementStart();
  const Element* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
  writePendingElementAnimates(out, fs, alpha, source, false);
  if (_animator != nullptr && _animator->HasTextPositionAnimates(text)) {
    _animator->WriteTextPositionAnimates(out, text);
  }
  if (!multiRun) {
    out.addTextContent(runs.front().text);
  } else {
    for (const auto& run : runs) {
      WriteTextRunSpan(out, run, true, true, hostFontSize, hostFontStyle);
    }
  }
  out.closeElement();
  out.endInline(true);
  *handled = true;
}

bool SVGDocumentEmitter::textNeedsChildAnimates(const Text* text, const FillStrokeInfo& fs) const {
  if (_animator == nullptr) {
    return false;
  }
  const Element* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
  return hasPendingElementAnimates(fs, source, false) || _animator->HasTextPositionAnimates(text);
}

bool SVGDocumentEmitter::finishTextElement(XMLBuilder& out, const Text* text,
                                           const FillStrokeInfo& fs, float alpha,
                                           const std::string& textContent) {
  if (!textNeedsChildAnimates(text, fs)) {
    if (!textContent.empty()) {
      out.closeElementWithText(textContent);
    } else {
      out.closeElementSelfClosing();
    }
    return true;
  }
  out.beginInline();
  out.closeElementStart();
  const Element* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
  writePendingElementAnimates(out, fs, alpha, source, false);
  if (_animator != nullptr && _animator->HasTextPositionAnimates(text)) {
    _animator->WriteTextPositionAnimates(out, text);
  }
  if (!textContent.empty()) {
    out.addTextContent(textContent);
  }
  out.closeElement();
  out.endInline(true);
  return true;
}

bool SVGDocumentEmitter::textVariantScopeFailure(
    const Text* text, const FillStrokeInfo& fs, const std::vector<GlyphPaintStyle>& styles,
    const std::vector<GlyphTransformOverride>& transforms, std::string* reason) const {
  if (reason == nullptr) {
    return true;
  }
  reason->clear();
  const std::string name = ReportName(text);
  if (_animator == nullptr) {
    *reason = "Text.text animation on '" + name + "' has no animation writer.";
    return true;
  }
  if (_definitionBody || _clipPathContent) {
    *reason = "Text.text animation on '" + name +
              "' inside masks, clip paths or definitions cannot switch variants.";
    return true;
  }
  if (!text->glyphRuns.empty()) {
    *reason = "Text.text animation on '" + name + "' cannot reshape authored GlyphRun content.";
    return true;
  }
  if (fs.textBox != nullptr) {
    *reason =
        "Text.text animation on '" + name + "' inside a TextBox layout cannot switch variants.";
    return true;
  }
  if (!styles.empty() || !transforms.empty() ||
      (_currentEntry != nullptr &&
       (_currentEntry->textModifierApplied || _currentEntry->textPathApplied))) {
    *reason = "Text.text animation on '" + name +
              "' cannot be combined with TextModifier or TextPath glyph geometry.";
    return true;
  }
  if (_currentEntry == nullptr || _currentEntry->element != text) {
    *reason = "Text.text animation on '" + name + "' is not hosted by its authored element.";
    return true;
  }
  if (!_currentEntry->copies.empty()) {
    *reason = "Text.text animation on '" + name + "' inside Repeater copies is not supported.";
    return true;
  }
  const auto& steps = _currentEntry->groupSteps;
  const size_t opacityStepCount = std::min(_currentPaintGroupStepCount, steps.size());
  if (_animator->HasElementTransformAnimates(steps.data(), steps.size()) ||
      _animator->HasElementOpacityAnimates(steps.data(), opacityStepCount)) {
    *reason = "Text.text animation on '" + name +
              "' inside an animated group transform or alpha scope is not supported.";
    return true;
  }
  if (_animator->HasPainterAnimates(fs.fill, fs.stroke)) {
    *reason =
        "Text.text animation on '" + name + "' cannot be combined with animated painter channels.";
    return true;
  }
  return false;
}

bool SVGDocumentEmitter::rejectTextVariantAnimation(const Text* text, const std::string& reason) {
  if (_animator == nullptr || text == nullptr) {
    return true;
  }
  const std::string key = std::to_string(reinterpret_cast<uintptr_t>(text)) + "|" + _instancePath +
                          "|" + (_definitionBody ? "1" : "0") + "|" +
                          (_clipPathContent ? "1" : "0") + "|" + reason;
  if (_textVariantScopeReported.insert(key).second) {
    _animator->RejectTextVariantScope(text, reason);
  }
  return _animator->failed() || _animator->TrackBudget().strict;
}

bool SVGDocumentEmitter::writeTextVariantAnimates(XMLBuilder& out, const Text* text,
                                                  const SVGTextVariantAnimation& animation,
                                                  const FillStrokeInfo& fs, const Matrix& m,
                                                  float alpha,
                                                  const std::vector<GlyphPaintStyle>& styles,
                                                  bool forceGlyphOutline) {
  const std::string name = ReportName(text);
  const Point renderPos = text->renderPosition();
  if (!std::isfinite(renderPos.x) || !std::isfinite(renderPos.y)) {
    rejectTextVariantAnimation(text, "Text.text animation on '" + name + "' has no finite origin.");
    return false;
  }
  struct VariantRender {
    size_t variantIndex = 0;
    bool useNative = false;
    bool hasInk = false;
    SVGNativeTextRunSpec nativeSpec = {};
    RuntimeGlyphItems glyphItems = {};
  };
  const bool nativeRequested = _textMode == SVGTextExportMode::Native &&
                               !HasGlyphPaintOverrides(styles) &&
                               !GlyphStrokeNeedsOutline(fs, _animator) && !forceGlyphOutline;
  std::vector<VariantRender> renders = {};
  renders.reserve(animation.variants.size());
  for (size_t index = 0; index < animation.variants.size(); ++index) {
    const auto& variant = animation.variants[index];
    VariantRender render = {};
    render.variantIndex = index;
    if (variant.empty || variant.text.empty() || IsWhitespaceOnlyText(variant.text)) {
      renders.push_back(std::move(render));
      continue;
    }
    if (variant.layoutRuns.empty()) {
      rejectTextVariantAnimation(
          text, "Text.text animation on '" + name + "' has a variant without shaped layout.");
      return false;
    }
    if (nativeRequested && CanEmitVariantNativeText(text, variant.text, variant.layoutRuns)) {
      if (!BuildRuntimeNativeRunSpec(text, variant.text, variant.layoutRuns, renderPos,
                                     &render.nativeSpec)) {
        rejectTextVariantAnimation(
            text, "Text.text animation on '" + name + "' cannot build native variant positions.");
        return false;
      }
      render.useNative = true;
      render.hasInk = true;
      renders.push_back(std::move(render));
      continue;
    }
    if (!BuildLayoutGlyphDrawItems(variant.layoutRuns, renderPos.x, renderPos.y, {},
                                   &render.glyphItems) ||
        render.glyphItems.items.empty()) {
      rejectTextVariantAnimation(
          text, "Text.text animation on '" + name +
                    "' has a variant with no drawable glyph outline; shaping or font resources "
                    "failed.");
      return false;
    }
    if (nativeRequested && _nativeFallbackReported.insert(text).second) {
      report(
          "Native text cannot reproduce the authored layout without the exact face and "
          "layout state; the final shaped glyphs are emitted instead.",
          "text-native-fallback", SVGDiagnosticAction::Approximated, text);
      report(
          "Native text was requested but the prepared glyph layout cannot be reproduced by "
          "re-typesetting; Fidelity output preserves the actual layout.",
          "prepared-native-layout-unproven", SVGDiagnosticAction::Approximated, text);
    }
    render.hasInk = true;
    renders.push_back(std::move(render));
  }
  bool anyInk = false;
  for (const auto& render : renders) {
    anyInk = anyInk || render.hasInk;
  }
  if (!anyInk) {
    return true;
  }
  const bool positionAnimated = _animator->HasTextPositionAnimates(text);
  const bool groupActive = _currentGroupTransformActive;
  const bool groupHosted = _currentGroupHosted;
  const bool groupTransformWritten = _currentGroupTransformWritten;
  const bool savedSuppress = _suppressElementTransform;
  const bool savedFoldedIdPending = _foldedIdPending;
  const Rect savedGradientBounds = _gradientUserSpaceBounds;
  const Matrix savedPaintMatrix = _currentPaintMatrix;
  auto xmlBudget = out.budget();
  const size_t savedGeneratedElements = xmlBudget == nullptr ? 0 : xmlBudget->generatedElements;
  // Stage the complete variant set so a late emit failure cannot leave partial groups behind.
  XMLBuilder staged(true, _indentSpaces, 0, 4096, xmlBudget);
  if (positionAnimated) {
    std::string transform =
        _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
    staged.openElement("g");
    if (!transform.empty()) {
      staged.addAttribute("transform", transform);
    }
    staged.closeElementStart();
    if (groupActive) {
      writeGroupTransformAnimates(staged);
      _currentGroupTransformActive = false;
      _currentGroupHosted = false;
      _currentGroupTransformWritten = false;
    }
    _suppressElementTransform = true;
  }
  const Matrix innerMatrix = positionAnimated ? Matrix{} : m;
  const size_t keyCount = animation.keyTimes.size();
  const bool visibilityValid = keyCount > 0 && animation.activeVariant.size() == keyCount;
  bool emittedAll = true;
  for (const auto& render : renders) {
    if (!render.hasInk) {
      continue;
    }
    const bool mixed = visibilityValid && render.variantIndex < animation.variants.size() &&
                       animation.variants[render.variantIndex].mixed;
    const bool firstVisible =
        visibilityValid && animation.activeVariant.front() == render.variantIndex;
    staged.openElement("g");
    if (mixed) {
      staged.addAttribute("opacity", firstVisible ? "1" : "0");
    }
    staged.closeElementStart();
    bool emitted = true;
    if (mixed &&
        !_animator->WriteTextVariantOpacityAnimate(staged, animation, render.variantIndex)) {
      emitted = false;
    }
    if (emitted && render.useNative) {
      std::vector<SVGNativeTextRunSpec> specs = {};
      specs.push_back(render.nativeSpec);
      emitted = emitNativeTextRuns(staged, text, specs, fs, innerMatrix, alpha);
    } else if (emitted) {
      emitted = writeGlyphDrawItems(staged, text, render.glyphItems.items, fs, alpha, innerMatrix,
                                    styles);
    }
    staged.closeElement();
    if (!emitted) {
      emittedAll = false;
      break;
    }
  }
  if (positionAnimated) {
    staged.closeElement();
  }
  _suppressElementTransform = savedSuppress;
  _currentGroupTransformActive = groupActive;
  _currentGroupHosted = groupHosted;
  if (!emittedAll || staged.failed()) {
    _currentGroupTransformWritten = groupTransformWritten;
    _foldedIdPending = savedFoldedIdPending;
    _gradientUserSpaceBounds = savedGradientBounds;
    _currentPaintMatrix = savedPaintMatrix;
    if (xmlBudget != nullptr && !staged.failed()) {
      xmlBudget->generatedElements = savedGeneratedElements;
    }
    if (!emittedAll) {
      rejectTextVariantAnimation(
          text, "Text.text animation on '" + name + "' failed to emit a variant track.");
    }
    return false;
  }
  out.writeRawLine(staged.release());
  return !out.failed();
}

void SVGDocumentEmitter::writeText(XMLBuilder& out, const Text* text, const FillStrokeInfo& fs,
                                   const Matrix& m, float alpha,
                                   const std::vector<GlyphPaintStyle>& styles,
                                   const std::vector<GlyphTransformOverride>& transforms,
                                   bool forceGlyphOutline) {
  if (text == nullptr) {
    return;
  }
  if (fs.stroke != nullptr && fs.stroke->width > 0.0f && _animator != nullptr) {
    const auto dashWidthChange = _animator->ClassifyStrokeDashWidth(fs.stroke);
    const bool adaptiveHandled = HasAdaptiveGlyphStroke(fs);
    if ((dashWidthChange == SVGStrokeDashWidthChange::FixedUnsupported ||
         (dashWidthChange == SVGStrokeDashWidthChange::AdaptiveConflict && !adaptiveHandled)) &&
        reportAdaptiveDashAnimationConflict(
            dashWidthChange == SVGStrokeDashWidthChange::FixedUnsupported
                ? "fixed dashed stroke width crosses square-cap dash thresholds without a "
                  "provable discrete stroke-dasharray."
                : "adaptive dashed stroke cannot be materialized without freezing animation.",
            _currentEntry == nullptr ? nullptr : _currentEntry->source, false)) {
      return;
    }
  }
  if (_animator != nullptr && _animator->HasTextContentAnimates(text)) {
    std::string scopeReason;
    if (textVariantScopeFailure(text, fs, styles, transforms, &scopeReason)) {
      if (rejectTextVariantAnimation(text, scopeReason)) {
        return;
      }
    } else {
      const auto* animation = _animator->PrepareTextVariantAnimation(text);
      if (animation == nullptr) {
        if (_animator->failed() || _animator->TrackBudget().strict) {
          return;
        }
      } else if (writeTextVariantAnimates(out, text, *animation, fs, m, alpha, styles,
                                          forceGlyphOutline)) {
        return;
      } else if (_animator->failed() || _animator->TrackBudget().strict) {
        return;
      }
    }
  }
  if (text->glyphRuns.empty()) {
    const auto* layoutRuns = LayerBuilder::GetLayoutGlyphRuns(text);
    if (layoutRuns == nullptr || layoutRuns->empty()) {
      return;
    }
    if (IsWhitespaceOnlyText(text->text)) {
      return;
    }
  }
  if (_currentEntry != nullptr && _animator != nullptr && !_rejectUnsupported &&
      !_bakeUnsupported && !_currentEntry->glyphTransforms.empty() &&
      _animator->HasElementTransformAnimates(_currentEntry->groupSteps.data(),
                                             _currentEntry->groupSteps.size())) {
    report("TextPath in an animated BestEffort scope has no SMIL host; the text draw is dropped.",
           "prepared-draw-dropped", SVGDiagnosticAction::Dropped, text);
    return;
  }
  const bool hasGlyphStyleOverride = HasGlyphPaintOverrides(styles);
  const bool glyphOutlineStroke = GlyphStrokeNeedsOutline(fs, _animator);
  const bool positionAnimated = _animator != nullptr && _animator->HasTextPositionAnimates(text);
  bool groupActive = _currentGroupTransformActive;
  bool groupHosted = _currentGroupHosted;
  bool savedSuppress = _suppressElementTransform;
  if (positionAnimated) {
    std::string transform =
        _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
    out.openElement("g");
    if (!transform.empty()) {
      out.addAttribute("transform", transform);
    }
    out.closeElementStart();
    if (groupActive) {
      writeGroupTransformAnimates(out);
      _currentGroupTransformActive = false;
      _currentGroupHosted = false;
      _currentGroupTransformWritten = false;
    }
    _suppressElementTransform = true;
  }
  Matrix innerMatrix = positionAnimated ? Matrix{} : m;
  auto renderPos = text->renderPosition();
  const bool runtimeShaped = text->glyphRuns.empty();
  if (!runtimeShaped && fs.textBox != nullptr) {
    renderPos.x += fs.textBox->padding.left;
    renderPos.y += fs.textBox->padding.top;
  }
  bool handled = false;
  const bool nativeRequested = _textMode == SVGTextExportMode::Native && !hasGlyphStyleOverride &&
                               !glyphOutlineStroke && !forceGlyphOutline;
  if (runtimeShaped) {
    if (nativeRequested) {
      if (text->text.find('\n') != std::string::npos) {
        handled = writeAuthoredNativeText(out, text, fs, innerMatrix, alpha, transforms);
      } else {
        writeNativeText(out, text, fs, innerMatrix, alpha, transforms, &handled);
      }
    }
    if (!handled) {
      if (nativeRequested && _nativeFallbackReported.insert(text).second) {
        report(
            "Native text cannot reproduce the authored layout without the exact face and "
            "layout state; the final shaped glyphs are emitted instead.",
            "text-native-fallback", SVGDiagnosticAction::Approximated, text);
        report(
            "Native text was requested but the prepared glyph layout cannot be reproduced by "
            "re-typesetting; Fidelity output preserves the actual layout.",
            "prepared-native-layout-unproven", SVGDiagnosticAction::Approximated, text);
      }
      writeGlyphGeometry(out, text, renderPos.x, renderPos.y, fs, alpha, innerMatrix, styles,
                         transforms);
    }
    if (positionAnimated) {
      _suppressElementTransform = savedSuppress;
      _currentGroupTransformActive = groupActive;
      _currentGroupHosted = groupHosted;
      out.closeElement();
    }
    return;
  }
  if (nativeRequested) {
    writeNativeText(out, text, fs, innerMatrix, alpha, transforms, &handled);
    if (!handled && _nativeFallbackReported.insert(text).second) {
      bool hasDrawableGlyph = false;
      for (const auto* run : text->glyphRuns) {
        if (run == nullptr || run->font == nullptr || run->font->unitsPerEm <= 0) {
          continue;
        }
        for (auto glyphID : run->glyphs) {
          if (glyphID == 0 || glyphID > run->font->glyphs.size()) {
            continue;
          }
          const auto* glyph = run->font->glyphs[glyphID - 1];
          if (glyph == nullptr) {
            continue;
          }
          bool hasPath = glyph->path != nullptr && !glyph->path->isEmpty();
          if (hasPath || glyph->image != nullptr) {
            hasDrawableGlyph = true;
            break;
          }
        }
        if (hasDrawableGlyph) {
          break;
        }
      }
      if (hasDrawableGlyph) {
        report(
            "Native text cannot reproduce the authored layout without the exact face and "
            "layout state; the final shaped glyphs are emitted instead.",
            "text-native-fallback", SVGDiagnosticAction::Approximated, text);
        report(
            "Native text was requested but the prepared glyph layout cannot be reproduced by "
            "re-typesetting; Fidelity output preserves the actual layout.",
            "prepared-native-layout-unproven", SVGDiagnosticAction::Approximated, text);
      } else {
        report("No authored text/font family and no glyph outline are available for this run.",
               "text-unavailable", SVGDiagnosticAction::Rejected, text);
      }
    }
  }
  if (!handled && _textMode == SVGTextExportMode::Fidelity && _embedFontsAsWoff2 &&
      !_outlineTextAsLayer && !hasGlyphStyleOverride && !glyphOutlineStroke && !forceGlyphOutline) {
    writeWoff2Text(out, text, fs, innerMatrix, alpha, transforms, &handled);
  }
  if (!handled) {
    writeGlyphGeometry(out, text, renderPos.x, renderPos.y, fs, alpha, innerMatrix, styles,
                       transforms);
  }
  if (positionAnimated) {
    _suppressElementTransform = savedSuppress;
    _currentGroupTransformActive = groupActive;
    _currentGroupHosted = groupHosted;
    out.closeElement();
  }
}

bool SVGDocumentEmitter::hasTextGlyphAnimates(const FillStrokeInfo& fs) const {
  if (_animator == nullptr || _layerContents == nullptr || _currentEntry == nullptr ||
      _currentEntry->element == nullptr || _currentEntry->element->nodeType() != NodeType::Text) {
    return false;
  }
  std::vector<const TextModifier*> modifiers = {};
  CollectTextModifierNodes(*_layerContents, &modifiers);
  std::vector<const SVGAnimationBinding*> bindings = {};
  static const char* modifierChannels[] = {"alpha",      "anchor.x", "anchor.y", "position.x",
                                           "position.y", "rotation", "scale.x",  "scale.y",
                                           "skew",       "skewAxis"};
  static const char* selectorChannels[] = {"start", "end", "offset", "easeIn", "easeOut", "weight"};
  for (const auto* modifier : modifiers) {
    CollectTextAnimationBindings(_animator, modifier, modifierChannels,
                                 sizeof(modifierChannels) / sizeof(modifierChannels[0]), &bindings);
    for (const auto* selector : modifier->selectors) {
      CollectTextAnimationBindings(_animator, selector, selectorChannels,
                                   sizeof(selectorChannels) / sizeof(selectorChannels[0]),
                                   &bindings);
    }
  }
  if (fs.fill != nullptr) {
    const char* alphaName[] = {"alpha"};
    CollectTextAnimationBindings(_animator, fs.fill, alphaName, 1, &bindings);
  }
  if (fs.stroke != nullptr) {
    const char* alphaName[] = {"alpha"};
    CollectTextAnimationBindings(_animator, fs.stroke, alphaName, 1, &bindings);
  }
  return !bindings.empty();
}

bool SVGDocumentEmitter::resolveTextModifierTranslationHost(
    const Text* text, size_t glyphIndex, const FillStrokeInfo& fs, const TextModifier** modifier,
    float* factor, std::vector<const TextModifier*>* scopeModifiers) const {
  if (_animator == nullptr || _layerContents == nullptr || _currentEntry == nullptr ||
      text == nullptr || modifier == nullptr || factor == nullptr || scopeModifiers == nullptr) {
    return false;
  }
  const Element* source = _currentEntry->source;
  if (source == nullptr || source->nodeType() != NodeType::Text) {
    source = text;
  }
  if (source == nullptr || source->nodeType() != NodeType::Text) {
    return false;
  }
  TextModifierScopeMatch match = {};
  if (!MatchTextModifierScope(*_layerContents, static_cast<const Text*>(source), &match) ||
      match.modifiers.empty()) {
    return false;
  }
  scopeModifiers->clear();
  scopeModifiers->reserve(match.modifiers.size());
  for (const auto& entry : match.modifiers) {
    scopeModifiers->push_back(entry.modifier);
  }
  for (const auto& entry : match.modifiers) {
    const auto* candidate = entry.modifier;
    if (candidate == nullptr || entry.totalGlyphs == 0 ||
        glyphIndex > std::numeric_limits<size_t>::max() - match.baseIndex) {
      continue;
    }
    const size_t ordinal = match.baseIndex + glyphIndex;
    if (ordinal >= entry.totalGlyphs) {
      continue;
    }
    const bool baked = std::find(_currentEntry->appliedTextModifiers.begin(),
                                 _currentEntry->appliedTextModifiers.end(),
                                 candidate) == _currentEntry->appliedTextModifiers.end();
    if (!baked && (candidate->position.x != 0.0f || candidate->position.y != 0.0f)) {
      continue;
    }
    TextSelectorEvaluator evaluator(candidate->selectors, entry.totalGlyphs);
    const float weight = evaluator.weight(ordinal);
    if (!std::isfinite(weight) || weight == 0.0f) {
      continue;
    }
    if (_animator->HasTextModifierTranslationAnimates(*scopeModifiers, candidate, weight, fs.fill,
                                                      fs.stroke)) {
      *modifier = candidate;
      *factor = weight;
      return true;
    }
  }
  return false;
}

bool SVGDocumentEmitter::hasTextModifierTranslationHost(const Text* text, size_t glyphIndex,
                                                        const FillStrokeInfo& fs) const {
  const TextModifier* modifier = nullptr;
  float factor = 0.0f;
  std::vector<const TextModifier*> scopeModifiers = {};
  return resolveTextModifierTranslationHost(text, glyphIndex, fs, &modifier, &factor,
                                            &scopeModifiers);
}

bool SVGDocumentEmitter::writeTextGlyphAnimates(XMLBuilder& out, const Text* text,
                                                size_t glyphIndex, const Matrix& baseTransform,
                                                const FillStrokeInfo& fs, float alpha,
                                                bool relativeTransform, bool translationHost) {
  (void)alpha;
  if (_animator == nullptr || _layerContents == nullptr || text == nullptr) {
    return false;
  }
  if (translationHost) {
    const TextModifier* modifier = nullptr;
    float factor = 0.0f;
    std::vector<const TextModifier*> scopeModifiers = {};
    if (resolveTextModifierTranslationHost(text, glyphIndex, fs, &modifier, &factor,
                                           &scopeModifiers)) {
      if (_animator->WriteTextModifierTranslationAnimates(out, scopeModifiers, modifier, factor,
                                                          fs.fill, fs.stroke)) {
        return true;
      }
      if (out.failed() || _animator->failed()) {
        return false;
      }
    }
  }
  std::vector<const TextModifier*> modifiers = {};
  CollectTextModifierNodes(*_layerContents, &modifiers);
  std::vector<const SVGAnimationBinding*> bindings = {};
  static const char* modifierChannels[] = {"alpha",      "anchor.x", "anchor.y", "position.x",
                                           "position.y", "rotation", "scale.x",  "scale.y",
                                           "skew",       "skewAxis"};
  static const char* selectorChannels[] = {"start", "end", "offset", "easeIn", "easeOut", "weight"};
  for (const auto* modifier : modifiers) {
    CollectTextAnimationBindings(_animator, modifier, modifierChannels,
                                 sizeof(modifierChannels) / sizeof(modifierChannels[0]), &bindings);
    for (const auto* selector : modifier->selectors) {
      CollectTextAnimationBindings(_animator, selector, selectorChannels,
                                   sizeof(selectorChannels) / sizeof(selectorChannels[0]),
                                   &bindings);
    }
  }
  if (fs.fill != nullptr) {
    const char* alphaName[] = {"alpha"};
    CollectTextAnimationBindings(_animator, fs.fill, alphaName, 1, &bindings);
  }
  if (fs.stroke != nullptr) {
    const char* alphaName[] = {"alpha"};
    CollectTextAnimationBindings(_animator, fs.stroke, alphaName, 1, &bindings);
  }
  if (bindings.empty()) {
    return false;
  }
  int64_t commonUs = 0;
  bool repeatIndefinite = false;
  bool mirror = false;
  int64_t maxPeriodUs = 0;
  for (const auto* binding : bindings) {
    double fps = binding->animation->frameRate > 0.0f ? binding->animation->frameRate : 60.0;
    double period = static_cast<double>(binding->animation->duration) / fps;
    if (!std::isfinite(period) || period <= 0.0) {
      continue;
    }
    int64_t periodUs = 0;
    if (!MicrosecondsToInt64Checked(period * 1000000.0, &periodUs) || periodUs <= 0) {
      continue;
    }
    maxPeriodUs = std::max(maxPeriodUs, periodUs);
    if (commonUs == 0) {
      commonUs = periodUs;
    } else {
      int64_t g = GcdInt64(commonUs, periodUs);
      const double lcm = static_cast<double>(commonUs / g) * static_cast<double>(periodUs);
      int64_t lcmUs = 0;
      if (!MicrosecondsToInt64Checked(lcm, &lcmUs) || lcm > 120000000.0) {
        commonUs = maxPeriodUs;
      } else {
        commonUs = lcmUs;
      }
    }
    if (binding->animation->loop != LoopMode::Once) {
      repeatIndefinite = true;
    }
    if (binding->animation->loop == LoopMode::PingPong) {
      mirror = true;
    }
  }
  if (commonUs <= 0) {
    return false;
  }
  double basePeriod = static_cast<double>(commonUs) / 1000000.0;
  TextGlyphAnimationSampler sampler = {};
  sampler.animator = _animator;
  sampler.modifiers = &modifiers;
  sampler.fill = fs.fill;
  sampler.stroke = fs.stroke;
  sampler.glyphIndex = glyphIndex;
  size_t glyphCount = 0;
  if (!ResolveTextGlyphCount(text, &glyphCount)) {
    glyphCount = glyphIndex + 1;
  }
  sampler.glyphCount = std::max<size_t>(glyphCount, glyphIndex + 1);
  sampler.glyphAnchor = {baseTransform.tx, baseTransform.ty};
  sampler.baseTransform = baseTransform;
  sampler.periodSeconds = basePeriod;
  std::vector<double> times = {0.0};
  std::vector<TextGlyphAnimationValue> values = {sampler.Evaluate(0.0)};
  auto startValue = values.front();
  auto endValue = sampler.Evaluate(basePeriod);
  if (!RefineTextGlyphInterval(sampler, 0.0, basePeriod, startValue, endValue, 0, &times,
                               &values)) {
    return false;
  }
  times.push_back(basePeriod);
  values.push_back(endValue);
  std::vector<double> normalizedTimes = {};
  std::vector<TextGlyphAnimationValue> trackValues = {};
  normalizedTimes.reserve(times.size());
  for (auto time : times) {
    normalizedTimes.push_back(time / basePeriod);
  }
  trackValues = values;
  if (mirror) {
    size_t count = normalizedTimes.size();
    std::vector<double> mirroredTimes = {};
    std::vector<TextGlyphAnimationValue> mirroredValues = {};
    mirroredTimes.reserve(count * 2 - 1);
    mirroredValues.reserve(count * 2 - 1);
    for (size_t i = 0; i < count; ++i) {
      mirroredTimes.push_back(normalizedTimes[i] * 0.5);
      mirroredValues.push_back(trackValues[i]);
    }
    for (size_t i = count - 1; i-- > 0;) {
      mirroredTimes.push_back(1.0 - normalizedTimes[i] * 0.5);
      mirroredValues.push_back(trackValues[i]);
    }
    normalizedTimes = std::move(mirroredTimes);
    trackValues = std::move(mirroredValues);
  }
  double durationSeconds = mirror ? basePeriod * 2.0 : basePeriod;
  bool transformChanged = false;
  bool opacityChanged = false;
  for (size_t i = 1; i < trackValues.size(); ++i) {
    if (!TextGlyphValuesEqual(trackValues.front(), trackValues[i], 0.001, 0.001)) {
      opacityChanged = opacityChanged ||
                       std::fabs(trackValues.front().opacity - trackValues[i].opacity) > 0.001f;
      transformChanged = transformChanged ||
                         !TextGlyphValuesEqual(trackValues.front(), trackValues[i], 0.001, 2.0f);
    }
  }
  if (mirror && !transformChanged && !opacityChanged) {
    for (size_t i = 1; i < values.size(); ++i) {
      if (!TextGlyphValuesEqual(values.front(), values[i], 0.001, 0.001)) {
        opacityChanged =
            opacityChanged || std::fabs(values.front().opacity - values[i].opacity) > 0.001f;
        transformChanged =
            transformChanged || !TextGlyphValuesEqual(values.front(), values[i], 0.001, 2.0f);
      }
    }
  }
  std::string keyTimes = {};
  for (size_t i = 0; i < normalizedTimes.size(); ++i) {
    if (i > 0) {
      keyTimes += ';';
    }
    keyTimes += FormatTextTrackNumber(normalizedTimes[i]);
  }
  bool wrote = false;
  bool transformWrote = false;
  bool opacityWrote = false;
  if (transformChanged) {
    Matrix inverseBase = {};
    const bool canRelative =
        !relativeTransform || TryInvertAffineMatrix(baseTransform, &inverseBase);
    if (!relativeTransform || canRelative) {
      std::string matrixValues = {};
      for (size_t i = 0; i < trackValues.size(); ++i) {
        if (i > 0) {
          matrixValues += ';';
        }
        Matrix outputMatrix = trackValues[i].matrix;
        if (relativeTransform && canRelative) {
          outputMatrix = outputMatrix * inverseBase;
        }
        matrixValues += FormatTextTrackMatrix(outputMatrix);
      }
      out.openElement("animateTransform");
      out.addAttribute("attributeName", "transform");
      out.addAttribute("type", "matrix");
      out.addAttribute("values", matrixValues);
      out.addAttribute("keyTimes", keyTimes);
      out.addAttribute("calcMode", "linear");
      out.addRequiredAttribute("dur", FormatTextTrackDuration(durationSeconds));
      if (repeatIndefinite) {
        out.addAttribute("repeatCount", "indefinite");
      }
      out.addAttribute("fill", "freeze");
      out.closeElementSelfClosing();
      transformWrote = !out.failed();
      wrote = true;
    }
  }
  if (opacityChanged) {
    std::string opacityValues = {};
    for (size_t i = 0; i < trackValues.size(); ++i) {
      if (i > 0) {
        opacityValues += ';';
      }
      opacityValues += FormatTextTrackNumber(trackValues[i].opacity);
    }
    out.openElement("animate");
    out.addAttribute("attributeName", "opacity");
    out.addAttribute("values", opacityValues);
    out.addAttribute("keyTimes", keyTimes);
    out.addAttribute("calcMode", "linear");
    out.addRequiredAttribute("dur", FormatTextTrackDuration(durationSeconds));
    if (repeatIndefinite) {
      out.addAttribute("repeatCount", "indefinite");
    }
    out.addAttribute("fill", "freeze");
    out.closeElementSelfClosing();
    opacityWrote = !out.failed();
    wrote = true;
  }
  if (wrote && !out.failed() && _animator->HasDiagnostics() && times.size() > 2 &&
      (transformWrote || opacityWrote)) {
    bool nonlinearGlyphTransform = false;
    bool dynamicSelector = false;
    for (const auto* binding : bindings) {
      if (binding == nullptr || binding->channel == nullptr) {
        continue;
      }
      const auto& name = binding->channel->name;
      if (IsTextGlyphSelectorChannel(name)) {
        dynamicSelector = true;
      }
      if (IsTextGlyphNonlinearTransformChannel(name)) {
        nonlinearGlyphTransform = true;
      }
    }
    for (const auto* modifier : modifiers) {
      if (modifier != nullptr &&
          (modifier->rotation != 0.0f || modifier->scale.x != 1.0f || modifier->scale.y != 1.0f ||
           modifier->skew != 0.0f || modifier->skewAxis != 0.0f)) {
        nonlinearGlyphTransform = true;
      }
    }
    const bool multiProperty = bindings.size() > 1;
    std::vector<double> sourceEvents = {};
    if (CollectTextGlyphSampleEvents(_animator, bindings, commonUs, &sourceEvents)) {
      const size_t addedSamples = CountTextGlyphAddedSamples(times, basePeriod, sourceEvents);
      if (addedSamples > 0) {
        if (transformWrote) {
          const std::string reason = BuildTextGlyphSampledReason(true, nonlinearGlyphTransform,
                                                                 dynamicSelector, multiProperty);
          _animator->ReportSampledRange(text, "transform", 0.0, basePeriod, addedSamples,
                                        reason.c_str());
        }
        if (opacityWrote) {
          const std::string reason =
              BuildTextGlyphSampledReason(false, false, dynamicSelector, multiProperty);
          _animator->ReportSampledRange(text, "opacity", 0.0, basePeriod, addedSamples,
                                        reason.c_str());
        }
      }
    }
  }
  return wrote;
}

bool SVGDocumentEmitter::writeGlyphGeometry(XMLBuilder& out, const Text* text, float originX,
                                            float originY, const FillStrokeInfo& fs, float alpha,
                                            const Matrix& m,
                                            const std::vector<GlyphPaintStyle>& styles,
                                            const std::vector<GlyphTransformOverride>& transforms) {
  std::vector<GlyphDrawItem> items = {};
  RuntimeGlyphItems runtimeItems = {};
  if (text->glyphRuns.empty()) {
    const auto* layoutRuns = LayerBuilder::GetLayoutGlyphRuns(text);
    if (layoutRuns == nullptr || layoutRuns->empty() ||
        !BuildLayoutGlyphDrawItems(*layoutRuns, originX, originY, transforms, &runtimeItems)) {
      return false;
    }
    items = runtimeItems.items;
  } else {
    items = ComputeGlyphDrawItems(*text, originX, originY, transforms);
  }
  return writeGlyphDrawItems(out, text, items, fs, alpha, m, styles);
}

bool SVGDocumentEmitter::writeGlyphDrawItems(XMLBuilder& out, const Text* text,
                                             const std::vector<GlyphDrawItem>& items,
                                             const FillStrokeInfo& fs, float alpha, const Matrix& m,
                                             const std::vector<GlyphPaintStyle>& styles) {
  if (items.empty()) {
    return false;
  }

  const bool strokePositive = fs.stroke != nullptr && fs.stroke->width > 0.0f;
  const bool strokeAligned = strokePositive && fs.stroke->align != StrokeAlign::Center;
  const bool strokeAnimated =
      _animator != nullptr && _animator->HasPainterAnimates(nullptr, fs.stroke);
  const auto glyphDash = BuildStrokeDashPattern(fs.stroke);
  const Element* glyphSource = _currentEntry == nullptr ? nullptr : _currentEntry->source;
  bool adaptiveGlyphDash = false;
  bool freezeAdaptiveStrokeAnimations = false;
  if (strokePositive) {
    if (glyphDash.result == DashPatternResult::Invalid) {
      report("stroke dash pattern is invalid.", "stroke-dash-invalid",
             SVGDiagnosticAction::Rejected, glyphSource);
      return false;
    }
    if (glyphDash.result == DashPatternResult::Pattern &&
        glyphDash.pattern.mode == DashMode::Adaptive) {
      adaptiveGlyphDash = true;
      if (strokeAligned) {
        if (strokeAnimated) {
          if (reportAdaptiveDashAnimationConflict(
                  "adaptive dashed stroke cannot be materialized without freezing animation.",
                  glyphSource, false)) {
            return false;
          }
          freezeAdaptiveStrokeAnimations = true;
        }
      } else {
        std::vector<const TextModifier*> modifiers = {};
        if (_layerContents != nullptr) {
          CollectTextModifierNodes(*_layerContents, &modifiers);
        }
        const bool glyphTransformConflict =
            TextModifierAnimationChangesLength(_animator, modifiers);
        const bool strokeConflict = StrokeHasDashOffsetAnimation(_animator, fs.stroke) ||
                                    AdaptiveDashWidthChangesPattern(fs.stroke, _animator);
        if (glyphTransformConflict) {
          if (reportAdaptiveDashAnimationConflict(
                  "adaptive dashed glyph stroke cannot be materialized while glyph transforms "
                  "change dash segmentation.",
                  glyphSource, true)) {
            return false;
          }
          FillStrokeInfo fillOnly = fs;
          fillOnly.stroke = nullptr;
          return writeGlyphDrawItems(out, text, items, fillOnly, alpha, m, styles);
        }
        if (strokeConflict) {
          if (reportAdaptiveDashAnimationConflict(
                  "adaptive dashed stroke cannot be materialized without freezing animation.",
                  glyphSource, false)) {
            return false;
          }
          freezeAdaptiveStrokeAnimations = true;
        }
      }
    }
  }
  const bool nativeGlyph = strokeAligned && !adaptiveGlyphDash;
  tgfx::StrokeAlignmentPlan glyphPlan = {};
  if (nativeGlyph &&
      (!ResolveStrokeAlignmentPlan(fs.stroke, &glyphPlan) ||
       glyphPlan.clipMode == tgfx::StrokeClipMode::None || !(glyphPlan.widthScale > 0.0f))) {
    report("stroke alignment plan is invalid.", "stroke-align-invalid",
           SVGDiagnosticAction::Rejected,
           _currentEntry == nullptr ? nullptr : _currentEntry->source);
    return false;
  }
  const float glyphDisplayWidth =
      nativeGlyph ? fs.stroke->width * glyphPlan.widthScale * _paintLengthScale : 0.0f;
  if (nativeGlyph && (!std::isfinite(glyphDisplayWidth) || !(glyphDisplayWidth > 0.0f))) {
    report("stroke alignment plan is invalid.", "stroke-align-invalid",
           SVGDiagnosticAction::Rejected,
           _currentEntry == nullptr ? nullptr : _currentEntry->source);
    return false;
  }
  if (strokeAligned) {
    out.openElement("g");
    std::string groupTransform =
        _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
    if (!groupTransform.empty()) {
      out.addAttribute("transform", groupTransform);
    }
    std::string p3 = {};
    if (fs.fill != nullptr) {
      applyFillAttributes(out, fs.fill, {}, &p3, alpha);
    } else {
      out.addAttribute("fill", "none");
    }
    if (nativeGlyph) {
      const float savedStrokeWidthScale = _strokeWidthScale;
      _strokeWidthScale = glyphPlan.widthScale;
      applyStrokeAttributes(out, fs.stroke, {}, &p3, alpha);
      _strokeWidthScale = savedStrokeWidthScale;
    }
    applyP3Style(out, p3);
    out.closeElementStart();
    bool bandFailed = false;
    for (const auto& item : items) {
      if (item.pathData == nullptr) {
        continue;
      }
      if (fs.fill != nullptr) {
        FillStrokeInfo fillFs = {};
        fillFs.fill = fs.fill;
        out.openElement("path");
        applyElementIdentity(out, _currentEntry == nullptr ? nullptr : _currentEntry->source,
                             fillFs, item.glyphIndex, false);
        out.addAttribute("transform", MatrixToSVGTransform(item.transform));
        out.addAttribute("d", PathDataToSVGString(*item.pathData));
        if (nativeGlyph) {
          out.addAttribute("stroke", "none");
        }
        out.addAttribute("fill-rule",
                         fs.fill->fillRule == FillRule::EvenOdd ? "evenodd" : "nonzero");
        out.closeElementSelfClosing();
      }
      tgfx::Path glyphPath = ToTGFX(*item.pathData);
      glyphPath.transform(ToTGFX(item.transform));
      if (nativeGlyph) {
        std::string glyphData = {};
        if (!TGFXPathToSVGString(glyphPath, &glyphData, 200000, 0.01f) || glyphData.empty()) {
          report("glyph outline could not be serialized for an aligned stroke.",
                 "animation-rejected",
                 (_rejectUnsupported || animationIsStrict()) ? SVGDiagnosticAction::Rejected
                                                             : SVGDiagnosticAction::Dropped,
                 glyphSource);
          continue;
        }
        const Rect glyphBounds = FromTGFX(glyphPath.getBounds());
        const bool glyphBoundsProved = IsFiniteRectBounds(glyphBounds);
        const std::string defId = writeStrokeAlignmentDefs(
            glyphData, glyphBoundsProved ? &glyphBounds : nullptr, fs.stroke, glyphPlan.widthScale,
            glyphPlan.clipMode, nullptr, false, false);
        if (defId.empty()) {
          bandFailed = true;
          break;
        }
        out.openElement("path");
        applyElementIdentity(out, _currentEntry == nullptr ? nullptr : _currentEntry->source, fs,
                             item.glyphIndex, true);
        out.addAttribute("d", glyphData);
        out.addAttribute("fill", "none");
        if (glyphPlan.clipMode == tgfx::StrokeClipMode::ClipOriginal) {
          out.addAttribute("clip-path", "url(#" + defId + ")");
        } else {
          out.addAttribute("mask", "url(#" + defId + ")");
        }
        out.closeElementSelfClosing();
        continue;
      }
      tgfx::Path band = {};
      const auto bandStatus = BuildAlignedStrokeBand(glyphPath, fs.stroke, &band);
      if (bandStatus == AlignedBandStatus::DashMaterializeFailed) {
        if (reportAdaptiveDashMaterializeFailure(
                "stroke coverage could not be built for a glyph band.", glyphSource)) {
          bandFailed = true;
          break;
        }
        continue;
      }
      if (bandStatus == AlignedBandStatus::InvalidDash ||
          bandStatus == AlignedBandStatus::AlignmentFailed) {
        const char* reason = bandStatus == AlignedBandStatus::InvalidDash ? "stroke-dash-invalid"
                                                                          : "stroke-align-invalid";
        report("stroke coverage could not be built for a glyph band.", reason,
               SVGDiagnosticAction::Rejected, glyphSource);
        bandFailed = true;
        break;
      }
      if (bandStatus != AlignedBandStatus::Built) {
        continue;
      }
      std::string bandData = {};
      if (!TGFXPathToSVGString(band, &bandData, 200000, 0.01f) || bandData.empty()) {
        report("glyph stroke band could not be serialized.", "stroke-align-invalid",
               (_rejectUnsupported || animationIsStrict()) ? SVGDiagnosticAction::Rejected
                                                           : SVGDiagnosticAction::Dropped,
               glyphSource);
        continue;
      }
      out.openElement("path");
      applyElementIdentity(out, _currentEntry == nullptr ? nullptr : _currentEntry->source, fs,
                           item.glyphIndex, true);
      out.addAttribute("d", bandData);
      out.addAttribute("fill-rule", IsEvenOddFillType(band.getFillType()) ? "evenodd" : "nonzero");
      std::string p3 = {};
      applyPaintColor(out, "fill", fs.stroke->color, fs.stroke->alpha, fs.stroke->blendMode,
                      FromTGFX(band.getBounds()), alpha, &p3);
      applyP3Style(out, p3);
      out.closeElementSelfClosing();
    }
    const Element* textSource = _currentEntry == nullptr ? nullptr : _currentEntry->source;
    FillStrokeInfo alignedAnimFs = fs;
    Stroke frozenAlignedStroke = *fs.stroke;
    if (freezeAdaptiveStrokeAnimations) {
      alignedAnimFs.stroke = &frozenAlignedStroke;
    }
    if (!bandFailed && textNeedsChildAnimates(text, alignedAnimFs)) {
      writePendingElementAnimates(out, alignedAnimFs, alpha, textSource, false);
      if (_animator != nullptr && _animator->HasTextPositionAnimates(text)) {
        _animator->WriteTextPositionAnimates(out, text);
      }
    }
    out.closeElement();
    return !bandFailed;
  }
  FillStrokeInfo glyphFs = fs;
  std::optional<Stroke> adaptiveBaseStroke = std::nullopt;
  if (adaptiveGlyphDash) {
    adaptiveBaseStroke.emplace(*fs.stroke);
    adaptiveBaseStroke->dashes.clear();
    adaptiveBaseStroke->dashOffset = 0.0f;
    glyphFs.stroke = &*adaptiveBaseStroke;
  }
  out.openElement("g");
  std::string transform =
      _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }

  bool fitGradientToRun = IsGradientSource(fs.fill != nullptr ? fs.fill->color : nullptr) ||
                          IsGradientSource(fs.stroke != nullptr ? fs.stroke->color : nullptr);
  if (fitGradientToRun) {
    float minX = std::numeric_limits<float>::max();
    float minY = std::numeric_limits<float>::max();
    float maxX = std::numeric_limits<float>::lowest();
    float maxY = std::numeric_limits<float>::lowest();
    for (const auto& item : items) {
      if (item.pathData == nullptr) {
        continue;
      }
      PathData baked = PathDataFromSVGString("");
      baked = *item.pathData;
      baked.transform(item.transform);
      Rect b = baked.getBounds();
      minX = std::min(minX, b.x);
      minY = std::min(minY, b.y);
      maxX = std::max(maxX, b.x + b.width);
      maxY = std::max(maxY, b.y + b.height);
    }
    if (maxX > minX && maxY > minY) {
      _gradientUserSpaceBounds = Rect::MakeLTRB(minX, minY, maxX, maxY);
    }
  }

  bool suppressBasePainter = false;
  if (!styles.empty() && (fs.fill != nullptr || fs.stroke != nullptr)) {
    bool sawVectorGlyph = false;
    suppressBasePainter = true;
    for (const auto& item : items) {
      if (item.pathData == nullptr) {
        continue;
      }
      sawVectorGlyph = true;
      if (item.glyphIndex >= styles.size() || !HasDirectGlyphStyle(styles[item.glyphIndex])) {
        suppressBasePainter = false;
        break;
      }
      const auto& style = styles[item.glyphIndex];
      if (fs.fill != nullptr && style.fillColor.alpha < 1.0f) {
        suppressBasePainter = false;
        break;
      }
      if (fs.stroke != nullptr && style.strokeColor.alpha < 1.0f) {
        suppressBasePainter = false;
        break;
      }
    }
    suppressBasePainter = sawVectorGlyph && suppressBasePainter;
  }
  if (!suppressBasePainter) {
    _currentPaintMatrix = _baseTransform * m;
    applyPainters(out, glyphFs, {}, alpha);
  }
  _gradientUserSpaceBounds = {};
  out.closeElementStart();

  for (const auto& item : items) {
    if (item.pathData != nullptr) {
      const GlyphPaintStyle* style = nullptr;
      if (item.glyphIndex < styles.size() && HasDirectGlyphStyle(styles[item.glyphIndex])) {
        style = &styles[item.glyphIndex];
      }
      if (!adaptiveGlyphDash) {
        if (style == nullptr) {
          writeGlyphOutlinePath(out, item, fs, alpha, false, nullptr, fitGradientToRun);
        } else if (fs.fill != nullptr) {
          const float weight = style->fillColor.alpha;
          if (weight < 1.0f) {
            writeGlyphOutlinePath(out, item, fs, alpha, false, style, fitGradientToRun);
          }
          if (weight > 0.0f) {
            writeGlyphOutlinePath(out, item, fs, alpha, true, style, fitGradientToRun);
          }
        } else if (fs.stroke != nullptr) {
          const float colorWeight = style->strokeColor.alpha;
          const bool widthOverride = style->strokeWidthFactor > 0.0f || style->strokeWidth != 0.0f;
          if (colorWeight < 1.0f) {
            writeGlyphOutlinePath(out, item, fs, alpha, false, style, fitGradientToRun);
          }
          if (colorWeight > 0.0f || widthOverride) {
            writeGlyphOutlinePath(out, item, fs, alpha, true, style, fitGradientToRun);
          }
        } else {
          writeGlyphOutlinePath(out, item, fs, alpha, false, style, fitGradientToRun);
        }
        continue;
      }
      FillStrokeInfo fillPathFs = fs;
      fillPathFs.stroke = nullptr;
      if (fs.fill != nullptr) {
        if (style == nullptr) {
          writeGlyphOutlinePath(out, item, fillPathFs, alpha, false, nullptr, fitGradientToRun,
                                true);
        } else {
          const float weight = style->fillColor.alpha;
          if (weight < 1.0f) {
            writeGlyphOutlinePath(out, item, fillPathFs, alpha, false, style, fitGradientToRun);
          }
          if (weight > 0.0f) {
            writeGlyphOutlinePath(out, item, fillPathFs, alpha, true, style, fitGradientToRun);
          }
        }
      }
      if (fs.stroke == nullptr || !(fs.stroke->width > 0.0f)) {
        continue;
      }
      const Element* ownerElement = _currentEntry == nullptr ? nullptr : _currentEntry->element;
      const Text* ownerText = ownerElement != nullptr && ownerElement->nodeType() == NodeType::Text
                                  ? static_cast<const Text*>(ownerElement)
                                  : nullptr;
      if (style == nullptr) {
        std::string dashedData = {};
        bool strokeEmpty = false;
        if (!BuildAdaptiveGlyphStrokeData(item, fs.stroke, glyphDash.pattern, &dashedData,
                                          &strokeEmpty)) {
          if (reportAdaptiveDashMaterializeFailure(
                  "adaptive stroke dash could not be materialized for glyph outlines.",
                  glyphSource)) {
            return false;
          }
          continue;
        }
        if (strokeEmpty) {
          continue;
        }
        FillStrokeInfo strokePathFs = fs;
        strokePathFs.fill = nullptr;
        Stroke frozenPathStroke = *fs.stroke;
        if (freezeAdaptiveStrokeAnimations) {
          strokePathFs.stroke = &frozenPathStroke;
        }
        FillStrokeInfo identityPathFs = {};
        identityPathFs.stroke = fs.stroke;
        const bool animatedOwner = ownerText != nullptr && hasTextGlyphAnimates(strokePathFs);
        bool translationHost = false;
        if (animatedOwner) {
          translationHost =
              hasTextModifierTranslationHost(ownerText, item.glyphIndex, strokePathFs);
        }
        if (translationHost) {
          out.openElement("g");
          out.closeElementStart();
        }
        out.openElement("path");
        applyElementIdentity(out, glyphSource, identityPathFs, item.glyphIndex, false);
        out.addAttribute("d", dashedData);
        out.addAttribute("fill", "none");
        if (translationHost) {
          out.closeElementSelfClosing();
          writeTextGlyphAnimates(out, ownerText, item.glyphIndex, item.transform, strokePathFs,
                                 alpha, true, true);
          out.closeElement();
        } else if (animatedOwner) {
          out.closeElementStart();
          writeTextGlyphAnimates(out, ownerText, item.glyphIndex, item.transform, strokePathFs,
                                 alpha, true);
          out.closeElement();
        } else {
          out.closeElementSelfClosing();
        }
        continue;
      }
      const Stroke* stroke = fs.stroke;
      FillStrokeInfo strokePathFs = fs;
      strokePathFs.fill = nullptr;
      Stroke frozenPathStroke = *stroke;
      if (freezeAdaptiveStrokeAnimations) {
        strokePathFs.stroke = &frozenPathStroke;
      }
      FillStrokeInfo identityPathFs = {};
      identityPathFs.stroke = stroke;
      const bool baseAnimatedOwner = ownerText != nullptr && hasTextGlyphAnimates(strokePathFs);
      const float colorWeight = style->strokeColor.alpha;
      const bool widthOverride = style->strokeWidthFactor > 0.0f || style->strokeWidth != 0.0f;
      if (colorWeight < 1.0f) {
        std::string dashedData = {};
        bool strokeEmpty = false;
        if (!BuildAdaptiveGlyphStrokeData(item, stroke, glyphDash.pattern, &dashedData,
                                          &strokeEmpty)) {
          if (reportAdaptiveDashMaterializeFailure(
                  "adaptive stroke dash could not be materialized for glyph outlines.",
                  glyphSource)) {
            return false;
          }
        } else if (!strokeEmpty) {
          const float opacity = baseAnimatedOwner ? alpha : alpha * style->alpha;
          const bool translationHost =
              baseAnimatedOwner &&
              hasTextModifierTranslationHost(ownerText, item.glyphIndex, strokePathFs);
          if (translationHost) {
            out.openElement("g");
            out.closeElementStart();
          }
          out.openElement("path");
          applyElementIdentity(out, glyphSource, identityPathFs, item.glyphIndex, false);
          out.addAttribute("d", dashedData);
          out.addAttribute("fill", "none");
          Stroke clearedStroke = *stroke;
          clearedStroke.dashes.clear();
          clearedStroke.dashOffset = 0.0f;
          std::string p3 = {};
          applyStrokeAttributes(out, &clearedStroke, {}, &p3, opacity);
          applyP3Style(out, p3);
          if (translationHost) {
            out.closeElementSelfClosing();
            writeTextGlyphAnimates(out, ownerText, item.glyphIndex, item.transform, strokePathFs,
                                   alpha, true, true);
            out.closeElement();
          } else if (baseAnimatedOwner) {
            out.closeElementStart();
            writeTextGlyphAnimates(out, ownerText, item.glyphIndex, item.transform, strokePathFs,
                                   alpha, true);
            out.closeElement();
          } else {
            out.closeElementSelfClosing();
          }
        }
      }
      if (colorWeight > 0.0f || widthOverride) {
        const float width = BlendGlyphStrokeWidth(stroke->width, *style);
        if (width > 0.0f) {
          Stroke styledStroke = *stroke;
          styledStroke.width = width;
          const auto styledDash = BuildStrokeDashPattern(&styledStroke);
          std::string dashedData = {};
          bool strokeEmpty = true;
          bool materialized = styledDash.result == DashPatternResult::Pattern &&
                              styledDash.pattern.mode == DashMode::Adaptive &&
                              BuildAdaptiveGlyphStrokeData(item, &styledStroke, styledDash.pattern,
                                                           &dashedData, &strokeEmpty);
          if (!materialized) {
            if (reportAdaptiveDashMaterializeFailure(
                    "adaptive stroke dash could not be materialized for glyph outlines.",
                    glyphSource)) {
              return false;
            }
          } else if (!strokeEmpty) {
            std::string strokeColor = {};
            float opacity = 0.0f;
            if (style->strokeColor.alpha > 0.0f) {
              strokeColor = ColorToSVGString(style->strokeColor);
              opacity = std::clamp(style->strokeColor.alpha * stroke->alpha * alpha * style->alpha,
                                   0.0f, 1.0f);
            } else {
              float colorAlpha = 1.0f;
              strokeColor = getColorSourceRef(stroke->color, &colorAlpha, {});
              opacity = std::clamp(colorAlpha * stroke->alpha * alpha * style->alpha, 0.0f, 1.0f);
            }
            out.openElement("path");
            applyElementIdentity(out, glyphSource, identityPathFs, item.glyphIndex, true);
            out.addAttribute("d", dashedData);
            out.addAttribute("fill", "none");
            out.addAttribute("stroke", strokeColor);
            if (opacity < 1.0f) {
              out.addAttribute("stroke-opacity", CssFloatToString(opacity));
            }
            ApplyGlyphStrokeGeometryAttributes(out, stroke, width);
            out.closeElementSelfClosing();
          }
        } else {
          out.openElement("path");
          applyElementIdentity(out, glyphSource, identityPathFs, item.glyphIndex, true);
          out.addAttribute("transform", MatrixToSVGTransform(item.transform));
          out.addAttribute("d", PathDataToSVGString(*item.pathData));
          out.addAttribute("fill", "none");
          out.addAttribute("stroke", "none");
          out.closeElementSelfClosing();
        }
      }
      continue;
    }
    if (item.image == nullptr) {
      continue;
    }
    bool mimeRecognized = true;
    std::string failureReason = {};
    std::string href = {};
    int imgW = 0;
    int imgH = 0;
    if (_host == nullptr ||
        !_host->resolveImageHref(item.image, ImageConsumer::BitmapGlyph, _instancePath, &imgW,
                                 &imgH, &href, &mimeRecognized, &failureReason) ||
        href.empty()) {
      if (_host != nullptr) {
        report("Glyph bitmap cannot resolve its image bytes: " +
                   (failureReason.empty() ? std::string("image bytes are unavailable")
                                          : failureReason),
               "image-resource-missing",
               (_rejectUnsupported || _bakeUnsupported) ? SVGDiagnosticAction::Rejected
                                                        : SVGDiagnosticAction::Dropped);
      }
      continue;
    }
    if (!mimeRecognized) {
      report(
          "Glyph bitmap: encoded bytes are outside the PNG/JPEG/WebP/GIF set; declared with "
          "the MIME type sniffed from the payload (application/octet-stream when "
          "unrecognised).",
          "image-mime", SVGDiagnosticAction::Approximated);
    }
    if (imgW <= 0 || imgH <= 0) {
      continue;
    }
    out.openElement("image");
    applyElementIdentity(out, _currentEntry == nullptr ? nullptr : _currentEntry->source, fs,
                         item.glyphIndex, false);
    out.addAttribute("href", href);
    out.addRequiredAttribute("width", static_cast<float>(imgW));
    out.addRequiredAttribute("height", static_cast<float>(imgH));
    out.addAttribute("transform", MatrixToSVGTransform(item.transform));
    if (alpha < 1.0f) {
      out.addAttribute("opacity", CssFloatToString(alpha));
    }
    out.closeElementSelfClosing();
  }

  const Element* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
  FillStrokeInfo animFs = fs;
  std::optional<Stroke> frozenStroke = std::nullopt;
  if (adaptiveGlyphDash && freezeAdaptiveStrokeAnimations && fs.stroke != nullptr) {
    frozenStroke.emplace(*fs.stroke);
    animFs.stroke = &*frozenStroke;
  }
  if (textNeedsChildAnimates(text, animFs)) {
    writePendingElementAnimates(out, animFs, alpha, source, false);
    if (_animator != nullptr && _animator->HasTextPositionAnimates(text)) {
      _animator->WriteTextPositionAnimates(out, text);
    }
  }
  out.closeElement();
  return true;
}

void SVGDocumentEmitter::writeGlyphOutlinePath(XMLBuilder& out, const GlyphDrawItem& item,
                                               const FillStrokeInfo& fs, float alpha, bool overlay,
                                               const GlyphPaintStyle* style, bool fitGradientToRun,
                                               bool forceStrokeNone) {
  if (item.pathData == nullptr) {
    return;
  }
  const Element* ownerElement = _currentEntry == nullptr ? nullptr : _currentEntry->element;
  const Text* ownerText = ownerElement != nullptr && ownerElement->nodeType() == NodeType::Text
                              ? static_cast<const Text*>(ownerElement)
                              : nullptr;
  const bool animatedOwner = !overlay && ownerText != nullptr && hasTextGlyphAnimates(fs);
  const bool translationHost =
      animatedOwner && hasTextModifierTranslationHost(ownerText, item.glyphIndex, fs);
  if (translationHost) {
    out.openElement("g");
    out.closeElementStart();
  }
  out.openElement("path");
  applyElementIdentity(out, _currentEntry == nullptr ? nullptr : _currentEntry->source, fs,
                       item.glyphIndex, overlay);
  if (fitGradientToRun && !overlay) {
    PathData baked = PathDataFromSVGString("");
    baked = *item.pathData;
    baked.transform(item.transform);
    out.addAttribute("d", PathDataToSVGString(baked));
  } else {
    out.addAttribute("transform", MatrixToSVGTransform(item.transform));
    out.addAttribute("d", PathDataToSVGString(*item.pathData));
  }
  if (forceStrokeNone) {
    out.addAttribute("stroke", "none");
  }
  if (style != nullptr) {
    if (overlay && fs.fill != nullptr) {
      out.addAttribute("fill", ColorToSVGString(style->fillColor));
      float opacity =
          std::clamp(style->fillColor.alpha * fs.fill->alpha * alpha * style->alpha, 0.0f, 1.0f);
      if (opacity < 1.0f) {
        out.addAttribute("fill-opacity", CssFloatToString(opacity));
      }
      if (fs.fill->fillRule == FillRule::EvenOdd) {
        out.addAttribute("fill-rule", "evenodd");
      }
      out.addAttribute("stroke", "none");
    } else if (overlay && fs.stroke != nullptr) {
      const Stroke* stroke = fs.stroke;
      float width = BlendGlyphStrokeWidth(stroke->width, *style);
      std::string strokeColor = {};
      float opacity = 0.0f;
      if (style->strokeColor.alpha > 0.0f) {
        strokeColor = ColorToSVGString(style->strokeColor);
        opacity =
            std::clamp(style->strokeColor.alpha * stroke->alpha * alpha * style->alpha, 0.0f, 1.0f);
      } else {
        float colorAlpha = 1.0f;
        strokeColor = getColorSourceRef(stroke->color, &colorAlpha, {});
        opacity = std::clamp(colorAlpha * stroke->alpha * alpha * style->alpha, 0.0f, 1.0f);
      }
      if (width > 0.0f) {
        out.addAttribute("fill", "none");
        out.addAttribute("stroke", strokeColor);
        if (opacity < 1.0f) {
          out.addAttribute("stroke-opacity", CssFloatToString(opacity));
        }
        if (width != 1.0f) {
          out.addAttribute("stroke-width", FloatToString(width));
        }
        if (stroke->cap == LineCap::Round) {
          out.addAttribute("stroke-linecap", "round");
        } else if (stroke->cap == LineCap::Square) {
          out.addAttribute("stroke-linecap", "square");
        }
        if (stroke->join == LineJoin::Round) {
          out.addAttribute("stroke-linejoin", "round");
        } else if (stroke->join == LineJoin::Bevel) {
          out.addAttribute("stroke-linejoin", "bevel");
        }
        if (stroke->join == LineJoin::Miter && stroke->miterLimit != 4.0f) {
          out.addAttribute("stroke-miterlimit", FloatToString(stroke->miterLimit));
        }
        const auto dash = BuildStrokeDashPattern(stroke);
        if (dash.result == DashPatternResult::Pattern && dash.pattern.mode == DashMode::Fixed &&
            !dash.pattern.intervals.empty()) {
          out.addAttribute("stroke-dasharray", JoinFloats(dash.pattern.intervals.data(),
                                                          dash.pattern.intervals.size(), ','));
        }
        if (std::isfinite(stroke->dashOffset) && stroke->dashOffset != 0.0f) {
          out.addAttribute("stroke-dashoffset", FloatToString(stroke->dashOffset));
        }
      } else {
        out.addAttribute("fill", "none");
        out.addAttribute("stroke", "none");
      }
    } else if (!overlay) {
      const float opacity = animatedOwner ? alpha : alpha * style->alpha;
      if (fs.fill != nullptr) {
        applyFillAttributes(out, fs.fill, {}, nullptr, opacity);
        out.addAttribute("stroke", "none");
      } else if (fs.stroke != nullptr) {
        out.addAttribute("fill", "none");
        applyStrokeAttributes(out, fs.stroke, {}, nullptr, opacity);
      }
    }
  }
  if (translationHost) {
    out.closeElementSelfClosing();
    writeTextGlyphAnimates(out, ownerText, item.glyphIndex, item.transform, fs, alpha, true, true);
    out.closeElement();
    return;
  }
  if (animatedOwner) {
    out.closeElementStart();
    writeTextGlyphAnimates(out, ownerText, item.glyphIndex, item.transform, fs, alpha);
    out.closeElement();
    return;
  }
  out.closeElementSelfClosing();
}

void SVGDocumentEmitter::writeGradientStops(const std::vector<ColorStop*>& stops,
                                            bool allowAnimations) {
  for (const auto* stop : stops) {
    if (stop == nullptr) {
      continue;
    }
    _defs->openElement("stop");
    _defs->addAttribute("offset", FloatToString(stop->offset));
    float alpha = stop->color.alpha;
    std::string srgbHex = ColorToSVGString(stop->color);
    _defs->addAttribute("stop-color", srgbHex);
    if (alpha < 1.0f) {
      _defs->addAttribute("stop-opacity", CssFloatToString(alpha));
    }
    if (stop->color.colorSpace == ColorSpace::DisplayP3) {
      std::string style = {};
      style.reserve(120);
      style += "stop-color:";
      style += srgbHex;
      style += ";stop-color:";
      style += ColorToDisplayP3String(stop->color);
      style += ";stop-opacity:";
      style += FloatToString(alpha);
      style += ';';
      _defs->addAttribute("style", style);
    }
    if (!allowAnimations || _animator == nullptr || !_animator->HasStopAnimates(stop)) {
      _defs->closeElementSelfClosing();
      continue;
    }
    _defs->closeElementStart();
    _animator->WriteStopAnimates(*_defs, stop);
    _defs->closeElement();
  }
}

void SVGDocumentEmitter::finishGradientDef(const Node* gradient, const Matrix& matrix,
                                           const std::vector<ColorStop*>& stops,
                                           bool fitsToGeometry) {
  Matrix effectiveMatrix = matrix;
  bool useUserSpace = !fitsToGeometry;
  if (fitsToGeometry && !_gradientUserSpaceBounds.isEmpty()) {
    const Rect& b = _gradientUserSpaceBounds;
    constexpr float MinFitScale = 1.0f / 16.0f;
    float sx = std::max(b.width, MinFitScale);
    float sy = std::max(b.height, MinFitScale);
    Matrix bboxMatrix = {sx, 0.0f, 0.0f, sy, b.x, b.y};
    effectiveMatrix = bboxMatrix * matrix;
    useUserSpace = true;
  }
  _defs->addAttribute("gradientUnits", useUserSpace ? "userSpaceOnUse" : "objectBoundingBox");
  if (!effectiveMatrix.isIdentity()) {
    _defs->addAttribute("gradientTransform", MatrixToSVGTransform(effectiveMatrix));
  }
  bool degeneratelyCollapsed = false;
  if (gradient != nullptr && gradient->nodeType() == NodeType::LinearGradient) {
    const auto* linear = static_cast<const LinearGradient*>(gradient);
    float dx = linear->endPoint.x - linear->startPoint.x;
    float dy = linear->endPoint.y - linear->startPoint.y;
    degeneratelyCollapsed = dx * dx + dy * dy < 1e-8f;
  } else if (gradient != nullptr && gradient->nodeType() == NodeType::RadialGradient) {
    const auto* radial = static_cast<const RadialGradient*>(gradient);
    degeneratelyCollapsed = radial->radius < 1e-4f && radial->radius >= 0.0f;
  }
  bool degradedGradient =
      gradient != nullptr && (gradient->nodeType() == NodeType::ConicGradient ||
                              gradient->nodeType() == NodeType::DiamondGradient);
  bool geometryAnimated = !degeneratelyCollapsed && !degradedGradient && _animator != nullptr &&
                          _animator->HasGradientGeometryAnimates(gradient);
  if (stops.empty() && !geometryAnimated) {
    _defs->closeElementSelfClosing();
    return;
  }
  _defs->closeElementStart();
  if (geometryAnimated) {
    _animator->WriteGradientGeometryAnimates(*_defs, gradient);
  }
  writeGradientStops(stops, !degradedGradient);
  _defs->closeElement();
}

void SVGDocumentEmitter::writeColorSourceDef(const ColorSource* source, const std::string& id) {
  if (source == nullptr) {
    return;
  }
  switch (source->nodeType()) {
    case NodeType::LinearGradient: {
      auto* grad = static_cast<const LinearGradient*>(source);
      float dx = grad->endPoint.x - grad->startPoint.x;
      float dy = grad->endPoint.y - grad->startPoint.y;
      bool degenerate = dx * dx + dy * dy < 1e-8f;
      _defs->openElement("linearGradient");
      _defs->addAttribute("id", id);
      _defs->addRequiredAttribute("x1", grad->startPoint.x);
      _defs->addRequiredAttribute("y1", grad->startPoint.y);
      _defs->addRequiredAttribute("x2", grad->endPoint.x);
      _defs->addRequiredAttribute("y2", grad->endPoint.y);
      std::vector<ColorStop*> stops = grad->colorStops;
      if (stops.size() > 1 && degenerate) {
        stops = {stops.front()};
      }
      finishGradientDef(grad, grad->matrix, stops, grad->fitsToGeometry);
      break;
    }
    case NodeType::RadialGradient: {
      auto* grad = static_cast<const RadialGradient*>(source);
      bool degenerate = grad->radius < 1e-4f && grad->radius >= 0.0f;
      _defs->openElement("radialGradient");
      _defs->addAttribute("id", id);
      _defs->addRequiredAttribute("cx", grad->center.x);
      _defs->addRequiredAttribute("cy", grad->center.y);
      _defs->addRequiredAttribute("r", grad->radius);
      std::vector<ColorStop*> stops = grad->colorStops;
      if (stops.size() > 1 && degenerate) {
        stops = {stops.back()};
      }
      finishGradientDef(grad, grad->matrix, stops, grad->fitsToGeometry);
      break;
    }
    case NodeType::ConicGradient: {
      auto* grad = static_cast<const ConicGradient*>(source);
      report("Conic gradient '" + ReportName(grad) +
                 "' degrades to a radial gradient; angular distribution is lost.",
             "unsupported-feature",
             (_rejectUnsupported || _bakeUnsupported) ? SVGDiagnosticAction::Rejected
                                                      : SVGDiagnosticAction::Approximated,
             grad);
      if (_rejected) {
        return;
      }
      _defs->addRawContent(std::string(_indentSpaces, ' ') +
                           "<!-- conic gradient degraded to radial -->\n");
      _defs->openElement("radialGradient");
      _defs->addAttribute("id", id);
      _defs->addRequiredAttribute("cx", grad->center.x);
      _defs->addRequiredAttribute("cy", grad->center.y);
      _defs->addAttribute("r", grad->fitsToGeometry ? 0.5f : 100.0f);
      finishGradientDef(grad, grad->matrix, grad->colorStops, grad->fitsToGeometry);
      break;
    }
    case NodeType::DiamondGradient: {
      auto* grad = static_cast<const DiamondGradient*>(source);
      report("Diamond gradient '" + ReportName(grad) +
                 "' degrades to a radial gradient; diamond geometry is lost.",
             "unsupported-feature",
             (_rejectUnsupported || _bakeUnsupported) ? SVGDiagnosticAction::Rejected
                                                      : SVGDiagnosticAction::Approximated,
             grad);
      if (_rejected) {
        return;
      }
      _defs->addRawContent(std::string(_indentSpaces, ' ') +
                           "<!-- diamond gradient degraded to radial -->\n");
      _defs->openElement("radialGradient");
      _defs->addAttribute("id", id);
      _defs->addRequiredAttribute("cx", grad->center.x);
      _defs->addRequiredAttribute("cy", grad->center.y);
      _defs->addRequiredAttribute("r", grad->radius);
      finishGradientDef(grad, grad->matrix, grad->colorStops, grad->fitsToGeometry);
      break;
    }
    default:
      break;
  }
}

std::string SVGDocumentEmitter::writeImagePatternDef(const ImagePattern* pattern,
                                                     const Rect& shapeBounds) {
  if (pattern == nullptr) {
    return {};
  }
  if (pattern->image == nullptr) {
    report("ImagePattern has no Image resource; the fill is empty.", "image-resource-missing",
           (_rejectUnsupported || _bakeUnsupported) ? SVGDiagnosticAction::Rejected
                                                    : SVGDiagnosticAction::Dropped,
           pattern);
    return {};
  }
  bool mimeRecognized = true;
  int resolvedWidth = 0;
  int resolvedHeight = 0;
  std::string failureReason = {};
  std::string href = {};
  if (_host == nullptr ||
      !_host->resolveImageHref(pattern->image, ImageConsumer::ImagePattern, _instancePath,
                               &resolvedWidth, &resolvedHeight, &href, &mimeRecognized,
                               &failureReason) ||
      href.empty()) {
    bool encodedBudgetFailure = failureReason.find("encoded byte budget") != std::string::npos ||
                                failureReason.find("maxEncodedBytes") != std::string::npos ||
                                failureReason.find("budget") != std::string::npos;
    if (budgetFailed() || encodedBudgetFailure) {
      report("ImagePattern dropped: the encoded byte budget was exhausted.", "budget-exceeded",
             SVGDiagnosticAction::Rejected, pattern);
      return {};
    }
    report("ImagePattern dropped: image bytes unavailable" +
               (failureReason.empty() ? std::string() : " (" + failureReason + ")") +
               "; the affected fill is empty.",
           "image-resource-missing",
           (_rejectUnsupported || _bakeUnsupported) ? SVGDiagnosticAction::Rejected
                                                    : SVGDiagnosticAction::Dropped,
           pattern);
    return {};
  }
  if (!mimeRecognized) {
    report(
        "ImagePattern: encoded bytes are outside the PNG/JPEG/WebP/GIF set; declared with the "
        "MIME type sniffed from the payload (application/octet-stream when unrecognised).",
        "image-mime", SVGDiagnosticAction::Approximated, pattern);
  }

  std::string defId = _host->generateId("pattern");
  bool needsNativeTiling =
      pattern->scaleMode == ScaleMode::None &&
      (pattern->tileModeX == TileMode::Repeat || pattern->tileModeY == TileMode::Repeat);
  bool needsBaking =
      (pattern->tileModeX == TileMode::Mirror || pattern->tileModeY == TileMode::Mirror ||
       pattern->tileModeX == TileMode::Clamp || pattern->tileModeY == TileMode::Clamp);
  if (needsBaking) {
    if (_rejectUnsupported || _bakeUnsupported) {
      report(
          "ImagePattern with Mirror/Clamp tiling requires a rendered effect bitmap; the "
          "static policy rejects it.",
          "unsupported-feature", SVGDiagnosticAction::Rejected, pattern);
      return {};
    }
    report(
        "ImagePattern: Mirror/Clamp tile mode is approximated by the static document emitter; "
        "the wrap mode is lost.",
        "unsupported-feature", SVGDiagnosticAction::Approximated, pattern);
  }
  const char* imageRendering = pattern->filterMode == FilterMode::Nearest ? "pixelated" : nullptr;
  int imgW = resolvedWidth;
  int imgH = resolvedHeight;
  bool hasImageSize = imgW > 0 && imgH > 0;

  _defs->openElement("pattern");
  _defs->addAttribute("id", defId);
  _defs->addAttribute("patternUnits", "userSpaceOnUse");

  if (hasImageSize && !shapeBounds.isEmpty() && needsNativeTiling) {
    _defs->addRequiredAttribute("width", static_cast<float>(imgW));
    _defs->addRequiredAttribute("height", static_cast<float>(imgH));
    if (!pattern->matrix.isIdentity()) {
      _defs->addAttribute("patternTransform", MatrixToSVGTransform(pattern->matrix));
    }
    _defs->closeElementStart();
    _defs->openElement("image");
    _defs->addAttribute("href", href);
    if (imageRendering != nullptr) {
      _defs->addAttribute("image-rendering", imageRendering);
    }
    _defs->addRequiredAttribute("width", static_cast<float>(imgW));
    _defs->addRequiredAttribute("height", static_cast<float>(imgH));
  } else if (hasImageSize && !shapeBounds.isEmpty()) {
    _defs->addAttributeIfNonZero("x", shapeBounds.x);
    _defs->addAttributeIfNonZero("y", shapeBounds.y);
    _defs->addRequiredAttribute("width", shapeBounds.width);
    _defs->addRequiredAttribute("height", shapeBounds.height);
    _defs->closeElementStart();
    _defs->openElement("image");
    _defs->addAttribute("href", href);
    if (imageRendering != nullptr) {
      _defs->addAttribute("image-rendering", imageRendering);
    }
    Rect placed = {};
    if (ComputePlacedImageRectSVG(pattern, imgW, imgH, shapeBounds, &placed)) {
      _defs->addAttributeIfNonZero("x", placed.x - shapeBounds.x);
      _defs->addAttributeIfNonZero("y", placed.y - shapeBounds.y);
      _defs->addRequiredAttribute("width", placed.width);
      _defs->addRequiredAttribute("height", placed.height);
      _defs->addAttribute("preserveAspectRatio", "none");
    } else {
      _defs->addRequiredAttribute("width", static_cast<float>(imgW));
      _defs->addRequiredAttribute("height", static_cast<float>(imgH));
      if (!pattern->matrix.isIdentity()) {
        Matrix localMatrix = pattern->matrix;
        localMatrix.tx -= shapeBounds.x;
        localMatrix.ty -= shapeBounds.y;
        _defs->addAttribute("transform", MatrixToSVGTransform(localMatrix));
      }
    }
  } else {
    _defs->addAttribute("width", "100%");
    _defs->addAttribute("height", "100%");
    _defs->closeElementStart();
    _defs->openElement("image");
    _defs->addAttribute("href", href);
    if (imageRendering != nullptr) {
      _defs->addAttribute("image-rendering", imageRendering);
    }
    if (hasImageSize) {
      _defs->addRequiredAttribute("width", static_cast<float>(imgW));
      _defs->addRequiredAttribute("height", static_cast<float>(imgH));
    }
    if (!pattern->matrix.isIdentity()) {
      _defs->addAttribute("transform", MatrixToSVGTransform(pattern->matrix));
    }
  }
  if (_animator != nullptr && _animator->HasImagePatternAnimates(pattern)) {
    _defs->closeElementStart();
    _animator->WriteImagePatternAnimates(*_defs, pattern);
    _defs->closeElement();
  } else {
    _defs->closeElementSelfClosing();
  }
  _defs->closeElement();
  return "url(#" + defId + ")";
}

std::string SVGDocumentEmitter::getColorSourceRef(const ColorSource* source, float* outAlpha,
                                                  const Rect& shapeBounds) {
  if (source == nullptr) {
    return "none";
  }
  if (source->nodeType() == NodeType::SolidColor) {
    auto* solid = static_cast<const SolidColor*>(source);
    if (outAlpha != nullptr) {
      *outAlpha = solid->color.alpha;
    }
    return ColorToSVGString(solid->color);
  }
  if (IsGradientSource(source)) {
    const Color* collapsedColor = nullptr;
    if (source->nodeType() == NodeType::LinearGradient) {
      const auto* grad = static_cast<const LinearGradient*>(source);
      float dx = grad->endPoint.x - grad->startPoint.x;
      float dy = grad->endPoint.y - grad->startPoint.y;
      if (grad->colorStops.size() > 1 && dx * dx + dy * dy < 1e-8f) {
        collapsedColor = &grad->colorStops.front()->color;
      }
    } else if (source->nodeType() == NodeType::RadialGradient) {
      const auto* grad = static_cast<const RadialGradient*>(source);
      if (grad->colorStops.size() > 1 && grad->radius < 1e-4f && grad->radius >= 0.0f) {
        collapsedColor = &grad->colorStops.back()->color;
      }
    }
    bool animatedDegenerate = collapsedColor != nullptr && _animator != nullptr &&
                              _animator->HasGradientGeometryAnimates(source);
    if (collapsedColor != nullptr && !animatedDegenerate) {
      if (outAlpha != nullptr) {
        *outAlpha = collapsedColor->alpha;
      }
      return ColorToSVGString(*collapsedColor);
    }
    std::string defId = _host->generateId("grad");
    writeColorSourceDef(source, defId);
    if (outAlpha != nullptr) {
      *outAlpha = 1.0f;
    }
    return "url(#" + defId + ")";
  }
  if (source->nodeType() == NodeType::ImagePattern) {
    auto ref = writeImagePatternDef(static_cast<const ImagePattern*>(source), shapeBounds);
    if (!ref.empty()) {
      if (outAlpha != nullptr) {
        *outAlpha = 1.0f;
      }
      return ref;
    }
  }
  return "none";
}

}  // namespace pagx
