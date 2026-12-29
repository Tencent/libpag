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
//  Unless required by applicable law or agreed to in writing, software distributed under the
//  License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. See the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>
#include "pagx/DocumentAccess.h"
#include "pagx/FontConfig.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXImporter.h"
#include "pagx/SVGExporter.h"
#include "pagx/TextLayout.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/ConicGradient.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/xml/XMLDOM.h"
#include "renderer/LayerBuilder.h"
#include "utils/PAGXImageTestUtils.h"
#include "utils/ProjectPath.h"
#include "utils/TestUtils.h"

namespace pag {
namespace {

pagx::Font* AddSquareGlyphFont(pagx::PAGXDocument* document, float advance) {
  auto* font = document->makeNode<pagx::Font>();
  font->unitsPerEm = 100;
  auto* glyph = document->makeNode<pagx::Glyph>();
  glyph->path = document->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L20 0 L20 20 L0 20 Z");
  glyph->advance = advance;
  font->glyphs = {glyph};
  return font;
}

size_t CountOccurrences(const std::string& text, const std::string& needle) {
  size_t count = 0;
  size_t position = 0;
  while ((position = text.find(needle, position)) != std::string::npos) {
    ++count;
    position += needle.size();
  }
  return count;
}

std::shared_ptr<pagx::PAGXDocument> MakeSolidColorDocument(const pagx::Color& color) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>();
  auto* rect = document->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {40, 40};
  auto* fill = document->makeNode<pagx::Fill>();
  auto* solid = document->makeNode<pagx::SolidColor>();
  solid->color = color;
  fill->color = solid;
  layer->contents = {rect, fill};
  document->layers = {layer};
  return document;
}

std::shared_ptr<pagx::PAGXDocument> MakeFoldedIdDocument(const std::string& id) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>(id);
  auto* rect = document->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {40, 40};
  auto* fill = document->makeNode<pagx::Fill>();
  auto* solid = document->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents = {rect, fill};
  document->layers = {layer};
  return document;
}

struct ParsedSvgColor {
  float red = 0.0f;
  float green = 0.0f;
  float blue = 0.0f;
  bool valid = false;
};

std::string TrimSvgColorToken(const std::string& token) {
  size_t begin = 0;
  while (begin < token.size() && std::isspace(static_cast<unsigned char>(token[begin]))) {
    ++begin;
  }
  size_t end = token.size();
  while (end > begin && std::isspace(static_cast<unsigned char>(token[end - 1]))) {
    --end;
  }
  return token.substr(begin, end - begin);
}

bool ParseSvgColorChannel(const std::string& token, float* channel) {
  if (channel == nullptr || token.empty()) {
    return false;
  }
  const bool percent = token.back() == '%';
  const std::string number = percent ? token.substr(0, token.size() - 1) : token;
  if (number.empty()) {
    return false;
  }
  char* end = nullptr;
  const float value = std::strtof(number.c_str(), &end);
  if (end == number.c_str() || *end != '\0' || !std::isfinite(value)) {
    return false;
  }
  const float maximum = percent ? 100.0f : 255.0f;
  *channel = std::clamp(value / maximum, 0.0f, 1.0f);
  return true;
}

bool ParseSvgHexColor(const std::string& value, ParsedSvgColor* color) {
  if (color == nullptr || value.size() != 7 || value.front() != '#') {
    return false;
  }
  float channels[3] = {};
  for (size_t index = 0; index < 3; ++index) {
    int byte = 0;
    for (size_t offset = 0; offset < 2; ++offset) {
      const char digit = value[1 + index * 2 + offset];
      int nibble = -1;
      if (digit >= '0' && digit <= '9') {
        nibble = digit - '0';
      } else if (digit >= 'a' && digit <= 'f') {
        nibble = digit - 'a' + 10;
      } else if (digit >= 'A' && digit <= 'F') {
        nibble = digit - 'A' + 10;
      }
      if (nibble < 0) {
        return false;
      }
      byte = byte * 16 + nibble;
    }
    channels[index] = static_cast<float>(byte) / 255.0f;
  }
  color->red = channels[0];
  color->green = channels[1];
  color->blue = channels[2];
  color->valid = true;
  return true;
}

