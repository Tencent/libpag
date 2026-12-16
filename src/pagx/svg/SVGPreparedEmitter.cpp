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
//  License is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. See the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include "SVGPreparedEmitter.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/Gradient.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/runtime/MatrixDecompose.h"
#include "pagx/svg/SVGAnimationWriter.h"
#include "pagx/svg/SVGExportSession.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/svg/SVGPreparedTrackCompiler.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/CSSFontStyle.h"
#include "pagx/utils/RasterUtils.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/StrokeGeometryUtils.h"
#include "pagx/utils/TextUtils.h"
#include "pagx/xml/XMLBuilder.h"
#include "tgfx/core/Canvas.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/RRect.h"
#include "tgfx/core/Surface.h"
#include "tgfx/core/TextBlobBuilder.h"
#include "tgfx/core/UTF.h"

namespace pagx {

static std::vector<float> BuildDashPattern(const Stroke* stroke);
static void WriteDashAttributes(XMLBuilder& out, const Stroke* stroke, double dashPhaseLead = 0.0);
static std::string BuildPrimitiveDashPath(NodeType type, const tgfx::Rect& rect, bool rounded,
                                          const tgfx::Point& corner, bool reversed);
static std::string DisplayP3ColorString(const tgfx::Color& color);

static bool DecodeSVGIdCodePoint(const std::string& value, size_t* index, uint32_t* codePoint) {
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

static bool IsXMLNameStartCodePoint(uint32_t codePoint) {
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

static bool IsXMLNameCodePoint(uint32_t codePoint) {
  if (IsXMLNameStartCodePoint(codePoint)) {
    return true;
  }
  if (codePoint == '-' || codePoint == '.' || (codePoint >= '0' && codePoint <= '9') ||
      codePoint == 0xB7) {
    return true;
  }
  return (codePoint >= 0x300 && codePoint <= 0x36F) || (codePoint >= 0x203F && codePoint <= 0x2040);
}

bool IsValidSVGId(const std::string& value) {
  if (value.empty()) {
    return false;
  }
  size_t index = 0;
  uint32_t codePoint = 0;
  if (!DecodeSVGIdCodePoint(value, &index, &codePoint) || !IsXMLNameStartCodePoint(codePoint)) {
    return false;
  }
  while (index < value.size()) {
    if (!DecodeSVGIdCodePoint(value, &index, &codePoint) || !IsXMLNameCodePoint(codePoint)) {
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

// The runtime converts authored DisplayP3 colors to sRGB before preparing draws, so the prepared
// snapshot cannot recover the authored space; consult the authored painter when writing a static
// color value.
static const ColorSource* AuthoredColorSource(const Node* painter) {
  if (painter == nullptr) {
    return nullptr;
  }
  if (painter->nodeType() == NodeType::Fill) {
    return static_cast<const Fill*>(painter)->color;
  }
  if (painter->nodeType() == NodeType::Stroke) {
    return static_cast<const Stroke*>(painter)->color;
  }
  return nullptr;
}

static bool IsGradientSource(const ColorSource* source) {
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

static pagx::Matrix ToPAGXMatrix(const tgfx::Matrix& matrix) {
  return {matrix.getScaleX(), matrix.getSkewY(),      matrix.getSkewX(),
          matrix.getScaleY(), matrix.getTranslateX(), matrix.getTranslateY()};
}

static tgfx::Matrix ToTGFXMatrix(const pagx::Matrix& matrix) {
  return tgfx::Matrix::MakeAll(matrix.a, matrix.c, matrix.tx, matrix.b, matrix.d, matrix.ty, 0, 0,
                               1);
}

void SVGPreparedEmitter::setBaseTransform(const Matrix& matrix) {
  baseTransform = ToTGFXMatrix(matrix);
}

static tgfx::Color AuthoredP3Color(const Color& color) {
  return {color.red, color.green, color.blue, color.alpha};
}

static bool AuthoredGradientDegenerate(const Gradient* gradient) {
  if (gradient == nullptr) {
    return false;
  }
  if (gradient->nodeType() == NodeType::LinearGradient) {
    const auto* linear = static_cast<const LinearGradient*>(gradient);
    auto dx = linear->endPoint.x - linear->startPoint.x;
    auto dy = linear->endPoint.y - linear->startPoint.y;
    return dx * dx + dy * dy < 1e-8f;
  }
  if (gradient->nodeType() == NodeType::RadialGradient) {
    const auto* radial = static_cast<const RadialGradient*>(gradient);
    return radial->radius >= 0 && radial->radius < 1e-4f;
  }
  return false;
}

static void BuildAuthoredGradientSnapshot(const Gradient* gradient,
                                          tgfx::VectorColorSnapshot* snapshot,
                                          bool collapseToSingleStop) {
  snapshot->colors.clear();
  snapshot->positions.clear();
  snapshot->colorSpaces.clear();
  for (const auto* stop : gradient->colorStops) {
    if (stop == nullptr) {
      continue;
    }
    snapshot->colors.push_back(
        {stop->color.red, stop->color.green, stop->color.blue, stop->color.alpha});
    snapshot->positions.push_back(stop->offset);
    snapshot->colorSpaces.push_back(stop->color.colorSpace == ColorSpace::DisplayP3
                                        ? tgfx::VectorColorSpace::DisplayP3
                                        : tgfx::VectorColorSpace::SRGB);
  }
  if (collapseToSingleStop && !snapshot->colors.empty()) {
    bool radial = gradient->nodeType() == NodeType::RadialGradient;
    snapshot->colors = {radial ? snapshot->colors.back() : snapshot->colors.front()};
    snapshot->positions = {radial ? 1.0f : 0.0f};
    snapshot->colorSpaces = {snapshot->colorSpaces.back()};
  }
  if (gradient->nodeType() == NodeType::LinearGradient) {
    const auto* linear = static_cast<const LinearGradient*>(gradient);
    snapshot->start = {linear->startPoint.x, linear->startPoint.y};
    snapshot->end = {linear->endPoint.x, linear->endPoint.y};
  } else if (gradient->nodeType() == NodeType::RadialGradient) {
    const auto* radial = static_cast<const RadialGradient*>(gradient);
    snapshot->center = {radial->center.x, radial->center.y};
    snapshot->radius = radial->radius;
  }
}

static std::string TrimFontFamily(const std::string& value) {
  auto start = value.find_first_not_of(" \t\r\n");
  if (start == std::string::npos) {
    return {};
  }
  auto end = value.find_last_not_of(" \t\r\n");
  return value.substr(start, end - start + 1);
}

static std::string FoldFontFamilyKey(const std::string& value) {
  std::string key = TrimFontFamily(value);
  for (auto& character : key) {
    character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
  }
  return key;
}

// A plain family name stays unquoted so the attribute reads like the authored value; anything with
// CSS-significant characters is quoted and escaped so it cannot break out of the attribute.
static std::string QuoteFontFamily(const std::string& rawFamily) {
  auto family = TrimFontFamily(rawFamily);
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

// Builds a CSS font-family value with the embedded face first and the authored family as the
// fallback; empty and duplicate names are omitted.
static std::string FormatFontFamilyList(const std::string& primaryFamily,
                                        const std::string& fallbackFamily) {
  std::string value = QuoteFontFamily(primaryFamily);
  const std::string primaryKey = FoldFontFamilyKey(primaryFamily);
  const std::string fallbackKey = FoldFontFamilyKey(fallbackFamily);
  if (!fallbackKey.empty() && fallbackKey != primaryKey) {
    if (!value.empty()) {
      value += ", ";
    }
    value += QuoteFontFamily(fallbackFamily);
  }
  return value;
}

static void WriteFontFamily(XMLBuilder& out, const std::string& primaryFamily,
                            const std::string& fallbackFamily = {}) {
  out.addAttribute("font-family", FormatFontFamilyList(primaryFamily, fallbackFamily));
}

// Standard CSS font-weight / font-style values for a PAGX fontStyle label combined with synthetic
// emphasis flags. A real face weight wins over faux bold; weight 400 only needs faux bold.
struct TextFontStyle {
  std::string weight = {};
  std::string style = {};
};

static TextFontStyle ResolveTextFontStyle(const std::string& fontStyle, bool fauxBold,
                                          bool fauxItalic) {
  TextFontStyle result = {};
  const auto face = ParseCSSFontFaceStyle(fontStyle);
  result.weight = FormatCSSFontWeight(face.weight);
  if (result.weight.empty() && fauxBold) {
    result.weight = "bold";
  }
  result.style = FormatCSSFontStyle(face.italic || fauxItalic);
  return result;
}

static void WriteFontStyle(XMLBuilder& out, const TextFontStyle& fontStyle) {
  out.addAttribute("font-weight", fontStyle.weight);
  out.addAttribute("font-style", fontStyle.style);
}

static void WriteLetterSpacing(XMLBuilder& out, float letterSpacing) {
  if (std::isfinite(letterSpacing) && letterSpacing != 0.0f) {
    out.addAttribute("letter-spacing", FloatToString(letterSpacing));
  }
}

// Writes the standard SVG/CSS text attributes shared by every emitted <text>. Positions are already
// laid out per glyph, so no text-anchor is written and the browser cannot shift the run again.
static void WriteTextAttributes(XMLBuilder& out, const std::string& family,
                                const std::string& fallbackFamily, float fontSize,
                                const TextFontStyle& fontStyle, float letterSpacing) {
  WriteFontFamily(out, family, fallbackFamily);
  out.addRequiredAttribute("font-size", fontSize);
  out.addRequiredAttribute("font-kerning", "none");
  out.addRequiredAttribute("font-variant-ligatures", "none");
  WriteFontStyle(out, fontStyle);
  WriteLetterSpacing(out, letterSpacing);
}

SVGPreparedEmitter::SVGPreparedEmitter(XMLBuilder* defs, const SVGExportOptions& options,
                                       std::shared_ptr<SVGExportBudget> budget,
                                       const SVGFrameSnapshot* frame, GPUContext* gpu,
                                       SVGExportSession* session,
                                       std::vector<std::string>* warnings)
    : defs(defs), options(options), budget(std::move(budget)), frame(frame), gpu(gpu),
      session(session), warnings(warnings) {
  if (this->budget == nullptr) {
    this->budget = std::make_shared<SVGExportBudget>(options.budget);
  }
  if (defs == nullptr) {
    report("prepared-definitions-missing", "Prepared draws require a definitions writer.", true);
  }
}

bool SVGPreparedEmitter::FiniteMatrix(const tgfx::Matrix& matrix) {
  for (int index = 0; index < 9; index++) {
    if (!std::isfinite(matrix[index])) {
      return false;
    }
  }
  return true;
}

bool SVGPreparedEmitter::FiniteRect(const tgfx::Rect& bounds) {
  return std::isfinite(bounds.left) && std::isfinite(bounds.top) && std::isfinite(bounds.right) &&
         std::isfinite(bounds.bottom) && std::isfinite(bounds.width()) &&
         std::isfinite(bounds.height());
}

bool SVGPreparedEmitter::FiniteColor(const tgfx::Color& color) {
  return std::isfinite(color.red) && std::isfinite(color.green) && std::isfinite(color.blue) &&
         std::isfinite(color.alpha);
}

std::string SVGPreparedEmitter::MatrixString(const tgfx::Matrix& matrix) {
  return "matrix(" + FloatToString(matrix.getScaleX()) + " " + FloatToString(matrix.getSkewY()) +
         " " + FloatToString(matrix.getSkewX()) + " " + FloatToString(matrix.getScaleY()) + " " +
         FloatToString(matrix.getTranslateX()) + " " + FloatToString(matrix.getTranslateY()) + ")";
}

std::string SVGPreparedEmitter::ColorString(const tgfx::Color& color) {
  if (color.red < 0 || color.red > 1 || color.green < 0 || color.green > 1 || color.blue < 0 ||
      color.blue > 1) {
    return "color(srgb " + FloatToString(color.red) + " " + FloatToString(color.green) + " " +
           FloatToString(color.blue) + ")";
  }
  auto red = color.red * 255.0f;
  auto green = color.green * 255.0f;
  auto blue = color.blue * 255.0f;
  if (red != std::round(red) || green != std::round(green) || blue != std::round(blue)) {
    return "rgb(" + FloatToString(color.red * 100.0f) + "%," + FloatToString(color.green * 100.0f) +
           "%," + FloatToString(color.blue * 100.0f) + "%)";
  }
  char value[8] = {};
  std::snprintf(value, sizeof(value), "#%02X%02X%02X", static_cast<int>(red),
                static_cast<int>(green), static_cast<int>(blue));
  return value;
}

tgfx::Matrix SVGPreparedEmitter::GlyphMatrix(const tgfx::GlyphRun& run, size_t index) {
  const auto* positions = run.positions;
  switch (run.positioning) {
    case tgfx::GlyphPositioning::Default:
    case tgfx::GlyphPositioning::Horizontal:
      return tgfx::Matrix::MakeTrans(positions[index], run.offsetY);
    case tgfx::GlyphPositioning::Point:
      return tgfx::Matrix::MakeTrans(positions[index * 2], positions[index * 2 + 1]);
    case tgfx::GlyphPositioning::RSXform: {
      const auto* values = positions + index * 4;
      return tgfx::Matrix::MakeAll(values[0], -values[1], values[2], values[1], values[0],
                                   values[3]);
    }
    case tgfx::GlyphPositioning::Matrix: {
      const auto* values = positions + index * 6;
      return tgfx::Matrix::MakeAll(values[0], values[1], values[2], values[3], values[4],
                                   values[5]);
    }
  }
  return tgfx::Matrix::I();
}

size_t SVGPreparedEmitter::TakeGlyphOrdinal(const tgfx::VectorDrawOp& op,
                                            SVGPreparedGlyphCursors* cursors) {
  if (cursors == nullptr) {
    return 0;
  }
  const auto* painter = op.painterEndpoint != nullptr ? op.painterEndpoint : op.painterTag;
  SVGPreparedLeafKey key = {
      op.sourceTag, painter, op.geometryOrdinal, 0, 0, tgfx::VectorPaintSnapshot::Role::Base};
  auto& next = (*cursors)[key];
  auto base = next;
  if (op.textBlob != nullptr) {
    for (const auto& run : *op.textBlob) {
      next += run.glyphCount;
    }
  }
  return base;
}

SVGPreparedLeafKey SVGPreparedEmitter::LeafKey(const tgfx::VectorDrawOp& op, size_t glyphIndex,
                                               tgfx::VectorPaintSnapshot::Role role,
                                               const SVGInstanceLayerSnapshot* layer) {
  size_t branch = role == tgfx::VectorPaintSnapshot::Role::Base ? 0 : 1;
  SVGPreparedLeafKey key = {op.sourceTag, op.painterTag, op.geometryOrdinal,
                            branch,       glyphIndex,    role};
  if (layer != nullptr) {
    key.renderIdentity = SVGPreparedDrawIdentity(*layer, op, glyphIndex, role);
    key.renderIdentity.resize(key.renderIdentity.find_last_of('/'));
  }
  return key;
}

const SVGInstanceLayerSnapshot* SVGPreparedEmitter::currentLayer() const {
  return frame == nullptr || layerPath.empty() ? nullptr : frame->LookupLayer(layerPath);
}

const char* SVGPreparedEmitter::BlendString(tgfx::BlendMode mode) {
  switch (mode) {
    case tgfx::BlendMode::SrcOver:
      return "normal";
    case tgfx::BlendMode::Multiply:
      return "multiply";
    case tgfx::BlendMode::Screen:
      return "screen";
    case tgfx::BlendMode::Overlay:
      return "overlay";
    case tgfx::BlendMode::Darken:
      return "darken";
    case tgfx::BlendMode::Lighten:
      return "lighten";
    case tgfx::BlendMode::ColorDodge:
      return "color-dodge";
    case tgfx::BlendMode::ColorBurn:
      return "color-burn";
    case tgfx::BlendMode::HardLight:
      return "hard-light";
    case tgfx::BlendMode::SoftLight:
      return "soft-light";
    case tgfx::BlendMode::Difference:
      return "difference";
    case tgfx::BlendMode::Exclusion:
      return "exclusion";
    case tgfx::BlendMode::Hue:
      return "hue";
    case tgfx::BlendMode::Saturation:
      return "saturation";
    case tgfx::BlendMode::Color:
      return "color";
    case tgfx::BlendMode::Luminosity:
      return "luminosity";
    case tgfx::BlendMode::PlusLighter:
      return "plus-lighter";
    default:
      return nullptr;
  }
}

bool SVGPreparedEmitter::HasNativeSampling(const tgfx::VectorColorSnapshot& source) {
  return source.sampling.mipmapMode == tgfx::MipmapMode::None &&
         source.sampling.minFilterMode == source.sampling.magFilterMode &&
         (source.tileModeX == tgfx::TileMode::Repeat ||
          source.tileModeX == tgfx::TileMode::Decal) &&
         (source.tileModeY == tgfx::TileMode::Repeat || source.tileModeY == tgfx::TileMode::Decal);
}

bool SVGPreparedEmitter::failed() const {
  return failure || budget->failed() || (defs && defs->failed());
}

void SVGPreparedEmitter::addWarning(std::string message, const char* reasonCode,
                                    SVGDiagnosticAction action, const Node* source) {
  if (warnings != nullptr) {
    warnings->push_back(message);
  }
  if (options.diagnostics == nullptr) {
    return;
  }
  SVGDiagnostic diagnostic = {};
  diagnostic.reasonCode = reasonCode;
  diagnostic.instancePath = instancePath;
  diagnostic.nodeId = source == nullptr ? std::string{} : source->id;
  diagnostic.sourceLine = source == nullptr ? -1 : source->sourceLine;
  diagnostic.channelOrOutput = "text";
  diagnostic.outputClass = action == SVGDiagnosticAction::Rejected ? "none" : "native";
  diagnostic.stateSource = "owned-prepared-draw";
  diagnostic.message = std::move(message);
  diagnostic.action = action;
  options.diagnostics->push_back(std::move(diagnostic));
}

bool SVGPreparedEmitter::report(const std::string& code, const std::string& message, bool fatal,
                                const std::string& outputClass) {
  if (warnings) {
    warnings->push_back(code + ": " + message);
  }
  if (options.diagnostics) {
    SVGDiagnostic diagnostic = {};
    diagnostic.reasonCode = code;
    diagnostic.instancePath = instancePath;
    diagnostic.channelOrOutput = "prepared-draw";
    diagnostic.outputClass = outputClass;
    diagnostic.stateSource = "owned-prepared-draw";
    diagnostic.message = message;
    diagnostic.action = fatal ? SVGDiagnosticAction::Rejected : SVGDiagnosticAction::Exact;
    options.diagnostics->push_back(std::move(diagnostic));
  }
  if (fatal) {
    failure = true;
    budget->reject(message, instancePath);
  }
  return !fatal;
}

void SVGPreparedEmitter::reportDropped(const std::string& code, const std::string& message,
                                       const Node* source) {
  if (warnings) {
    warnings->push_back(code + ": " + message);
  }
  if (options.diagnostics == nullptr) {
    return;
  }
  SVGDiagnostic diagnostic = {};
  diagnostic.reasonCode = code;
  diagnostic.instancePath = instancePath;
  diagnostic.nodeId = source == nullptr ? std::string{} : source->id;
  diagnostic.sourceLine = source == nullptr ? -1 : source->sourceLine;
  diagnostic.channelOrOutput = "prepared-draw";
  diagnostic.outputClass = "native";
  diagnostic.stateSource = "owned-prepared-draw";
  diagnostic.message = message;
  diagnostic.action = SVGDiagnosticAction::Dropped;
  options.diagnostics->push_back(std::move(diagnostic));
}

bool SVGPreparedEmitter::open(XMLBuilder& out, const char* tag) {
  if (!budget->consume(SVGBudgetKind::GeneratedElements, 1)) {
    return false;
  }
  out.openElement(tag);
  if (out.failed()) {
    return report("budget-exceeded", "Prepared XML allocation exceeded its budget.", true);
  }
  return true;
}

bool SVGPreparedEmitter::checkOutput(const XMLBuilder& out) {
  if (out.failed()) {
    return report("budget-exceeded", "Prepared output exceeded its XML budget.", true);
  }
  if (!failed()) {
    return true;
  }
  // A shared budget can fail while the current builder still reports a valid document. Surface its
  // reason once here so the first diagnostic names the real quota instead of the later
  // prepared-draw-failed summary. The budget also latches non-quota failures (for example a missing
  // GPU context), so only quota reasons may be reported as budget-exceeded.
  if (budget->failed() && budget->failureReason().find("budget") != std::string::npos &&
      options.diagnostics != nullptr) {
    bool budgetReported = false;
    for (const auto& diagnostic : *options.diagnostics) {
      if (diagnostic.reasonCode == "budget-exceeded") {
        budgetReported = true;
        break;
      }
    }
    if (!budgetReported) {
      report("budget-exceeded", budget->failureReason(), false);
    }
  }
  return false;
}

std::string SVGPreparedEmitter::nextDefinition(const char* prefix) {
  for (;;) {
    auto candidate = std::string(prefix) + std::to_string(definitionOrdinal++);
    if (reservedIds != nullptr && reservedIds->count(candidate) != 0) {
      continue;
    }
    if (usedIds != nullptr && !usedIds->insert(candidate).second) {
      continue;
    }
    return candidate;
  }
}

bool SVGPreparedEmitter::serialize(const tgfx::Path& path, std::string* result) {
  auto points = path.countPoints();
  auto remaining = budget->remaining(SVGBudgetKind::GeometryPoints);
  if (points < 0 || static_cast<size_t>(points) > remaining) {
    return report("budget-exceeded", "Prepared path exceeds the shared geometry quota.", true);
  }
  bool hasConic = false;
  for (const auto& segment : path) {
    if (segment.verb == tgfx::PathVerb::Conic) {
      hasConic = true;
      break;
    }
  }
  // countVerbs() can be smaller than the iterator's segment count, so it cannot serve as the
  // segment ceiling; the shared geometry quota is the actual bound.
  auto maximum = hasConic ? remaining / 3 : remaining;
  maximum = std::min(maximum, options.budget.maxOutputBytes / MAX_PATH_SEGMENT_BYTES);
  if (!TGFXPathToSVGString(path, result, maximum, 0.01f / resolutionScale)) {
    return report("prepared-path-invalid", "Prepared path serialization failed within its quota.",
                  true);
  }
  size_t outputPoints = 0;
  for (auto value : *result) {
    if (value == 'M' || value == 'L') {
      outputPoints++;
    } else if (value == 'Q') {
      outputPoints += 2;
    } else if (value == 'C') {
      outputPoints += 3;
    }
  }
  return budget->consume(SVGBudgetKind::GeometryPoints, outputPoints);
}

bool SVGPreparedEmitter::prepareGeometry(const tgfx::Path& original, const tgfx::LayerPaint& paint,
                                         Geometry* geometry) {
  auto originalPoints = original.countPoints();
  auto remaining = budget->remaining(SVGBudgetKind::GeometryPoints);
  if (originalPoints < 0 || static_cast<size_t>(originalPoints) > remaining ||
      !FiniteRect(original.getBounds())) {
    return report("budget-exceeded", "Prepared input geometry exceeds its finite quota.", true);
  }
  geometry->path = original;
  alignmentStrokeScale = 1;
  if (paint.style == tgfx::PaintStyle::Stroke) {
    if (!std::isfinite(paint.stroke.width) || !std::isfinite(paint.stroke.miterLimit)) {
      return report("prepared-stroke-invalid", "Prepared stroke parameters must be finite.", true);
    }
    if (paint.stroke.width <= 0) {
      geometry->path.reset();
      geometry->coverage.reset();
      return true;
    }
    if (paint.pathEffect && !KeepsDashPattern()) {
      // Only a plain authored dash stays a stroke attribute; an adaptive dash rescales the pattern
      // per contour and a draw without an authored Stroke has no dash style to re-emit, so both
      // bake the effect into the geometry.
      paint.pathEffect->filterPath(&geometry->path);
      auto effectedPoints = geometry->path.countPoints();
      if (effectedPoints < 0 || static_cast<size_t>(effectedPoints) > remaining) {
        return report("budget-exceeded", "Prepared path effect exceeds its geometry quota.", true);
      }
    }
    auto stroke = paint.stroke;
    if (paint.strokeAlign != tgfx::StrokeAlign::Center) {
      stroke.width *= 2;
    }
    geometry->coverage = geometry->path;
    if (!std::isfinite(stroke.width) || !stroke.applyToPath(&geometry->coverage, resolutionScale)) {
      return report("prepared-stroke-failed", "Prepared stroke expansion failed.", true);
    }
    auto expandedPoints = geometry->coverage.countPoints();
    if (expandedPoints < 0 || static_cast<size_t>(expandedPoints) > remaining) {
      return report("budget-exceeded", "Prepared stroke exceeds its geometry quota.", true);
    }
    if (geometry->coverage == geometry->path) {
      geometry->unexpandedStroke = true;
      geometry->svgStroke = true;
      geometry->coverage.setFillType(tgfx::PathFillType::Winding);
      if (paint.strokeAlign != tgfx::StrokeAlign::Center) {
        geometry->needsAlignmentClip = true;
        geometry->alignmentClip = original;
        if (paint.strokeAlign == tgfx::StrokeAlign::Outside) {
          geometry->alignmentClip.toggleInverseFillType();
        }
      }
    } else if (paint.strokeAlign == tgfx::StrokeAlign::Inside) {
      if (alignmentPrimitiveHost && (currentSourceIsRectangle || currentSourceIsEllipse)) {
        geometry->svgStroke = true;
        geometry->needsAlignmentClip = true;
        geometry->alignmentClip = original;
      } else {
        geometry->coverage.addPath(original, tgfx::PathOp::Intersect);
      }
    } else if (paint.strokeAlign == tgfx::StrokeAlign::Outside) {
      if (alignmentPrimitiveHost && (currentSourceIsRectangle || currentSourceIsEllipse)) {
        geometry->svgStroke = true;
        geometry->needsAlignmentClip = true;
        geometry->alignmentClip = original;
        geometry->alignmentClip.toggleInverseFillType();
      } else {
        geometry->coverage.addPath(original, tgfx::PathOp::Difference);
      }
    } else {
      geometry->svgStroke = true;
    }
    if (geometry->needsAlignmentClip) {
      alignmentStrokeScale = 2;
    }
    if (!geometry->svgStroke) {
      geometry->path = geometry->coverage;
    }
  } else {
    geometry->coverage = original;
  }
  if (geometry->coverage.isInverseFillType()) {
    if (!FiniteRect(coverageBounds) || coverageBounds.isEmpty()) {
      return report("prepared-coverage-unbounded",
                    "Inverse geometry requires a finite coverage window.", true);
    }
    tgfx::Path window = {};
    window.addRect(coverageBounds);
    window.addPath(geometry->coverage, tgfx::PathOp::Intersect);
    geometry->coverage = window;
    geometry->path = window;
    geometry->svgStroke = false;
  }
  geometry->bounds = geometry->coverage.computeTightBounds();
  if (geometry->unexpandedStroke) {
    auto width =
        paint.stroke.width * (paint.strokeAlign == tgfx::StrokeAlign::Center ? 1.0f : 2.0f);
    auto outset = width * std::max(paint.stroke.miterLimit, 1.0f) / 2 + 1 / resolutionScale;
    geometry->bounds.outset(outset, outset);
    const bool interiorClip =
        (paint.strokeAlign == tgfx::StrokeAlign::Inside && !original.isInverseFillType()) ||
        (paint.strokeAlign == tgfx::StrokeAlign::Outside && original.isInverseFillType());
    if (interiorClip && !geometry->bounds.intersect(original.getBounds())) {
      geometry->bounds.setEmpty();
    }
  }
  if (!FiniteRect(geometry->bounds)) {
    return report("prepared-geometry-invalid", "Prepared geometry bounds must be finite.", true);
  }
  if (!coverageBounds.isEmpty() && !geometry->bounds.intersect(coverageBounds)) {
    geometry->bounds.setEmpty();
  }
  return true;
}

const Gradient* SVGPreparedEmitter::authoredGradient() const {
  const auto* source = AuthoredColorSource(currentPainter);
  if (!IsGradientSource(source)) {
    return nullptr;
  }
  return static_cast<const Gradient*>(source);
}

bool SVGPreparedEmitter::hasGradientAnimates() const {
  if (compiledRecord != nullptr || shapeAnimations == nullptr) {
    return false;
  }
  const auto* gradient = authoredGradient();
  if (gradient == nullptr) {
    return false;
  }
  if (shapeAnimations->HasGradientGeometryAnimates(gradient)) {
    return true;
  }
  for (const auto* stop : gradient->colorStops) {
    if (stop != nullptr && shapeAnimations->HasStopAnimates(stop)) {
      return true;
    }
  }
  return false;
}

bool SVGPreparedEmitter::writeGradientAnimates(const Gradient* gradient) {
  if (shapeAnimations == nullptr || gradient == nullptr || AuthoredGradientDegenerate(gradient) ||
      !shapeAnimations->HasGradientGeometryAnimates(gradient)) {
    return true;
  }
  if (!shapeAnimations->WriteGradientGeometryAnimates(*defs, gradient)) {
    return report("gradient-animation-rejected",
                  "A gradient geometry track has no native SVG host.", true);
  }
  return true;
}

bool SVGPreparedEmitter::emitStops(const tgfx::VectorColorSnapshot& source,
                                   const Gradient* gradient) {
  if (!source.positions.empty() && source.positions.size() != source.colors.size()) {
    return report("prepared-gradient-stops", "Prepared gradient colors and positions must match.",
                  true);
  }
  float previous = 0;
  for (size_t index = 0; index < source.colors.size(); index++) {
    const auto& color = source.colors[index];
    if (!FiniteColor(color)) {
      return report("prepared-gradient-color", "Prepared gradient colors must be finite.", true);
    }
    auto position = source.positions.empty()
                        ? static_cast<float>(index) / static_cast<float>(source.colors.size() - 1)
                        : source.positions[index];
    if (!std::isfinite(position)) {
      return report("prepared-gradient-position", "Prepared gradient positions must be finite.",
                    true);
    }
    position = std::clamp(position, previous, 1.0f);
    previous = position;
    if (!open(*defs, "stop")) {
      return false;
    }
    if (compiledRecord != nullptr) {
      auto id = nextDefinition("stop");
      compiledOutputIds["stop[" + std::to_string(index) + "]"] = id;
      defs->addRequiredAttribute("id", id);
    }
    defs->addRequiredAttribute("offset", position);
    defs->addRequiredAttribute("stop-color", ColorString(color));
    defs->addRequiredAttribute("stop-opacity", std::clamp(color.alpha, 0.0f, 1.0f));
    std::string p3Value = {};
    if (index < source.colorSpaces.size() &&
        source.colorSpaces[index] == tgfx::VectorColorSpace::DisplayP3) {
      p3Value = DisplayP3ColorString(color);
    } else {
      const auto* authoredSource = AuthoredColorSource(currentPainter);
      if (IsGradientSource(authoredSource)) {
        const auto* gradient = static_cast<const Gradient*>(authoredSource);
        if (gradient->colorStops.size() == source.colors.size() &&
            index < gradient->colorStops.size() && gradient->colorStops[index] != nullptr &&
            gradient->colorStops[index]->color.colorSpace == ColorSpace::DisplayP3) {
          p3Value = DisplayP3ColorString(AuthoredP3Color(gradient->colorStops[index]->color));
        }
      }
    }
    if (!p3Value.empty()) {
      std::string style = "stop-color:" + ColorString(color) + ";stop-color:" + p3Value +
                          ";stop-opacity:" + FloatToString(std::clamp(color.alpha, 0.0f, 1.0f)) +
                          ";";
      defs->addAttribute("style", style);
    }
    const ColorStop* authoredStop = gradient != nullptr && index < gradient->colorStops.size()
                                        ? gradient->colorStops[index]
                                        : nullptr;
    if (compiledRecord == nullptr && authoredStop != nullptr && shapeAnimations != nullptr &&
        shapeAnimations->HasStopAnimates(authoredStop)) {
      defs->closeElementStart();
      if (!shapeAnimations->WriteStopAnimates(*defs, authoredStop)) {
        return report("gradient-animation-rejected",
                      "A gradient stop track has no native SVG host.", true);
      }
      defs->closeElement();
    } else {
      defs->closeElementSelfClosing();
    }
  }
  return !failed();
}

bool SVGPreparedEmitter::preparePaint(const tgfx::VectorPaintSnapshot& snapshot,
                                      const Geometry& geometry, PaintValue* value,
                                      bool excludeGlyphAlpha) {
  const auto& source = snapshot.colorSource;
  if (!std::isfinite(snapshot.scopePainterAlpha) || !std::isfinite(snapshot.glyphAlpha) ||
      !std::isfinite(snapshot.overrideWeight) || !FiniteRect(snapshot.fitBounds) ||
      !FiniteMatrix(snapshot.fitMatrix) || !FiniteMatrix(source.matrix)) {
    return report("prepared-paint-invalid", "Prepared paint state must be finite.", true);
  }
  for (const auto& factor : snapshot.alphaFactors) {
    if (!std::isfinite(factor.alpha)) {
      return report("prepared-alpha-factor", "Prepared scope alpha factors must be finite.", true);
    }
  }
  // A leaf with an animated opacity track carries its whole scope / glyph alpha in that track, so
  // the static attribute keeps only the shader's own color alpha. Keeping the static scope factor
  // here would multiply it twice and would also freeze a t=0 scope alpha of zero.
  value->alpha = excludeGlyphAlpha ? 1.0f : snapshot.scopePainterAlpha * snapshot.glyphAlpha;
  if (!std::isfinite(value->alpha)) {
    return report("prepared-paint-alpha", "Prepared paint alpha overflowed.", true);
  }
  if (!snapshot.shaderIsSolid && source.kind == tgfx::VectorColorSnapshot::Kind::ImagePattern) {
    return emitPattern(snapshot, geometry, value);
  }
  auto color = snapshot.shaderIsSolid ? snapshot.shaderSolidColor : source.color;
  bool solid = snapshot.shaderIsSolid || source.kind == tgfx::VectorColorSnapshot::Kind::Solid;
  const auto* gradient = authoredGradient();
  tgfx::VectorColorSnapshot authoredSnapshot = source;
  const tgfx::VectorColorSnapshot* effective = &source;
  bool animatedCollapse = solid && gradient != nullptr && hasGradientAnimates() &&
                          !AuthoredGradientDegenerate(gradient);
  if (animatedCollapse) {
    BuildAuthoredGradientSnapshot(gradient, &authoredSnapshot, false);
    effective = &authoredSnapshot;
    solid = false;
  }
  bool degenerateGradientHost = false;
  if (solid && gradient != nullptr && hasGradientAnimates() &&
      AuthoredGradientDegenerate(gradient)) {
    if (options.animation.policy == SVGAnimationPolicy::Strict) {
      return report("animation-rejected",
                    "gradient is degenerate before the animation starts; Strict rejects it.", true);
    }
    BuildAuthoredGradientSnapshot(gradient, &authoredSnapshot, true);
    effective = &authoredSnapshot;
    degenerateGradientHost = true;
    solid = false;
  }
  if (!solid) {
    if (effective->colors.empty()) {
      value->empty = true;
      return true;
    }
    if (!effective->positions.empty() && effective->positions.size() != effective->colors.size()) {
      return report("prepared-gradient-stops", "Prepared gradient colors and positions must match.",
                    true);
    }
    if (!std::isfinite(effective->start.x) || !std::isfinite(effective->start.y) ||
        !std::isfinite(effective->end.x) || !std::isfinite(effective->end.y) ||
        !std::isfinite(effective->center.x) || !std::isfinite(effective->center.y)) {
      return report("prepared-gradient-invalid", "Prepared gradient coordinates must be finite.",
                    true);
    }
    for (const auto& stopColor : effective->colors) {
      if (!FiniteColor(stopColor)) {
        return report("prepared-gradient-color", "Prepared gradient colors must be finite.", true);
      }
    }
    for (auto position : effective->positions) {
      if (!std::isfinite(position)) {
        return report("prepared-gradient-position", "Prepared gradient positions must be finite.",
                      true);
      }
    }
    constexpr float DegenerateThreshold = 1.0f / 32768.0f;
    bool keepGradient = hasGradientAnimates();
    for (auto space : effective->colorSpaces) {
      keepGradient = keepGradient || space == tgfx::VectorColorSpace::DisplayP3;
    }
    if (effective->kind == tgfx::VectorColorSnapshot::Kind::Linear) {
      auto length = tgfx::Point::Distance(effective->start, effective->end);
      if (!std::isfinite(length)) {
        return report("prepared-gradient-invalid",
                      "Prepared linear gradient length must be finite.", true);
      }
      if ((effective->colors.size() == 1 && !keepGradient) ||
          (!degenerateGradientHost && std::fabs(length) <= DegenerateThreshold)) {
        if (hasGradientAnimates() && options.animation.policy == SVGAnimationPolicy::Strict) {
          return report("animation-rejected",
                        "linear gradient is degenerate before the animation starts; Strict "
                        "rejects it.",
                        true);
        }
        color = effective->colors.front();
        solid = true;
      }
    } else if (effective->kind == tgfx::VectorColorSnapshot::Kind::Radial ||
               effective->kind == tgfx::VectorColorSnapshot::Kind::Diamond) {
      if (!std::isfinite(effective->radius)) {
        return report("prepared-gradient-invalid", "Prepared gradient radius must be finite.",
                      true);
      }
      if (effective->radius < 0) {
        // A negative radius is a source predicate for "no contribution", not a fatal export.
        value->empty = true;
        return true;
      }
      if (effective->colors.size() == 1 && !keepGradient) {
        color = effective->colors.front();
        solid = true;
      } else if (!degenerateGradientHost && std::fabs(effective->radius) <= DegenerateThreshold) {
        if (hasGradientAnimates() && options.animation.policy == SVGAnimationPolicy::Strict) {
          return report("animation-rejected",
                        "radial gradient is degenerate before the animation starts; Strict "
                        "rejects it.",
                        true);
        }
        color = effective->colors.back();
        solid = true;
      }
    } else if (effective->kind == tgfx::VectorColorSnapshot::Kind::Conic) {
      if (!std::isfinite(effective->startAngle) || !std::isfinite(effective->endAngle) ||
          !std::isfinite(effective->endAngle - effective->startAngle)) {
        return report("prepared-gradient-invalid", "Prepared conic angles must be finite.", true);
      }
      if (effective->colors.size() == 1 ||
          std::fabs(effective->endAngle - effective->startAngle) <= DegenerateThreshold) {
        color = effective->colors.front();
        solid = true;
      }
    }
  }
  if (solid) {
    if (!FiniteColor(color)) {
      return report("prepared-color-invalid", "Prepared solid RGBA must be finite.", true);
    }
    value->value = ColorString(color);
    value->alpha *= std::clamp(color.alpha, 0.0f, 1.0f);
    if (effective->colorSpace == tgfx::VectorColorSpace::DisplayP3) {
      value->p3Value = DisplayP3ColorString(color);
    } else if (!hasPainterAnimates(currentPainter != nullptr &&
                                   currentPainter->nodeType() == NodeType::Stroke)) {
      const auto* authoredSource = AuthoredColorSource(currentPainter);
      if (authoredSource != nullptr && authoredSource->nodeType() == NodeType::SolidColor &&
          static_cast<const SolidColor*>(authoredSource)->color.colorSpace ==
              ColorSpace::DisplayP3) {
        value->p3Value = DisplayP3ColorString(
            AuthoredP3Color(static_cast<const SolidColor*>(authoredSource)->color));
      }
    }
    return true;
  }
  if (effective->kind == tgfx::VectorColorSnapshot::Kind::Conic ||
      effective->kind == tgfx::VectorColorSnapshot::Kind::Diamond) {
    // The snapshot kind already identifies the source, so the policy is the only input left.
    bool degrade = options.staticPolicy == SVGStaticExportPolicy::BestEffort;
    if (!degrade) {
      value->bake = true;
      return true;
    }
    defs->addRawContent(std::string("    ") +
                        (effective->kind == tgfx::VectorColorSnapshot::Kind::Conic
                             ? "<!-- conic gradient degraded to radial -->\n"
                             : "<!-- diamond gradient degraded to radial -->\n"));
    auto id = nextDefinition("grad");
    if (!open(*defs, "radialGradient")) {
      return false;
    }
    defs->addRequiredAttribute("id", id);
    defs->addRequiredAttribute("gradientUnits", "userSpaceOnUse");
    defs->addRequiredAttribute("spreadMethod", "pad");
    defs->addRequiredAttribute("color-interpolation", "sRGB");
    defs->addRequiredAttribute("cx", effective->center.x);
    defs->addRequiredAttribute("cy", effective->center.y);
    float radius = effective->radius;
    if (effective->kind == tgfx::VectorColorSnapshot::Kind::Conic) {
      radius = effective->fitsToGeometry ? 0.5f : 100.0f;
    }
    defs->addRequiredAttribute("r", radius);
    defs->closeElementStart();
    if (!emitStops(*effective, nullptr)) {
      return false;
    }
    defs->closeElement();
    value->value = "url(#" + id + ")";
    return !failed();
  }
  if (effective->matrix.hasPerspective() || snapshot.fitMatrix.hasPerspective()) {
    value->bake = true;
    return true;
  }
  auto matrix = effective->matrix;
  matrix.postConcat(snapshot.fitMatrix);
  if (!FiniteMatrix(matrix)) {
    return report("prepared-gradient-matrix", "Prepared gradient transform overflowed.", true);
  }
  tgfx::Matrix inverse = tgfx::Matrix::I();
  if (!matrix.invert(&inverse)) {
    value->bake = true;
    return true;
  }
  auto id = nextDefinition("grad");
  const bool linear = effective->kind == tgfx::VectorColorSnapshot::Kind::Linear;
  if (!open(*defs, linear ? "linearGradient" : "radialGradient")) {
    return false;
  }
  defs->addRequiredAttribute("id", id);
  defs->addRequiredAttribute("gradientUnits", "userSpaceOnUse");
  defs->addRequiredAttribute("spreadMethod", "pad");
  defs->addRequiredAttribute("color-interpolation", "sRGB");
  if (!matrix.isIdentity()) {
    defs->addRequiredAttribute("gradientTransform", MatrixString(matrix));
  }
  if (linear) {
    defs->addRequiredAttribute("x1", effective->start.x);
    defs->addRequiredAttribute("y1", effective->start.y);
    defs->addRequiredAttribute("x2", effective->end.x);
    defs->addRequiredAttribute("y2", effective->end.y);
  } else {
    defs->addRequiredAttribute("cx", effective->center.x);
    defs->addRequiredAttribute("cy", effective->center.y);
    defs->addRequiredAttribute("r", effective->radius);
  }
  defs->closeElementStart();
  if (!writeGradientAnimates(gradient)) {
    return false;
  }
  if (!emitStops(*effective, gradient)) {
    return false;
  }
  defs->closeElement();
  value->value = "url(#" + id + ")";
  return !failed();
}

bool SVGPreparedEmitter::checkImageLimits(int width, int height, ImageResourceLimits* limits) {
  limits->maxPixels = budget->remaining(SVGBudgetKind::RasterPixels);
  limits->maxEncodedBytes = budget->remaining(SVGBudgetKind::EncodedBytes);
  limits->maxPixelBytes = limits->maxPixels > std::numeric_limits<size_t>::max() / 4
                              ? std::numeric_limits<size_t>::max()
                              : limits->maxPixels * 4;
  if (width <= 0 || height <= 0 || static_cast<size_t>(width) > options.budget.maxRasterEdge ||
      static_cast<size_t>(height) > options.budget.maxRasterEdge ||
      !CheckImageResourceBudget(width, height, *limits, true)) {
    return report("budget-exceeded", "Prepared image exceeds the shared allocation limits.", true);
  }
  return true;
}

bool SVGPreparedEmitter::reserveImage(int width, int height, ImageResourceLimits* limits) {
  if (!checkImageLimits(width, height, limits)) {
    return false;
  }
  return budget->consume(SVGBudgetKind::RasterPixels,
                         static_cast<size_t>(width) * static_cast<size_t>(height));
}

const Image* SVGPreparedEmitter::sourceImage(const std::shared_ptr<tgfx::Image>& image) const {
  if (frame == nullptr || image == nullptr) {
    return nullptr;
  }
  // A nested instance may write a draw during a probe outside its own scope. The image pointer
  // still identifies one authored source, so an unambiguous cross-instance match keeps authored
  // bytes available instead of falling back to a context-dependent runtime snapshot.
  const Image* fallback = nullptr;
  for (const auto& instance : frame->instances) {
    auto found = instance->actors.imageSources.find(image.get());
    if (found == instance->actors.imageSources.end()) {
      continue;
    }
    if (instance->instancePath == instancePath) {
      return found->second;
    }
    if (fallback != nullptr && fallback != found->second) {
      return nullptr;
    }
    fallback = found->second;
  }
  return fallback;
}

const Image* SVGPreparedEmitter::authoredPatternImage() const {
  const auto* colorSource = AuthoredColorSource(currentPainter);
  if (colorSource == nullptr || colorSource->nodeType() != NodeType::ImagePattern) {
    return nullptr;
  }
  const auto* image = static_cast<const ImagePattern*>(colorSource)->image;
  return image != nullptr && image->data != nullptr ? image : nullptr;
}

static void ConsiderAuthoredImage(const Image* node, const Image** match, bool* ambiguous) {
  if (node == nullptr || node->data == nullptr) {
    return;
  }
  if (*match != nullptr && *match != node) {
    *ambiguous = true;
    return;
  }
  *match = node;
}

const Image* SVGPreparedEmitter::instanceImage(const std::shared_ptr<tgfx::Image>& image) const {
  if (frame == nullptr || image == nullptr) {
    return nullptr;
  }
  const Image* fallback = nullptr;
  for (const auto& instance : frame->instances) {
    const Image* match = nullptr;
    bool ambiguous = false;
    for (const auto& entry : instance->actors.imageSources) {
      if (entry.first == image.get() ||
          LayerBuilder::GetTGFXImage(LayerBuilder::GetNodeRuntimeImage(entry.second)) == image) {
        ConsiderAuthoredImage(entry.second, &match, &ambiguous);
      }
    }
    // Resource endpoints retain the same runtime identity even when imageSources lost its key, and
    // their authored node still owns the encoded stream the embed needs.
    for (const auto& endpoint : instance->resourceEndpoints) {
      const auto* node = endpoint.node;
      if (node == nullptr || node->nodeType() != NodeType::Image) {
        continue;
      }
      const auto* authoredImage = static_cast<const Image*>(node);
      if (endpoint.identity == image.get() ||
          LayerBuilder::GetTGFXImage(LayerBuilder::GetNodeRuntimeImage(authoredImage)) == image) {
        ConsiderAuthoredImage(authoredImage, &match, &ambiguous);
      }
    }
    if (ambiguous || match == nullptr) {
      continue;
    }
    if (instance->instancePath == instancePath) {
      return match;
    }
    if (fallback != nullptr && fallback != match) {
      return nullptr;
    }
    fallback = match;
  }
  return fallback;
}

SVGPreparedEmitter::ImageEntry* SVGPreparedEmitter::imageResource(
    const std::shared_ptr<tgfx::Image>& image, const tgfx::ImageCodec* glyphCodec) {
  if (image == nullptr) {
    return nullptr;
  }
  for (auto& entry : images) {
    if (entry.image == image) {
      return &entry;
    }
  }
  const bool useCpuCodec =
      glyphCodec != nullptr && glyphCodec->orientation() == tgfx::Orientation::TopLeft;
  const auto* source = glyphCodec == nullptr ? sourceImage(image) : nullptr;
  if (source == nullptr && glyphCodec == nullptr) {
    // A prepared pattern can outlive the actor map that correlated its runtime wrapper with the
    // authored node. The painter still names the authored Image behind this paint, so its bytes
    // keep the embed independent of a locked GPU context.
    source = authoredPatternImage();
  }
  if (source == nullptr && glyphCodec == nullptr) {
    source = instanceImage(image);
  }
  if (source != nullptr && source->data != nullptr) {
    for (auto& entry : images) {
      // Reuse bytes resolved from the same authored stream even when the runtime wrapper changed
      // between frames.
      if (entry.resource.sourceImage == source &&
          entry.resource.actualSourceIdentity == source->data.get()) {
        return &entry;
      }
    }
  }
  ImageResourceLimits limits = {};
  ResourceResult resource = {};
  if (useCpuCodec) {
    if (!checkImageLimits(image->width(), image->height(), &limits)) {
      return nullptr;
    }
    resource = EncodeImageCodecAsPNG(*glyphCodec, limits);
  } else {
    if (!reserveImage(image->width(), image->height(), &limits)) {
      return nullptr;
    }
    auto* context = gpu ? gpu->lockContext() : nullptr;
    if (session != nullptr && source != nullptr) {
      resource = *session->resolveImage(source, ImageConsumer::ImagePattern, limits, context,
                                        instancePath);
    } else if (source != nullptr && source->data != nullptr) {
      resource = ResolveImageResource(source, ImageConsumer::ImagePattern, limits, context);
    } else {
      resource = SnapshotImageResource(image, limits, context);
    }
    if (context != nullptr) {
      gpu->unlock();
    }
  }
  if (resource.sourceImage == nullptr && source != nullptr) {
    resource.sourceImage = source;
  }
  if (resource.state != ResourceState::Ready || resource.encodedData == nullptr) {
    // Budget rejections stay fatal under every policy; only a missing or undecodable image may be
    // dropped per paint by BestEffort. The shared budget also latches non-budget failures, so the
    // reason text decides whether this really is a quota rejection.
    const bool budgetFailure = resource.reason.find("budget") != std::string::npos ||
                               budget->failureReason().find("budget") != std::string::npos;
    if (options.staticPolicy == SVGStaticExportPolicy::BestEffort && !budgetFailure) {
      reportDropped("prepared-image-failed",
                    "Prepared image snapshot failed and the paint is dropped: " + resource.reason,
                    source);
    } else {
      report("prepared-image-failed", "Prepared image snapshot failed: " + resource.reason, true);
    }
    return nullptr;
  }
  if (!useCpuCodec && !budget->consume(SVGBudgetKind::EncodedBytes, resource.encodedData->size())) {
    return nullptr;
  }
  auto encodedSize = resource.encodedData->size();
  if (encodedSize >
      (options.budget.maxOutputBytes - std::min(size_t{64}, options.budget.maxOutputBytes)) / 4 *
          3) {
    report("budget-exceeded", "Prepared image data URI exceeds the output limit.", true);
    return nullptr;
  }
  ImageEntry entry = {};
  entry.image = image;
  entry.resource = std::move(resource);
  entry.uri = "data:" + entry.resource.mimeType + ";base64,";
  entry.uri += Base64Encode(entry.resource.encodedData->bytes(), encodedSize);
  images.push_back(std::move(entry));
  return &images.back();
}

bool SVGPreparedEmitter::emitPattern(const tgfx::VectorPaintSnapshot& snapshot,
                                     const Geometry& geometry, PaintValue* value) {
  const auto& source = snapshot.colorSource;
  if (!source.image) {
    if (options.staticPolicy == SVGStaticExportPolicy::BestEffort) {
      reportDropped("prepared-pattern-missing",
                    "A prepared image pattern has no runtime image resource and is dropped.",
                    currentPainter);
      value->empty = true;
      return true;
    }
    return report("prepared-pattern-missing",
                  "A prepared image pattern has no runtime image resource.", true);
  }
  if (!HasNativeSampling(source) || source.matrix.hasPerspective() ||
      snapshot.fitMatrix.hasPerspective()) {
    value->bake = true;
    return true;
  }
  auto matrix = source.matrix;
  matrix.postConcat(snapshot.fitMatrix);
  tgfx::Matrix inverse = tgfx::Matrix::I();
  if (!FiniteMatrix(matrix)) {
    return report("prepared-pattern-matrix", "Prepared image transform is non-finite.", true);
  }
  if (!matrix.invert(&inverse)) {
    value->bake = true;
    return true;
  }
  auto* resource = imageResource(source.image, nullptr);
  if (resource == nullptr) {
    if (failed()) {
      return false;
    }
    // BestEffort already reported the dropped image; the geometry's other paints stay.
    value->empty = true;
    return true;
  }
  auto localBounds = inverse.mapRect(geometry.bounds);
  if (!FiniteRect(localBounds)) {
    return report("prepared-pattern-bounds", "Prepared image coverage transform overflowed.", true);
  }
  auto tile = tgfx::Rect::MakeWH(static_cast<float>(resource->resource.width),
                                 static_cast<float>(resource->resource.height));
  if (source.tileModeX == tgfx::TileMode::Decal) {
    tile.left = std::min(tile.left, localBounds.left);
    tile.right = std::max(tile.right, localBounds.right);
  }
  if (source.tileModeY == tgfx::TileMode::Decal) {
    tile.top = std::min(tile.top, localBounds.top);
    tile.bottom = std::max(tile.bottom, localBounds.bottom);
  }
  auto id = nextDefinition("pattern");
  if (!open(*defs, "pattern")) {
    return false;
  }
  defs->addRequiredAttribute("id", id);
  defs->addRequiredAttribute("patternUnits", "userSpaceOnUse");
  defs->addRequiredAttribute("patternContentUnits", "userSpaceOnUse");
  defs->addRequiredAttribute("x", tile.left);
  defs->addRequiredAttribute("y", tile.top);
  defs->addRequiredAttribute("width", tile.width());
  defs->addRequiredAttribute("height", tile.height());
  defs->addRequiredAttribute("patternTransform", MatrixString(matrix));
  defs->closeElementStart();
  if (!open(*defs, "image")) {
    return false;
  }
  defs->addRequiredAttribute("width", resource->resource.width);
  defs->addRequiredAttribute("height", resource->resource.height);
  defs->addRequiredAttribute("preserveAspectRatio", "none");
  defs->addRequiredAttribute("href", resource->uri);
  if (source.sampling.magFilterMode == tgfx::FilterMode::Nearest) {
    defs->addRequiredAttribute("image-rendering", "pixelated");
  }
  defs->closeElementSelfClosing();
  defs->closeElement();
  value->value = "url(#" + id + ")";
  return !failed();
}

void SVGPreparedEmitter::leafAttributes(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                        size_t paintIndex, size_t glyphIndex,
                                        const tgfx::Matrix& matrix, bool transformFirst) {
  SVGPreparedLeaf leaf = {};
  auto suffix = "_d" + std::to_string(op.drawOrdinal) + "_g" + std::to_string(op.geometryOrdinal) +
                "_r" + std::to_string(op.runOrdinal) + "_p" + std::to_string(paintIndex) + "_c" +
                std::to_string(glyphIndex);
  for (const auto& copy : op.copyProvenance) {
    suffix += "_copy" + std::to_string(copy.copyIndex);
  }
  for (;;) {
    auto candidate = "prepared_leaf_" + std::to_string(leafOrdinal++) + suffix;
    if (reservedIds != nullptr && reservedIds->count(candidate) != 0) {
      continue;
    }
    if (usedIds != nullptr && !usedIds->insert(candidate).second) {
      continue;
    }
    leaf.id = std::move(candidate);
    break;
  }
  leaf.drawOrdinal = op.drawOrdinal;
  leaf.geometryOrdinal = op.geometryOrdinal;
  leaf.runOrdinal = op.runOrdinal;
  leaf.paintOrdinal = paintIndex;
  leaf.glyphOrdinal = glyphIndex;
  leaf.role = op.paintSnapshots[paintIndex].role;
  leaf.sourceTag = op.sourceTag;
  leaf.painterTag = op.painterTag;
  leaf.sourceEndpoint = op.sourceEndpoint;
  leaf.painterEndpoint = op.painterEndpoint;
  const auto* layer = currentLayer();
  lastLeafKey =
      compiledRecord == nullptr ? LeafKey(op, glyphIndex, leaf.role, layer) : compiledRecord->key;
  bool skipTransform = suppressLeafTransform || hostedCompiledTransform;
  bool leadingTransform = !skipTransform && transformFirst && compiledRecord == nullptr;
  if (leadingTransform) {
    auto leadingMatrix = baseTransform * matrix;
    if (!leadingMatrix.isIdentity()) {
      out.addRequiredAttribute("transform", MatrixString(leadingMatrix));
    }
  }
  // Compiled SMIL tracks target this element by id, so animated leaves always need one. Other
  // leaves expose the generated identity only through the diagnostic provenance option.
  if (!foldedLayerId.empty()) {
    leaf.id = foldedLayerId;
    out.addRequiredAttribute("id", leaf.id);
    foldedLayerId.clear();
  } else if (compiledRecord != nullptr || options.includeProvenance) {
    out.addRequiredAttribute("id", leaf.id);
  }
  if (options.includeProvenance) {
    if (compiledRecord != nullptr && !lastLeafKey.renderIdentity.empty()) {
      out.addRequiredAttribute(
          "data-pagx-draw-id",
          lastLeafKey.renderIdentity +
              (lastLeafKey.role == tgfx::VectorPaintSnapshot::Role::Base ? "/base" : "/overlay"));
    } else if (layer != nullptr) {
      out.addRequiredAttribute("data-pagx-draw-id",
                               SVGPreparedDrawIdentity(*layer, op, glyphIndex, leaf.role));
    }
    out.addRequiredAttribute("data-draw", std::to_string(op.drawOrdinal));
    out.addRequiredAttribute("data-geometry", std::to_string(op.geometryOrdinal));
    out.addRequiredAttribute("data-run", std::to_string(op.runOrdinal));
    out.addRequiredAttribute("data-paint", std::to_string(paintIndex));
    out.addRequiredAttribute("data-glyph", std::to_string(glyphIndex));
    out.addRequiredAttribute(
        "data-role", op.paintSnapshots[paintIndex].role == tgfx::VectorPaintSnapshot::Role::Base
                         ? "base"
                         : "overlay");
    out.addRequiredAttribute("data-origins", std::to_string(op.sourceProvenance.size()));
    if (!op.copyProvenance.empty()) {
      std::string copies = {};
      for (const auto& copy : op.copyProvenance) {
        if (!copies.empty()) {
          copies += '/';
        }
        copies += std::to_string(copy.copyIndex);
      }
      out.addRequiredAttribute("data-copies", copies);
    }
  }
  if (leadingTransform) {
    return;
  }
  if (!skipTransform) {
    auto effectiveTransform = baseTransform * matrix;
    std::string transform =
        effectiveTransform.isIdentity() ? std::string() : MatrixString(effectiveTransform);
    if (compiledRecord != nullptr && !compiledRecord->transform.segments.empty()) {
      // Animated channels replace the static matrix, so the folded transform is re-emitted as the
      // outermost operation instead of being multiplied into the animated one.
      transform = baseTransform.isIdentity() ? std::string() : MatrixString(baseTransform);
      for (const auto& part : compiledRecord->transformParts) {
        SVGPreparedAttributeContext context = {};
        context.first = part.first;
        context.count = part.count;
        std::string numbers = {};
        if (!SerializeSVGPreparedNumbers(compiledRecord->transform.initialValue, &numbers,
                                         &context)) {
          report("prepared-transform-initial-invalid",
                 "A compiled transform has no valid serialized initial operation.", true);
          break;
        }
        if (!transform.empty()) {
          transform += ' ';
        }
        transform += part.type + "(" + numbers + ")";
      }
    }
    if (!transform.empty()) {
      out.addRequiredAttribute("transform", transform);
    }
  }
  if (compiledRecord != nullptr && !compiledRecord->opacity.initialValue.empty()) {
    SVGPreparedAttributeContext context = {};
    context.count = 1;
    std::string opacity = {};
    if (!SerializeSVGPreparedNumbers(compiledRecord->opacity.initialValue, &opacity, &context)) {
      report("prepared-opacity-initial-invalid",
             "Compiled opacity must have a finite initial value.", true);
    } else {
      out.addRequiredAttribute("opacity", opacity);
    }
  }
  if (compiledRecord != nullptr && !compiledRecord->visibilityGate.events.empty()) {
    const auto* visible = std::get_if<bool>(&compiledRecord->visibilityGate.initialValue);
    if (visible == nullptr) {
      report("prepared-visibility-initial-invalid",
             "A compiled visibility gate must carry a typed initial value.", true);
    } else {
      out.addRequiredAttribute("visibility", *visible ? "visible" : "hidden");
    }
  }
  leaves.push_back(std::move(leaf));
  empty = false;
}

static bool WriteSampledPaintAnimate(XMLBuilder& out, const char* attribute,
                                     const std::vector<std::string>& values,
                                     const std::string& keyTimes, const SVGLeafTiming& timing) {
  if (values.empty() || timing.durationSeconds <= 0) {
    return false;
  }
  out.openElement("animate");
  out.addRequiredAttribute("attributeName", attribute);
  std::string joined;
  for (size_t i = 0; i < values.size(); ++i) {
    if (i > 0) {
      joined += ';';
    }
    joined += values[i];
  }
  out.addRequiredAttribute("values", joined);
  out.addRequiredAttribute("keyTimes", keyTimes);
  out.addAttribute("calcMode", "linear");
  out.addAttribute("dur", FloatToString(static_cast<float>(timing.durationSeconds)) + "s");
  if (!timing.begin.empty()) {
    out.addAttribute("begin", timing.begin);
  }
  if (timing.repeatIndefinite) {
    out.addAttribute("repeatCount", "indefinite");
  }
  out.addAttribute("fill", "freeze");
  out.closeElementSelfClosing();
  return true;
}

static bool SelectPreparedComponents(const SVGCompiledNumericTrack& source, size_t first,
                                     size_t count, SVGCompiledNumericTrack* result) {
  if (result == nullptr || count == 0) {
    return false;
  }
  const std::vector<double>* endpoints[] = {&source.initialValue, &source.finalValue};
  for (const auto* endpoint : endpoints) {
    if (first > endpoint->size() || count > endpoint->size() - first) {
      return false;
    }
  }
  SVGCompiledNumericTrack selected = {};
  selected.clock = source.clock;
  selected.metric = source.metric;
  selected.initialValue.assign(source.initialValue.begin() + first,
                               source.initialValue.begin() + first + count);
  selected.finalValue.assign(source.finalValue.begin() + first,
                             source.finalValue.begin() + first + count);
  selected.certificates = source.certificates;
  for (const auto& segment : source.segments) {
    if (first > segment.startValue.size() || count > segment.startValue.size() - first ||
        first > segment.endValue.size() || count > segment.endValue.size() - first) {
      return false;
    }
    SVGNumericSegment output = {};
    output.startFrame = segment.startFrame;
    output.endFrame = segment.endFrame;
    output.startValue.assign(segment.startValue.begin() + first,
                             segment.startValue.begin() + first + count);
    output.endValue.assign(segment.endValue.begin() + first,
                           segment.endValue.begin() + first + count);
    selected.segments.push_back(std::move(output));
  }
  for (const auto& event : source.events) {
    if (first > event.value.size() || count > event.value.size() - first ||
        first > event.leftValue.size() || count > event.leftValue.size() - first) {
      return false;
    }
    SVGNumericTrackEvent output = {};
    output.frame = event.frame;
    output.value.assign(event.value.begin() + first, event.value.begin() + first + count);
    output.leftValue.assign(event.leftValue.begin() + first,
                            event.leftValue.begin() + first + count);
    selected.events.push_back(std::move(output));
  }
  *result = std::move(selected);
  return true;
}

static void ScalePreparedNumericTrack(SVGCompiledNumericTrack* track, double factor) {
  for (auto* values : {&track->initialValue, &track->finalValue}) {
    for (auto& value : *values) {
      value *= factor;
    }
  }
  for (auto& segment : track->segments) {
    for (auto& value : segment.startValue) {
      value *= factor;
    }
    for (auto& value : segment.endValue) {
      value *= factor;
    }
  }
  for (auto& event : track->events) {
    for (auto& value : event.value) {
      value *= factor;
    }
    for (auto& value : event.leftValue) {
      value *= factor;
    }
  }
}

static bool EmitPreparedNumeric(SVGAnimationWriter* writer, XMLBuilder& out,
                                const SVGCompiledNumericTrack& track, const char* attribute,
                                const std::string& target, SVGPreparedNumericSerializer serializer,
                                SVGPreparedNumericParser parser, void* context,
                                const char* transformType, bool replace) {
  return track.segments.empty() ||
         (writer != nullptr &&
          writer->WriteCompiledNumericTrack(out, track, attribute, target, serializer, parser,
                                            context, transformType, replace));
}

bool SVGPreparedEmitter::emitCompiledTracks(XMLBuilder& out, const std::string& targetId) {
  const auto& record = *compiledRecord;
  SVGPreparedAttributeContext context = {};
  context.verbs = record.geometryVerbs;
  if (!EmitPreparedNumeric(shapeAnimations, out, record.geometry, "d", targetId,
                           SerializeSVGPreparedPath, ParseSVGPreparedPath, &context, nullptr,
                           true)) {
    return false;
  }
  if (!hostedCompiledTransform) {
    for (size_t index = 0; index < record.transformParts.size(); index++) {
      const auto& part = record.transformParts[index];
      SVGCompiledNumericTrack track = {};
      if (!SelectPreparedComponents(record.transform, part.first, part.count, &track) ||
          !EmitPreparedNumeric(shapeAnimations, out, track, "transform", targetId,
                               SerializeSVGPreparedNumbers, ParseSVGPreparedNumbers, nullptr,
                               part.type.c_str(), index == 0)) {
        return false;
      }
    }
  } else if (hostedCompiledTransformPlan != nullptr &&
             hostedCompiledTransformIds.size() == hostedCompiledTransformPlan->parts.size()) {
    for (size_t index = 0; index < hostedCompiledTransformPlan->parts.size(); index++) {
      const auto& part = hostedCompiledTransformPlan->parts[index];
      SVGCompiledNumericTrack track = {};
      if (!SelectPreparedComponents(hostedCompiledTransformPlan->track, part.first, part.count,
                                    &track) ||
          !EmitPreparedNumeric(shapeAnimations, out, track, "transform",
                               hostedCompiledTransformIds[index], SerializeSVGPreparedNumbers,
                               ParseSVGPreparedNumbers, nullptr, part.type.c_str(), index == 0)) {
        return false;
      }
    }
  }
  const bool stroke = record.originalGeometry && !record.strokeCoverage &&
                      record.prototype.paints.front().style == tgfx::PaintStyle::Stroke;
  const char* paintAttribute = stroke ? "stroke" : "fill";
  const char* shaderAlphaAttribute = stroke ? "stroke-opacity" : "fill-opacity";
  if (!record.paint.segments.empty()) {
    SVGCompiledNumericTrack rgb = {};
    SVGCompiledNumericTrack alpha = {};
    if (!SelectPreparedComponents(record.paint, 0, 3, &rgb) ||
        !SelectPreparedComponents(record.paint, 3, 1, &alpha) ||
        !EmitPreparedNumeric(shapeAnimations, out, rgb, paintAttribute, targetId,
                             SerializeSVGPreparedColor, ParseSVGPreparedColor, nullptr, nullptr,
                             true) ||
        !EmitPreparedNumeric(shapeAnimations, out, alpha, shaderAlphaAttribute, targetId,
                             SerializeSVGPreparedNumbers, ParseSVGPreparedNumbers, nullptr, nullptr,
                             true)) {
      return false;
    }
  }
  SVGCompiledNumericTrack strokeWidth = record.strokeWidth;
  if (alignmentStrokeScale != 1) {
    ScalePreparedNumericTrack(&strokeWidth, alignmentStrokeScale);
  }
  if (!EmitPreparedNumeric(shapeAnimations, out, record.strokeDashOffset, "stroke-dashoffset",
                           targetId, SerializeSVGPreparedNumbers, ParseSVGPreparedNumbers, nullptr,
                           nullptr, true) ||
      !EmitPreparedNumeric(shapeAnimations, out, record.opacity, "opacity", targetId,
                           SerializeSVGPreparedNumbers, ParseSVGPreparedNumbers, nullptr, nullptr,
                           true) ||
      !EmitPreparedNumeric(shapeAnimations, out, strokeWidth, "stroke-width", targetId,
                           SerializeSVGPreparedNumbers, ParseSVGPreparedNumbers, nullptr, nullptr,
                           true)) {
    return false;
  }
  const std::vector<SVGPreparedAttributeTrack>* lists[] = {&record.gradientParams,
                                                           &record.attributes};
  for (const auto* list : lists) {
    for (const auto& attribute : *list) {
      const auto found = compiledOutputIds.find(attribute.outputIdentity);
      const auto& target =
          attribute.outputIdentity.empty()
              ? targetId
              : (found == compiledOutputIds.end() ? attribute.outputIdentity : found->second);
      if (!attribute.outputIdentity.empty() && found == compiledOutputIds.end()) {
        return report("prepared-track-host-missing",
                      "A compiled attribute has no actual emitted output host.", true);
      }
      if (!EmitPreparedNumeric(
              shapeAnimations, out, attribute.track, attribute.attributeName.c_str(), target,
              attribute.serializer, attribute.parser, attribute.context.get(),
              attribute.transformType.empty() ? nullptr : attribute.transformType.c_str(),
              attribute.additiveReplace)) {
        return false;
      }
    }
  }
  return record.visibilityGate.segments.empty() ||
         (shapeAnimations != nullptr &&
          shapeAnimations->WriteCompiledTrack(out, record.visibilityGate, "visibility", targetId));
}

bool SVGPreparedEmitter::attachLeafAnimations(XMLBuilder& out, const SVGPreparedLeafKey& key,
                                              const char* textContent) {
  if (compiledRecord != nullptr) {
    out.closeElementStart();
    const auto target = leaves.empty() ? std::string{} : leaves.back().id;
    if (target.empty() || !emitCompiledTracks(out, target)) {
      report("prepared-track-emission-failed",
             "A prepared output could not emit its validated compiled tracks.", true);
    }
    if (textContent != nullptr && textContent[0] != '\0') {
      out.addTextContent(textContent);
    }
    out.closeElement();
    return true;
  }
  const SVGPreparedLeafOpacityTrack* opacityTrack = nullptr;
  if (leafOpacityTracks != nullptr) {
    auto iter = leafOpacityTracks->find(key);
    if (iter != leafOpacityTracks->end()) {
      opacityTrack = &iter->second;
    }
  }
  SVGPreparedLeafKey transformKey = key;
  transformKey.paintOrdinal = 0;
  transformKey.role = tgfx::VectorPaintSnapshot::Role::Base;
  const SVGPreparedLeafTransformTrack* transformTrack = nullptr;
  if (leafTransformTracks != nullptr) {
    auto iter = leafTransformTracks->find(transformKey);
    if (iter != leafTransformTracks->end()) {
      transformTrack = &iter->second;
    }
  }
  const SVGPreparedLeafPaintTrack* paintTrack = nullptr;
  if (leafPaintTracks != nullptr) {
    auto iter = leafPaintTracks->find(key);
    if (iter != leafPaintTracks->end()) {
      paintTrack = &iter->second;
    }
  }
  if (opacityTrack == nullptr && transformTrack == nullptr && paintTrack == nullptr) {
    return false;
  }
  out.closeElementStart();
  if (opacityTrack != nullptr && !opacityTrack->values.empty() &&
      opacityTrack->keyTimes.size() == opacityTrack->values.size() &&
      opacityTrack->timing.durationSeconds > 0) {
    out.openElement("animate");
    out.addRequiredAttribute("attributeName", "opacity");
    std::string values;
    for (size_t i = 0; i < opacityTrack->values.size(); ++i) {
      if (i > 0) {
        values += ';';
      }
      values += FloatToString(static_cast<float>(opacityTrack->values[i]));
    }
    out.addRequiredAttribute("values", values);
    std::string keyTimes;
    for (size_t i = 0; i < opacityTrack->keyTimes.size(); ++i) {
      if (i > 0) {
        keyTimes += ';';
      }
      keyTimes += FloatToString(static_cast<float>(opacityTrack->keyTimes[i]));
    }
    out.addRequiredAttribute("keyTimes", keyTimes);
    out.addAttribute("calcMode", "linear");
    out.addAttribute("dur",
                     FloatToString(static_cast<float>(opacityTrack->timing.durationSeconds)) + "s");
    if (!opacityTrack->timing.begin.empty()) {
      out.addAttribute("begin", opacityTrack->timing.begin);
    }
    if (opacityTrack->timing.repeatIndefinite) {
      out.addAttribute("repeatCount", "indefinite");
    }
    out.addAttribute("fill", "freeze");
    out.closeElementSelfClosing();
  }
  if (transformTrack != nullptr) {
    if (!emitTransformAnimates(out, *transformTrack)) {
      return false;
    }
  }
  if (paintTrack != nullptr && paintTrack->timing.durationSeconds > 0) {
    std::string keyTimes;
    for (size_t i = 0; i < paintTrack->keyTimes.size(); ++i) {
      if (i > 0) {
        keyTimes += ';';
      }
      keyTimes += FloatToString(static_cast<float>(paintTrack->keyTimes[i]));
    }
    if (paintTrack->hasColor) {
      WriteSampledPaintAnimate(out, paintTrack->stroke ? "stroke" : "fill", paintTrack->colors,
                               keyTimes, paintTrack->timing);
    }
    if (paintTrack->hasAlpha) {
      std::vector<std::string> values = {};
      values.reserve(paintTrack->alphas.size());
      for (double alpha : paintTrack->alphas) {
        values.push_back(FloatToString(static_cast<float>(alpha)));
      }
      WriteSampledPaintAnimate(out, paintTrack->stroke ? "stroke-opacity" : "fill-opacity", values,
                               keyTimes, paintTrack->timing);
    }
    if (paintTrack->hasWidth) {
      std::vector<std::string> values = {};
      values.reserve(paintTrack->strokeWidths.size());
      for (double width : paintTrack->strokeWidths) {
        values.push_back(FloatToString(static_cast<float>(width)));
      }
      WriteSampledPaintAnimate(out, "stroke-width", values, keyTimes, paintTrack->timing);
    }
  }
  if (textContent != nullptr && textContent[0] != '\0') {
    out.addTextContent(textContent);
  }
  out.closeElement();
  return true;
}

bool SVGPreparedEmitter::emitTransformAnimates(XMLBuilder& out,
                                               const SVGPreparedLeafTransformTrack& track) {
  if (track.matrices.empty() || track.keyTimes.size() != track.matrices.size() ||
      track.timing.durationSeconds <= 0) {
    return false;
  }
  if (track.matrixValues) {
    std::string values;
    std::string keyTimes;
    for (size_t i = 0; i < track.matrices.size(); ++i) {
      if (!FiniteMatrix(track.matrices[i])) {
        return false;
      }
      if (i > 0) {
        values += ';';
        keyTimes += ';';
      }
      values += MatrixString(track.matrices[i]);
      keyTimes += FloatToString(static_cast<float>(track.keyTimes[i]));
    }
    out.openElement("animate");
    out.addRequiredAttribute("attributeName", "transform");
    out.addRequiredAttribute("values", values);
    out.addRequiredAttribute("keyTimes", keyTimes);
    out.addAttribute("calcMode", "linear");
    out.addRequiredAttribute("dur",
                             FloatToString(static_cast<float>(track.timing.durationSeconds)) + "s");
    if (!track.timing.begin.empty()) {
      out.addAttribute("begin", track.timing.begin);
    }
    if (track.timing.repeatIndefinite) {
      out.addAttribute("repeatCount", "indefinite");
    }
    out.addAttribute("fill", "freeze");
    out.closeElementSelfClosing();
    return !out.failed();
  }
  std::vector<DecomposedMatrix> decomposed = {};
  decomposed.reserve(track.matrices.size());
  for (const auto& matrix : track.matrices) {
    if (!FiniteMatrix(matrix)) {
      return false;
    }
    auto value =
        DecomposeAffine(matrix.getScaleX(), matrix.getSkewY(), matrix.getSkewX(),
                        matrix.getScaleY(), matrix.getTranslateX(), matrix.getTranslateY());
    if (!decomposed.empty()) {
      constexpr double TwoPi = 6.28318530717958647692;
      double previous = decomposed.back().rotation;
      value.rotation =
          static_cast<float>(previous + std::remainder(value.rotation - previous, TwoPi));
    }
    decomposed.push_back(value);
  }
  std::string keyTimes;
  for (size_t i = 0; i < track.keyTimes.size(); ++i) {
    if (i > 0) {
      keyTimes += ';';
    }
    keyTimes += FloatToString(static_cast<float>(track.keyTimes[i]));
  }
  const char* types[] = {"translate", "rotate", "skewX", "scale"};
  for (size_t part = 0; part < 4; ++part) {
    out.openElement("animateTransform");
    out.addRequiredAttribute("attributeName", "transform");
    out.addRequiredAttribute("type", types[part]);
    out.addAttribute("additive", part == 0 ? "replace" : "sum");
    std::string values;
    for (size_t i = 0; i < decomposed.size(); ++i) {
      if (i > 0) {
        values += ';';
      }
      const auto& value = decomposed[i];
      if (part == 0) {
        values += FloatToString(value.translateX) + " " + FloatToString(value.translateY);
      } else if (part == 1) {
        values += FloatToString(static_cast<float>(value.rotation * 57.2957795130823208768));
      } else if (part == 2) {
        values += FloatToString(static_cast<float>(value.skew * 57.2957795130823208768));
      } else {
        values += FloatToString(value.scaleX) + " " + FloatToString(value.scaleY);
      }
    }
    out.addRequiredAttribute("values", values);
    out.addRequiredAttribute("keyTimes", keyTimes);
    out.addAttribute("calcMode", "linear");
    out.addAttribute("dur", FloatToString(static_cast<float>(track.timing.durationSeconds)) + "s");
    if (!track.timing.begin.empty()) {
      out.addAttribute("begin", track.timing.begin);
    }
    if (track.timing.repeatIndefinite) {
      out.addAttribute("repeatCount", "indefinite");
    }
    out.addAttribute("fill", "freeze");
    out.closeElementSelfClosing();
  }
  return true;
}

void SVGPreparedEmitter::appendP3Style(std::string& style, const char* property,
                                       const PaintValue& value, float alpha) {
  if (value.p3Value.empty()) {
    return;
  }
  style += std::string(property) + ":" + value.value + ";";
  style += std::string(property) + ":" + value.p3Value + ";";
  style += std::string(property) + "-opacity:" + FloatToString(value.alpha * alpha) + ";";
}

void SVGPreparedEmitter::writeStrokeStyleAttributes(XMLBuilder& out,
                                                    const tgfx::LayerPaint& paint) {
  auto width = compiledRecord != nullptr && !compiledRecord->strokeWidth.initialValue.empty()
                   ? static_cast<float>(compiledRecord->strokeWidth.initialValue.front())
                   : paint.stroke.width;
  out.addRequiredAttribute("stroke-width", static_cast<float>(width * alignmentStrokeScale));
  const auto* cap = paint.stroke.cap == tgfx::LineCap::Round    ? "round"
                    : paint.stroke.cap == tgfx::LineCap::Square ? "square"
                                                                : "butt";
  const auto* join = paint.stroke.join == tgfx::LineJoin::Round   ? "round"
                     : paint.stroke.join == tgfx::LineJoin::Bevel ? "bevel"
                                                                  : "miter";
  out.addRequiredAttribute("stroke-linecap", cap);
  out.addRequiredAttribute("stroke-linejoin", join);
  out.addRequiredAttribute("stroke-miterlimit", paint.stroke.miterLimit);
}

void SVGPreparedEmitter::paintAttributes(XMLBuilder& out, const tgfx::LayerPaint& paint,
                                         const PaintValue& value, bool stroke, float alpha) {
  out.addRequiredAttribute(stroke ? "stroke" : "fill", value.value);
  out.addRequiredAttribute(stroke ? "stroke-opacity" : "fill-opacity",
                           std::clamp(value.alpha * alpha, 0.0f, 1.0f));
  std::string style = {};
  if (stroke) {
    out.addRequiredAttribute("fill", "none");
    writeStrokeStyleAttributes(out, paint);
  }
  if (stroke && KeepsDashPattern() && currentPainter != nullptr &&
      currentPainter->nodeType() == NodeType::Stroke) {
    WriteDashAttributes(out, static_cast<const Stroke*>(currentPainter));
  }
  appendP3Style(style, stroke ? "stroke" : "fill", value, alpha);
  if (paint.blendMode != tgfx::BlendMode::SrcOver) {
    const auto* blend = BlendString(paint.blendMode);
    if (blend) {
      if (!style.empty()) {
        style += ';';
      }
      style += std::string("mix-blend-mode:") + blend;
    }
  }
  if (!style.empty()) {
    out.addAttribute("style", style);
  }
}

void SVGPreparedEmitter::combinedPaintAttributes(XMLBuilder& out, const tgfx::LayerPaint& fillPaint,
                                                 const PaintValue& fillValue,
                                                 const tgfx::LayerPaint& strokePaint,
                                                 const PaintValue& strokeValue, float fillAlpha,
                                                 float strokeAlpha) {
  out.addRequiredAttribute("fill", fillValue.value);
  out.addRequiredAttribute("fill-opacity", std::clamp(fillValue.alpha * fillAlpha, 0.0f, 1.0f));
  out.addRequiredAttribute("stroke", strokeValue.value);
  out.addRequiredAttribute("stroke-opacity",
                           std::clamp(strokeValue.alpha * strokeAlpha, 0.0f, 1.0f));
  writeStrokeStyleAttributes(out, strokePaint);
  if (KeepsDashPattern() && currentPainter != nullptr &&
      currentPainter->nodeType() == NodeType::Stroke) {
    WriteDashAttributes(out, static_cast<const Stroke*>(currentPainter));
  }
  std::string style = {};
  appendP3Style(style, "fill", fillValue, fillAlpha);
  appendP3Style(style, "stroke", strokeValue, strokeAlpha);
  if (fillPaint.blendMode != tgfx::BlendMode::SrcOver) {
    const auto* blend = BlendString(fillPaint.blendMode);
    if (blend) {
      if (!style.empty()) {
        style += ';';
      }
      style += std::string("mix-blend-mode:") + blend;
    }
  }
  if (!style.empty()) {
    out.addAttribute("style", style);
  }
}

bool SVGPreparedEmitter::emitAlignmentShape(XMLBuilder& out, const Geometry& geometry,
                                            const char* fill) {
  const auto* source = authoredElement(currentSourceTag);
  if (source != nullptr &&
      (source->nodeType() == NodeType::Rectangle || source->nodeType() == NodeType::Ellipse)) {
    tgfx::Rect rect = {};
    tgfx::Point corner = {};
    bool rounded = false;
    bool matched = false;
    if (source->nodeType() == NodeType::Ellipse) {
      matched = geometry.path.isOval(&rect);
    } else if (geometry.path.isRect(&rect)) {
      matched = true;
    } else {
      tgfx::RRect rrect = {};
      if (geometry.path.isRRect(&rrect) && rrect.type() == tgfx::RRect::Type::Simple) {
        rect = rrect.rect();
        corner = rrect.radii().front();
        rounded = corner.x > 0 || corner.y > 0;
        matched = true;
      }
    }
    if (matched && FiniteRect(rect) && !rect.isEmpty()) {
      bool circle = source->nodeType() == NodeType::Ellipse &&
                    std::fabs(rect.width() - rect.height()) < 1e-6f;
      const char* tag =
          circle ? "circle" : (source->nodeType() == NodeType::Ellipse ? "ellipse" : "rect");
      if (!open(out, tag)) {
        return false;
      }
      if (circle) {
        out.addRequiredAttribute("cx", rect.centerX());
        out.addRequiredAttribute("cy", rect.centerY());
        out.addRequiredAttribute("r", rect.width() / 2);
      } else if (source->nodeType() == NodeType::Ellipse) {
        out.addRequiredAttribute("cx", rect.centerX());
        out.addRequiredAttribute("cy", rect.centerY());
        out.addRequiredAttribute("rx", rect.width() / 2);
        out.addRequiredAttribute("ry", rect.height() / 2);
      } else {
        out.addAttributeIfNonZero("x", rect.left);
        out.addAttributeIfNonZero("y", rect.top);
        out.addRequiredAttribute("width", rect.width());
        out.addRequiredAttribute("height", rect.height());
        if (rounded) {
          out.addRequiredAttribute("rx", corner.x);
          out.addRequiredAttribute("ry", corner.y);
        }
      }
      if (fill != nullptr) {
        out.addRequiredAttribute("fill", fill);
      }
      if (shapeAnimations != nullptr && shapeAnimations->HasShapeGeometryAnimates(source)) {
        out.closeElementStart();
        // The clip/mask keeps the authored outline: the doubled stroke already carries the
        // alignment, so insetting this outline again would shrink the visible band by half.
        if (!shapeAnimations->WriteShapeGeometryAnimates(out, source, nullptr)) {
          return false;
        }
        out.closeElement();
      } else {
        out.closeElementSelfClosing();
      }
      return true;
    }
  }
  std::string data = {};
  if (!serialize(geometry.path, &data) || !open(out, "path")) {
    return false;
  }
  out.addRequiredAttribute("d", data);
  const auto* rule =
      geometry.path.getFillType() == tgfx::PathFillType::EvenOdd ? "evenodd" : "nonzero";
  if (fill != nullptr) {
    out.addRequiredAttribute("fill", fill);
  } else {
    out.addRequiredAttribute("fill-rule", rule);
    out.addRequiredAttribute("clip-rule", rule);
  }
  out.closeElementSelfClosing();
  return true;
}

bool SVGPreparedEmitter::emitAlignmentClip(const Geometry& geometry, std::string* id,
                                           bool* isMask) {
  if (id == nullptr || isMask == nullptr) {
    return false;
  }
  const bool inverse = geometry.alignmentClip.isInverseFillType();
  *isMask = inverse && alignmentPrimitiveHost && currentSourceIsEllipse;
  if (*isMask) {
    // An animated ellipse keeps its element outside the shape: the doubled stroke is masked by a
    // white window with the authored ellipse punched out, matching the authored mask structure.
    tgfx::Rect window = geometry.bounds;
    if (!FiniteRect(window) || window.isEmpty()) {
      return report("prepared-coverage-unbounded",
                    "Inverse geometry requires a finite coverage window.", true);
    }
    *id = nextDefinition("mask");
    if (!open(*defs, "mask")) {
      return false;
    }
    defs->addRequiredAttribute("id", *id);
    defs->addRequiredAttribute("maskUnits", "userSpaceOnUse");
    defs->addRequiredAttribute("x", window.left);
    defs->addRequiredAttribute("y", window.top);
    defs->addRequiredAttribute("width", window.width());
    defs->addRequiredAttribute("height", window.height());
    defs->closeElementStart();
    if (!open(*defs, "rect")) {
      return false;
    }
    defs->addRequiredAttribute("x", window.left);
    defs->addRequiredAttribute("y", window.top);
    defs->addRequiredAttribute("width", window.width());
    defs->addRequiredAttribute("height", window.height());
    defs->addRequiredAttribute("fill", "#FFFFFF");
    defs->closeElementSelfClosing();
    if (!emitAlignmentShape(*defs, geometry, "#000000")) {
      return false;
    }
    defs->closeElement();
    return !failed();
  }
  Geometry clipGeometry = geometry;
  if (inverse) {
    tgfx::Path window = {};
    window.addRect(geometry.bounds);
    window.addPath(clipGeometry.alignmentClip, tgfx::PathOp::Intersect);
    clipGeometry.path = window;
  }
  *id = nextDefinition("clip");
  if (!open(*defs, "clipPath")) {
    return false;
  }
  defs->addRequiredAttribute("id", *id);
  defs->addRequiredAttribute("clipPathUnits", "userSpaceOnUse");
  defs->closeElementStart();
  if (!emitAlignmentShape(*defs, clipGeometry, nullptr)) {
    return false;
  }
  defs->closeElement();
  return !failed();
}

static std::vector<float> BuildDashPattern(const Stroke* stroke) {
  if (stroke == nullptr || stroke->dashes.empty()) {
    return {};
  }
  std::vector<float> pattern = stroke->dashes;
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

// Emits the authored dash pattern and phase. A path host carries the runtime contour, so its
// phase needs no correction; `dashPhaseLead` is only used by compiled primitives whose primitive
// host cannot express the runtime start.
static void WriteDashAttributes(XMLBuilder& out, const Stroke* stroke, double dashPhaseLead) {
  auto dashes = BuildDashPattern(stroke);
  if (dashes.empty()) {
    return;
  }
  std::string pattern = {};
  double period = 0.0;
  for (size_t i = 0; i < dashes.size(); i++) {
    if (i > 0) {
      pattern += ',';
    }
    pattern += FloatToString(dashes[i]);
    period += dashes[i];
  }
  out.addAttribute("stroke-dasharray", pattern);
  double offset = static_cast<double>(stroke->dashOffset) - dashPhaseLead;
  if (dashPhaseLead != 0.0 && std::isfinite(period) && period > 0.0) {
    // Keep the emitted number small without changing the rendered phase.
    offset = std::fmod(offset, period);
    if (offset > period * 0.5) {
      offset -= period;
    } else if (offset < -period * 0.5) {
      offset += period;
    }
  }
  if (offset != 0.0) {
    out.addAttribute("stroke-dashoffset", FloatToString(static_cast<float>(offset)));
  }
}

// Writes a closed primitive contour in the exact order the runtime builds it: a Rectangle starts
// at the top-right tangent (addRoundRect startIndex=2) and an Ellipse at 12 o'clock, both running
// clockwise unless reversed. An SVG <rect>/<circle>/<ellipse> host starts at the top-left tangent
// or at a different clock position, so a kept dash pattern would stay phase-shifted between the
// two starts on a closed contour; a <path> host keeps the runtime start and direction instead, and
// the browser's dash phase matches the runtime without any stroke-dashoffset compensation.
static void AppendDashPathPoint(std::string* path, float x, float y) {
  path->append(FloatToString(x));
  path->push_back(' ');
  path->append(FloatToString(y));
}

static void AppendDashPathArc(std::string* path, float radiusX, float radiusY, float x, float y,
                              bool clockwise) {
  path->append("A");
  path->append(FloatToString(radiusX));
  path->push_back(' ');
  path->append(FloatToString(radiusY));
  path->append(clockwise ? " 0 0 1 " : " 0 0 0 ");
  AppendDashPathPoint(path, x, y);
}

static std::string BuildPrimitiveDashPath(NodeType type, const tgfx::Rect& rect, bool rounded,
                                          const tgfx::Point& corner, bool reversed) {
  std::string path = "M";
  if (type == NodeType::Ellipse) {
    float radiusX = rect.width() * 0.5f;
    float radiusY = rect.height() * 0.5f;
    float centerX = rect.centerX();
    float centerY = rect.centerY();
    bool clockwise = !reversed;
    AppendDashPathPoint(&path, centerX, rect.top);
    if (clockwise) {
      AppendDashPathArc(&path, radiusX, radiusY, centerX + radiusX, centerY, true);
      AppendDashPathArc(&path, radiusX, radiusY, centerX, rect.bottom, true);
      AppendDashPathArc(&path, radiusX, radiusY, centerX - radiusX, centerY, true);
    } else {
      AppendDashPathArc(&path, radiusX, radiusY, centerX - radiusX, centerY, false);
      AppendDashPathArc(&path, radiusX, radiusY, centerX, rect.bottom, false);
      AppendDashPathArc(&path, radiusX, radiusY, centerX + radiusX, centerY, false);
    }
    AppendDashPathArc(&path, radiusX, radiusY, centerX, rect.top, clockwise);
    path += "Z";
    return path;
  }
  float left = rect.left;
  float top = rect.top;
  float right = rect.right;
  float bottom = rect.bottom;
  if (!rounded || corner.x <= 0 || corner.y <= 0) {
    // addRect starts at the top-right corner for either direction.
    AppendDashPathPoint(&path, right, top);
    path += "L";
    if (reversed) {
      AppendDashPathPoint(&path, left, top);
      path += "L";
      AppendDashPathPoint(&path, left, bottom);
      path += "L";
      AppendDashPathPoint(&path, right, bottom);
    } else {
      AppendDashPathPoint(&path, right, bottom);
      path += "L";
      AppendDashPathPoint(&path, left, bottom);
      path += "L";
      AppendDashPathPoint(&path, left, top);
    }
    path += "Z";
    return path;
  }
  float radiusX = corner.x;
  float radiusY = corner.y;
  AppendDashPathPoint(&path, right, top + radiusY);
  if (reversed) {
    AppendDashPathArc(&path, radiusX, radiusY, right - radiusX, top, false);
    path += "L";
    AppendDashPathPoint(&path, left + radiusX, top);
    AppendDashPathArc(&path, radiusX, radiusY, left, top + radiusY, false);
    path += "L";
    AppendDashPathPoint(&path, left, bottom - radiusY);
    AppendDashPathArc(&path, radiusX, radiusY, left + radiusX, bottom, false);
    path += "L";
    AppendDashPathPoint(&path, right - radiusX, bottom);
    AppendDashPathArc(&path, radiusX, radiusY, right, bottom - radiusY, false);
    path += "L";
    AppendDashPathPoint(&path, right, top + radiusY);
  } else {
    path += "L";
    AppendDashPathPoint(&path, right, bottom - radiusY);
    AppendDashPathArc(&path, radiusX, radiusY, right - radiusX, bottom, true);
    path += "L";
    AppendDashPathPoint(&path, left + radiusX, bottom);
    AppendDashPathArc(&path, radiusX, radiusY, left, bottom - radiusY, true);
    path += "L";
    AppendDashPathPoint(&path, left, top + radiusY);
    AppendDashPathArc(&path, radiusX, radiusY, left + radiusX, top, true);
    path += "L";
    AppendDashPathPoint(&path, right - radiusX, top);
    AppendDashPathArc(&path, radiusX, radiusY, right, top + radiusY, true);
  }
  path += "Z";
  return path;
}

static std::string DisplayP3ColorString(const tgfx::Color& color) {
  return "color(display-p3 " + FloatToString(color.red) + " " + FloatToString(color.green) + " " +
         FloatToString(color.blue) + ")";
}

const Text* SVGPreparedEmitter::authoredText(const void* tag) const {
  auto* element = authoredElement(tag);
  if (element == nullptr || element->nodeType() != NodeType::Text) {
    return nullptr;
  }
  return static_cast<const Text*>(element);
}

const Element* SVGPreparedEmitter::authoredElement(const void* tag) const {
  if (tag == nullptr || authoredSources == nullptr ||
      authoredSources->count(static_cast<const Node*>(tag)) == 0) {
    return nullptr;
  }
  return static_cast<const Element*>(tag);
}

bool SVGPreparedEmitter::hasPainterAnimates(bool stroked) const {
  if (compiledRecord != nullptr || shapeAnimations == nullptr) {
    return false;
  }
  const auto type = currentPainter == nullptr ? NodeType::Layer : currentPainter->nodeType();
  if (stroked) {
    return type == NodeType::Stroke &&
           shapeAnimations->HasPainterAnimates(nullptr, static_cast<const Stroke*>(currentPainter));
  }
  return type == NodeType::Fill &&
         shapeAnimations->HasPainterAnimates(static_cast<const Fill*>(currentPainter), nullptr);
}

const Repeater* SVGPreparedEmitter::copyRepeater(const tgfx::VectorDrawOp& op) const {
  for (const auto& copy : op.copyProvenance) {
    auto* element = authoredElement(copy.sourceTag);
    if (element != nullptr && element->nodeType() == NodeType::Repeater) {
      return static_cast<const Repeater*>(element);
    }
  }
  return nullptr;
}

bool SVGPreparedEmitter::hasCopyAlphaAnimates(const tgfx::VectorDrawOp& op) const {
  if (compiledRecord != nullptr || shapeAnimations == nullptr) {
    return false;
  }
  const auto* repeater = copyRepeater(op);
  return repeater != nullptr && shapeAnimations->HasRepeaterCopiesAnimates(repeater);
}

bool SVGPreparedEmitter::writeCopyAlphaAnimates(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                                bool stroked, float alpha) {
  const auto* repeater = copyRepeater(op);
  if (repeater == nullptr || shapeAnimations == nullptr) {
    return false;
  }
  for (const auto& copy : op.copyProvenance) {
    if (copy.sourceTag != repeater) {
      continue;
    }
    return shapeAnimations->WriteRepeaterCopyOpacityAnimates(
        out, repeater, copy.copyIndex, stroked ? 0.0f : alpha, stroked ? alpha : 0.0f, !stroked,
        stroked);
  }
  return false;
}

static bool HasShapeModifierScope(const std::vector<Element*>& elements) {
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

bool SVGPreparedEmitter::needsModifierRebake(const Element* source) const {
  if (shapeAnimations == nullptr || source == nullptr) {
    return false;
  }
  const auto* layer = currentLayer();
  if (layer == nullptr || layer->source == nullptr) {
    return false;
  }
  const auto& scope = layer->source->contents;
  if (!HasShapeModifierScope(scope)) {
    return false;
  }
  if (shapeAnimations->HasAnimatedModifierScope(scope)) {
    return true;
  }
  if (source->nodeType() == NodeType::MergePath) {
    for (const auto* element : scope) {
      if (element == nullptr) {
        continue;
      }
      auto type = element->nodeType();
      if ((type == NodeType::Rectangle || type == NodeType::Ellipse) &&
          shapeAnimations->HasShapeGeometryAnimates(element)) {
        return true;
      }
      if (type == NodeType::Path && shapeAnimations->HasPathPointAnimates(element)) {
        return true;
      }
      if (type == NodeType::Polystar && shapeAnimations->HasPolystarDataAnimates(element)) {
        return true;
      }
    }
  }
  switch (source->nodeType()) {
    case NodeType::Rectangle:
    case NodeType::Ellipse:
      return shapeAnimations->HasShapeGeometryAnimates(source);
    case NodeType::Path:
      return shapeAnimations->HasPathPointAnimates(source);
    case NodeType::Polystar:
      return shapeAnimations->HasPolystarDataAnimates(source);
    default:
      return false;
  }
}

bool SVGPreparedEmitter::hasBakedDataAnimates(const Element* source,
                                              SVGSampledDataTrack* track) const {
  if (!needsModifierRebake(source)) {
    return false;
  }
  const auto* layer = currentLayer();
  bool built = layer != nullptr && layer->source != nullptr &&
               shapeAnimations->BuildPreparedShapeDataTrack(source, layer->source->contents,
                                                            modifierResolver, track);
  return built;
}

bool SVGPreparedEmitter::hasDataAnimates(const Element* source) const {
  if (compiledRecord != nullptr || shapeAnimations == nullptr || source == nullptr) {
    return false;
  }
  if (source->nodeType() == NodeType::Path) {
    return shapeAnimations->HasPathPointAnimates(source);
  }
  if (source->nodeType() == NodeType::Polystar) {
    return shapeAnimations->HasPolystarDataAnimates(source);
  }
  return false;
}

bool SVGPreparedEmitter::writeDataAnimates(XMLBuilder& out, const Element* source) {
  if (shapeAnimations == nullptr || source == nullptr) {
    return false;
  }
  if (source->nodeType() == NodeType::Path) {
    const auto* path = static_cast<const Path*>(source);
    return shapeAnimations->WritePathDataAnimates(out, source, path->renderPosition(),
                                                  path->renderScale());
  }
  return shapeAnimations->WritePolystarDataAnimates(out, source);
}

bool SVGPreparedEmitter::writePainterAnimates(XMLBuilder& out, bool stroked, float alpha) {
  const auto type = currentPainter == nullptr ? NodeType::Layer : currentPainter->nodeType();
  if (stroked) {
    return type == NodeType::Stroke &&
           shapeAnimations->WritePainterAnimates(out, nullptr,
                                                 static_cast<const Stroke*>(currentPainter), alpha);
  }
  return type == NodeType::Fill &&
         shapeAnimations->WritePainterAnimates(out, static_cast<const Fill*>(currentPainter),
                                               nullptr, alpha);
}

bool SVGPreparedEmitter::KeepsDashPattern() const {
  if (currentPainter == nullptr || currentPainter->nodeType() != NodeType::Stroke) {
    return false;
  }
  const auto* stroke = static_cast<const Stroke*>(currentPainter);
  return !stroke->dashAdaptive;
}

static bool CompiledAttributeVaries(const SVGPreparedCompiledRecord& record, const char* name) {
  for (const auto& attribute : record.attributes) {
    if (attribute.attributeName != name) {
      continue;
    }
    const auto& track = attribute.track;
    if (track.initialValue != track.finalValue || !track.events.empty()) {
      return true;
    }
    for (const auto& segment : track.segments) {
      if (segment.startValue != segment.endValue) {
        return true;
      }
    }
  }
  return false;
}

bool SVGPreparedEmitter::prepareLeafGroupTransformHosts(XMLBuilder& out,
                                                        const tgfx::Matrix& placement,
                                                        SVGTransformTrackPlan* plan,
                                                        std::vector<std::string>* hostIds,
                                                        bool* hosted) {
  if (plan == nullptr || hostIds == nullptr || hosted == nullptr) {
    return false;
  }
  *hosted = false;
  hostIds->clear();
  if (groupTransformSteps == nullptr || groupTransformSteps->empty() ||
      shapeAnimations == nullptr) {
    return true;
  }
  if (!shapeAnimations->BuildElementTransformPlan(groupTransformSteps->data(),
                                                  groupTransformSteps->size(),
                                                  ToPAGXMatrix(placement), plan)) {
    return false;
  }
  if (plan->parts.empty()) {
    return true;
  }
  for (size_t i = 0; i < plan->parts.size(); ++i) {
    hostIds->push_back(nextDefinition("transformHost"));
  }
  auto effectiveTransform = baseTransform * placement;
  std::string base =
      effectiveTransform.isIdentity() ? std::string() : MatrixString(effectiveTransform);
  if (!shapeAnimations->OpenTransformHostElements(out, *plan, base, *hostIds)) {
    hostIds->clear();
    return false;
  }
  *hosted = true;
  return true;
}

bool SVGPreparedEmitter::emitPrimitive(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                       size_t paintIndex, size_t glyphIndex,
                                       const Geometry& geometry, const PaintValue& value,
                                       float alpha, const tgfx::Matrix& placement, bool* emitted) {
  *emitted = false;
  if (compiledRecord != nullptr && !compiledRecord->geometry.segments.empty()) {
    return true;
  }
  const auto* source = authoredElement(op.sourceTag);
  if (source == nullptr) {
    return true;
  }
  if (primitiveExclusions != nullptr && primitiveExclusions->count(op.sourceTag) != 0 &&
      (shapeAnimations == nullptr || !shapeAnimations->HasShapeGeometryAnimates(source))) {
    return true;
  }
  if (needsModifierRebake(source)) {
    return true;
  }
  for (const auto& dependency : op.dependencies) {
    bool implicitRound =
        dependency.kind == tgfx::VectorGeometryDependency::Kind::RoundCorner &&
        (source->nodeType() == NodeType::Rectangle || source->nodeType() == NodeType::Ellipse);
    if (dependency.kind != tgfx::VectorGeometryDependency::Kind::GroupTransform &&
        dependency.kind != tgfx::VectorGeometryDependency::Kind::Repeater && !implicitRound) {
      return true;
    }
  }
  // A repeater copy keeps its primitive host: the prepared matrix already carries the copy
  // transform, and copyProvenance preserves the authored copyOrder for the emitted element.
  auto type = source->nodeType();
  if (type != NodeType::Rectangle && type != NodeType::Ellipse) {
    return true;
  }
  tgfx::Rect rect = {};
  tgfx::Point corner = {};
  bool rounded = false;
  if (type == NodeType::Ellipse) {
    if (!geometry.path.isOval(&rect)) {
      return true;
    }
  } else if (geometry.path.isRect(&rect)) {
  } else {
    tgfx::RRect rrect = {};
    if (!geometry.path.isRRect(&rrect) || rrect.type() != tgfx::RRect::Type::Simple) {
      return true;
    }
    rect = rrect.rect();
    corner = rrect.radii().front();
    rounded = corner.x > 0 || corner.y > 0;
  }
  if (!FiniteRect(rect) || rect.isEmpty()) {
    return true;
  }
  std::string clipId = {};
  bool clipIsMask = false;
  if (geometry.needsAlignmentClip && !emitAlignmentClip(geometry, &clipId, &clipIsMask)) {
    return false;
  }
  // Compiled ellipse channels are emitted as rx/ry, which an ellipse host accepts and a circle
  // silently ignores; keep the circle form only while both radii stay constant.
  bool varyingRadii =
      compiledRecord != nullptr && (CompiledAttributeVaries(*compiledRecord, "rx") ||
                                    CompiledAttributeVaries(*compiledRecord, "ry"));
  bool circle =
      type == NodeType::Ellipse && !varyingRadii && std::fabs(rect.width() - rect.height()) < 1e-6f;
  // A kept dash pattern is authored against the tgfx contour: the runtime starts a Rectangle at
  // the top-right tangent (addRRect startIndex=2) and an Ellipse at 12 o'clock, while an SVG
  // <rect>/<circle>/<ellipse> host starts elsewhere. A closed contour cannot absorb that start
  // difference: a static stroke-dashoffset still leaves the arc between the two starts one period
  // remainder out of phase, which is visible on the long top edges. A static dash primitive is
  // therefore hosted by a <path> carrying the runtime contour, so the browser lays out the dash
  // pattern exactly where the runtime does. Compiled primitives keep their primitive host because
  // their geometry channels are animated as primitive attributes and fall back to the best-effort
  // phase shift below.
  const Stroke* dashStroke = nullptr;
  double dashPhaseLead = 0.0;
  bool adjustDashPhase = false;
  bool pathDashHost = false;
  std::string dashPath = {};
  bool animatedGeometry = false;
  if (compiledRecord != nullptr) {
    animatedGeometry = CompiledAttributeVaries(*compiledRecord, "width") ||
                       CompiledAttributeVaries(*compiledRecord, "height") ||
                       CompiledAttributeVaries(*compiledRecord, "rx") ||
                       CompiledAttributeVaries(*compiledRecord, "ry");
  } else if (shapeAnimations != nullptr) {
    animatedGeometry = shapeAnimations->HasShapeGeometryAnimates(source);
  }
  if (op.paints[paintIndex].style == tgfx::PaintStyle::Stroke && KeepsDashPattern()) {
    dashStroke = static_cast<const Stroke*>(currentPainter);
  }
  if (dashStroke != nullptr && !animatedGeometry && !varyingRadii &&
      !BuildDashPattern(dashStroke).empty()) {
    bool dashPhaseAnimated =
        compiledRecord != nullptr && !compiledRecord->strokeDashOffset.segments.empty();
    if (!dashPhaseAnimated && shapeAnimations != nullptr) {
      dashPhaseAnimated = shapeAnimations->HasPainterAnimates(nullptr, dashStroke);
    }
    if (!dashPhaseAnimated) {
      if (compiledRecord == nullptr && geometry.svgStroke) {
        bool reversed = type == NodeType::Rectangle
                            ? static_cast<const Rectangle*>(source)->reversed
                            : static_cast<const Ellipse*>(source)->reversed;
        dashPath = BuildPrimitiveDashPath(type, rect, rounded, corner, reversed);
        pathDashHost = !dashPath.empty();
      }
      if (!pathDashHost) {
        constexpr double Pi = 3.14159265358979323846;
        if (type == NodeType::Rectangle) {
          const auto* rectangle = static_cast<const Rectangle*>(source);
          bool uniformCorner = !rounded || std::fabs(corner.x - corner.y) < 1e-6f;
          if (!rectangle->reversed && uniformCorner) {
            // The SVG start is the top-left tangent; the top arc to the tgfx top-right start is
            // always shorter than the rest of the contour, so it carries the seam remainder.
            double radius = rounded ? static_cast<double>(corner.x) : 0.0;
            dashPhaseLead = static_cast<double>(rect.width()) - radius * (2.0 - Pi * 0.5);
            adjustDashPhase = true;
          }
        } else {
          const auto* ellipse = static_cast<const Ellipse*>(source);
          double radiusX = static_cast<double>(rect.width()) * 0.5;
          double radiusY = static_cast<double>(rect.height()) * 0.5;
          if (!ellipse->reversed && radiusX > 0.0 && radiusY > 0.0) {
            // Same Ramanujan approximation the SVG importer uses for its ellipse phase correction.
            double sum = radiusX + radiusY;
            double h = (radiusX - radiusY) * (radiusX - radiusY) / (sum * sum);
            double perimeter = Pi * sum * (1.0 + 3.0 * h / (10.0 + std::sqrt(4.0 - 3.0 * h)));
            // The SVG start at 3 o'clock is three quarters of a turn after tgfx's 12 o'clock
            // start; lead a negative quarter turn so the longer three-quarter arc matches and the
            // shorter 12-to-3 o'clock arc carries the seam remainder.
            dashPhaseLead = -perimeter * 0.25;
            adjustDashPhase = true;
          }
        }
      }
    }
  }
  const char* tag = pathDashHost
                        ? "path"
                        : (circle ? "circle" : (type == NodeType::Ellipse ? "ellipse" : "rect"));
  const bool groupAnimated = compiledRecord == nullptr && groupTransformSteps != nullptr &&
                             !groupTransformSteps->empty() && shapeAnimations != nullptr;
  SVGTransformTrackPlan groupPlan = {};
  std::vector<std::string> groupHostIds = {};
  bool groupHosted = false;
  if (groupAnimated &&
      !prepareLeafGroupTransformHosts(out, placement, &groupPlan, &groupHostIds, &groupHosted)) {
    return false;
  }
  size_t groupHosts = groupHostIds.size();
  if (!open(out, tag)) {
    return false;
  }
  suppressLeafTransform = groupHosted;
  leafAttributes(out, op, paintIndex, glyphIndex, op.matrix);
  suppressLeafTransform = false;
  if (pathDashHost) {
    out.addRequiredAttribute("d", dashPath);
  } else if (circle) {
    out.addRequiredAttribute("cx", rect.centerX());
    out.addRequiredAttribute("cy", rect.centerY());
    out.addRequiredAttribute("r", rect.width() / 2);
  } else if (type == NodeType::Ellipse) {
    out.addRequiredAttribute("cx", rect.centerX());
    out.addRequiredAttribute("cy", rect.centerY());
    out.addRequiredAttribute("rx", rect.width() / 2);
    out.addRequiredAttribute("ry", rect.height() / 2);
  } else {
    out.addAttributeIfNonZero("x", rect.left);
    out.addAttributeIfNonZero("y", rect.top);
    out.addRequiredAttribute("width", rect.width());
    out.addRequiredAttribute("height", rect.height());
    if (rounded) {
      out.addRequiredAttribute("rx", corner.x);
      out.addRequiredAttribute("ry", corner.y);
    }
  }
  if (!clipId.empty()) {
    out.addRequiredAttribute(clipIsMask ? "mask" : "clip-path", "url(#" + clipId + ")");
  }
  auto emittedPaint = op.paints[paintIndex];
  const Element* painter = currentPainter;
  if (adjustDashPhase) {
    // paintAttributes emits the authored phase, which is only correct for a path host. Suppress it
    // and write the primitive-host phase below.
    currentPainter = nullptr;
  }
  paintAttributes(out, emittedPaint, value, geometry.svgStroke, alpha);
  currentPainter = painter;
  if (adjustDashPhase) {
    WriteDashAttributes(out, dashStroke, dashPhaseLead);
  }
  if (clipPathContent && geometry.path.getFillType() == tgfx::PathFillType::EvenOdd) {
    out.addRequiredAttribute("clip-rule", "evenodd");
  }
  const bool stroked = emittedPaint.style == tgfx::PaintStyle::Stroke;
  bool hasShapeAnimation = compiledRecord == nullptr && shapeAnimations != nullptr &&
                           shapeAnimations->HasShapeGeometryAnimates(source);
  bool hasPainterAnimation = hasPainterAnimates(stroked);
  const bool hasCopyAnimation = hasCopyAlphaAnimates(op);
  if (hasCopyAnimation && hasPainterAnimation) {
    for (size_t i = 0; i < groupHosts; ++i) {
      out.closeElement();
    }
    return report("repeater-copies",
                  "animated painters inside an animated Repeater copy are not supported.", true);
  }
  const bool groupHasAnimation = groupAnimated && !groupPlan.parts.empty();
  if (compiledRecord != nullptr) {
    attachLeafAnimations(out, lastLeafKey);
  } else if (!hasShapeAnimation && !hasPainterAnimation && !hasCopyAnimation &&
             !groupHasAnimation) {
    out.closeElementSelfClosing();
  } else {
    out.closeElementStart();
    bool groupWritten = true;
    if (groupHasAnimation) {
      groupWritten = groupHosted
                         ? shapeAnimations->WriteTransformHostAnimates(out, groupPlan, groupHostIds)
                         : shapeAnimations->WriteElementTransformPlan(out, groupPlan);
    }
    if (!groupWritten) {
      for (size_t i = 0; i < groupHosts; ++i) {
        out.closeElement();
      }
      return false;
    }
    if (hasShapeAnimation &&
        !shapeAnimations->WriteShapeGeometryAnimates(
            out, source, stroked ? static_cast<const Stroke*>(currentPainter) : nullptr)) {
      for (size_t i = 0; i < groupHosts; ++i) {
        out.closeElement();
      }
      return false;
    }
    if (hasPainterAnimation && !writePainterAnimates(out, stroked, alpha)) {
      for (size_t i = 0; i < groupHosts; ++i) {
        out.closeElement();
      }
      return false;
    }
    if (hasCopyAnimation && !writeCopyAlphaAnimates(out, op, stroked, alpha)) {
      for (size_t i = 0; i < groupHosts; ++i) {
        out.closeElement();
      }
      return false;
    }
    out.closeElement();
  }
  for (size_t i = 0; i < groupHosts; ++i) {
    out.closeElement();
  }
  *emitted = true;
  return checkOutput(out);
}

static bool IsSingularMatrix(const tgfx::Matrix& matrix) {
  return matrix.getScaleX() * matrix.getScaleY() - matrix.getSkewX() * matrix.getSkewY() == 0;
}

bool SVGPreparedEmitter::emitSingularLeaf(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                          size_t paintIndex, size_t glyphIndex,
                                          const Geometry& geometry, const PaintValue& value,
                                          float alpha, const tgfx::Matrix& placement) {
  // A singular placement collapses coverage to nothing, but the authored element still exists.
  // Keep its paint and the singular transform so the output mirrors the source tree.
  std::string path = {};
  if (!serialize(geometry.path, &path) || path.empty() || !open(out, "path")) {
    return true;
  }
  leafAttributes(out, op, paintIndex, glyphIndex, placement);
  out.addRequiredAttribute("d", path);
  out.addRequiredAttribute("fill-rule", geometry.path.getFillType() == tgfx::PathFillType::EvenOdd
                                            ? "evenodd"
                                            : "nonzero");
  const bool stroked = op.paints[paintIndex].style == tgfx::PaintStyle::Stroke;
  paintAttributes(out, op.paints[paintIndex], value, stroked, alpha);
  out.closeElementSelfClosing();
  return checkOutput(out);
}

bool SVGPreparedEmitter::emitPath(XMLBuilder& out, const tgfx::VectorDrawOp& op, size_t paintIndex,
                                  size_t glyphIndex, const Geometry& geometry,
                                  const PaintValue& value, float alpha,
                                  const tgfx::Matrix& placement) {
  if (geometry.coverage.isEmpty() || value.empty) {
    if (!value.empty && IsSingularMatrix(placement)) {
      return emitSingularLeaf(out, op, paintIndex, glyphIndex, geometry, value, alpha, placement);
    }
    return true;
  }
  if (value.bake) {
    return emitBake(out, op, paintIndex, glyphIndex, geometry, alpha);
  }
  bool primitive = false;
  if (!emitPrimitive(out, op, paintIndex, glyphIndex, geometry, value, alpha, placement,
                     &primitive)) {
    return false;
  }
  if (primitive) {
    return true;
  }
  std::string clipId = {};
  bool clipIsMask = false;
  if (geometry.needsAlignmentClip && !emitAlignmentClip(geometry, &clipId, &clipIsMask)) {
    return false;
  }
  std::string path = {};
  if (compiledRecord != nullptr && !compiledRecord->geometry.initialValue.empty()) {
    SVGPreparedAttributeContext context = {};
    context.verbs = compiledRecord->geometryVerbs;
    if (!SerializeSVGPreparedPath(compiledRecord->geometry.initialValue, &path, &context)) {
      return report("prepared-geometry-initial-invalid",
                    "A compiled path must carry its real serialized initial geometry.", true);
    }
  } else if (!serialize(geometry.path, &path)) {
    return false;
  }
  const bool groupAnimated =
      groupTransformSteps != nullptr && !groupTransformSteps->empty() && shapeAnimations != nullptr;
  SVGTransformTrackPlan groupPlan = {};
  std::vector<std::string> groupHostIds = {};
  bool groupHosted = false;
  if (groupAnimated &&
      !prepareLeafGroupTransformHosts(out, placement, &groupPlan, &groupHostIds, &groupHosted)) {
    return false;
  }
  size_t groupHosts = groupHostIds.size();
  if (!open(out, "path")) {
    return false;
  }
  suppressLeafTransform = groupHosted;
  leafAttributes(out, op, paintIndex, glyphIndex, placement);
  suppressLeafTransform = false;
  const auto* source = authoredElement(op.sourceTag);
  out.addRequiredAttribute("d", path);
  out.addRequiredAttribute("fill-rule", geometry.path.getFillType() == tgfx::PathFillType::EvenOdd
                                            ? "evenodd"
                                            : "nonzero");
  if (clipPathContent) {
    out.addRequiredAttribute("clip-rule", geometry.path.getFillType() == tgfx::PathFillType::EvenOdd
                                              ? "evenodd"
                                              : "nonzero");
  }
  auto emittedPaint = op.paints[paintIndex];
  if (geometry.needsAlignmentClip) {
    out.addRequiredAttribute(clipIsMask ? "mask" : "clip-path", "url(#" + clipId + ")");
  }
  paintAttributes(out, emittedPaint, value, geometry.svgStroke, alpha);
  const bool stroked = emittedPaint.style == tgfx::PaintStyle::Stroke;
  SVGSampledDataTrack bakedTrack = {};
  const bool bakedAnimated = hasBakedDataAnimates(source, &bakedTrack);
  const bool dataAnimated = !bakedAnimated && hasDataAnimates(source);
  const bool copyAnimated = hasCopyAlphaAnimates(op);
  if (copyAnimated && hasPainterAnimates(stroked)) {
    for (size_t i = 0; i < groupHosts; ++i) {
      out.closeElement();
    }
    return report("repeater-copies",
                  "animated painters inside an animated Repeater copy are not supported.", true);
  }
  const bool groupHasAnimation = groupAnimated && !groupPlan.parts.empty();
  if (groupHasAnimation || !attachLeafAnimations(out, lastLeafKey)) {
    if (!hasPainterAnimates(stroked) && !bakedAnimated && !dataAnimated && !copyAnimated &&
        !groupHasAnimation) {
      out.closeElementSelfClosing();
    } else {
      out.closeElementStart();
      bool groupWritten = true;
      if (groupHasAnimation) {
        groupWritten =
            groupHosted ? shapeAnimations->WriteTransformHostAnimates(out, groupPlan, groupHostIds)
                        : shapeAnimations->WriteElementTransformPlan(out, groupPlan);
      }
      if (!groupWritten) {
        for (size_t i = 0; i < groupHosts; ++i) {
          out.closeElement();
        }
        return false;
      }
      if (bakedAnimated && !shapeAnimations->WriteSampledDataAnimates(out, bakedTrack)) {
        for (size_t i = 0; i < groupHosts; ++i) {
          out.closeElement();
        }
        return false;
      }
      if (dataAnimated && !writeDataAnimates(out, source)) {
        for (size_t i = 0; i < groupHosts; ++i) {
          out.closeElement();
        }
        return false;
      }
      if (hasPainterAnimates(stroked) && !writePainterAnimates(out, stroked, alpha)) {
        for (size_t i = 0; i < groupHosts; ++i) {
          out.closeElement();
        }
        return false;
      }
      if (copyAnimated && !writeCopyAlphaAnimates(out, op, stroked, alpha)) {
        for (size_t i = 0; i < groupHosts; ++i) {
          out.closeElement();
        }
        return false;
      }
      out.closeElement();
    }
  }
  for (size_t i = 0; i < groupHosts; ++i) {
    out.closeElement();
  }
  return checkOutput(out);
}

bool SVGPreparedEmitter::emitBake(XMLBuilder& out, const tgfx::VectorDrawOp& op, size_t paintIndex,
                                  size_t glyphIndex, const Geometry& geometry, float alpha) {
  if (options.staticPolicy == SVGStaticExportPolicy::VectorOnly) {
    return report("unsupported-feature",
                  "This prepared paint requires a new effect bitmap under VectorOnly.", true);
  }
  const auto& paint = op.paints[paintIndex];
  if (paint.shader == nullptr) {
    if (options.staticPolicy == SVGStaticExportPolicy::BestEffort) {
      reportDropped("prepared-shader-missing",
                    "Prepared bake has no retained shader and the paint is dropped.",
                    currentPainter);
      return true;
    }
    return report("prepared-shader-missing", "Prepared bake requires its actual retained shader.",
                  true);
  }
  if (!std::isfinite(options.rasterScale) || options.rasterScale <= 0 || options.rasterScale > 4) {
    return report("prepared-raster-scale", "Prepared bake pixel scale is outside its fixed range.",
                  true);
  }
  auto bounds = geometry.bounds;
  if (bounds.isEmpty() || (!coverageBounds.isEmpty() && !bounds.intersect(coverageBounds))) {
    return true;
  }
  auto pixelScale = options.rasterScale * resolutionScale;
  auto widthValue = std::ceil(static_cast<double>(bounds.width()) * pixelScale);
  auto heightValue = std::ceil(static_cast<double>(bounds.height()) * pixelScale);
  if (!std::isfinite(widthValue) || !std::isfinite(heightValue) || widthValue <= 0 ||
      heightValue <= 0 || widthValue > std::numeric_limits<int>::max() ||
      heightValue > std::numeric_limits<int>::max()) {
    return report("prepared-bake-dimensions", "Prepared bake dimensions cannot be represented.",
                  true);
  }
  auto width = static_cast<int>(widthValue);
  auto height = static_cast<int>(heightValue);
  ImageResourceLimits limits = {};
  if (!reserveImage(width, height, &limits)) {
    return false;
  }
  const size_t rasterPixels = static_cast<size_t>(width) * static_cast<size_t>(height);
  auto* context = gpu ? gpu->lockContext() : nullptr;
  if (!context) {
    // BestEffort may lose just this bitmap; without a locked GPU context the web exporter must not
    // fail the whole draw. PreserveAppearance still rejects because the appearance cannot be kept.
    budget->release(SVGBudgetKind::RasterPixels, rasterPixels);
    if (options.staticPolicy == SVGStaticExportPolicy::BestEffort) {
      reportDropped("prepared-bake-context",
                    "Prepared bake requires a compatible GPU context and the paint is dropped.",
                    currentPainter);
      return true;
    }
    return report("prepared-bake-context", "Prepared bake requires a compatible GPU context.",
                  true);
  }
  // A baked image pattern must keep its source color space, otherwise the emitted PNG loses P3.
  std::shared_ptr<tgfx::ColorSpace> bakeColorSpace = nullptr;
  if (paintIndex < op.paintSnapshots.size()) {
    const auto& colorSource = op.paintSnapshots[paintIndex].colorSource;
    if (colorSource.image != nullptr) {
      bakeColorSpace = colorSource.image->colorSpace();
    }
  }
  auto surface =
      tgfx::Surface::Make(context, width, height, false, 1, false, 0, std::move(bakeColorSpace));
  if (!surface) {
    gpu->unlock();
    budget->release(SVGBudgetKind::RasterPixels, rasterPixels);
    if (options.staticPolicy == SVGStaticExportPolicy::BestEffort) {
      reportDropped("prepared-bake-surface",
                    "Prepared bake surface allocation failed and the paint is dropped.",
                    currentPainter);
      return true;
    }
    return report("prepared-bake-surface", "Prepared bake surface allocation failed.", true);
  }
  auto* canvas = surface->getCanvas();
  auto matrix = tgfx::Matrix::MakeTrans(-bounds.left, -bounds.top);
  matrix.postScale(pixelScale, pixelScale);
  canvas->setMatrix(matrix);
  tgfx::Paint shaderPaint = {};
  shaderPaint.setAlpha(1);
  shaderPaint.setShader(paint.shader);
  if (geometry.unexpandedStroke ||
      (geometry.bitmapCoverage && paint.style == tgfx::PaintStyle::Stroke)) {
    shaderPaint.setStyle(tgfx::PaintStyle::Stroke);
    shaderPaint.setStrokeWidth(paint.stroke.width * (geometry.needsAlignmentClip ? 2.0f : 1.0f));
    shaderPaint.setLineCap(paint.stroke.cap);
    shaderPaint.setLineJoin(paint.stroke.join);
    shaderPaint.setMiterLimit(paint.stroke.miterLimit);
  }
  if (geometry.bitmapCoverage) {
    canvas->drawTextBlob(geometry.bitmapCoverage, 0, 0, shaderPaint);
  } else if (geometry.unexpandedStroke) {
    if (geometry.needsAlignmentClip) {
      canvas->clipPath(geometry.alignmentClip);
    }
    canvas->drawPath(geometry.path, shaderPaint);
  } else {
    canvas->drawPath(geometry.coverage, shaderPaint);
  }
  auto resource = SnapshotSurfaceResource(surface, limits);
  surface.reset();
  gpu->unlock();
  if (resource.state != ResourceState::Ready || resource.encodedData == nullptr) {
    // Quota failures stay fatal under every policy; a missing or incompatible bake product is a
    // per-paint loss that BestEffort drops instead of rejecting the layer.
    const bool budgetFailure = resource.reason.find("budget") != std::string::npos;
    budget->release(SVGBudgetKind::RasterPixels, rasterPixels);
    if (options.staticPolicy == SVGStaticExportPolicy::BestEffort && !budgetFailure) {
      reportDropped("prepared-bake-readback",
                    "Prepared bake failed and the paint is dropped: " + resource.reason,
                    currentPainter);
      return true;
    }
    return report("prepared-bake-readback", "Prepared bake failed: " + resource.reason, true);
  }
  if (!budget->consume(SVGBudgetKind::EncodedBytes, resource.encodedData->size())) {
    return false;
  }
  auto uri = "data:" + resource.mimeType + ";base64,";
  auto bytes = resource.encodedData->size();
  if (bytes >
      (options.budget.maxOutputBytes - std::min(size_t{64}, options.budget.maxOutputBytes)) / 4 *
          3) {
    return report("budget-exceeded", "Prepared bake URI exceeds its output limit.", true);
  }
  uri += Base64Encode(resource.encodedData->bytes(), bytes);
  if (!open(out, "image")) {
    return false;
  }
  leafAttributes(out, op, paintIndex, glyphIndex, op.matrix);
  out.addRequiredAttribute("x", bounds.left);
  out.addRequiredAttribute("y", bounds.top);
  out.addRequiredAttribute("width", bounds.width());
  out.addRequiredAttribute("height", bounds.height());
  out.addRequiredAttribute("preserveAspectRatio", "none");
  out.addRequiredAttribute("href", uri);
  const auto& snapshot = op.paintSnapshots[paintIndex];
  out.addRequiredAttribute(
      "opacity", std::clamp(snapshot.scopePainterAlpha * snapshot.glyphAlpha * alpha, 0.0f, 1.0f));
  if (paint.blendMode != tgfx::BlendMode::SrcOver) {
    out.addRequiredAttribute("style",
                             std::string("mix-blend-mode:") + BlendString(paint.blendMode));
  }
  out.closeElementSelfClosing();
  return checkOutput(out);
}

const Font* SVGPreparedEmitter::authorFont(const tgfx::Font& font) const {
  if (!frame) {
    return nullptr;
  }
  for (const auto& instance : frame->instances) {
    if (instance->instancePath != instancePath) {
      continue;
    }
    auto author = instance->actors.authorFonts.find(font.getTypeface().get());
    return author == instance->actors.authorFonts.end() ? nullptr : author->second;
  }
  return nullptr;
}

const Woff2FontResult* SVGPreparedEmitter::matchedFont(const tgfx::Font& font,
                                                       tgfx::GlyphID glyph) const {
  if (!options.embedFontsAsWoff2 || !woff2Fonts || glyph == 0 || font.hasColor() ||
      !font.getTypeface() || font.getTypeface()->unitsPerEm() <= 0) {
    return nullptr;
  }
  const auto* author = authorFont(font);
  if (!author || glyph > author->glyphs.size() || author->glyphs[glyph - 1] == nullptr ||
      author->glyphs[glyph - 1]->image != nullptr) {
    return nullptr;
  }
  auto result = woff2Fonts->find(author);
  if (result == woff2Fonts->end() || result->second.familyName.empty() ||
      result->second.woff2Data.empty() || result->second.unitsPerEm == 0 ||
      !std::isfinite(result->second.designScale) || result->second.designScale <= 0) {
    return nullptr;
  }
  return &result->second;
}

bool SVGPreparedEmitter::effectiveText(const tgfx::VectorDrawOp& op, TextGlyphParams* state) const {
  const auto* source = authoredText(op.sourceTag);
  if (source == nullptr || state == nullptr) {
    return false;
  }
  *state = {source->text,          source->fontFamily, source->fontStyle, source->fontSize,
            source->letterSpacing, source->fauxBold,   source->fauxItalic};
  const auto* binding = frame == nullptr ? nullptr : frame->Bindings(instancePath);
  if (binding == nullptr) {
    return true;
  }
  static const char* names[] = {"text",          "fontFamily", "fontStyle", "fontSize",
                                "letterSpacing", "fauxBold",   "fauxItalic"};
  KeyValue values[7] = {};
  for (size_t index = 0; index < 7; index++) {
    if (!binding->read(source, names[index], &values[index])) {
      return false;
    }
  }
  const auto* text = std::get_if<std::string>(&values[0]);
  const auto* family = std::get_if<std::string>(&values[1]);
  const auto* style = std::get_if<std::string>(&values[2]);
  const auto* size = std::get_if<float>(&values[3]);
  const auto* spacing = std::get_if<float>(&values[4]);
  const auto* bold = std::get_if<bool>(&values[5]);
  const auto* italic = std::get_if<bool>(&values[6]);
  if (text == nullptr || family == nullptr || style == nullptr || size == nullptr ||
      spacing == nullptr || bold == nullptr || italic == nullptr) {
    return false;
  }
  *state = {*text, *family, *style, *size, *spacing, *bold, *italic};
  return std::isfinite(*size) && std::isfinite(*spacing);
}

struct NativeTextLine {
  size_t ordinal = 0;
  size_t count = 0;
  std::string text = {};
  bool fullLine = true;
  size_t lineStart = 0;
};

static std::string Utf8Slice(const std::string& text, size_t charOffset, size_t charCount) {
  const char* cursor = text.data();
  const char* end = cursor + text.size();
  size_t index = 0;
  while (cursor < end && index < charOffset) {
    if (tgfx::UTF::NextUTF8(&cursor, end) < 0) return {};
    ++index;
  }
  const char* sliceStart = cursor;
  size_t remaining = charCount;
  while (cursor < end && remaining > 0) {
    if (tgfx::UTF::NextUTF8(&cursor, end) < 0) return {};
    --remaining;
  }
  return std::string(sliceStart, cursor);
}

// Splits the authored text into lines; each line records its first glyph ordinal and codepoint
// count so a shaped run can be mapped back to whole lines.
static void SplitNativeLines(const std::string& text, std::vector<NativeTextLine>* lines) {
  if (lines == nullptr) {
    return;
  }
  lines->clear();
  size_t ordinal = 0;
  size_t lineStart = 0;
  size_t lineOrdinal = 0;
  for (size_t index = 0; index <= text.size();) {
    if (index == text.size() || text[index] == '\n') {
      size_t lineEnd = index;
      if (lineEnd > lineStart && text[lineEnd - 1] == '\r') {
        --lineEnd;
      }
      NativeTextLine line = {};
      line.ordinal = lineOrdinal;
      line.count = ordinal - lineOrdinal;
      line.text = text.substr(lineStart, lineEnd - lineStart);
      lines->push_back(std::move(line));
      if (index == text.size()) {
        break;
      }
      lineStart = index + 1;
      lineOrdinal = ordinal;
      ++index;
      continue;
    }
    auto byte = static_cast<unsigned char>(text[index]);
    size_t length = byte < 0x80 ? 1 : (byte >> 5) == 0x6 ? 2 : (byte >> 4) == 0xE ? 3 : 4;
    if (index + length > text.size()) {
      break;
    }
    index += length;
    ++ordinal;
  }
}

// Selects the whole lines covered by [glyphIndex, glyphIndex + glyphCount). A run that starts or
// ends inside a line, or a line shaped across several faces, is not native-representable.
static bool NativeRunLines(const std::vector<NativeTextLine>& lines, size_t glyphIndex,
                           size_t glyphCount, std::vector<NativeTextLine>* covered) {
  if (covered == nullptr || glyphCount == 0) {
    return false;
  }
  covered->clear();
  const size_t runEnd = glyphIndex + glyphCount;
  for (const auto& line : lines) {
    const size_t lineEnd = line.ordinal + line.count;
    const size_t begin = std::max(line.ordinal, glyphIndex);
    const size_t end = std::min(lineEnd, runEnd);
    if (begin >= end || line.count == 0) {
      continue;
    }
    NativeTextLine slice = {};
    slice.ordinal = begin;
    slice.count = end - begin;
    slice.fullLine = begin == line.ordinal && end == lineEnd;
    slice.lineStart = line.ordinal;
    slice.text = Utf8Slice(line.text, begin - line.ordinal, slice.count);
    if (slice.text.empty()) {
      return false;
    }
    covered->push_back(std::move(slice));
  }
  return !covered->empty();
}

// Native output emits one <text> per authored line. Wrapped text (TextBox width) produces
// several baselines without newline characters, so the authored string cannot be split safely.
// Keep those runs on the fidelity path until native multi-line layout is implemented.
static bool HasMultipleTextBaselines(const Text* text) {
  if (text == nullptr || text->glyphRuns.size() < 2) {
    return false;
  }
  const float baseline = text->glyphRuns.front()->y;
  for (const auto* run : text->glyphRuns) {
    if (run != nullptr && std::fabs(run->y - baseline) > 0.5f) {
      return true;
    }
  }
  return false;
}

// Native text keeps only one glyph origin. RTL paragraphs, tab stops and justified lines need the
// layout-resolved advances that a re-typeset <text> cannot reproduce, so keep them on the final
// glyph path until the native writer carries that state.
static bool ContainsTextDeep(const std::vector<Element*>& elements, const Text* text,
                             size_t depth) {
  if (depth > 64) {
    return false;
  }
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element == text) {
      return true;
    }
    if (element->nodeType() == NodeType::Group || element->nodeType() == NodeType::TextBox) {
      if (ContainsTextDeep(static_cast<const Group*>(element)->elements, text, depth + 1)) {
        return true;
      }
    }
  }
  return false;
}

static bool InsideJustifiedTextBox(const std::vector<Element*>& elements, const Text* text,
                                   size_t depth) {
  if (depth > 64) {
    return false;
  }
  for (const auto* element : elements) {
    if (element == nullptr) {
      continue;
    }
    if (element->nodeType() == NodeType::TextBox) {
      const auto* box = static_cast<const TextBox*>(element);
      if (box->textAlign == TextAlign::Justify && ContainsTextDeep(box->elements, text, 0)) {
        return true;
      }
    }
    if (element->nodeType() == NodeType::Group || element->nodeType() == NodeType::TextBox) {
      if (InsideJustifiedTextBox(static_cast<const Group*>(element)->elements, text, depth + 1)) {
        return true;
      }
    }
  }
  return false;
}

static bool ContainsPrivateUseCodePoint(const std::string& text) {
  size_t index = 0;
  while (index < text.size()) {
    uint32_t codePoint = 0;
    if (!DecodeSVGIdCodePoint(text, &index, &codePoint)) {
      index++;
      continue;
    }
    if ((codePoint >= 0xE000u && codePoint <= 0xF8FFu) ||
        (codePoint >= 0xF0000u && codePoint <= 0xFFFFDu) ||
        (codePoint >= 0x100000u && codePoint <= 0x10FFFDu)) {
      return true;
    }
  }
  return false;
}

bool SVGPreparedEmitter::canEmitNativeText(const tgfx::VectorDrawOp& op, size_t paintIndex,
                                           size_t glyphIndex, const tgfx::GlyphRun& run) const {
  TextGlyphParams state = {};
  const auto* authored = authoredText(op.sourceTag);
  bool positionAnimated = authored != nullptr && authored->glyphRuns.empty() &&
                          shapeAnimations != nullptr &&
                          shapeAnimations->HasTextPositionAnimates(authored);
  bool ok = (options.textMode != SVGTextExportMode::Native && !positionAnimated) ||
            run.glyphCount == 0 || !effectiveText(op, &state) || state.text.empty();
  if (ok) {
    return false;
  }
  if (ContainsPrivateUseCodePoint(state.text)) {
    return false;
  }
  if (authored == nullptr || authored->fontFamily.empty()) {
    return false;
  }
  if (HasMultipleTextBaselines(authored)) {
    return false;
  }
  const auto* layer = currentLayer();
  const bool justified = layer != nullptr && layer->source != nullptr &&
                         InsideJustifiedTextBox(layer->source->contents, authored, 0);
  if (justified) {
    return false;
  }
  const auto& paint = op.paints[paintIndex];
  if (paint.pathEffect) {
    return false;
  }
  auto origin = GlyphMatrix(run, 0);
  if (origin.getScaleX() != 1 || origin.getScaleY() != 1 || origin.getSkewX() != 0 ||
      origin.getSkewY() != 0) {
    return false;
  }
  std::vector<NativeTextLine> lines = {};
  std::vector<NativeTextLine> covered = {};
  SplitNativeLines(state.text, &lines);
  if (!NativeRunLines(lines, glyphIndex, run.glyphCount, &covered)) {
    return false;
  }
  const auto nativeLineKey = op.painterTag != nullptr ? op.painterTag : op.sourceTag;
  const auto emitted = nativeEmittedLines.find(nativeLineKey);
  for (const auto& line : covered) {
    if (line.text.find('\t') != std::string::npos || HasRTLParagraphBase(line.text)) {
      return false;
    }
    const bool alreadyEmitted =
        emitted != nativeEmittedLines.end() && emitted->second.count(line.lineStart) != 0;
    if (alreadyEmitted) {
      continue;
    }
    if (line.lineStart < glyphIndex) {
      return false;
    }
  }
  return true;
}

bool SVGPreparedEmitter::emitNativeText(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                        size_t paintIndex, size_t glyphIndex,
                                        const tgfx::GlyphRun& run, const Geometry& geometry,
                                        const PaintValue& value, float alpha) {
  (void)geometry;
  TextGlyphParams state = {};
  auto typeface = run.font.getTypeface();
  if (!effectiveText(op, &state) || typeface == nullptr) {
    return report("prepared-native-state", "Native text requires its effective runtime state.",
                  true);
  }
  std::vector<NativeTextLine> lines = {};
  std::vector<NativeTextLine> covered = {};
  SplitNativeLines(state.text, &lines);
  if (!NativeRunLines(lines, glyphIndex, run.glyphCount, &covered)) {
    return false;
  }
  auto fontSize = state.fontSize;
  if (!std::isfinite(fontSize) || fontSize <= 0) {
    fontSize = run.font.getSize();
  }
  if (!std::isfinite(fontSize) || fontSize <= 0) {
    return report("prepared-native-size", "Native text placement must be finite.", true);
  }
  const auto style = state.fontStyle.empty() ? typeface->fontStyle() : state.fontStyle;
  const auto fontStyle = ResolveTextFontStyle(style, run.font.isFauxBold() || state.fauxBold,
                                              run.font.isFauxItalic() || state.fauxItalic);
  float offsetX = 0.0f;
  float offsetY = 0.0f;
  bool vertical = false;
  if (textOffsets != nullptr) {
    const auto* authored = authoredText(op.sourceTag);
    if (authored != nullptr) {
      auto found = textOffsets->find(authored);
      if (found != textOffsets->end()) {
        offsetX = found->second.offset.x;
        offsetY = found->second.offset.y;
        vertical = found->second.vertical;
      }
    }
  }
  auto& emitted = nativeEmittedLines[op.painterTag != nullptr ? op.painterTag : op.sourceTag];
  for (const auto& slice : covered) {
    if (emitted.count(slice.lineStart) != 0) {
      continue;
    }
    if (slice.lineStart < glyphIndex) {
      continue;
    }
    const NativeTextLine* line = nullptr;
    for (const auto& candidate : lines) {
      if (candidate.ordinal == slice.lineStart) {
        line = &candidate;
        break;
      }
    }
    if (line == nullptr || line->text.empty()) {
      continue;
    }
    const size_t localStart = slice.lineStart - glyphIndex;
    auto matrix = GlyphMatrix(run, localStart);
    auto x = matrix.getTranslateX() + offsetX;
    auto y = matrix.getTranslateY() + offsetY;
    if (!std::isfinite(x) || !std::isfinite(y)) {
      return report("prepared-native-size", "Native text placement must be finite.", true);
    }
    if (!open(out, "text")) {
      return false;
    }
    leafAttributes(out, op, paintIndex, glyphIndex + localStart, op.matrix,
                   /*transformFirst=*/true);
    if (vertical) {
      out.addAttribute("writing-mode", "vertical-rl");
    }
    if (options.includeProvenance) {
      out.addRequiredAttribute("data-glyph-count", std::to_string(line->count));
    }
    out.addRequiredAttribute("x", FloatToString(x));
    out.addRequiredAttribute("y", y);
    const auto family = state.fontFamily.empty() ? typeface->fontFamily() : state.fontFamily;
    WriteTextAttributes(out, family, {}, fontSize, fontStyle, state.letterSpacing);
    if (line->text.find_first_of(" \t\n\r") != std::string::npos) {
      out.addAttribute("xml:space", "preserve");
    }
    if (HasRTLParagraphBase(line->text)) {
      out.addAttribute("direction", "rtl");
    }
    // SVG strokes are always centered; keep the authored width instead of an alignment scale.
    const bool stroked = op.paints[paintIndex].style == tgfx::PaintStyle::Stroke;
    const auto previousStrokeScale = alignmentStrokeScale;
    alignmentStrokeScale = 1.0f;
    paintAttributes(out, op.paints[paintIndex], value, stroked, alpha);
    alignmentStrokeScale = previousStrokeScale;
    out.closeElementWithText(line->text);
    emitted.insert(slice.lineStart);
  }
  return checkOutput(out);
}

SVGPreparedEmitResult SVGPreparedEmitter::EmitCombinedNativeText(
    XMLBuilder& out, const tgfx::VectorDrawOp& fillOp, const tgfx::VectorDrawOp& strokeOp,
    float layerAlphaMultiplier, LayerPlacement placement, bool* handled) {
  bool localHandled = false;
  if (handled == nullptr) {
    handled = &localHandled;
  }
  *handled = false;
  if (failed()) {
    return SVGPreparedEmitResult::Failed;
  }
  if (options.textMode != SVGTextExportMode::Native || fillOp.sourceTag == nullptr ||
      fillOp.textBlob == nullptr || fillOp.shape != nullptr ||
      strokeOp.sourceTag != fillOp.sourceTag || strokeOp.runOrdinal != fillOp.runOrdinal ||
      strokeOp.geometryOrdinal != fillOp.geometryOrdinal ||
      (strokeOp.shape == nullptr && strokeOp.textBlob == nullptr) ||
      (strokeOp.shape != nullptr && strokeOp.textBlob != nullptr) || fillOp.paints.size() != 1 ||
      fillOp.paintSnapshots.size() != 1 || strokeOp.paints.size() != 1 ||
      strokeOp.paintSnapshots.size() != 1) {
    return SVGPreparedEmitResult::ValidEmpty;
  }
  const auto& fillPaint = fillOp.paints[0];
  const auto& strokePaint = strokeOp.paints[0];
  const auto& fillSnapshot = fillOp.paintSnapshots[0];
  const auto& strokeSnapshot = strokeOp.paintSnapshots[0];
  const auto target = placement == LayerPlacement::Foreground ? tgfx::LayerPlacement::Foreground
                                                              : tgfx::LayerPlacement::Background;
  if (fillPaint.style != tgfx::PaintStyle::Fill || strokePaint.style != tgfx::PaintStyle::Stroke ||
      fillPaint.pathEffect != nullptr || strokePaint.pathEffect != nullptr ||
      fillPaint.blendMode != strokePaint.blendMode || fillPaint.placement != target ||
      strokePaint.placement != target || !std::isfinite(layerAlphaMultiplier) ||
      !FiniteMatrix(fillOp.matrix) || fillOp.matrix.hasPerspective() ||
      !FiniteMatrix(strokeOp.matrix) || strokeOp.matrix.hasPerspective() ||
      !FiniteMatrix(fillOp.capturedInnerMatrix) || !FiniteMatrix(fillOp.finalMatrix) ||
      !FiniteMatrix(strokeOp.capturedInnerMatrix) || !FiniteMatrix(strokeOp.finalMatrix) ||
      !std::isfinite(strokePaint.stroke.width) || strokePaint.stroke.width <= 0 ||
      !std::isfinite(strokePaint.stroke.miterLimit) ||
      BlendString(fillPaint.blendMode) == nullptr) {
    return SVGPreparedEmitResult::ValidEmpty;
  }
  const tgfx::VectorPaintSnapshot* snapshots[] = {&fillSnapshot, &strokeSnapshot};
  for (const auto* snapshot : snapshots) {
    if (!snapshot->shaderIsSolid &&
        snapshot->colorSource.kind != tgfx::VectorColorSnapshot::Kind::Solid) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    const auto color =
        snapshot->shaderIsSolid ? snapshot->shaderSolidColor : snapshot->colorSource.color;
    if (!FiniteColor(color) || !FiniteColor(snapshot->colorSource.color) ||
        !FiniteRect(snapshot->fitBounds) || !FiniteMatrix(snapshot->fitMatrix) ||
        !FiniteMatrix(snapshot->colorSource.matrix) ||
        !std::isfinite(snapshot->scopePainterAlpha) || !std::isfinite(snapshot->glyphAlpha) ||
        !std::isfinite(snapshot->overrideWeight) ||
        !std::isfinite(snapshot->scopePainterAlpha * snapshot->glyphAlpha * layerAlphaMultiplier)) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    for (const auto& factor : snapshot->alphaFactors) {
      if (!std::isfinite(factor.alpha)) {
        return SVGPreparedEmitResult::ValidEmpty;
      }
    }
  }
  const tgfx::VectorDrawOp* opPointers[] = {&fillOp, &strokeOp};
  for (const auto* opPtr : opPointers) {
    for (const auto& copy : opPtr->copyProvenance) {
      if (!FiniteMatrix(copy.matrix) || !std::isfinite(copy.alpha) ||
          !std::isfinite(copy.progress)) {
        return SVGPreparedEmitResult::ValidEmpty;
      }
    }
    for (const auto& origin : opPtr->sourceProvenance) {
      for (const auto& copy : origin.copyProvenance) {
        if (!FiniteMatrix(copy.matrix) || !std::isfinite(copy.alpha) ||
            !std::isfinite(copy.progress)) {
          return SVGPreparedEmitResult::ValidEmpty;
        }
      }
    }
  }
  const auto* authored = authoredText(fillOp.sourceTag);
  TextGlyphParams state = {};
  const bool positionAnimated = authored != nullptr && authored->glyphRuns.empty() &&
                                shapeAnimations != nullptr &&
                                shapeAnimations->HasTextPositionAnimates(authored);
  if (positionAnimated || authored == nullptr || authored->fontFamily.empty() ||
      HasMultipleTextBaselines(authored) || !effectiveText(fillOp, &state) || state.text.empty() ||
      ContainsPrivateUseCodePoint(state.text)) {
    return SVGPreparedEmitResult::ValidEmpty;
  }
  const auto* layer = currentLayer();
  const bool justified = layer != nullptr && layer->source != nullptr &&
                         InsideJustifiedTextBox(layer->source->contents, authored, 0);
  if (justified) {
    return SVGPreparedEmitResult::ValidEmpty;
  }
  float offsetX = 0.0f;
  float offsetY = 0.0f;
  bool vertical = false;
  if (textOffsets != nullptr) {
    auto found = textOffsets->find(authored);
    if (found != textOffsets->end()) {
      offsetX = found->second.offset.x;
      offsetY = found->second.offset.y;
      vertical = found->second.vertical;
    }
  }
  const auto* fillPainter = authoredElement(fillOp.painterTag);
  const auto* strokePainter = authoredElement(strokeOp.painterTag);
  currentPainter = fillPainter;
  if (authoredGradient() != nullptr && hasGradientAnimates()) {
    return SVGPreparedEmitResult::ValidEmpty;
  }
  currentPainter = strokePainter;
  if (authoredGradient() != nullptr && hasGradientAnimates()) {
    return SVGPreparedEmitResult::ValidEmpty;
  }
  const void* fillLineKey = fillOp.painterTag != nullptr ? fillOp.painterTag : fillOp.sourceTag;
  const void* strokeLineKey =
      strokeOp.painterTag != nullptr ? strokeOp.painterTag : strokeOp.sourceTag;
  const auto priorFill = nativeEmittedLines.find(fillLineKey);
  const auto priorStroke = nativeEmittedLines.find(strokeLineKey);
  SVGPreparedGlyphCursors simulatedCursors = glyphCursors;
  const auto glyphBase = TakeGlyphOrdinal(fillOp, &simulatedCursors);
  if (strokeOp.textBlob != nullptr) {
    TakeGlyphOrdinal(strokeOp, &simulatedCursors);
  } else {
    tgfx::VectorDrawOp strokeCursorOp = strokeOp;
    strokeCursorOp.textBlob = fillOp.textBlob;
    TakeGlyphOrdinal(strokeCursorOp, &simulatedCursors);
  }
  std::vector<NativeTextLine> nativeLines = {};
  SplitNativeLines(state.text, &nativeLines);
  std::unordered_set<size_t> simulatedLines = {};
  PaintValue fillValue = {};
  PaintValue strokeValue = {};
  bool paintValuesReady = false;
  bool hasNativeRun = false;
  size_t glyphIndex = glyphBase;
  for (const auto& run : *fillOp.textBlob) {
    const auto glyphCount = run.glyphCount;
    if (glyphCount == 0) {
      continue;
    }
    const auto runSize = run.font.getSize();
    if (run.glyphs == nullptr || run.positions == nullptr || !std::isfinite(runSize) ||
        runSize < 0) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    if (runSize == 0) {
      glyphIndex += glyphCount;
      continue;
    }
    auto origin = GlyphMatrix(run, 0);
    if (origin.getScaleX() != 1 || origin.getScaleY() != 1 || origin.getSkewX() != 0 ||
        origin.getSkewY() != 0) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    auto typeface = run.font.getTypeface();
    if (typeface == nullptr) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    auto fontSize = state.fontSize;
    if (!std::isfinite(fontSize) || fontSize <= 0) {
      fontSize = runSize;
    }
    if (!std::isfinite(fontSize) || fontSize <= 0) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    std::vector<NativeTextLine> covered = {};
    if (!NativeRunLines(nativeLines, glyphIndex, glyphCount, &covered)) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    for (const auto& line : covered) {
      if (line.text.find('\t') != std::string::npos || HasRTLParagraphBase(line.text)) {
        return SVGPreparedEmitResult::ValidEmpty;
      }
      if ((priorFill != nativeEmittedLines.end() && priorFill->second.count(line.lineStart) != 0) ||
          (priorStroke != nativeEmittedLines.end() &&
           priorStroke->second.count(line.lineStart) != 0)) {
        return SVGPreparedEmitResult::ValidEmpty;
      }
      if (simulatedLines.count(line.lineStart) != 0) {
        continue;
      }
      if (line.lineStart < glyphIndex) {
        return SVGPreparedEmitResult::ValidEmpty;
      }
      const size_t localStart = line.lineStart - glyphIndex;
      auto matrix = GlyphMatrix(run, localStart);
      const auto x = matrix.getTranslateX() + offsetX;
      const auto y = matrix.getTranslateY() + offsetY;
      if (!std::isfinite(x) || !std::isfinite(y)) {
        return SVGPreparedEmitResult::ValidEmpty;
      }
      simulatedLines.insert(line.lineStart);
    }
    tgfx::Path firstPath = {};
    if (!run.font.getPath(run.glyphs[0], &firstPath) || firstPath.isEmpty()) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    firstPath.transform(GlyphMatrix(run, 0));
    const auto pointCount = firstPath.countPoints();
    if (pointCount < 0 ||
        static_cast<size_t>(pointCount) > budget->remaining(SVGBudgetKind::GeometryPoints) ||
        !FiniteRect(firstPath.getBounds()) || firstPath.isInverseFillType()) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    Geometry geometry = {};
    if (!prepareGeometry(firstPath, fillPaint, &geometry) || geometry.coverage.isEmpty()) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    if (!paintValuesReady) {
      currentPainter = fillPainter;
      if (!preparePaint(fillSnapshot, geometry, &fillValue) || fillValue.empty) {
        return SVGPreparedEmitResult::ValidEmpty;
      }
      currentPainter = strokePainter;
      if (!preparePaint(strokeSnapshot, geometry, &strokeValue) || strokeValue.empty) {
        return SVGPreparedEmitResult::ValidEmpty;
      }
      paintValuesReady = true;
    }
    hasNativeRun = true;
    glyphIndex += glyphCount;
  }
  if (!hasNativeRun) {
    return SVGPreparedEmitResult::ValidEmpty;
  }
  if (!checkOutput(out)) {
    return SVGPreparedEmitResult::Failed;
  }
  leaves.clear();
  empty = true;
  for (const auto& run : *fillOp.textBlob) {
    if (run.glyphCount == 0) {
      continue;
    }
    if (!budget->consume(SVGBudgetKind::Glyphs, run.glyphCount)) {
      report("prepared-glyph-run", "Prepared glyph run data is invalid or exceeds its quota.",
             true);
      return SVGPreparedEmitResult::Failed;
    }
  }
  glyphCursors = std::move(simulatedCursors);
  currentPainter = strokePainter;
  currentSourceTag = fillOp.sourceTag;
  const auto* sourceElement = authoredElement(fillOp.sourceTag);
  currentSourceIsRectangle =
      sourceElement != nullptr && sourceElement->nodeType() == NodeType::Rectangle;
  currentSourceIsEllipse =
      sourceElement != nullptr && sourceElement->nodeType() == NodeType::Ellipse;
  auto& emittedFill = nativeEmittedLines[fillLineKey];
  auto& emittedStroke = nativeEmittedLines[strokeLineKey];
  glyphIndex = glyphBase;
  for (const auto& run : *fillOp.textBlob) {
    if (run.glyphCount == 0 || run.font.getSize() == 0) {
      glyphIndex += run.glyphCount;
      continue;
    }
    auto typeface = run.font.getTypeface();
    std::vector<NativeTextLine> covered = {};
    if (!NativeRunLines(nativeLines, glyphIndex, run.glyphCount, &covered)) {
      return SVGPreparedEmitResult::Failed;
    }
    auto fontSize = state.fontSize;
    if (!std::isfinite(fontSize) || fontSize <= 0) {
      fontSize = run.font.getSize();
    }
    if (!std::isfinite(fontSize) || fontSize <= 0) {
      report("prepared-native-size", "Native text placement must be finite.", true);
      return SVGPreparedEmitResult::Failed;
    }
    const auto style = state.fontStyle.empty() ? typeface->fontStyle() : state.fontStyle;
    const auto fontStyle = ResolveTextFontStyle(style, run.font.isFauxBold() || state.fauxBold,
                                                run.font.isFauxItalic() || state.fauxItalic);
    for (const auto& slice : covered) {
      if (emittedFill.count(slice.lineStart) != 0) {
        continue;
      }
      if (slice.lineStart < glyphIndex) {
        continue;
      }
      const NativeTextLine* line = nullptr;
      for (const auto& candidate : nativeLines) {
        if (candidate.ordinal == slice.lineStart) {
          line = &candidate;
          break;
        }
      }
      if (line == nullptr || line->text.empty()) {
        continue;
      }
      const size_t localStart = slice.lineStart - glyphIndex;
      auto matrix = GlyphMatrix(run, localStart);
      auto x = matrix.getTranslateX() + offsetX;
      auto y = matrix.getTranslateY() + offsetY;
      if (!std::isfinite(x) || !std::isfinite(y)) {
        report("prepared-native-size", "Native text placement must be finite.", true);
        return SVGPreparedEmitResult::Failed;
      }
      if (!open(out, "text")) {
        return SVGPreparedEmitResult::Failed;
      }
      leafAttributes(out, fillOp, 0, glyphIndex + localStart, fillOp.matrix,
                     /*transformFirst=*/true);
      if (vertical) {
        out.addAttribute("writing-mode", "vertical-rl");
      }
      if (options.includeProvenance) {
        out.addRequiredAttribute("data-glyph-count", std::to_string(line->count));
      }
      out.addRequiredAttribute("x", FloatToString(x));
      out.addRequiredAttribute("y", y);
      const auto family = state.fontFamily.empty() ? typeface->fontFamily() : state.fontFamily;
      WriteTextAttributes(out, family, {}, fontSize, fontStyle, state.letterSpacing);
      if (line->text.find_first_of(" \t\n\r") != std::string::npos) {
        out.addAttribute("xml:space", "preserve");
      }
      if (HasRTLParagraphBase(line->text)) {
        out.addAttribute("direction", "rtl");
      }
      const auto previousStrokeScale = alignmentStrokeScale;
      alignmentStrokeScale = 1.0f;
      combinedPaintAttributes(out, fillPaint, fillValue, strokePaint, strokeValue,
                              layerAlphaMultiplier, layerAlphaMultiplier);
      alignmentStrokeScale = previousStrokeScale;
      out.closeElementWithText(line->text);
      emittedFill.insert(slice.lineStart);
      emittedStroke.insert(slice.lineStart);
    }
    glyphIndex += run.glyphCount;
  }
  if (out.failed()) {
    report("budget-exceeded", "Prepared output exceeded its XML budget.", true);
    return SVGPreparedEmitResult::Failed;
  }
  if (failed()) {
    return SVGPreparedEmitResult::Failed;
  }
  *handled = true;
  return empty ? SVGPreparedEmitResult::ValidEmpty : SVGPreparedEmitResult::Output;
}

// A whole prepared run can stay one <text> element when every glyph is placed by translation only,
// shares the embedded face and carries no per-glyph track. This matches the authored x/y list form
// instead of exploding the run into one element per glyph.
bool SVGPreparedEmitter::canEmitTextRun(const tgfx::VectorDrawOp& op, size_t paintIndex,
                                        size_t glyphIndex, const tgfx::GlyphRun& run) const {
  if (run.glyphCount < 2 || run.font.getSize() <= 0 ||
      options.textMode != SVGTextExportMode::Fidelity || compiledRecord != nullptr) {
    return false;
  }
  const auto& paint = op.paints[paintIndex];
  if (paint.pathEffect || paint.strokeAlign != tgfx::StrokeAlign::Center || run.font.hasColor()) {
    return false;
  }
  for (size_t index = 0; index < run.glyphCount; index++) {
    auto matrix = GlyphMatrix(run, index);
    if (matrix.getScaleX() != 1 || matrix.getScaleY() != 1 || matrix.getSkewX() != 0 ||
        matrix.getSkewY() != 0) {
      return false;
    }
    if (matchedFont(run.font, run.glyphs[index]) == nullptr) {
      return false;
    }
    auto leafGlyph = glyphIndex + index;
    auto baseKey = LeafKey(op, leafGlyph, tgfx::VectorPaintSnapshot::Role::Base, currentLayer());
    if (leafTransformTracks != nullptr && leafTransformTracks->count(baseKey) != 0) {
      return false;
    }
    for (size_t ordinal = 0; ordinal < op.paintSnapshots.size(); ordinal++) {
      auto paintKey = LeafKey(op, leafGlyph, op.paintSnapshots[ordinal].role, currentLayer());
      if (leafOpacityTracks != nullptr && leafOpacityTracks->count(paintKey) != 0) {
        return false;
      }
      if (leafPaintTracks != nullptr && leafPaintTracks->count(paintKey) != 0) {
        return false;
      }
    }
  }
  return true;
}

static void AppendUnicodeCodePoint(std::string& out, uint32_t codePoint) {
  if (codePoint < 0x80) {
    out += static_cast<char>(codePoint);
  } else if (codePoint < 0x800) {
    out += static_cast<char>(0xC0u | (codePoint >> 6));
    out += static_cast<char>(0x80u | (codePoint & 0x3Fu));
  } else if (codePoint < 0x10000) {
    out += static_cast<char>(0xE0u | (codePoint >> 12));
    out += static_cast<char>(0x80u | ((codePoint >> 6) & 0x3Fu));
    out += static_cast<char>(0x80u | (codePoint & 0x3Fu));
  } else {
    out += static_cast<char>(0xF0u | (codePoint >> 18));
    out += static_cast<char>(0x80u | ((codePoint >> 12) & 0x3Fu));
    out += static_cast<char>(0x80u | ((codePoint >> 6) & 0x3Fu));
    out += static_cast<char>(0x80u | (codePoint & 0x3Fu));
  }
}

static bool IsDirectUnicodeCodePoint(uint32_t codePoint) {
  if (codePoint < 0x20 || codePoint == 0x7F || codePoint > 0xFFFF || codePoint == 0xFFFF) {
    return false;
  }
  if (codePoint >= 0xD800 && codePoint <= 0xDFFF) {
    return false;
  }
  return codePoint < 0xE000 || codePoint > 0xF8FF;
}

static bool BuildDirectUnicodeMapping(const std::string& text, const tgfx::GlyphRun& run,
                                      const Woff2FontResult& font,
                                      std::vector<uint32_t>* codePoints,
                                      std::vector<size_t>* glyphIndices) {
  if (codePoints == nullptr || glyphIndices == nullptr || run.glyphCount == 0 ||
      font.unicodeToGlyph.empty()) {
    return false;
  }
  codePoints->clear();
  glyphIndices->clear();
  size_t index = 0;
  while (index < text.size()) {
    uint32_t codePoint = 0;
    if (!DecodeSVGIdCodePoint(text, &index, &codePoint) || !IsDirectUnicodeCodePoint(codePoint)) {
      return false;
    }
    codePoints->push_back(codePoint);
  }
  if (codePoints->empty()) {
    return false;
  }
  size_t glyphCount = run.glyphCount;
  size_t nonSpaceCount = 0;
  for (auto codePoint : *codePoints) {
    if (codePoint != ' ') {
      nonSpaceCount++;
    }
  }
  bool exact = glyphCount == codePoints->size();
  bool skipSpaces = !exact && glyphCount == nonSpaceCount && glyphCount < codePoints->size();
  if (!exact && !skipSpaces) {
    return false;
  }
  glyphIndices->reserve(codePoints->size());
  size_t glyphIndex = 0;
  for (auto codePoint : *codePoints) {
    if (!exact && codePoint == ' ') {
      glyphIndices->push_back(std::numeric_limits<size_t>::max());
      continue;
    }
    if (glyphIndex >= glyphCount) {
      return false;
    }
    auto glyph = run.glyphs[glyphIndex];
    auto found = font.unicodeToGlyph.find(codePoint);
    if (glyph == 0 || found == font.unicodeToGlyph.end() || found->second != glyph) {
      return false;
    }
    glyphIndices->push_back(glyphIndex);
    glyphIndex++;
  }
  return glyphIndex == glyphCount;
}

bool SVGPreparedEmitter::buildTextRunSpans(const tgfx::TextBlob& blob, const std::string& text,
                                           std::vector<TextRunSpan>* spans) const {
  if (spans == nullptr) {
    return false;
  }
  spans->clear();
  if (text.empty()) {
    return false;
  }
  std::vector<uint32_t> codePoints = {};
  size_t textIndex = 0;
  while (textIndex < text.size()) {
    uint32_t codePoint = 0;
    if (!DecodeSVGIdCodePoint(text, &textIndex, &codePoint)) {
      return false;
    }
    codePoints.push_back(codePoint);
  }
  if (codePoints.empty()) {
    return false;
  }
  struct FlatGlyph {
    size_t spanIndex = 0;
    size_t localIndex = 0;
    uint16_t glyph = 0;
  };
  std::vector<FlatGlyph> flatGlyphs = {};
  size_t blobRunIndex = 0;
  for (const auto& run : blob) {
    auto currentRunIndex = blobRunIndex++;
    if (run.glyphCount == 0) {
      continue;
    }
    if (run.glyphs == nullptr || run.positions == nullptr || !std::isfinite(run.font.getSize()) ||
        run.font.getSize() <= 0 || run.font.hasColor()) {
      return false;
    }
    auto typeface = run.font.getTypeface();
    if (typeface == nullptr || typeface->unitsPerEm() <= 0) {
      return false;
    }
    const auto* result = matchedFont(run.font, run.glyphs[0]);
    const auto* author = authorFont(run.font);
    if (result == nullptr || author == nullptr) {
      return false;
    }
    auto scale = run.font.getSize() / static_cast<float>(typeface->unitsPerEm());
    auto fontSize = scale * static_cast<float>(result->unitsPerEm) / result->designScale;
    if (!std::isfinite(scale) || !std::isfinite(fontSize) || fontSize <= 0) {
      return false;
    }
    TextRunSpan span = {};
    span.font = result;
    span.blobRunIndex = currentRunIndex;
    span.fontSize = fontSize;
    span.fauxBold = run.font.isFauxBold();
    span.fauxItalic = run.font.isFauxItalic();
    size_t spanIndex = spans->size();
    span.glyphX.reserve(run.glyphCount);
    span.glyphY.reserve(run.glyphCount);
    for (size_t index = 0; index < run.glyphCount; index++) {
      auto glyph = run.glyphs[index];
      if (glyph == 0 || matchedFont(run.font, glyph) == nullptr || glyph > author->glyphs.size() ||
          author->glyphs[glyph - 1] == nullptr) {
        return false;
      }
      auto matrix = GlyphMatrix(run, index);
      if (!FiniteMatrix(matrix) || matrix.getScaleX() != 1 || matrix.getScaleY() != 1 ||
          matrix.getSkewX() != 0 || matrix.getSkewY() != 0) {
        return false;
      }
      const auto* authoredGlyph = author->glyphs[glyph - 1];
      auto x = matrix.getTranslateX() + authoredGlyph->offset.x * scale;
      auto y = matrix.getTranslateY() + authoredGlyph->offset.y * scale;
      if (!std::isfinite(x) || !std::isfinite(y)) {
        return false;
      }
      span.glyphX.push_back(x);
      span.glyphY.push_back(y);
      flatGlyphs.push_back({spanIndex, index, glyph});
    }
    spans->push_back(std::move(span));
  }
  if (flatGlyphs.empty()) {
    return false;
  }
  size_t nonSpaceCount = 0;
  for (auto codePoint : codePoints) {
    if (codePoint != ' ') {
      nonSpaceCount++;
    }
  }
  const bool exact = flatGlyphs.size() == codePoints.size();
  const bool skipSpaces =
      !exact && flatGlyphs.size() == nonSpaceCount && flatGlyphs.size() < codePoints.size();
  if (!exact && !skipSpaces) {
    return false;
  }
  constexpr size_t InvalidIndex = std::numeric_limits<size_t>::max();
  std::vector<size_t> charSpan = {};
  std::vector<size_t> charGlyph = {};
  charSpan.assign(codePoints.size(), InvalidIndex);
  charGlyph.assign(codePoints.size(), InvalidIndex);
  size_t flatIndex = 0;
  for (size_t index = 0; index < codePoints.size(); index++) {
    auto codePoint = codePoints[index];
    if (skipSpaces && codePoint == ' ') {
      continue;
    }
    if (flatIndex >= flatGlyphs.size()) {
      return false;
    }
    const auto& flat = flatGlyphs[flatIndex++];
    if (!IsDirectUnicodeCodePoint(codePoint)) {
      return false;
    }
    const auto* result = (*spans)[flat.spanIndex].font;
    auto found = result->unicodeToGlyph.find(codePoint);
    if (found == result->unicodeToGlyph.end() || found->second != flat.glyph) {
      return false;
    }
    charSpan[index] = flat.spanIndex;
    charGlyph[index] = flat.localIndex;
  }
  if (flatIndex != flatGlyphs.size()) {
    return false;
  }
  if (skipSpaces) {
    size_t previous = InvalidIndex;
    for (size_t index = 0; index < codePoints.size(); index++) {
      if (charSpan[index] != InvalidIndex) {
        previous = charSpan[index];
      } else if (previous != InvalidIndex) {
        charSpan[index] = previous;
      }
    }
    size_t next = InvalidIndex;
    for (size_t index = codePoints.size(); index > 0; index--) {
      size_t position = index - 1;
      if (charSpan[position] != InvalidIndex) {
        next = charSpan[position];
      } else if (next != InvalidIndex) {
        charSpan[position] = next;
      }
    }
  }
  for (size_t index = 0; index < codePoints.size(); index++) {
    if (charSpan[index] >= spans->size()) {
      return false;
    }
    auto& span = (*spans)[charSpan[index]];
    span.glyphIndices.push_back(charGlyph[index]);
    AppendUnicodeCodePoint(span.text, codePoints[index]);
  }
  std::string combined = {};
  for (const auto& span : *spans) {
    combined += span.text;
  }
  return combined == text;
}

bool SVGPreparedEmitter::emitTextRun(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                     size_t paintIndex, size_t glyphIndex, size_t blobRunIndex,
                                     const tgfx::GlyphRun& run, const Geometry& geometry,
                                     const PaintValue& value, float alpha, bool* emitted) {
  if (emitted == nullptr) {
    return false;
  }
  *emitted = false;
  if (op.textBlob == nullptr || run.glyphCount == 0 || run.glyphs == nullptr) {
    return true;
  }
  const auto* result = matchedFont(run.font, run.glyphs[0]);
  const auto* author = authorFont(run.font);
  if (result == nullptr || author == nullptr || run.font.getTypeface() == nullptr ||
      run.font.getTypeface()->unitsPerEm() <= 0) {
    return true;
  }
  TextGlyphParams state = {};
  if (!effectiveText(op, &state) || state.text.empty()) {
    return true;
  }
  const auto* source = authoredText(op.sourceTag);
  float textOffsetX = 0.0f;
  float textOffsetY = 0.0f;
  bool textVertical = false;
  if (textOffsets != nullptr && source != nullptr) {
    auto found = textOffsets->find(source);
    if (found != textOffsets->end()) {
      textOffsetX = found->second.offset.x;
      textOffsetY = found->second.offset.y;
      textVertical = found->second.vertical;
    }
  }
  size_t activeRuns = 0;
  for (const auto& candidate : *op.textBlob) {
    if (candidate.glyphCount > 0) {
      activeRuns++;
    }
  }
  std::string runText = {};
  std::vector<size_t> glyphIndices = {};
  std::vector<float> glyphX = {};
  std::vector<float> glyphY = {};
  float fontSize = 0;
  bool runFauxBold = run.font.isFauxBold();
  bool runFauxItalic = run.font.isFauxItalic();
  bool directUnicode = false;
  if (activeRuns == 1) {
    std::vector<uint32_t> codePoints = {};
    directUnicode = BuildDirectUnicodeMapping(state.text, run, *result, &codePoints, &glyphIndices);
    if (!directUnicode) {
      return true;
    }
    auto scale = run.font.getSize() / static_cast<float>(run.font.getTypeface()->unitsPerEm());
    fontSize = scale * static_cast<float>(result->unitsPerEm) / result->designScale;
    if (!std::isfinite(fontSize) || fontSize <= 0 || !std::isfinite(scale)) {
      return report("prepared-woff2-size", "Prepared font unit conversion is invalid.", true);
    }
    glyphX.reserve(run.glyphCount);
    glyphY.reserve(run.glyphCount);
    for (size_t index = 0; index < run.glyphCount; index++) {
      auto matrix = GlyphMatrix(run, index);
      if (!FiniteMatrix(matrix)) {
        return report("prepared-glyph-transform", "Prepared glyph positions must be finite.", true);
      }
      auto glyphID = run.glyphs[index];
      if (glyphID == 0 || glyphID > author->glyphs.size() ||
          author->glyphs[glyphID - 1] == nullptr) {
        return true;
      }
      const auto* glyph = author->glyphs[glyphID - 1];
      auto x = matrix.getTranslateX() + glyph->offset.x * scale + textOffsetX;
      auto y = matrix.getTranslateY() + glyph->offset.y * scale + textOffsetY;
      if (!std::isfinite(x) || !std::isfinite(y)) {
        return report("prepared-glyph-transform", "Prepared glyph placement must be finite.", true);
      }
      glyphX.push_back(x);
      glyphY.push_back(y);
    }
    runText = state.text;
  } else {
    std::vector<TextRunSpan> spans = {};
    if (!buildTextRunSpans(*op.textBlob, state.text, &spans)) {
      return true;
    }
    const TextRunSpan* matched = nullptr;
    for (const auto& span : spans) {
      if (span.blobRunIndex == blobRunIndex && span.font == result) {
        matched = &span;
        break;
      }
    }
    if (matched == nullptr || matched->text.empty() || matched->glyphIndices.empty() ||
        matched->glyphX.size() != run.glyphCount || matched->glyphY.size() != run.glyphCount) {
      return true;
    }
    runText = matched->text;
    glyphIndices = matched->glyphIndices;
    glyphX.reserve(matched->glyphX.size());
    glyphY.reserve(matched->glyphY.size());
    for (size_t index = 0; index < matched->glyphX.size(); index++) {
      auto x = matched->glyphX[index] + textOffsetX;
      auto y = matched->glyphY[index] + textOffsetY;
      if (!std::isfinite(x) || !std::isfinite(y)) {
        return report("prepared-glyph-transform", "Prepared glyph placement must be finite.", true);
      }
      glyphX.push_back(x);
      glyphY.push_back(y);
    }
    fontSize = matched->fontSize;
    runFauxBold = matched->fauxBold;
    runFauxItalic = matched->fauxItalic;
    directUnicode = true;
  }
  if (!directUnicode) {
    return true;
  }
  constexpr size_t InvalidIndex = std::numeric_limits<size_t>::max();
  std::vector<size_t> positionIndices = {};
  positionIndices.assign(glyphIndices.size(), InvalidIndex);
  size_t lastValid = InvalidIndex;
  for (size_t index = 0; index < glyphIndices.size(); index++) {
    if (glyphIndices[index] != InvalidIndex) {
      positionIndices[index] = glyphIndices[index];
      lastValid = glyphIndices[index];
    } else if (lastValid != InvalidIndex) {
      positionIndices[index] = lastValid;
    }
  }
  size_t nextValid = InvalidIndex;
  for (size_t index = glyphIndices.size(); index > 0; index--) {
    size_t position = index - 1;
    if (glyphIndices[position] != InvalidIndex) {
      nextValid = glyphIndices[position];
    } else if (positionIndices[position] == InvalidIndex && nextValid != InvalidIndex) {
      positionIndices[position] = nextValid;
    }
  }
  std::string xList = {};
  std::string yList = {};
  for (size_t index = 0; index < positionIndices.size(); index++) {
    if (positionIndices[index] >= glyphX.size()) {
      return report("prepared-glyph-transform", "Prepared glyph placement must be finite.", true);
    }
    if (index > 0) {
      xList += ' ';
      yList += ' ';
    }
    xList += FloatToString(glyphX[positionIndices[index]]);
    yList += FloatToString(glyphY[positionIndices[index]]);
  }
  if (!open(out, "text")) {
    return false;
  }
  leafAttributes(out, op, paintIndex, glyphIndex, op.matrix);
  if (textVertical) {
    out.addAttribute("writing-mode", "vertical-rl");
  }
  out.addRequiredAttribute("x", xList);
  out.addRequiredAttribute("y", yList);
  WriteTextAttributes(out, result->familyName, state.fontFamily, fontSize,
                      ResolveTextFontStyle(state.fontStyle, state.fauxBold || runFauxBold,
                                           state.fauxItalic || runFauxItalic),
                      state.letterSpacing);
  if (runText.find_first_of(" \t\n\r") != std::string::npos ||
      (source != nullptr && source->text.find_first_of(" \t\n\r") != std::string::npos)) {
    out.addAttribute("xml:space", "preserve");
  }
  paintAttributes(out, op.paints[paintIndex], value, geometry.svgStroke, alpha);
  out.closeElementWithText(runText);
  *emitted = true;
  return checkOutput(out);
}

bool SVGPreparedEmitter::emitTextHost(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                      size_t paintIndex, size_t glyphIndex, float alpha,
                                      bool* emitted) {
  if (emitted == nullptr) {
    return false;
  }
  *emitted = false;
  if (options.textMode != SVGTextExportMode::Fidelity || !options.embedFontsAsWoff2 ||
      op.textBlob == nullptr || compiledRecord != nullptr || clipPathContent) {
    return true;
  }
  if (groupTransformSteps != nullptr && !groupTransformSteps->empty()) {
    return true;
  }
  const auto& paint = op.paints[paintIndex];
  if (paint.pathEffect != nullptr || paint.strokeAlign != tgfx::StrokeAlign::Center ||
      hasPainterAnimates(paint.style == tgfx::PaintStyle::Stroke) || hasGradientAnimates() ||
      hasCopyAlphaAnimates(op)) {
    return true;
  }
  const auto* source = authoredText(op.sourceTag);
  TextGlyphParams state = {};
  if (source == nullptr || !effectiveText(op, &state) || state.text.empty()) {
    return true;
  }
  std::vector<TextRunSpan> spans = {};
  if (!buildTextRunSpans(*op.textBlob, state.text, &spans) || spans.size() < 2) {
    return true;
  }
  const auto* layer = currentLayer();
  size_t cursor = glyphIndex;
  for (const auto& run : *op.textBlob) {
    for (size_t index = 0; index < run.glyphCount; index++, cursor++) {
      auto baseKey = LeafKey(op, cursor, tgfx::VectorPaintSnapshot::Role::Base, layer);
      if (leafTransformTracks != nullptr && leafTransformTracks->count(baseKey) != 0) {
        return true;
      }
      for (size_t ordinal = 0; ordinal < op.paintSnapshots.size(); ordinal++) {
        auto paintKey = LeafKey(op, cursor, op.paintSnapshots[ordinal].role, layer);
        if ((leafOpacityTracks != nullptr && leafOpacityTracks->count(paintKey) != 0) ||
            (leafPaintTracks != nullptr && leafPaintTracks->count(paintKey) != 0)) {
          return true;
        }
      }
    }
  }
  tgfx::Path firstPath = {};
  bool hasOutline = false;
  for (const auto& run : *op.textBlob) {
    if (run.glyphCount == 0 || run.glyphs == nullptr) {
      continue;
    }
    for (size_t index = 0; index < run.glyphCount; index++) {
      tgfx::Path path = {};
      if (run.font.getPath(run.glyphs[index], &path) && !path.isEmpty()) {
        path.transform(GlyphMatrix(run, index));
        firstPath = path;
        hasOutline = true;
        break;
      }
    }
    if (hasOutline) {
      break;
    }
  }
  if (!hasOutline) {
    return true;
  }
  Geometry geometry = {};
  PaintValue value = {};
  if (!prepareGeometry(firstPath, paint, &geometry) || geometry.coverage.isEmpty() ||
      !preparePaint(op.paintSnapshots[paintIndex], geometry, &value) || value.empty || value.bake) {
    if (failed()) {
      return false;
    }
    return true;
  }
  float textOffsetX = 0.0f;
  float textOffsetY = 0.0f;
  bool textVertical = false;
  if (textOffsets != nullptr) {
    auto found = textOffsets->find(source);
    if (found != textOffsets->end()) {
      textOffsetX = found->second.offset.x;
      textOffsetY = found->second.offset.y;
      textVertical = found->second.vertical;
    }
  }
  struct HostSpan {
    const TextRunSpan* span = nullptr;
    float fontSize = 0;
    bool bold = false;
    bool italic = false;
    TextFontStyle fontStyle = {};
    std::string xList = {};
    std::string yList = {};
  };
  std::vector<HostSpan> hostSpans = {};
  hostSpans.reserve(spans.size());
  for (const auto& span : spans) {
    if (span.font == nullptr || span.fontSize <= 0 || !std::isfinite(span.fontSize) ||
        span.glyphX.empty() || span.glyphX.size() != span.glyphY.size() ||
        span.glyphIndices.empty()) {
      return true;
    }
    std::vector<float> glyphX = {};
    std::vector<float> glyphY = {};
    glyphX.reserve(span.glyphX.size());
    glyphY.reserve(span.glyphY.size());
    for (size_t index = 0; index < span.glyphX.size(); index++) {
      auto x = span.glyphX[index] + textOffsetX;
      auto y = span.glyphY[index] + textOffsetY;
      if (!std::isfinite(x) || !std::isfinite(y)) {
        return report("prepared-glyph-transform", "Prepared glyph placement must be finite.", true);
      }
      glyphX.push_back(x);
      glyphY.push_back(y);
    }
    constexpr size_t InvalidIndex = std::numeric_limits<size_t>::max();
    std::vector<size_t> positionIndices = {};
    positionIndices.assign(span.glyphIndices.size(), InvalidIndex);
    size_t lastValid = InvalidIndex;
    for (size_t index = 0; index < span.glyphIndices.size(); index++) {
      if (span.glyphIndices[index] != InvalidIndex) {
        positionIndices[index] = span.glyphIndices[index];
        lastValid = span.glyphIndices[index];
      } else if (lastValid != InvalidIndex) {
        positionIndices[index] = lastValid;
      }
    }
    size_t nextValid = InvalidIndex;
    for (size_t index = span.glyphIndices.size(); index > 0; index--) {
      size_t position = index - 1;
      if (span.glyphIndices[position] != InvalidIndex) {
        nextValid = span.glyphIndices[position];
      } else if (positionIndices[position] == InvalidIndex && nextValid != InvalidIndex) {
        positionIndices[position] = nextValid;
      }
    }
    HostSpan hostSpan = {};
    hostSpan.span = &span;
    hostSpan.fontSize = span.fontSize;
    hostSpan.bold = span.fauxBold || state.fauxBold;
    hostSpan.italic = span.fauxItalic || state.fauxItalic;
    hostSpan.fontStyle = ResolveTextFontStyle(state.fontStyle, hostSpan.bold, hostSpan.italic);
    for (size_t index = 0; index < positionIndices.size(); index++) {
      if (positionIndices[index] >= glyphX.size()) {
        return report("prepared-glyph-transform", "Prepared glyph placement must be finite.", true);
      }
      if (index > 0) {
        hostSpan.xList += ' ';
        hostSpan.yList += ' ';
      }
      hostSpan.xList += FloatToString(glyphX[positionIndices[index]]);
      hostSpan.yList += FloatToString(glyphY[positionIndices[index]]);
    }
    hostSpans.push_back(std::move(hostSpan));
  }
  if (hostSpans.empty()) {
    return true;
  }
  const auto hostFontSize = hostSpans.front().fontSize;
  const auto& hostFontStyle = hostSpans.front().fontStyle;
  if (!open(out, "text")) {
    return false;
  }
  leafAttributes(out, op, paintIndex, glyphIndex, op.matrix);
  if (textVertical) {
    out.addAttribute("writing-mode", "vertical-rl");
  }
  WriteTextAttributes(out, spans.front().font->familyName, state.fontFamily, hostFontSize,
                      hostFontStyle, state.letterSpacing);
  out.addAttribute("xml:space", "preserve");
  paintAttributes(out, paint, value, geometry.svgStroke, alpha);
  out.beginInline();
  out.closeElementStart();
  for (const auto& hostSpan : hostSpans) {
    if (!open(out, "tspan")) {
      out.endInline();
      return false;
    }
    WriteFontFamily(out, hostSpan.span->font->familyName);
    out.addRequiredAttribute("x", hostSpan.xList);
    out.addRequiredAttribute("y", hostSpan.yList);
    if (std::fabs(hostSpan.fontSize - hostFontSize) > 1e-4f * std::max(1.0f, hostFontSize)) {
      out.addRequiredAttribute("font-size", hostSpan.fontSize);
    }
    if (hostSpan.fontStyle.weight != hostFontStyle.weight) {
      out.addRequiredAttribute(
          "font-weight", hostSpan.fontStyle.weight.empty() ? "normal" : hostSpan.fontStyle.weight);
    }
    if (hostSpan.fontStyle.style != hostFontStyle.style) {
      out.addRequiredAttribute(
          "font-style", hostSpan.fontStyle.style.empty() ? "normal" : hostSpan.fontStyle.style);
    }
    out.closeElementWithText(hostSpan.span->text);
  }
  out.closeElement();
  out.endInline(true);
  *emitted = true;
  return checkOutput(out);
}

bool SVGPreparedEmitter::emitWoff2Glyph(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                        size_t paintIndex, size_t glyphIndex,
                                        const tgfx::GlyphRun& run, size_t runIndex,
                                        const tgfx::Matrix& matrix, const Geometry& geometry,
                                        const PaintValue& value, float alpha,
                                        const tgfx::Matrix& placement, bool allowText) {
  const auto* result = matchedFont(run.font, run.glyphs[runIndex]);
  if (result == nullptr || !allowText ||
      (compiledRecord != nullptr && !compiledRecord->geometry.segments.empty()) ||
      leafTransformTracks != nullptr || matrix.getScaleX() != 1 || matrix.getScaleY() != 1 ||
      matrix.getSkewX() != 0 || matrix.getSkewY() != 0 || value.bake ||
      op.paints[paintIndex].pathEffect ||
      op.paints[paintIndex].strokeAlign != tgfx::StrokeAlign::Center) {
    return emitPath(out, op, paintIndex, glyphIndex, geometry, value, alpha, placement);
  }
  TextGlyphParams state = {};
  const bool hasState = effectiveText(op, &state);
  const auto* source = authoredText(op.sourceTag);
  auto mapped = result->glyphToUnicode.find(run.glyphs[runIndex]);
  if (!hasState || state.text.empty() || source == nullptr ||
      mapped == result->glyphToUnicode.end() || !IsDirectUnicodeCodePoint(mapped->second)) {
    return emitPath(out, op, paintIndex, glyphIndex, geometry, value, alpha, placement);
  }
  auto typeface = run.font.getTypeface();
  const auto* author = authorFont(run.font);
  auto glyphID = run.glyphs[runIndex];
  if (typeface == nullptr || typeface->unitsPerEm() <= 0 || author == nullptr || glyphID == 0 ||
      glyphID > author->glyphs.size() || author->glyphs[glyphID - 1] == nullptr) {
    return emitPath(out, op, paintIndex, glyphIndex, geometry, value, alpha, placement);
  }
  auto scale = run.font.getSize() / static_cast<float>(typeface->unitsPerEm());
  auto fontSize = scale * static_cast<float>(result->unitsPerEm) / result->designScale;
  const auto offset = author->glyphs[glyphID - 1]->offset;
  float textOffsetX = 0.0f;
  float textOffsetY = 0.0f;
  if (textOffsets != nullptr) {
    auto found = textOffsets->find(source);
    if (found != textOffsets->end()) {
      textOffsetX = found->second.offset.x;
      textOffsetY = found->second.offset.y;
    }
  }
  auto x = matrix.getTranslateX() + offset.x * scale + textOffsetX;
  auto y = matrix.getTranslateY() + offset.y * scale + textOffsetY;
  if (!std::isfinite(fontSize) || fontSize <= 0 || !std::isfinite(x) || !std::isfinite(y)) {
    return report("prepared-woff2-size", "Prepared font unit conversion is invalid.", true);
  }
  std::string glyphText = {};
  AppendUnicodeCodePoint(glyphText, mapped->second);
  if (!open(out, "text")) {
    return false;
  }
  leafAttributes(out, op, paintIndex, glyphIndex, placement);
  out.addRequiredAttribute("x", x);
  out.addRequiredAttribute("y", y);
  // The @font-face rule declares the real face weight/style; faux emphasis still travels as CSS.
  // The flags may live on the authored Text rather than the run font, exactly like the native path.
  WriteTextAttributes(out, result->familyName, state.fontFamily, fontSize,
                      ResolveTextFontStyle(state.fontStyle, state.fauxBold || run.font.isFauxBold(),
                                           state.fauxItalic || run.font.isFauxItalic()),
                      state.letterSpacing);
  if (glyphText.find_first_of(" \t\n\r") != std::string::npos) {
    out.addAttribute("xml:space", "preserve");
  }
  paintAttributes(out, op.paints[paintIndex], value, geometry.svgStroke, alpha);
  if (!attachLeafAnimations(out, lastLeafKey, glyphText.c_str())) {
    out.closeElementWithText(glyphText);
  }
  return checkOutput(out);
}

bool SVGPreparedEmitter::emitBitmapGlyph(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                         size_t paintIndex, size_t glyphIndex,
                                         const tgfx::GlyphRun& run, size_t runIndex,
                                         const tgfx::Matrix& matrix, float alpha) {
  auto glyphID = run.glyphs[runIndex];
  auto glyphFont = run.font;
  if (glyphFont.hasColor()) {
    glyphFont.setFauxBold(false);
  }
  if (glyphID == 0 || glyphFont.getBounds(glyphID).isEmpty()) {
    return true;
  }
  const auto& paint = op.paints[paintIndex];
  const bool stroked = !glyphFont.hasColor() && paint.style == tgfx::PaintStyle::Stroke;
  std::shared_ptr<tgfx::Image> image = nullptr;
  std::shared_ptr<tgfx::ImageCodec> codec = nullptr;
  tgfx::Matrix imageMatrix = tgfx::Matrix::I();
  for (const auto& entry : glyphImages) {
    if (entry.font == glyphFont && entry.glyph == glyphID && entry.stroked == stroked &&
        (!stroked || entry.stroke == paint.stroke)) {
      image = entry.image;
      codec = entry.codec;
      imageMatrix = entry.matrix;
      break;
    }
  }
  if (!image) {
    const auto* stroke = stroked ? &paint.stroke : nullptr;
    codec = glyphFont.getImage(glyphID, stroke, &imageMatrix);
    if (!codec) {
      return report("prepared-glyph-image", "A nonempty prepared glyph has no image or outline.",
                    true);
    }
    ImageResourceLimits limits = {};
    limits.maxPixels = budget->remaining(SVGBudgetKind::RasterPixels);
    limits.maxEncodedBytes = budget->remaining(SVGBudgetKind::EncodedBytes);
    limits.maxPixelBytes = limits.maxPixels > std::numeric_limits<size_t>::max() / 4
                               ? std::numeric_limits<size_t>::max()
                               : limits.maxPixels * 4;
    if (!CheckImageResourceBudget(codec->width(), codec->height(), limits, true)) {
      return report("budget-exceeded", "Prepared glyph image exceeds allocation limits.", true);
    }
    image = tgfx::Image::MakeFrom(codec);
    if (!image) {
      return report("prepared-glyph-image", "Prepared glyph image creation failed.", true);
    }
    GlyphImageEntry entry = {};
    entry.font = glyphFont;
    entry.glyph = glyphID;
    entry.stroked = stroked;
    entry.stroke = paint.stroke;
    entry.matrix = imageMatrix;
    entry.image = image;
    entry.codec = codec;
    glyphImages.push_back(std::move(entry));
  }
  if (!FiniteMatrix(imageMatrix)) {
    return report("prepared-glyph-transform", "Prepared glyph image placement must be finite.",
                  true);
  }
  auto* resource = imageResource(image, codec.get());
  if (!resource) {
    if (failed()) {
      return false;
    }
    // BestEffort already reported the dropped image resource; skip this glyph without failing the
    // draw so the rest of the layer keeps its native output.
    return true;
  }
  imageMatrix.postConcat(matrix);
  const auto& snapshot = op.paintSnapshots[paintIndex];
  if (run.font.hasColor() && (paint.shader == nullptr || snapshot.shaderIsSolid)) {
    imageMatrix.postConcat(op.matrix);
    if (!FiniteMatrix(imageMatrix)) {
      return report("prepared-glyph-transform", "Prepared glyph image transform overflowed.", true);
    }
    if (!open(out, "image")) {
      return false;
    }
    leafAttributes(out, op, paintIndex, glyphIndex, imageMatrix);
    out.addRequiredAttribute("width", resource->resource.width);
    out.addRequiredAttribute("height", resource->resource.height);
    out.addRequiredAttribute("preserveAspectRatio", "none");
    out.addRequiredAttribute("href", resource->uri);
    auto sourceAlpha = snapshot.shaderIsSolid ? snapshot.shaderSolidColor.alpha : 1.0f;
    if (!std::isfinite(sourceAlpha)) {
      return report("prepared-folded-color", "Prepared folded shader RGBA must be finite.", true);
    }
    out.addRequiredAttribute("opacity",
                             std::clamp(snapshot.scopePainterAlpha * snapshot.glyphAlpha * alpha *
                                            std::clamp(sourceAlpha, 0.0f, 1.0f),
                                        0.0f, 1.0f));
    if (paint.blendMode != tgfx::BlendMode::SrcOver) {
      out.addRequiredAttribute("style",
                               std::string("mix-blend-mode:") + BlendString(paint.blendMode));
    }
    if (!attachLeafAnimations(out, lastLeafKey)) {
      out.closeElementSelfClosing();
    }
    return checkOutput(out);
  }
  auto bounds = imageMatrix.mapRect(tgfx::Rect::MakeWH(
      static_cast<float>(resource->resource.width), static_cast<float>(resource->resource.height)));
  if (!FiniteRect(bounds)) {
    return report("prepared-glyph-bounds", "Prepared glyph image bounds overflowed.", true);
  }
  auto id = nextDefinition("mask");
  if (!open(*defs, "mask")) {
    return false;
  }
  defs->addRequiredAttribute("id", id);
  defs->addRequiredAttribute("maskUnits", "userSpaceOnUse");
  defs->addRequiredAttribute("maskContentUnits", "userSpaceOnUse");
  defs->addRequiredAttribute("mask-type", "alpha");
  defs->addRequiredAttribute("x", bounds.left);
  defs->addRequiredAttribute("y", bounds.top);
  defs->addRequiredAttribute("width", bounds.width());
  defs->addRequiredAttribute("height", bounds.height());
  defs->closeElementStart();
  if (!open(*defs, "image")) {
    return false;
  }
  defs->addRequiredAttribute("width", resource->resource.width);
  defs->addRequiredAttribute("height", resource->resource.height);
  defs->addRequiredAttribute("href", resource->uri);
  defs->addRequiredAttribute("transform", MatrixString(imageMatrix));
  defs->addRequiredAttribute("preserveAspectRatio", "none");
  defs->closeElementSelfClosing();
  defs->closeElement();
  Geometry geometry = {};
  geometry.path.addRect(bounds);
  geometry.coverage = geometry.path;
  geometry.bounds = bounds;
  PaintValue value = {};
  if (!preparePaint(snapshot, geometry, &value)) {
    return false;
  }
  if (value.bake) {
    tgfx::TextBlobBuilder builder = {};
    const auto& buffer = builder.allocRunMatrix(run.font, 1);
    buffer.glyphs[0] = glyphID;
    buffer.positions[0] = matrix.getScaleX();
    buffer.positions[1] = matrix.getSkewX();
    buffer.positions[2] = matrix.getTranslateX();
    buffer.positions[3] = matrix.getSkewY();
    buffer.positions[4] = matrix.getScaleY();
    buffer.positions[5] = matrix.getTranslateY();
    geometry.bitmapCoverage = builder.build();
    return emitBake(out, op, paintIndex, glyphIndex, geometry, alpha);
  }
  if (value.empty || !open(out, "rect")) {
    return !failed();
  }
  leafAttributes(out, op, paintIndex, glyphIndex, op.matrix);
  out.addRequiredAttribute("x", bounds.left);
  out.addRequiredAttribute("y", bounds.top);
  out.addRequiredAttribute("width", bounds.width());
  out.addRequiredAttribute("height", bounds.height());
  out.addRequiredAttribute("mask", "url(#" + id + ")");
  paintAttributes(out, paint, value, false, alpha);
  if (!attachLeafAnimations(out, lastLeafKey)) {
    out.closeElementSelfClosing();
  }
  return checkOutput(out);
}

static std::string TextOutlineP3Value(const tgfx::VectorPaintSnapshot& snapshot,
                                      const Element* painter) {
  const auto color =
      snapshot.shaderIsSolid ? snapshot.shaderSolidColor : snapshot.colorSource.color;
  if (snapshot.colorSource.colorSpace == tgfx::VectorColorSpace::DisplayP3) {
    return DisplayP3ColorString(color);
  }
  const auto* authored = AuthoredColorSource(painter);
  if (authored != nullptr && authored->nodeType() == NodeType::SolidColor &&
      static_cast<const SolidColor*>(authored)->color.colorSpace == ColorSpace::DisplayP3) {
    return DisplayP3ColorString(AuthoredP3Color(static_cast<const SolidColor*>(authored)->color));
  }
  return {};
}

bool SVGPreparedEmitter::sameAggregatedTextOutlinePaint(const tgfx::VectorDrawOp& first,
                                                        const tgfx::VectorDrawOp& second) const {
  if (first.textBlob == nullptr || second.textBlob == nullptr || first.paints.size() != 1 ||
      second.paints.size() != 1 || first.paintSnapshots.size() != 1 ||
      second.paintSnapshots.size() != 1) {
    return false;
  }
  const auto& firstPaint = first.paints[0];
  const auto& secondPaint = second.paints[0];
  if (firstPaint.style != secondPaint.style || firstPaint.blendMode != secondPaint.blendMode ||
      firstPaint.strokeAlign != secondPaint.strokeAlign ||
      firstPaint.pathEffect != secondPaint.pathEffect ||
      firstPaint.placement != secondPaint.placement) {
    return false;
  }
  const auto& firstSnapshot = first.paintSnapshots[0];
  const auto& secondSnapshot = second.paintSnapshots[0];
  if (firstSnapshot.role != secondSnapshot.role ||
      firstSnapshot.shaderIsSolid != secondSnapshot.shaderIsSolid ||
      firstSnapshot.colorSource.kind != secondSnapshot.colorSource.kind ||
      firstSnapshot.colorSource.colorSpace != secondSnapshot.colorSource.colorSpace ||
      firstSnapshot.scopePainterAlpha != secondSnapshot.scopePainterAlpha ||
      firstSnapshot.glyphAlpha != secondSnapshot.glyphAlpha ||
      firstSnapshot.overrideWeight != secondSnapshot.overrideWeight) {
    return false;
  }
  const auto firstColor = firstSnapshot.shaderIsSolid ? firstSnapshot.shaderSolidColor
                                                      : firstSnapshot.colorSource.color;
  const auto secondColor = secondSnapshot.shaderIsSolid ? secondSnapshot.shaderSolidColor
                                                        : secondSnapshot.colorSource.color;
  if (!(firstColor == secondColor)) {
    return false;
  }
  return TextOutlineP3Value(firstSnapshot, authoredElement(first.painterTag)) ==
         TextOutlineP3Value(secondSnapshot, authoredElement(second.painterTag));
}

bool SVGPreparedEmitter::canAggregateTextOutline(const tgfx::VectorDrawOp& op, size_t paintIndex,
                                                 size_t glyphIndex, float alpha) const {
  if (!options.outlineTextAsLayer || options.textMode != SVGTextExportMode::Fidelity ||
      op.textBlob == nullptr || op.shape != nullptr || op.paints.size() != 1 ||
      op.paintSnapshots.size() != 1 || paintIndex != 0 || clipPathContent) {
    return false;
  }
  const auto& paint = op.paints[paintIndex];
  if (paint.style != tgfx::PaintStyle::Fill || paint.pathEffect != nullptr ||
      paint.strokeAlign != tgfx::StrokeAlign::Center ||
      paint.blendMode != tgfx::BlendMode::SrcOver) {
    return false;
  }
  if (!FiniteMatrix(op.matrix) || op.matrix.hasPerspective() || IsSingularMatrix(op.matrix) ||
      !FiniteMatrix(op.capturedInnerMatrix) || !FiniteMatrix(op.finalMatrix)) {
    return false;
  }
  for (const auto& copy : op.copyProvenance) {
    if (!FiniteMatrix(copy.matrix) || !std::isfinite(copy.alpha) || !std::isfinite(copy.progress)) {
      return false;
    }
  }
  for (const auto& origin : op.sourceProvenance) {
    for (const auto& copy : origin.copyProvenance) {
      if (!FiniteMatrix(copy.matrix) || !std::isfinite(copy.alpha) ||
          !std::isfinite(copy.progress)) {
        return false;
      }
    }
  }
  if (compiledRecord != nullptr || hasPainterAnimates(false) || hasGradientAnimates() ||
      hasCopyAlphaAnimates(op)) {
    return false;
  }
  if (groupTransformSteps != nullptr && !groupTransformSteps->empty()) {
    return false;
  }
  if (leafOpacityTracks != nullptr || leafTransformTracks != nullptr ||
      leafPaintTracks != nullptr) {
    const auto* layer = currentLayer();
    size_t cursor = glyphIndex;
    for (const auto& run : *op.textBlob) {
      for (size_t index = 0; index < run.glyphCount; index++, cursor++) {
        const auto transformKey = LeafKey(op, cursor, tgfx::VectorPaintSnapshot::Role::Base, layer);
        if (leafTransformTracks != nullptr && leafTransformTracks->count(transformKey) != 0) {
          return false;
        }
        const auto paintKey = LeafKey(op, cursor, op.paintSnapshots[paintIndex].role, layer);
        if (leafOpacityTracks != nullptr && leafOpacityTracks->count(paintKey) != 0) {
          return false;
        }
        if (leafPaintTracks != nullptr && leafPaintTracks->count(paintKey) != 0) {
          return false;
        }
      }
    }
  }
  if (shapeAnimations != nullptr && shapeAnimations->plan() != nullptr) {
    const auto* layer = currentLayer();
    if (layer != nullptr && layer->source != nullptr &&
        shapeAnimations->BindingsFor(layer->source) != nullptr) {
      return false;
    }
    if (shapeAnimations->BindingsFor(currentPainter) != nullptr) {
      return false;
    }
    const auto* source = authoredElement(op.sourceTag);
    if (source != nullptr) {
      if (shapeAnimations->BindingsFor(source) != nullptr) {
        return false;
      }
      if (source->nodeType() == NodeType::Text) {
        for (const auto* run : static_cast<const Text*>(source)->glyphRuns) {
          if (run != nullptr && shapeAnimations->BindingsFor(run) != nullptr) {
            return false;
          }
        }
      }
    }
    for (const auto& dependency : op.dependencies) {
      const auto* node = authoredElement(dependency.sourceTag);
      if (node != nullptr && shapeAnimations->BindingsFor(node) != nullptr) {
        return false;
      }
    }
    for (const auto& copy : op.copyProvenance) {
      const auto* node = authoredElement(copy.sourceTag);
      if (node != nullptr && shapeAnimations->BindingsFor(node) != nullptr) {
        return false;
      }
    }
    for (const auto& origin : op.sourceProvenance) {
      const auto* node = authoredElement(origin.sourceTag);
      if (node != nullptr && shapeAnimations->BindingsFor(node) != nullptr) {
        return false;
      }
      for (const auto& copy : origin.copyProvenance) {
        const auto* copyNode = authoredElement(copy.sourceTag);
        if (copyNode != nullptr && shapeAnimations->BindingsFor(copyNode) != nullptr) {
          return false;
        }
      }
    }
  }
  const auto& snapshot = op.paintSnapshots[paintIndex];
  if (snapshot.colorSource.kind == tgfx::VectorColorSnapshot::Kind::ImagePattern) {
    return false;
  }
  if (!snapshot.shaderIsSolid &&
      snapshot.colorSource.kind != tgfx::VectorColorSnapshot::Kind::Solid) {
    return false;
  }
  const auto color =
      snapshot.shaderIsSolid ? snapshot.shaderSolidColor : snapshot.colorSource.color;
  if (!FiniteColor(color) || !FiniteColor(snapshot.colorSource.color) ||
      !FiniteRect(snapshot.fitBounds) || !FiniteMatrix(snapshot.fitMatrix) ||
      !FiniteMatrix(snapshot.colorSource.matrix) || !std::isfinite(snapshot.scopePainterAlpha) ||
      !std::isfinite(snapshot.glyphAlpha) || !std::isfinite(snapshot.overrideWeight) ||
      !std::isfinite(alpha)) {
    return false;
  }
  for (const auto& factor : snapshot.alphaFactors) {
    if (!std::isfinite(factor.alpha)) {
      return false;
    }
  }
  const float effectiveAlpha = snapshot.scopePainterAlpha * snapshot.glyphAlpha * alpha *
                               std::clamp(color.alpha, 0.0f, 1.0f);
  return std::isfinite(effectiveAlpha) && effectiveAlpha >= 1.0f;
}

SVGPreparedEmitResult SVGPreparedEmitter::emitAggregatedTextOutlines(
    XMLBuilder& out, const std::vector<const tgfx::VectorDrawOp*>& ops, float layerAlphaMultiplier,
    LayerPlacement placement, bool* handled) {
  bool localHandled = false;
  if (handled == nullptr) {
    handled = &localHandled;
  }
  *handled = false;
  if (ops.empty() || !options.outlineTextAsLayer ||
      options.textMode != SVGTextExportMode::Fidelity || clipPathContent) {
    return SVGPreparedEmitResult::ValidEmpty;
  }
  if (failed()) {
    return SVGPreparedEmitResult::Failed;
  }
  if (!checkOutput(out)) {
    return SVGPreparedEmitResult::Failed;
  }
  const auto target = placement == LayerPlacement::Foreground ? tgfx::LayerPlacement::Foreground
                                                              : tgfx::LayerPlacement::Background;
  SVGPreparedGlyphCursors simulatedCursors = glyphCursors;
  std::vector<size_t> glyphBases = {};
  glyphBases.reserve(ops.size());
  size_t totalGlyphs = 0;
  float resolution = 1.0f;
  for (const auto* opPtr : ops) {
    if (opPtr == nullptr) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    const auto& op = *opPtr;
    if (op.textBlob == nullptr || op.shape != nullptr || op.paints.size() != 1 ||
        op.paintSnapshots.size() != 1) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    const auto& paint = op.paints[0];
    if (paint.placement != target) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    for (const auto& run : *op.textBlob) {
      if (run.glyphCount == 0) {
        continue;
      }
      if (run.glyphs == nullptr || run.positions == nullptr || !std::isfinite(run.font.getSize()) ||
          run.font.getSize() < 0 ||
          run.glyphCount > std::numeric_limits<size_t>::max() - totalGlyphs) {
        return SVGPreparedEmitResult::ValidEmpty;
      }
      totalGlyphs += run.glyphCount;
    }
    if (!glyphBases.empty() && !sameAggregatedTextOutlinePaint(*ops.front(), op)) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    currentPainter = authoredElement(op.painterTag);
    currentSourceTag = op.sourceTag;
    const auto* sourceElement = authoredElement(op.sourceTag);
    currentSourceIsRectangle =
        sourceElement != nullptr && sourceElement->nodeType() == NodeType::Rectangle;
    currentSourceIsEllipse =
        sourceElement != nullptr && sourceElement->nodeType() == NodeType::Ellipse;
    const auto glyphBase = TakeGlyphOrdinal(op, &simulatedCursors);
    glyphBases.push_back(glyphBase);
    if (!canAggregateTextOutline(op, 0, glyphBase, layerAlphaMultiplier)) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    const auto maxScale = op.matrix.getMaxScale();
    if (!std::isfinite(maxScale)) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    resolution = std::max(resolution, std::max(maxScale, 1.0f));
  }
  tgfx::Path compound = {};
  tgfx::PathFillType fillType = tgfx::PathFillType::Winding;
  bool hasFillType = false;
  bool hasGlyph = false;
  for (const auto* opPtr : ops) {
    const auto& op = *opPtr;
    for (const auto& run : *op.textBlob) {
      if (run.glyphCount == 0 || run.font.getSize() == 0) {
        continue;
      }
      if (run.font.hasColor()) {
        return SVGPreparedEmitResult::ValidEmpty;
      }
      for (size_t index = 0; index < run.glyphCount; index++) {
        auto glyphMatrix = GlyphMatrix(run, index);
        if (!FiniteMatrix(glyphMatrix)) {
          return SVGPreparedEmitResult::ValidEmpty;
        }
        glyphMatrix.postConcat(op.matrix);
        if (!FiniteMatrix(glyphMatrix)) {
          return SVGPreparedEmitResult::ValidEmpty;
        }
        tgfx::Path path = {};
        const auto glyphID = run.glyphs[index];
        if (!run.font.getPath(glyphID, &path)) {
          if (run.font.getBounds(glyphID).isEmpty()) {
            continue;
          }
          return SVGPreparedEmitResult::ValidEmpty;
        }
        if (path.isEmpty()) {
          continue;
        }
        const auto glyphFillType = path.getFillType();
        if (glyphFillType != tgfx::PathFillType::Winding &&
            glyphFillType != tgfx::PathFillType::EvenOdd) {
          return SVGPreparedEmitResult::ValidEmpty;
        }
        if (!hasFillType) {
          fillType = glyphFillType;
          hasFillType = true;
        } else if (glyphFillType != fillType) {
          return SVGPreparedEmitResult::ValidEmpty;
        }
        path.transform(glyphMatrix);
        if (!compound.addPath(path, tgfx::PathOp::Append)) {
          return SVGPreparedEmitResult::ValidEmpty;
        }
        hasGlyph = true;
      }
    }
  }
  const auto& firstOp = *ops.front();
  currentPainter = authoredElement(firstOp.painterTag);
  currentSourceTag = firstOp.sourceTag;
  const auto* firstSource = authoredElement(firstOp.sourceTag);
  currentSourceIsRectangle =
      firstSource != nullptr && firstSource->nodeType() == NodeType::Rectangle;
  currentSourceIsEllipse = firstSource != nullptr && firstSource->nodeType() == NodeType::Ellipse;
  resolutionScale = resolution;
  Geometry geometry = {};
  PaintValue value = {};
  if (hasGlyph) {
    compound.setFillType(fillType);
    if (!prepareGeometry(compound, firstOp.paints[0], &geometry)) {
      return SVGPreparedEmitResult::Failed;
    }
    if (geometry.svgStroke || geometry.needsAlignmentClip || geometry.unexpandedStroke) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    if (!preparePaint(firstOp.paintSnapshots[0], geometry, &value)) {
      return SVGPreparedEmitResult::Failed;
    }
    if (value.bake || value.empty) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
    if (!std::isfinite(value.alpha) || value.alpha * layerAlphaMultiplier < 1.0f) {
      return SVGPreparedEmitResult::ValidEmpty;
    }
  }
  leaves.clear();
  empty = true;
  if (totalGlyphs > 0 && !budget->consume(SVGBudgetKind::Glyphs, totalGlyphs)) {
    report("prepared-glyph-run", "Prepared glyph run data is invalid or exceeds its quota.", true);
    return SVGPreparedEmitResult::Failed;
  }
  glyphCursors = std::move(simulatedCursors);
  if (hasGlyph) {
    if (!emitPath(out, firstOp, 0, glyphBases.front(), geometry, value, layerAlphaMultiplier,
                  tgfx::Matrix::I())) {
      return SVGPreparedEmitResult::Failed;
    }
  }
  if (out.failed()) {
    report("budget-exceeded", "Prepared output exceeded its XML budget.", true);
    return SVGPreparedEmitResult::Failed;
  }
  if (failed()) {
    return SVGPreparedEmitResult::Failed;
  }
  *handled = true;
  return empty ? SVGPreparedEmitResult::ValidEmpty : SVGPreparedEmitResult::Output;
}

static bool FirstGlyphOutline(const tgfx::GlyphRun& run, tgfx::Path* outline, size_t* index) {
  if (outline == nullptr || run.glyphs == nullptr) {
    return false;
  }
  for (size_t glyphIndex = 0; glyphIndex < run.glyphCount; glyphIndex++) {
    tgfx::Path path = {};
    if (run.font.getPath(run.glyphs[glyphIndex], &path) && !path.isEmpty()) {
      *outline = path;
      if (index != nullptr) {
        *index = glyphIndex;
      }
      return true;
    }
  }
  return false;
}

bool SVGPreparedEmitter::emitGlyphs(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                    size_t paintIndex, size_t glyphIndex, float alpha) {
  bool emittedNative = false;
  size_t activeRuns = 0;
  for (const auto& run : *op.textBlob) {
    if (run.glyphCount > 0) {
      activeRuns++;
    }
  }
  if (options.textMode == SVGTextExportMode::Fidelity && options.embedFontsAsWoff2 &&
      compiledRecord == nullptr && activeRuns > 1) {
    bool emittedHost = false;
    if (!emitTextHost(out, op, paintIndex, glyphIndex, alpha, &emittedHost)) {
      return false;
    }
    if (emittedHost) {
      return checkOutput(out);
    }
  }
  bool allowGlyphText = false;
  {
    TextGlyphParams state = {};
    const auto* source = authoredText(op.sourceTag);
    if (source != nullptr && effectiveText(op, &state) && !state.text.empty()) {
      if (activeRuns == 1) {
        for (const auto& run : *op.textBlob) {
          if (run.glyphCount == 0 || run.glyphs == nullptr) {
            continue;
          }
          const auto* result = matchedFont(run.font, run.glyphs[0]);
          std::vector<uint32_t> codePoints = {};
          std::vector<size_t> glyphIndices = {};
          if (result != nullptr &&
              BuildDirectUnicodeMapping(state.text, run, *result, &codePoints, &glyphIndices)) {
            allowGlyphText = true;
          }
          break;
        }
      } else if (activeRuns > 1) {
        std::vector<TextRunSpan> spans = {};
        allowGlyphText = buildTextRunSpans(*op.textBlob, state.text, &spans);
      }
    }
  }
  size_t blobRunIndex = 0;
  for (const auto& run : *op.textBlob) {
    size_t currentRunIndex = blobRunIndex++;
    if (run.glyphCount == 0 || run.font.getSize() == 0) {
      glyphIndex += run.glyphCount;
      continue;
    }
    bool nativeText = canEmitNativeText(op, paintIndex, glyphIndex, run);
    if (options.textMode == SVGTextExportMode::Native && !nativeText &&
        nativeFallbackTexts.insert(op.sourceTag).second) {
      tgfx::Path outline = {};
      if (FirstGlyphOutline(run, &outline, nullptr)) {
        addWarning(
            "Native text cannot reproduce the authored layout without the exact face and layout "
            "state; the final shaped glyphs are emitted instead.",
            "text-native-fallback", SVGDiagnosticAction::Approximated,
            authoredElement(op.sourceTag));
      } else {
        addWarning("No authored text/font family and no glyph outline are available for this run.",
                   "text-unavailable", SVGDiagnosticAction::Rejected,
                   authoredElement(op.sourceTag));
      }
    }
    if (nativeText || canEmitTextRun(op, paintIndex, glyphIndex, run)) {
      tgfx::Path firstPath = {};
      size_t firstPathIndex = 0;
      if (FirstGlyphOutline(run, &firstPath, &firstPathIndex)) {
        firstPath.transform(GlyphMatrix(run, firstPathIndex));
        Geometry runGeometry = {};
        PaintValue runValue = {};
        if (prepareGeometry(firstPath, op.paints[paintIndex], &runGeometry) &&
            !runGeometry.coverage.isEmpty() &&
            preparePaint(op.paintSnapshots[paintIndex], runGeometry, &runValue) &&
            !runValue.empty && (nativeText || !runValue.bake)) {
          if (nativeText) {
            if (!emitNativeText(out, op, paintIndex, glyphIndex, run, runGeometry, runValue,
                                alpha)) {
              return false;
            }
            emittedNative = true;
            glyphIndex += run.glyphCount;
            continue;
          }
          bool textEmitted = false;
          if (!emitTextRun(out, op, paintIndex, glyphIndex, currentRunIndex, run, runGeometry,
                           runValue, alpha, &textEmitted)) {
            return false;
          }
          if (textEmitted) {
            glyphIndex += run.glyphCount;
            continue;
          }
        }
        if (failed()) {
          return false;
        }
      }
    }
    for (size_t index = 0; index < run.glyphCount; index++, glyphIndex++) {
      auto matrix = GlyphMatrix(run, index);
      if (!FiniteMatrix(matrix)) {
        return report("prepared-glyph-transform", "Prepared glyph positions must be finite.", true);
      }
      auto transformKey =
          LeafKey(op, glyphIndex, tgfx::VectorPaintSnapshot::Role::Base, currentLayer());
      bool animatedTransform =
          leafTransformTracks != nullptr && leafTransformTracks->count(transformKey) != 0;
      tgfx::Matrix placement = matrix;
      placement.postConcat(op.matrix);
      if (!FiniteMatrix(placement)) {
        return report("prepared-glyph-transform", "Prepared glyph placement must be finite.", true);
      }
      tgfx::Path path = {};
      if (run.font.hasColor() || !run.font.getPath(run.glyphs[index], &path)) {
        if (animatedTransform) {
          return report("prepared-glyph-transform-track",
                        "A bitmap glyph cannot carry a prepared transform track.", true);
        }
        if (!emitBitmapGlyph(out, op, paintIndex, glyphIndex, run, index, matrix, alpha)) {
          return false;
        }
        continue;
      }
      if (path.isEmpty()) {
        continue;
      }
      if (!animatedTransform) {
        path.transform(matrix);
      }
      Geometry geometry = {};
      if (!prepareGeometry(path, op.paints[paintIndex], &geometry) || geometry.coverage.isEmpty()) {
        if (failed()) {
          return false;
        }
        continue;
      }
      PaintValue value = {};
      auto opacityKey = LeafKey(op, glyphIndex, op.paintSnapshots[paintIndex].role, currentLayer());
      bool hasOpacityTrack =
          leafOpacityTracks != nullptr && leafOpacityTracks->count(opacityKey) != 0;
      if (!preparePaint(op.paintSnapshots[paintIndex], geometry, &value, hasOpacityTrack)) {
        return false;
      }
      if (value.empty) {
        continue;
      }
      // The host transform is the draw placement only: the glyph's own translation is written
      // into x/y, so passing the combined matrix here would apply it twice.
      if (!emitWoff2Glyph(out, op, paintIndex, glyphIndex, run, index, matrix, geometry, value,
                          alpha, op.matrix, allowGlyphText)) {
        return false;
      }
    }
  }
  if (options.textMode == SVGTextExportMode::Native && !emittedNative && !nativeFallbackReported) {
    // Native was requested but no run proved that the target can reproduce the actual layout, so
    // the glyphs were emitted as Fidelity output instead of re-typeset text.
    if (!report("prepared-native-layout-unproven",
                "Native text was requested but the prepared glyph layout cannot be reproduced by "
                "re-typesetting; Fidelity output preserves the actual layout.",
                false, "expanded")) {
      return false;
    }
    nativeFallbackReported = true;
  }
  return checkOutput(out);
}

SVGPreparedEmitResult SVGPreparedEmitter::emitCompiledDraw(XMLBuilder& out,
                                                           const SVGPreparedCompiledRecord& record,
                                                           float layerAlphaMultiplier,
                                                           LayerPlacement placement) {
  if (record.prototype.paints.size() != 1 || record.prototype.paintSnapshots.size() != 1 ||
      record.prototypeFrame == nullptr || shapeAnimations == nullptr) {
    report("prepared-compiled-record-invalid",
           "A compiled leaf requires one complete owned paint and its retained source frame.",
           true);
    return SVGPreparedEmitResult::Failed;
  }
  auto prototype = record.prototype;
  auto& paint = prototype.paints.front();
  auto& snapshot = prototype.paintSnapshots.front();
  if (!record.opacity.initialValue.empty()) {
    snapshot.scopePainterAlpha = 1;
    snapshot.glyphAlpha = 1;
    snapshot.alphaFactors.clear();
  }
  if (!record.paint.initialValue.empty()) {
    if (record.paint.initialValue.size() != 4) {
      report("prepared-compiled-paint-invalid", "A compiled solid paint requires four components.",
             true);
      return SVGPreparedEmitResult::Failed;
    }
    snapshot.shaderIsSolid = true;
    snapshot.shaderSolidColor = {static_cast<float>(record.paint.initialValue[0]),
                                 static_cast<float>(record.paint.initialValue[1]),
                                 static_cast<float>(record.paint.initialValue[2]),
                                 static_cast<float>(record.paint.initialValue[3])};
    snapshot.colorSource.kind = tgfx::VectorColorSnapshot::Kind::Solid;
    snapshot.colorSource.color = snapshot.shaderSolidColor;
    snapshot.colorSource.colorSpace = tgfx::VectorColorSpace::SRGB;
  }
  if (record.strokeWidth.segments.empty() && !record.strokeWidth.initialValue.empty()) {
    paint.stroke.width = static_cast<float>(record.strokeWidth.initialValue.front());
  }
  if (record.pathEffectApplied) {
    paint.pathEffect = nullptr;
  }
  if (record.strokeCoverage || !record.originalGeometry) {
    paint.style = tgfx::PaintStyle::Fill;
    paint.pathEffect = nullptr;
  }
  bool hostedTransform = false;
  size_t hostCount = 0;
  const SVGTransformTrackPlan* hostedTransformPlan = nullptr;
  std::vector<std::string> hostedTransformIds = {};
  SVGTransformTrackPlan transformPlan = {};
  if (!record.transform.segments.empty() && !record.transformParts.empty()) {
    if (!SVGAnimationWriter::SimplifyTransformTrack(record.transform, record.transformParts,
                                                    &transformPlan)) {
      report("prepared-transform-plan-invalid",
             "A compiled transform has no valid SVG operation set.", true);
      return SVGPreparedEmitResult::Failed;
    }
    if (transformPlan.parts.size() > 1) {
      hostedTransform = true;
      std::string base = baseTransform.isIdentity() ? std::string() : MatrixString(baseTransform);
      for (const auto& part : transformPlan.parts) {
        SVGPreparedAttributeContext context = {};
        context.first = part.first;
        context.count = part.count;
        std::string numbers = {};
        if (!SerializeSVGPreparedNumbers(transformPlan.track.initialValue, &numbers, &context)) {
          report("prepared-transform-initial-invalid",
                 "A compiled transform has no valid serialized initial operation.", true);
          return SVGPreparedEmitResult::Failed;
        }
        if (!base.empty()) {
          base += ' ';
        }
        base += part.type + "(" + numbers + ")";
      }
      std::vector<std::string> hostIds = {};
      hostIds.reserve(transformPlan.parts.size());
      for (size_t index = 0; index < transformPlan.parts.size(); ++index) {
        hostIds.push_back(nextDefinition("transformHost"));
      }
      if (!shapeAnimations->OpenTransformHostElements(out, transformPlan, base, hostIds)) {
        report("prepared-transform-host-invalid",
               "A compiled transform could not open its SVG hosts.", true);
        return SVGPreparedEmitResult::Failed;
      }
      hostCount = hostIds.size();
      hostedTransformPlan = &transformPlan;
      hostedTransformIds = std::move(hostIds);
    }
  }
  const auto* previous = compiledRecord;
  const auto* previousFrame = frame;
  bool previousHosted = hostedCompiledTransform;
  const SVGTransformTrackPlan* previousHostedPlan = hostedCompiledTransformPlan;
  std::vector<std::string> previousHostedIds = hostedCompiledTransformIds;
  hostedCompiledTransform = hostedTransform;
  hostedCompiledTransformPlan = hostedTransformPlan;
  hostedCompiledTransformIds = hostedTransformIds;
  compiledRecord = &record;
  frame = record.prototypeFrame.get();
  compiledOutputIds.clear();
  auto result = EmitDraw(out, prototype, record.layerAlphaIncluded ? 1 : layerAlphaMultiplier,
                         placement, record.sourceGlyphOrdinal);
  hostedCompiledTransform = previousHosted;
  hostedCompiledTransformPlan = previousHostedPlan;
  hostedCompiledTransformIds = previousHostedIds;
  compiledRecord = previous;
  frame = previousFrame;
  for (size_t i = 0; i < hostCount; ++i) {
    out.closeElement();
  }
  return result;
}

SVGPreparedEmitResult SVGPreparedEmitter::EmitDraw(XMLBuilder& out, const tgfx::VectorDrawOp& op,
                                                   float layerAlphaMultiplier,
                                                   LayerPlacement placement, size_t glyphOrdinal) {
  if (failed()) {
    if (options.diagnostics != nullptr) {
      bool budgetReported = false;
      for (const auto& diagnostic : *options.diagnostics) {
        if (diagnostic.reasonCode == "budget-exceeded") {
          budgetReported = true;
          break;
        }
      }
      if (!budgetReported) {
        if (budget->failed() && budget->failureReason().find("budget") != std::string::npos) {
          report("budget-exceeded", budget->failureReason(), false);
        } else if (out.failed() || (defs != nullptr && defs->failed())) {
          // A failed XML builder latches the shared output budget before this draw starts. Surface
          // that quota as budget-exceeded so the later prepared-draw-failed summary is not first.
          report("budget-exceeded", "Prepared output exceeded its XML budget.", false);
        }
      }
    }
    return SVGPreparedEmitResult::Failed;
  }
  ScopedAllocationBudget sourceBudget(budget);
  if (contourMode) {
    if (op.paints.size() != op.paintSnapshots.size()) {
      report("prepared-contour-invalid", "Contour paint snapshots must remain complete.", true);
      return SVGPreparedEmitResult::Failed;
    }
    auto contour = op;
    for (size_t index = 0; index < contour.paints.size(); index++) {
      auto& paint = contour.paints[index];
      auto& snapshot = contour.paintSnapshots[index];
      paint.color = tgfx::Color::White();
      paint.blendMode = tgfx::BlendMode::SrcOver;
      snapshot.scopePainterAlpha = 1;
      snapshot.glyphAlpha = 1;
      snapshot.alphaFactors.clear();
      if (snapshot.colorSource.kind != tgfx::VectorColorSnapshot::Kind::ImagePattern) {
        paint.shader = nullptr;
        snapshot.shaderIsSolid = true;
        snapshot.shaderSolidColor = tgfx::Color::White();
        snapshot.colorSource = {};
        snapshot.colorSource.color = tgfx::Color::White();
      }
    }
    SVGPreparedCompiledRecord contourRecord = {};
    const auto* previous = compiledRecord;
    if (previous != nullptr) {
      contourRecord = *previous;
      contourRecord.prototype = contour;
      contourRecord.paint = {};
      contourRecord.opacity = {};
      contourRecord.gradientParams.clear();
      compiledRecord = &contourRecord;
    }
    contourMode = false;
    auto result = EmitDraw(out, contour, 1, placement, glyphOrdinal);
    contourMode = true;
    compiledRecord = previous;
    return result;
  }
  leaves.clear();
  empty = true;
  if (!checkOutput(out)) {
    return SVGPreparedEmitResult::Failed;
  }
  if (op.paints.size() != op.paintSnapshots.size() ||
      (op.shape != nullptr && op.textBlob != nullptr)) {
    report("prepared-draw-invalid", "Prepared draw violates its owned snapshot contract.", true);
    return SVGPreparedEmitResult::Failed;
  }
  if (!FiniteMatrix(op.matrix) || !FiniteMatrix(op.capturedInnerMatrix) ||
      !FiniteMatrix(op.finalMatrix) || !std::isfinite(layerAlphaMultiplier)) {
    report("prepared-draw-nonfinite", "Prepared draw placement must be finite.", true);
    return SVGPreparedEmitResult::Failed;
  }
  if (op.paints.empty()) {
    return SVGPreparedEmitResult::ValidEmpty;
  }
  currentPainter = authoredElement(op.painterTag);
  currentSourceTag = op.sourceTag;
  const auto* sourceElement = authoredElement(op.sourceTag);
  currentSourceIsRectangle =
      sourceElement != nullptr && sourceElement->nodeType() == NodeType::Rectangle;
  currentSourceIsEllipse =
      sourceElement != nullptr && sourceElement->nodeType() == NodeType::Ellipse;
  if (op.matrix.hasPerspective()) {
    report("prepared-projective-placement",
           "Projective draw placement requires a complete isolated layer composition.", true);
    return SVGPreparedEmitResult::Failed;
  }
  resolutionScale = std::max(op.matrix.getMaxScale(), 1.0f);
  if (!std::isfinite(resolutionScale)) {
    report("prepared-placement-scale", "Prepared placement scale overflowed.", true);
    return SVGPreparedEmitResult::Failed;
  }
  if (op.shape == nullptr && op.textBlob == nullptr) {
    report("prepared-draw-geometry", "A painted prepared draw requires actual geometry.", true);
    return SVGPreparedEmitResult::Failed;
  }
  for (const auto& copy : op.copyProvenance) {
    if (!FiniteMatrix(copy.matrix) || !std::isfinite(copy.alpha) || !std::isfinite(copy.progress)) {
      report("prepared-copy-invalid", "Prepared copy provenance must be finite.", true);
      return SVGPreparedEmitResult::Failed;
    }
  }
  for (const auto& origin : op.sourceProvenance) {
    for (const auto& copy : origin.copyProvenance) {
      if (!FiniteMatrix(copy.matrix) || !std::isfinite(copy.alpha) ||
          !std::isfinite(copy.progress)) {
        report("prepared-origin-invalid", "Prepared source lineage must be finite.", true);
        return SVGPreparedEmitResult::Failed;
      }
    }
  }
  const auto target = placement == LayerPlacement::Foreground ? tgfx::LayerPlacement::Foreground
                                                              : tgfx::LayerPlacement::Background;
  // The glyph ordinal belongs to the source geometry, so every paint role of this op consumes the
  // same range instead of stepping the shared run cursor once per paint.
  auto glyphBase = glyphOrdinal != std::numeric_limits<size_t>::max()
                       ? glyphOrdinal
                       : (op.textBlob != nullptr ? TakeGlyphOrdinal(op, &glyphCursors) : 0);
  bool glyphsReserved = false;
  for (size_t index = 0; index < op.paints.size(); index++) {
    const auto& paint = op.paints[index];
    if (paint.placement != target) {
      continue;
    }
    const auto& snapshot = op.paintSnapshots[index];
    if (snapshot.shaderIsSolid && !FiniteColor(snapshot.shaderSolidColor)) {
      report("prepared-folded-color", "Prepared folded shader RGBA must be finite.", true);
      return SVGPreparedEmitResult::Failed;
    }
    auto alpha = snapshot.scopePainterAlpha * snapshot.glyphAlpha * layerAlphaMultiplier;
    if (!std::isfinite(alpha)) {
      report("prepared-leaf-alpha", "Prepared leaf alpha overflowed.", true);
      return SVGPreparedEmitResult::Failed;
    }
    if (BlendString(paint.blendMode) == nullptr) {
      report("prepared-paint-blend", "This paint requires a complete backdrop composition.", true);
      return SVGPreparedEmitResult::Failed;
    }
    if (op.textBlob) {
      if (!glyphsReserved) {
        for (const auto& run : *op.textBlob) {
          if (run.glyphCount > 0 && (run.glyphs == nullptr || run.positions == nullptr ||
                                     !std::isfinite(run.font.getSize()) || run.font.getSize() < 0 ||
                                     !budget->consume(SVGBudgetKind::Glyphs, run.glyphCount))) {
            report("prepared-glyph-run", "Prepared glyph run data is invalid or exceeds its quota.",
                   true);
            return SVGPreparedEmitResult::Failed;
          }
        }
        glyphsReserved = true;
      }
      if (!emitGlyphs(out, op, index, glyphBase, layerAlphaMultiplier)) {
        return SVGPreparedEmitResult::Failed;
      }
      continue;
    }
    Geometry geometry = {};
    if (!prepareGeometry(op.shape->getPath(), paint, &geometry)) {
      return SVGPreparedEmitResult::Failed;
    }
    if (geometry.coverage.isEmpty() && !IsSingularMatrix(op.matrix)) {
      continue;
    }
    PaintValue value = {};
    if (!preparePaint(op.paintSnapshots[index], geometry, &value) ||
        !emitPath(out, op, index, 0, geometry, value, layerAlphaMultiplier, op.matrix)) {
      return SVGPreparedEmitResult::Failed;
    }
  }
  if (out.failed()) {
    report("budget-exceeded", "Prepared output exceeded its XML budget.", true);
    return SVGPreparedEmitResult::Failed;
  }
  if (failed()) {
    return SVGPreparedEmitResult::Failed;
  }
  return empty ? SVGPreparedEmitResult::ValidEmpty : SVGPreparedEmitResult::Output;
}

}  // namespace pagx
