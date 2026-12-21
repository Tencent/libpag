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
#include "pagx/PAGXDocument.h"
#include "pagx/TextLayout.h"
#include "pagx/utils/TextSelectorUtils.h"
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
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/svg/SVGAnimationWriter.h"
#include "pagx/svg/SVGBlendMode.h"
#include "pagx/svg/SVGExportBudget.h"
#include "pagx/svg/SVGTrackCompiler.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "pagx/utils/ModifierResolver.h"
#include "pagx/utils/PolystarPath.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/StrokeGeometryUtils.h"
#include "pagx/utils/TextPaintUtils.h"
#include "pagx/utils/TextPathUtils.h"
#include "pagx/utils/TextUtils.h"
#include "pagx/utils/Woff2FontGenerator.h"
#include "pagx/xml/XMLBuilder.h"
#include "renderer/LayerBuilder.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/Font.h"
#include "tgfx/core/Path.h"
#include "tgfx/core/PathEffect.h"
#include "tgfx/core/PathGeometry.h"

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

bool IsDirectUnicode(uint32_t codePoint) {
  return codePoint != 0 && codePoint >= 0x20 && codePoint != 0x7F && codePoint <= 0xFFFF &&
         codePoint != 0xFFFF && !IsPrivateUseCodePoint(codePoint);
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

std::string NormalizeSVGId(const std::string& value) {
  if (value.empty() || IsValidSVGId(value)) {
    return value;
  }
  static constexpr char HEX[] = "0123456789abcdef";
  std::string result = "pagx_id_";
  for (auto byte : value) {
    auto code = static_cast<unsigned char>(byte);
    result += HEX[code >> 4];
    result += HEX[code & 15];
  }
  return result;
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
  return "rgb(" + FloatToString(color.red * 100.0f) + "%," +
         FloatToString(color.green * 100.0f) + "%," + FloatToString(color.blue * 100.0f) + "%)";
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

std::vector<float> BuildStrokeDashPattern(const Stroke* stroke) {
  std::vector<float> pattern = stroke->dashes;
  if (pattern.empty()) {
    return pattern;
  }
  if (pattern.size() % 2 != 0) {
    pattern.insert(pattern.end(), stroke->dashes.begin(), stroke->dashes.end());
  }
  if (stroke->cap != LineCap::Square) {
    return pattern;
  }
  float addedPaintLength = 0.0f;
  std::vector<float> simplified = {};
  for (size_t i = 0; i + 1 < pattern.size(); i += 2) {
    float painted = pattern[i];
    float unpainted = pattern[i + 1];
    if (unpainted <= stroke->width) {
      addedPaintLength += painted + unpainted;
    } else {
      simplified.push_back(painted + addedPaintLength);
      simplified.push_back(unpainted);
      addedPaintLength = 0.0f;
    }
  }
  return simplified;
}

void ApplyStrokeShapeAttributes(XMLBuilder& out, const Stroke* stroke) {
  if (stroke->width != 1.0f) {
    out.addAttribute("stroke-width", FloatToString(stroke->width));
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
  if (!stroke->dashes.empty()) {
    auto dashes = BuildStrokeDashPattern(stroke);
    if (!dashes.empty()) {
      out.addAttribute("stroke-dasharray", JoinFloats(dashes.data(), dashes.size(), ','));
    }
  }
  if (stroke->dashOffset != 0.0f) {
    out.addAttribute("stroke-dashoffset", FloatToString(stroke->dashOffset));
  }
}

bool BuildAdaptiveDashPath(tgfx::Path* path, const Stroke* stroke) {
  if (path == nullptr || stroke == nullptr) {
    return false;
  }
  auto pattern = BuildStrokeDashPattern(stroke);
  if (pattern.empty()) {
    return false;
  }
  auto effect = tgfx::PathEffect::MakeDash(pattern.data(), static_cast<int>(pattern.size()),
                                           stroke->dashOffset, true);
  return effect != nullptr && effect->filterPath(path);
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
  result.join = stroke->join == LineJoin::Round
                    ? tgfx::LineJoin::Round
                    : (stroke->join == LineJoin::Bevel ? tgfx::LineJoin::Bevel
                                                       : tgfx::LineJoin::Miter);
  result.miterLimit = stroke->miterLimit;
  return result;
}

bool BuildAlignedStrokeBand(const tgfx::Path& geometry, const Stroke* stroke, tgfx::Path* band) {
  if (band == nullptr || stroke == nullptr || geometry.isEmpty()) {
    return false;
  }
  tgfx::Path source = geometry;
  if (!stroke->dashes.empty()) {
    auto pattern = BuildStrokeDashPattern(stroke);
    // Dashes affect the stroke operator only when the authored stroke is centered; aligned bands
    // keep the same dash outline as the stroked centerline.
    if (pattern.empty()) {
      return false;
    }
    auto effect = tgfx::PathEffect::MakeDash(pattern.data(), static_cast<int>(pattern.size()),
                                             stroke->dashOffset, true);
    if (effect == nullptr || !effect->filterPath(&source)) {
      return false;
    }
  }
  auto coverage = source;
  auto tgfxStroke = MakeTGFXStroke(stroke);
  tgfxStroke.width = stroke->width * 2.0f;
  if (!(tgfxStroke.width > 0.0f) || !tgfxStroke.applyToPath(&coverage, 1.0f)) {
    return false;
  }
  if (stroke->align == StrokeAlign::Inside) {
    coverage.addPath(geometry, tgfx::PathOp::Intersect);
  } else {
    coverage.addPath(geometry, tgfx::PathOp::Difference);
  }
  if (coverage.isEmpty()) {
    return false;
  }
  coverage.setFillType(tgfx::PathFillType::EvenOdd);
  *band = coverage;
  return true;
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
    } else if (element->nodeType() == NodeType::Group ||
               element->nodeType() == NodeType::TextBox) {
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

bool HasStaticDashPathHost(const Stroke* stroke, const SVGAnimationWriter* animator,
                           bool shapeGeometryAnimated) {
  if (stroke == nullptr || shapeGeometryAnimated || stroke->width <= 0.0f || stroke->dashAdaptive ||
      stroke->dashes.empty() || BuildStrokeDashPattern(stroke).empty()) {
    return false;
  }
  return animator == nullptr || !animator->HasPainterAnimates(nullptr, stroke);
}

struct RuntimeGlyphItems {
  std::shared_ptr<PAGXDocument> document = {};
  std::vector<GlyphDrawItem> items = {};
};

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
    } else if (element->nodeType() == NodeType::Group ||
               element->nodeType() == NodeType::TextBox) {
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
    result->setEnd(static_cast<float>(EvaluateTextBinding(animator, range, selectorNames[1],
                                                         timeSeconds, range->end, animated)));
    result->setOffset(static_cast<float>(EvaluateTextBinding(animator, range, selectorNames[2],
                                                            timeSeconds, range->offset, animated)));
    result->setEaseIn(static_cast<float>(EvaluateTextBinding(animator, range, selectorNames[3],
                                                            timeSeconds, range->easeIn, animated)));
    result->setEaseOut(static_cast<float>(EvaluateTextBinding(animator, range, selectorNames[4],
                                                             timeSeconds, range->easeOut, animated)));
    result->setWeight(static_cast<float>(EvaluateTextBinding(animator, range, selectorNames[5],
                                                            timeSeconds, range->weight, animated)));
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
        tgfx::Matrix transform =
            BuildTextModifierMatrix(glyphAnchor, factor, anchorX, anchorY, positionX, positionY,
                                    rotation, scaleX, scaleY);
        if (hasStaticInverse) {
          transform = transform * staticInverse;
        }
        modifierMatrix.preConcat(transform);
      }
    }
    double painterAlpha = 1.0;
    if (fill != nullptr) {
      painterAlpha *= EvaluateTextBinding(animator, fill, "alpha", timeSeconds, fill->alpha,
                                          nullptr);
    }
    if (stroke != nullptr) {
      painterAlpha *= EvaluateTextBinding(animator, stroke, "alpha", timeSeconds, stroke->alpha,
                                          nullptr);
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
  return "matrix(" + FormatTextTrackNumber(matrix.a) + " " + FormatTextTrackNumber(matrix.b) +
         " " + FormatTextTrackNumber(matrix.c) + " " + FormatTextTrackNumber(matrix.d) + " " +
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
  const double valuesA[] = {a.matrix.a, a.matrix.b, a.matrix.c, a.matrix.d, a.matrix.tx, a.matrix.ty};
  const double valuesB[] = {b.matrix.a, b.matrix.b, b.matrix.c, b.matrix.d, b.matrix.tx, b.matrix.ty};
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
  if (!RefineTextGlyphInterval(sampler, startTime, midTime, startValue, midValue, depth + 1,
                               times, values)) {
    return false;
  }
  times->push_back(midTime);
  values->push_back(midValue);
  return RefineTextGlyphInterval(sampler, midTime, endTime, midValue, endValue, depth + 1, times,
                                 values);
}

int64_t GcdInt64(int64_t a, int64_t b) {
  while (b != 0) {
    int64_t temp = a % b;
    a = b;
    b = temp;
  }
  return a < 0 ? -a : a;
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
      _budget(std::move(budget)), _indentSpaces(indentSpaces), _document(document) {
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
    report("repeater copies animation cannot combine with an animated painter.",
           "repeater-copies", SVGDiagnosticAction::Rejected, layer);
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
    if (layer->styles.empty()) {
      report(message + " The legacy aggregated filter is kept as an explicit approximation.",
             "effect-plan-unsupported", SVGDiagnosticAction::Approximated, layer);
    }
    std::string filterId = _host->writeDocumentFilterAndStyleDefs(layer->filters, layer->styles,
                                                                  layer, context.filterId);
    for (const auto& diagnostic : plan.diagnostics) {
      auto action = diagnostic.action;
      if (action == SVGDiagnosticAction::Rejected) {
        action = SVGDiagnosticAction::Approximated;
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
    report("modifier resolution exceeded maxGeneratedElements or its geometry quota; the layer "
           "has no complete vector output.",
           "budget-exceeded", SVGDiagnosticAction::Rejected);
    return {};
  }
  return resolved;
}

void SVGDocumentEmitter::writeElements(XMLBuilder& out, const std::vector<Element*>& elements,
                                       const Matrix& transform, float alpha, float outerAlpha,
                                       const TextBox* parentTextBox, LayerPlacement targetPlacement,
                                       bool acceptAnyPlacement) {
  if (failed()) {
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
  processVectorScope(out, walked, transform, alpha, outerAlpha, parentTextBox, accumulator, 0,
                     targetPlacement, acceptAnyPlacement);
  flushPendingOutputs(out, accumulator);
  _pendingOutputs = std::move(savedOutputs);
  _groupSteps = std::move(savedGroupSteps);
}

void SVGDocumentEmitter::processVectorScope(XMLBuilder& out, const std::vector<Element*>& elements,
                                            const Matrix& transform, float alpha, float outerAlpha,
                                            const TextBox* parentTextBox,
                                            std::vector<AccumulatedGeometry>& accumulator,
                                            size_t scopeStart, LayerPlacement targetPlacement,
                                            bool acceptAnyPlacement) {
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
        PendingOutput pending = {};
        pending.fs = painterFs;
        pending.begin = scopeStart;
        pending.end = accumulator.size();
        pending.alpha = alpha;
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
        entry.transform = transform;
        entry.alpha = alpha;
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
        step.prefix = transform;
        _groupSteps.push_back(step);
        Matrix boxMatrix = transform * BuildGroupMatrix(box);
        float boxAlpha = alpha * box->alpha;
        processVectorScope(out, box->elements, boxMatrix, boxAlpha, outerAlpha, box, accumulator,
                           accumulator.size(), targetPlacement, acceptAnyPlacement);
        _groupSteps.pop_back();
        break;
      }
      case NodeType::TextModifier: {
        auto* modifier = static_cast<const TextModifier*>(element);
        size_t totalGlyphs = 0;
        for (size_t i = scopeStart; i < accumulator.size(); ++i) {
          auto* accumulated = accumulator[i].element;
          if (accumulated != nullptr && accumulated->nodeType() == NodeType::Text) {
            totalGlyphs += TextGlyphCount(*static_cast<const Text*>(accumulated));
          }
        }
        size_t baseIndex = 0;
        for (size_t i = scopeStart; i < accumulator.size(); ++i) {
          auto& entry = accumulator[i];
          if (entry.element == nullptr || entry.element->nodeType() != NodeType::Text) {
            continue;
          }
          auto* text = static_cast<const Text*>(entry.element);
          auto count = TextGlyphCount(*text);
          if (entry.glyphStyles.size() != count) {
            entry.glyphStyles.resize(count);
          }
          ApplyTextModifierPaint(*modifier, baseIndex, totalGlyphs, &entry.glyphStyles);
          baseIndex += count;
        }
        break;
      }
      case NodeType::TextPath: {
        auto* textPath = static_cast<const TextPath*>(element);
        struct ScopeGlyphs {
          size_t entryIndex = 0;
          Matrix inverseTransform = {};
          std::vector<GlyphPlacement> placements = {};
        };
        std::vector<ScopeGlyphs> scopeGlyphs = {};
        std::vector<TextPathGlyphInput> inputs = {};
        bool usable = true;
        for (size_t i = scopeStart; i < accumulator.size() && usable; ++i) {
          const auto& entry = accumulator[i];
          if (entry.element == nullptr || entry.element->nodeType() != NodeType::Text) {
            continue;
          }
          Matrix inverse = {};
          if (!TryInvertAffineMatrix(entry.transform, &inverse)) {
            report("TextPath '" + ReportName(textPath) +
                       "' spans a singular Text transform; the glyphs are left unplaced.",
                   "text-path-singular",
                   (_rejectUnsupported || _bakeUnsupported) ? SVGDiagnosticAction::Rejected
                                                            : SVGDiagnosticAction::Dropped,
                   textPath);
            usable = false;
            break;
          }
          auto* text = static_cast<const Text*>(entry.element);
          auto origin = text->renderPosition();
          if (entry.textBox != nullptr) {
            origin.x += entry.textBox->padding.left;
            origin.y += entry.textBox->padding.top;
          }
          ScopeGlyphs glyphs = {};
          glyphs.entryIndex = i;
          glyphs.inverseTransform = inverse;
          glyphs.placements =
              ComputeGlyphPlacements(*text, origin.x, origin.y, entry.glyphTransforms);
          for (const auto& placement : glyphs.placements) {
            Matrix scopeTransform = entry.transform * placement.transform;
            inputs.push_back({scopeTransform, placement.anchor, placement.advance});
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
            for (const auto& placement : glyphs.placements) {
              auto& transform = entry.glyphTransforms[placement.glyphIndex];
              transform.transform = glyphs.inverseTransform * outputs[cursor++];
              transform.valid = true;
            }
          }
        }
        break;
      }
      case NodeType::Group: {
        auto* group = static_cast<const Group*>(element);
        Matrix groupMatrix = transform * BuildGroupMatrix(group);
        const Repeater* copyRepeater = nullptr;
        size_t copyIndex = 0;
        const bool isCopy =
            _resolver != nullptr && _resolver->repeaterCopyOf(group, &copyRepeater, &copyIndex);
        bool animatedCopyAlpha = isCopy && _animator != nullptr && copyRepeater != nullptr &&
                                 _animator->HasRepeaterCopiesAnimates(copyRepeater);
        float groupAlpha = alpha * (animatedCopyAlpha ? 1.0f : group->alpha);
        const Element* authored =
            isCopy || _resolver == nullptr ? nullptr : _resolver->sourceOf(element);
        const Group* stepGroup = authored != nullptr && (authored->nodeType() == NodeType::Group ||
                                                         authored->nodeType() == NodeType::TextBox)
                                     ? static_cast<const Group*>(authored)
                                     : group;
        SVGGroupTransformStep step = {};
        step.group = stepGroup;
        step.prefix = transform;
        if (isCopy) {
          step.repeater = copyRepeater;
          step.copyIndex = copyIndex;
          _activeCopies.push_back({copyRepeater, copyIndex});
        }
        _groupSteps.push_back(step);
        processVectorScope(out, group->elements, groupMatrix, groupAlpha, outerAlpha, localTextBox,
                           accumulator, accumulator.size(), targetPlacement, acceptAnyPlacement);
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
  if (!_outlineTextAsLayer || _textMode != SVGTextExportMode::Fidelity ||
      fs.stroke != nullptr || fs.fill == nullptr || fs.fill->color == nullptr ||
      fs.fill->color->nodeType() != NodeType::SolidColor || entry.element == nullptr ||
      entry.element->nodeType() != NodeType::Text) {
    return false;
  }
  const auto* solid = static_cast<const SolidColor*>(fs.fill->color);
  if (solid->color.alpha < 1.0f || fs.fill->alpha < 1.0f) {
    return false;
  }
  if (!entry.glyphStyles.empty()) {
    for (const auto& style : entry.glyphStyles) {
      if (HasDirectGlyphStyle(style)) {
        return false;
      }
    }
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
  out.addAttribute("fill", ColorToSVGString(
                               static_cast<const SolidColor*>(fs.fill->color)->color));
  out.addAttribute("fill-opacity", CssFloatToString(std::clamp(alpha, 0.0f, 1.0f)));
  out.addAttribute("stroke", "none");
  out.closeElementSelfClosing();
  _currentEntry = savedEntry;
}

void SVGDocumentEmitter::flushPendingOutputs(XMLBuilder& out,
                                             const std::vector<AccumulatedGeometry>& accumulator) {
  if (_pendingOutputs.empty()) {
    return;
  }
  auto outputs = std::move(_pendingOutputs);
  _pendingOutputs.clear();
  std::vector<bool> emitted(accumulator.size(), false);
  for (size_t outputIndex = 0; outputIndex < outputs.size(); ++outputIndex) {
    const auto& pending = outputs[outputIndex];
    if (pending.begin + 1 == pending.end && pending.begin < accumulator.size() &&
        _textMode == SVGTextExportMode::Native &&
        accumulator[pending.begin].element != nullptr &&
        accumulator[pending.begin].element->nodeType() == NodeType::Text) {
      if (emitted[pending.begin]) {
        continue;
      }
      FillStrokeInfo merged = pending.fs;
      for (size_t other = outputIndex + 1; other < outputs.size(); ++other) {
        if (outputs[other].begin != pending.begin || outputs[other].end != pending.end) {
          continue;
        }
        if (outputs[other].fs.fill != nullptr) {
          merged.fill = outputs[other].fs.fill;
        }
        if (outputs[other].fs.stroke != nullptr) {
          merged.stroke = outputs[other].fs.stroke;
        }
      }
      emitted[pending.begin] = true;
      emitGeometryWithFs(out, accumulator[pending.begin], merged, pending.alpha);
      continue;
    }
    size_t i = pending.begin;
    while (i < pending.end && i < accumulator.size()) {
      if (!emitted[i] && canMergeOutlineText(accumulator[i], pending.fs)) {
        std::vector<const AccumulatedGeometry*> batch = {};
        size_t next = i;
        while (next < pending.end && next < accumulator.size() && !emitted[next] &&
               canMergeOutlineText(accumulator[next], pending.fs)) {
          batch.push_back(&accumulator[next]);
          emitted[next] = true;
          ++next;
        }
        writeMergedOutlineText(out, batch, pending.fs, pending.alpha);
        i = next;
        continue;
      }
      if (!emitted[i]) {
        emitGeometryWithFs(out, accumulator[i], pending.fs, pending.alpha);
      }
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
  if (_animator->HasElementOpacityAnimates(_currentEntry->groupSteps.data(),
                                           _currentEntry->groupSteps.size())) {
    return true;
  }
  for (const auto& copy : _currentEntry->copies) {
    if (copy.repeater != nullptr && _animator->HasRepeaterCopiesAnimates(copy.repeater)) {
      return true;
    }
  }
  return false;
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
  if (_animator->HasElementOpacityAnimates(entry.groupSteps.data(), entry.groupSteps.size())) {
    bool wroteOpacity = false;
    if (fs.fill != nullptr) {
      float fillColorAlpha = 1.0f;
      if (fs.fill->color != nullptr && fs.fill->color->nodeType() == NodeType::SolidColor) {
        fillColorAlpha = static_cast<const SolidColor*>(fs.fill->color)->color.alpha;
      }
      if (!_animator->WriteElementOpacityAnimates(
              out, entry.groupSteps.data(), entry.groupSteps.size(),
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
              out, entry.groupSteps.data(), entry.groupSteps.size(),
              entry.outerAlpha * fs.stroke->alpha * strokeColorAlpha, "stroke-opacity")) {
        report("group opacity animation failed.", "animation-rejected",
               _rejectUnsupported ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Dropped,
               entry.source);
        return false;
      }
      wroteOpacity = true;
    }
    if (!wroteOpacity) {
      if (!_animator->WriteElementOpacityAnimates(
              out, entry.groupSteps.data(), entry.groupSteps.size(), entry.outerAlpha, "opacity")) {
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
                                               _animatedAlignedStrokeHost ? nullptr
                                                                          : fs.stroke)) {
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
                                            const FillStrokeInfo& fs, float alpha) {
  if (entry.element == nullptr) {
    return;
  }
  FillStrokeInfo localFs = fs;
  if (localFs.textBox == nullptr) {
    localFs.textBox = entry.textBox;
  }
  _currentEntry = &entry;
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
        return;
      }
      textBoxWrapOpened = true;
    }
  }
  if (!textBoxWrapOpened) {
    if (!prepareGroupTransformAnimation(out, entry)) {
      _currentEntry = nullptr;
      return;
    }
    hostOpened = _currentGroupHosted;
    _suppressElementTransform = _currentGroupHosted;
  } else {
    _suppressElementTransform = false;
  }
  switch (entry.element->nodeType()) {
    case NodeType::Rectangle:
      writeRectangle(out, static_cast<const Rectangle*>(entry.element), localFs, entry.transform,
                     alpha);
      break;
    case NodeType::Ellipse:
      writeEllipse(out, static_cast<const Ellipse*>(entry.element), localFs, entry.transform,
                   alpha);
      break;
    case NodeType::Path:
      writePath(out, static_cast<const Path*>(entry.element), localFs, entry.transform, alpha);
      break;
    case NodeType::Text:
      writeText(out, static_cast<const Text*>(entry.element), localFs, entry.transform, alpha,
                entry.glyphStyles, entry.glyphTransforms);
      break;
    default:
      break;
  }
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
  applyPaintColor(out, "stroke", stroke->color, stroke->alpha, stroke->blendMode, shapeBounds,
                  alphaMultiplier, p3Style);
  ApplyStrokeShapeAttributes(out, stroke);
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
  _currentPaintMatrix = _baseTransform * m;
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
  _currentPaintMatrix = _baseTransform * m;
  applyPainters(out, fs, bounds, alpha);
  finishShapeElement(out, fs, alpha);
}

void SVGDocumentEmitter::writeAlignedStrokeBand(XMLBuilder& out, const tgfx::Path& geometry,
                                                const Stroke* stroke, const Matrix& m,
                                                const FillStrokeInfo& fs, float alpha) {
  if (stroke == nullptr) {
    return;
  }
  tgfx::Path band = {};
  if (!BuildAlignedStrokeBand(geometry, stroke, &band)) {
    return;
  }
  float scaleX = std::sqrt(m.a * m.a + m.b * m.b);
  float scaleY = std::sqrt(m.c * m.c + m.d * m.d);
  float scale = std::max({scaleX, scaleY, 1e-6f});
  std::string data = {};
  if (!TGFXPathToSVGString(band, &data, 200000, 0.01f / scale) || data.empty()) {
    return;
  }
  out.openElement("path");
  applyElementIdentity(out, _currentEntry == nullptr ? nullptr : _currentEntry->source, fs);
  std::string transform =
      _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  out.addAttribute("d", data);
  out.addAttribute("fill-rule", "evenodd");
  std::string p3Style = {};
  applyPaintColor(out, "fill", stroke->color, stroke->alpha, stroke->blendMode,
                  FromTGFX(band.getBounds()), alpha, &p3Style);
  applyP3Style(out, p3Style);
  out.closeElementSelfClosing();
}

void SVGDocumentEmitter::writeAnimatedAlignedStrokeHost(XMLBuilder& out, const Rect& localRect,
                                                        float roundness, const Matrix& m,
                                                        const FillStrokeInfo& fs, float alpha,
                                                        bool isEllipse) {
  const Element* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
  if (source == nullptr || fs.stroke == nullptr || _animator == nullptr) {
    return;
  }
  bool inside = fs.stroke->align == StrokeAlign::Inside;
  auto cx = localRect.x + localRect.width * 0.5f;
  auto cy = localRect.y + localRect.height * 0.5f;
  auto rx = localRect.width * 0.5f;
  auto ry = localRect.height * 0.5f;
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
  float pad = std::max(fs.stroke->width, 1.0f) * 2.0f;
  Rect window = Rect::MakeXYWH(localRect.x - pad, localRect.y - pad,
                               localRect.width + pad * 2.0f, localRect.height + pad * 2.0f);
  std::string defId = {};
  bool useMask = !inside;
  if (useMask) {
    defId = _host->generateId("mask");
    _defs->openElement("mask");
    _defs->addAttribute("id", defId);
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
    if (!inside) {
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
    if (!inside) {
      _defs->addAttribute("fill", "#000000");
    }
  }
  _defs->closeElementStart();
  _animator->WriteShapeGeometryAnimates(*_defs, source, nullptr);
  _defs->closeElement();
  _defs->closeElement();
  Stroke doubled = *fs.stroke;
  doubled.width *= 2.0f;
  FillStrokeInfo strokeOnly = {};
  strokeOnly.stroke = &doubled;
  auto savedClip = _currentClipPathId;
  auto savedMask = _currentMaskId;
  if (useMask) {
    _currentMaskId = defId;
  } else {
    _currentClipPathId = defId;
  }
  bool savedAlignedHost = _animatedAlignedStrokeHost;
  _animatedAlignedStrokeHost = true;
  if (isEllipse) {
    writeEllipseElement(out, cx, cy, rx, ry, localRect.x, localRect.y, localRect.width,
                        localRect.height, m, strokeOnly, alpha);
  } else {
    writeRectangleElement(out, localRect.x, localRect.y, localRect.width, localRect.height,
                          roundness, m, strokeOnly, alpha);
  }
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

  bool dashPathHost = HasStaticDashPathHost(fs.stroke, _animator, _currentShapeGeometryAnimated);
  bool adaptiveDash = !degenerate && fs.stroke != nullptr && fs.stroke->dashAdaptive &&
                      !fs.stroke->dashes.empty() && fs.stroke->align == StrokeAlign::Center;
  if (adaptiveDash) {
    tgfx::Path dashedPath = BuildRectangleOutlinePath(x, y, w, h, roundness, rect->reversed);
    if (!dashedPath.isEmpty() && BuildAdaptiveDashPath(&dashedPath, fs.stroke)) {
      const bool savedShapeAnimation = _currentShapeGeometryAnimated;
      _currentShapeGeometryAnimated = false;
      if (fs.fill != nullptr) {
        FillStrokeInfo fillOnly = {};
        fillOnly.fill = fs.fill;
        writeRectangleElement(out, x, y, w, h, roundness, m, fillOnly, alpha, false,
                              rect->reversed);
      }
      writeDashedStrokePath(out, dashedPath, m, fs.stroke, alpha);
      _currentShapeGeometryAnimated = savedShapeAnimation;
      return;
    }
  }
  if (!degenerate && fs.stroke != nullptr && fs.stroke->width > 0.0f &&
      fs.stroke->align != StrokeAlign::Center) {
    if (_currentShapeGeometryAnimated) {
      writeAnimatedAlignedStrokeHost(out, Rect::MakeXYWH(x, y, w, h), roundness, m, fs, alpha,
                                     false);
      return;
    }
    if (fs.fill != nullptr) {
      FillStrokeInfo fillOnly = {};
      fillOnly.fill = fs.fill;
      writeRectangleElement(out, x, y, w, h, roundness, m, fillOnly, alpha, false, rect->reversed);
    }
    tgfx::Path geometry = BuildRectangleOutlinePath(x, y, w, h, roundness, rect->reversed);
    if (!geometry.isEmpty()) {
      writeAlignedStrokeBand(out, geometry, fs.stroke, m, fs, alpha);
    }
    return;
  }

  if (!degenerate) {
    ApplyStrokeBoxInset(fs.stroke, x, y, w, h, &roundness);
  }
  writeRectangleElement(out, x, y, w, h, roundness, m, fs, alpha, dashPathHost, rect->reversed);
}

void SVGDocumentEmitter::writeDashedStrokePath(XMLBuilder& out, const tgfx::Path& path,
                                               const Matrix& m, const Stroke* stroke, float alpha) {
  float scaleX = std::sqrt(m.a * m.a + m.b * m.b);
  float scaleY = std::sqrt(m.c * m.c + m.d * m.d);
  float scale = std::max({scaleX, scaleY, 1e-6f});
  std::string pathData = {};
  if (!TGFXPathToSVGString(path, &pathData, 200000, 0.25f / scale) || pathData.empty()) {
    return;
  }
  Stroke dashed = *stroke;
  dashed.dashes.clear();
  dashed.dashOffset = 0.0f;
  FillStrokeInfo fs = {};
  fs.stroke = &dashed;
  FillStrokeInfo animFs = {};
  const Element* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
  animFs.stroke = stroke;
  const bool savedShapeAnimation = _currentShapeGeometryAnimated;
  _currentShapeGeometryAnimated = false;
  out.openElement("path");
  applyElementIdentity(out, source, animFs);
  out.addAttribute("d", pathData);
  auto transform =
      _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  _currentPaintMatrix = _baseTransform * m;
  applyPainters(out, fs, FromTGFX(path.getBounds()), alpha);
  if (!hasPendingElementAnimates(animFs, source, false)) {
    out.closeElementSelfClosing();
  } else {
    out.closeElementStart();
    writePendingElementAnimates(out, animFs, alpha, source, false);
    out.closeElement();
  }
  _currentShapeGeometryAnimated = savedShapeAnimation;
}

std::string SVGDocumentEmitter::writeStrokeAlignmentDefs(const std::string& geometryData,
                                                         const Rect& bounds, const Stroke* stroke,
                                                         bool inside) {
  if (stroke == nullptr) {
    return {};
  }
  if (inside) {
    auto id = _host->generateId("clip");
    _defs->openElement("clipPath");
    _defs->addAttribute("id", id);
    _defs->closeElementStart();
    _defs->openElement("path");
    _defs->addAttribute("d", geometryData);
    _defs->closeElementSelfClosing();
    _defs->closeElement();
    return id;
  }
  float pad = std::max(stroke->width, 1.0f) * 2.0f;
  auto id = _host->generateId("mask");
  _defs->openElement("mask");
  _defs->addAttribute("id", id);
  _defs->addAttribute("maskUnits", "userSpaceOnUse");
  _defs->addRequiredAttribute("x", bounds.x - pad);
  _defs->addRequiredAttribute("y", bounds.y - pad);
  _defs->addRequiredAttribute("width", bounds.width + pad * 2.0f);
  _defs->addRequiredAttribute("height", bounds.height + pad * 2.0f);
  _defs->closeElementStart();
  _defs->openElement("rect");
  _defs->addRequiredAttribute("x", bounds.x - pad);
  _defs->addRequiredAttribute("y", bounds.y - pad);
  _defs->addRequiredAttribute("width", bounds.width + pad * 2.0f);
  _defs->addRequiredAttribute("height", bounds.height + pad * 2.0f);
  _defs->addAttribute("fill", "#FFFFFF");
  _defs->closeElementSelfClosing();
  _defs->openElement("path");
  _defs->addAttribute("d", geometryData);
  _defs->addAttribute("fill", "#000000");
  _defs->closeElementSelfClosing();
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
    oval.addOval(ToTGFX(bounds), reversed);
    std::string data = {};
    if (SerializeOutlinePath(oval, &data)) {
      writePathShapeElement(out, data, bounds, m, fs, alpha);
      return;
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
  _currentPaintMatrix = _baseTransform * m;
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
  float w = renderSize.width;
  float h = renderSize.height;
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
    w = right - left;
    h = bottom - top;
  }
  float rx = w / 2.0f;
  float ry = h / 2.0f;
  float x = renderPos.x - rx;
  float y = renderPos.y - ry;

  bool dashPathHost = HasStaticDashPathHost(fs.stroke, _animator, _currentShapeGeometryAnimated);
  bool adaptiveDash = !degenerate && fs.stroke != nullptr && fs.stroke->dashAdaptive &&
                      !fs.stroke->dashes.empty() && fs.stroke->align == StrokeAlign::Center;
  if (adaptiveDash) {
    tgfx::Path dashedPath = {};
    dashedPath.addOval(ToTGFX(Rect::MakeXYWH(x, y, w, h)), ellipse->reversed);
    if (BuildAdaptiveDashPath(&dashedPath, fs.stroke)) {
      const bool savedShapeAnimation = _currentShapeGeometryAnimated;
      _currentShapeGeometryAnimated = false;
      if (fs.fill != nullptr) {
        FillStrokeInfo fillOnly = {};
        fillOnly.fill = fs.fill;
        writeEllipseElement(out, x + rx, y + ry, rx, ry, x, y, w, h, m, fillOnly, alpha);
      }
      writeDashedStrokePath(out, dashedPath, m, fs.stroke, alpha);
      _currentShapeGeometryAnimated = savedShapeAnimation;
      return;
    }
  }
  if (!degenerate && fs.stroke != nullptr && fs.stroke->width > 0.0f &&
      fs.stroke->align != StrokeAlign::Center) {
    if (_currentShapeGeometryAnimated) {
      writeAnimatedAlignedStrokeHost(out, Rect::MakeXYWH(x, y, w, h), 0.0f, m, fs, alpha, true);
      return;
    }
    if (fs.fill != nullptr) {
      FillStrokeInfo fillOnly = {};
      fillOnly.fill = fs.fill;
      writeEllipseElement(out, x + rx, y + ry, rx, ry, x, y, w, h, m, fillOnly, alpha);
    }
    tgfx::Path oval = {};
    oval.addOval(ToTGFX(Rect::MakeXYWH(x, y, w, h)), ellipse->reversed);
    writeAlignedStrokeBand(out, oval, fs.stroke, m, fs, alpha);
    return;
  }
  writeEllipseElement(out, x + rx, y + ry, rx, ry, x, y, w, h, m, fs, alpha, dashPathHost,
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
    bool hasAnimation = spanSeconds > 1e-6 && branch.endFrame > branch.startFrame + 0.5 &&
                        branches.size() > 1;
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

  FillStrokeInfo localFs = fs;
  std::optional<Stroke> adjustedStroke = std::nullopt;
  bool adaptiveDash = fs.stroke != nullptr && fs.stroke->dashAdaptive && !fs.stroke->dashes.empty();
  bool alignedStroke = fs.stroke != nullptr && fs.stroke->width > 0.0f &&
                       fs.stroke->align != StrokeAlign::Center;
  _currentShapeGeometryAnimated = false;
  SVGSampledDataTrack dataTrack = {};
  bool directPath = false;
  bool directPolystar = false;
  bool dataAnimated =
      _currentEntry != nullptr &&
      hasPathDataAnimation(*_currentEntry, &dataTrack, &directPath, &directPolystar);
  if (dataAnimated && adaptiveDash && pathData != originalPathData) {
    dataAnimated = false;
  }
  bool bakedBand = alignedStroke && !dataAnimated;
  if (bakedBand) {
    if (fs.fill != nullptr) {
      FillStrokeInfo fillOnly = {};
      fillOnly.fill = fs.fill;
      std::string transform =
          _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
      out.openElement("path");
      applyElementIdentity(out, _currentEntry == nullptr ? nullptr : _currentEntry->source, fs);
      if (!transform.empty()) {
        out.addAttribute("transform", transform);
      }
      out.addAttribute("d", originalPathData);
      Rect bounds = needsBaking ? baked.getBounds() : path->data->getBounds();
      _currentPaintMatrix = _baseTransform * m;
      applyPainters(out, fillOnly, bounds, alpha);
      if (!hasPendingElementAnimates(fillOnly, _currentEntry == nullptr ? nullptr : _currentEntry->source, false)) {
        out.closeElementSelfClosing();
      } else {
        out.closeElementStart();
        writePendingElementAnimates(out, fillOnly, alpha,
                                    _currentEntry == nullptr ? nullptr : _currentEntry->source, false);
        out.closeElement();
      }
    }
    tgfx::Path geometry = ToTGFX(emitted);
    writeAlignedStrokeBand(out, geometry, fs.stroke, m, fs, alpha);
    return;
  }
  bool clipInside = fs.stroke != nullptr && fs.stroke->align == StrokeAlign::Inside;
  bool maskOutside = fs.stroke != nullptr && fs.stroke->align == StrokeAlign::Outside;
  std::string clipId = {};
  std::string maskId = {};
  if (clipInside || maskOutside || adaptiveDash) {
    adjustedStroke.emplace(*fs.stroke);
    localFs.stroke = &*adjustedStroke;
  }
  if (clipInside) {
    adjustedStroke->width *= 2.0f;
    clipId = writeStrokeAlignmentDefs(originalPathData, {}, fs.stroke, true);
  }
  if (maskOutside) {
    adjustedStroke->width *= 2.0f;
    maskId = writeStrokeAlignmentDefs(originalPathData, emitted.getBounds(), fs.stroke, false);
  }
  if (adaptiveDash) {
    auto pattern = BuildStrokeDashPattern(fs.stroke);
    auto tgfxPath = ToTGFX(emitted);
    std::string dashedData = {};
    if (!pattern.empty()) {
      auto effect = tgfx::PathEffect::MakeDash(pattern.data(), static_cast<int>(pattern.size()),
                                               fs.stroke->dashOffset, true);
      if (effect != nullptr && effect->filterPath(&tgfxPath) &&
          TGFXPathToSVGString(tgfxPath, &dashedData, 200000, 0.25f / std::max(scale, 1e-6f))) {
        pathData = std::move(dashedData);
        adjustedStroke->dashes.clear();
        adjustedStroke->dashOffset = 0.0f;
      }
    }
  }
  const Element* source = _currentEntry == nullptr ? nullptr : _currentEntry->source;
  bool childrenNeeded = hasPendingElementAnimates(fs, source, false) || dataAnimated;
  out.openElement("path");
  applyElementIdentity(out, source, fs);
  std::string transform =
      _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
  if (!transform.empty()) {
    out.addAttribute("transform", transform);
  }
  if (!clipId.empty()) {
    out.addAttribute("clip-path", "url(#" + clipId + ")");
  }
  if (!maskId.empty()) {
    out.addAttribute("mask", "url(#" + maskId + ")");
  }
  out.addAttribute("d", pathData);
  Rect bounds = needsBaking ? baked.getBounds() : path->data->getBounds();
  _currentPaintMatrix = _baseTransform * m;
  applyPainters(out, localFs, bounds, alpha);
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
  if (text->text.find('\n') != std::string::npos ||
      text->text.find('\t') != std::string::npos || HasRTLParagraphBase(text->text)) {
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

struct NativeTextRunSpec {
  std::string text = {};
  std::string xList = {};
  std::string yList = {};
  std::string family = {};
  float fontSize = 0.0f;
  SVGTextFontStyle fontStyle = {};
  bool overrideFamily = false;
};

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

}  // namespace

void SVGDocumentEmitter::writeNativeText(XMLBuilder& out, const Text* text,
                                         const FillStrokeInfo& fs, const Matrix& m, float alpha,
                                         bool* handled) {
  *handled = false;
  if (!canEmitNativeText(text)) {
    return;
  }
  if (fs.textBox != nullptr &&
      (fs.textBox->writingMode == WritingMode::Vertical ||
       fs.textBox->textAlign == TextAlign::Justify)) {
    return;
  }
  auto renderPos = text->renderPosition();
  std::vector<NativeTextRunSpec> runs = {};
  if (text->glyphRuns.empty()) {
    const auto* layoutRuns = LayerBuilder::GetLayoutGlyphRuns(text);
    if (layoutRuns == nullptr || layoutRuns->empty()) {
      return;
    }
    const auto& layoutRun = layoutRuns->front();
    NativeTextRunSpec spec = {};
    spec.text = text->text;
    size_t count = std::min(layoutRun.glyphs.size(), layoutRun.positions.size());
    for (size_t i = 0; i < count; ++i) {
      auto p = layoutRun.positions[i];
      if (i > 0) {
        spec.xList += ' ';
        spec.yList += ' ';
      }
      spec.xList += FloatToString(renderPos.x + p.x);
      spec.yList += FloatToString(renderPos.y + p.y);
    }
    if (spec.xList.empty()) {
      return;
    }
    auto fontSize = layoutRun.font.getSize();
    if (!std::isfinite(fontSize) || fontSize <= 0.0f) {
      fontSize = text->renderFontSize();
    }
    if (!std::isfinite(fontSize) || fontSize <= 0.0f) {
      return;
    }
    spec.fontSize = fontSize;
    spec.family = text->fontFamily;
    spec.fontStyle = ResolveSVGTextFontStyle(text->fontStyle, text->fauxBold, text->fauxItalic);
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
      NativeTextRunSpec spec = {};
      spec.text = singleRun ? text->text : slices[runIndex];
      spec.fontSize = run->fontSize > 0.0f ? run->fontSize : text->renderFontSize();
      if (!std::isfinite(spec.fontSize) || spec.fontSize <= 0.0f) {
        return;
      }
      spec.fontStyle =
          ResolveSVGTextFontStyle(text->fontStyle, text->fauxBold, text->fauxItalic);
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
  if (runs.empty()) {
    return;
  }
  const float hostFontSize = runs.front().fontSize;
  const auto hostFontStyle = runs.front().fontStyle;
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
        out.openElement("tspan");
        out.addRequiredAttribute("x", run.xList);
        out.addRequiredAttribute("y", run.yList);
        if (std::fabs(run.fontSize - hostFontSize) > 1e-4f * std::max(1.0f, hostFontSize)) {
          out.addRequiredAttribute("font-size", run.fontSize);
        }
        if (run.fontStyle.weight != hostFontStyle.weight) {
          out.addRequiredAttribute(
              "font-weight", run.fontStyle.weight.empty() ? "normal" : run.fontStyle.weight);
        }
        if (run.fontStyle.style != hostFontStyle.style) {
          out.addRequiredAttribute(
              "font-style", run.fontStyle.style.empty() ? "normal" : run.fontStyle.style);
        }
        out.closeElementWithText(run.text);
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
      out.openElement("tspan");
      out.addRequiredAttribute("x", run.xList);
      out.addRequiredAttribute("y", run.yList);
      if (std::fabs(run.fontSize - hostFontSize) > 1e-4f * std::max(1.0f, hostFontSize)) {
        out.addRequiredAttribute("font-size", run.fontSize);
      }
      out.closeElementWithText(run.text);
    }
  }
  out.closeElement();
  out.endInline(true);
  *handled = true;
}

bool SVGDocumentEmitter::writeAuthoredNativeText(XMLBuilder& out, const Text* text,
                                                 const FillStrokeInfo& fs, const Matrix& m,
                                                 float alpha) {
  if (text == nullptr || text->text.empty() || ContainsPrivateUse(text->text)) {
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
                                        const Matrix& m, float alpha, bool* handled) {
  *handled = false;
  if (text == nullptr || text->text.empty() || text->glyphRuns.empty() || _host == nullptr) {
    return;
  }
  auto renderPos = text->renderPosition();
  if (fs.textBox != nullptr) {
    renderPos.x += fs.textBox->padding.left;
    renderPos.y += fs.textBox->padding.top;
  }
  std::vector<NativeTextRunSpec> runs = {};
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
    NativeTextRunSpec spec = {};
    spec.fontSize = fontSize;
    spec.family = result->familyName;
    spec.overrideFamily = true;
    spec.fontStyle =
        ResolveSVGTextFontStyle(text->fontStyle, text->fauxBold, text->fauxItalic);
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
      float x = renderPos.x + placement.position.x + glyph->offset.x * scale;
      float y = renderPos.y + placement.position.y + glyph->offset.y * scale;
      const size_t absoluteGlyph = glyphOrdinal + index;
      if (_currentEntry != nullptr && absoluteGlyph < _currentEntry->glyphTransforms.size() &&
          _currentEntry->glyphTransforms[absoluteGlyph].valid) {
        const auto& override = _currentEntry->glyphTransforms[absoluteGlyph].transform;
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
  const auto hostFontStyle = runs.front().fontStyle;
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
        out.openElement("tspan");
        out.addAttribute("font-family", run.family);
        out.addRequiredAttribute("x", run.xList);
        out.addRequiredAttribute("y", run.yList);
        if (std::fabs(run.fontSize - hostFontSize) > 1e-4f * std::max(1.0f, hostFontSize)) {
          out.addRequiredAttribute("font-size", run.fontSize);
        }
        if (run.fontStyle.weight != hostFontStyle.weight) {
          out.addRequiredAttribute(
              "font-weight", run.fontStyle.weight.empty() ? "normal" : run.fontStyle.weight);
        }
        if (run.fontStyle.style != hostFontStyle.style) {
          out.addRequiredAttribute(
              "font-style", run.fontStyle.style.empty() ? "normal" : run.fontStyle.style);
        }
        if (run.text.find_first_of(" \t\n\r") != std::string::npos) {
          out.addAttribute("xml:space", "preserve");
        }
        out.closeElementWithText(run.text);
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
      out.openElement("tspan");
      out.addAttribute("font-family", run.family);
      out.addRequiredAttribute("x", run.xList);
      out.addRequiredAttribute("y", run.yList);
      if (std::fabs(run.fontSize - hostFontSize) > 1e-4f * std::max(1.0f, hostFontSize)) {
        out.addRequiredAttribute("font-size", run.fontSize);
      }
      out.closeElementWithText(run.text);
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

void SVGDocumentEmitter::writeText(XMLBuilder& out, const Text* text, const FillStrokeInfo& fs,
                                   const Matrix& m, float alpha,
                                   const std::vector<GlyphPaintStyle>& styles,
                                   const std::vector<GlyphTransformOverride>& transforms) {
  if (text == nullptr) {
    return;
  }
  if (text->text.empty() && text->glyphRuns.empty()) {
    if (_animator == nullptr || _textMode != SVGTextExportMode::Fidelity) {
      return;
    }
    const auto* binding = _animator->FindBinding(text, "text");
    if (binding == nullptr || binding->channel == nullptr || binding->animation == nullptr ||
        !binding->playing) {
      return;
    }
    auto value = binding->channel->evaluateAt(binding->animation->duration);
    const auto* sampledText = std::get_if<std::string>(&value);
    if (sampledText == nullptr || sampledText->empty()) {
      return;
    }
    auto tempDocument = PAGXDocument::Make(300, 100);
    if (_document != nullptr) {
      tempDocument->fontConfig() = _document->fontConfig();
    }
    auto* tempText = tempDocument->makeNode<Text>();
    tempText->text = *sampledText;
    tempText->position = text->position;
    tempText->fontFamily = text->fontFamily;
    tempText->fontStyle = text->fontStyle;
    tempText->fontSize = text->fontSize;
    tempText->letterSpacing = text->letterSpacing;
    tempText->fauxBold = text->fauxBold;
    tempText->fauxItalic = text->fauxItalic;
    tempText->textAnchor = text->textAnchor;
    tempText->baseline = text->baseline;
    auto* tempLayer = tempDocument->makeNode<Layer>();
    tempLayer->contents = {tempText};
    tempDocument->layers = {tempLayer};
    tempDocument->applyLayout();
    const auto* runs = LayerBuilder::GetLayoutGlyphRuns(tempText);
    if (runs == nullptr || runs->empty()) {
      return;
    }
    RuntimeGlyphItems runtimeItems = {};
    auto renderPos = text->renderPosition();
    if (!BuildLayoutGlyphDrawItems(*runs, renderPos.x, renderPos.y, {}, &runtimeItems)) {
      return;
    }
    for (const auto& item : runtimeItems.items) {
      if (item.pathData == nullptr) {
        continue;
      }
      out.openElement("path");
      applyElementIdentity(out, _currentEntry == nullptr ? nullptr : _currentEntry->source, fs,
                           item.glyphIndex, false);
      Matrix total = _baseTransform * m * item.transform;
      out.addAttribute("transform", MatrixToSVGTransform(total));
      out.addAttribute("d", PathDataToSVGString(*item.pathData));
      _currentPaintMatrix = _baseTransform * m;
      applyPainters(out, fs, {}, alpha);
      out.closeElementSelfClosing();
    }
    return;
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
  bool hasGlyphStyleOverride = false;
  for (const auto& style : styles) {
    if (HasDirectGlyphStyle(style)) {
      hasGlyphStyleOverride = true;
      break;
    }
  }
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
  const bool nativeRequested = _textMode == SVGTextExportMode::Native && !hasGlyphStyleOverride;
  if (runtimeShaped) {
    if (nativeRequested) {
      if (text->text.find('\n') != std::string::npos) {
        handled = writeAuthoredNativeText(out, text, fs, innerMatrix, alpha);
      } else {
        writeNativeText(out, text, fs, innerMatrix, alpha, &handled);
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
    writeNativeText(out, text, fs, innerMatrix, alpha, &handled);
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
      !_outlineTextAsLayer && !hasGlyphStyleOverride) {
    writeWoff2Text(out, text, fs, innerMatrix, alpha, &handled);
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
      _currentEntry->element == nullptr ||
      _currentEntry->element->nodeType() != NodeType::Text) {
    return false;
  }
  std::vector<const TextModifier*> modifiers = {};
  CollectTextModifierNodes(*_layerContents, &modifiers);
  std::vector<const SVGAnimationBinding*> bindings = {};
  static const char* modifierChannels[] = {"alpha",    "anchor.x", "anchor.y", "position.x",
                                           "position.y", "rotation", "scale.x",  "scale.y",
                                           "skew",     "skewAxis"};
  static const char* selectorChannels[] = {"start", "end", "offset",
                                           "easeIn", "easeOut", "weight"};
  for (const auto* modifier : modifiers) {
    CollectTextAnimationBindings(_animator, modifier, modifierChannels,
                                 sizeof(modifierChannels) / sizeof(modifierChannels[0]),
                                 &bindings);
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

bool SVGDocumentEmitter::writeTextGlyphAnimates(XMLBuilder& out, const Text* text, size_t glyphIndex,
                                                const Matrix& baseTransform, const FillStrokeInfo& fs,
                                                float alpha) {
  (void)alpha;
  if (_animator == nullptr || _layerContents == nullptr || text == nullptr) {
    return false;
  }
  std::vector<const TextModifier*> modifiers = {};
  CollectTextModifierNodes(*_layerContents, &modifiers);
  std::vector<const SVGAnimationBinding*> bindings = {};
  static const char* modifierChannels[] = {"alpha",    "anchor.x", "anchor.y", "position.x",
                                           "position.y", "rotation", "scale.x",  "scale.y",
                                           "skew",     "skewAxis"};
  static const char* selectorChannels[] = {"start", "end", "offset",
                                           "easeIn", "easeOut", "weight"};
  for (const auto* modifier : modifiers) {
    CollectTextAnimationBindings(_animator, modifier, modifierChannels,
                                 sizeof(modifierChannels) / sizeof(modifierChannels[0]),
                                 &bindings);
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
    int64_t periodUs = static_cast<int64_t>(std::llround(period * 1000000.0));
    if (periodUs <= 0) {
      continue;
    }
    maxPeriodUs = std::max(maxPeriodUs, periodUs);
    if (commonUs == 0) {
      commonUs = periodUs;
    } else {
      int64_t g = GcdInt64(commonUs, periodUs);
      double lcm = static_cast<double>(commonUs / g) * static_cast<double>(periodUs);
      if (lcm > 120000000.0) {
        commonUs = maxPeriodUs;
      } else {
        commonUs = static_cast<int64_t>(lcm);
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
  sampler.glyphCount = std::max<size_t>(TextGlyphCount(*text), glyphIndex + 1);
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
      transformChanged =
          transformChanged ||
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
  if (transformChanged) {
    std::string matrixValues = {};
    for (size_t i = 0; i < trackValues.size(); ++i) {
      if (i > 0) {
        matrixValues += ';';
      }
      matrixValues += FormatTextTrackMatrix(trackValues[i].matrix);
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
    wrote = true;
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
    wrote = true;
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
  if (items.empty()) {
    return false;
  }

  bool strokeAligned = fs.stroke != nullptr && fs.stroke->align != StrokeAlign::Center &&
                       fs.stroke->width > 0.0f;
  if (strokeAligned) {
    out.openElement("g");
    std::string groupTransform =
        _suppressElementTransform ? std::string() : MatrixToSVGTransform(_baseTransform * m);
    if (!groupTransform.empty()) {
      out.addAttribute("transform", groupTransform);
    }
    if (fs.fill != nullptr) {
      std::string p3 = {};
      applyFillAttributes(out, fs.fill, {}, &p3, alpha);
      applyP3Style(out, p3);
    } else {
      out.addAttribute("fill", "none");
    }
    out.closeElementStart();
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
        out.addAttribute("fill-rule", fs.fill->fillRule == FillRule::EvenOdd ? "evenodd"
                                                                             : "nonzero");
        out.closeElementSelfClosing();
      }
      tgfx::Path glyphPath = ToTGFX(*item.pathData);
      glyphPath.transform(ToTGFX(item.transform));
      tgfx::Path band = {};
      if (!BuildAlignedStrokeBand(glyphPath, fs.stroke, &band)) {
        continue;
      }
      std::string bandData = {};
      if (!TGFXPathToSVGString(band, &bandData, 200000, 0.01f) || bandData.empty()) {
        continue;
      }
      out.openElement("path");
      applyElementIdentity(out, _currentEntry == nullptr ? nullptr : _currentEntry->source, fs,
                           item.glyphIndex, true);
      out.addAttribute("d", bandData);
      out.addAttribute("fill-rule", "evenodd");
      std::string p3 = {};
      applyPaintColor(out, "fill", fs.stroke->color, fs.stroke->alpha, fs.stroke->blendMode,
                      FromTGFX(band.getBounds()), alpha, &p3);
      applyP3Style(out, p3);
      out.closeElementSelfClosing();
    }
    const Element* textSource = _currentEntry == nullptr ? nullptr : _currentEntry->source;
    if (textNeedsChildAnimates(text, fs)) {
      writePendingElementAnimates(out, fs, alpha, textSource, false);
      if (_animator != nullptr && _animator->HasTextPositionAnimates(text)) {
        _animator->WriteTextPositionAnimates(out, text);
      }
    }
    out.closeElement();
    return true;
  }
  FillStrokeInfo glyphFs = fs;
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
  if (textNeedsChildAnimates(text, fs)) {
    writePendingElementAnimates(out, fs, alpha, source, false);
    if (_animator != nullptr && _animator->HasTextPositionAnimates(text)) {
      _animator->WriteTextPositionAnimates(out, text);
    }
  }
  out.closeElement();
  return true;
}

void SVGDocumentEmitter::writeGlyphOutlinePath(XMLBuilder& out, const GlyphDrawItem& item,
                                               const FillStrokeInfo& fs, float alpha, bool overlay,
                                               const GlyphPaintStyle* style,
                                               bool fitGradientToRun) {
  if (item.pathData == nullptr) {
    return;
  }
  const Element* ownerElement = _currentEntry == nullptr ? nullptr : _currentEntry->element;
  const Text* ownerText = ownerElement != nullptr && ownerElement->nodeType() == NodeType::Text
                              ? static_cast<const Text*>(ownerElement)
                              : nullptr;
  const bool animatedOwner = !overlay && ownerText != nullptr && hasTextGlyphAnimates(fs);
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
        opacity = std::clamp(style->strokeColor.alpha * stroke->alpha * alpha * style->alpha, 0.0f,
                             1.0f);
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
        if (!stroke->dashes.empty()) {
          auto dashes = BuildStrokeDashPattern(stroke);
          if (!dashes.empty()) {
            out.addAttribute("stroke-dasharray", JoinFloats(dashes.data(), dashes.size(), ','));
          }
        }
        if (stroke->dashOffset != 0.0f) {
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
      gradient != nullptr &&
      (gradient->nodeType() == NodeType::ConicGradient ||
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
    bool encodedBudgetFailure =
        failureReason.find("encoded byte budget") != std::string::npos ||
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
    bool animatedDegenerate =
        collapsedColor != nullptr && _animator != nullptr &&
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