bool ParseSvgRgbColor(const std::string& value, ParsedSvgColor* color) {
  if (color == nullptr || value.rfind("rgb(", 0) != 0 || value.back() != ')') {
    return false;
  }
  const std::string body = value.substr(4, value.size() - 5);
  std::string tokens[3] = {};
  size_t tokenCount = 0;
  size_t start = 0;
  while (start <= body.size()) {
    const auto comma = body.find(',', start);
    const auto end = comma == std::string::npos ? body.size() : comma;
    if (tokenCount >= 3) {
      return false;
    }
    tokens[tokenCount++] = TrimSvgColorToken(body.substr(start, end - start));
    if (comma == std::string::npos) {
      break;
    }
    start = comma + 1;
  }
  if (tokenCount != 3) {
    return false;
  }
  float channels[3] = {};
  for (size_t index = 0; index < 3; ++index) {
    if (!ParseSvgColorChannel(tokens[index], &channels[index])) {
      return false;
    }
  }
  color->red = channels[0];
  color->green = channels[1];
  color->blue = channels[2];
  color->valid = true;
  return true;
}

ParsedSvgColor ParseSvgFillColor(const std::string& svg) {
  ParsedSvgColor color = {};
  const std::string prefix = "fill=\"";
  auto position = svg.find(prefix);
  if (position == std::string::npos) {
    return color;
  }
  position += prefix.size();
  const auto end = svg.find('"', position);
  if (end == std::string::npos) {
    return color;
  }
  const std::string value = svg.substr(position, end - position);
  if (!ParseSvgHexColor(value, &color)) {
    ParseSvgRgbColor(value, &color);
  }
  return color;
}

pagx::Layer* FindOwnerLayer(const std::vector<pagx::Layer*>& layers, const pagx::Element* target) {
  for (auto* layer : layers) {
    if (layer == nullptr) {
      continue;
    }
    for (auto* element : layer->contents) {
      if (element == target) {
        return layer;
      }
    }
    auto* nested = FindOwnerLayer(layer->children, target);
    if (nested != nullptr) {
      return nested;
    }
  }
  return nullptr;
}

const pagx::DOMNode* FindSvgElementById(const pagx::DOMNode& node, const std::string& id) {
  if (node.type == pagx::DOMNodeType::Element) {
    const auto* value = node.findAttribute("id");
    if (value != nullptr && *value == id) {
      return &node;
    }
  }
  for (auto child = node.firstChild; child != nullptr; child = child->nextSibling) {
    if (child->type != pagx::DOMNodeType::Element) {
      continue;
    }
    const auto* found = FindSvgElementById(*child, id);
    if (found != nullptr) {
      return found;
    }
  }
  return nullptr;
}

size_t CountSvgLeafAttribute(const pagx::DOMNode& node, const std::string& name,
                             const std::string& value) {
  if (node.type != pagx::DOMNodeType::Element) {
    return 0;
  }
  size_t count = 0;
  bool hasElementChild = false;
  for (auto child = node.firstChild; child != nullptr; child = child->nextSibling) {
    if (child->type != pagx::DOMNodeType::Element) {
      continue;
    }
    hasElementChild = true;
    count += CountSvgLeafAttribute(*child, name, value);
  }
  if (hasElementChild) {
    return count;
  }
  const auto* attribute = node.findAttribute(name);
  return attribute != nullptr && *attribute == value ? 1 : 0;
}

bool SvgSubtreeHasAttribute(const pagx::DOMNode& node, const std::string& name,
                            const std::string& value) {
  if (node.type != pagx::DOMNodeType::Element) {
    return false;
  }
  const auto* attribute = node.findAttribute(name);
  if (attribute != nullptr && *attribute == value) {
    return true;
  }
  for (auto child = node.firstChild; child != nullptr; child = child->nextSibling) {
    if (SvgSubtreeHasAttribute(*child, name, value)) {
      return true;
    }
  }
  return false;
}

}  // namespace

PAGX_TEST(PAGXPreparedSVGTest, OwnedSolidPaintsKeepBaseAndOverlayAlphaIndependent) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* font = AddSquareGlyphFont(document.get(), 20);
  auto* text = document->makeNode<pagx::Text>();
  text->position = {20, 40};
  text->fontSize = 100;
  auto* run = document->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 100;
  run->glyphs = {1};
  run->positions = {{0, 0}};
  text->glyphRuns = {run};
  auto* selector = document->makeNode<pagx::RangeSelector>();
  selector->weight = 0.5f;
  auto* modifier = document->makeNode<pagx::TextModifier>();
  modifier->fillColor = pagx::Color{1, 0, 0, 1};
  modifier->selectors = {selector};
  auto* fill = document->makeNode<pagx::Fill>();
  auto* color = document->makeNode<pagx::SolidColor>();
  color->color = {0, 0, 1, 1};
  fill->color = color;
  auto* layer = document->makeNode<pagx::Layer>();
  layer->contents = {text, modifier, fill};
  document->layers = {layer};

  pagx::SVGExportOptions options = {};
  options.exportAnimation = false;
  options.embedFontsAsWoff2 = false;
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  options.includeProvenance = true;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("data-role=\"base\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("data-role=\"overlay\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("fill=\"#0000FF\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("fill=\"#FF0000\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("fill-opacity=\"0.5\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXPreparedSVGTest, OwnedRGBAKeepsNonByteAlignedAndExtendedColorComponents) {
  constexpr float channelTolerance = 1.0f / 255.0f + 1e-4f;
  auto first = MakeSolidColorDocument(pagx::Color{0.5f, 0.25f, 1, 0.5f});
  auto svg = pagx::SVGExporter::ToSVG(*first);
  ASSERT_FALSE(svg.empty()) << svg;
  auto firstFill = ParseSvgFillColor(svg);
  ASSERT_TRUE(firstFill.valid) << svg;
  EXPECT_NEAR(firstFill.red, 0.5f, channelTolerance) << svg;
  EXPECT_NEAR(firstFill.green, 0.25f, channelTolerance) << svg;
  EXPECT_NEAR(firstFill.blue, 1.0f, channelTolerance) << svg;
  EXPECT_NE(svg.find("fill-opacity=\"0.5\""), std::string::npos) << svg;

  auto extended = MakeSolidColorDocument(pagx::Color{2, -1, 0, 1});
  auto extendedSvg = pagx::SVGExporter::ToSVG(*extended);
  ASSERT_FALSE(extendedSvg.empty()) << extendedSvg;
  auto extendedFill = ParseSvgFillColor(extendedSvg);
  ASSERT_TRUE(extendedFill.valid) << extendedSvg;
  EXPECT_NEAR(extendedFill.red, 1.0f, channelTolerance) << extendedSvg;
  EXPECT_NEAR(extendedFill.green, 0.0f, channelTolerance) << extendedSvg;
  EXPECT_NEAR(extendedFill.blue, 0.0f, channelTolerance) << extendedSvg;
  EXPECT_EQ(extendedSvg.find("fill-opacity"), std::string::npos) << extendedSvg;
}

PAGX_TEST(PAGXPreparedSVGTest, PainterBeforeTextModifierConsumesFinalGlyphState) {
  auto document = pagx::PAGXDocument::Make(200, 200);
  auto* font = document->makeNode<pagx::Font>("font");
  font->unitsPerEm = 1000;
  auto* glyph = document->makeNode<pagx::Glyph>();
  glyph->path = document->makeNode<pagx::PathData>();
  glyph->path->moveTo(0, 0);
  glyph->path->lineTo(400, 0);
  glyph->path->lineTo(400, 800);
  glyph->path->lineTo(0, 800);
  glyph->path->close();
  glyph->advance = 500;
  font->glyphs = {glyph};
  auto* text = document->makeNode<pagx::Text>("text");
  text->baseline = pagx::TextBaseline::Alphabetic;
  auto* run = document->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 40;
  run->glyphs = {1, 1};
  run->positions = {{20, 30}, {40, 30}};
  text->glyphRuns = {run};
  auto* color = document->makeNode<pagx::SolidColor>();
  color->color = {1, 0, 0, 1};
  auto* fill = document->makeNode<pagx::Fill>();
  fill->color = color;
  auto* modifier = document->makeNode<pagx::TextModifier>();
  modifier->fillColor = pagx::Color{0, 0, 1, 0.5f};
  modifier->position = {20, 10};
  modifier->alpha = 0.5f;
  auto* layer = document->makeNode<pagx::Layer>("layer");
  layer->contents = {text, fill, modifier};
  document->layers = {layer};

  pagx::SVGExportOptions options = {};
  options.exportAnimation = false;
  options.embedFontsAsWoff2 = false;
  options.includeProvenance = true;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("data-role=\"base\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("data-role=\"overlay\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("fill-opacity=\"0.5\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("fill-opacity=\"0.25\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXPreparedSVGTest, BitmapGlyphKeepsOriginalResourceAndExactImageOffsetUnderVectorOnly) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* font = document->makeNode<pagx::Font>();
  font->unitsPerEm = 1;
  auto* glyph = document->makeNode<pagx::Glyph>();
  glyph->image = MakeTestPNGImage(document.get());
  glyph->offset = {3, 5};
  glyph->advance = 1;
  font->glyphs = {glyph};
  auto* text = document->makeNode<pagx::Text>();
  text->position = {20, 30};
  auto* run = document->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 2;
  run->glyphs = {1};
  text->glyphRuns = {run};
  auto* fill = document->makeNode<pagx::Fill>();
  auto* color = document->makeNode<pagx::SolidColor>();
  color->color = {0, 0, 0, 1};
  fill->color = color;
  auto* layer = document->makeNode<pagx::Layer>();
  layer->contents = {text, fill};
  document->layers = {layer};

  pagx::SVGExportOptions options = {};
  options.exportAnimation = false;
  options.staticPolicy = pagx::SVGStaticExportPolicy::VectorOnly;
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  options.embedFontsAsWoff2 = false;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<image"), std::string::npos) << svg;
  EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos) << svg;
  EXPECT_NE(svg.find("transform=\"matrix(2 0 0 2 26 40)\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("width=\"2\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("height=\"2\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXPreparedSVGTest, GeometryGlyphAndBakeBudgetsRejectBeforeOutput) {
  {
    auto document = pagx::PAGXDocument::Make(100, 100);
    auto* layer = document->makeNode<pagx::Layer>();
    auto* path = document->makeNode<pagx::Path>();
    path->data = document->makeNode<pagx::PathData>();
    *path->data = pagx::PathDataFromSVGString("M0 0 L20 0 L20 20 L0 20 Z");
    layer->contents = {path};
    document->layers = {layer};
    pagx::SVGExportOptions options = {};
    options.budget.maxGeometryPoints = 1;
    std::vector<pagx::SVGDiagnostic> diagnostics = {};
    options.diagnostics = &diagnostics;
    auto svg = pagx::SVGExporter::ToSVG(*document, options);
    EXPECT_TRUE(svg.empty());
    ASSERT_FALSE(diagnostics.empty());
    EXPECT_EQ(diagnostics.front().reasonCode, "budget-exceeded");
  }
  {
    auto document = pagx::PAGXDocument::Make(100, 100);
    auto* font = AddSquareGlyphFont(document.get(), 20);
    auto* text = document->makeNode<pagx::Text>();
    auto* run = document->makeNode<pagx::GlyphRun>();
    run->font = font;
    run->fontSize = 20;
    run->glyphs = {1, 1};
    text->glyphRuns = {run};
    auto* layer = document->makeNode<pagx::Layer>();
    layer->contents = {text};
    document->layers = {layer};
    pagx::SVGExportOptions options = {};
    options.budget.maxGlyphs = 1;
    std::vector<pagx::SVGDiagnostic> diagnostics = {};
    options.diagnostics = &diagnostics;
    auto svg = pagx::SVGExporter::ToSVG(*document, options);
    EXPECT_TRUE(svg.empty());
    ASSERT_FALSE(diagnostics.empty());
    EXPECT_EQ(diagnostics.front().reasonCode, "budget-exceeded");
  }
  {
    auto document = pagx::PAGXDocument::Make(100, 100);
    auto* layer = document->makeNode<pagx::Layer>();
    auto* rect = document->makeNode<pagx::Rectangle>();
    rect->position = {50, 50};
    rect->size = {40, 40};
    auto* gradient = document->makeNode<pagx::ConicGradient>();
    gradient->center = {50, 50};
    auto* first = document->makeNode<pagx::ColorStop>();
    first->offset = 0;
    first->color = {1, 0, 0, 1};
    auto* last = document->makeNode<pagx::ColorStop>();
    last->offset = 1;
    last->color = {0, 0, 1, 1};
    gradient->colorStops = {first, last};
    auto* fill = document->makeNode<pagx::Fill>();
    fill->color = gradient;
    layer->contents = {rect, fill};
    document->layers = {layer};
    pagx::SVGExportOptions options = {};
    options.staticPolicy = pagx::SVGStaticExportPolicy::VectorOnly;
    std::vector<pagx::SVGDiagnostic> diagnostics = {};
    options.diagnostics = &diagnostics;
    auto svg = pagx::SVGExporter::ToSVG(*document, options);
    EXPECT_TRUE(svg.empty());
    ASSERT_FALSE(diagnostics.empty());
    EXPECT_EQ(diagnostics.front().action, pagx::SVGDiagnosticAction::Rejected);
  }
}

PAGX_TEST(PAGXPreparedSVGTest, FoldedLayerIdOmitsIllegalIdAndKeepsLegalId) {
  auto illegalDocument = MakeFoldedIdDocument("2:86");
  auto illegal = pagx::SVGExporter::ToSVG(*illegalDocument);
  ASSERT_FALSE(illegal.empty()) << illegal;
  EXPECT_EQ(illegal.find(" id=\""), std::string::npos) << illegal;
  EXPECT_EQ(illegal.find("2:86"), std::string::npos) << illegal;
  EXPECT_EQ(illegal.find("pagx_id_"), std::string::npos) << illegal;

  auto legalDocument = MakeFoldedIdDocument("abc");
  auto legal = pagx::SVGExporter::ToSVG(*legalDocument);
  ASSERT_FALSE(legal.empty()) << legal;
  EXPECT_NE(legal.find("id=\"abc\""), std::string::npos) << legal;
  EXPECT_EQ(legal.find("pagx_id_"), std::string::npos) << legal;
}

PAGX_TEST(PAGXPreparedSVGTest, CrossInstanceTextKeepsEachCompositionCopy) {
  auto document = pagx::PAGXDocument::Make(200, 100);
  auto* font = AddSquareGlyphFont(document.get(), 20);
  auto* text = document->makeNode<pagx::Text>("text");
  text->position = {10, 10};
  auto* run = document->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 100;
  run->glyphs = {1};
  run->positions = {{0, 0}};
  text->glyphRuns = {run};
  auto* fill = document->makeNode<pagx::Fill>("fill");
  auto* color = document->makeNode<pagx::SolidColor>("color");
  color->color = {1, 0, 0, 1};
  fill->color = color;
  auto* inner = document->makeNode<pagx::Layer>("inner");
  inner->contents = {text, fill};
  auto* composition = document->makeNode<pagx::Composition>("comp");
  composition->layers = {inner};
  auto* first = document->makeNode<pagx::Layer>("first");
  first->composition = composition;
  auto* second = document->makeNode<pagx::Layer>("second");
  second->matrix = pagx::Matrix::Translate(80, 20);
  second->composition = composition;
  document->layers = {first, second};

  pagx::SVGExportOptions options = {};
  options.exportAnimation = false;
  options.embedFontsAsWoff2 = false;
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<path"), 2u) << svg;
  EXPECT_EQ(svg.find("<text"), std::string::npos) << svg;
  EXPECT_NE(svg.find("matrix(1 0 0 1 80 20)"), std::string::npos) << svg;
}

PAGX_TEST(PAGXPreparedSVGTest, Woff2GlyphOffsetAndDesignUnitsDriveTextOrigin) {
  auto document = pagx::PAGXDocument::Make(200, 200);
  auto* font = document->makeNode<pagx::Font>("font");
  font->unitsPerEm = 1000;
  auto* glyph = document->makeNode<pagx::Glyph>();
  glyph->path = document->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L400 0 L400 800 L0 800 Z");
  glyph->advance = 500;
  glyph->offset = {100, 200};
  font->glyphs = {glyph};
  auto* text = document->makeNode<pagx::Text>("text");
  text->text = "A";
  text->fontFamily = "VectorFont";
  text->fontSize = 40;
  auto* run = document->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 40;
  run->glyphs = {1};
  run->xOffsets = {20};
  run->y = 30;
  text->glyphRuns = {run};
  auto* fill = document->makeNode<pagx::Fill>("fill");
  auto* color = document->makeNode<pagx::SolidColor>("color");
  color->color = {0, 0, 0, 1};
  fill->color = color;
  auto* layer = document->makeNode<pagx::Layer>("layer");
  layer->contents = {text, fill};
  document->layers = {layer};

  pagx::SVGExportOptions options = {};
  options.exportAnimation = false;
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  options.embedFontsAsWoff2 = true;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("@font-face"), std::string::npos) << svg;
  EXPECT_NE(svg.find("data:font/woff2;base64,"), std::string::npos) << svg;
  EXPECT_NE(svg.find("<text"), std::string::npos) << svg;
  EXPECT_NE(svg.find(" x=\"20\""), std::string::npos) << svg;
  EXPECT_NE(svg.find(" y=\"30\""), std::string::npos) << svg;
  EXPECT_NE(svg.find(" font-size=\"40\""), std::string::npos) << svg;
  EXPECT_NE(svg.find(">A</text>"), std::string::npos) << svg;
}

PAGX_TEST(PAGXPreparedSVGTest, RuntimeLayoutModifierStrokeOverrideReplacesTransparentStroke) {
  auto document = pagx::PAGXImporter::FromFile(
      ProjectPath::Absolute("resources/pagx_to_html/text_modifier_advanced.pagx"));
  ASSERT_NE(document, nullptr);
  pagx::FontConfig fontConfig;
  const auto fontPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  fontConfig.registerFont(fontPath, 0, "Arial", "Regular");
  fontConfig.registerFont(fontPath, 0, "Arial", "Bold");
  document->applyLayout(&fontConfig);

  pagx::Text* strokeText = nullptr;
  pagx::Text* diffText = nullptr;
  for (const auto& node : document->nodes) {
    if (node == nullptr || node->nodeType() != pagx::NodeType::Text) {
      continue;
    }
    auto* text = static_cast<pagx::Text*>(node.get());
    if (text->text == "STROKE") {
      strokeText = text;
    } else if (text->text == "DIFF") {
      diffText = text;
    }
  }
  ASSERT_NE(strokeText, nullptr);
  ASSERT_NE(diffText, nullptr);
  ASSERT_TRUE(strokeText->glyphRuns.empty());
  ASSERT_TRUE(diffText->glyphRuns.empty());
  const auto* strokeRuns = pagx::LayerBuilder::GetLayoutGlyphRuns(strokeText);
  const auto* diffRuns = pagx::LayerBuilder::GetLayoutGlyphRuns(diffText);
  ASSERT_NE(strokeRuns, nullptr);
  ASSERT_NE(diffRuns, nullptr);
  ASSERT_FALSE(strokeRuns->empty());
  ASSERT_FALSE(diffRuns->empty());
  size_t strokeGlyphCount = 0;
  for (const auto& run : *strokeRuns) {
    ASSERT_NE(run.font.getTypeface(), nullptr);
    strokeGlyphCount += run.glyphs.size();
  }
  ASSERT_GT(strokeGlyphCount, 0u);
  size_t diffGlyphCount = 0;
  for (const auto& run : *diffRuns) {
    ASSERT_NE(run.font.getTypeface(), nullptr);
    diffGlyphCount += run.glyphs.size();
  }
  ASSERT_GT(diffGlyphCount, 0u);
  auto* strokeLayer = FindOwnerLayer(document->layers, strokeText);
  auto* diffLayer = FindOwnerLayer(document->layers, diffText);
  ASSERT_NE(strokeLayer, nullptr);
  ASSERT_NE(diffLayer, nullptr);
  pagx::detail::DocumentAccess::RegisterNode(*document, strokeLayer, "stroke_case");
  pagx::detail::DocumentAccess::RegisterNode(*document, diffLayer, "diff_case");

  pagx::SVGExportOptions options = {};
  options.exportAnimation = false;
  options.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  options.textMode = pagx::SVGTextExportMode::Native;
  options.fontConfig = &fontConfig;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty());
  EXPECT_EQ(svg.find("<image"), std::string::npos) << svg;
  EXPECT_NE(svg.find("<text"), std::string::npos) << svg;
  auto dom = pagx::XMLDOM::Make(reinterpret_cast<const uint8_t*>(svg.data()), svg.size());
  ASSERT_NE(dom, nullptr) << svg;
  auto root = dom->getRootNode();
  ASSERT_NE(root, nullptr) << svg;
  const auto* bestEffortStroke = FindSvgElementById(*root, strokeLayer->id);
  const auto* bestEffortDiff = FindSvgElementById(*root, diffLayer->id);
  ASSERT_NE(bestEffortStroke, nullptr) << svg;
  ASSERT_NE(bestEffortDiff, nullptr) << svg;
  EXPECT_FALSE(SvgSubtreeHasAttribute(*bestEffortStroke, "stroke-opacity", "0")) << svg;
  EXPECT_FALSE(SvgSubtreeHasAttribute(*bestEffortStroke, "stroke", "#000000")) << svg;
  EXPECT_EQ(CountSvgLeafAttribute(*bestEffortStroke, "stroke", "#EF4444"), strokeGlyphCount) << svg;
  EXPECT_GT(CountSvgLeafAttribute(*bestEffortStroke, "stroke-width", "2"), 0u) << svg;
  EXPECT_GT(CountSvgLeafAttribute(*bestEffortStroke, "fill", "#F59E0B"), 0u) << svg;
  EXPECT_GT(CountSvgLeafAttribute(*bestEffortDiff, "fill", "#10B981"), 0u) << svg;

  pagx::SVGExportOptions defaultOptions = {};
  defaultOptions.exportAnimation = false;
  defaultOptions.textMode = pagx::SVGTextExportMode::Native;
  defaultOptions.fontConfig = &fontConfig;
  auto defaultSvg = pagx::SVGExporter::ToSVG(*document, defaultOptions);
  ASSERT_FALSE(defaultSvg.empty());
  auto defaultDom =
      pagx::XMLDOM::Make(reinterpret_cast<const uint8_t*>(defaultSvg.data()), defaultSvg.size());
  ASSERT_NE(defaultDom, nullptr) << defaultSvg;
  auto defaultRoot = defaultDom->getRootNode();
  ASSERT_NE(defaultRoot, nullptr) << defaultSvg;
  const auto* defaultStroke = FindSvgElementById(*defaultRoot, strokeLayer->id);
  const auto* defaultDiff = FindSvgElementById(*defaultRoot, diffLayer->id);
  ASSERT_NE(defaultStroke, nullptr) << defaultSvg;
  ASSERT_NE(defaultDiff, nullptr) << defaultSvg;
  EXPECT_FALSE(SvgSubtreeHasAttribute(*defaultStroke, "stroke-opacity", "0")) << defaultSvg;
  EXPECT_FALSE(SvgSubtreeHasAttribute(*defaultStroke, "stroke", "#000000")) << defaultSvg;
  EXPECT_EQ(CountSvgLeafAttribute(*defaultStroke, "stroke", "#EF4444"), strokeGlyphCount)
      << defaultSvg;
  EXPECT_EQ(CountSvgLeafAttribute(*defaultStroke, "stroke-width", "2"), strokeGlyphCount)
      << defaultSvg;
  EXPECT_GT(CountSvgLeafAttribute(*defaultStroke, "fill", "#F59E0B"), 0u) << defaultSvg;
  EXPECT_EQ(CountSvgLeafAttribute(*defaultDiff, "fill", "#10B981"), diffGlyphCount) << defaultSvg;
}

}  // namespace pag
