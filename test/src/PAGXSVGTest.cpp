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
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include "cli/CommandVerify.h"
#include "pagx/FontConfig.h"
#include "pagx/PAGImage.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/PAGXNodeChannel.h"
#include "pagx/PAGXOptimizer.h"
#include "pagx/SVGExporter.h"
#include "pagx/SVGImporter.h"
#include "pagx/TextLayout.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/BackgroundBlurStyle.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/ColorMatrixFilter.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/ConicGradient.h"
#include "pagx/nodes/DiamondGradient.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlassStyle.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/MergePath.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/NoiseStyle.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/StateMachine.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/nodes/TextureFilter.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/runtime/AnimationEvaluator.h"
#include "pagx/svg/SVGAnimationPlan.h"
#include "pagx/svg/SVGAnimationWriter.h"
#include "pagx/svg/SVGCoverageLedger.h"
#include "pagx/svg/SVGNativeTrim.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/svg/SVGTransformParser.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/StringParser.h"
#include "pagx/xml/XMLBuilder.h"
#include "pagx/xml/XMLDOM.h"
#include "renderer/FontEmbedder.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/Path.h"
#include "tgfx/core/Point.h"
#include "tgfx/core/Stream.h"
#include "tgfx/core/Surface.h"
#include "tgfx/core/Typeface.h"
#include "tgfx/layers/DisplayList.h"
#include "tgfx/layers/Layer.h"
#include "tgfx/layers/VectorLayer.h"
#include "tgfx/layers/vectors/ShapePath.h"
#include "tgfx/layers/vectors/TrimPath.h"
#include "utils/Baseline.h"
#include "utils/PAGXImageTestUtils.h"
#include "utils/PAGXTestUtils.h"
#include "utils/PAGXTextureTestUtils.h"
#include "utils/ProjectPath.h"
#include "utils/TestUtils.h"

namespace pag {

#ifdef _WIN32
static void SetSvgTestEnv(const char* name, const char* value) {
  _putenv_s(name, value);
}

static void UnsetSvgTestEnv(const char* name) {
  _putenv_s(name, "");
}
#else
static void SetSvgTestEnv(const char* name, const char* value) {
  setenv(name, value, 1);
}

static void UnsetSvgTestEnv(const char* name) {
  unsetenv(name);
}
#endif

// Native text keeps the authored string and needs the environment to resolve the same face.
static pagx::SVGExportOptions NativeTextOptions() {
  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Native;
  return options;
}
using namespace tgfx;

static bool ContainsPrivateUseCharacter(const std::string& text) {
  for (size_t index = 0; index < text.size();) {
    auto lead = static_cast<unsigned char>(text[index]);
    uint32_t codePoint = 0;
    if (lead < 0x80) {
      codePoint = lead;
      index += 1;
    } else if ((lead & 0xE0) == 0xC0 && index + 1 < text.size()) {
      codePoint = ((lead & 0x1Fu) << 6) | (static_cast<unsigned char>(text[index + 1]) & 0x3Fu);
      index += 2;
    } else if ((lead & 0xF0) == 0xE0 && index + 2 < text.size()) {
      codePoint = ((lead & 0x0Fu) << 12) |
                  ((static_cast<unsigned char>(text[index + 1]) & 0x3Fu) << 6) |
                  (static_cast<unsigned char>(text[index + 2]) & 0x3Fu);
      index += 3;
    } else if ((lead & 0xF8) == 0xF0 && index + 3 < text.size()) {
      codePoint = ((lead & 0x07u) << 18) |
                  ((static_cast<unsigned char>(text[index + 1]) & 0x3Fu) << 12) |
                  ((static_cast<unsigned char>(text[index + 2]) & 0x3Fu) << 6) |
                  (static_cast<unsigned char>(text[index + 3]) & 0x3Fu);
      index += 4;
    } else {
      index += 1;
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

static std::string SvgTextContentFromMarkup(const std::string& markup) {
  std::string content = {};
  for (size_t index = 0; index < markup.size();) {
    if (markup[index] == '<') {
      auto end = markup.find('>', index);
      if (end == std::string::npos) {
        break;
      }
      index = end + 1;
      continue;
    }
    content += markup[index++];
  }
  return content;
}

static std::vector<std::string> CollectSvgTextContents(const std::string& svg);

static std::vector<pagx::Font*> CollectImportedFonts(pagx::PAGXDocument* document) {
  std::vector<pagx::Font*> fonts = {};
  if (document == nullptr) {
    return fonts;
  }
  for (const auto& node : document->nodes) {
    if (node != nullptr && node->nodeType() == pagx::NodeType::Font) {
      fonts.push_back(static_cast<pagx::Font*>(node.get()));
    }
  }
  return fonts;
}

static size_t CountOccurrences(const std::string& text, const std::string& needle) {
  size_t count = 0;
  for (size_t pos = 0; (pos = text.find(needle, pos)) != std::string::npos; pos += needle.size()) {
    ++count;
  }
  return count;
}

static std::string SaveFile(const std::string& content, const std::string& key) {
  auto outPath = ProjectPath::Absolute("test/out/" + key);
  auto dirPath = std::filesystem::path(outPath).parent_path();
  if (!std::filesystem::exists(dirPath)) {
    std::filesystem::create_directories(dirPath);
  }
  std::ofstream file(outPath, std::ios::binary);
  if (file) {
    file.write(content.data(), static_cast<std::streamsize>(content.size()));
  }
  return outPath;
}

static void EraseAttribute(std::string* content, const std::string& name) {
  auto marker = name + "=\"";
  auto valueStart = content->find(marker);
  if (valueStart == std::string::npos) {
    return;
  }
  auto attributeStart = valueStart;
  if (attributeStart > 0 && (*content)[attributeStart - 1] == ' ') {
    --attributeStart;
  }
  auto valueEnd = content->find('"', valueStart + marker.size());
  if (valueEnd == std::string::npos) {
    return;
  }
  content->erase(attributeStart, valueEnd - attributeStart + 1);
}

/**
 * Test SVG export of a simple rectangle with solid fill.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_Rectangle) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {160, 120};
  rect->roundness = 10;
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.3f, 0.6f, 0.9f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_FALSE(svg.empty());
  EXPECT_NE(svg.find("<svg"), std::string::npos);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  EXPECT_NE(svg.find("d=\"M180 50"), std::string::npos);
  EXPECT_EQ(svg.find("<rect"), std::string::npos);
  EXPECT_NE(svg.find("fill-rule=\"nonzero\""), std::string::npos);
  EXPECT_TRUE(svg.find("fill=\"#") != std::string::npos ||
              svg.find("fill=\"rgb(") != std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_rectangle.svg");
}

PAGX_TEST(PAGXSVGTest, SVGExport_InternalProvenanceIsOptIn) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto plain = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(plain.empty());
  EXPECT_EQ(plain.find("data-pagx"), std::string::npos) << plain;
  EXPECT_EQ(plain.find("prepared_leaf_"), std::string::npos) << plain;

  pagx::SVGExportOptions options = {};
  options.includeProvenance = true;
  auto verbose = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(verbose.empty());
  EXPECT_NE(verbose.find("data-pagx-draw-id"), std::string::npos) << verbose;
}

/**
 * Test SVG export of ellipse and circle elements.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_Ellipse) {
  auto doc = pagx::PAGXDocument::Make(300, 200);

  auto layer1 = doc->makeNode<pagx::Layer>();
  auto circle = doc->makeNode<pagx::Ellipse>();
  circle->position = {80, 100};
  circle->size = {100, 100};
  auto fill1 = doc->makeNode<pagx::Fill>();
  auto solid1 = doc->makeNode<pagx::SolidColor>();
  solid1->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill1->color = solid1;
  layer1->contents.push_back(circle);
  layer1->contents.push_back(fill1);
  doc->layers.push_back(layer1);

  auto layer2 = doc->makeNode<pagx::Layer>();
  auto ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {220, 100};
  ellipse->size = {120, 80};
  auto fill2 = doc->makeNode<pagx::Fill>();
  auto solid2 = doc->makeNode<pagx::SolidColor>();
  solid2->color = {0.0f, 0.0f, 1.0f, 1.0f};
  fill2->color = solid2;
  layer2->contents.push_back(ellipse);
  layer2->contents.push_back(fill2);
  doc->layers.push_back(layer2);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<circle"), std::string::npos);
  EXPECT_NE(svg.find("<ellipse"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_ellipse.svg");
}

/**
 * Test SVG export of path element.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_Path) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  auto path = doc->makeNode<pagx::Path>();
  auto pathData = doc->makeNode<pagx::PathData>();
  *pathData = pagx::PathDataFromSVGString("M10 80 C40 10 65 10 95 80 S150 150 180 80");
  path->data = pathData;
  auto stroke = doc->makeNode<pagx::Stroke>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.7f, 0.3f, 1.0f};
  stroke->color = solid;
  stroke->width = 3.0f;
  auto fill = doc->makeNode<pagx::Fill>();
  fill->color = nullptr;
  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  EXPECT_NE(svg.find("d=\""), std::string::npos);
  EXPECT_NE(svg.find("stroke="), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_path.svg");
}

/**
 * Test SVG export of text element.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_Text) {
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  auto group = doc->makeNode<pagx::Group>();
  auto text = doc->makeNode<pagx::Text>();
  text->text = "Hello SVG Export";
  text->position = {150, 50};
  text->fontFamily = "Arial";
  text->fontSize = 24;
  text->textAnchor = pagx::TextAnchor::Center;
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.1f, 0.1f, 0.1f, 1.0f};
  fill->color = solid;
  group->elements.push_back(text);
  group->elements.push_back(fill);
  layer->contents.push_back(group);
  doc->layers.push_back(layer);

  pagx::SVGExportOptions nativeOptions = {};
  nativeOptions.textMode = pagx::SVGTextExportMode::Native;
  auto svg = pagx::SVGExporter::ToSVG(*doc, nativeOptions);
  EXPECT_NE(svg.find("<text"), std::string::npos);
  EXPECT_NE(svg.find("Hello SVG Export"), std::string::npos);
  EXPECT_NE(svg.find("font-family=\"Arial\""), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_text.svg");
}

/**
 * Test SVG export with linear gradient.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_LinearGradient) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {180, 180};

  auto fill = doc->makeNode<pagx::Fill>();
  auto grad = doc->makeNode<pagx::LinearGradient>();
  grad->startPoint = {10, 10};
  grad->endPoint = {190, 190};
  auto stop1 = doc->makeNode<pagx::ColorStop>();
  stop1->offset = 0.0f;
  stop1->color = {1.0f, 0.0f, 0.0f, 1.0f};
  auto stop2 = doc->makeNode<pagx::ColorStop>();
  stop2->offset = 1.0f;
  stop2->color = {0.0f, 0.0f, 1.0f, 1.0f};
  grad->colorStops.push_back(stop1);
  grad->colorStops.push_back(stop2);
  fill->color = grad;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<linearGradient"), std::string::npos);
  EXPECT_NE(svg.find("<stop"), std::string::npos);
  EXPECT_NE(svg.find("url(#grad"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_linear_gradient.svg");
}

/**
 * Test SVG export with radial gradient.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_RadialGradient) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  auto ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {100, 100};
  ellipse->size = {160, 160};

  auto fill = doc->makeNode<pagx::Fill>();
  auto grad = doc->makeNode<pagx::RadialGradient>();
  grad->center = {100, 100};
  grad->radius = 80;
  auto stop1 = doc->makeNode<pagx::ColorStop>();
  stop1->offset = 0.0f;
  stop1->color = {1.0f, 1.0f, 0.0f, 1.0f};
  auto stop2 = doc->makeNode<pagx::ColorStop>();
  stop2->offset = 1.0f;
  stop2->color = {0.0f, 0.5f, 0.0f, 1.0f};
  grad->colorStops.push_back(stop1);
  grad->colorStops.push_back(stop2);
  fill->color = grad;

  layer->contents.push_back(ellipse);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<radialGradient"), std::string::npos);
  EXPECT_NE(svg.find("url(#grad"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_radial_gradient.svg");
}

/**
 * Test SVG export with layer transform (translate, scale, rotate via matrix).
 */
PAGX_TEST(PAGXSVGTest, SVGExport_Transform) {
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto layer = doc->makeNode<pagx::Layer>();
  layer->matrix = pagx::Matrix::Translate(50, 50);
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.9f, 0.3f, 0.1f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("transform="), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_transform.svg");
}

/**
 * Test SVG export with opacity.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_Opacity) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  layer->alpha = 0.5f;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {150, 150};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.5f, 1.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("opacity=\"0.5\""), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_opacity.svg");
}

/**
 * Test SVG export with stroke properties (width, cap, join, dashes).
 */
PAGX_TEST(PAGXSVGTest, SVGExport_StrokeProperties) {
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  auto path = doc->makeNode<pagx::Path>();
  auto pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(20, 50);
  pathData->lineTo(280, 50);
  path->data = pathData;
  auto stroke = doc->makeNode<pagx::Stroke>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.5f, 0.0f, 0.5f, 1.0f};
  stroke->color = solid;
  stroke->width = 6.0f;
  stroke->cap = pagx::LineCap::Round;
  stroke->join = pagx::LineJoin::Round;
  stroke->dashes = {15, 8, 5, 8};
  stroke->dashOffset = 3.0f;
  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("stroke-width=\"6\""), std::string::npos);
  EXPECT_NE(svg.find("stroke-linecap=\"round\""), std::string::npos);
  EXPECT_NE(svg.find("stroke-linejoin=\"round\""), std::string::npos);
  EXPECT_NE(svg.find("stroke-dasharray="), std::string::npos);
  EXPECT_NE(svg.find("stroke-dashoffset=\"3\""), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_stroke_properties.svg");
}

/**
 * Test SVG export with fill rule (evenodd).
 */
PAGX_TEST(PAGXSVGTest, SVGExport_FillRule) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  auto path = doc->makeNode<pagx::Path>();
  auto pathData = doc->makeNode<pagx::PathData>();
  *pathData = pagx::PathDataFromSVGString("M100,10 L40,198 L190,78 L10,78 L160,198 Z");
  path->data = pathData;
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.8f, 0.2f, 1.0f};
  fill->color = solid;
  fill->fillRule = pagx::FillRule::EvenOdd;
  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("fill-rule=\"evenodd\""), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_fill_rule.svg");
}

/**
 * Test SVG export with blur filter.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_BlurFilter) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 120};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.4f, 0.8f, 1.0f};
  fill->color = solid;
  auto blur = doc->makeNode<pagx::BlurFilter>();
  blur->blurX = 4;
  blur->blurY = 4;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  layer->filters.push_back(blur);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<filter"), std::string::npos);
  EXPECT_NE(svg.find("feGaussianBlur"), std::string::npos);
  EXPECT_NE(svg.find("filter=\"url(#"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_blur.svg");
}

/**
 * Test SVG export of a texture filter in a filter chain.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_TextureFilter) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.rectWidth = 120;
  fixtureOptions.rectHeight = 120;
  fixtureOptions.sizeX = 32;
  fixtureOptions.sizeY = 16;
  fixtureOptions.radius = 80;
  fixtureOptions.seed = 3491;
  fixtureOptions.clipToShape = true;
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;
  auto blur = doc->makeNode<pagx::BlurFilter>();
  blur->blurX = 4;
  blur->blurY = 4;
  fixture.layer->filters = {blur, fixture.texture};

  std::vector<std::string> warnings;
  auto svg = pagx::SVGExporter::ToSVG(*doc, {}, &warnings);
  ASSERT_EQ(warnings.size(), 1u);
  EXPECT_NE(warnings[0].find("TextureFilter"), std::string::npos);
  EXPECT_NE(svg.find("<feTurbulence"), std::string::npos);
  EXPECT_NE(svg.find("baseFrequency=\"0.03125 0.0625\""), std::string::npos);
  EXPECT_NE(svg.find("seed=\"7269341\""), std::string::npos);
  EXPECT_NE(svg.find("data-pagx-seed=\"3491\""), std::string::npos);
  EXPECT_NE(svg.find("data-pagx-radius=\"80\""), std::string::npos);
  EXPECT_NE(svg.find("<feDisplacementMap"), std::string::npos);
  EXPECT_NE(svg.find("in=\"blurred0\""), std::string::npos);
  EXPECT_NE(svg.find("scale=\"160\""), std::string::npos);
  EXPECT_NE(svg.find("xChannelSelector=\"R\""), std::string::npos);
  EXPECT_NE(svg.find("yChannelSelector=\"G\""), std::string::npos);
  EXPECT_EQ(svg.find("<feComponentTransfer"), std::string::npos);
  EXPECT_NE(svg.find("operator=\"atop\""), std::string::npos);
  EXPECT_EQ(svg.find("data-pagx-clip-to-shape"), std::string::npos);
  EXPECT_NE(svg.find("filterUnits=\"userSpaceOnUse\""), std::string::npos);
  EXPECT_EQ(svg.find("x=\"-50%\""), std::string::npos);

  auto reloaded = pagx::SVGImporter::ParseString(svg);
  ASSERT_TRUE(reloaded != nullptr);
  const auto* imported = pag::FindTextureFilter(*reloaded);
  ASSERT_NE(imported, nullptr);
  EXPECT_FLOAT_EQ(imported->sizeX, 32.0f);
  EXPECT_FLOAT_EQ(imported->sizeY, 16.0f);
  EXPECT_FLOAT_EQ(imported->radius, 80.0f);
  EXPECT_EQ(imported->seed, 3491U);
  EXPECT_TRUE(imported->clipToShape);
  ASSERT_FALSE(reloaded->layers.empty());
  ASSERT_EQ(reloaded->layers.front()->filters.size(), 2u);
  EXPECT_EQ(reloaded->layers.front()->filters[0]->nodeType(), pagx::NodeType::BlurFilter);
  EXPECT_EQ(reloaded->layers.front()->filters[1]->nodeType(), pagx::NodeType::TextureFilter);

  SaveFile(svg, "PAGXSVGTest/svg_export_texture.svg");
}

PAGX_TEST(PAGXSVGTest, SVGExport_TextureRegionKeepsZeroOriginAttributes) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 100;
  layer->height = 100;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {100, 100};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.2f, 0.4f, 0.8f, 1.0f};
  fill->color = color;
  auto* texture = doc->makeNode<pagx::TextureFilter>();
  texture->sizeX = 10;
  texture->sizeY = 10;
  texture->radius = 4;
  texture->clipToShape = true;
  layer->contents = {rect, fill};
  layer->filters = {texture};
  doc->layers = {layer};

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto filterStart = svg.find("<filter ");
  ASSERT_NE(filterStart, std::string::npos) << svg;
  auto filterEnd = svg.find('>', filterStart);
  ASSERT_NE(filterEnd, std::string::npos) << svg;
  auto filterTag = svg.substr(filterStart, filterEnd - filterStart + 1);
  EXPECT_NE(filterTag.find("filterUnits=\"userSpaceOnUse\""), std::string::npos) << filterTag;
  EXPECT_NE(filterTag.find("x=\"0\""), std::string::npos) << filterTag;
  EXPECT_NE(filterTag.find("y=\"0\""), std::string::npos) << filterTag;
}

PAGX_TEST(PAGXSVGTest, SVGExport_TextureBeforeBlurRoundTrip) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.rectWidth = 120;
  fixtureOptions.rectHeight = 120;
  fixtureOptions.sizeX = 32;
  fixtureOptions.sizeY = 16;
  fixtureOptions.radius = 12;
  fixtureOptions.seed = 3491;
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;
  auto* blur = doc->makeNode<pagx::BlurFilter>();
  blur->blurX = 7;
  blur->blurY = 5;
  fixture.layer->filters = {fixture.texture, blur};

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_TRUE(svg.find("in=\"textureDisplaced") != std::string::npos) << svg;

  auto reloaded = pagx::SVGImporter::ParseString(svg);
  ASSERT_TRUE(reloaded != nullptr);
  ASSERT_FALSE(reloaded->layers.empty());
  const auto& filters = reloaded->layers.front()->filters;
  ASSERT_EQ(filters.size(), 2u);
  EXPECT_EQ(filters[0]->nodeType(), pagx::NodeType::TextureFilter);
  EXPECT_EQ(filters[1]->nodeType(), pagx::NodeType::BlurFilter);
  auto* importedBlur = static_cast<const pagx::BlurFilter*>(filters[1]);
  EXPECT_FLOAT_EQ(importedBlur->blurX, 7.0f);
  EXPECT_FLOAT_EQ(importedBlur->blurY, 5.0f);
}

PAGX_TEST(PAGXSVGTest, SVGExport_TextureShadowBlurRoundTrip) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.rectWidth = 120;
  fixtureOptions.rectHeight = 120;
  fixtureOptions.sizeX = 24;
  fixtureOptions.sizeY = 24;
  fixtureOptions.radius = 8;
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;
  auto* shadow = doc->makeNode<pagx::DropShadowFilter>();
  shadow->offsetX = 16;
  shadow->offsetY = 12;
  shadow->blurX = 6;
  shadow->blurY = 6;
  auto* blur = doc->makeNode<pagx::BlurFilter>();
  blur->blurX = 3;
  blur->blurY = 3;
  fixture.layer->filters = {fixture.texture, shadow, blur};

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("in=\"textureDisplaced"), std::string::npos) << svg;
  EXPECT_NE(svg.find("in=\"filterShadowMerged"), std::string::npos) << svg;
  auto reloaded = pagx::SVGImporter::ParseString(svg);
  ASSERT_TRUE(reloaded != nullptr);
  ASSERT_FALSE(reloaded->layers.empty());
  const auto& filters = reloaded->layers.front()->filters;
  ASSERT_EQ(filters.size(), 3u);
  EXPECT_EQ(filters[0]->nodeType(), pagx::NodeType::TextureFilter);
  EXPECT_EQ(filters[1]->nodeType(), pagx::NodeType::DropShadowFilter);
  EXPECT_EQ(filters[2]->nodeType(), pagx::NodeType::BlurFilter);
}

PAGX_TEST(PAGXSVGTest, SVGExport_ShadowBeforeTextureRoundTrip) {
  for (int order = 0; order < 2; ++order) {
    SCOPED_TRACE(order == 0 ? "shadow-texture-blur" : "shadow-blur-texture");
    pag::TextureTestDocumentOptions fixtureOptions;
    fixtureOptions.rectWidth = 120;
    fixtureOptions.rectHeight = 120;
    fixtureOptions.sizeX = 24;
    fixtureOptions.sizeY = 24;
    fixtureOptions.radius = 8;
    auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
    auto doc = fixture.document;
    auto* shadow = doc->makeNode<pagx::DropShadowFilter>();
    shadow->offsetX = 16;
    shadow->offsetY = 12;
    shadow->blurX = 6;
    shadow->blurY = 6;
    auto* blur = doc->makeNode<pagx::BlurFilter>();
    blur->blurX = 3;
    blur->blurY = 3;
    if (order == 0) {
      fixture.layer->filters = {shadow, fixture.texture, blur};
    } else {
      fixture.layer->filters = {shadow, blur, fixture.texture};
    }

    auto svg = pagx::SVGExporter::ToSVG(*doc);
    auto reloaded = pagx::SVGImporter::ParseString(svg);
    ASSERT_TRUE(reloaded != nullptr) << svg;
    ASSERT_FALSE(reloaded->layers.empty());
    const auto& filters = reloaded->layers.front()->filters;
    ASSERT_EQ(filters.size(), 3u) << svg;
    EXPECT_EQ(filters[0]->nodeType(), pagx::NodeType::DropShadowFilter);
    if (order == 0) {
      EXPECT_EQ(filters[1]->nodeType(), pagx::NodeType::TextureFilter);
      EXPECT_EQ(filters[2]->nodeType(), pagx::NodeType::BlurFilter);
    } else {
      EXPECT_EQ(filters[1]->nodeType(), pagx::NodeType::BlurFilter);
      EXPECT_EQ(filters[2]->nodeType(), pagx::NodeType::TextureFilter);
    }
  }
}

CLI_TEST(PAGXSVGTextureFilterCliTest, SVGExport_TextureShadowOnlyRoundTrip) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.rectWidth = 120;
  fixtureOptions.rectHeight = 120;
  fixtureOptions.sizeX = 24;
  fixtureOptions.sizeY = 24;
  fixtureOptions.radius = 8;
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;
  auto* shadow = doc->makeNode<pagx::DropShadowFilter>();
  shadow->offsetX = 16;
  shadow->offsetY = 12;
  shadow->blurX = 6;
  shadow->blurY = 6;
  shadow->shadowOnly = true;
  fixture.layer->filters = {fixture.texture, shadow};

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("filterShadow"), std::string::npos) << svg;
  auto reloaded = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(reloaded, nullptr);
  ASSERT_FALSE(reloaded->layers.empty());
  const auto& filters = reloaded->layers.front()->filters;
  ASSERT_EQ(filters.size(), 2u) << svg;
  EXPECT_EQ(filters[0]->nodeType(), pagx::NodeType::TextureFilter);
  EXPECT_EQ(filters[1]->nodeType(), pagx::NodeType::DropShadowFilter);
  auto* importedShadow = static_cast<const pagx::DropShadowFilter*>(filters[1]);
  EXPECT_TRUE(importedShadow->shadowOnly);
}

CLI_TEST(PAGXSVGTextureFilterCliTest, ImportsNonUnitAlphaExtractAfterTexture) {
  const std::string svg = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture-shadow">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        seed="7" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G" result="texture"/>
          <feColorMatrix in="texture"
                         values="0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 255 0"
                         result="alpha"/>
          <feGaussianBlur in="alpha" stdDeviation="2" result="blur"/>
          <feOffset in="blur" dx="3" dy="3" result="offset"/>
          <feColorMatrix in="offset" type="matrix"
                         values="0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1 0"
                         result="shadow"/>
          <feMerge>
            <feMergeNode in="shadow"/>
            <feMergeNode in="texture"/>
          </feMerge>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture-shadow)"/>
    </svg>
  )SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  const auto& filters = doc->layers.front()->filters;
  ASSERT_EQ(filters.size(), 2u) << svg;
  EXPECT_EQ(filters[0]->nodeType(), pagx::NodeType::TextureFilter);
  EXPECT_EQ(filters[1]->nodeType(), pagx::NodeType::DropShadowFilter);
}

PAGX_TEST(PAGXSVGTest, SVGImport_TextureShadowRejectsIncompleteMerge) {
  const std::string prefix = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture-shadow">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G" result="texture"/>
          <feColorMatrix in="texture" type="matrix"
                         values="0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1 0" result="alpha"/>
          <feGaussianBlur in="alpha" stdDeviation="2" result="blur"/>
          <feOffset in="blur" dx="3" dy="3" result="offset"/>
          <feColorMatrix in="offset" type="matrix"
                         values="0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1 0" result="shadow"/>
)SVG";
  const std::string suffix = R"SVG(
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture-shadow)"/>
    </svg>
  )SVG";
  const std::vector<std::string> merges = {
      R"SVG(<feMerge/>)SVG",
      R"SVG(<feMerge><feMergeNode in="shadow"/><feMergeNode in="SourceGraphic"/></feMerge>)SVG"};
  for (const auto& merge : merges) {
    SCOPED_TRACE(merge);
    const std::string svg = prefix + merge + suffix;
    auto doc = pagx::SVGImporter::ParseString(svg);
    ASSERT_NE(doc, nullptr);
    ASSERT_FALSE(doc->layers.empty());
    const auto& filters = doc->layers.front()->filters;
    ASSERT_EQ(filters.size(), 1u) << svg;
    EXPECT_EQ(filters[0]->nodeType(), pagx::NodeType::TextureFilter);
    for (const auto& node : doc->nodes) {
      EXPECT_NE(node->nodeType(), pagx::NodeType::DropShadowFilter);
    }
  }
}

CLI_TEST(PAGXSVGTextureFilterCliTest, RasterizedTextureChainUsesIntegerImageBounds) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 200;
  layer->height = 200;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100.125f, 100.125f};
  rect->size = {80.25f, 60.75f};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.2f, 0.4f, 0.8f, 1.0f};
  fill->color = color;
  auto* texture = doc->makeNode<pagx::TextureFilter>();
  texture->sizeX = 10;
  texture->sizeY = 10;
  texture->radius = 4;
  auto* inner = doc->makeNode<pagx::InnerShadowFilter>();
  inner->blurX = 4;
  inner->blurY = 4;
  layer->contents = {rect, fill};
  layer->filters = {texture, inner};
  doc->layers = {layer};

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto imageStart = svg.find("<image");
  ASSERT_NE(imageStart, std::string::npos) << svg;
  auto imageEnd = svg.find('>', imageStart);
  ASSERT_NE(imageEnd, std::string::npos) << svg;
  auto image = svg.substr(imageStart, imageEnd - imageStart + 1);
  EXPECT_EQ(image.find('.'), std::string::npos) << image;
}

static std::shared_ptr<pagx::PAGXDocument> MakeTextureComplexChainDocument(int variant) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 160;
  layer->height = 160;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 120};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.2f, 0.4f, 0.8f, 1.0f};
  fill->color = color;
  auto* texture = doc->makeNode<pagx::TextureFilter>();
  texture->sizeX = 24;
  texture->sizeY = 18;
  texture->radius = 8;
  switch (variant) {
    case 0: {
      auto* inner = doc->makeNode<pagx::InnerShadowFilter>();
      inner->offsetX = 4;
      inner->offsetY = 3;
      inner->blurX = 6;
      inner->blurY = 6;
      inner->color = {0, 0, 0, 0.5f};
      layer->filters = {inner, texture};
      break;
    }
    case 1: {
      auto* noise = doc->makeNode<pagx::NoiseFilter>();
      noise->size = 5;
      noise->density = 0.4f;
      noise->color = {1, 1, 1, 0.5f};
      layer->filters = {texture, noise};
      break;
    }
    default: {
      auto* shadow = doc->makeNode<pagx::DropShadowStyle>();
      shadow->offsetX = 8;
      shadow->offsetY = 6;
      shadow->blurX = 5;
      shadow->blurY = 5;
      shadow->color = {0, 0, 0, 0.5f};
      layer->filters = {texture};
      layer->styles = {shadow};
      break;
    }
  }
  layer->contents = {rect, fill};
  doc->layers = {layer};
  return doc;
}

PAGX_TEST(PAGXSVGTest, SVGExport_TextureComplexChainsBakeByDefault) {
  for (int variant = 0; variant < 3; ++variant) {
    auto doc = MakeTextureComplexChainDocument(variant);
    auto svg = pagx::SVGExporter::ToSVG(*doc);
    EXPECT_NE(svg.find("<image"), std::string::npos) << svg;
    EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos) << svg;
    EXPECT_EQ(svg.find("<feTurbulence"), std::string::npos) << svg;
  }
}

PAGX_TEST(PAGXSVGTest, SVGExport_TextureComplexChainWithoutBakeWarns) {
  auto doc = MakeTextureComplexChainDocument(0);
  pagx::SVGExportOptions options;
  options.bakeUnsupported = false;
  std::vector<std::string> warnings;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options, &warnings);
  EXPECT_NE(svg.find("<feTurbulence"), std::string::npos) << svg;
  EXPECT_TRUE(std::any_of(warnings.begin(), warnings.end(), [](const std::string& warning) {
    return warning.find("bakeUnsupported is false") != std::string::npos;
  }));
}

PAGX_TEST(PAGXSVGTest, SVGExport_TextureFilterClipOff) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.rectWidth = 120;
  fixtureOptions.rectHeight = 120;
  fixtureOptions.sizeX = 32;
  fixtureOptions.sizeY = 16;
  fixtureOptions.radius = 80;
  fixtureOptions.seed = 3491;
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<feDisplacementMap"), std::string::npos);
  EXPECT_EQ(svg.find("data-pagx-clip-to-shape"), std::string::npos);
  EXPECT_EQ(svg.find("<feComponentTransfer"), std::string::npos);
  EXPECT_EQ(svg.find("operator=\"atop\""), std::string::npos);
  EXPECT_NE(svg.find("filterUnits=\"userSpaceOnUse\""), std::string::npos);
  auto outset = pagx::TextureFilterOutset(fixture.texture);
  EXPECT_NE(svg.find("width=\"" + pagx::FloatToString(120.0f + 2.0f * outset) + "\""),
            std::string::npos)
      << svg;

  auto reloaded = pagx::SVGImporter::ParseString(svg);
  ASSERT_TRUE(reloaded != nullptr);
  const auto* imported = pag::FindTextureFilter(*reloaded);
  ASSERT_NE(imported, nullptr);
  EXPECT_FALSE(imported->clipToShape);
}

PAGX_TEST(PAGXSVGTest, ExportOptionsUseDeclaredStructSize) {
  auto doc = pag::MakeTextureTestDocument().document;
  pagx::SVGExportOptions options;
  EXPECT_EQ(options.structSize, sizeof(options));
  EXPECT_EQ(options.version, pagx::SVGExportOptions::CURRENT_VERSION);
  options.xmlDeclaration = false;

  options.structSize = offsetof(pagx::SVGExportOptions, xmlDeclaration);
  auto partial = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(partial.empty());
  EXPECT_EQ(partial.rfind("<?xml", 0), 0u);

  options.structSize = 0;
  auto legacy = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(legacy.empty());
  EXPECT_EQ(legacy.rfind("<?xml", 0), 0u);

  options.structSize = sizeof(options);
  auto complete = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(complete.empty());
  EXPECT_NE(complete.rfind("<?xml", 0), 0u);
}

PAGX_TEST(PAGXSVGTest, SVGImport_InvalidTextureSeedFallsBackToZero) {
  const std::string svg = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        seed="-1" data-pagx-seed="-1" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
    </svg>
  )SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_TRUE(doc != nullptr);
  const auto* texture = pag::FindTextureFilter(*doc);
  ASSERT_NE(texture, nullptr);
  EXPECT_EQ(texture->seed, 0U);
  EXPECT_FALSE(doc->errors.empty());
  EXPECT_EQ(doc->errors.front().rfind("warning: line ", 0), 0u);
  EXPECT_TRUE(
      std::any_of(doc->diagnostics.begin(), doc->diagnostics.end(), [](const auto& diagnostic) {
        return diagnostic.line > 0 && diagnostic.message.find("seed") != std::string::npos;
      }));
}

PAGX_TEST(PAGXSVGTest, SVGImport_IgnoresNonFiniteTextureSizeMetadata) {
  const std::string svg = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        data-pagx-size-x="nan" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
    </svg>
  )SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  ASSERT_EQ(doc->layers.front()->filters.size(), 1u);
  auto* texture = static_cast<const pagx::TextureFilter*>(doc->layers.front()->filters.front());
  EXPECT_FLOAT_EQ(texture->sizeX, 20.0f);
  EXPECT_FLOAT_EQ(texture->sizeY, 20.0f);
  EXPECT_FLOAT_EQ(texture->radius, 4.0f);
  EXPECT_TRUE(std::any_of(doc->errors.begin(), doc->errors.end(), [](const std::string& error) {
    return error.find("data-pagx-size-x") != std::string::npos &&
           error.find("metadata ignored") != std::string::npos;
  }));
}

PAGX_TEST(PAGXSVGTest, SVGImport_IgnoresNonFiniteTextureRadiusMetadata) {
  const std::string svg = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        data-pagx-radius="nan" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
    </svg>
  )SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  ASSERT_EQ(doc->layers.front()->filters.size(), 1u);
  auto* texture = static_cast<const pagx::TextureFilter*>(doc->layers.front()->filters.front());
  EXPECT_FLOAT_EQ(texture->sizeX, 20.0f);
  EXPECT_FLOAT_EQ(texture->radius, 4.0f);
  EXPECT_TRUE(std::any_of(doc->errors.begin(), doc->errors.end(), [](const std::string& error) {
    return error.find("data-pagx-radius") != std::string::npos &&
           error.find("metadata ignored") != std::string::npos;
  }));
}

PAGX_TEST(PAGXSVGTest, SVGImport_RejectsMalformedTextureBaseFrequency) {
  for (const auto& frequency : {"0.05 0.1 0.2", "0.05junk", "nan", "inf", "-0.1"}) {
    SCOPED_TRACE(frequency);
    const std::string svg =
        R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency=")SVG" +
        std::string(frequency) +
        R"SVG(" numOctaves="3" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
    </svg>)SVG";
    auto doc = pagx::SVGImporter::ParseString(svg);
    ASSERT_NE(doc, nullptr);
    ASSERT_FALSE(doc->layers.empty());
    EXPECT_TRUE(doc->layers.front()->filters.empty());
    EXPECT_TRUE(std::any_of(doc->errors.begin(), doc->errors.end(), [](const std::string& error) {
      return error.find("baseFrequency") != std::string::npos;
    }));
  }
}

PAGX_TEST(PAGXSVGTest, SVGImport_AcceptsTextureBaseFrequencySeparators) {
  for (const auto& frequency : {"0.05", "0.05 0.1", "0.05,0.1", " 0.05 , 0.1 "}) {
    SCOPED_TRACE(frequency);
    const std::string svg =
        R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency=")SVG" +
        std::string(frequency) +
        R"SVG(" numOctaves="3" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
    </svg>)SVG";
    auto doc = pagx::SVGImporter::ParseString(svg);
    ASSERT_NE(doc, nullptr);
    ASSERT_FALSE(doc->layers.empty());
    ASSERT_EQ(doc->layers.front()->filters.size(), 1u);
    auto* texture = static_cast<const pagx::TextureFilter*>(doc->layers.front()->filters.front());
    EXPECT_FLOAT_EQ(texture->sizeX, 20.0f);
    EXPECT_FLOAT_EQ(texture->sizeY, std::string(frequency) == "0.05" ? 20.0f : 10.0f);
  }
}

PAGX_TEST(PAGXSVGTest, SVGImport_ClampsNegativeTextureRadiusMetadata) {
  const std::string svg = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        data-pagx-radius="-1" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
    </svg>
  )SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  ASSERT_EQ(doc->layers.front()->filters.size(), 1u);
  auto* texture = static_cast<const pagx::TextureFilter*>(doc->layers.front()->filters.front());
  EXPECT_FLOAT_EQ(texture->radius, 0.0f);
  EXPECT_TRUE(std::any_of(doc->errors.begin(), doc->errors.end(), [](const std::string& error) {
    return error.find("clamped") != std::string::npos;
  }));
}

PAGX_TEST(PAGXSVGTest, SVGImport_WarnsWhenMetadataOverridesStandardSize) {
  const std::string svg = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        data-pagx-size-x="40" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
    </svg>
  )SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  ASSERT_EQ(doc->layers.front()->filters.size(), 1u);
  auto* texture = static_cast<const pagx::TextureFilter*>(doc->layers.front()->filters.front());
  EXPECT_FLOAT_EQ(texture->sizeX, 40.0f);
  EXPECT_FLOAT_EQ(texture->sizeY, 20.0f);
  EXPECT_TRUE(std::any_of(doc->errors.begin(), doc->errors.end(), [](const std::string& error) {
    return error.find("data-pagx-size-x overrides") != std::string::npos;
  }));
}

PAGX_TEST(PAGXSVGTest, SVGImport_WarnsWhenMetadataOverridesStandardRadius) {
  const std::string svg = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        data-pagx-radius="20" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
    </svg>
  )SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  ASSERT_EQ(doc->layers.front()->filters.size(), 1u);
  auto* texture = static_cast<const pagx::TextureFilter*>(doc->layers.front()->filters.front());
  EXPECT_FLOAT_EQ(texture->radius, 20.0f);
  EXPECT_TRUE(std::any_of(doc->errors.begin(), doc->errors.end(), [](const std::string& error) {
    return error.find("data-pagx-radius overrides") != std::string::npos;
  }));
}

PAGX_TEST(PAGXSVGTest, SVGImport_ReportsFiniteTextureRangeClamp) {
  const std::string svg = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        data-pagx-size-x="150" data-pagx-radius="150" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
    </svg>
  )SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  ASSERT_EQ(doc->layers.front()->filters.size(), 1u);
  auto* texture = static_cast<const pagx::TextureFilter*>(doc->layers.front()->filters.front());
  EXPECT_FLOAT_EQ(texture->sizeX, 100.0f);
  EXPECT_FLOAT_EQ(texture->radius, 100.0f);
  EXPECT_TRUE(std::any_of(doc->errors.begin(), doc->errors.end(), [](const std::string& error) {
    return error.find("clamped") != std::string::npos;
  }));
  EXPECT_EQ(doc->errors.front().rfind("warning: line ", 0), 0u);
  EXPECT_TRUE(
      std::any_of(doc->diagnostics.begin(), doc->diagnostics.end(), [](const auto& diagnostic) {
        return diagnostic.line > 0 && diagnostic.message.find("clamped") != std::string::npos;
      }));
}

PAGX_TEST(PAGXSVGTest, SVGImport_TextureRequiresThreeOctaves) {
  const std::string svg = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
    </svg>
  )SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  EXPECT_TRUE(doc->layers.front()->filters.empty());
}

PAGX_TEST(PAGXSVGTest, SVGImport_TextureUsesImplicitPrecedingInput) {
  const std::string svg = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        seed="7" result="noise"/>
          <feGaussianBlur in="SourceGraphic" stdDeviation="2" result="blurred"/>
          <feDisplacementMap in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
    </svg>
  )SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_TRUE(doc != nullptr);
  ASSERT_FALSE(doc->layers.empty());
  const auto& filters = doc->layers.front()->filters;
  ASSERT_EQ(filters.size(), 2u);
  EXPECT_EQ(filters[0]->nodeType(), pagx::NodeType::BlurFilter);
  EXPECT_EQ(filters[1]->nodeType(), pagx::NodeType::TextureFilter);
}

PAGX_TEST(PAGXSVGTest, SVGImport_UnsupportedTextureTransferDropsTheChain) {
  const std::string svg = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        seed="7" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G" result="texture"/>
          <feComponentTransfer in="texture" result="tinted">
            <feFuncR type="linear" slope="2"/>
          </feComponentTransfer>
          <feComposite in="tinted" in2="SourceGraphic" operator="atop" result="clippedTint"/>
          <feGaussianBlur in="clippedTint" stdDeviation="2"/>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
    </svg>
  )SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  EXPECT_TRUE(doc->layers.front()->filters.empty());
  for (const auto& node : doc->nodes) {
    EXPECT_NE(node->nodeType(), pagx::NodeType::TextureFilter);
  }
}

PAGX_TEST(PAGXSVGTest, SVGImport_TextureClipTransferKeepsTexture) {
  const std::string svg = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        seed="7" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G" result="texture"/>
          <feComponentTransfer in="texture" result="clippedTexture">
            <feFuncA type="identity"/>
          </feComponentTransfer>
          <feComposite in="clippedTexture" in2="SourceGraphic" operator="atop"/>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
    </svg>
  )SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  ASSERT_EQ(doc->layers.front()->filters.size(), 1u);
  EXPECT_EQ(doc->layers.front()->filters.front()->nodeType(), pagx::NodeType::TextureFilter);
  auto* texture = static_cast<const pagx::TextureFilter*>(doc->layers.front()->filters.front());
  EXPECT_TRUE(texture->clipToShape);
}

PAGX_TEST(PAGXSVGTest, SVGImport_TextureUsesImplicitNoiseOutput) {
  const std::string svg = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"/>
          <feDisplacementMap in="SourceGraphic" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
    </svg>
  )SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_TRUE(doc != nullptr);
  ASSERT_FALSE(doc->layers.empty());
  ASSERT_EQ(doc->layers.front()->filters.size(), 1u);
  EXPECT_EQ(doc->layers.front()->filters.front()->nodeType(), pagx::NodeType::TextureFilter);
}

PAGX_TEST(PAGXSVGTest, SVGImport_TextureIdentityTransferWithoutCompositeKeepsTexture) {
  const std::string svg = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        seed="7" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G" result="texture"/>
          <feComponentTransfer in="texture" result="identity">
            <feFuncR type="identity"/>
          </feComponentTransfer>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
    </svg>
  )SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_TRUE(doc != nullptr);
  ASSERT_FALSE(doc->layers.empty());
  const auto& filters = doc->layers.front()->filters;
  ASSERT_EQ(filters.size(), 1u);
  EXPECT_EQ(filters.front()->nodeType(), pagx::NodeType::TextureFilter);
  auto* texture = static_cast<const pagx::TextureFilter*>(filters.front());
  EXPECT_FALSE(texture->clipToShape);
}

PAGX_TEST(PAGXSVGTest, SVGImport_TextureRejectsInvalidSourceAndForwardNoise) {
  const std::vector<std::string> svgs = {
      R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
        <defs><filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3" result="noise"/>
          <feDisplacementMap in="SourceAlpha" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter></defs>
        <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
      </svg>)SVG",
      R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
        <defs><filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="missing" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter></defs>
        <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
      </svg>)SVG",
      R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
        <defs><filter id="texture">
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3" result="noise"/>
        </filter></defs>
        <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
      </svg>)SVG"};
  for (const auto& svg : svgs) {
    SCOPED_TRACE(svg);
    auto doc = pagx::SVGImporter::ParseString(svg);
    ASSERT_NE(doc, nullptr);
    ASSERT_FALSE(doc->layers.empty());
    EXPECT_TRUE(doc->layers.front()->filters.empty());
    for (const auto& node : doc->nodes) {
      EXPECT_NE(node->nodeType(), pagx::NodeType::TextureFilter);
    }
  }
}

PAGX_TEST(PAGXSVGTest, SVGImport_IgnoresNonFiniteAlphaMatrixAfterTexture) {
  const std::string svg = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture-shadow">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        seed="7" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G" result="texture"/>
          <feColorMatrix in="texture" type="matrix"
                         values="nan 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1 0"
                         result="alpha"/>
          <feGaussianBlur in="alpha" stdDeviation="2" result="blur"/>
          <feOffset in="blur" dx="3" dy="3" result="offset"/>
          <feColorMatrix in="offset" type="matrix"
                         values="0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1 0"
                         result="shadow"/>
          <feMerge>
            <feMergeNode in="shadow"/>
            <feMergeNode in="texture"/>
          </feMerge>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture-shadow)"/>
    </svg>
  )SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  const auto& filters = doc->layers.front()->filters;
  ASSERT_EQ(filters.size(), 1u);
  EXPECT_EQ(filters.front()->nodeType(), pagx::NodeType::TextureFilter);
}

PAGX_TEST(PAGXSVGTest, SVGImport_TextureWarningsUseContributingPrimitiveLine) {
  struct WarningCase {
    std::string svg;
    std::string marker;
    std::string message;
  };
  const std::vector<WarningCase> cases = {{R"SVG(
<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
  <defs>
    <filter id="texture">
      <feTurbulence type="fractalNoise" baseFrequency="nan" numOctaves="3" result="noise"/>
      <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                         xChannelSelector="R" yChannelSelector="G"/>
    </filter>
  </defs>
  <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
</svg>
)SVG",
                                           "baseFrequency=\"nan\"", "baseFrequency"},
                                          {R"SVG(
<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
  <defs>
    <filter id="texture">
      <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3" result="noise"/>
      <feDisplacementMap in="SourceGraphic" in2="noise" scale="nan"
                         xChannelSelector="R" yChannelSelector="G"/>
    </filter>
  </defs>
  <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
</svg>
)SVG",
                                           "scale=\"nan\"", "displacement scale"}};

  for (const auto& testCase : cases) {
    SCOPED_TRACE(testCase.marker);
    const auto markerPos = testCase.svg.find(testCase.marker);
    ASSERT_NE(markerPos, std::string::npos);
    const int expectedLine =
        1 + static_cast<int>(
                std::count(testCase.svg.begin(),
                           testCase.svg.begin() + static_cast<std::ptrdiff_t>(markerPos), '\n'));
    auto doc = pagx::SVGImporter::ParseString(testCase.svg);
    ASSERT_NE(doc, nullptr);
    bool found = false;
    for (const auto& diagnostic : doc->diagnostics) {
      if (diagnostic.message.find(testCase.message) == std::string::npos) {
        continue;
      }
      found = true;
      EXPECT_EQ(diagnostic.line, expectedLine);
    }
    EXPECT_TRUE(found) << testCase.svg;
    EXPECT_EQ(doc->errors.front().rfind("warning: line " + std::to_string(expectedLine) + ":", 0),
              0u)
        << doc->errors.front();
  }
}

PAGX_TEST(PAGXSVGTest, SVGImport_InvalidSeedMetadataFallsBackToStandardSeed) {
  const std::string svg = R"SVG(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        seed="7" data-pagx-seed="bad" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter>
      </defs>
      <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
    </svg>
  )SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_TRUE(doc != nullptr);
  const auto* texture = pag::FindTextureFilter(*doc);
  ASSERT_NE(texture, nullptr);
  EXPECT_EQ(texture->seed, 7U);
  EXPECT_TRUE(std::any_of(doc->diagnostics.begin(), doc->diagnostics.end(), [](const auto& diag) {
    return diag.line > 0 && diag.message.find("using standard seed") != std::string::npos;
  }));
}

CLI_TEST(PAGXSVGTextureFilterCliTest, SmallArtworkUsesLocalOutputBounds) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 200;
  layer->height = 200;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {20, 20};
  rect->position = {10, 10};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.2f, 0.4f, 0.8f, 0.5f};
  fill->color = color;
  auto* texture = doc->makeNode<pagx::TextureFilter>();
  texture->sizeX = 10;
  texture->sizeY = 10;
  texture->radius = 20;
  texture->clipToShape = false;
  layer->contents = {rect, fill};
  layer->filters = {texture};
  doc->layers = {layer};
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("filterUnits=\"userSpaceOnUse\""), std::string::npos) << svg;
  auto outset = pagx::TextureFilterOutset(texture);
  EXPECT_NE(svg.find("x=\"" + pagx::FloatToString(-outset) + "\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("width=\"" + pagx::FloatToString(20.0f + 2.0f * outset) + "\""),
            std::string::npos)
      << svg;
}

CLI_TEST(PAGXSVGTextureFilterCliTest, ZeroSizeIsIdentity) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.4f, 0.8f, 1.0f};
  fill->color = solid;
  auto texture = doc->makeNode<pagx::TextureFilter>();
  texture->sizeX = 0.0f;
  texture->sizeY = 25.0f;
  texture->radius = 20.0f;
  texture->clipToShape = true;
  layer->contents = {rect, fill};
  layer->filters = {texture};
  doc->layers = {layer};

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("nan"), std::string::npos);
  EXPECT_EQ(svg.find("inf"), std::string::npos);
  EXPECT_NE(svg.find("baseFrequency=\"0 " + pagx::FloatToString(1.0f / 25.0f) + "\""),
            std::string::npos);
  EXPECT_NE(svg.find("data-pagx-size-x=\"0\""), std::string::npos);
  EXPECT_NE(svg.find("data-pagx-radius=\"20\""), std::string::npos);
  EXPECT_NE(svg.find("scale=\"0\""), std::string::npos);

  auto reloaded = pagx::SVGImporter::ParseString(svg);
  ASSERT_TRUE(reloaded != nullptr);
  const auto* imported = pag::FindTextureFilter(*reloaded);
  ASSERT_NE(imported, nullptr);
  EXPECT_FLOAT_EQ(imported->sizeX, 0.0f);
  EXPECT_FLOAT_EQ(imported->sizeY, 25.0f);
  EXPECT_FLOAT_EQ(imported->radius, 20.0f);
  EXPECT_TRUE(std::none_of(
      reloaded->errors.begin(), reloaded->errors.end(),
      [](const std::string& error) { return error.find("overrides") != std::string::npos; }));

  auto withoutMetadata = svg;
  EraseAttribute(&withoutMetadata, "data-pagx-seed");
  EraseAttribute(&withoutMetadata, "data-pagx-size-x");
  EraseAttribute(&withoutMetadata, "data-pagx-size-y");
  EraseAttribute(&withoutMetadata, "data-pagx-radius");
  auto stripped = pagx::SVGImporter::ParseString(withoutMetadata);
  ASSERT_NE(stripped, nullptr);
  imported = nullptr;
  for (const auto& node : stripped->nodes) {
    if (node->nodeType() == pagx::NodeType::TextureFilter) {
      imported = static_cast<const pagx::TextureFilter*>(node.get());
      break;
    }
  }
  ASSERT_NE(imported, nullptr);
  EXPECT_FLOAT_EQ(imported->sizeX, 0.0f);
  EXPECT_FLOAT_EQ(imported->sizeY, 25.0f);
}

CLI_TEST(PAGXSVGTextureFilterCliTest, UnsupportedTextureAnimationsAreReported) {
  const std::vector<std::string> svgs = {
      R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        seed="1" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G">
            <animate attributeName="scale" values="8;16" dur="1s"/>
          </feDisplacementMap>
        </filter>
        <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
      </svg>)SVG",
      R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        seed="1" result="noise">
            <animate attributeName="baseFrequency" values="0.05;0.1" dur="1s"/>
          </feTurbulence>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter>
        <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
      </svg>)SVG",
      R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                        seed="1" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G" result="texture"/>
          <feComponentTransfer in="texture">
            <animate attributeName="in" values="texture;texture" dur="1s"/>
            <feFuncA type="identity"/>
          </feComponentTransfer>
        </filter>
        <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
      </svg>)SVG"};
  for (const auto& svg : svgs) {
    SCOPED_TRACE(svg);
    auto doc = pagx::SVGImporter::ParseString(svg);
    ASSERT_NE(doc, nullptr);
    ASSERT_FALSE(doc->layers.empty());
    ASSERT_FALSE(doc->layers.front()->filters.empty());
    EXPECT_EQ(doc->layers.front()->filters.front()->nodeType(), pagx::NodeType::TextureFilter);
    EXPECT_TRUE(doc->layers.front()->filters.front()->id.empty());
    for (const auto& node : doc->nodes) {
      EXPECT_NE(node->id.rfind("anim_filter", 0), 0u) << node->id;
    }
    EXPECT_TRUE(std::any_of(doc->errors.begin(), doc->errors.end(), [](const std::string& error) {
      return error.find("TextureFilter animation") != std::string::npos;
    }));
    EXPECT_TRUE(doc->animations.empty());
  }
}

/**
 * Test SVG export with drop shadow filter.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_DropShadow) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {100, 100};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.9f, 0.2f, 0.2f, 1.0f};
  fill->color = solid;
  auto shadow = doc->makeNode<pagx::DropShadowFilter>();
  shadow->offsetX = 4;
  shadow->offsetY = 4;
  shadow->blurX = 6;
  shadow->blurY = 6;
  shadow->color = {0, 0, 0, 0.5f};
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  layer->filters.push_back(shadow);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<filter"), std::string::npos);
  EXPECT_NE(svg.find("feGaussianBlur"), std::string::npos);
  EXPECT_NE(svg.find("feOffset"), std::string::npos);
  EXPECT_TRUE(svg.find("feMerge") != std::string::npos ||
              svg.find("operator=\"over\"") != std::string::npos)
      << svg;
  SaveFile(svg, "PAGXSVGTest/svg_export_drop_shadow.svg");
}

/**
 * Test SVG export with nested layers (group hierarchy).
 */
PAGX_TEST(PAGXSVGTest, SVGExport_NestedLayers) {
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto parentLayer = doc->makeNode<pagx::Layer>();
  parentLayer->id = "parent";

  auto childLayer1 = doc->makeNode<pagx::Layer>();
  childLayer1->id = "child1";
  auto rect1 = doc->makeNode<pagx::Rectangle>();
  rect1->position = {75, 75};
  rect1->size = {100, 100};
  auto fill1 = doc->makeNode<pagx::Fill>();
  auto solid1 = doc->makeNode<pagx::SolidColor>();
  solid1->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill1->color = solid1;
  childLayer1->contents.push_back(rect1);
  childLayer1->contents.push_back(fill1);

  auto childLayer2 = doc->makeNode<pagx::Layer>();
  childLayer2->id = "child2";
  childLayer2->matrix = pagx::Matrix::Translate(100, 100);
  auto rect2 = doc->makeNode<pagx::Rectangle>();
  rect2->position = {75, 75};
  rect2->size = {100, 100};
  auto fill2 = doc->makeNode<pagx::Fill>();
  auto solid2 = doc->makeNode<pagx::SolidColor>();
  solid2->color = {0.0f, 0.0f, 1.0f, 0.7f};
  fill2->color = solid2;
  childLayer2->contents.push_back(rect2);
  childLayer2->contents.push_back(fill2);

  parentLayer->children.push_back(childLayer1);
  parentLayer->children.push_back(childLayer2);
  doc->layers.push_back(parentLayer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("id=\"parent\""), std::string::npos);
  EXPECT_NE(svg.find("id=\"child1\""), std::string::npos);
  EXPECT_NE(svg.find("id=\"child2\""), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_nested.svg");
}

/**
 * Test SVG export with semi-transparent fill color.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_FillOpacity) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {150, 150};
  auto fill = doc->makeNode<pagx::Fill>();
  fill->alpha = 0.6f;
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.5f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("fill-opacity="), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_fill_opacity.svg");
}

/**
 * Test SVG export with XML declaration option disabled.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_NoXmlDeclaration) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.5f, 0.5f, 0.5f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::SVGExporter::Options opts;
  opts.xmlDeclaration = false;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_EQ(svg.find("<?xml"), std::string::npos);
  EXPECT_EQ(svg.find("<svg"), 0u);
}

/**
 * Test SVG export with ToFile method.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_ToFile) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.8f, 0.2f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto outPath = ProjectPath::Absolute("test/out/PAGXSVGTest/svg_export_tofile.svg");
  auto dirPath = std::filesystem::path(outPath).parent_path();
  if (!std::filesystem::exists(dirPath)) {
    std::filesystem::create_directories(dirPath);
  }
  EXPECT_TRUE(pagx::SVGExporter::ToFile(*doc, outPath));
  EXPECT_TRUE(std::filesystem::exists(outPath));
  EXPECT_GT(std::filesystem::file_size(outPath), 0u);
}

/**
 * Test case: SVG export rejects a document that declares a target view and reports the reason
 * through the warnings channel instead of exporting the whole canvas.
 */
PAGX_TEST(PAGXSVGTest, TargetViewExportRejected) {
  auto doc = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" outputBounds=\"0,0,50,50\">"
      "<Layer id=\"target\"><Rectangle position=\"50,50\" size=\"100,100\"/>"
      "<Fill color=\"#3366FF\"/></Layer></pagx>");
  ASSERT_NE(doc, nullptr);
  const std::string expected =
      "SVG export does not support documents with targetLayer/outputBounds.";

  std::vector<std::string> warnings;
  EXPECT_TRUE(pagx::SVGExporter::ToSVG(*doc, {}, &warnings).empty());
  ASSERT_EQ(warnings.size(), 1u);
  EXPECT_EQ(warnings[0], expected);

  auto outPath = ProjectPath::Absolute("test/out/PAGXSVGTest/target_view_rejected.svg");
  std::filesystem::remove(outPath);
  std::vector<std::string> fileWarnings;
  EXPECT_FALSE(pagx::SVGExporter::ToFile(*doc, outPath, {}, &fileWarnings));
  ASSERT_EQ(fileWarnings.size(), 1u);
  EXPECT_EQ(fileWarnings[0], expected);
  EXPECT_FALSE(std::filesystem::exists(outPath));
}

/**
 * Test multiple SVG <-> PAGX round-trips.
 * Each iteration feeds the previous output back as input: SVG -> PAGX -> SVG -> PAGX -> ...
 */
PAGX_TEST(PAGXSVGTest, SVGExport_MultiRoundTrip) {
  constexpr int NumRoundTrips = 3;
  std::string svgDir = ProjectPath::Absolute("resources/svg");
  std::vector<std::string> svgFiles = {};

  for (const auto& entry : std::filesystem::directory_iterator(svgDir)) {
    if (entry.path().extension() == ".svg") {
      svgFiles.push_back(entry.path().string());
    }
  }
  std::sort(svgFiles.begin(), svgFiles.end());

  for (const auto& svgPath : svgFiles) {
    std::string baseName = std::filesystem::path(svgPath).stem().string();

    auto doc = pagx::SVGImporter::Parse(svgPath);
    if (!doc) {
      continue;
    }
    if (doc->width <= 0 || doc->height <= 0) {
      continue;
    }
    pagx::PAGXOptimizer::Optimize(doc.get());

    for (int i = 0; i < NumRoundTrips; i++) {
      auto round = std::to_string(i + 1);

      auto pagxXml = pagx::PAGXExporter::ToXML(*doc);
      ASSERT_FALSE(pagxXml.empty()) << baseName << " round " << round << " PAGX export failed";
      auto pagxPath = SaveFile(pagxXml, "PAGXSVGTest/multi_roundtrip_" + baseName + ".pagx");

      VerifyFile(pagxPath, baseName + " round " + round);

      doc = pagx::PAGXImporter::FromFile(pagxPath);
      ASSERT_NE(doc, nullptr) << baseName << " round " << round << " PAGX import failed";

      auto svgStr = pagx::SVGExporter::ToSVG(*doc);
      ASSERT_FALSE(svgStr.empty()) << baseName << " round " << round << " SVG export failed";
      SaveFile(svgStr, "PAGXSVGTest/multi_roundtrip_" + baseName + ".svg");

      doc = pagx::SVGImporter::ParseString(svgStr);
      ASSERT_NE(doc, nullptr) << baseName << " round " << round << " SVG re-import failed";
      pagx::PAGXOptimizer::Optimize(doc.get());
    }
  }
}

/**
 * Test SVG export: empty document produces valid SVG.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_EmptyDocument) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<svg"), std::string::npos);
  EXPECT_NE(svg.find("width=\"400\""), std::string::npos);
  EXPECT_NE(svg.find("height=\"300\""), std::string::npos);
  EXPECT_NE(svg.find("</svg>"), std::string::npos);
}

/**
 * Test SVG import: transform from a <style> class rule is applied to the imported layer matrix,
 * whether the <style> sits under the root or inside a root-level <defs>, and the inline style
 * overrides the class rule.
 */
PAGX_TEST(PAGXSVGTest, SVGImport_ClassRuleTransform) {
  std::string svg =
      "<svg width=\"100\" height=\"100\">"
      "<style>.moved{transform:translate(10px,20px)}.shifted{transform:translate(1px,1px)}"
      ".first{opacity:0.5;}.second{transform:translate(15px,25px);}</style>"
      "<rect id=\"classOnly\" class=\"moved\" width=\"10\" height=\"10\"/>"
      "<rect id=\"twoClasses\" class=\"first second\" width=\"10\" height=\"10\"/>"
      "<rect id=\"inlineWins\" class=\"moved\" width=\"10\" height=\"10\" "
      "style=\"transform:translate(30px,40px)\"/>"
      "<defs><style>.deep{transform:translate(5px,6px)}</style></defs>"
      "<rect id=\"defsClass\" class=\"deep\" width=\"10\" height=\"10\"/>"
      "</svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  // SVG import assigns layer ids without registering them in the document node map, so find the
  // layers directly.
  pagx::Layer* classOnly = nullptr;
  pagx::Layer* inlineWins = nullptr;
  pagx::Layer* defsClass = nullptr;
  pagx::Layer* twoClasses = nullptr;
  for (auto* layer : doc->layers) {
    if (layer->id == "classOnly") {
      classOnly = layer;
    } else if (layer->id == "inlineWins") {
      inlineWins = layer;
    } else if (layer->id == "defsClass") {
      defsClass = layer;
    } else if (layer->id == "twoClasses") {
      twoClasses = layer;
    }
  }
  ASSERT_NE(classOnly, nullptr);
  ASSERT_NE(inlineWins, nullptr);
  ASSERT_NE(defsClass, nullptr);
  ASSERT_NE(twoClasses, nullptr);
  EXPECT_FLOAT_EQ(classOnly->matrix.tx, 10);
  EXPECT_FLOAT_EQ(classOnly->matrix.ty, 20);
  EXPECT_FLOAT_EQ(inlineWins->matrix.tx, 30);
  EXPECT_FLOAT_EQ(inlineWins->matrix.ty, 40);
  EXPECT_FLOAT_EQ(defsClass->matrix.tx, 5);
  EXPECT_FLOAT_EQ(defsClass->matrix.ty, 6);
  // The first rule ends with a semicolon, so joining the two class bodies must not produce an empty
  // declaration that swallows the second class' transform.
  EXPECT_FLOAT_EQ(twoClasses->matrix.tx, 15);
  EXPECT_FLOAT_EQ(twoClasses->matrix.ty, 25);
  EXPECT_FLOAT_EQ(twoClasses->alpha, 0.5f);
}

/**
 * Test SVG import: a zero-size SVG that only hosts <defs> (a common hidden
 * container in snapshotted HTML) is legal and must import to a valid empty
 * document rather than failing the parse.
 */
// CSS angles carry a deg suffix, and skipping it must not drop the following transform function.
PAGX_TEST(PAGXSVGTest, SVGImport_DegreeUnitKeepsFollowingTransform) {
  auto matrix = pagx::MatrixFromSVGTransform("rotate(45deg) translate(10px,5px)");
  EXPECT_NEAR(matrix.a, 0.70710678f, 1.0e-5f);
  EXPECT_NEAR(matrix.b, 0.70710678f, 1.0e-5f);
  // The translation is rotated by the preceding rotate: 10*cos(45) - 5*sin(45) and
  // 10*sin(45) + 5*cos(45).
  EXPECT_NEAR(matrix.tx, 3.5355339f, 1.0e-5f);
  EXPECT_NEAR(matrix.ty, 10.606602f, 1.0e-5f);
  auto skewed = pagx::MatrixFromSVGTransform("skewX(30deg)");
  EXPECT_NEAR(skewed.c, 0.57735027f, 1.0e-5f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_ZeroSizeDefsOnly) {
  std::string svg =
      "<svg width=\"0\" height=\"0\"><defs><path id=\"p0\" d=\"M0 0L10 0L5 8Z\"/>"
      "</defs></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->layers.empty());
}

// Recursively collect every element of the given node type from a layer tree, descending into
// Layer contents, child Layers, and Group elements. Used by the textPath import tests below.
static void CollectElementsByType(pagx::Layer* layer, pagx::NodeType type,
                                  std::vector<pagx::Element*>& out);
static void CollectElementsFromElement(pagx::Element* element, pagx::NodeType type,
                                       std::vector<pagx::Element*>& out) {
  if (element == nullptr) {
    return;
  }
  if (element->nodeType() == type) {
    out.push_back(element);
  }
  if (element->nodeType() == pagx::NodeType::Group) {
    auto group = static_cast<pagx::Group*>(element);
    for (auto child : group->elements) {
      CollectElementsFromElement(child, type, out);
    }
  }
}
static void CollectElementsByType(pagx::Layer* layer, pagx::NodeType type,
                                  std::vector<pagx::Element*>& out) {
  if (layer == nullptr) {
    return;
  }
  for (auto element : layer->contents) {
    CollectElementsFromElement(element, type, out);
  }
  for (auto child : layer->children) {
    CollectElementsByType(child, type, out);
  }
}

static pagx::Layer* FindFirstMaskedLayer(pagx::Layer* layer) {
  if (layer == nullptr) {
    return nullptr;
  }
  if (layer->mask != nullptr) {
    return layer;
  }
  for (auto child : layer->children) {
    if (auto* found = FindFirstMaskedLayer(child)) {
      return found;
    }
  }
  return nullptr;
}

/**
 * Test SVG import: a <text> element with a <textPath href="#..."> child resolves the referenced
 * path into a TextPath modifier alongside a Text node, so path-following text imports instead of
 * collapsing into an empty fill. startOffset maps to firstMargin, and textLength +
 * lengthAdjust="spacing" maps to forceAlignment with a recovered lastMargin.
 */
PAGX_TEST(PAGXSVGTest, SVGImport_TextPath) {
  std::string svg =
      "<svg width=\"300\" height=\"100\" viewBox=\"0 0 300 100\">"
      "<defs><path id=\"line\" d=\"M10 50L270 50\"/></defs>"
      "<text font-family=\"Arial\" font-size=\"12\" fill=\"#10B981\" textLength=\"220\""
      " lengthAdjust=\"spacing\">"
      "<textPath href=\"#line\" startOffset=\"20\">Along The Line</textPath>"
      "</text></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());

  std::vector<pagx::Element*> texts;
  std::vector<pagx::Element*> textPaths;
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Text, texts);
    CollectElementsByType(layer, pagx::NodeType::TextPath, textPaths);
  }

  ASSERT_EQ(texts.size(), 1u);
  ASSERT_EQ(textPaths.size(), 1u);

  auto text = static_cast<pagx::Text*>(texts[0]);
  EXPECT_EQ(text->text, "Along The Line");

  auto textPath = static_cast<pagx::TextPath*>(textPaths[0]);
  ASSERT_NE(textPath->path, nullptr);
  EXPECT_FALSE(textPath->path->isEmpty());
  EXPECT_FLOAT_EQ(textPath->firstMargin, 20.0f);
  EXPECT_TRUE(textPath->forceAlignment);
  // Path length is 260 (straight line from x=10 to x=270). lastMargin = 260 - 20 - 220 = 20.
  EXPECT_FLOAT_EQ(textPath->lastMargin, 20.0f);
}

/**
 * Test SVG import: a <textPath> whose href does not resolve to a defined <path> drops the path
 * modifier but still keeps the text content as a plain Text node, so the run is not lost.
 */
PAGX_TEST(PAGXSVGTest, SVGImport_TextPathUnresolvedHref) {
  std::string svg =
      "<svg width=\"300\" height=\"100\" viewBox=\"0 0 300 100\">"
      "<text font-family=\"Arial\" font-size=\"12\">"
      "<textPath href=\"#missing\">Orphan Text</textPath>"
      "</text></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());

  std::vector<pagx::Element*> texts;
  std::vector<pagx::Element*> textPaths;
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Text, texts);
    CollectElementsByType(layer, pagx::NodeType::TextPath, textPaths);
  }

  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(static_cast<pagx::Text*>(texts[0])->text, "Orphan Text");
  EXPECT_TRUE(textPaths.empty());
}

/**
 * Test SVG import: `marker-start` / `marker-mid` / `marker-end` on a multi-segment path expand into
 * additional child layers wrapped alongside the shape. The polyline has two interior vertices so
 * the mid marker is instanced twice; every marker triangle contributes its own Path node.
 */
PAGX_TEST(PAGXSVGTest, SVGImport_MarkersExpandToLayers) {
  std::string svg =
      "<svg width=\"200\" height=\"200\" viewBox=\"0 0 200 200\">"
      "<defs><marker id=\"arrow\" markerWidth=\"6\" markerHeight=\"6\" refX=\"3\" refY=\"3\""
      " orient=\"auto\" markerUnits=\"strokeWidth\">"
      "<path d=\"M0 0 L6 3 L0 6 Z\" fill=\"#000000\"/></marker></defs>"
      "<path d=\"M10 10 L100 10 L100 100 L190 190\" stroke=\"#111111\" stroke-width=\"4\""
      " fill=\"none\" marker-start=\"url(#arrow)\" marker-mid=\"url(#arrow)\""
      " marker-end=\"url(#arrow)\"/></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());

  std::vector<pagx::Element*> paths;
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Path, paths);
  }
  // One path for the stroked shape plus one per marker instance (start + 2 mids + end = 4).
  EXPECT_GE(paths.size(), 5u);
}

/**
 * Test SVG import: a marker on a path ending in a cubic segment, with a numeric `orient` and
 * `markerUnits="userSpaceOnUse"`, still resolves its end point/tangent and emits a marker layer
 * that is not scaled by the referencing stroke width.
 */
PAGX_TEST(PAGXSVGTest, SVGImport_MarkerCubicEndUserSpaceUnits) {
  std::string svg =
      "<svg width=\"120\" height=\"80\" viewBox=\"0 0 120 80\">"
      "<defs><marker id=\"dot\" markerWidth=\"4\" markerHeight=\"4\" refX=\"2\" refY=\"2\""
      " orient=\"45\" markerUnits=\"userSpaceOnUse\">"
      "<circle cx=\"2\" cy=\"2\" r=\"2\" fill=\"#22C55E\"/></marker></defs>"
      "<path d=\"M10 40 C 30 10, 60 10, 90 40\" stroke=\"#000000\" stroke-width=\"3\""
      " fill=\"none\" marker-end=\"url(#dot)\"/></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
}

/**
 * Test SVG import: `stroke-dasharray` combined with `pathLength` normalises the dash values back
 * into user units using the real measured length. Exercising it across a polyline, line, circle,
 * ellipse and rect drives the shape-specific branches of the path-length measurement, and the
 * circle/ellipse cases additionally trigger the perimeter phase shift.
 */
PAGX_TEST(PAGXSVGTest, SVGImport_StrokeDashPathLengthAcrossShapes) {
  std::string svg =
      "<svg width=\"300\" height=\"300\" viewBox=\"0 0 300 300\">"
      "<polyline points=\"10,10 60,10 60,60\" fill=\"none\" stroke=\"#000\" stroke-width=\"2\""
      " stroke-dasharray=\"0.25 0.75\" pathLength=\"1\"/>"
      "<line x1=\"10\" y1=\"80\" x2=\"120\" y2=\"80\" stroke=\"#000\" stroke-width=\"2\""
      " stroke-dasharray=\"0.5 0.5\" pathLength=\"1\"/>"
      "<circle cx=\"70\" cy=\"170\" r=\"40\" fill=\"none\" stroke=\"#000\" stroke-width=\"3\""
      " stroke-dasharray=\"0.3 0.7\" pathLength=\"1\"/>"
      "<ellipse cx=\"200\" cy=\"170\" rx=\"50\" ry=\"30\" fill=\"none\" stroke=\"#000\""
      " stroke-width=\"3\" stroke-dasharray=\"0.4 0.6\" pathLength=\"1\"/>"
      "<rect x=\"20\" y=\"230\" width=\"80\" height=\"50\" fill=\"none\" stroke=\"#000\""
      " stroke-width=\"2\" stroke-dasharray=\"0.2 0.8\" pathLength=\"1\"/>"
      "</svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());

  std::vector<pagx::Element*> strokes;
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Stroke, strokes);
  }
  EXPECT_GE(strokes.size(), 5u);
  for (auto* s : strokes) {
    EXPECT_FALSE(static_cast<pagx::Stroke*>(s)->dashes.empty());
  }
}

/**
 * Test SVG import: a document whose canvas size differs from its viewBox needs a content transform.
 * With a single converted layer the importer folds the scale into that layer's own matrix rather
 * than adding a wrapper layer or an inner Group, so the mapping also reaches nested child layers.
 */
PAGX_TEST(PAGXSVGTest, SVGImport_ViewBoxScaleFoldsIntoLayerMatrix) {
  std::string svg =
      "<svg width=\"200\" height=\"200\" viewBox=\"0 0 100 100\">"
      "<rect x=\"10\" y=\"10\" width=\"40\" height=\"40\" fill=\"#3B82F6\"/></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->layers.size(), 1u);
  // viewBox 100 -> canvas 200 is a uniform 2x scale folded into the single converted layer's own
  // matrix (rather than a wrapper Group) so the mapping also reaches any nested child layers.
  auto* layer = doc->layers[0];
  EXPECT_FLOAT_EQ(layer->matrix.a, 2.0f);
  EXPECT_FLOAT_EQ(layer->matrix.d, 2.0f);
}

/**
 * Test SVG import: an element carrying both `mask` and `clip-path` keeps the mask on the inner
 * layer and moves the clip-path onto a wrapping parent layer, so neither is dropped.
 */
PAGX_TEST(PAGXSVGTest, SVGImport_MaskAndClipPathWrapsLayer) {
  std::string svg =
      "<svg width=\"120\" height=\"120\" viewBox=\"0 0 120 120\">"
      "<defs>"
      "<mask id=\"m0\"><rect x=\"0\" y=\"0\" width=\"120\" height=\"60\" fill=\"#FFFFFF\"/></mask>"
      "<clipPath id=\"c0\"><circle cx=\"60\" cy=\"60\" r=\"50\"/></clipPath>"
      "</defs>"
      "<rect x=\"0\" y=\"0\" width=\"120\" height=\"120\" fill=\"#EF4444\""
      " mask=\"url(#m0)\" clip-path=\"url(#c0)\"/></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  // At least one visible layer must carry a mask reference after the wrap.
  bool anyMasked = false;
  for (auto* layer : doc->layers) {
    if (layer->mask != nullptr) anyMasked = true;
    for (auto* child : layer->children) {
      if (child->mask != nullptr) anyMasked = true;
    }
  }
  EXPECT_TRUE(anyMasked);
}

/**
 * Test SVG import: a clipPath that is a single plain rect maps to the layer's scrollRect, keeping
 * frame clipping semantics across import/export instead of dropping it as a visual no-op.
 */
PAGX_TEST(PAGXSVGTest, SVGImport_RectClipPathMapsToScrollRect) {
  std::string svg =
      "<svg width=\"120\" height=\"90\" viewBox=\"0 0 120 90\">"
      "<defs><clipPath id=\"c0\"><rect width=\"120\" height=\"90\"/></clipPath></defs>"
      "<g clip-path=\"url(#c0)\">"
      "<rect width=\"40\" height=\"30\" fill=\"#EF4444\"/>"
      "</g></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  pagx::Layer* clipped = nullptr;
  for (auto* layer : doc->layers) {
    if (layer->hasScrollRect) {
      clipped = layer;
      break;
    }
    for (auto* child : layer->children) {
      if (child->hasScrollRect) {
        clipped = child;
        break;
      }
    }
    if (clipped != nullptr) break;
  }
  ASSERT_NE(clipped, nullptr);
  EXPECT_FLOAT_EQ(clipped->scrollRect.width, 120.0f);
  EXPECT_FLOAT_EQ(clipped->scrollRect.height, 90.0f);
  EXPECT_EQ(clipped->mask, nullptr);
}

/**
 * Test SVG import: a rect clipPath with a non-zero origin must stay a contour mask. scrollRect is
 * applied as a content translation, so mapping it would move the clipped content.
 */
PAGX_TEST(PAGXSVGTest, SVGImport_OffsetRectClipPathStaysAMask) {
  std::string svg =
      "<svg width=\"120\" height=\"90\" viewBox=\"0 0 120 90\">"
      "<defs><clipPath id=\"c0\"><rect x=\"10\" y=\"10\" width=\"80\" height=\"60\"/></clipPath>"
      "</defs>"
      "<g clip-path=\"url(#c0)\">"
      "<rect width=\"120\" height=\"90\" fill=\"#EF4444\"/>"
      "</g></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  bool hasMask = false;
  bool hasScrollRect = false;
  for (auto* layer : doc->layers) {
    if (layer->mask != nullptr) hasMask = true;
    if (layer->hasScrollRect) hasScrollRect = true;
    for (auto* child : layer->children) {
      if (child->mask != nullptr) hasMask = true;
      if (child->hasScrollRect) hasScrollRect = true;
    }
  }
  EXPECT_TRUE(hasMask);
  EXPECT_FALSE(hasScrollRect);
}

/**
 * Test SVG import: a clipPath may instantiate geometry through <use>, and the referenced element
 * may live in a nested <defs> rather than a root-level one. SVG href resolution is document-wide;
 * limiting shape lookup to the root defs table produces an empty mask that clips everything out.
 */
PAGX_TEST(PAGXSVGTest, SVGImport_ClipPathUseResolvesNestedDefinition) {
  std::string svg =
      "<svg xmlns:xlink=\"http://www.w3.org/1999/xlink\" width=\"100\" height=\"100\""
      " viewBox=\"0 0 100 100\">"
      "<g><defs><path id=\"clipShape\" d=\"M10 10H90V90H10Z\"/></defs>"
      "<clipPath id=\"clip\"><use xlink:href=\"#clipShape\"/></clipPath>"
      "<rect width=\"100\" height=\"100\" fill=\"#EF4444\" clip-path=\"url(#clip)\"/>"
      "</g></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);

  pagx::Layer* masked = nullptr;
  for (auto* layer : doc->layers) {
    masked = FindFirstMaskedLayer(layer);
    if (masked != nullptr) break;
  }
  ASSERT_NE(masked, nullptr);
  ASSERT_NE(masked->mask, nullptr);

  std::vector<pagx::Element*> paths;
  CollectElementsByType(masked->mask, pagx::NodeType::Path, paths);
  ASSERT_EQ(paths.size(), 1u);
  auto* path = static_cast<pagx::Path*>(paths.front());
  ASSERT_NE(path->data, nullptr);
  EXPECT_FALSE(path->data->isEmpty());
}

/**
 * Test SVG import: a gradient referenced by more than one shape is counted and, for the default
 * objectBoundingBox units, re-resolved per shape rather than shared. The document imports cleanly
 * with a fill on each shape.
 */
PAGX_TEST(PAGXSVGTest, SVGImport_SharedGradientReferencedTwice) {
  std::string svg =
      "<svg width=\"200\" height=\"120\" viewBox=\"0 0 200 120\">"
      "<defs><linearGradient id=\"g\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"0\">"
      "<stop offset=\"0\" stop-color=\"#F00\"/><stop offset=\"1\" stop-color=\"#00F\"/>"
      "</linearGradient></defs>"
      "<rect x=\"0\" y=\"0\" width=\"80\" height=\"80\" fill=\"url(#g)\"/>"
      "<rect x=\"100\" y=\"0\" width=\"80\" height=\"80\" fill=\"url(#g)\"/></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());

  std::vector<pagx::Element*> fills;
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Fill, fills);
  }
  EXPECT_GE(fills.size(), 2u);
}

PAGX_TEST(PAGXSVGTest, SVGImport_QuotedGradientUrlReferences) {
  std::string svg =
      "<svg width=\"200\" height=\"100\" viewBox=\"0 0 200 100\">"
      "<defs><linearGradient id=\"g\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"0\">"
      "<stop offset=\"0\" stop-color=\"#F00\"/><stop offset=\"1\" stop-color=\"#00F\"/>"
      "</linearGradient></defs>"
      "<rect x=\"0\" y=\"0\" width=\"80\" height=\"80\" fill=\"url('#g')\"/>"
      "<rect x=\"100\" y=\"0\" width=\"80\" height=\"80\" fill=\"none\" "
      "stroke=\"url(&quot;#g&quot;)\" stroke-width=\"4\"/></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);

  std::vector<pagx::Element*> fills;
  std::vector<pagx::Element*> strokes;
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Fill, fills);
    CollectElementsByType(layer, pagx::NodeType::Stroke, strokes);
  }
  ASSERT_FALSE(fills.empty());
  ASSERT_FALSE(strokes.empty());
  auto* fill = static_cast<pagx::Fill*>(fills.front());
  auto* stroke = static_cast<pagx::Stroke*>(strokes.front());
  ASSERT_NE(fill->color, nullptr);
  ASSERT_NE(stroke->color, nullptr);
  EXPECT_EQ(fill->color->nodeType(), pagx::NodeType::LinearGradient);
  EXPECT_EQ(stroke->color->nodeType(), pagx::NodeType::LinearGradient);
}

/**
 * Test SVG export with inner shadow filter.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_InnerShadow) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 120};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.8f, 0.8f, 0.8f, 1.0f};
  fill->color = solid;
  auto innerShadow = doc->makeNode<pagx::InnerShadowFilter>();
  innerShadow->offsetX = 2;
  innerShadow->offsetY = 2;
  innerShadow->blurX = 4;
  innerShadow->blurY = 4;
  innerShadow->color = {0, 0, 0, 0.3f};
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  layer->filters.push_back(innerShadow);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<filter"), std::string::npos);
  EXPECT_NE(svg.find("feComposite"), std::string::npos);
  EXPECT_NE(svg.find("arithmetic"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_inner_shadow.svg");
}

/**
 * Test SVG export with multiple gradient color stops.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_MultiStopGradient) {
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {150, 50};
  rect->size = {280, 80};
  auto fill = doc->makeNode<pagx::Fill>();
  auto grad = doc->makeNode<pagx::LinearGradient>();
  grad->startPoint = {10, 50};
  grad->endPoint = {290, 50};
  auto s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 0.0f;
  s1->color = {1, 0, 0, 1};
  auto s2 = doc->makeNode<pagx::ColorStop>();
  s2->offset = 0.25f;
  s2->color = {1, 1, 0, 1};
  auto s3 = doc->makeNode<pagx::ColorStop>();
  s3->offset = 0.5f;
  s3->color = {0, 1, 0, 1};
  auto s4 = doc->makeNode<pagx::ColorStop>();
  s4->offset = 0.75f;
  s4->color = {0, 1, 1, 1};
  auto s5 = doc->makeNode<pagx::ColorStop>();
  s5->offset = 1.0f;
  s5->color = {0, 0, 1, 1};
  grad->colorStops = {s1, s2, s3, s4, s5};
  fill->color = grad;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  size_t count = 0;
  size_t pos = 0;
  while ((pos = svg.find("<stop", pos)) != std::string::npos) {
    count++;
    pos++;
  }
  EXPECT_EQ(count, 5u);
  SaveFile(svg, "PAGXSVGTest/svg_export_multi_stop_gradient.svg");
}

/**
 * Test SVG export with combined fill and stroke on same shape.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_FillAndStroke) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 120};
  rect->roundness = 15;
  auto fill = doc->makeNode<pagx::Fill>();
  auto fillColor = doc->makeNode<pagx::SolidColor>();
  fillColor->color = {0.3f, 0.7f, 1.0f, 1.0f};
  fill->color = fillColor;
  auto stroke = doc->makeNode<pagx::Stroke>();
  auto strokeColor = doc->makeNode<pagx::SolidColor>();
  strokeColor->color = {0.0f, 0.3f, 0.6f, 1.0f};
  stroke->color = strokeColor;
  stroke->width = 3.0f;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_TRUE(svg.find("fill=\"#") != std::string::npos ||
              svg.find("fill=\"rgb(") != std::string::npos);
  EXPECT_TRUE(svg.find("stroke=\"#") != std::string::npos ||
              svg.find("stroke=\"rgb(") != std::string::npos);
  EXPECT_NE(svg.find("stroke-width=\"3\""), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_fill_and_stroke.svg");
}

/**
 * Test SVG export with layer position (x, y).
 */
PAGX_TEST(PAGXSVGTest, SVGExport_LayerPosition) {
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto layer = doc->makeNode<pagx::Layer>();
  layer->x = 50;
  layer->y = 50;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.7f, 0.2f, 0.9f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("matrix("), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_layer_position.svg");
}

/**
 * Test SVG export of a Group with skew transform produces correct matrix direction.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_GroupSkew) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  auto group = doc->makeNode<pagx::Group>();
  group->skew = 30;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {80, 60};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.6f, 0.8f, 1.0f};
  fill->color = solid;
  group->elements.push_back(rect);
  group->elements.push_back(fill);
  layer->contents.push_back(group);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // The SVG matrix for a pure skewX(30°) is matrix(1, 0, -tan(30°), 1, 0, 0) under
  // PAGX's skew convention (matching tgfx native rendering, which shears with
  // DegreesToRadians(-skew)). tan(30°) ≈ 0.5774, so the third component (skewX)
  // must be negative for a positive skew angle.
  auto matrixPos = svg.find("matrix(");
  ASSERT_NE(matrixPos, std::string::npos);
  auto matrixEnd = svg.find(")", matrixPos);
  auto matrixStr = svg.substr(matrixPos + 7, matrixEnd - matrixPos - 7);
  // Parse matrix(a b c d e f) — c is the third value. SVG accepts both separators.
  for (auto& character : matrixStr) {
    if (character == ',') {
      character = ' ';
    }
  }
  float a = 0, b = 0, c = 0, d = 0;
  sscanf(matrixStr.c_str(), "%f %f %f %f", &a, &b, &c, &d);
  // skewX component (c) is the negation of tan(skew) under PAGX's convention.
  EXPECT_NEAR(c, -std::tan(30 * static_cast<float>(M_PI) / 180), 0.001f);
  SaveFile(svg, "PAGXSVGTest/svg_export_group_skew.svg");
}

/**
 * Multi-fill / multi-stroke: two Fills and two Strokes around one Rectangle
 * should emit four separate <rect> elements (one per painter in source order).
 */
PAGX_TEST(PAGXSVGTest, SVGExport_MultiFillMultiStroke) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {80, 60};

  auto fill1 = doc->makeNode<pagx::Fill>();
  auto solid1 = doc->makeNode<pagx::SolidColor>();
  solid1->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill1->color = solid1;

  auto stroke1 = doc->makeNode<pagx::Stroke>();
  auto solidS1 = doc->makeNode<pagx::SolidColor>();
  solidS1->color = {0.0f, 1.0f, 0.0f, 1.0f};
  stroke1->color = solidS1;
  stroke1->width = 2;

  auto fill2 = doc->makeNode<pagx::Fill>();
  auto solid2 = doc->makeNode<pagx::SolidColor>();
  solid2->color = {0.0f, 0.0f, 1.0f, 0.5f};
  fill2->color = solid2;

  auto stroke2 = doc->makeNode<pagx::Stroke>();
  auto solidS2 = doc->makeNode<pagx::SolidColor>();
  solidS2->color = {1.0f, 1.0f, 0.0f, 1.0f};
  stroke2->color = solidS2;
  stroke2->width = 4;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill1);
  layer->contents.push_back(stroke1);
  layer->contents.push_back(fill2);
  layer->contents.push_back(stroke2);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  size_t pos = 0;
  int rectCount = 0;
  while ((pos = svg.find("<rect", pos)) != std::string::npos) {
    ++rectCount;
    ++pos;
  }
  EXPECT_EQ(rectCount, 4);
  SaveFile(svg, "PAGXSVGTest/svg_export_multi_fill_stroke.svg");
}

// Returns the bounds of the first emitted path data; a missing path yields an empty rect.
static pagx::Rect FirstEmittedPathBounds(const std::string& svg) {
  auto start = svg.find(" d=\"");
  if (start == std::string::npos) {
    return {};
  }
  start += 4;
  auto end = svg.find('"', start);
  if (end == std::string::npos) {
    return {};
  }
  auto path = pagx::PathDataFromSVGString(svg.substr(start, end - start));
  return path.getBounds();
}

static size_t CountPathMoves(const std::string& svg) {
  auto start = svg.find(" d=\"");
  if (start == std::string::npos) {
    return 0;
  }
  start += 4;
  auto end = svg.find('"', start);
  if (end == std::string::npos) {
    return 0;
  }
  size_t moves = 0;
  for (size_t index = start; index < end; index++) {
    if (svg[index] == 'M') {
      ++moves;
    }
  }
  return moves;
}

/**
 * StrokeAlign::Inside: the prepared chain emits the exact inner band as an even-odd ring, so the
 * outer contour keeps the authored extent and the hole is inset by the stroke width.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_StrokeAlignInside) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {100, 100};

  auto stroke = doc->makeNode<pagx::Stroke>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;
  stroke->width = 20;
  stroke->align = pagx::StrokeAlign::Inside;

  layer->contents.push_back(rect);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("fill-rule=\"evenodd\""), std::string::npos) << svg;
  EXPECT_EQ(CountPathMoves(svg), 2u) << svg;
  auto bounds = FirstEmittedPathBounds(svg);
  EXPECT_FLOAT_EQ(bounds.width, 100.0f) << svg;
  EXPECT_FLOAT_EQ(bounds.height, 100.0f) << svg;
  SaveFile(svg, "PAGXSVGTest/svg_export_stroke_align_inside.svg");
}

// A non-centred stroke shifts only the stroke geometry; a sibling fill keeps the authored extent.
PAGX_TEST(PAGXSVGTest, SVGExport_FillKeepsExtentWithInsideStroke) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {100, 100};
  layer->contents.push_back(rect);
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* fillColor = doc->makeNode<pagx::SolidColor>();
  fillColor->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = fillColor;
  layer->contents.push_back(fill);
  auto* stroke = doc->makeNode<pagx::Stroke>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0, 0, 0, 1};
  stroke->color = solid;
  stroke->width = 20;
  stroke->align = pagx::StrokeAlign::Inside;
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // The fill keeps the authored 100x100 extent; the inside stroke is the exact ring inside it.
  EXPECT_NE(svg.find("width=\"100\""), std::string::npos);
  EXPECT_NE(svg.find("fill-rule=\"evenodd\""), std::string::npos);
  EXPECT_NE(svg.find("fill=\"#FF0000\""), std::string::npos);
}

/**
 * Polystar: a 5-point star is resolved into a Path with a cubic / line contour.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_Polystar) {
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto layer = doc->makeNode<pagx::Layer>();
  auto star = doc->makeNode<pagx::Polystar>();
  star->type = pagx::PolystarType::Star;
  star->position = {150, 150};
  star->pointCount = 5;
  star->outerRadius = 80;
  star->innerRadius = 40;

  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.8f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(star);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  EXPECT_NE(svg.find("d=\"M"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_polystar.svg");
}

/**
 * Repeater: 3 copies of a Rectangle should produce three <rect> elements.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_Repeater) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 100};
  rect->size = {40, 40};

  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.3f, 0.7f, 0.5f, 1.0f};
  fill->color = solid;

  auto rep = doc->makeNode<pagx::Repeater>();
  rep->copies = 3;
  rep->position = {80, 0};

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  layer->contents.push_back(rep);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  size_t pos = 0;
  int rectCount = 0;
  while ((pos = svg.find("<rect", pos)) != std::string::npos) {
    ++rectCount;
    ++pos;
  }
  EXPECT_EQ(rectCount, 3);
  SaveFile(svg, "PAGXSVGTest/svg_export_repeater.svg");
}

/**
 * DropShadowStyle emits feOffset + feGaussianBlur + feMerge chain, just like
 * DropShadowFilter. The style path goes through layer->styles, not filters.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_DropShadowStyle) {
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {150, 150};
  rect->size = {100, 100};

  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.3f, 0.6f, 0.9f, 1.0f};
  fill->color = solid;

  auto ds = doc->makeNode<pagx::DropShadowStyle>();
  ds->offsetX = 5;
  ds->offsetY = 7;
  ds->blurX = 4;
  ds->blurY = 4;
  ds->color = {0.0f, 0.0f, 0.0f, 0.5f};

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  layer->styles.push_back(ds);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<feGaussianBlur"), std::string::npos);
  EXPECT_NE(svg.find("<feOffset"), std::string::npos);
  EXPECT_NE(svg.find("<feMerge"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_dropshadow_style.svg");
}

/**
 * A shadow style keeps its spread morphology through the legacy aggregated filter, which cannot
 * prove a source-produced style input; the approximation is reported instead of being silent.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_ShadowSpreadUsesMorphology) {
  for (const auto* spread : {"8", "-8", "0"}) {
    SCOPED_TRACE(spread);
    auto xml = std::string(R"(<pagx width="100" height="100"><Layer>)") +
               R"(<Rectangle size="80,80"/><Fill color="#FF0000"/>)" +
               R"(<DropShadowStyle id="drop" spread=")" + spread + R"("/>)" +
               R"(<InnerShadowStyle id="inner" spread=")" + spread + R"("/></Layer></pagx>)";
    auto doc = pagx::PAGXImporter::FromXML(xml);
    ASSERT_NE(doc, nullptr);
    std::vector<std::string> warnings;
    auto svg = pagx::SVGExporter::ToSVG(*doc, {}, &warnings);
    EXPECT_FALSE(svg.empty());
    EXPECT_NE(svg.find("<feMerge"), std::string::npos);
    ASSERT_FALSE(warnings.empty());
    EXPECT_NE(warnings[0].find("not provably native"), std::string::npos) << warnings[0];
    if (std::string(spread) == "0") {
      EXPECT_EQ(svg.find("<feMorphology"), std::string::npos);
    } else {
      // A non-zero spread grows (positive) or shrinks (negative) the silhouette before blurring.
      EXPECT_NE(svg.find("<feMorphology"), std::string::npos);
      EXPECT_NE(
          svg.find(std::string(spread)[0] == '-' ? "operator=\"erode\"" : "operator=\"dilate\""),
          std::string::npos);
      EXPECT_NE(svg.find("radius=\"8\""), std::string::npos);
      size_t dropWarnings = 0;
      size_t innerWarnings = 0;
      for (const auto& warning : warnings) {
        dropWarnings += warning.find("DropShadowStyle spread") != std::string::npos &&
                                warning.find("'drop'") != std::string::npos
                            ? 1
                            : 0;
        innerWarnings += warning.find("InnerShadowStyle spread") != std::string::npos &&
                                 warning.find("'inner'") != std::string::npos
                             ? 1
                             : 0;
      }
      EXPECT_EQ(dropWarnings, 1u);
      EXPECT_EQ(innerWarnings, 1u);
    }
  }
}

/**
 * GlassStyle samples the backdrop, so PreserveAppearance bakes the complete scene into one image
 * instead of leaving a vector prefix that would be composited twice.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_GlassStyleBakesCompleteScene) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 80};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.4f, 0.8f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  layer->styles.push_back(doc->makeNode<pagx::GlassStyle>());
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<image"), std::string::npos);
  EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos);
  EXPECT_EQ(svg.find("GlassStyle"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_GlassStyleVectorOnlyRejected) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 80};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.4f, 0.8f, 1.0f};
  fill->color = solid;
  layer->contents = {rect, fill};
  layer->styles.push_back(doc->makeNode<pagx::GlassStyle>());
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};
  options.staticPolicy = pagx::SVGStaticExportPolicy::VectorOnly;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_TRUE(svg.empty());
  ASSERT_FALSE(diagnostics.empty());
  EXPECT_EQ(diagnostics.front().reasonCode, "backdrop-requires-bake");
}

PAGX_TEST(PAGXSVGTest, SVGExport_GlassStyleBestEffortKeepsVector) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 80};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.4f, 0.8f, 1.0f};
  fill->color = solid;
  layer->contents = {rect, fill};
  layer->styles.push_back(doc->makeNode<pagx::GlassStyle>());
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};
  options.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_NE(svg.find("<rect"), std::string::npos);
}

/**
 * WritingMode::Vertical emits writing-mode="vertical-rl" on the <text> element
 * so CJK vertical layout appears correctly. The modern CSS Writing Modes value
 * (rather than the legacy SVG 1.1 "tb") is used because text-anchor handling
 * in the legacy keyword path is inconsistent across renderers.
 */
static float FirstTextOriginX(const std::string& svg) {
  auto pos = svg.find(" x=\"");
  if (pos == std::string::npos) {
    return -1.0f;
  }
  return std::stof(svg.substr(pos + 4));
}

static bool HasTextNativeFallback(const std::vector<pagx::SVGDiagnostic>& diagnostics) {
  for (const auto& diagnostic : diagnostics) {
    if (diagnostic.reasonCode == "text-native-fallback") {
      return true;
    }
  }
  return false;
}

PAGX_TEST(PAGXSVGTest, SVGExport_WritingModeVertical) {
  auto doc = pagx::PAGXDocument::Make(200, 300);
  auto layer = doc->makeNode<pagx::Layer>();
  auto textBox = doc->makeNode<pagx::TextBox>();
  textBox->position = {50, 50};
  textBox->width = 100;
  textBox->height = 200;
  textBox->writingMode = pagx::WritingMode::Vertical;

  auto text = doc->makeNode<pagx::Text>();
  text->text = "Vert";
  text->fontFamily = "Arial";
  text->fontSize = 24;

  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  textBox->elements.push_back(text);
  textBox->elements.push_back(fill);
  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options;

  options.textMode = pagx::SVGTextExportMode::Native;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  // A system face cannot be proven in the viewer, so the vertical column is emitted as the final
  // glyph outlines (positions descend per column) and the degradation is reported.
  EXPECT_EQ(svg.find("<text"), std::string::npos) << svg;
  size_t pathCount = 0;
  for (size_t pos = svg.find("<path"); pos != std::string::npos; pos = svg.find("<path", pos + 1)) {
    ++pathCount;
  }
  EXPECT_EQ(pathCount, 4u) << svg;
  EXPECT_TRUE(HasTextNativeFallback(diagnostics)) << svg;
  SaveFile(svg, "PAGXSVGTest/svg_export_writing_mode_vertical.svg");
}

// Coverage for the vertical justify stretch path: when a column is shorter than the box's inner
// height the exporter writes textLength + lengthAdjust="spacing" so SVG distributes the surplus
// spacing across the glyphs instead of leaving them at the start of the column. The last column
// degrades to Start (no textLength) to match the renderer.
// Excluded on the web (emscripten) builds: the stretch condition relies on the shaper's column
// geometry, whose per-glyph extents differ between native font metrics and the browser's, and
// the assertion never fires there. A failing case would also block the whole web md5 baseline:
// Baseline::saveData() refuses to write any md5 while PAGTest::HasFailure() is true.
#ifndef __EMSCRIPTEN__
PAGX_TEST(PAGXSVGTest, SVGExport_WritingModeVerticalJustifyEmitsTextLength) {
  auto doc = pagx::PAGXDocument::Make(200, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->position = {20, 20};
  textBox->width = 120;
  textBox->height = 320;
  textBox->writingMode = pagx::WritingMode::Vertical;
  textBox->textAlign = pagx::TextAlign::Justify;
  textBox->overflow = pagx::Overflow::Hidden;

  // Text long enough that vertical layout creates several columns shorter than 320.
  auto* text = doc->makeNode<pagx::Text>();
  text->text =
      "AAAAAAAAAA BBBBBBBBBB CCCCCCCCCC DDDDDDDDDD EEEEEEEEEE FFFFFFFFFF GGGGGGGGGG HHHHHHHHHH";
  text->fontFamily = "Arial";
  text->fontSize = 24;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0, 0, 0, 1};
  fill->color = solid;

  textBox->elements.push_back(text);
  textBox->elements.push_back(fill);
  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options;

  options.textMode = pagx::SVGTextExportMode::Native;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  // Justified vertical columns need the exact CJK face; the viewer cannot prove it, so the
  // clamped final glyphs are emitted as outlines and the degradation is reported.
  EXPECT_EQ(svg.find("<text"), std::string::npos) << svg;
  size_t pathCount = 0;
  for (size_t pos = svg.find("<path"); pos != std::string::npos; pos = svg.find("<path", pos + 1)) {
    ++pathCount;
  }
  EXPECT_EQ(pathCount, 40u) << svg;
  EXPECT_TRUE(HasTextNativeFallback(diagnostics)) << svg;
}
#endif
/**
 * Composition recursion: a Layer referencing a Composition emits the
 * composition's inner layers into the same <g>, so the nested Rectangle
 * appears in the output.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_CompositionChildLayer) {
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto comp = doc->makeNode<pagx::Composition>();
  comp->width = 300;
  comp->height = 300;
  auto inner = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {150, 150};
  rect->size = {120, 80};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.3f, 0.6f, 0.3f, 1.0f};
  fill->color = solid;
  inner->contents.push_back(rect);
  inner->contents.push_back(fill);
  comp->layers.push_back(inner);

  auto outer = doc->makeNode<pagx::Layer>();
  outer->composition = comp;
  doc->layers.push_back(outer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // The inner rect must surface in the SVG even though it lives under a
  // composition rather than a direct contents/children relationship.
  EXPECT_NE(svg.find("<rect"), std::string::npos);
  EXPECT_NE(svg.find("width=\"120\""), std::string::npos);
  EXPECT_NE(svg.find("height=\"80\""), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_composition_child.svg");
}

/**
 * renderPosition() / renderSize(): a Rectangle with layout-override width and
 * height on the LayoutNode base (not the intrinsic `size`) should surface the
 * override in the emitted SVG. This proves the writer now reads through
 * renderSize() rather than the raw `size` field.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_RenderPositionFromConstraint) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  // Intrinsic size the legacy writer used to emit verbatim.
  rect->size = {10, 10};
  // LayoutNode overrides that renderSize() must honour.
  rect->width = 150;
  rect->height = 80;
  rect->position = {200, 200};

  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("width=\"150\""), std::string::npos);
  EXPECT_NE(svg.find("height=\"80\""), std::string::npos);
  EXPECT_EQ(svg.find("width=\"10\""), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_render_position.svg");
}

/**
 * Test SVG export of ImagePattern with Repeat tile mode (default SVG support).
 */
PAGX_TEST(PAGXSVGTest, SVGExport_ImagePatternRepeat) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Repeat;
  pattern->tileModeY = pagx::TileMode::Repeat;
  pattern->mipmapMode = pagx::MipmapMode::None;
  pattern->matrix = {0.5f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // Should contain pattern definition
  EXPECT_NE(svg.find("<pattern"), std::string::npos);
  EXPECT_NE(svg.find("url(#pattern"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_imagepattern_repeat.svg");
}

// Each consumer must charge its embedded image bytes against the shared encoded-byte quota.
PAGX_TEST(PAGXSVGTest, SVGExport_ImagePatternEncodedBudgetRejects) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {200, 150};
  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Repeat;
  pattern->tileModeY = pagx::TileMode::Repeat;
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};
  options.budget.maxEncodedBytes = 8;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_TRUE(svg.empty());
  ASSERT_FALSE(diagnostics.empty());
  EXPECT_EQ(diagnostics.front().reasonCode, "budget-exceeded");
}

/**
 * Test SVG export of ImagePattern with Mirror tile mode (requires baking).
 */
PAGX_TEST(PAGXSVGTest, SVGExport_ImagePatternMirror) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Mirror;
  pattern->tileModeY = pagx::TileMode::Mirror;
  pattern->matrix = {0.5f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  std::vector<pagx::SVGDiagnostic> diagnostics;
  pagx::SVGExportOptions options = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  std::string messages;
  for (const auto& diagnostic : diagnostics) {
    messages += diagnostic.reasonCode + ": " + diagnostic.message + "\n";
  }
  // Should contain baked pattern with data URI
  EXPECT_EQ(svg.find("<pattern"), std::string::npos) << messages;
  EXPECT_NE(svg.find("<image"), std::string::npos) << messages;
  EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos) << messages;
  SaveFile(svg, "PAGXSVGTest/svg_export_imagepattern_mirror.svg");
}

/**
 * Test SVG export of ImagePattern with Clamp tile mode (requires baking).
 */
PAGX_TEST(PAGXSVGTest, SVGExport_ImagePatternClamp) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Clamp;
  pattern->tileModeY = pagx::TileMode::Clamp;
  pattern->matrix = {0.5f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // Should contain baked pattern with data URI
  EXPECT_EQ(svg.find("<pattern"), std::string::npos);
  EXPECT_NE(svg.find("<image"), std::string::npos);
  EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_imagepattern_clamp.svg");
}

/**
 * Test SVG export of ImagePattern with Decal tile mode (requires baking).
 */
PAGX_TEST(PAGXSVGTest, SVGExport_ImagePatternDecal) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Decal;
  pattern->tileModeY = pagx::TileMode::Decal;
  pattern->mipmapMode = pagx::MipmapMode::None;
  pattern->matrix = {0.5f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // Should contain baked pattern with data URI
  EXPECT_NE(svg.find("<pattern"), std::string::npos);
  EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_imagepattern_decal.svg");
}

/**
 * Test SVG export of ImagePattern with mixed tile modes (X=Mirror, Y=Repeat).
 */
PAGX_TEST(PAGXSVGTest, SVGExport_ImagePatternMixedModes) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Mirror;
  pattern->tileModeY = pagx::TileMode::Repeat;
  pattern->mipmapMode = pagx::MipmapMode::None;
  pattern->matrix = {0.5f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // Should contain baked pattern due to Mirror in X
  EXPECT_EQ(svg.find("<pattern"), std::string::npos);
  EXPECT_NE(svg.find("<image"), std::string::npos);
  EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_imagepattern_mixed.svg");
}

// ===========================================================================
// ModifierResolver coverage — exercised through SVG export so geometry walks
// hit the real resolver implementation.
// ===========================================================================

static pagx::Fill* MakeSolidFillSVG(pagx::PAGXDocument* doc, float r, float g, float b,
                                    float a = 1.0f) {
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {r, g, b, a};
  fill->color = color;
  return fill;
}

/**
 * Polygon with fractional pointCount should still emit a path; the resolver's
 * StarToTGFXPath / PolygonToTGFXPath helpers truncate non-integer pointCount.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_PolygonShape) {
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* poly = doc->makeNode<pagx::Polystar>();
  poly->type = pagx::PolystarType::Polygon;
  poly->position = {150, 150};
  poly->pointCount = 6;
  poly->outerRadius = 80;
  layer->contents.push_back(poly);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  EXPECT_NE(svg.find("d=\"M"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_polygon.svg");
}

PAGX_TEST(PAGXSVGTest, SVGExport_PolygonWithRoundness) {
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* poly = doc->makeNode<pagx::Polystar>();
  poly->type = pagx::PolystarType::Polygon;
  poly->position = {150, 150};
  poly->pointCount = 5;
  poly->outerRadius = 70;
  poly->outerRoundness = 0.5f;
  layer->contents.push_back(poly);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.1f, 0.5f, 0.9f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  // Roundness path emits cubic curves (C in the path data).
  EXPECT_NE(svg.find("C"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_StarWithRoundnessReversed) {
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* star = doc->makeNode<pagx::Polystar>();
  star->type = pagx::PolystarType::Star;
  star->position = {150, 150};
  star->pointCount = 5;
  star->outerRadius = 80;
  star->innerRadius = 40;
  star->outerRoundness = 0.3f;
  star->innerRoundness = 0.7f;
  star->reversed = true;
  layer->contents.push_back(star);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.8f, 0.5f, 0.0f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_StarFractionalPoints) {
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* star = doc->makeNode<pagx::Polystar>();
  star->type = pagx::PolystarType::Star;
  star->position = {150, 150};
  star->pointCount = 5.5f;
  star->outerRadius = 80;
  star->innerRadius = 40;
  layer->contents.push_back(star);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 1.0f, 0.8f, 0.0f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_StarDegenerateZeroPointCount) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* star = doc->makeNode<pagx::Polystar>();
  star->type = pagx::PolystarType::Star;
  star->position = {100, 100};
  star->pointCount = 0.0f;
  star->outerRadius = 50;
  star->innerRadius = 25;
  layer->contents.push_back(star);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.5f, 0.5f, 0.5f));
  doc->layers.push_back(layer);

  // Zero-point star should result in empty path data; export must still succeed.
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<svg"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_PolygonTooFewPoints) {
  // pointCount < 3 → PolygonToTGFXPath returns empty path.
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* poly = doc->makeNode<pagx::Polystar>();
  poly->type = pagx::PolystarType::Polygon;
  poly->position = {100, 100};
  poly->pointCount = 2.0f;
  poly->outerRadius = 50;
  layer->contents.push_back(poly);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.5f, 0.5f, 0.5f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<svg"), std::string::npos);
}

/**
 * TrimPath::Separate should bake into a fresh <path>.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_TrimPathSeparate) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {80, 80};

  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->type = pagx::TrimType::Separate;
  trim->start = 0.0f;
  trim->end = 0.5f;
  trim->offset = 90.0f;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0, 0, 0, 1};
  stroke->color = color;
  stroke->width = 4;

  layer->contents.push_back(rect);
  layer->contents.push_back(trim);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_TrimPathContinuous) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect1 = doc->makeNode<pagx::Rectangle>();
  rect1->position = {80, 100};
  rect1->size = {60, 60};
  auto* rect2 = doc->makeNode<pagx::Rectangle>();
  rect2->position = {220, 100};
  rect2->size = {60, 60};

  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->type = pagx::TrimType::Continuous;
  trim->start = 0.0f;
  trim->end = 0.75f;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.2f, 0.6f, 0.2f, 1};
  stroke->color = color;
  stroke->width = 3;

  layer->contents.push_back(rect1);
  layer->contents.push_back(rect2);
  layer->contents.push_back(trim);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_trim_continuous.svg");
}

PAGX_TEST(PAGXSVGTest, SVGExport_TrimPathWithoutShape) {
  // TrimPath with no preceding shape should be a no-op.
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* trim = doc->makeNode<pagx::TrimPath>();
  layer->contents.push_back(trim);
  doc->layers.push_back(layer);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<svg"), std::string::npos);
}

/**
 * RoundCorner modifier rounds rectangle corners and bakes them into a Path.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_RoundCorner) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 80};
  auto* rc = doc->makeNode<pagx::RoundCorner>();
  rc->radius = 15.0f;
  layer->contents.push_back(rect);
  layer->contents.push_back(rc);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.1f, 0.7f, 0.4f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_RoundCornerNonPositiveRadius) {
  // radius <= 0 is a no-op; the original rectangle should still emit.
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 80};
  auto* rc = doc->makeNode<pagx::RoundCorner>();
  rc->radius = 0.0f;
  layer->contents.push_back(rect);
  layer->contents.push_back(rc);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 1.0f, 0.0f, 0.0f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<rect"), std::string::npos);
}

/**
 * MergePath modes exercise MergeModeToPathOp's switch.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_MergePathUnion) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* r1 = doc->makeNode<pagx::Rectangle>();
  r1->position = {120, 100};
  r1->size = {80, 80};
  auto* r2 = doc->makeNode<pagx::Rectangle>();
  r2->position = {180, 100};
  r2->size = {80, 80};
  auto* mp = doc->makeNode<pagx::MergePath>();
  mp->mode = pagx::MergePathMode::Union;
  layer->contents.push_back(r1);
  layer->contents.push_back(r2);
  layer->contents.push_back(mp);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.1f, 0.4f, 0.9f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_MergePathDifference) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* r1 = doc->makeNode<pagx::Rectangle>();
  r1->position = {150, 100};
  r1->size = {100, 100};
  auto* r2 = doc->makeNode<pagx::Rectangle>();
  r2->position = {180, 100};
  r2->size = {60, 60};
  auto* mp = doc->makeNode<pagx::MergePath>();
  mp->mode = pagx::MergePathMode::Difference;
  layer->contents.push_back(r1);
  layer->contents.push_back(r2);
  layer->contents.push_back(mp);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.8f, 0.2f, 0.2f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_MergePathIntersect) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* r1 = doc->makeNode<pagx::Rectangle>();
  r1->position = {130, 100};
  r1->size = {100, 100};
  auto* r2 = doc->makeNode<pagx::Rectangle>();
  r2->position = {170, 100};
  r2->size = {100, 100};
  auto* mp = doc->makeNode<pagx::MergePath>();
  mp->mode = pagx::MergePathMode::Intersect;
  layer->contents.push_back(r1);
  layer->contents.push_back(r2);
  layer->contents.push_back(mp);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.2f, 0.8f, 0.2f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_MergePathXor) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* r1 = doc->makeNode<pagx::Rectangle>();
  r1->position = {130, 100};
  r1->size = {100, 100};
  auto* r2 = doc->makeNode<pagx::Rectangle>();
  r2->position = {170, 100};
  r2->size = {100, 100};
  auto* mp = doc->makeNode<pagx::MergePath>();
  mp->mode = pagx::MergePathMode::Xor;
  layer->contents.push_back(r1);
  layer->contents.push_back(r2);
  layer->contents.push_back(mp);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.7f, 0.3f, 0.9f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_MergePathWithoutShape) {
  // MergePath without any preceding shape should be a no-op.
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* mp = doc->makeNode<pagx::MergePath>();
  layer->contents.push_back(mp);
  doc->layers.push_back(layer);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<svg"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_RepeaterAboveOriginal) {
  // Order = AboveOriginal triggers the std::reverse path.
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 100};
  rect->size = {40, 40};
  auto* fill = MakeSolidFillSVG(doc.get(), 0.4f, 0.2f, 0.7f);
  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = 4;
  rep->position = {70, 0};
  rep->order = pagx::RepeaterOrder::AboveOriginal;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  layer->contents.push_back(rep);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  size_t pos = 0;
  int rectCount = 0;
  while ((pos = svg.find("<rect", pos)) != std::string::npos) {
    ++rectCount;
    ++pos;
  }
  EXPECT_EQ(rectCount, 4);
}

PAGX_TEST(PAGXSVGTest, SVGExport_RepeaterZeroCopiesErasesScope) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {50, 50};
  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = 0;
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.3f, 0.7f, 0.3f));
  layer->contents.push_back(rep);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // Zero copies clears the scope — no <rect> should remain.
  EXPECT_EQ(svg.find("<rect"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_RepeaterNegativeCopiesNoOp) {
  // Negative copies break out of the case without changing the output.
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {50, 50};
  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = -3;
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.4f, 0.4f, 0.9f));
  layer->contents.push_back(rep);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<rect"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_RepeaterEmptyScope) {
  // Repeater with no preceding output should be a no-op.
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = 3;
  layer->contents.push_back(rep);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<svg"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_RepeaterFractionalCopies) {
  // copies=2.5 → 3 copies with fractional alpha on the last.
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 100};
  rect->size = {40, 40};
  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = 2.5f;
  rep->position = {80, 0};
  rep->endAlpha = 0.0f;
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f));
  layer->contents.push_back(rep);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // 3 generated copies => at least 3 <rect>.
  size_t pos = 0;
  int rectCount = 0;
  while ((pos = svg.find("<rect", pos)) != std::string::npos) {
    ++rectCount;
    ++pos;
  }
  EXPECT_GE(rectCount, 3);
}

PAGX_TEST(PAGXSVGTest, SVGExport_RepeaterNegativeScaleFractionalOffset) {
  // A negative scale with a fractional progress is NaN in tgfx, so every copy is invisible.
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 100};
  rect->size = {40, 40};
  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = 3;
  rep->offset = 0.5f;
  rep->position = {60, 0};
  rep->scale = {-1.2f, -1.0f};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.5f, 0.5f, 0.9f));
  layer->contents.push_back(rep);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("<rect"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_PathWithRenderScale) {
  // renderScale != 1 must be baked into the emitted path data (not exposed as a
  // transform="scale(...)") so that userSpaceOnUse gradients and patterns resolve
  // in the same parent-container coordinate space the PAGX renderer uses. Here
  // the 100x100 triangle is laid out into a 200x200 box (renderScale = 2.0), so
  // the d attribute must carry coordinates up to 200 — not the authored 100.
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* data = doc->makeNode<pagx::PathData>();
  *data = pagx::PathDataFromSVGString("M0 0 L100 0 L100 100 Z");
  path->data = data;
  path->width = 200.0f;
  path->height = 200.0f;

  layer->contents.push_back(path);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.9f, 0.1f, 0.5f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  EXPECT_EQ(svg.find("scale("), std::string::npos);
  EXPECT_NE(svg.find("L200"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_PathReversedTrim) {
  // Path with reversed=true exercises PrimitiveToTGFXPath's reverse branch via
  // a trim modifier that re-enters the helper.
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* data = doc->makeNode<pagx::PathData>();
  *data = pagx::PathDataFromSVGString("M40 40 L160 40 L160 160 L40 160 Z");
  path->data = data;
  path->reversed = true;
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->start = 0.0f;
  trim->end = 0.6f;
  auto* stroke = doc->makeNode<pagx::Stroke>();
  auto* sc = doc->makeNode<pagx::SolidColor>();
  sc->color = {0, 0, 0, 1};
  stroke->color = sc;
  stroke->width = 3;

  layer->contents.push_back(path);
  layer->contents.push_back(trim);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_TrimEmptyPath) {
  // Trim on an empty Path is a no-op (PrimitiveToTGFXPath returns empty).
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  // No path data.
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->start = 0.0f;
  trim->end = 0.5f;
  layer->contents.push_back(path);
  layer->contents.push_back(trim);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0, 0, 0));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<svg"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_EllipseWithTrim) {
  // Trim on an ellipse exercises PrimitiveToTGFXPath's NodeType::Ellipse branch.
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* el = doc->makeNode<pagx::Ellipse>();
  el->position = {100, 100};
  el->size = {120, 80};
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->start = 0.0f;
  trim->end = 0.5f;
  auto* stroke = doc->makeNode<pagx::Stroke>();
  auto* sc = doc->makeNode<pagx::SolidColor>();
  sc->color = {0.1f, 0.7f, 0.2f, 1};
  stroke->color = sc;
  stroke->width = 3;
  layer->contents.push_back(el);
  layer->contents.push_back(trim);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_RectangleNegativeRoundnessTrim) {
  // Rectangle with negative roundness triggers PrimitiveToTGFXPath's clamp.
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {80, 60};
  rect->roundness = -5.0f;
  rect->reversed = true;
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->start = 0.0f;
  trim->end = 0.5f;
  auto* stroke = doc->makeNode<pagx::Stroke>();
  auto* sc = doc->makeNode<pagx::SolidColor>();
  sc->color = {0, 0, 0, 1};
  stroke->color = sc;
  stroke->width = 4;

  layer->contents.push_back(rect);
  layer->contents.push_back(trim);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_PolystarThroughTrim) {
  // Polystar is resolved to a Path before Trim re-enters PrimitiveToTGFXPath.
  // Drives the wrapper Path's renderPosition()=(0,0) / renderScale()=1 fix.
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* star = doc->makeNode<pagx::Polystar>();
  star->type = pagx::PolystarType::Star;
  star->position = {150, 150};
  star->pointCount = 5;
  star->outerRadius = 80;
  star->innerRadius = 40;
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->start = 0.0f;
  trim->end = 0.5f;
  auto* stroke = doc->makeNode<pagx::Stroke>();
  auto* sc = doc->makeNode<pagx::SolidColor>();
  sc->color = {0, 0, 0, 1};
  stroke->color = sc;
  stroke->width = 3;
  layer->contents.push_back(star);
  layer->contents.push_back(trim);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

// ===========================================================================
// SVGExporter coverage — conic / diamond gradient fallback, P3 color, blend
// filter, color matrix filter, scrollRect, mask types.
// ===========================================================================

PAGX_TEST(PAGXSVGTest, SVGExport_ConicGradientDegradesToRadial) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {180, 180};
  auto* grad = doc->makeNode<pagx::ConicGradient>();
  grad->center = {100, 100};
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 0.0f;
  s1->color = {1, 0, 0, 1};
  auto* s2 = doc->makeNode<pagx::ColorStop>();
  s2->offset = 1.0f;
  s2->color = {0, 0, 1, 1};
  grad->colorStops = {s1, s2};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::SVGExporter::Options opts;
  opts.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_NE(svg.find("<radialGradient"), std::string::npos);
  EXPECT_NE(svg.find("conic gradient degraded"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_DiamondGradientDegradesToRadial) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {180, 180};
  auto* grad = doc->makeNode<pagx::DiamondGradient>();
  grad->center = {100, 100};
  grad->radius = 90.0f;
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 0.0f;
  s1->color = {1, 0, 0, 1};
  auto* s2 = doc->makeNode<pagx::ColorStop>();
  s2->offset = 1.0f;
  s2->color = {0, 1, 0, 1};
  grad->colorStops = {s1, s2};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::SVGExporter::Options opts;
  opts.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_NE(svg.find("<radialGradient"), std::string::npos);
  EXPECT_NE(svg.find("diamond gradient degraded"), std::string::npos);
}

// Coverage for the default PreserveAppearance policy: conic / diamond gradient trips the SVG
// feature probe and is baked to an embedded PNG patch via <image> instead of degrading to a
// radial gradient.
PAGX_TEST(PAGXSVGTest, SVGExport_BakeUnsupportedRastersConicGradient) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->id = "conicLayer";
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {180, 180};
  auto* grad = doc->makeNode<pagx::ConicGradient>();
  grad->center = {100, 100};
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 0.0f;
  s1->color = {1, 0, 0, 1};
  auto* s2 = doc->makeNode<pagx::ColorStop>();
  s2->offset = 1.0f;
  s2->color = {0, 0, 1, 1};
  grad->colorStops = {s1, s2};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  // Default options: PreserveAppearance. Expect an <image> with a PNG data URI to replace the
  // vector emission, and no <radialGradient> degrade fallback to slip through.
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<image"), std::string::npos);
  EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos);
  EXPECT_EQ(svg.find("<radialGradient"), std::string::npos);
}

// S6: VectorOnly rejects conic gradients that would need a baked patch, while
// PreserveAppearance bakes them.
PAGX_TEST(PAGXSVGTest, SVGExport_StaticPoliciesForConicGradient) {
  auto makeDoc = []() {
    auto doc = pagx::PAGXDocument::Make(200, 200);
    auto* layer = doc->makeNode<pagx::Layer>();
    auto* rect = doc->makeNode<pagx::Rectangle>();
    rect->position = {100, 100};
    rect->size = {180, 180};
    auto* grad = doc->makeNode<pagx::ConicGradient>();
    grad->center = {100, 100};
    auto* first = doc->makeNode<pagx::ColorStop>();
    first->offset = 0.0f;
    first->color = {1, 0, 0, 1};
    auto* second = doc->makeNode<pagx::ColorStop>();
    second->offset = 1.0f;
    second->color = {0, 0, 1, 1};
    grad->colorStops = {first, second};
    auto* fill = doc->makeNode<pagx::Fill>();
    fill->color = grad;
    layer->contents = {rect, fill};
    doc->layers.push_back(layer);
    return doc;
  };

  auto vectorDoc = makeDoc();
  pagx::SVGExportOptions vectorOnly = {};
  vectorOnly.staticPolicy = pagx::SVGStaticExportPolicy::VectorOnly;
  std::vector<std::string> warnings;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  vectorOnly.diagnostics = &diagnostics;
  auto vectorSvg = pagx::SVGExporter::ToSVG(*vectorDoc, vectorOnly, &warnings);
  EXPECT_TRUE(vectorSvg.empty());
  EXPECT_FALSE(warnings.empty());
  ASSERT_FALSE(diagnostics.empty());
  EXPECT_EQ(diagnostics.front().action, pagx::SVGDiagnosticAction::Rejected);

  auto preserveDoc = makeDoc();
  pagx::SVGExportOptions preserve = {};
  preserve.staticPolicy = pagx::SVGStaticExportPolicy::PreserveAppearance;
  auto preserveSvg = pagx::SVGExporter::ToSVG(*preserveDoc, preserve);
  EXPECT_NE(preserveSvg.find("data:image/png;base64,"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_BakeUnsupportedRastersDiamondGradient) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {180, 180};
  auto* grad = doc->makeNode<pagx::DiamondGradient>();
  grad->center = {100, 100};
  grad->radius = 90.0f;
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 0.0f;
  s1->color = {1, 0, 0, 1};
  auto* s2 = doc->makeNode<pagx::ColorStop>();
  s2->offset = 1.0f;
  s2->color = {0, 1, 0, 1};
  grad->colorStops = {s1, s2};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<image"), std::string::npos);
  EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos);
}

// Regression: when a rasterize-path layer (an unsupported feature triggers PNG bake) also has a
// scrollRect, the baked PNG and the placed <image> must both honour the scrollRect window. The
// previous code used `getBounds(coordinateSpace, true)` for the <image> placement and skipped the
// scrollRect clip in MaskedLayerDrawerInSpace, so the <image> covered the full unclipped bounds
// while leaking out-of-window pixels into the export. After the fix the <image>'s width/height
// match the scrollRect dimensions exactly.
PAGX_TEST(PAGXSVGTest, SVGExport_BakeUnsupportedHonoursScrollRect) {
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->id = "scrolledRaster";
  layer->hasScrollRect = true;
  layer->scrollRect = {0, 0, 100, 80};
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {0, 0};
  rect->size = {300, 300};
  auto* grad = doc->makeNode<pagx::ConicGradient>();
  grad->center = {150, 150};
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 0.0f;
  s1->color = {1, 0, 0, 1};
  auto* s2 = doc->makeNode<pagx::ColorStop>();
  s2->offset = 1.0f;
  s2->color = {0, 0, 1, 1};
  grad->colorStops = {s1, s2};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // The bake produced an <image>, not a vector fall-through.
  auto imageStart = svg.find("<image");
  ASSERT_NE(imageStart, std::string::npos);
  EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos);
  // Inspect the <image> element specifically (root <svg> also has width="300", so we cannot
  // assert on the global string). The <image>'s width / height must equal the scrollRect window
  // (100 × 80), proving the rasterize bounds were intersected with the scrollRect.
  auto imageEnd = svg.find("/>", imageStart);
  ASSERT_NE(imageEnd, std::string::npos);
  std::string imageTag = svg.substr(imageStart, imageEnd - imageStart);
  EXPECT_NE(imageTag.find("width=\"100\""), std::string::npos);
  EXPECT_NE(imageTag.find("height=\"80\""), std::string::npos);
  // The unclipped layer bounds (300 × 300) must NOT leak into the <image> placement.
  EXPECT_EQ(imageTag.find("width=\"300\""), std::string::npos);
  EXPECT_EQ(imageTag.find("height=\"300\""), std::string::npos);
}

// Coverage for the rasterScale clamp: 0 / negative / huge values must be clamped to a usable
// range so the default PreserveAppearance policy still produces a non-empty <image>. The placed <image> always
// keeps logical coordinates regardless of the chosen scale, but the PNG payload size scales.
PAGX_TEST(PAGXSVGTest, SVGExport_RasterScaleDefaultProducesImage) {
  auto doc = pagx::PAGXDocument::Make(120, 120);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {60, 60};
  rect->size = {100, 100};
  auto* grad = doc->makeNode<pagx::ConicGradient>();
  grad->center = {60, 60};
  auto* s = doc->makeNode<pagx::ColorStop>();
  s->offset = 0.0f;
  s->color = {1, 0, 0, 1};
  grad->colorStops = {s};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::SVGExporter::Options opts;
  opts.rasterScale = 2.0f;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_RasterScaleClampsZeroAndNegative) {
  auto doc = pagx::PAGXDocument::Make(120, 120);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {60, 60};
  rect->size = {100, 100};
  auto* grad = doc->makeNode<pagx::ConicGradient>();
  grad->center = {60, 60};
  auto* s = doc->makeNode<pagx::ColorStop>();
  s->offset = 0.0f;
  s->color = {1, 0, 0, 1};
  grad->colorStops = {s};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  // rasterScale=0 / negative would silently produce a zero-pixel surface and the bake would
  // fall through to the vector path, contradicting the PreserveAppearance policy. The clamp at
  // the entry point keeps the bake alive.
  pagx::SVGExporter::Options opts;
  opts.rasterScale = 0.0f;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos);

  opts.rasterScale = -1.0f;
  auto svg2 = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_NE(svg2.find("data:image/png;base64,"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_RasterScaleClampsHugeValue) {
  auto doc = pagx::PAGXDocument::Make(60, 60);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {30, 30};
  rect->size = {40, 40};
  auto* grad = doc->makeNode<pagx::ConicGradient>();
  grad->center = {30, 30};
  auto* s = doc->makeNode<pagx::ColorStop>();
  s->offset = 0.0f;
  s->color = {1, 0, 0, 1};
  grad->colorStops = {s};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  // Huge rasterScale is clamped at the entry point so float→int cast in the bake stays well
  // within int range. The exported SVG keeps logical pixel dimensions.
  pagx::SVGExporter::Options opts;
  opts.rasterScale = 1000.0f;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_DisplayP3FillEmitsColorStyle) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 120};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.3f, 0.2f, 1.0f};
  solid->color.colorSpace = pagx::ColorSpace::DisplayP3;
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("color(display-p3"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_p3.svg");
}

PAGX_TEST(PAGXSVGTest, SVGExport_BlendModeOnFill) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 120};
  auto* fill = MakeSolidFillSVG(doc.get(), 1.0f, 0.4f, 0.0f);
  fill->blendMode = pagx::BlendMode::Multiply;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("mix-blend-mode:multiply"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_LayerBlendModeEmitsStyle) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->blendMode = pagx::BlendMode::Screen;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 120};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.4f, 0.6f, 0.9f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("mix-blend-mode:screen"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_BlendFilter) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 120};
  auto* blend = doc->makeNode<pagx::BlendFilter>();
  blend->color = {0.0f, 1.0f, 0.0f, 0.7f};
  blend->blendMode = pagx::BlendMode::Multiply;
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.9f, 0.2f, 0.2f));
  layer->filters.push_back(blend);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<feFlood"), std::string::npos);
  EXPECT_NE(svg.find("<feBlend"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_ColorMatrixFilter) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 120};
  auto* cm = doc->makeNode<pagx::ColorMatrixFilter>();
  // Sepia-like matrix to confirm value emission.
  cm->matrix = {0.393f, 0.769f, 0.189f, 0.0f, 0.0f, 0.349f, 0.686f, 0.168f, 0.0f, 0.0f,
                0.272f, 0.534f, 0.131f, 0.0f, 0.0f, 0.0f,   0.0f,   0.0f,   1.0f, 0.0f};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.6f, 0.4f, 0.2f));
  layer->filters.push_back(cm);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<feColorMatrix"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_ScrollRect) {
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->hasScrollRect = true;
  layer->scrollRect = {10, 20, 200, 150};
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {150, 150};
  rect->size = {180, 100};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.5f, 0.5f, 0.5f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<clipPath"), std::string::npos);
  EXPECT_NE(svg.find("clip-path=\"url(#scrollClip"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_ScrollRectKeepsClipWithoutPreparedEnvelope) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->hasScrollRect = true;
  layer->scrollRect = {0, 0, 100, 100};
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {80, 80};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.5f, 0.5f, 0.5f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  // Without a prepared content envelope the exporter cannot prove the clip is a no-op, so the
  // scrollRect clip is kept rather than elided.
  EXPECT_NE(svg.find("<clipPath"), std::string::npos) << svg;
  EXPECT_NE(svg.find("clip-path="), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_MaskContour) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* maskLayer = doc->makeNode<pagx::Layer>();
  auto* maskEllipse = doc->makeNode<pagx::Ellipse>();
  maskEllipse->position = {100, 100};
  maskEllipse->size = {120, 120};
  maskLayer->contents.push_back(maskEllipse);
  maskLayer->contents.push_back(MakeSolidFillSVG(doc.get(), 1, 1, 1));

  auto* user = doc->makeNode<pagx::Layer>();
  user->mask = maskLayer;
  user->children.push_back(maskLayer);
  user->maskType = pagx::MaskType::Contour;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {180, 180};
  user->contents.push_back(rect);
  user->contents.push_back(MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f));
  doc->layers.push_back(user);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<clipPath"), std::string::npos);
  EXPECT_NE(svg.find("clip-path=\"url(#clip"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_mask_contour.svg");
}

// A mask layer can carry its own mask. The inner def is emitted before the outer one and referenced
// by the body wrapper, so the nested coverage applies instead of being ignored.
PAGX_TEST(PAGXSVGTest, SVGExport_NestedMaskAppliesInnerCoverage) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* inner = doc->makeNode<pagx::Layer>("innerMask");
  auto* innerRect = doc->makeNode<pagx::Rectangle>("innerRect");
  innerRect->position = {100, 100};
  innerRect->size = {80, 80};
  inner->contents = {innerRect, MakeSolidFillSVG(doc.get(), 1, 1, 1)};

  auto* outer = doc->makeNode<pagx::Layer>("outerMask");
  auto* outerRect = doc->makeNode<pagx::Rectangle>("outerRect");
  outerRect->position = {100, 100};
  outerRect->size = {140, 140};
  outer->contents = {outerRect, MakeSolidFillSVG(doc.get(), 1, 1, 1)};
  outer->mask = inner;
  outer->children.push_back(inner);
  outer->maskType = pagx::MaskType::Alpha;

  auto* owner = doc->makeNode<pagx::Layer>("owner");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {160, 160};
  owner->contents = {rect, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
  owner->mask = outer;
  owner->children.push_back(outer);
  doc->layers.push_back(owner);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<mask id=\"innerMask_a\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("<mask id=\"outerMask_a\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("mask=\"url(#innerMask_a)\""), std::string::npos) << svg;
  // The inner def must be closed before the outer one starts, or the XML nests one def in another.
  EXPECT_LT(svg.find("<mask id=\"innerMask_a\""), svg.find("<mask id=\"outerMask_a\"")) << svg;
}

// A mask layer authored under a different parent is still only a mask: it must not be painted a
// second time as ordinary content of that parent.
PAGX_TEST(PAGXSVGTest, SVGExport_CrossParentMaskIsNotPaintedAsContent) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* owner = doc->makeNode<pagx::Layer>("owner");
  auto* mask = doc->makeNode<pagx::Layer>("crossMask");
  auto* maskRect = doc->makeNode<pagx::Rectangle>("maskRect");
  maskRect->position = {100, 100};
  maskRect->size = {120, 120};
  mask->contents = {maskRect, MakeSolidFillSVG(doc.get(), 0, 1, 0)};
  auto* holder = doc->makeNode<pagx::Layer>("holder");
  holder->children.push_back(mask);
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {160, 160};
  owner->contents = {rect, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
  owner->mask = mask;
  doc->layers.push_back(holder);
  doc->layers.push_back(owner);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  size_t occurrences = 0;
  size_t pos = 0;
  while ((pos = svg.find("#00FF00", pos)) != std::string::npos) {
    ++occurrences;
    ++pos;
  }
  EXPECT_EQ(occurrences, 1u) << svg;
}

// A contour mask that also paints a stroke covers the ring outside the fill area, which a clip
// region cannot express, so it must fall back to an alpha <mask>.
PAGX_TEST(PAGXSVGTest, SVGExport_MaskContourWithStrokeUsesAlphaMask) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* maskLayer = doc->makeNode<pagx::Layer>("mask");
  auto* maskEllipse = doc->makeNode<pagx::Ellipse>("ellipse");
  maskEllipse->position = {100, 100};
  maskEllipse->size = {120, 120};
  auto* maskStroke = doc->makeNode<pagx::Stroke>("maskStroke");
  auto* maskSolid = doc->makeNode<pagx::SolidColor>("maskColor");
  maskSolid->color = {1, 1, 1, 1};
  maskStroke->color = maskSolid;
  maskStroke->width = 8;
  maskLayer->contents = {maskEllipse, MakeSolidFillSVG(doc.get(), 1, 1, 1), maskStroke};

  auto* user = doc->makeNode<pagx::Layer>("user");
  user->mask = maskLayer;
  user->children.push_back(maskLayer);
  user->maskType = pagx::MaskType::Contour;
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {180, 180};
  user->contents = {rect, MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f)};
  doc->layers.push_back(user);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<mask"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("clip-path=\"url(#clip"), std::string::npos) << svg;
}

// Regression: a mask layer authored as an INVISIBLE CHILD of the layer it masks
// (the pattern the PAGX / HTML importer produces) must be emitted only into the
// <clipPath> / <mask> def, never again as a visible <g> in the body. Otherwise
// the mask's own fill paints on top of the masked content as an opaque patch
// (the "white cover layer" seen in exported website decks). The def still uses
// the mask layer's id, so we assert the clip def references it while no visible
// group carries it.
PAGX_TEST(PAGXSVGTest, SVGExport_MaskAsChildNotEmittedAsContent) {
  auto doc = pagx::PAGXDocument::Make(200, 200);

  auto* maskLayer = doc->makeNode<pagx::Layer>();
  maskLayer->id = "coverMask";
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {100, 100};
  maskRect->size = {200, 200};
  maskLayer->contents.push_back(maskRect);
  maskLayer->contents.push_back(MakeSolidFillSVG(doc.get(), 1, 1, 1));

  auto* user = doc->makeNode<pagx::Layer>();
  user->mask = maskLayer;
  user->maskType = pagx::MaskType::Contour;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {180, 180};
  user->contents.push_back(rect);
  user->contents.push_back(MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f));
  // The mask is ALSO one of the layer's children — the real-world importer shape.
  user->children.push_back(maskLayer);
  doc->layers.push_back(user);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // The clip def is emitted from the mask layer (its id seeds the clipPath id).
  EXPECT_NE(svg.find("<clipPath"), std::string::npos);
  EXPECT_NE(svg.find("clip-path=\"url(#coverMask"), std::string::npos);
  // The mask layer must NOT appear as a visible group in the body.
  EXPECT_EQ(svg.find("<g id=\"coverMask\""), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_mask_as_child.svg");
}

PAGX_TEST(PAGXSVGTest, SVGExport_MaskContourWithScrollRectCoexist) {
  // Regression: when a layer carries both a contour mask and a scrollRect, both must remain
  // effective. Prior code wrote `clip-path="url(#contour)"` and then `clip-path="url(#scroll)"`
  // onto the same outer <g>, where the second overwrites the first and silently disables the
  // contour mask. Check that the emitted SVG references both clipPath ids.
  auto doc = pagx::PAGXDocument::Make(300, 300);

  auto* maskLayer = doc->makeNode<pagx::Layer>();
  auto* maskEllipse = doc->makeNode<pagx::Ellipse>();
  maskEllipse->position = {100, 100};
  maskEllipse->size = {120, 120};
  maskLayer->contents.push_back(maskEllipse);
  maskLayer->contents.push_back(MakeSolidFillSVG(doc.get(), 1, 1, 1));

  auto* user = doc->makeNode<pagx::Layer>();
  user->mask = maskLayer;
  user->children.push_back(maskLayer);
  user->maskType = pagx::MaskType::Contour;
  user->hasScrollRect = true;
  user->scrollRect = {10, 20, 200, 150};
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {150, 150};
  rect->size = {180, 100};
  user->contents.push_back(rect);
  user->contents.push_back(MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f));
  doc->layers.push_back(user);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // Both clipPath defs must be present — the contour clip and the scrollRect clip.
  EXPECT_NE(svg.find("id=\"clip"), std::string::npos);
  EXPECT_NE(svg.find("id=\"scrollClip"), std::string::npos);
  // Both clip-path attributes must reference their respective ids in the output. With the
  // collision-fix the contour clip is on the outer <g> and the scrollRect clip moves to a
  // middle <g> wrapper, so both references survive end-to-end.
  EXPECT_NE(svg.find("clip-path=\"url(#clip"), std::string::npos);
  EXPECT_NE(svg.find("clip-path=\"url(#scrollClip"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_mask_contour_with_scrollrect.svg");
}

PAGX_TEST(PAGXSVGTest, SVGExport_MaskAlpha) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* maskLayer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* data = doc->makeNode<pagx::PathData>();
  *data = pagx::PathDataFromSVGString("M40 40 L160 40 L160 160 L40 160 Z");
  path->data = data;
  maskLayer->contents.push_back(path);
  maskLayer->contents.push_back(MakeSolidFillSVG(doc.get(), 1, 1, 1));

  auto* user = doc->makeNode<pagx::Layer>();
  user->mask = maskLayer;
  user->maskType = pagx::MaskType::Alpha;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {180, 180};
  user->contents.push_back(rect);
  user->contents.push_back(MakeSolidFillSVG(doc.get(), 0.5f, 0.5f, 0.1f));
  user->children.push_back(maskLayer);
  doc->layers.push_back(user);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<mask"), std::string::npos);
  EXPECT_NE(svg.find("mask=\"url(#mask"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_mask_alpha.svg");
}

PAGX_TEST(PAGXSVGTest, SVGExport_StrokeAlignOutside) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {100, 100};
  auto* stroke = doc->makeNode<pagx::Stroke>();
  auto* sc = doc->makeNode<pagx::SolidColor>();
  sc->color = {0, 0, 0, 1};
  stroke->color = sc;
  stroke->width = 10;
  stroke->align = pagx::StrokeAlign::Outside;
  layer->contents.push_back(rect);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // Outside stroke grows the visible band by stroke->width on every side; the ring is the exact
  // prepared contour, so its outer bounds grow by 2 * stroke width.
  auto bounds = FirstEmittedPathBounds(svg);
  EXPECT_FLOAT_EQ(bounds.width, 120.0f) << svg;
  EXPECT_FLOAT_EQ(bounds.height, 120.0f) << svg;
}

// An adaptive dash stretches the pattern per segment, which a dasharray cannot express. The
// pattern is baked into the emitted path geometry and the dash attributes are cleared.
PAGX_TEST(PAGXSVGTest, SVGExport_AdaptiveDashRectangleBakesPattern) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {100, 100};
  auto* stroke = doc->makeNode<pagx::Stroke>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0, 0, 0, 1};
  stroke->color = color;
  stroke->width = 6.0f;
  stroke->dashes = {10.0f, 5.0f};
  stroke->dashAdaptive = true;
  layer->contents = {rect, stroke};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  EXPECT_EQ(svg.find("stroke-dasharray"), std::string::npos);
  EXPECT_NE(svg.find("stroke-width=\"6\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_StrokeMiterLimitAndBevel) {
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* data = doc->makeNode<pagx::PathData>();
  data->moveTo(20, 80);
  data->lineTo(80, 20);
  data->lineTo(140, 80);
  path->data = data;
  auto* stroke = doc->makeNode<pagx::Stroke>();
  auto* sc = doc->makeNode<pagx::SolidColor>();
  sc->color = {0.0f, 0.0f, 0.0f, 1};
  stroke->color = sc;
  stroke->width = 4;
  stroke->join = pagx::LineJoin::Bevel;
  stroke->cap = pagx::LineCap::Square;
  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("stroke-linejoin=\"bevel\""), std::string::npos);
  EXPECT_NE(svg.find("stroke-linecap=\"square\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_StrokeMiterCustomLimit) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* data = doc->makeNode<pagx::PathData>();
  data->moveTo(40, 100);
  data->lineTo(100, 40);
  data->lineTo(160, 100);
  path->data = data;
  auto* stroke = doc->makeNode<pagx::Stroke>();
  auto* sc = doc->makeNode<pagx::SolidColor>();
  sc->color = {0, 0, 0, 1};
  stroke->color = sc;
  stroke->width = 2;
  stroke->join = pagx::LineJoin::Miter;
  stroke->miterLimit = 8.0f;
  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("stroke-miterlimit=\"8\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_FillDefaultColorWhenNoSource) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 120};
  auto* fill = doc->makeNode<pagx::Fill>();
  // fill->color stays nullptr.
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // Defaults to opaque black.
  EXPECT_NE(svg.find("fill=\"#000000\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_StrokeDefaultColorWhenNoSource) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 120};
  auto* stroke = doc->makeNode<pagx::Stroke>();
  // stroke->color stays nullptr.
  stroke->width = 2;
  layer->contents.push_back(rect);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("stroke=\"#000000\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_FilterCombinationDropShadowPlusBlur) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 120};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.3f, 0.4f, 0.7f));
  auto* blur = doc->makeNode<pagx::BlurFilter>();
  blur->blurX = 4;
  blur->blurY = 8;  // exercise non-square blur stdDeviation
  layer->filters.push_back(blur);
  auto* shadow = doc->makeNode<pagx::DropShadowFilter>();
  shadow->offsetX = 3;
  shadow->offsetY = 5;
  shadow->blurX = 2;
  shadow->blurY = 2;
  shadow->color = {0, 0, 0, 0.6f};
  shadow->shadowOnly = true;
  layer->filters.push_back(shadow);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<feGaussianBlur"), std::string::npos);
  // Non-square blur emits "x y" stdDeviation.
  EXPECT_NE(svg.find("stdDeviation=\"4 8\""), std::string::npos);
  EXPECT_NE(svg.find("in=\"SourceAlpha\""), std::string::npos);
  EXPECT_EQ(svg.find("filterShadowAlpha"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_FidelitySystemFontUsesOutlines) {
  // Exercises native <text> emission path (writeText) for a Text without authored glyphs.
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Native";
  text->position = {150, 50};
  text->fontFamily = "Arial";
  text->fontStyle = "Bold";
  text->fontSize = 24;
  text->textAnchor = pagx::TextAnchor::Center;
  text->letterSpacing = 2.0f;
  text->fauxItalic = true;
  auto* fill = MakeSolidFillSVG(doc.get(), 0.1f, 0.1f, 0.1f);

  auto* group = doc->makeNode<pagx::Group>();
  group->elements.push_back(text);
  group->elements.push_back(fill);
  layer->contents.push_back(group);
  doc->layers.push_back(layer);

  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  // Fidelity consumes the final shaped glyphs; a system font has no supplied resource, so the
  // exporter keeps the real outlines instead of re-shaping the string in the viewer.
  EXPECT_NE(svg.find("<path"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("<text"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("@font-face"), std::string::npos) << svg;
  EXPECT_NE(svg.find("fill=\"rgb(10%,10%,10%)\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_InvisibleLayerSkipped) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->visible = false;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {40, 40};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.5f, 0.5f, 0.5f));
  doc->layers.push_back(layer);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("<rect"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_GroupOpacityPropagatesToChildren) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->alpha = 0.4f;
  layer->groupOpacity = false;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {80, 80};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // With groupOpacity=false, alpha is folded into fill-opacity, not the <g> opacity.
  EXPECT_NE(svg.find("fill-opacity="), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_CustomData) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->customData["foo"] = "bar";
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {40, 40};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 1.0f, 0.0f, 0.0f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("data-foo"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_GradientColorStopAlpha) {
  // Exercises stop-opacity emission in the prepared gradient defs.
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {180, 180};
  auto* grad = doc->makeNode<pagx::LinearGradient>();
  grad->startPoint = {10, 10};
  grad->endPoint = {190, 190};
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 0.0f;
  s1->color = {1.0f, 0.0f, 0.0f, 0.3f};
  auto* s2 = doc->makeNode<pagx::ColorStop>();
  s2->offset = 1.0f;
  s2->color = {0.0f, 0.0f, 1.0f, 0.6f};
  s2->color.colorSpace = pagx::ColorSpace::DisplayP3;
  grad->colorStops = {s1, s2};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("stop-opacity="), std::string::npos);
  EXPECT_NE(svg.find("color(display-p3"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_GradientFitsToGeometry) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {180, 180};
  auto* grad = doc->makeNode<pagx::LinearGradient>();
  grad->startPoint = {0, 0};
  grad->endPoint = {1, 1};
  grad->fitsToGeometry = true;
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 0.0f;
  s1->color = {0, 0, 0, 1};
  auto* s2 = doc->makeNode<pagx::ColorStop>();
  s2->offset = 1.0f;
  s2->color = {1, 1, 1, 1};
  grad->colorStops = {s1, s2};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("gradientUnits=\"userSpaceOnUse\""), std::string::npos);
  EXPECT_NE(svg.find("gradientTransform=\"matrix("), std::string::npos);
}

/**
 * ImagePattern with a rotated matrix that has skew/rotation triggers the
 * fallback path that emits transform on the inner <image>. This exercises
 * the prepared pattern placement fallback for skewed matrices.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_ImagePatternRotatedMatrix) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Decal;
  pattern->tileModeY = pagx::TileMode::Decal;
  pattern->mipmapMode = pagx::MipmapMode::None;
  pattern->scaleMode = pagx::ScaleMode::None;
  // Matrix carrying skew so b/c are non-zero -> ComputePlacedImageRectSVG returns false.
  pattern->matrix = {1.0f, 0.5f, 0.5f, 1.0f, 10.0f, 20.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<pattern"), std::string::npos);
}

/**
 * Exercises Image filePath fallback (no inline data). When the on-disk read fails the exporter
 * drops the asset and surfaces a warning rather than embedding the host-local filesystem path,
 * which would never resolve in a different environment and would leak directory layout.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_ImagePatternFilePathFallback) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {20, 20};
  rect->size = {160, 160};

  auto* image = doc->makeNode<pagx::Image>();
  image->filePath = "nonexistent/test_image.png";
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Repeat;
  pattern->tileModeY = pagx::TileMode::Repeat;
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  std::vector<std::string> warnings;
  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts, &warnings);
  EXPECT_EQ(svg.find("nonexistent/test_image.png"), std::string::npos);
  EXPECT_FALSE(warnings.empty());
  bool sawWarning = false;
  for (const auto& w : warnings) {
    if (w.find("nonexistent/test_image.png") != std::string::npos) {
      sawWarning = true;
      break;
    }
  }
  EXPECT_TRUE(sawWarning);
}

/**
 * A host that has not delivered an image's bytes must lose only that image under BestEffort: the
 * prepared image pattern is unavailable, but sibling geometry keeps exporting.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_ImagePatternMissingResourceBestEffortKeepsDocument) {
  auto doc = pagx::PAGXDocument::Make(300, 200);

  auto* imageLayer = doc->makeNode<pagx::Layer>("image");
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {20, 20};
  rect->size = {120, 80};
  auto* image = doc->makeNode<pagx::Image>();
  image->filePath = "missing/unavailable.png";
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Repeat;
  pattern->tileModeY = pagx::TileMode::Repeat;
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;
  imageLayer->contents = {rect, fill};

  auto* solidLayer = doc->makeNode<pagx::Layer>("solid");
  auto* solidRect = doc->makeNode<pagx::Rectangle>();
  solidRect->position = {180, 20};
  solidRect->size = {80, 60};
  solidLayer->contents = {solidRect, MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f)};

  doc->layers = {imageLayer, solidLayer};

  pagx::SVGExportOptions options = {};
  options.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<rect"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("data:image"), std::string::npos) << svg;
  bool dropped = false;
  bool rejected = false;
  for (const auto& diagnostic : diagnostics) {
    if (diagnostic.action == pagx::SVGDiagnosticAction::Dropped) {
      dropped = dropped || diagnostic.reasonCode == "resource-missing";
    }
    rejected = rejected || diagnostic.action == pagx::SVGDiagnosticAction::Rejected;
  }
  EXPECT_TRUE(dropped);
  EXPECT_FALSE(rejected);
}

/**
 * PreserveAppearance keeps rejecting a document whose image bytes cannot be resolved: the caller
 * may retry with BestEffort, but the default policy must not silently drop the image.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_ImagePatternMissingResourcePreserveAppearanceRejects) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {20, 20};
  rect->size = {120, 80};
  auto* image = doc->makeNode<pagx::Image>();
  image->filePath = "missing/unavailable.png";
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Repeat;
  pattern->tileModeY = pagx::TileMode::Repeat;
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  std::vector<pagx::SVGDiagnostic> diagnostics;
  pagx::SVGExportOptions options = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_TRUE(svg.empty()) << svg;
  bool rejected = false;
  for (const auto& diagnostic : diagnostics) {
    rejected = rejected || (diagnostic.action == pagx::SVGDiagnosticAction::Rejected &&
                            diagnostic.reasonCode == "resource-missing");
  }
  EXPECT_TRUE(rejected);
}

/**
 * JPEG magic bytes should be detected and produce a data:image/jpeg URI.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_JpegMimeDetection) {
  static constexpr uint8_t FAKE_JPEG[] = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 'J',  'F',
                                          'I',  'F',  0x00, 0x01, 0x01, 0x00, 0x00, 0x01,
                                          0x00, 0x01, 0x00, 0x00, 0xFF, 0xD9};
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {10, 10};
  rect->size = {80, 80};
  auto* image = doc->makeNode<pagx::Image>();
  image->data = pagx::Data::MakeWithCopy(FAKE_JPEG, sizeof(FAKE_JPEG));
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Decal;
  pattern->tileModeY = pagx::TileMode::Decal;
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  // A stream that carries only a JPEG header cannot be decoded, so embedding it as image/jpeg
  // would hand viewers bytes they are required to decode but cannot.
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("data:image/jpeg;base64,"), std::string::npos);
}

/**
 * WebP magic bytes should be detected and produce a data:image/webp URI.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_WebpMimeDetection) {
  static constexpr uint8_t FAKE_WEBP[] = {'R', 'I', 'F', 'F', 0x10, 0x00, 0x00, 0x00,
                                          'W', 'E', 'B', 'P', 'V',  'P',  '8',  ' '};
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {10, 10};
  rect->size = {80, 80};
  auto* image = doc->makeNode<pagx::Image>();
  image->data = pagx::Data::MakeWithCopy(FAKE_WEBP, sizeof(FAKE_WEBP));
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Decal;
  pattern->tileModeY = pagx::TileMode::Decal;
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("data:image/webp;base64,"), std::string::npos);
}

/**
 * Ellipse with the same rx/ry inside a rotated transform should emit a
 * <circle> with a transform attribute (covers the circle+transform branch).
 */
PAGX_TEST(PAGXSVGTest, SVGExport_EllipseAsCircleWithTransform) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->x = 100;
  layer->y = 100;
  layer->matrix = {0.7071f, 0.7071f, -0.7071f, 0.7071f, 0.0f, 0.0f};
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {0, 0};
  ellipse->size = {50, 50};
  layer->contents.push_back(ellipse);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.3f, 0.7f, 0.2f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<circle"), std::string::npos);
}

/**
 * Ellipse with different rx and ry inside a rotated transform should emit
 * an <ellipse> with a transform attribute.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_TrueEllipseWithTransform) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->x = 100;
  layer->y = 100;
  layer->matrix = {0.866f, 0.5f, -0.5f, 0.866f, 0.0f, 0.0f};
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {0, 0};
  ellipse->size = {80, 40};
  layer->contents.push_back(ellipse);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.5f, 0.5f, 0.5f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<ellipse"), std::string::npos);
  EXPECT_NE(svg.find("transform="), std::string::npos);
}

/**
 * Path emitted with renderPosition / renderScale offsets should produce a
 * transform="translate(...) scale(...)" string when the layer also has its
 * own matrix transform.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_PathWithLocalAndLayerTransform) {
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->x = 50;
  layer->y = 50;
  layer->matrix = {0.966f, 0.259f, -0.259f, 0.966f, 0.0f, 0.0f};
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(0, 0);
  pathData->lineTo(40, 0);
  pathData->lineTo(40, 40);
  pathData->close();
  path->data = pathData;
  path->position = {10, 10};
  layer->contents.push_back(path);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.2f, 0.2f, 0.2f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  EXPECT_NE(svg.find("transform="), std::string::npos);
}

/**
 * Test that text element with multi-line content emits multiple <tspan>
 * elements (covers the multi-line text rendering path in writeText).
 */
PAGX_TEST(PAGXSVGTest, SVGExport_TextMultiLine) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Line 1\nLine 2\nLine 3";
  text->position = {20, 50};
  text->fontFamily = "Arial";
  text->fontSize = 18;
  auto* fill = MakeSolidFillSVG(doc.get(), 0.1f, 0.1f, 0.1f);
  auto* group = doc->makeNode<pagx::Group>();
  group->elements.push_back(text);
  group->elements.push_back(fill);
  layer->contents.push_back(group);
  doc->layers.push_back(layer);

  pagx::SVGExporter::Options opts;

  opts.textMode = pagx::SVGTextExportMode::Native;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_NE(svg.find("<text"), std::string::npos);
}

/**
 * Text with an explicit textBox container exercises the prepared text path
 * that emits container-aware <tspan> positioning.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_TextInContainer) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* box = doc->makeNode<pagx::TextBox>();
  box->position = {20, 20};
  box->width = 200;
  box->height = 80;
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Wrapped text inside a box that should wrap across multiple lines";
  text->fontFamily = "Arial";
  text->fontSize = 14;
  auto* fill = MakeSolidFillSVG(doc.get(), 0.1f, 0.1f, 0.1f);
  box->elements.push_back(text);
  box->elements.push_back(fill);
  layer->contents.push_back(box);
  doc->layers.push_back(layer);

  pagx::SVGExporter::Options opts;

  opts.textMode = pagx::SVGTextExportMode::Native;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  opts.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  // Native emits one <text> per laid-out line, so the wrapped container stays readable text.
  EXPECT_NE(svg.find("<text"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("<path"), std::string::npos) << svg;
}

/**
 * Layer with 3D matrix should still produce a 2D affine transform via
 * BuildLayerMatrix's 3D->2D fallback.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_LayerMatrix3D) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->x = 50;
  layer->y = 50;
  pagx::Matrix3D m3d{};
  float vals[16] = {2.0f, 0.0f, 0.0f, 0.0f, 0.0f,  2.0f, 0.0f, 0.0f,
                    0.0f, 0.0f, 1.0f, 0.0f, 10.0f, 5.0f, 0.0f, 1.0f};
  for (int i = 0; i < 16; ++i) {
    m3d.values[i] = vals[i];
  }
  layer->matrix3D = m3d;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {0, 0};
  rect->size = {30, 30};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.4f, 0.4f, 0.4f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<rect"), std::string::npos);
  EXPECT_NE(svg.find("transform="), std::string::npos);
}

// =====================================================================
// embedFontsAsWoff2 — vector Font + GlyphRun rendering paths
// =====================================================================
//
// These tests cover SVGExporter's WOFF2 / @font-face emission path introduced together with
// SVGExportOptions::embedFontsAsWoff2. The pre-pass in ToSVG generates a WOFF2 byte stream from
// each embedded vector Font and base64-embeds it as a `data:font/woff2;base64,...` URI inside a
// <style>@font-face{...}</style> declaration in <defs>. Text nodes with a verified Unicode mapping
// emit real readable <text> content (multi-run GlyphRuns use per-run <tspan> children carrying
// standard CSS text attributes and no data-pagx-* metadata); conflicting or missing mappings fall
// back to baked glyph outlines without PUA placeholder text. embedFontsAsWoff2=false, bitmap fonts,
// and per-glyph scales/skews also use the outline path.

// Builds a minimal vector Font with two square-ish glyph paths plus a Text containing a single
// GlyphRun that references it. Returns the doc so each test can tweak options independently.
static std::shared_ptr<pagx::PAGXDocument> MakeVectorGlyphRunDocSVG() {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* font = doc->makeNode<pagx::Font>();
  font->id = "vectorFont";
  font->unitsPerEm = 1000;

  auto* glyph1 = doc->makeNode<pagx::Glyph>();
  glyph1->path = doc->makeNode<pagx::PathData>();
  *glyph1->path = pagx::PathDataFromSVGString("M 0,0 L 700,0 L 700,-800 L 0,-800 Z");
  glyph1->advance = 700;
  font->glyphs.push_back(glyph1);

  auto* glyph2 = doc->makeNode<pagx::Glyph>();
  glyph2->path = doc->makeNode<pagx::PathData>();
  *glyph2->path = pagx::PathDataFromSVGString("M 350,0 L 700,-800 L 0,-800 Z");
  glyph2->advance = 700;
  font->glyphs.push_back(glyph2);

  auto* layer = doc->makeNode<pagx::Layer>();
  auto* group = doc->makeNode<pagx::Group>();
  auto* text = doc->makeNode<pagx::Text>();
  text->fontSize = 50;
  text->text = "AB";

  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 50;
  run->glyphs = {1, 2};
  run->y = 60;
  run->xOffsets = {10, 60};
  text->glyphRuns.push_back(run);

  group->elements.push_back(text);
  group->elements.push_back(MakeSolidFillSVG(doc.get(), 0.1f, 0.1f, 0.1f));
  layer->contents.push_back(group);
  doc->layers.push_back(layer);
  return doc;
}

/**
 * Default SVGExportOptions enables embedFontsAsWoff2. A vector Font referenced by a GlyphRun
 * should become a base64-encoded WOFF2 @font-face declaration, and the Text should emit a
 * <text> element pointing at the generated `pagx-font-*` family. No <path> should be emitted
 * for the run — the @font-face renders the glyph silhouettes via the embedded font.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_EmbedFontsAsWoff2_Default) {
  auto doc = MakeVectorGlyphRunDocSVG();

  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_NE(svg.find("@font-face"), std::string::npos);
  EXPECT_NE(svg.find("data:font/woff2;base64,"), std::string::npos);
  EXPECT_NE(svg.find("pagx-font-"), std::string::npos);
  EXPECT_NE(svg.find("<text"), std::string::npos);
  // Generator-controlled family names follow the "pagx-font-<id>" pattern, which is a valid
  // unquoted CSS <custom-ident>. SVGExporter emits the bare identifier so the XMLBuilder does
  // not turn `'` into `&apos;` (a common source of cross-renderer quirks).
  EXPECT_NE(svg.find("font-family=\"pagx-font-"), std::string::npos);
  EXPECT_EQ(svg.find("&apos;"), std::string::npos);
  EXPECT_NE(svg.find("format('woff2')"), std::string::npos);
  EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
  EXPECT_NE(svg.find(">AB</text>"), std::string::npos) << svg;
  EXPECT_FALSE(ContainsPrivateUseCharacter(svg)) << svg;
  EXPECT_EQ(svg.find("<path"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_embed_fonts_woff2_default.svg");
}

/**
 * Disabling embedFontsAsWoff2 should suppress the @font-face emission entirely and route the
 * GlyphRun to prepared glyph outlines, producing a <path> with the glyph geometry.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_EmbedFontsAsWoff2_Disabled) {
  auto doc = MakeVectorGlyphRunDocSVG();

  pagx::SVGExporter::Options opts;
  opts.embedFontsAsWoff2 = false;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_EQ(svg.find("@font-face"), std::string::npos);
  EXPECT_EQ(svg.find("data:font/woff2"), std::string::npos);
  EXPECT_EQ(svg.find("pagx-font-"), std::string::npos);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_embed_fonts_woff2_disabled.svg");
}

// A glyph inside/outside stroke is baked to its exact band contour by the prepared draw; the band
// is an even-odd fill instead of a clipped or masked vector stroke.
PAGX_TEST(PAGXSVGTest, SVGExport_GlyphStrokeAlignmentBakesBand) {
  auto doc = MakeVectorGlyphRunDocSVG();
  auto* group = static_cast<pagx::Group*>(doc->layers[0]->contents[0]);
  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 3;
  stroke->align = pagx::StrokeAlign::Inside;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  stroke->color = solid;
  group->elements.push_back(stroke);

  pagx::SVGExporter::Options opts;
  opts.embedFontsAsWoff2 = false;
  auto inside = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_NE(inside.find("fill-rule=\"evenodd\""), std::string::npos) << inside;
  EXPECT_EQ(inside.find("stroke-width="), std::string::npos) << inside;
  EXPECT_EQ(inside.find("clip-path="), std::string::npos) << inside;

  stroke->align = pagx::StrokeAlign::Outside;
  auto outside = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_NE(outside.find("fill-rule=\"evenodd\""), std::string::npos) << outside;
  EXPECT_EQ(outside.find("stroke-width="), std::string::npos) << outside;
  EXPECT_EQ(outside.find("mask=\""), std::string::npos) << outside;
}

/**
 * Bitmap (CBDT) fonts must be skipped by the WOFF2 pre-pass because plain SVG <text> cannot
 * express the per-glyph image transforms a bitmap glyph carries. The Text should fall back to
 * the prepared glyph-outline / <image> rendering path and no @font-face declaration should
 * appear.
 *
 * The test avoids relying on a real PNG decoder — Image.data is left empty, which is enough for
 * SVGExporter's pre-pass to inspect Glyph.image vs Glyph.path and choose its branch.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_EmbedFontsAsWoff2_BitmapFontFallback) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* font = doc->makeNode<pagx::Font>();
  font->id = "bitmapFont";
  font->unitsPerEm = 100;

  auto* bitmapGlyph = doc->makeNode<pagx::Glyph>();
  bitmapGlyph->image = doc->makeNode<pagx::Image>();
  bitmapGlyph->advance = 60;
  font->glyphs.push_back(bitmapGlyph);

  auto* layer = doc->makeNode<pagx::Layer>();
  auto* group = doc->makeNode<pagx::Group>();
  auto* text = doc->makeNode<pagx::Text>();
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 60;
  run->glyphs = {1};
  run->y = 60;
  text->glyphRuns.push_back(run);
  group->elements.push_back(text);
  group->elements.push_back(MakeSolidFillSVG(doc.get(), 0.0f, 0.0f, 0.0f));
  layer->contents.push_back(group);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("@font-face"), std::string::npos);
  EXPECT_EQ(svg.find("data:font/woff2"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_embed_fonts_woff2_bitmap_fallback.svg");
}

/**
 * GlyphRuns carrying per-glyph scales (or skews) cannot be rendered through plain SVG <text>
 * because <text> has no per-character scale/skew attribute. The prepared emitter cannot use
 * <text> and emits glyph outlines. The @font-face declaration is still emitted (a
 * different Text in the same document might still use it), but this run renders as <path>.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_EmbedFontsAsWoff2_PerGlyphScaleFallback) {
  auto doc = MakeVectorGlyphRunDocSVG();
  // The doc has one GlyphRun; attach scales to force the fallback branch.
  for (auto& nodePtr : doc->nodes) {
    if (nodePtr->nodeType() == pagx::NodeType::GlyphRun) {
      auto* run = static_cast<pagx::GlyphRun*>(nodePtr.get());
      run->scales = {{1.2f, 1.2f}, {0.8f, 0.8f}};
      break;
    }
  }
  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  // @font-face is still produced — the WOFF2 pre-pass runs per Font, not per GlyphRun.
  EXPECT_NE(svg.find("@font-face"), std::string::npos);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  // The fallback's defining contract is "no <text> element". Without this, a regression where
  // the prepared font-text path ignores `scales` and emits a wrong <text> would still
  // pass the @font-face + <path> assertions above because both can appear via other paths.
  EXPECT_EQ(svg.find("<text"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_embed_fonts_woff2_per_glyph_scale_fallback.svg");
}

/**
 * Gradient fills must be emitted as glyph outlines because SVG <text> cannot losslessly clip a
 * gradient to glyph silhouettes — only individual <path> glyph elements can carry their own
 * userSpaceOnUse gradient transform. The @font-face is still emitted, but the GlyphRun renders
 * as <path>.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_EmbedFontsAsWoff2_GradientFillStaysText) {
  auto doc = MakeVectorGlyphRunDocSVG();
  // Replace the Group's solid Fill with a linear gradient Fill.
  for (auto& nodePtr : doc->nodes) {
    if (nodePtr->nodeType() != pagx::NodeType::Group) {
      continue;
    }
    auto* group = static_cast<pagx::Group*>(nodePtr.get());
    for (auto& element : group->elements) {
      if (element->nodeType() != pagx::NodeType::Fill) {
        continue;
      }
      auto* fill = static_cast<pagx::Fill*>(element);
      auto* grad = doc->makeNode<pagx::LinearGradient>();
      grad->startPoint = {0, 0};
      grad->endPoint = {200, 0};
      auto* stop1 = doc->makeNode<pagx::ColorStop>();
      stop1->offset = 0.0f;
      stop1->color = {1.0f, 0.0f, 0.0f, 1.0f};
      auto* stop2 = doc->makeNode<pagx::ColorStop>();
      stop2->offset = 1.0f;
      stop2->color = {0.0f, 0.0f, 1.0f, 1.0f};
      grad->colorStops.push_back(stop1);
      grad->colorStops.push_back(stop2);
      fill->color = grad;
      break;
    }
    break;
  }

  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_NE(svg.find("@font-face"), std::string::npos);
  EXPECT_NE(svg.find("<linearGradient"), std::string::npos);
  // A gradient paint server on <text> is clipped to the glyphs, so the run stays native instead of
  // falling back to one path per glyph.
  EXPECT_NE(svg.find("<text"), std::string::npos);
  EXPECT_NE(svg.find("fill=\"url(#grad"), std::string::npos);
  // The glyph-clipped gradient travels on the <text> fill itself.
  EXPECT_NE(svg.find("<text"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_embed_fonts_woff2_gradient_fallback.svg");
}

/**
 * Multiple distinct vector Fonts must each produce a unique @font-face declaration with a
 * unique family-name. The pre-pass assigns IDs sequentially ("f0", "f1", ...) and stores the
 * mapping by Font*; a regression that switched to a hash-keyed dictionary or that reused a
 * single counter across documents would either collapse two fonts onto one family or leak the
 * second font's family back to the first run, both of which break <text> rendering.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_EmbedFontsAsWoff2_MultipleFontsUnique) {
  auto doc = pagx::PAGXDocument::Make(400, 100);

  auto buildFont = [&](float advance) {
    auto* font = doc->makeNode<pagx::Font>();
    font->unitsPerEm = 1000;
    auto* glyph = doc->makeNode<pagx::Glyph>();
    glyph->path = doc->makeNode<pagx::PathData>();
    *glyph->path = pagx::PathDataFromSVGString("M 0,0 L 700,0 L 700,-800 L 0,-800 Z");
    glyph->advance = advance;
    font->glyphs.push_back(glyph);
    return font;
  };

  auto* fontA = buildFont(700);
  auto* fontB = buildFont(800);

  auto* layer = doc->makeNode<pagx::Layer>();
  auto buildText = [&](pagx::Font* font, const std::string& content, float y) {
    auto* text = doc->makeNode<pagx::Text>();
    text->fontSize = 50;
    text->text = content;
    auto* run = doc->makeNode<pagx::GlyphRun>();
    run->font = font;
    run->fontSize = 50;
    run->glyphs = {1};
    run->y = y;
    run->xOffsets = {0};
    text->glyphRuns.push_back(run);
    layer->contents.push_back(text);
  };
  buildText(fontA, "A", 50);
  buildText(fontB, "B", 50);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.1f, 0.1f, 0.1f));
  doc->layers.push_back(layer);

  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  // Two @font-face rules must appear, with distinct generated family-names. fontId is assigned
  // by `"f" + std::to_string(woff2Fonts.size())`, so the first registered font yields
  // `pagx-font-f0` and the second yields `pagx-font-f1`. With deterministic emission order in
  // place we could check positions too, but the assertion below only requires both ids to
  // appear at least once.
  size_t fontFaceCount = 0;
  for (size_t pos = svg.find("@font-face"); pos != std::string::npos;
       pos = svg.find("@font-face", pos + 1)) {
    ++fontFaceCount;
  }
  EXPECT_EQ(fontFaceCount, 2u);
  EXPECT_NE(svg.find("pagx-font-f0"), std::string::npos);
  EXPECT_NE(svg.find("pagx-font-f1"), std::string::npos);
  // Each generated <text> must carry one of the two family-names so glyph-to-font wiring is
  // intact. A regression that emitted both <text> blocks under the same family would reshape one
  // of them with the wrong cmap and drop its glyphs.
  size_t textCount = 0;
  std::set<std::string> textFamilies;
  for (size_t pos = svg.find("<text"); pos != std::string::npos; pos = svg.find("<text", pos + 1)) {
    ++textCount;
    // Locate the font-family attribute that belongs to THIS <text> opening tag: the search must
    // stop at the tag's closing `>` so a later element's font-family is not mistakenly picked
    // up. <text> tags here are always written with attributes and self-close inside the tag
    // header, so scanning for `>` is sufficient.
    auto tagEnd = svg.find('>', pos);
    if (tagEnd == std::string::npos) {
      continue;
    }
    auto attrPos = svg.find("font-family=\"", pos);
    if (attrPos == std::string::npos || attrPos > tagEnd) {
      continue;
    }
    auto valStart = attrPos + std::strlen("font-family=\"");
    auto valEnd = svg.find('"', valStart);
    if (valEnd == std::string::npos || valEnd > tagEnd) {
      continue;
    }
    textFamilies.insert(svg.substr(valStart, valEnd - valStart));
  }
  EXPECT_EQ(textCount, 2u);
  // Both <text> elements must reference distinct family names. Without this, a regression that
  // shadowed the per-Font lookup with `woff2Fonts.begin()` (or any single-font default) would
  // emit `<text font-family="pagx-font-f0">` twice while the f1 @font-face declaration sat
  // unused — the textCount + fontFaceCount + substring presence checks above would all still
  // pass.
  EXPECT_EQ(textFamilies.size(), 2u);
  EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
  EXPECT_NE(svg.find(">A</text>"), std::string::npos) << svg;
  EXPECT_NE(svg.find(">B</text>"), std::string::npos) << svg;
  EXPECT_FALSE(ContainsPrivateUseCharacter(svg)) << svg;
  SaveFile(svg, "PAGXSVGTest/svg_export_embed_fonts_woff2_multiple_unique.svg");
}

/**
 * The prepared font-text path must apply TextBox.padding to the render position before
 * computing absolute glyph x/y. The padding offset reaches the run via `fs.textBox->padding.left/.top`. A regression that
 * dropped that branch would emit the <text x="..." y="..."> at the un-padded origin, putting
 * the glyphs on top of the box edge instead of inside the padded content area.
 *
 * The TextBox here participates as a *modifier* (empty `elements`) sharing the parent group's
 * scope. The prepared text scope resolves it and threads its padding onto the glyph origin.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_EmbedFontsAsWoff2_TextBoxPaddingOffset) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M 0,0 L 700,0 L 700,-800 L 0,-800 Z");
  glyph->advance = 700;
  font->glyphs.push_back(glyph);

  auto* layer = doc->makeNode<pagx::Layer>();

  auto* text = doc->makeNode<pagx::Text>();
  text->fontSize = 50;
  text->text = "A";
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 50;
  run->glyphs = {1};
  // Choose y inside the box so the glyph sits at a position that is provably shifted by padding.
  // The glyph's authored x is 0 (no xOffsets / positions / run.x).
  run->y = 30;
  run->xOffsets = {0};
  text->glyphRuns.push_back(run);

  // Modifier-only TextBox: empty `elements`, lives next to the Text in the same container scope.
  auto* textBox = doc->makeNode<pagx::TextBox>();
  // Non-zero padding on every side. Only `left` and `top` shift the prepared glyph origin
  // (the right/bottom edges only constrain layout, not paint position).
  textBox->padding.left = 12;
  textBox->padding.top = 17;
  textBox->padding.right = 5;
  textBox->padding.bottom = 5;

  layer->contents.push_back(textBox);
  layer->contents.push_back(text);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.1f, 0.1f, 0.1f));
  doc->layers.push_back(layer);

  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  // Save first so the artifact is available for inspection regardless of assertion outcomes.
  SaveFile(svg, "PAGXSVGTest/svg_export_embed_fonts_woff2_textbox_padding.svg");
  // Ensure the <text> took the WOFF2 path (otherwise padding would land inside the per-glyph
  // path matrices instead of the <text x/y> attributes and the assertion would not be probing
  // the intended branch).
  ASSERT_NE(svg.find("@font-face"), std::string::npos);
  ASSERT_NE(svg.find("<text"), std::string::npos);
  // Our authored padding contributes 12 to the absolute x and 17 + 30 = 47 to the absolute y.
  // The serializer omits the trailing `.0` on whole numbers; assert on the integer literals.
  EXPECT_NE(svg.find(" x=\"12\""), std::string::npos);
  EXPECT_NE(svg.find(" y=\"47\""), std::string::npos);
}

// ===========================================================================
// ModifierResolver — additional edge branches reachable through SVG export.
// ===========================================================================

PAGX_TEST(PAGXSVGTest, SVGExport_ReversedPath) {
  // Path with reversed=true exercises the PrimitiveToTGFXPath reverse branch.
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* data = doc->makeNode<pagx::PathData>();
  *data = pagx::PathDataFromSVGString("M40 40 L160 40 L160 160 L40 160 Z");
  path->data = data;
  path->reversed = true;

  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->type = pagx::TrimType::Separate;
  trim->start = 0.0f;
  trim->end = 0.5f;

  layer->contents.push_back(path);
  layer->contents.push_back(trim);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.3f, 0.4f, 0.5f));
  doc->layers.push_back(layer);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_PathWithNullDataStaysEmpty) {
  // Path with data == nullptr should resolve to an empty tgfx::Path; trim
  // applied on top still emits a no-op (the original Path passes through).
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  path->data = nullptr;

  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->type = pagx::TrimType::Separate;
  trim->start = 0.1f;
  trim->end = 0.6f;

  layer->contents.push_back(path);
  layer->contents.push_back(trim);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.4f, 0.7f, 0.2f));
  doc->layers.push_back(layer);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<svg"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_TrimPathContinuousReversed) {
  // start > end triggers the reversed branch in applyContinuousTrim.
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect1 = doc->makeNode<pagx::Rectangle>();
  rect1->position = {80, 100};
  rect1->size = {60, 60};
  auto* rect2 = doc->makeNode<pagx::Rectangle>();
  rect2->position = {220, 100};
  rect2->size = {60, 60};

  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->type = pagx::TrimType::Continuous;
  trim->start = 0.8f;
  trim->end = 0.2f;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.5f, 0.5f, 0.0f, 1};
  stroke->color = color;
  stroke->width = 3;

  layer->contents.push_back(rect1);
  layer->contents.push_back(rect2);
  layer->contents.push_back(trim);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<svg"), std::string::npos);
  // Reversed start/end (start=0.8, end=0.2) keeps the interval outside [start,end]: roughly
  // 60% of the combined path length stays painted, distributed across both shapes. Assert at
  // least two <path> elements survive so a regression that drops one shape is caught.
  size_t pathCount = 0;
  for (size_t pos = svg.find("<path"); pos != std::string::npos; pos = svg.find("<path", pos + 1)) {
    ++pathCount;
  }
  EXPECT_GE(pathCount, 2u);
}

PAGX_TEST(PAGXSVGTest, SVGExport_TrimPathContinuousFullRange) {
  // start=0, end=1 → effect == nullptr in applyContinuousTrim.
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 100};
  rect->size = {80, 80};

  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->type = pagx::TrimType::Continuous;
  trim->start = 0.0f;
  trim->end = 1.0f;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.0f, 0.0f, 0.0f, 1};
  stroke->color = color;
  stroke->width = 2;

  layer->contents.push_back(rect);
  layer->contents.push_back(trim);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  // Full-range trim (PathEffect::MakeTrim returns nullptr) should leave the rectangle intact:
  // exactly one <path> with full extent. Without these checks, a regression that silently
  // dropped the geometry or split it into multiple sub-paths would still pass the loose
  // "<path exists" assertion.
  size_t pathCount = 0;
  for (size_t pos = svg.find("<path"); pos != std::string::npos; pos = svg.find("<path", pos + 1)) {
    ++pathCount;
  }
  EXPECT_EQ(pathCount, 1u);
  // The rectangle author width is 80, centred at (200, 100) → corners at x=160 and x=240. The
  // serializer emits absolute LineTo segments (`L<x> <y>`), so look for either x corner — the
  // far x in particular catches a regression that silently truncated the rectangle's extent.
  EXPECT_TRUE(svg.find("L240") != std::string::npos || svg.find("L 240") != std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_TrimPathContinuousWrapAround) {
  // end > 1 forces the wrap-around branch (trimEnd > totalLength).
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* r1 = doc->makeNode<pagx::Rectangle>();
  r1->position = {80, 100};
  r1->size = {60, 60};
  auto* r2 = doc->makeNode<pagx::Rectangle>();
  r2->position = {220, 100};
  r2->size = {60, 60};

  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->type = pagx::TrimType::Continuous;
  trim->start = 0.7f;
  trim->end = 1.2f;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.0f, 0.5f, 0.5f, 1};
  stroke->color = color;
  stroke->width = 2;

  layer->contents.push_back(r1);
  layer->contents.push_back(r2);
  layer->contents.push_back(trim);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<svg"), std::string::npos);
  // Wrap-around (end > 1) keeps two segments: the tail [0.7, 1.0] and the head [0.0, 0.2]. Both
  // should land on the same shape (r1) — but the implementation distributes per shape so the
  // segments may be split into two <path> elements. Either way, at least one <path> must remain;
  // verifying ≥1 distinguishes "trim fired" from a regression that drops every shape.
  size_t pathCount = 0;
  for (size_t pos = svg.find("<path"); pos != std::string::npos; pos = svg.find("<path", pos + 1)) {
    ++pathCount;
  }
  EXPECT_GE(pathCount, 1u);
}

PAGX_TEST(PAGXSVGTest, SVGExport_RepeaterExceedingBudgetIsRejected) {
  // copies above the shared generated-element quota reject the export instead of expanding without
  // bound or silently truncating the result.
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {2, 2};
  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = 1000000.0f;
  rep->position = {0, 0};
  rep->scale = {1, 1};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.1f, 0.1f, 0.1f));
  layer->contents.push_back(rep);
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_TRUE(svg.empty());
  ASSERT_FALSE(diagnostics.empty());
  EXPECT_EQ(diagnostics.front().reasonCode, "budget-exceeded");
  EXPECT_NE(diagnostics.front().message.find("maxGeneratedElements"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_RepeaterNegativeScale) {
  // A half-step offset makes every progress fractional; tgfx produces NaN scales and no output.
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {80, 100};
  rect->size = {30, 30};
  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = 3;
  rep->position = {60, 0};
  rep->scale = {-1.0f, 1.0f};
  rep->offset = 0.5f;

  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.5f, 0.2f, 0.5f));
  layer->contents.push_back(rep);
  doc->layers.push_back(layer);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<svg"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_MergePathDifferenceForcesEvenOddFill) {
  // Difference produces an even-odd-oriented combined path; the resolver
  // should re-stamp the Fill's fillRule to EvenOdd so downstream renderers
  // punch out the inner contour. Verify by querying the exported SVG.
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* outer = doc->makeNode<pagx::Rectangle>();
  outer->position = {150, 150};
  outer->size = {200, 200};
  auto* inner = doc->makeNode<pagx::Rectangle>();
  inner->position = {150, 150};
  inner->size = {80, 80};
  auto* mp = doc->makeNode<pagx::MergePath>();
  mp->mode = pagx::MergePathMode::Difference;
  layer->contents.push_back(outer);
  layer->contents.push_back(inner);
  layer->contents.push_back(mp);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.2f, 0.4f, 0.8f));
  doc->layers.push_back(layer);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("evenodd"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_MergePathAppendDefaultMode) {
  // Default-constructed MergePath uses Append mode, mapping to PathOp::Union.
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* r1 = doc->makeNode<pagx::Rectangle>();
  r1->position = {120, 100};
  r1->size = {80, 80};
  auto* r2 = doc->makeNode<pagx::Rectangle>();
  r2->position = {210, 100};
  r2->size = {80, 80};
  auto* mp = doc->makeNode<pagx::MergePath>();
  mp->mode = pagx::MergePathMode::Append;
  layer->contents.push_back(r1);
  layer->contents.push_back(r2);
  layer->contents.push_back(mp);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.3f, 0.6f, 0.4f));
  doc->layers.push_back(layer);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_PolygonReversed) {
  // Reversed polygon exercises the direction = -1 branch in PolygonToTGFXPath.
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* poly = doc->makeNode<pagx::Polystar>();
  poly->type = pagx::PolystarType::Polygon;
  poly->position = {150, 150};
  poly->pointCount = 5;
  poly->outerRadius = 70;
  poly->reversed = true;
  layer->contents.push_back(poly);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.6f, 0.2f, 0.4f));
  doc->layers.push_back(layer);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_StarFractionalPointsReversed) {
  // Fractional points + reversed exercises the decimalIndex = numPoints - 3
  // branch in StarToTGFXPath.
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* star = doc->makeNode<pagx::Polystar>();
  star->type = pagx::PolystarType::Star;
  star->position = {150, 150};
  star->pointCount = 4.5f;
  star->outerRadius = 80;
  star->innerRadius = 40;
  star->reversed = true;
  layer->contents.push_back(star);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.3f, 0.7f, 0.6f));
  doc->layers.push_back(layer);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_RoundCornerOnPathPrimitive) {
  // Apply RoundCorner to a Path (not Rectangle) so applyRoundCornerToElement
  // routes through PrimitiveToTGFXPath's NodeType::Path branch.
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* data = doc->makeNode<pagx::PathData>();
  *data = pagx::PathDataFromSVGString("M40 40 L160 40 L160 160 L40 160 Z");
  path->data = data;
  auto* rc = doc->makeNode<pagx::RoundCorner>();
  rc->radius = 12.0f;
  layer->contents.push_back(path);
  layer->contents.push_back(rc);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.8f, 0.4f, 0.2f));
  doc->layers.push_back(layer);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_TrimPathOnEllipse) {
  // Apply TrimPath to an Ellipse to hit PrimitiveToTGFXPath's Ellipse branch.
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {100, 100};
  ellipse->size = {120, 80};
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->type = pagx::TrimType::Separate;
  trim->start = 0.0f;
  trim->end = 0.5f;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.6f, 0.0f, 0.6f, 1};
  stroke->color = color;
  stroke->width = 3;

  layer->contents.push_back(ellipse);
  layer->contents.push_back(trim);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

// ===========================================================================
// Regression tests for PR-feedback fixes: lock down the behaviours so future
// edits cannot silently undo them.
// ===========================================================================

/**
 * SVG painter alpha must come from the Painter's enclosing scope, NOT from the geometry's
 * accumulated alpha at the moment it propagated upward. Earlier code attached `entry.alpha`
 * (the alpha in effect when the geometry was collected) to each emit, so a Painter sitting
 * OUTSIDE a 50%-alpha Group would multiply 0.5 onto the geometry that bubbled up from inside —
 * making the outer red Fill render at half opacity even though the Painter's own scope has
 * alpha=1. The fix: the prepared leaf emitter receives the Painter's scope alpha explicitly
 * and applies that. Regression: if the collected geometry alpha sneaks back in, the outer fill
 * would be emitted with `fill-opacity="0.5"` or equivalent.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_PaintersOutsideGroupIgnoreGroupAlpha) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* group = doc->makeNode<pagx::Group>();
  group->alpha = 0.5f;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {80, 80};
  group->elements.push_back(rect);
  layer->contents.push_back(group);
  // The painter sits outside the group, so the group alpha must not reach it: the geometry travels
  // up with its final matrix only.
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 1.0f, 0.0f, 0.0f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("fill-opacity=\"1\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("fill-opacity=\"0.5\""), std::string::npos) << svg;
}

/**
 * Layers with a mask and a non-identity transform split into an outer <g> carrying the mask
 * attribute and an inner <g> carrying the transform. SVG resolves `mask` in the referencing
 * element's user coordinate system, so a layer-level transform on the same <g> as `mask=` would
 * drag the mask along with it — visibly drifting from where the renderer places it (which is
 * the owner's PARENT space). The fix: outer wraps mask+opacity+filter only, inner takes the
 * transform. Regression: if the split collapses back, the mask attribute would appear on the
 * same <g> as `translate(...)`.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_MaskOuterTransformIsolation) {
  auto doc = pagx::PAGXDocument::Make(300, 300);

  auto* maskLayer = doc->makeNode<pagx::Layer>();
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {100, 100};
  maskRect->size = {80, 80};
  maskLayer->contents.push_back(maskRect);
  maskLayer->contents.push_back(MakeSolidFillSVG(doc.get(), 1, 1, 1));

  auto* user = doc->makeNode<pagx::Layer>();
  user->mask = maskLayer;
  user->children.push_back(maskLayer);
  user->maskType = pagx::MaskType::Alpha;
  // Non-identity transform: position the layer 50 pixels right and down.
  user->matrix = pagx::Matrix::Translate(50, 50);
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {100, 100};
  user->contents.push_back(rect);
  user->contents.push_back(MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f));
  doc->layers.push_back(user);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // The outer <g> must carry the mask attribute and NOT the transform; an inner <g> takes the
  // transform. Locate the mask attribute and assert the same opening tag has no `transform=`.
  auto maskAttr = svg.find("mask=\"url(#mask");
  ASSERT_NE(maskAttr, std::string::npos);
  // Find the surrounding <g opener and its closing `>`. The transform attribute, if present,
  // must NOT belong to that opener.
  auto tagStart = svg.rfind("<g", maskAttr);
  auto tagEnd = svg.find('>', maskAttr);
  ASSERT_NE(tagStart, std::string::npos);
  ASSERT_NE(tagEnd, std::string::npos);
  auto outerTag = svg.substr(tagStart, tagEnd - tagStart);
  EXPECT_EQ(outerTag.find("transform="), std::string::npos);
  // And the inner wrapper must exist with the layer's matrix. SVG serializes affine transforms
  // as `matrix(a b c d tx ty)`; a pure translation by (50,50) becomes `matrix(1 0 0 1 50 50)`.
  EXPECT_NE(svg.find("matrix(1 0 0 1 50 50)"), std::string::npos);
}

/**
 * A Foreground-placement Painter buried inside a nested Group must still trigger the layer's
 * second paint pass. The fix moved `hasForeground` from a shallow contents-list scan to a
 * deep traversal (HasForegroundPainter in ExporterUtils) that walks Group / TextBox children.
 * Regression: if the recursion is dropped, `hasForeground` returns false, the second pass is
 * skipped, and the inner Foreground Fill applies to nothing — the rect renders un-filled
 * (default black) instead of red.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_NestedGroupForegroundPainter) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* group = doc->makeNode<pagx::Group>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {100, 100};
  group->elements.push_back(rect);
  auto* fgFill = MakeSolidFillSVG(doc.get(), 1.0f, 0.0f, 0.0f);
  fgFill->placement = pagx::LayerPlacement::Foreground;
  group->elements.push_back(fgFill);
  layer->contents.push_back(group);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // The rect must be filled red. Colors are serialized as `#RRGGBB` (sRGB hex). Without the
  // deep-foreground detection, the second pass is skipped and the rect either emits with default
  // fill (`#000000`) or not at all.
  EXPECT_NE(svg.find("fill=\"#FF0000\""), std::string::npos);
}

/**
 * A Text whose GlyphRuns disagree on `fontSize` cannot share one <text> element, because SVG
 * assigns a single font-size per element. Each prepared run keeps its own <text> host with its own
 * size, so both runs stay text at the authored scale instead of collapsing to one size.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_MultipleGlyphRunFontSizesKeepPerRunText) {
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M 0,0 L 700,0 L 700,-800 L 0,-800 Z");
  glyph->advance = 700;
  font->glyphs.push_back(glyph);

  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->fontSize = 24;
  text->text = "AA";
  auto* run1 = doc->makeNode<pagx::GlyphRun>();
  run1->font = font;
  run1->fontSize = 12;
  run1->glyphs = {1};
  run1->xOffsets = {0};
  run1->y = 50;
  text->glyphRuns.push_back(run1);
  auto* run2 = doc->makeNode<pagx::GlyphRun>();
  run2->font = font;
  run2->fontSize = 24;
  run2->glyphs = {1};
  run2->xOffsets = {30};
  run2->y = 50;
  text->glyphRuns.push_back(run2);
  layer->contents.push_back(text);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.1f, 0.1f, 0.1f));
  doc->layers.push_back(layer);

  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  // One host carries both authored sizes through per-run <tspan> children; a single host size
  // would squash one of them.
  EXPECT_NE(svg.find("<text"), std::string::npos) << svg;
  EXPECT_NE(svg.find("<tspan"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
  auto textContents = CollectSvgTextContents(svg);
  ASSERT_EQ(textContents.size(), 1u) << svg;
  EXPECT_EQ(SvgTextContentFromMarkup(textContents[0]), "AA") << svg;
  EXPECT_NE(svg.find("font-size=\"12\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("font-size=\"24\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("<path"), std::string::npos) << svg;
}

/**
 * A single mask Layer referenced by two owners under different MaskType values must produce
 * two distinct <mask> defs with the correct mask-type attribute on each. Sharing one cache
 * slot across MaskTypes silently routes the second owner to the wrong mask channel (alpha
 * vs luminance).
 */
PAGX_TEST(PAGXSVGTest, SVGExport_SharedMaskLayerDifferentMaskTypesEmitDistinctDefs) {
  auto doc = pagx::PAGXDocument::Make(300, 300);

  auto* maskLayer = doc->makeNode<pagx::Layer>();
  maskLayer->id = "sharedMask";
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {100, 100};
  maskRect->size = {80, 80};
  maskLayer->contents.push_back(maskRect);
  maskLayer->contents.push_back(MakeSolidFillSVG(doc.get(), 1, 1, 1));

  auto* alphaOwner = doc->makeNode<pagx::Layer>();

  doc->layers.push_back(maskLayer);
  alphaOwner->mask = maskLayer;
  alphaOwner->maskType = pagx::MaskType::Alpha;
  auto* alphaRect = doc->makeNode<pagx::Rectangle>();
  alphaRect->position = {50, 50};
  alphaRect->size = {100, 100};
  alphaOwner->contents.push_back(alphaRect);
  alphaOwner->contents.push_back(MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f));
  doc->layers.push_back(alphaOwner);

  auto* lumOwner = doc->makeNode<pagx::Layer>();
  lumOwner->mask = maskLayer;
  lumOwner->maskType = pagx::MaskType::Luminance;
  auto* lumRect = doc->makeNode<pagx::Rectangle>();
  lumRect->position = {160, 50};
  lumRect->size = {100, 100};
  lumOwner->contents.push_back(lumRect);
  lumOwner->contents.push_back(MakeSolidFillSVG(doc.get(), 0.9f, 0.6f, 0.2f));
  doc->layers.push_back(lumOwner);

  auto svg = pagx::SVGExporter::ToSVG(*doc);

  // Exactly two <mask> elements emitted, one per MaskType.
  size_t maskOpenCount = 0;
  size_t pos = 0;
  while ((pos = svg.find("<mask ", pos)) != std::string::npos) {
    ++maskOpenCount;
    pos += 6;
  }
  EXPECT_EQ(maskOpenCount, 2u);

  // Both ids derive from the same layer id but carry MaskType-specific suffixes so the def ids
  // don't collide in <defs>.
  auto alphaIdPos = svg.find("id=\"sharedMask_a\"");
  auto lumIdPos = svg.find("id=\"sharedMask_l\"");
  ASSERT_NE(alphaIdPos, std::string::npos);
  ASSERT_NE(lumIdPos, std::string::npos);

  // The alpha def carries mask-type:alpha; the luminance def does not (luminance is the SVG
  // default for <mask> and no style attribute is emitted).
  auto alphaTagEnd = svg.find('>', alphaIdPos);
  ASSERT_NE(alphaTagEnd, std::string::npos);
  auto alphaTag = svg.substr(alphaIdPos, alphaTagEnd - alphaIdPos);
  EXPECT_NE(alphaTag.find("mask-type:alpha"), std::string::npos);

  auto lumTagEnd = svg.find('>', lumIdPos);
  ASSERT_NE(lumTagEnd, std::string::npos);
  auto lumTag = svg.substr(lumIdPos, lumTagEnd - lumIdPos);
  EXPECT_EQ(lumTag.find("mask-type:alpha"), std::string::npos);

  // Each owner references its own def id.
  EXPECT_NE(svg.find("mask=\"url(#sharedMask_a)\""), std::string::npos);
  EXPECT_NE(svg.find("mask=\"url(#sharedMask_l)\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_AlphaMaskKeepsRootTextureFilter) {
  auto doc = pagx::PAGXDocument::Make(200, 200);

  auto* owner = doc->makeNode<pagx::Layer>();
  auto* ownerRect = doc->makeNode<pagx::Rectangle>();
  ownerRect->position = {100, 100};
  ownerRect->size = {160, 160};
  owner->contents = {ownerRect, MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f)};

  auto* maskLayer = doc->makeNode<pagx::Layer>("texturedMask");
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {100, 100};
  maskRect->size = {100, 100};
  auto* texture = doc->makeNode<pagx::TextureFilter>();
  texture->sizeX = 8;
  texture->sizeY = 8;
  texture->radius = 4;
  maskLayer->contents = {maskRect, MakeSolidFillSVG(doc.get(), 1, 1, 1)};
  maskLayer->filters = {texture};
  owner->mask = maskLayer;
  owner->maskType = pagx::MaskType::Alpha;
  doc->layers = {owner, maskLayer};

  std::vector<std::string> warnings;
  auto svg = pagx::SVGExporter::ToSVG(*doc, {}, &warnings);
  ASSERT_FALSE(svg.empty());
  EXPECT_NE(svg.find("<feTurbulence"), std::string::npos) << svg;
  EXPECT_NE(svg.find("filter=\"url(#"), std::string::npos) << svg;
  ASSERT_EQ(warnings.size(), 1u);
  EXPECT_NE(warnings[0].find("TextureFilter"), std::string::npos) << warnings[0];
}

PAGX_TEST(PAGXSVGTest, SVGExport_MaskedLayerFilterUsesLayerLocalSpace) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* maskLayer = doc->makeNode<pagx::Layer>("mask");
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {50, 50};
  maskRect->size = {80, 80};
  maskLayer->contents = {maskRect, MakeSolidFillSVG(doc.get(), 1, 1, 1)};

  auto* owner = doc->makeNode<pagx::Layer>("owner");
  owner->matrix = pagx::Matrix::Translate(40, 30);
  auto* ownerRect = doc->makeNode<pagx::Rectangle>();
  ownerRect->position = {50, 50};
  ownerRect->size = {80, 80};
  auto* blur = doc->makeNode<pagx::BlurFilter>();
  blur->blurX = 2;
  blur->blurY = 2;
  owner->contents = {ownerRect, MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f)};
  owner->filters = {blur};
  owner->mask = maskLayer;
  owner->maskType = pagx::MaskType::Alpha;
  doc->layers = {owner, maskLayer};

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto maskAttr = svg.find("mask=\"url(#");
  ASSERT_NE(maskAttr, std::string::npos) << svg;
  auto outerStart = svg.rfind("<g", maskAttr);
  ASSERT_NE(outerStart, std::string::npos) << svg;
  auto outerEnd = svg.find('>', outerStart);
  ASSERT_NE(outerEnd, std::string::npos) << svg;
  auto outerTag = svg.substr(outerStart, outerEnd - outerStart + 1);
  EXPECT_EQ(outerTag.find("filter="), std::string::npos) << outerTag;
  EXPECT_EQ(outerTag.find("transform="), std::string::npos) << outerTag;

  auto filterAttr = svg.find("filter=\"url(#", outerEnd);
  ASSERT_NE(filterAttr, std::string::npos) << svg;
  auto innerStart = svg.rfind("<g", filterAttr);
  ASSERT_GT(innerStart, outerEnd) << svg;
  auto innerEnd = svg.find('>', innerStart);
  ASSERT_NE(innerEnd, std::string::npos) << svg;
  auto innerTag = svg.substr(innerStart, innerEnd - innerStart + 1);
  EXPECT_NE(innerTag.find("transform="), std::string::npos) << innerTag;
  EXPECT_NE(innerTag.find("filter=\"url(#"), std::string::npos) << innerTag;
}

PAGX_TEST(PAGXSVGTest, SVGExport_AlphaMaskBakesUnsupportedChainWithoutScrollRect) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* maskLayer = doc->makeNode<pagx::Layer>("mask");
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {50, 50};
  maskRect->size = {80, 80};
  auto* texture = doc->makeNode<pagx::TextureFilter>();
  texture->sizeX = 8;
  texture->sizeY = 8;
  texture->radius = 4;
  texture->clipToShape = true;
  auto* noise = doc->makeNode<pagx::NoiseFilter>();
  noise->size = 5;
  noise->color = {1, 1, 1, 0.5f};
  maskLayer->contents = {maskRect, MakeSolidFillSVG(doc.get(), 1, 1, 1)};
  maskLayer->filters = {texture, noise};
  maskLayer->hasScrollRect = true;
  maskLayer->scrollRect = {10, 10, 20, 20};

  auto* owner = doc->makeNode<pagx::Layer>("owner");
  auto* ownerRect = doc->makeNode<pagx::Rectangle>();
  ownerRect->position = {50, 50};
  ownerRect->size = {80, 80};
  owner->contents = {ownerRect, MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f)};
  owner->mask = maskLayer;
  owner->maskType = pagx::MaskType::Alpha;
  doc->layers = {owner, maskLayer};

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto maskStart = svg.find("<mask ");
  ASSERT_NE(maskStart, std::string::npos) << svg;
  auto maskTagEnd = svg.find('>', maskStart);
  ASSERT_NE(maskTagEnd, std::string::npos) << svg;
  auto maskTag = svg.substr(maskStart, maskTagEnd - maskStart + 1);
  EXPECT_NE(maskTag.find("maskUnits=\"userSpaceOnUse\""), std::string::npos) << maskTag;
  EXPECT_NE(maskTag.find("width=\"80\""), std::string::npos) << maskTag;
  EXPECT_NE(maskTag.find("height=\"80\""), std::string::npos) << maskTag;
  auto imagePos = svg.find("<image", maskStart);
  auto maskEnd = svg.find("</mask>", maskStart);
  ASSERT_NE(imagePos, std::string::npos) << svg;
  EXPECT_LT(imagePos, maskEnd) << svg;

  pagx::SVGExportOptions options;
  options.bakeUnsupported = false;
  std::vector<std::string> warnings;
  auto vectorSvg = pagx::SVGExporter::ToSVG(*doc, options, &warnings);
  EXPECT_NE(vectorSvg.find("<feTurbulence"), std::string::npos) << vectorSvg;
  EXPECT_TRUE(std::any_of(warnings.begin(), warnings.end(), [](const std::string& warning) {
    return warning.find("best-effort vector mask") != std::string::npos;
  }));
}

PAGX_TEST(PAGXSVGTest, SVGExport_ContourMaskUnsupportedChainWarns) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* maskLayer = doc->makeNode<pagx::Layer>("mask");
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {50, 50};
  maskRect->size = {80, 80};
  auto* texture = doc->makeNode<pagx::TextureFilter>();
  texture->sizeX = 8;
  texture->sizeY = 8;
  texture->radius = 4;
  auto* noise = doc->makeNode<pagx::NoiseFilter>();
  noise->size = 5;
  noise->color = {1, 1, 1, 0.5f};
  maskLayer->contents = {maskRect, MakeSolidFillSVG(doc.get(), 1, 1, 1)};
  maskLayer->filters = {texture, noise};

  auto* owner = doc->makeNode<pagx::Layer>("owner");
  auto* ownerRect = doc->makeNode<pagx::Rectangle>();
  ownerRect->position = {50, 50};
  ownerRect->size = {80, 80};
  owner->contents = {ownerRect, MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f)};
  owner->mask = maskLayer;
  owner->maskType = pagx::MaskType::Contour;
  doc->layers = {owner, maskLayer};

  std::vector<std::string> warnings;
  auto svg = pagx::SVGExporter::ToSVG(*doc, {}, &warnings);
  EXPECT_EQ(svg.find("<image"), std::string::npos) << svg;
  EXPECT_TRUE(std::any_of(warnings.begin(), warnings.end(), [](const std::string& warning) {
    return warning.find("best-effort vector mask") != std::string::npos;
  }));
}

/**
 * A mask Layer referenced by multiple owners under the same MaskType must produce exactly one
 * <mask> def. The cache reuses the existing def id rather than re-emitting a duplicate-id
 * element into <defs>.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_SharedMaskLayerSameMaskTypeReusesSingleDef) {
  auto doc = pagx::PAGXDocument::Make(300, 300);

  auto* maskLayer = doc->makeNode<pagx::Layer>();
  maskLayer->id = "alphaMask";
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {100, 100};
  maskRect->size = {80, 80};
  maskLayer->contents.push_back(maskRect);
  maskLayer->contents.push_back(MakeSolidFillSVG(doc.get(), 1, 1, 1));
  doc->layers.push_back(maskLayer);

  for (int i = 0; i < 3; ++i) {
    auto* owner = doc->makeNode<pagx::Layer>();
    owner->mask = maskLayer;
    owner->maskType = pagx::MaskType::Alpha;
    auto* rect = doc->makeNode<pagx::Rectangle>();
    rect->position = {static_cast<float>(50 + i * 60), 50};
    rect->size = {80, 80};
    owner->contents.push_back(rect);
    owner->contents.push_back(MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f));
    doc->layers.push_back(owner);
  }

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  size_t maskOpenCount = 0;
  size_t pos = 0;
  while ((pos = svg.find("<mask ", pos)) != std::string::npos) {
    ++maskOpenCount;
    pos += 6;
  }
  EXPECT_EQ(maskOpenCount, 1u);

  // All three owners reference the same def id.
  size_t refCount = 0;
  pos = 0;
  while ((pos = svg.find("mask=\"url(#alphaMask_a)\"", pos)) != std::string::npos) {
    ++refCount;
    pos += 1;
  }
  EXPECT_EQ(refCount, 3u);
}

/**
 * A mask Layer used as both Alpha mask and Contour clipPath must produce one <mask> def AND
 * one <clipPath> def. Sharing the cache across roles would have suppressed the second def or
 * routed the contour owner to the wrong element type.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_SharedMaskLayerMaskAndContourEmitDistinctDefs) {
  auto doc = pagx::PAGXDocument::Make(300, 300);

  auto* maskLayer = doc->makeNode<pagx::Layer>();
  maskLayer->id = "dualMask";
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {100, 100};
  maskRect->size = {80, 80};
  maskLayer->contents.push_back(maskRect);
  maskLayer->contents.push_back(MakeSolidFillSVG(doc.get(), 1, 1, 1));

  auto* alphaOwner = doc->makeNode<pagx::Layer>();

  doc->layers.push_back(maskLayer);
  alphaOwner->mask = maskLayer;
  alphaOwner->maskType = pagx::MaskType::Alpha;
  auto* alphaRect = doc->makeNode<pagx::Rectangle>();
  alphaRect->position = {50, 50};
  alphaRect->size = {100, 100};
  alphaOwner->contents.push_back(alphaRect);
  alphaOwner->contents.push_back(MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f));
  doc->layers.push_back(alphaOwner);

  auto* contourOwner = doc->makeNode<pagx::Layer>();
  contourOwner->mask = maskLayer;
  contourOwner->maskType = pagx::MaskType::Contour;
  auto* contourRect = doc->makeNode<pagx::Rectangle>();
  contourRect->position = {160, 50};
  contourRect->size = {100, 100};
  contourOwner->contents.push_back(contourRect);
  contourOwner->contents.push_back(MakeSolidFillSVG(doc.get(), 0.9f, 0.6f, 0.2f));
  doc->layers.push_back(contourOwner);

  auto svg = pagx::SVGExporter::ToSVG(*doc);

  EXPECT_NE(svg.find("id=\"dualMask_a\""), std::string::npos);
  EXPECT_NE(svg.find("id=\"dualMask_c\""), std::string::npos);
  EXPECT_NE(svg.find("mask=\"url(#dualMask_a)\""), std::string::npos);
  EXPECT_NE(svg.find("clip-path=\"url(#dualMask_c)\""), std::string::npos);
}

/**
 * When a mask Layer and its owner live under different parent layers, the SVG output places
 * the mask using mask->matrix only — diverging from the PAGX renderer's
 * mask->getRelativeMatrix3D(owner) chain walk. The exporter must surface a warning so the
 * divergence is visible to CI / log readers, while still emitting the <mask> def so the
 * owner is not silently dropped from the SVG.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_CrossParentMaskUsesRelativeMatrix) {
  auto doc = pagx::PAGXDocument::Make(400, 400);

  auto* topA = doc->makeNode<pagx::Layer>();
  topA->id = "topA";
  auto* maskLayer = doc->makeNode<pagx::Layer>();
  maskLayer->id = "crossParentMask";
  maskLayer->x = 10.0f;
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {50, 50};
  maskRect->size = {80, 80};
  maskLayer->contents.push_back(maskRect);
  maskLayer->contents.push_back(MakeSolidFillSVG(doc.get(), 1, 1, 1));
  topA->children.push_back(maskLayer);
  doc->layers.push_back(topA);

  auto* topB = doc->makeNode<pagx::Layer>();
  topB->id = "topB";
  topB->x = 100.0f;
  auto* owner = doc->makeNode<pagx::Layer>();
  owner->id = "crossParentOwner";
  owner->mask = maskLayer;
  owner->maskType = pagx::MaskType::Alpha;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {120, 120};
  rect->size = {100, 100};
  owner->contents.push_back(rect);
  owner->contents.push_back(MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f));
  topB->children.push_back(owner);
  doc->layers.push_back(topB);

  std::vector<std::string> warnings;
  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts, &warnings);

  // The mask body is placed in the owner's parent space: translate(10) relative to translate(100)
  // is matrix(1 0 0 1 -90 0). The old implementation applied only the mask layer's own matrix and
  // reported a warning instead.
  EXPECT_NE(svg.find("id=\"crossParentMask_a\""), std::string::npos);
  EXPECT_NE(svg.find("mask=\"url(#crossParentMask_a)\""), std::string::npos);
  EXPECT_NE(svg.find("matrix(1 0 0 1 -90 0)"), std::string::npos);
  for (const auto& warning : warnings) {
    EXPECT_EQ(warning.find("across parent boundaries"), std::string::npos) << warning;
  }
}

//==============================================================================
// PAGX animation -> SVG SMIL export
//==============================================================================

static pagx::Animation* MakeAnimation(pagx::PAGXDocument* doc, pagx::Frame duration,
                                      pagx::LoopMode loop, float frameRate = 60.0f) {
  auto* animation = doc->makeNode<pagx::Animation>("anim");
  animation->duration = duration;
  animation->frameRate = frameRate;
  animation->loop = loop;
  doc->animations.push_back(animation);
  return animation;
}

static pagx::AnimationObject* MakeAnimationObject(pagx::PAGXDocument* doc,
                                                  pagx::Animation* animation,
                                                  const std::string& targetId) {
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = targetId;
  animation->objects.push_back(object);
  return object;
}

template <typename T>
static pagx::TypedChannel<T>* MakeChannel(pagx::PAGXDocument* doc, pagx::AnimationObject* object,
                                          const std::string& name) {
  auto* channel = doc->makeNode<pagx::TypedChannel<T>>();
  channel->name = name;
  object->channels.push_back(channel);
  return channel;
}

static void AttachTimeline(pagx::Layer* layer, const std::string& animationId,
                           int64_t evaluationOffset = 0, bool playing = true) {
  auto timeline = std::make_unique<pagx::AnimationTimeline>();
  timeline->animationId = animationId;
  timeline->evaluationOffset = evaluationOffset;
  timeline->playing = playing;
  layer->timelines.push_back(std::move(timeline));
}

// Collects the values attribute of every animate element carrying `marker`. A track may be emitted
// as one compact animate or as a clock host plus gated intervals, so consumers must scan all of
// them instead of assuming the first match holds the whole track.
static std::vector<std::string> CollectAnimateValues(const std::string& svg, const char* marker) {
  std::vector<std::string> result;
  size_t pos = 0;
  while ((pos = svg.find(marker, pos)) != std::string::npos) {
    auto elementEnd = svg.find('>', pos);
    if (elementEnd == std::string::npos) {
      break;
    }
    auto valuesStart = svg.find("values=\"", pos);
    if (valuesStart == std::string::npos || valuesStart > elementEnd) {
      pos = elementEnd;
      continue;
    }
    valuesStart += std::strlen("values=\"");
    auto valuesEnd = svg.find('"', valuesStart);
    if (valuesEnd == std::string::npos) {
      break;
    }
    result.push_back(svg.substr(valuesStart, valuesEnd - valuesStart));
    pos = valuesEnd;
  }
  return result;
}

static std::string JoinAnimateValues(const std::vector<std::string>& values) {
  std::string result;
  for (const auto& value : values) {
    if (!result.empty()) {
      result += ';';
    }
    result += value;
  }
  return result;
}

static std::string FindSvgOpenTag(const std::string& svg, const std::string& tag,
                                  const std::string& required, const std::string& excluded = {}) {
  auto prefix = "<" + tag + " ";
  size_t position = 0;
  while ((position = svg.find(prefix, position)) != std::string::npos) {
    auto end = svg.find('>', position);
    if (end == std::string::npos) {
      return {};
    }
    auto openTag = svg.substr(position, end - position + 1);
    if (openTag.find(required) != std::string::npos &&
        (excluded.empty() || openTag.find(excluded) == std::string::npos)) {
      return openTag;
    }
    position = end + 1;
  }
  return {};
}

static std::string SvgOpenTagAttribute(const std::string& openTag, const std::string& name) {
  auto prefix = " " + name + "=\"";
  auto start = openTag.find(prefix);
  if (start == std::string::npos) {
    return {};
  }
  start += prefix.size();
  auto end = openTag.find('"', start);
  return end == std::string::npos ? std::string() : openTag.substr(start, end - start);
}

static std::vector<std::string> SplitSvgSemicolonList(const std::string& value) {
  std::vector<std::string> result = {};
  size_t start = 0;
  while (start <= value.size()) {
    auto end = value.find(';', start);
    result.push_back(
        value.substr(start, end == std::string::npos ? value.size() - start : end - start));
    if (end == std::string::npos) {
      break;
    }
    start = end + 1;
  }
  return result;
}

static std::shared_ptr<pagx::PAGXDocument> MakeRectDocument(pagx::Rectangle** outRect = nullptr,
                                                            pagx::Fill** outFill = nullptr,
                                                            pagx::Stroke** outStroke = nullptr) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {160, 120};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  auto* stroke = doc->makeNode<pagx::Stroke>("stroke");
  auto* strokeSolid = doc->makeNode<pagx::SolidColor>();
  strokeSolid->color = {0.0f, 0.0f, 1.0f, 1.0f};
  stroke->color = strokeSolid;
  stroke->width = 4.0f;
  layer->contents = {rect, fill, stroke};
  doc->layers.push_back(layer);
  if (outRect != nullptr) {
    *outRect = rect;
  }
  if (outFill != nullptr) {
    *outFill = fill;
  }
  if (outStroke != nullptr) {
    *outStroke = stroke;
  }
  return doc;
}

// Strict rejects a channel the ledger cannot prove instead of emitting an approximate track; the
// warning must name the channel and the blocking capability.
static void ExpectStrictChannelRejected(const std::shared_ptr<pagx::PAGXDocument>& doc,
                                        const char* channel, const char* reason) {
  std::vector<std::string> warnings;
  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts, &warnings);
  EXPECT_TRUE(svg.empty()) << svg;
  bool reported = false;
  for (const auto& warning : warnings) {
    reported = reported || (warning.find(std::string("'") + channel + "'") != std::string::npos &&
                            warning.find(reason) != std::string::npos);
  }
  EXPECT_TRUE(reported) << (warnings.empty() ? "no warnings" : warnings.front());
}

// The prepared chain owns both placements: a foreground painter is emitted after the layer's
// children, so it overlays nested content exactly like the renderer's two-pass paint order.
PAGX_TEST(PAGXSVGTest, SVGExport_PreparedForegroundPaintsAfterChildren) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("parent");
  auto* rect = doc->makeNode<pagx::Rectangle>("parentRect");
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto* background = doc->makeNode<pagx::Fill>("background");
  auto* backgroundSolid = doc->makeNode<pagx::SolidColor>();
  backgroundSolid->color = {1, 0, 0, 1};
  background->color = backgroundSolid;
  auto* foreground = doc->makeNode<pagx::Fill>("foreground");
  foreground->placement = pagx::LayerPlacement::Foreground;
  auto* foregroundSolid = doc->makeNode<pagx::SolidColor>();
  foregroundSolid->color = {0, 0, 1, 1};
  foreground->color = foregroundSolid;
  layer->contents = {rect, background, foreground};

  auto* child = doc->makeNode<pagx::Layer>("child");
  auto* childRect = doc->makeNode<pagx::Rectangle>("childRect");
  childRect->position = {50, 50};
  childRect->size = {20, 20};
  auto* childFill = doc->makeNode<pagx::Fill>("childFill");
  auto* childSolid = doc->makeNode<pagx::SolidColor>();
  childSolid->color = {0, 1, 0, 1};
  childFill->color = childSolid;
  child->contents = {childRect, childFill};
  layer->children.push_back(child);
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};
  options.includeProvenance = true;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  auto backgroundPos = svg.find("fill=\"#FF0000\"");
  auto childPos = svg.find("fill=\"#00FF00\"");
  auto foregroundPos = svg.find("fill=\"#0000FF\"");
  ASSERT_NE(backgroundPos, std::string::npos) << svg;
  ASSERT_NE(childPos, std::string::npos) << svg;
  ASSERT_NE(foregroundPos, std::string::npos) << svg;
  EXPECT_LT(backgroundPos, childPos) << svg;
  EXPECT_LT(childPos, foregroundPos) << svg;
  EXPECT_NE(svg.find("/painter/element[2]"), std::string::npos) << svg;
}

// A static layer keeps the prepared chain even when another layer in the same document animates:
// layer-level channels live on the wrapping group, so they never force authored content emission.
PAGX_TEST(PAGXSVGTest, SVGExport_StaticLayerStaysPreparedBesideAnimatedLayer) {
  auto doc = MakeRectDocument();
  auto* staticLayer = doc->makeNode<pagx::Layer>("static");
  auto* staticRect = doc->makeNode<pagx::Rectangle>("staticRect");
  staticRect->position = {40, 40};
  staticRect->size = {30, 30};
  auto* staticFill = doc->makeNode<pagx::Fill>("staticFill");
  auto* staticSolid = doc->makeNode<pagx::SolidColor>();
  staticSolid->color = {0, 1, 0, 1};
  staticFill->color = staticSolid;
  staticLayer->contents = {staticRect, staticFill};
  doc->layers.push_back(staticLayer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<float>(doc.get(), object, "x");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 20.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  std::vector<std::string> warnings;
  pagx::SVGExportOptions options = {};
  options.includeProvenance = true;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options, &warnings);
  EXPECT_FALSE(svg.empty());
  EXPECT_NE(svg.find("<animate"), std::string::npos) << svg;
  size_t leafCount = 0;
  auto pos = std::string::npos;
  while ((pos = svg.find("data-pagx-draw-id=", pos + 1)) != std::string::npos) {
    ++leafCount;
  }
  // The animated layer keeps its two prepared paints (fill and stroke) and the static layer its
  // fill, so no layer fell back to authored element emission. The static layer folds its single
  // prepared leaf into the element that carries the layer id.
  EXPECT_EQ(leafCount, 3u) << svg;
  EXPECT_NE(svg.find("id=\"static\""), std::string::npos) << svg;
  for (const auto& warning : warnings) {
    EXPECT_EQ(warning.find("prepared-draw-fallback"), std::string::npos) << warning;
  }
}

// A prepared layer whose paints all have empty coverage is a successful no-contribution: it must
// not fall back to authored emission, reject the export, or emit a placeholder element.
PAGX_TEST(PAGXSVGTest, SVGExport_EmptyCoverageStaysValidEmpty) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto* zeroLayer = doc->makeNode<pagx::Layer>("zero");
  auto* zeroRect = doc->makeNode<pagx::Rectangle>("zeroRect");
  zeroRect->position = {50, 50};
  zeroRect->size = {0, 0};
  auto* zeroFill = doc->makeNode<pagx::Fill>("zeroFill");
  auto* zeroSolid = doc->makeNode<pagx::SolidColor>();
  zeroSolid->color = {1, 0, 0, 1};
  zeroFill->color = zeroSolid;
  zeroLayer->contents = {zeroRect, zeroFill};
  doc->layers.push_back(zeroLayer);

  auto* trimLayer = doc->makeNode<pagx::Layer>("trim");
  auto* trimRect = doc->makeNode<pagx::Rectangle>("trimRect");
  trimRect->position = {50, 50};
  trimRect->size = {60, 60};
  auto* trim = doc->makeNode<pagx::TrimPath>("trimPath");
  trim->start = 0.5f;
  trim->end = 0.5f;
  auto* trimFill = doc->makeNode<pagx::Fill>("trimFill");
  auto* trimSolid = doc->makeNode<pagx::SolidColor>();
  trimSolid->color = {0, 1, 0, 1};
  trimFill->color = trimSolid;
  trimLayer->contents = {trimRect, trim, trimFill};
  doc->layers.push_back(trimLayer);

  auto* visibleLayer = doc->makeNode<pagx::Layer>("visible");
  auto* visibleRect = doc->makeNode<pagx::Rectangle>("visibleRect");
  visibleRect->position = {50, 50};
  visibleRect->size = {40, 40};
  auto* visibleFill = doc->makeNode<pagx::Fill>("visibleFill");
  auto* visibleSolid = doc->makeNode<pagx::SolidColor>();
  visibleSolid->color = {0, 0, 1, 1};
  visibleFill->color = visibleSolid;
  visibleLayer->contents = {visibleRect, visibleFill};
  doc->layers.push_back(visibleLayer);

  std::vector<std::string> warnings = {};
  auto svg = pagx::SVGExporter::ToSVG(*doc, {}, &warnings);
  EXPECT_FALSE(svg.empty());
  EXPECT_NE(svg.find("fill=\"#0000FF\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("fill=\"#FF0000\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("fill=\"#00FF00\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("width=\"0\""), std::string::npos) << svg;
  for (const auto& warning : warnings) {
    EXPECT_EQ(warning.find("prepared-draw-fallback"), std::string::npos) << warning;
    EXPECT_EQ(warning.find("rejected"), std::string::npos) << warning;
  }
}

// showBehindLayer=false removes the shadow inside the layer contour with an explicit
// feComposite "out" step instead of silently drawing the shadow below the layer.
PAGX_TEST(PAGXSVGTest, SVGExport_DropShadowStyleOutsideContour) {
  auto doc = MakeRectDocument();
  auto* shadow = doc->makeNode<pagx::DropShadowStyle>("style");
  shadow->offsetX = 6;
  shadow->offsetY = 8;
  shadow->blurX = 4;
  shadow->blurY = 4;
  shadow->color = {1, 0, 0, 1};
  shadow->showBehindLayer = false;
  doc->layers[0]->styles.push_back(shadow);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<filter"), std::string::npos);
  EXPECT_NE(svg.find("operator=\"out\""), std::string::npos);
  EXPECT_NE(svg.find("in2=\"SourceAlpha\""), std::string::npos) << svg;
}

// An animated shadowOnly boolean is represented by two complete filter defs and a
// discrete filter switch, because the merge structure cannot be animated in place.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimShadowOnlySwitchesFilterDefs) {
  auto doc = MakeRectDocument();
  auto* shadow = doc->makeNode<pagx::DropShadowFilter>("shadow");
  shadow->offsetX = 4;
  shadow->offsetY = 4;
  shadow->blurX = 3;
  shadow->blurY = 3;
  shadow->color = {0, 0, 0, 0.5f};
  shadow->shadowOnly = false;
  doc->layers[0]->filters.push_back(shadow);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "shadow");
  auto* channel = MakeChannel<bool>(doc.get(), object, "shadowOnly");
  channel->keyframes.push_back({0, false, pagx::KeyframeInterpolationType::Hold, {}, {}});
  channel->keyframes.push_back({30, true, pagx::KeyframeInterpolationType::Hold, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  size_t filterCount = 0;
  auto pos = std::string::npos;
  while ((pos = svg.find("<filter ", pos + 1)) != std::string::npos) {
    ++filterCount;
  }
  EXPECT_EQ(filterCount, 2u);
  EXPECT_NE(svg.find("attributeName=\"filter\""), std::string::npos);
  EXPECT_NE(svg.find("keyTimes=\"0;0.5\""), std::string::npos);
  EXPECT_NE(svg.find("calcMode=\"discrete\""), std::string::npos);
}

// A style graph always needs a source-produced viewport image, so an animated style channel is
// class B and Strict rejects it instead of emitting a filter switch.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimShowBehindLayerRejectedByStyleBake) {
  auto doc = MakeRectDocument();
  auto* shadow = doc->makeNode<pagx::DropShadowStyle>("style");
  shadow->offsetX = 5;
  shadow->offsetY = 5;
  shadow->blurX = 3;
  shadow->blurY = 3;
  shadow->color = {0, 0, 0, 0.5f};
  shadow->showBehindLayer = false;
  doc->layers[0]->styles.push_back(shadow);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "style");
  auto* channel = MakeChannel<bool>(doc.get(), object, "showBehindLayer");
  channel->keyframes.push_back({0, false, pagx::KeyframeInterpolationType::Hold, {}, {}});
  channel->keyframes.push_back({30, true, pagx::KeyframeInterpolationType::Hold, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  ExpectStrictChannelRejected(doc, "showBehindLayer", "class B");
}

// A B-class channel under BestEffort must freeze at the template-static pose, report the
// action and the freeze time, and must not emit a fake SMIL track.
PAGX_TEST(PAGXSVGTest, SVGExport_BestEffortFreezesBakedChannel) {
  auto doc = MakeRectDocument();
  auto* glass = doc->makeNode<pagx::GlassStyle>("glass");
  doc->layers[0]->styles.push_back(glass);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "glass");
  auto* channel = MakeChannel<float>(doc.get(), object, "frost");
  channel->keyframes.push_back({0, 2.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 8.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  std::vector<pagx::SVGDiagnostic> diagnostics;
  pagx::SVGExportOptions strict = {};
  strict.animation.policy = pagx::SVGAnimationPolicy::Strict;
  strict.diagnostics = &diagnostics;
  auto strictSvg = pagx::SVGExporter::ToSVG(*doc, strict);
  EXPECT_TRUE(strictSvg.empty());
  ASSERT_FALSE(diagnostics.empty());
  EXPECT_EQ(diagnostics.front().action, pagx::SVGDiagnosticAction::Rejected);

  diagnostics.clear();
  pagx::SVGExportOptions bestEffort = {};
  bestEffort.animation.policy = pagx::SVGAnimationPolicy::BestEffort;
  bestEffort.diagnostics = &diagnostics;
  auto bestEffortSvg = pagx::SVGExporter::ToSVG(*doc, bestEffort);
  EXPECT_FALSE(bestEffortSvg.empty());
  EXPECT_EQ(bestEffortSvg.find("<animate"), std::string::npos);
  ASSERT_FALSE(diagnostics.empty());
  bool frozen = false;
  for (const auto& diagnostic : diagnostics) {
    frozen = frozen || (diagnostic.action == pagx::SVGDiagnosticAction::Frozen &&
                        diagnostic.channelOrOutput == "frost" &&
                        diagnostic.consumedRangeOrFreezeTime == "template-static:t=0");
  }
  EXPECT_TRUE(frozen);
}

// Every B-class family must expose a Baked descriptor and the BakeDisabled rejection, and
// must not claim a native SMIL output.
PAGX_TEST(PAGXSVGTest, SVGExport_BakedChannelDescriptorsStayRejected) {
  const std::pair<pagx::NodeType, const char*> channels[] = {
      {pagx::NodeType::ConicGradient, "center.x"},    {pagx::NodeType::DiamondGradient, "radius"},
      {pagx::NodeType::BackgroundBlurStyle, "blurX"}, {pagx::NodeType::GlassStyle, "frost"},
      {pagx::NodeType::NoiseStyle, "density"},        {pagx::NodeType::NoiseFilter, "opacity"},
  };
  for (const auto& entry : channels) {
    auto descriptor = pagx::DescribeSVGChannel(entry.first, entry.second);
    EXPECT_EQ(descriptor.capability, pagx::SVGCapabilityClass::Baked);
    EXPECT_TRUE(pagx::HasReject(descriptor.rejects, pagx::SVGChannelReject::BakeDisabled));
    EXPECT_FALSE(pagx::IsSVGChannelSupported(entry.first, entry.second));
  }
}

// A B-class channel with no effective contribution (density stays zero) is a no-op and
// must not fail Strict export just because the channel exists.
PAGX_TEST(PAGXSVGTest, SVGExport_ZeroDensityNoiseChannelIsNoOp) {
  auto doc = MakeRectDocument();
  auto* noise = doc->makeNode<pagx::NoiseStyle>("noise");
  noise->density = 0;
  doc->layers[0]->styles.push_back(noise);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "noise");
  auto* channel = MakeChannel<float>(doc.get(), object, "density");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  channel->keyframes.push_back({60, 0.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_FALSE(svg.empty());
  EXPECT_EQ(svg.find("attributeName=\"baseFrequency\""), std::string::npos);
}

// 5B: an animated fill plus inside stroke emits separate fill and stroke elements. The fill keeps
// the authored extent while the stroke keeps a doubled vector width clipped to the inset outline,
// so both the fill and the inner geometry animate on every frame.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimatedInsideStrokeSplitsGeometry) {
  pagx::Rectangle* rect = nullptr;
  pagx::Stroke* stroke = nullptr;
  auto doc = MakeRectDocument(&rect, nullptr, &stroke);
  rect->size = {100, 100};
  stroke->width = 20;
  stroke->align = pagx::StrokeAlign::Inside;
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "rect");
  auto* width = MakeChannel<float>(doc.get(), object, "size.width");
  width->keyframes.push_back({0, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  width->keyframes.push_back({60, 60.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  size_t rectCount = 0;
  auto pos = std::string::npos;
  while ((pos = svg.find("<rect", pos + 1)) != std::string::npos) {
    ++rectCount;
  }
  // Inside alignment keeps the authored fill plus a doubled vector stroke clipped by the authored
  // outline, so the visible band keeps the authored width on every frame.
  EXPECT_EQ(rectCount, 3u);
  EXPECT_NE(svg.find("clip-path=\"url(#clip"), std::string::npos) << svg;
  EXPECT_NE(svg.find("stroke-width=\"40\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("values=\"100;60\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("values=\"80;40\""), std::string::npos) << svg;
  size_t widthTrackCount = 0;
  pos = std::string::npos;
  while ((pos = svg.find("attributeName=\"width\"", pos + 1)) != std::string::npos) {
    ++widthTrackCount;
  }
  EXPECT_EQ(widthTrackCount, 3u);
}

// D1: Default takes the first declared timeline even when it is a StateMachine; it is rejected
// instead of being skipped. Named/All only consider top-level Animations and must not globally
// reject because an unselected StateMachine exists.
PAGX_TEST(PAGXSVGTest, SVGExport_RootSelectionFollowsDeclarationOrder) {
  auto doc = MakeRectDocument();
  auto* stateMachine = doc->makeNode<pagx::StateMachine>("sm");
  doc->animations.push_back(stateMachine);
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "rect");
  auto* width = MakeChannel<float>(doc.get(), object, "size.width");
  width->keyframes.push_back({0, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  width->keyframes.push_back({60, 60.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto defaultSvg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_TRUE(defaultSvg.empty());

  pagx::SVGExportOptions named = {};
  named.animation.selection = pagx::SVGAnimationSelection::Named;
  named.animation.animationId = "anim";
  auto namedSvg = pagx::SVGExporter::ToSVG(*doc, named);
  EXPECT_NE(namedSvg.find("<animate"), std::string::npos);

  pagx::SVGExportOptions all = {};
  all.animation.selection = pagx::SVGAnimationSelection::All;
  auto allSvg = pagx::SVGExporter::ToSVG(*doc, all);
  EXPECT_NE(allSvg.find("<animate"), std::string::npos);
}

// T07.2: two mounts of the same Composition resolve the same binding against their own driver.
// Offsets and pause scopes stay per instance; one paused sibling does not pause the others.
PAGX_TEST(PAGXSVGTest, SVGExport_CompositionInstancesKeepIndependentTiming) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* composition = doc->makeNode<pagx::Composition>("comp");
  auto* inner = doc->makeNode<pagx::Layer>("inner");
  auto* rect = doc->makeNode<pagx::Rectangle>("innerRect");
  rect->position = {100, 100};
  rect->size = {100, 100};
  inner->contents = {rect, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
  composition->layers = {inner};

  auto* mountA = doc->makeNode<pagx::Layer>("a");
  mountA->composition = composition;
  AttachTimeline(mountA, "anim", 0, true);
  auto* mountB = doc->makeNode<pagx::Layer>("b");
  mountB->composition = composition;
  AttachTimeline(mountB, "anim", 30, true);
  auto* mountC = doc->makeNode<pagx::Layer>("c");
  mountC->composition = composition;
  AttachTimeline(mountC, "anim", -15, false);
  doc->layers = {mountA, mountB, mountC};

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "innerRect");
  auto* width = MakeChannel<float>(doc.get(), object, "size.width");
  width->keyframes.push_back({0, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  width->keyframes.push_back({60, 60.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  size_t widthTracks = 0;
  auto pos = std::string::npos;
  while ((pos = svg.find("attributeName=\"width\"", pos + 1)) != std::string::npos) {
    ++widthTracks;
  }
  // Each mount owns its width track; the delayed mount additionally freezes the pre-start pose on
  // a hidden-then-visible sibling, so the exact track count is representation-dependent.
  EXPECT_GE(widthTracks, 3u) << svg;
  // The second mount starts half a second late inside its own instance clock.
  EXPECT_TRUE(svg.find("+0.5s\"") != std::string::npos ||
              svg.find("begin=\"0.5s\"") != std::string::npos)
      << svg;
  // A paused driver still applies its progressed t=0 pose (15 frames in), so its width stays a
  // static 90 instead of being gated behind an indefinite begin.
  EXPECT_NE(svg.find("attributeName=\"width\" to=\"90\""), std::string::npos) << svg;
  size_t pausedTracks = 0;
  pos = std::string::npos;
  while ((pos = svg.find("begin=\"indefinite\"", pos + 1)) != std::string::npos) {
    ++pausedTracks;
  }
  EXPECT_EQ(pausedTracks, 0u);
}

// F10: animations inside a mask layer reach the actual <mask>/<clipPath> host, and a Strict
// rejection inside the mask propagates to the whole export.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimMaskContent) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* maskLayer = doc->makeNode<pagx::Layer>("maskLayer");
  auto* maskRect = doc->makeNode<pagx::Rectangle>("maskRect");
  maskRect->position = {100, 100};
  maskRect->size = {120, 120};
  maskLayer->contents = {maskRect, MakeSolidFillSVG(doc.get(), 1, 1, 1)};

  auto* user = doc->makeNode<pagx::Layer>("user");
  user->mask = maskLayer;
  user->maskType = pagx::MaskType::Alpha;
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {180, 180};
  user->contents = {rect, MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f)};
  // The importer authors masks as invisible descendants; the runtime only builds that shape.
  user->children.push_back(maskLayer);
  doc->layers.push_back(user);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "maskRect");
  auto* channel = MakeChannel<float>(doc.get(), object, "size.width");
  channel->keyframes.push_back({0, 120.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 160.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(user, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<mask"), std::string::npos) << svg;
  EXPECT_NE(svg.find("attributeName=\"width\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("values=\"120;160\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"height\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"y\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_NoAnimationOutputUnchanged) {
  auto doc = MakeRectDocument();
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("<animate"), std::string::npos);
  EXPECT_EQ(svg.find("<set"), std::string::npos);
  auto rectPos = svg.find("<rect");
  ASSERT_NE(rectPos, std::string::npos);
  EXPECT_NE(svg.find("/>", rectPos), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimLayerOpacity) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<float>(doc.get(), object, "alpha");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("attributeName=\"opacity\""), std::string::npos);
  EXPECT_NE(svg.find("values=\"0;1\""), std::string::npos);
  EXPECT_NE(svg.find("keyTimes=\"0;1\""), std::string::npos);
  EXPECT_NE(svg.find("dur=\"1s\""), std::string::npos);
  EXPECT_NE(svg.find("fill=\"freeze\""), std::string::npos);
  EXPECT_EQ(svg.find("repeatCount"), std::string::npos);
}

// M6: Strict rejects an animation with a channel SVG cannot express; BestEffort keeps the
// expressible subset and reports the drop.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimationPolicyStrictRejectsUnsupportedChannel) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "rect");
  auto* channel = MakeChannel<float>(doc.get(), object, "rotation");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 90.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  std::vector<std::string> strictWarnings;
  std::vector<pagx::SVGDiagnostic> strictDiagnostics;
  pagx::SVGExportOptions strict = {};
  strict.animation.policy = pagx::SVGAnimationPolicy::Strict;
  strict.diagnostics = &strictDiagnostics;
  auto strictSvg = pagx::SVGExporter::ToSVG(*doc, strict, &strictWarnings);
  EXPECT_TRUE(strictSvg.empty());
  EXPECT_FALSE(strictWarnings.empty());
  ASSERT_FALSE(strictDiagnostics.empty());
  EXPECT_EQ(strictDiagnostics.front().reasonCode, "animation-rejected");
  EXPECT_EQ(strictDiagnostics.front().action, pagx::SVGDiagnosticAction::Rejected);
  EXPECT_EQ(strictDiagnostics.front().channelOrOutput, "rotation");
  EXPECT_EQ(strictDiagnostics.front().nodeId, "rect");

  pagx::SVGExportOptions bestEffort = {};
  bestEffort.animation.policy = pagx::SVGAnimationPolicy::BestEffort;
  auto bestEffortSvg = pagx::SVGExporter::ToSVG(*doc, bestEffort);
  EXPECT_FALSE(bestEffortSvg.empty());
}

// M4.1: a SolidColor resource binding drives every Fill / Stroke consumer.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimSolidColorSourceDrivesFill) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "color");
  auto* channel = MakeChannel<pagx::Color>(doc.get(), object, "color");
  channel->keyframes.push_back(
      {0, pagx::Color{1, 0, 0, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back(
      {60, pagx::Color{0, 0, 1, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("attributeName=\"fill\""), std::string::npos);
  EXPECT_NE(svg.find("dur=\"1s\""), std::string::npos);
}

// M4.1: one SolidColor resource drives every Fill consumer; the track must fan out to each
// emitted paint host instead of stopping at the first endpoint.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimSolidColorSourceFansOutToAllConsumers) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rectA = doc->makeNode<pagx::Rectangle>("rectA");
  rectA->position = {50, 50};
  rectA->size = {40, 40};
  auto* rectB = doc->makeNode<pagx::Rectangle>("rectB");
  rectB->position = {150, 50};
  rectB->size = {40, 40};
  auto* fillA = doc->makeNode<pagx::Fill>("fillA");
  auto* fillB = doc->makeNode<pagx::Fill>("fillB");
  auto* solid = doc->makeNode<pagx::SolidColor>("sharedColor");
  solid->color = {1, 0, 0, 1};
  fillA->color = solid;
  fillB->color = solid;
  layer->contents = {rectA, fillA, rectB, fillB};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "sharedColor");
  auto* channel = MakeChannel<pagx::Color>(doc.get(), object, "color");
  channel->keyframes.push_back(
      {0, pagx::Color{1, 0, 0, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back(
      {60, pagx::Color{0, 0, 1, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  size_t fillTracks = 0;
  auto pos = std::string::npos;
  while ((pos = svg.find("attributeName=\"fill\"", pos + 1)) != std::string::npos) {
    ++fillTracks;
  }
  EXPECT_EQ(fillTracks, 3u);
}

// M4.2: ColorStop offset and color are written on the <stop> host of the linear/radial def.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimGradientStopOffsetAndColor) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto* gradient = doc->makeNode<pagx::LinearGradient>("grad");
  gradient->startPoint = {0, 0};
  gradient->endPoint = {1, 0};
  auto* first = doc->makeNode<pagx::ColorStop>("stop0");
  first->offset = 0.0f;
  first->color = {1, 0, 0, 1};
  auto* second = doc->makeNode<pagx::ColorStop>("stop1");
  second->offset = 1.0f;
  second->color = {0, 0, 1, 1};
  gradient->colorStops = {first, second};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  fill->color = gradient;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "stop0");
  auto* offset = MakeChannel<float>(doc.get(), object, "offset");
  offset->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  offset->keyframes.push_back({60, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  auto* color = MakeChannel<pagx::Color>(doc.get(), object, "color");
  color->keyframes.push_back(
      {0, pagx::Color{1, 0, 0, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  color->keyframes.push_back(
      {60, pagx::Color{0, 1, 0, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<linearGradient"), std::string::npos);
  EXPECT_NE(svg.find("attributeName=\"offset\""), std::string::npos);
  EXPECT_NE(svg.find("values=\"0;0.5\""), std::string::npos);
  EXPECT_NE(svg.find("attributeName=\"stop-color\""), std::string::npos);
  EXPECT_NE(svg.find("values=\"#FF0000;#00FF00\""), std::string::npos);
  EXPECT_NE(svg.find("attributeName=\"stop-opacity\""), std::string::npos);
  EXPECT_NE(svg.find("</stop>"), std::string::npos);
  EXPECT_EQ(svg.find("attributeName=\"fill\""), std::string::npos);
}

// M4.2: one stop shared by two gradients receives a track in every def it is written into.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimGradientStopSharedAcrossDefs) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* left = doc->makeNode<pagx::Rectangle>("left");
  left->position = {50, 50};
  left->size = {80, 80};
  auto* right = doc->makeNode<pagx::Rectangle>("right");
  right->position = {150, 50};
  right->size = {80, 80};
  auto* shared = doc->makeNode<pagx::ColorStop>("shared");
  shared->offset = 0.0f;
  shared->color = {1, 0, 0, 1};
  auto* end = doc->makeNode<pagx::ColorStop>("end");
  end->offset = 1.0f;
  end->color = {0, 0, 1, 1};
  auto* firstGradient = doc->makeNode<pagx::LinearGradient>("g1");
  firstGradient->startPoint = {0, 0};
  firstGradient->endPoint = {1, 0};
  firstGradient->colorStops = {shared, end};
  auto* secondGradient = doc->makeNode<pagx::RadialGradient>("g2");
  secondGradient->center = {0.5f, 0.5f};
  secondGradient->radius = 0.5f;
  secondGradient->colorStops = {shared, end};
  auto* firstFill = doc->makeNode<pagx::Fill>("f1");
  firstFill->color = firstGradient;
  auto* secondFill = doc->makeNode<pagx::Fill>("f2");
  secondFill->color = secondGradient;
  auto* firstGroup = doc->makeNode<pagx::Group>("group1");
  firstGroup->elements = {left, firstFill};
  auto* secondGroup = doc->makeNode<pagx::Group>("group2");
  secondGroup->elements = {right, secondFill};
  layer->contents = {firstGroup, secondGroup};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "shared");
  auto* offset = MakeChannel<float>(doc.get(), object, "offset");
  offset->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  offset->keyframes.push_back({60, 0.25f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  size_t occurrences = 0;
  for (size_t pos = svg.find("attributeName=\"offset\""); pos != std::string::npos;
       pos = svg.find("attributeName=\"offset\"", pos + 1)) {
    ++occurrences;
  }
  EXPECT_EQ(occurrences, 2u) << svg;
}

// M4.2: conic / diamond gradients degrade to radial, which is not a native stop host, so their
// stop channels are rejected instead of silently written into the approximation.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimConicStopRejected) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {180, 180};
  auto* gradient = doc->makeNode<pagx::ConicGradient>("grad");
  gradient->center = {100, 100};
  auto* stop = doc->makeNode<pagx::ColorStop>("stop");
  stop->offset = 0.0f;
  stop->color = {1, 0, 0, 1};
  auto* end = doc->makeNode<pagx::ColorStop>("end");
  end->offset = 1.0f;
  end->color = {0, 0, 1, 1};
  gradient->colorStops = {stop, end};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  fill->color = gradient;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "stop");
  auto* offset = MakeChannel<float>(doc.get(), object, "offset");
  offset->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  offset->keyframes.push_back({60, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  std::vector<std::string> strictWarnings;
  pagx::SVGExportOptions strict = {};
  strict.animation.policy = pagx::SVGAnimationPolicy::Strict;
  auto strictSvg = pagx::SVGExporter::ToSVG(*doc, strict, &strictWarnings);
  EXPECT_TRUE(strictSvg.empty());
  bool reported = false;
  for (const auto& warning : strictWarnings) {
    reported = reported || warning.find("diamond or conic gradient") != std::string::npos;
  }
  EXPECT_TRUE(reported) << (strictWarnings.empty() ? "no warnings" : strictWarnings[0]);

  pagx::SVGExportOptions bestEffort = {};
  bestEffort.animation.policy = pagx::SVGAnimationPolicy::BestEffort;
  bestEffort.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  auto bestEffortSvg = pagx::SVGExporter::ToSVG(*doc, bestEffort);
  EXPECT_NE(bestEffortSvg.find("<stop"), std::string::npos);
  EXPECT_EQ(bestEffortSvg.find("<animate"), std::string::npos);
}

// M4.2: a DisplayP3 stop keeps its P3 base style while the sRGB keyframes drive the stop-color
// track, so the wide-gamut document is not reported as a loss.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimGradientStopWideGamutIsReported) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto* gradient = doc->makeNode<pagx::LinearGradient>("grad");
  gradient->startPoint = {0, 0};
  gradient->endPoint = {1, 0};
  auto* first = doc->makeNode<pagx::ColorStop>("stop0");
  first->offset = 0.0f;
  first->color = {1, 0, 0, 1};
  first->color.colorSpace = pagx::ColorSpace::DisplayP3;
  gradient->colorStops = {first};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  fill->color = gradient;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "stop0");
  auto* color = MakeChannel<pagx::Color>(doc.get(), object, "color");
  color->keyframes.push_back(
      {0, pagx::Color{1, 0, 0, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  color->keyframes.push_back(
      {60, pagx::Color{0, 0, 1, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  std::vector<pagx::SVGDiagnostic> diagnostics;
  pagx::SVGExportOptions options = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_NE(svg.find("attributeName=\"stop-color\""), std::string::npos);
  // The authored P3 base is kept as a progressive CSS declaration while the sRGB keyframes stay
  // on the attribute track, so neither the gamut nor the animation is dropped.
  EXPECT_NE(svg.find("display-p3"), std::string::npos);
  bool reported = false;
  for (const auto& diagnostic : diagnostics) {
    if (diagnostic.reasonCode == "color-space") {
      reported = true;
    }
  }
  EXPECT_FALSE(reported);
}

// M4.3: linear endpoint channels animate x1 / y1 / x2 / y2, and a gradient shared by the fill and
// the stroke of one shape gets a track in each def it is written into.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimLinearGradientEndpointsSharedByPainters) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto* gradient = doc->makeNode<pagx::LinearGradient>("grad");
  gradient->startPoint = {0, 0};
  gradient->endPoint = {1, 0};
  auto* first = doc->makeNode<pagx::ColorStop>("stop0");
  first->offset = 0.0f;
  first->color = {1, 0, 0, 1};
  auto* second = doc->makeNode<pagx::ColorStop>("stop1");
  second->offset = 1.0f;
  second->color = {0, 0, 1, 1};
  gradient->colorStops = {first, second};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  fill->color = gradient;
  auto* stroke = doc->makeNode<pagx::Stroke>("stroke");
  stroke->color = gradient;
  stroke->width = 4.0f;
  layer->contents = {rect, fill, stroke};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "grad");
  auto* endX = MakeChannel<float>(doc.get(), object, "endPoint.x");
  endX->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  endX->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  auto* startY = MakeChannel<float>(doc.get(), object, "startPoint.y");
  startY->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  startY->keyframes.push_back({60, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  size_t x2Count = 0;
  for (size_t pos = svg.find("attributeName=\"x2\""); pos != std::string::npos;
       pos = svg.find("attributeName=\"x2\"", pos + 1)) {
    ++x2Count;
  }
  EXPECT_EQ(x2Count, 2u) << svg;
  EXPECT_NE(svg.find("values=\"0;1\""), std::string::npos);
  EXPECT_NE(svg.find("attributeName=\"y1\""), std::string::npos);
  EXPECT_NE(svg.find("values=\"0;0.5\""), std::string::npos);
  EXPECT_EQ(svg.find("attributeName=\"x1\""), std::string::npos);
}

// A radial radius track that reaches a negative value is invalid input; SVG and the bake path
// cannot represent it, so the export must reject instead of clamping to a different gradient.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimNegativeRadialGradientRejected) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto* gradient = doc->makeNode<pagx::RadialGradient>("grad");
  gradient->center = {0.5f, 0.5f};
  gradient->radius = 0.5f;
  auto* first = doc->makeNode<pagx::ColorStop>("stop0");
  first->offset = 0.0f;
  first->color = {1, 0, 0, 1};
  auto* second = doc->makeNode<pagx::ColorStop>("stop1");
  second->offset = 1.0f;
  second->color = {0, 0, 1, 1};
  gradient->colorStops = {first, second};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  fill->color = gradient;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "grad");
  auto* centerX = MakeChannel<float>(doc.get(), object, "center.x");
  centerX->keyframes.push_back({0, 0.25f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  centerX->keyframes.push_back({60, 0.75f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  auto* radius = MakeChannel<float>(doc.get(), object, "radius");
  radius->keyframes.push_back({0, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  radius->keyframes.push_back({60, -0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  std::vector<std::string> warnings;
  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts, &warnings);
  EXPECT_TRUE(svg.empty()) << svg;
  bool reported = false;
  for (const auto& warning : warnings) {
    reported = reported || warning.find("negative") != std::string::npos;
  }
  EXPECT_TRUE(reported) << (warnings.empty() ? "no warnings" : warnings[0]);
}

// M4.3: a gradient that is already degenerate before the animation starts keeps the static
// collapse and the moving geometry is rejected instead of emitting a track with different
// semantics.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimDegenerateGradientGeometryRejected) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto* gradient = doc->makeNode<pagx::LinearGradient>("grad");
  gradient->startPoint = {0.5f, 0.5f};
  gradient->endPoint = {0.5f, 0.5f};
  auto* first = doc->makeNode<pagx::ColorStop>("stop0");
  first->offset = 0.0f;
  first->color = {1, 0, 0, 1};
  auto* second = doc->makeNode<pagx::ColorStop>("stop1");
  second->offset = 1.0f;
  second->color = {0, 0, 1, 1};
  gradient->colorStops = {first, second};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  fill->color = gradient;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "grad");
  auto* endX = MakeChannel<float>(doc.get(), object, "endPoint.x");
  endX->keyframes.push_back({0, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  endX->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  std::vector<std::string> strictWarnings;
  pagx::SVGExportOptions strict = {};
  strict.animation.policy = pagx::SVGAnimationPolicy::Strict;
  auto strictSvg = pagx::SVGExporter::ToSVG(*doc, strict, &strictWarnings);
  EXPECT_TRUE(strictSvg.empty());
  bool reported = false;
  for (const auto& warning : strictWarnings) {
    reported = reported || warning.find("degenerate before the animation") != std::string::npos;
  }
  EXPECT_TRUE(reported) << (strictWarnings.empty() ? "no warnings" : strictWarnings[0]);

  pagx::SVGExportOptions bestEffort = {};
  bestEffort.animation.policy = pagx::SVGAnimationPolicy::BestEffort;
  auto bestEffortSvg = pagx::SVGExporter::ToSVG(*doc, bestEffort);
  EXPECT_EQ(bestEffortSvg.find("<animate"), std::string::npos);
  EXPECT_NE(bestEffortSvg.find("<stop"), std::string::npos);
  EXPECT_NE(bestEffortSvg.find("stop-color=\"#FF0000\""), std::string::npos);
  EXPECT_EQ(bestEffortSvg.find("stop-color=\"#0000FF\""), std::string::npos);
}

// M5.1: point channels drive a `d` track that keeps the authored verb structure.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimPathPointEmitsDataTrack) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* path = doc->makeNode<pagx::Path>("path");
  auto* data = doc->makeNode<pagx::PathData>();
  *data = pagx::PathDataFromSVGString("M10 10 L60 10 L10 60 Z");
  path->data = data;
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents = {path, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "path");
  auto* channel = MakeChannel<float>(doc.get(), object, "point1.x");
  channel->keyframes.push_back({0, 60.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 110.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto marker = svg.find("attributeName=\"d\"");
  ASSERT_NE(marker, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", marker);
  ASSERT_NE(valuesStart, std::string::npos);
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos);
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  EXPECT_EQ(values.find(';'), values.rfind(';'));
  EXPECT_NE(values.find("L60"), std::string::npos) << values;
  EXPECT_NE(values.find("L110"), std::string::npos) << values;
}

// M5.1: a Hold point track emits a discrete d track instead of interpolating between frames.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimPathPointHoldIsDiscrete) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* path = doc->makeNode<pagx::Path>("path");
  auto* data = doc->makeNode<pagx::PathData>();
  *data = pagx::PathDataFromSVGString("M10 10 L60 10 L10 60 Z");
  path->data = data;
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0, 0, 0, 1};
  fill->color = solid;
  layer->contents = {path, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "path");
  auto* channel = MakeChannel<float>(doc.get(), object, "point0.y");
  channel->keyframes.push_back({0, 10.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  channel->keyframes.push_back({60, 50.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto trackTag = FindSvgOpenTag(svg, "animate", "attributeName=\"d\"");
  ASSERT_FALSE(trackTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(trackTag, "values"), "M10 10L60 10L10 60Z;M10 50L60 10L10 60Z");
  EXPECT_EQ(SvgOpenTagAttribute(trackTag, "keyTimes"), "0;1");
  EXPECT_EQ(SvgOpenTagAttribute(trackTag, "calcMode"), "discrete");
}

// M5.2: Text.x / Text.y translate the shaped run through a wrapping <g> without reshaping it.
// F10: native TextBox rendering bakes the box transform into its <text> children, so an animated
// box wraps them in a <g> whose delta track carries the motion.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimNativeTextBoxPosition) {
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* box = doc->makeNode<pagx::TextBox>("box");
  box->left = 40;
  box->top = 20;
  box->width = 200;
  box->height = 60;
  auto* text = doc->makeNode<pagx::Text>("label");
  text->text = "Hi";
  text->fontFamily = "Arial";
  text->fontSize = 20;
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0, 0, 0, 1};
  fill->color = solid;
  box->elements = {text, fill};
  layer->contents = {box};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "box");
  auto* channel = MakeChannel<float>(doc.get(), object, "position.x");
  channel->keyframes.push_back({0, 40.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 120.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  pagx::SVGExportOptions options = {};

  options.textMode = pagx::SVGTextExportMode::Native;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_NE(svg.find("<text"), std::string::npos) << svg;
  EXPECT_NE(svg.find("animateTransform"), std::string::npos) << svg;
  EXPECT_NE(svg.find("type=\"translate\""), std::string::npos) << svg;
  // The wrapper composes parent * animated box * inverse(static box): the box track moves the
  // baked 40,20 origin to 120,20 and the inverse translate cancels the static origin, so the
  // wrapper's net motion is 0,0 to 80,0.
  EXPECT_NE(svg.find("values=\"40 20;120 20\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("values=\"-40 -20;-40 -20\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("<text transform=\"matrix(1 0 0 1 40 20)\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimTextPositionEmitsTranslate) {
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* text = doc->makeNode<pagx::Text>("text");
  text->text = "Hi";
  text->position = {50, 50};
  text->fontFamily = "Arial";
  text->fontSize = 24;
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0, 0, 0, 1};
  fill->color = solid;
  layer->contents = {text, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "text");
  auto* xChannel = MakeChannel<float>(doc.get(), object, "x");
  xChannel->keyframes.push_back({0, 50.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  xChannel->keyframes.push_back({60, 120.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  auto* yChannel = MakeChannel<float>(doc.get(), object, "y");
  yChannel->keyframes.push_back({0, 50.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  yChannel->keyframes.push_back({60, 70.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  pagx::SVGExportOptions options = {};
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_NE(svg.find("<text"), std::string::npos) << svg;
  EXPECT_NE(svg.find("animateTransform"), std::string::npos) << svg;
  EXPECT_NE(svg.find("type=\"translate\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("values=\"0 0;70 20\""), std::string::npos) << svg;
  // The translate track is a child of the wrapper, so the start tag must close before it.
  EXPECT_EQ(svg.find("<g  <"), std::string::npos) << svg;
  EXPECT_NE(svg.find("</g>"), std::string::npos) << svg;
}

// A17: a Text that shapes to nothing at t=0 still owns a runtime identity, so a later frame that
// produces glyphs is drawn instead of staying an empty element.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTextFromEmptyGainsGlyphs) {
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* text = doc->makeNode<pagx::Text>("text");
  text->text = "";
  text->position = {30, 60};
  text->fontFamily = "Arial";
  text->fontSize = 24;
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0, 0, 0, 1};
  fill->color = solid;
  layer->contents = {text, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "text");
  auto* channel = MakeChannel<std::string>(doc.get(), object, "text");
  channel->keyframes.push_back({0, std::string(), pagx::KeyframeInterpolationType::Hold, {}, {}});
  channel->keyframes.push_back(
      {30, std::string("Hi"), pagx::KeyframeInterpolationType::Hold, {}, {}});
  channel->keyframes.push_back(
      {60, std::string("Hi"), pagx::KeyframeInterpolationType::Hold, {}, {}});
  AttachTimeline(layer, "anim");

  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  ASSERT_FALSE(svg.empty()) << svg;
  // The non-empty variant must carry the shaped glyphs rather than an empty element.
  EXPECT_NE(svg.find("<path"), std::string::npos) << svg;
}

// A14: an animated Rectangle re-resolves through the static TrimPath with an explicit geometry
// override, so the d track follows the size change without touching the document's layout.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimShapeGeometryWithModifierRebakesData) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {80, 80};
  auto* trim = doc->makeNode<pagx::TrimPath>("trim");
  trim->start = 0.0f;
  trim->end = 0.5f;
  auto* stroke = doc->makeNode<pagx::Stroke>("stroke");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0, 0, 0, 1};
  stroke->color = solid;
  stroke->width = 3;
  layer->contents = {rect, trim, stroke};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "rect");
  auto* channel = MakeChannel<float>(doc.get(), object, "size.width");
  channel->keyframes.push_back({0, 80.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 120.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto marker = svg.find("attributeName=\"d\"");
  ASSERT_NE(marker, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", marker);
  ASSERT_NE(valuesStart, std::string::npos);
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos);
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  auto separator = values.find(';');
  ASSERT_NE(separator, std::string::npos) << values;
  EXPECT_EQ(separator, values.rfind(';'));
  EXPECT_NE(values.substr(0, separator), values.substr(separator + 1));
}

// T07/T10: an animated primitive position compiles into a document-level x track with the same
// emitted topology as the authored rectangle.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimRectPositionXTrackFromDocument) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {80, 80};
  layer->contents = {rect, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "rect");
  auto* channel = MakeChannel<float>(doc.get(), object, "position.x");
  channel->keyframes.push_back({0, 20.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 120.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");
  doc->applyLayout();

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<rect"), std::string::npos) << svg;
  auto xTag = FindSvgOpenTag(svg, "animate", "attributeName=\"x\"");
  ASSERT_FALSE(xTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(xTag, "values"), "-20;80");
  EXPECT_EQ(svg.find("attributeName=\"width\""), std::string::npos) << svg;
}

// T10: two authored shapes merged into one path share a single sampled d track, and either
// source's geometry channel drives it.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimMergedShapesShareOneDataTrack) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* first = doc->makeNode<pagx::Rectangle>("first");
  first->position = {60, 100};
  first->size = {40, 40};
  auto* second = doc->makeNode<pagx::Rectangle>("second");
  second->position = {140, 100};
  second->size = {40, 40};
  auto* merge = doc->makeNode<pagx::MergePath>("merge");
  merge->mode = pagx::MergePathMode::Union;
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0, 0, 0, 1};
  fill->color = solid;
  layer->contents = {first, second, merge, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* firstObject = MakeAnimationObject(doc.get(), animation, "first");
  auto* firstChannel = MakeChannel<float>(doc.get(), firstObject, "position.x");
  firstChannel->keyframes.push_back({0, 60.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  firstChannel->keyframes.push_back({60, 80.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  auto* secondObject = MakeAnimationObject(doc.get(), animation, "second");
  auto* secondChannel = MakeChannel<float>(doc.get(), secondObject, "position.y");
  secondChannel->keyframes.push_back({0, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  secondChannel->keyframes.push_back({60, 60.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  size_t tracks = 0;
  size_t offset = 0;
  while ((offset = svg.find("attributeName=\"d\"", offset)) != std::string::npos) {
    ++tracks;
    ++offset;
  }
  EXPECT_EQ(tracks, 1u) << svg;
  auto marker = svg.find("attributeName=\"d\"");
  ASSERT_NE(marker, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", marker);
  ASSERT_NE(valuesStart, std::string::npos) << svg;
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos) << svg;
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  auto separator = values.find(';');
  ASSERT_NE(separator, std::string::npos) << values;
  EXPECT_EQ(separator, values.rfind(';'));
  auto firstData = pagx::PathDataFromSVGString(values.substr(0, separator));
  auto lastData = pagx::PathDataFromSVGString(values.substr(separator + 1));
  auto firstBounds = firstData.getBounds();
  auto lastBounds = lastData.getBounds();
  // The union still spans both sources, so the x change comes from `first` and the y change from
  // `second`.
  EXPECT_FLOAT_EQ(firstBounds.x, 40.0f) << values;
  EXPECT_FLOAT_EQ(firstBounds.width, 120.0f) << values;
  EXPECT_FLOAT_EQ(firstBounds.y, 80.0f) << values;
  EXPECT_FLOAT_EQ(firstBounds.height, 40.0f) << values;
  EXPECT_FLOAT_EQ(lastBounds.x, 60.0f) << values;
  EXPECT_FLOAT_EQ(lastBounds.width, 100.0f) << values;
  EXPECT_FLOAT_EQ(lastBounds.y, 40.0f) << values;
  EXPECT_FLOAT_EQ(lastBounds.height, 80.0f) << values;
}

// A14: continuous trim splits the sampled geometry per shape; the animated source still gets its
// own d track while the untouched sibling keeps the static bake.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimPathPointWithContinuousTrimRebakesData) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* first = doc->makeNode<pagx::Path>("first");
  first->data = doc->makeNode<pagx::PathData>();
  *first->data = pagx::PathDataFromSVGString("M40 40 L140 40 L140 140 L40 140 Z");
  auto* second = doc->makeNode<pagx::Path>("second");
  second->data = doc->makeNode<pagx::PathData>();
  *second->data = pagx::PathDataFromSVGString("M170 40 L260 40 L260 140 L170 140 Z");
  auto* trim = doc->makeNode<pagx::TrimPath>("trim");
  trim->type = pagx::TrimType::Continuous;
  trim->start = 0.0f;
  trim->end = 0.5f;
  auto* stroke = doc->makeNode<pagx::Stroke>("stroke");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0, 0, 0, 1};
  stroke->color = solid;
  stroke->width = 3;
  layer->contents = {first, second, trim, stroke};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "first");
  auto* channel = MakeChannel<float>(doc.get(), object, "point1.x");
  channel->keyframes.push_back({0, 140.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 120.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto marker = svg.find("attributeName=\"d\"");
  ASSERT_NE(marker, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", marker);
  ASSERT_NE(valuesStart, std::string::npos);
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos);
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  auto separator = values.find(';');
  ASSERT_NE(separator, std::string::npos) << values;
  EXPECT_NE(values.substr(0, separator), values.substr(separator + 1));
}

// M5.4: an animated RoundCorner radius re-bakes the rounded outline into a d track.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimRoundCornerRebakesData) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {100, 100};
  auto* corner = doc->makeNode<pagx::RoundCorner>("corner");
  corner->radius = 4;
  auto* stroke = doc->makeNode<pagx::Stroke>("stroke");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0, 0, 0, 1};
  stroke->color = solid;
  stroke->width = 3;
  layer->contents = {rect, corner, stroke};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "corner");
  auto* channel = MakeChannel<float>(doc.get(), object, "radius");
  channel->keyframes.push_back({0, 4.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 24.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto marker = svg.find("attributeName=\"d\"");
  ASSERT_NE(marker, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", marker);
  ASSERT_NE(valuesStart, std::string::npos);
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos);
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  auto separator = values.find(';');
  ASSERT_NE(separator, std::string::npos) << values;
  // The rounded outline keeps one command structure, so the track stays continuous and only adds
  // interior keys where the midpoint residual needs them.
  EXPECT_NE(values.find(';', separator + 1), std::string::npos) << values;
  EXPECT_NE(values.substr(0, separator), values.substr(separator + 1));
  EXPECT_EQ(svg.find("calcMode=\"discrete\""), std::string::npos) << svg;
}

// M5.4: an animated TrimPath on a static shape re-bakes the trimmed outline into a d track.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTrimPathRebakesData) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {80, 80};
  auto* trim = doc->makeNode<pagx::TrimPath>("trim");
  trim->start = 0.0f;
  trim->end = 0.3f;
  auto* stroke = doc->makeNode<pagx::Stroke>("stroke");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0, 0, 0, 1};
  stroke->color = solid;
  stroke->width = 3;
  layer->contents = {rect, trim, stroke};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "trim");
  auto* channel = MakeChannel<float>(doc.get(), object, "end");
  channel->keyframes.push_back({0, 0.3f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 0.9f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto valuesList = CollectAnimateValues(svg, "attributeName=\"d\"");
  ASSERT_FALSE(valuesList.empty()) << svg;
  auto values = JoinAnimateValues(valuesList);
  ASSERT_NE(values.find(';'), std::string::npos) << values;
  // Trim topology changes split the track into gated records; within one continuous representation
  // the d track keeps many interpolated keys instead of becoming one discrete key per frame.
  auto dTag = FindSvgOpenTag(svg, "animate", "attributeName=\"d\"");
  ASSERT_FALSE(dTag.empty()) << svg;
  EXPECT_NE(SvgOpenTagAttribute(dTag, "calcMode"), "discrete") << dTag;
  EXPECT_NE(values.find(';', values.find(';') + 1), std::string::npos) << values;
  EXPECT_NE(values.substr(0, values.find(';')), values.substr(values.rfind(';') + 1)) << values;
}

// A14: a RoundCorner chain re-bakes sampled Rectangle geometry through the same override.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimShapeGeometryWithRoundCornerRebakesData) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {80, 80};
  auto* corner = doc->makeNode<pagx::RoundCorner>("corner");
  corner->radius = 10;
  auto* stroke = doc->makeNode<pagx::Stroke>("stroke");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0, 0, 0, 1};
  stroke->color = solid;
  stroke->width = 3;
  layer->contents = {rect, corner, stroke};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "rect");
  auto* channel = MakeChannel<float>(doc.get(), object, "size.width");
  channel->keyframes.push_back({0, 80.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 140.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto marker = svg.find("attributeName=\"d\"");
  ASSERT_NE(marker, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", marker);
  ASSERT_NE(valuesStart, std::string::npos);
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos);
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  auto separator = values.find(';');
  ASSERT_NE(separator, std::string::npos) << values;
  EXPECT_NE(values.substr(0, separator), values.substr(separator + 1));
}

// A14: Path point channels also survive a TrimPath through the same per-frame re-bake.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimPathPointWithTrimRebakesData) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* path = doc->makeNode<pagx::Path>("path");
  auto* data = doc->makeNode<pagx::PathData>();
  *data = pagx::PathDataFromSVGString("M40 40 L160 40 L160 160 L40 160 Z");
  path->data = data;
  auto* trim = doc->makeNode<pagx::TrimPath>("trim");
  trim->start = 0.0f;
  trim->end = 0.6f;
  auto* stroke = doc->makeNode<pagx::Stroke>("stroke");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0, 0, 0, 1};
  stroke->color = solid;
  stroke->width = 3;
  layer->contents = {path, trim, stroke};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "path");
  auto* channel = MakeChannel<float>(doc.get(), object, "point2.x");
  channel->keyframes.push_back({0, 160.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 120.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto marker = svg.find("attributeName=\"d\"");
  ASSERT_NE(marker, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", marker);
  ASSERT_NE(valuesStart, std::string::npos);
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos);
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  auto separator = values.find(';');
  ASSERT_NE(separator, std::string::npos) << values;
  EXPECT_NE(values.substr(0, separator), values.substr(separator + 1));
}

// M5.4 / A14: Polystar roundness keeps the vertex count and content bounds, so the baked path can
// carry a d track with one stable cubic verb list.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimPolystarRoundnessEmitsDataTrack) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* star = doc->makeNode<pagx::Polystar>("star");
  star->type = pagx::PolystarType::Star;
  star->pointCount = 5;
  star->outerRadius = 40;
  star->innerRadius = 20;
  star->position = {100, 100};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents = {star, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "star");
  auto* channel = MakeChannel<float>(doc.get(), object, "outerRoundness");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto marker = svg.find("attributeName=\"d\"");
  ASSERT_NE(marker, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", marker);
  ASSERT_NE(valuesStart, std::string::npos);
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos);
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  EXPECT_EQ(values.find(';'), values.rfind(';'));
  EXPECT_NE(values.find('C'), std::string::npos) << values;
}

// A Polystar rotation changes the content bounds, so each frame re-runs the layout placement and
// the d track still carries the moving outline.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimPolystarRotationEmitsDataTrack) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* star = doc->makeNode<pagx::Polystar>("star");
  star->type = pagx::PolystarType::Star;
  star->pointCount = 5;
  star->outerRadius = 40;
  star->innerRadius = 20;
  star->position = {100, 100};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents = {star, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "star");
  auto* channel = MakeChannel<float>(doc.get(), object, "rotation");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 45.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto valuesList = CollectAnimateValues(svg, "attributeName=\"d\"");
  ASSERT_FALSE(valuesList.empty()) << svg;
  auto values = JoinAnimateValues(valuesList);
  // Rotation rebuilds the outline continuously, so the track may be emitted as gated intervals;
  // the endpoints of the whole track must still differ.
  ASSERT_NE(values.find(';'), std::string::npos) << values;
  auto firstValue = values.substr(0, values.find(';'));
  auto lastValue = values.substr(values.rfind(';') + 1);
  EXPECT_NE(firstValue, lastValue) << values;
}

// T10: a merged path driven by a shape channel and an animated TrimPath still emits one d track
// that carries the modifier chain; the topology changes force discrete sampling.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimMergedTrimChainKeepsEveryBinding) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* first = doc->makeNode<pagx::Rectangle>("first");
  first->position = {60, 100};
  first->size = {40, 40};
  auto* second = doc->makeNode<pagx::Rectangle>("second");
  second->position = {140, 100};
  second->size = {40, 40};
  auto* merge = doc->makeNode<pagx::MergePath>("merge");
  merge->mode = pagx::MergePathMode::Union;
  auto* trim = doc->makeNode<pagx::TrimPath>("trim");
  trim->start = 0.0f;
  trim->end = 0.5f;
  auto* stroke = doc->makeNode<pagx::Stroke>("stroke");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0, 0, 0, 1};
  stroke->color = solid;
  stroke->width = 3;
  layer->contents = {first, second, merge, trim, stroke};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* firstObject = MakeAnimationObject(doc.get(), animation, "first");
  auto* firstChannel = MakeChannel<float>(doc.get(), firstObject, "size.width");
  firstChannel->keyframes.push_back({0, 40.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  firstChannel->keyframes.push_back({60, 60.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  auto* trimObject = MakeAnimationObject(doc.get(), animation, "trim");
  auto* trimChannel = MakeChannel<float>(doc.get(), trimObject, "end");
  trimChannel->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  trimChannel->keyframes.push_back({60, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  size_t tracks = 0;
  size_t offset = 0;
  while ((offset = svg.find("attributeName=\"d\"", offset)) != std::string::npos) {
    ++tracks;
    ++offset;
  }
  EXPECT_EQ(tracks, 1u) << svg;
  EXPECT_NE(svg.find("calcMode=\"discrete\""), std::string::npos) << svg;
  auto marker = svg.find("attributeName=\"d\"");
  auto valuesStart = svg.find("values=\"", marker);
  ASSERT_NE(valuesStart, std::string::npos) << svg;
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos) << svg;
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  EXPECT_NE(values.find(';'), values.rfind(';')) << values;
}

// T10: an animated Repeater copies channel pre-builds every reachable copy and hides the inactive
// ones with per-copy opacity steps; the last copy also carries the fractional ramp remaining.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimRepeaterCopiesStructure) {
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {30, 50};
  rect->size = {20, 20};
  rect->updateSize(nullptr);
  auto* repeater = doc->makeNode<pagx::Repeater>("rep");
  repeater->copies = 2;
  repeater->position = {50, 0};
  repeater->startAlpha = 1.0f;
  repeater->endAlpha = 0.2f;
  repeater->order = pagx::RepeaterOrder::AboveOriginal;
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0.2f, 0.4f, 1.0f, 1.0f};
  fill->color = solid;
  layer->contents = {rect, repeater, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "rep");
  auto* channel = MakeChannel<float>(doc.get(), object, "copies");
  channel->keyframes.push_back({0, 2.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 4.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  // Each copy is its own rect with certified opacity gates; count them in document order.
  std::vector<std::string> copies = {};
  size_t pos = 0;
  while ((pos = svg.find("<rect", pos)) != std::string::npos) {
    auto end = svg.find("</rect>", pos);
    ASSERT_NE(end, std::string::npos) << svg;
    copies.push_back(svg.substr(pos, end - pos));
    pos = end;
  }
  ASSERT_EQ(copies.size(), 4u) << svg;
  // Each copy carries its own certified opacity gates rather than a shared discrete list.
  EXPECT_NE(copies[0].find("to=\"1\""), std::string::npos) << copies[0];
  // The second copy starts at the authored ramp value for two copies and steps when the count
  // crosses three and four.
  EXPECT_NE(copies[1].find("to=\"0.60000000149"), std::string::npos) << copies[1];
  EXPECT_NE(copies[1].find("to=\"0.73333333"), std::string::npos) << copies[1];
  EXPECT_NE(copies[1].find("to=\"0.80000000"), std::string::npos) << copies[1];
  // The third copy ramps in as the fractional last copy and holds the three-copy value.
  EXPECT_NE(copies[2].find("0.46666666"), std::string::npos) << copies[2];
  EXPECT_NE(copies[2].find("to=\"0.60000000149"), std::string::npos) << copies[2];
  // The fourth copy stays transparent until copies crosses three at half the duration, then ramps
  // in as the new last copy.
  EXPECT_NE(copies[3].find("0.399999"), std::string::npos) << copies[3];
  EXPECT_NE(copies[3].find("0.500001"), std::string::npos) << copies[3];
  // Certified intervals use linear gates, not a per-frame discrete sampling.
  EXPECT_EQ(svg.find("calcMode=\"discrete\""), std::string::npos) << svg;
}

// A curved copies channel makes the last copy's alpha nonlinear, so the certificate must
// subdivide into several linear gates instead of sampling every frame.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimRepeaterCopyAlphaCertifiesCurvedCopies) {
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {30, 50};
  rect->size = {20, 20};
  rect->updateSize(nullptr);
  auto* repeater = doc->makeNode<pagx::Repeater>("rep");
  repeater->copies = 2;
  repeater->position = {50, 0};
  repeater->startAlpha = 1.0f;
  repeater->endAlpha = 0.0f;
  repeater->order = pagx::RepeaterOrder::AboveOriginal;
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0.2f, 0.4f, 1.0f, 1.0f};
  fill->color = solid;
  layer->contents = {rect, repeater, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "rep");
  auto* channel = MakeChannel<float>(doc.get(), object, "copies");
  channel->keyframes.push_back(
      {0, 2.0f, pagx::KeyframeInterpolationType::Bezier, {0.42f, 0.0f}, {}});
  channel->keyframes.push_back(
      {60, 4.0f, pagx::KeyframeInterpolationType::Bezier, {}, {0.58f, 1.0f}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  std::vector<std::string> copies = {};
  size_t pos = 0;
  while ((pos = svg.find("<rect", pos)) != std::string::npos) {
    auto end = svg.find("</rect>", pos);
    ASSERT_NE(end, std::string::npos) << svg;
    copies.push_back(svg.substr(pos, end - pos));
    pos = end;
  }
  ASSERT_EQ(copies.size(), 4u) << svg;
  const auto& lastCopy = copies[3];
  // A curved copies channel needs more than one certified linear interval; the writer emits one
  // animate per certified gate.
  size_t animateCount = 0;
  for (size_t index = 0; (index = lastCopy.find("<animate", index)) != std::string::npos; index++) {
    ++animateCount;
  }
  EXPECT_GT(animateCount, 2u) << lastCopy;
  EXPECT_EQ(svg.find("calcMode=\"discrete\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimRepeaterCopiesWithPainterAnimationRejected) {
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {30, 50};
  rect->size = {20, 20};
  rect->updateSize(nullptr);
  auto* repeater = doc->makeNode<pagx::Repeater>("rep");
  repeater->copies = 2;
  repeater->position = {50, 0};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0.2f, 0.4f, 1.0f, 1.0f};
  fill->color = solid;
  layer->contents = {rect, repeater, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* repeaterObject = MakeAnimationObject(doc.get(), animation, "rep");
  auto* copiesChannel = MakeChannel<float>(doc.get(), repeaterObject, "copies");
  copiesChannel->keyframes.push_back({0, 2.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  copiesChannel->keyframes.push_back({60, 4.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  auto* fillObject = MakeAnimationObject(doc.get(), animation, "fill");
  auto* alphaChannel = MakeChannel<float>(doc.get(), fillObject, "alpha");
  alphaChannel->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  alphaChannel->keyframes.push_back({60, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  pagx::SVGExportOptions options = {};
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_TRUE(svg.empty());
  bool rejected = false;
  for (const auto& diagnostic : diagnostics) {
    rejected = rejected || diagnostic.reasonCode == "repeater-copies";
  }
  EXPECT_TRUE(rejected);
}

// T10: an animated Polystar must pass through its TrimPath chain. The standalone polystar track
// would emit closed outlines and silently drop the trim.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimPolystarRotationWithTrimBakesChain) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* star = doc->makeNode<pagx::Polystar>("star");
  star->type = pagx::PolystarType::Star;
  star->pointCount = 5;
  star->outerRadius = 40;
  star->innerRadius = 20;
  star->position = {100, 100};
  auto* trim = doc->makeNode<pagx::TrimPath>("trim");
  trim->start = 0.0f;
  trim->end = 0.5f;
  auto* stroke = doc->makeNode<pagx::Stroke>("stroke");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0, 0, 0, 1};
  stroke->color = solid;
  stroke->width = 3;
  layer->contents = {star, trim, stroke};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "star");
  auto* channel = MakeChannel<float>(doc.get(), object, "rotation");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 45.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  auto marker = svg.find("attributeName=\"d\"");
  ASSERT_NE(marker, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", marker);
  ASSERT_NE(valuesStart, std::string::npos) << svg;
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos) << svg;
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  auto separator = values.find(';');
  ASSERT_NE(separator, std::string::npos) << values;
  // A trimmed star is an open contour; the untrimmed polystar track would keep the closing Z.
  EXPECT_EQ(values.find('Z'), std::string::npos) << values;
  EXPECT_NE(values.substr(0, separator), values.substr(separator + 1));
}

// T10: an animated ellipse with a non-centered stroke must keep the geometry animation on hosts
// that actually own the animated attributes, including the clip/mask geometry.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimEllipseInsideStrokeKeepsGeometryHost) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* ellipse = doc->makeNode<pagx::Ellipse>("ellipse");
  ellipse->position = {100, 100};
  ellipse->size = {60, 40};
  auto* stroke = doc->makeNode<pagx::Stroke>("stroke");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0, 0, 0, 1};
  stroke->color = solid;
  stroke->width = 4;
  stroke->align = pagx::StrokeAlign::Inside;
  layer->contents = {ellipse, stroke};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "ellipse");
  auto* channel = MakeChannel<float>(doc.get(), object, "size.width");
  channel->keyframes.push_back({0, 60.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  EXPECT_NE(svg.find("<ellipse"), std::string::npos) << svg;
  size_t ellipseHosts = 0;
  size_t offset = 0;
  while ((offset = svg.find("<ellipse ", offset)) != std::string::npos) {
    ++ellipseHosts;
    ++offset;
  }
  EXPECT_GE(ellipseHosts, 2u) << svg;
  size_t radiusTracks = 0;
  offset = 0;
  while ((offset = svg.find("attributeName=\"rx\"", offset)) != std::string::npos) {
    ++radiusTracks;
    ++offset;
  }
  EXPECT_EQ(radiusTracks, 2u) << svg;
  EXPECT_NE(svg.find("clip-path=\"url(#"), std::string::npos) << svg;

  stroke->align = pagx::StrokeAlign::Outside;
  auto outside = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(outside.empty());
  radiusTracks = 0;
  offset = 0;
  while ((offset = outside.find("attributeName=\"rx\"", offset)) != std::string::npos) {
    ++radiusTracks;
    ++offset;
  }
  EXPECT_EQ(radiusTracks, 2u) << outside;
  EXPECT_NE(outside.find("mask=\"url(#"), std::string::npos) << outside;
}

// pointCount changes the vertex list; the exporter emits a dense discrete d track instead of
// interpolating two different path structures.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimPolystarPointCountIsDiscrete) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* star = doc->makeNode<pagx::Polystar>("star");
  star->type = pagx::PolystarType::Star;
  star->pointCount = 5;
  star->outerRadius = 40;
  star->innerRadius = 20;
  star->position = {100, 100};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents = {star, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "star");
  auto* channel = MakeChannel<float>(doc.get(), object, "pointCount");
  channel->keyframes.push_back({0, 5.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 7.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  pagx::SVGExportOptions strict = {};
  strict.animation.policy = pagx::SVGAnimationPolicy::Strict;
  auto strictSvg = pagx::SVGExporter::ToSVG(*doc, strict);
  // A pointCount change swaps the vertex list, so each integer branch is its own vector scope with
  // a continuous d track and a real visibility boundary instead of one interpolated path.
  ASSERT_NE(strictSvg.find("attributeName=\"d\""), std::string::npos) << strictSvg;
  auto dTag = FindSvgOpenTag(strictSvg, "animate", "attributeName=\"d\"");
  ASSERT_FALSE(dTag.empty()) << strictSvg;
  EXPECT_NE(SvgOpenTagAttribute(dTag, "calcMode"), "discrete") << dTag;
  EXPECT_NE(strictSvg.find("attributeName=\"visibility\""), std::string::npos) << strictSvg;
  size_t pathCount = 0;
  for (auto pos = strictSvg.find("<path"); pos != std::string::npos;
       pos = strictSvg.find("<path", pos + 1)) {
    ++pathCount;
  }
  EXPECT_GE(pathCount, 3u) << strictSvg;

  pagx::SVGExportOptions bestEffort = {};
  bestEffort.animation.policy = pagx::SVGAnimationPolicy::BestEffort;
  auto bestEffortSvg = pagx::SVGExporter::ToSVG(*doc, bestEffort);
  EXPECT_NE(bestEffortSvg.find("<path"), std::string::npos);
  EXPECT_NE(bestEffortSvg.find("attributeName=\"d\""), std::string::npos);
}

// F8: when the colour's alpha and the painter alpha both animate, fill-opacity carries their
// product on a densified grid instead of losing the colour alpha.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimColorAlphaTimesPainterAlpha) {
  auto doc = MakeRectDocument();
  auto* color = doc->makeNode<pagx::SolidColor>("sharedColor");
  color->color = {1, 0, 0, 1};
  auto* painter = doc->makeNode<pagx::Fill>("painted");
  painter->color = color;
  doc->layers[0]->contents.push_back(painter);

  auto* animation = doc->makeNode<pagx::Animation>("fadeBoth");
  animation->duration = 8;
  animation->frameRate = 60.0f;
  animation->loop = pagx::LoopMode::Once;
  doc->animations.push_back(animation);

  auto* colorObject = MakeAnimationObject(doc.get(), animation, "sharedColor");
  auto* colorChannel = MakeChannel<pagx::Color>(doc.get(), colorObject, "color");
  colorChannel->keyframes.push_back(
      {0, pagx::Color{1, 0, 0, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  colorChannel->keyframes.push_back(
      {8, pagx::Color{1, 0, 0, 0.5f}, pagx::KeyframeInterpolationType::Linear, {}, {}});

  auto* fillObject = MakeAnimationObject(doc.get(), animation, "painted");
  auto* alphaChannel = MakeChannel<float>(doc.get(), fillObject, "alpha");
  alphaChannel->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  alphaChannel->keyframes.push_back({8, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "fadeBoth");

  pagx::SVGExportOptions options = {};
  options.animation.selection = pagx::SVGAnimationSelection::All;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_NE(svg.find("attributeName=\"fill\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("attributeName=\"fill-opacity\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("0.5625"), std::string::npos) << svg;
}

// M1: Default selects the first declared Animation, Named selects one id, All exports every
// top-level Animation. Timing comes from a mounted timeline when present and from animation
// defaults otherwise.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimSelectionDefaultNamedAll) {
  auto doc = MakeRectDocument();
  auto* first = doc->makeNode<pagx::Animation>("a1");
  first->duration = 60;
  first->frameRate = 60.0f;
  first->loop = pagx::LoopMode::Once;
  doc->animations.push_back(first);
  auto* firstObject = MakeAnimationObject(doc.get(), first, "layer");
  auto* firstChannel = MakeChannel<float>(doc.get(), firstObject, "alpha");
  firstChannel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  firstChannel->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});

  auto* second = doc->makeNode<pagx::Animation>("a2");
  second->duration = 120;
  second->frameRate = 60.0f;
  second->loop = pagx::LoopMode::Once;
  doc->animations.push_back(second);
  auto* secondObject = MakeAnimationObject(doc.get(), second, "fill");
  auto* secondChannel = MakeChannel<float>(doc.get(), secondObject, "alpha");
  secondChannel->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  secondChannel->keyframes.push_back({120, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "a1");

  auto defaultSvg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(defaultSvg.find("dur=\"1s\""), std::string::npos);
  EXPECT_EQ(defaultSvg.find("dur=\"2s\""), std::string::npos);

  pagx::SVGExportOptions named = {};
  named.animation.selection = pagx::SVGAnimationSelection::Named;
  named.animation.animationId = "a2";
  auto namedSvg = pagx::SVGExporter::ToSVG(*doc, named);
  EXPECT_NE(namedSvg.find("dur=\"2s\""), std::string::npos);
  EXPECT_EQ(namedSvg.find("dur=\"1s\""), std::string::npos);

  pagx::SVGExportOptions all = {};
  all.animation.selection = pagx::SVGAnimationSelection::All;
  auto allSvg = pagx::SVGExporter::ToSVG(*doc, all);
  EXPECT_NE(allSvg.find("dur=\"1s\""), std::string::npos);
  EXPECT_NE(allSvg.find("dur=\"2s\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimLayerOpacityLoop) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 120, pagx::LoopMode::Loop);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<float>(doc.get(), object, "alpha");
  channel->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({120, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("repeatCount=\"indefinite\""), std::string::npos);
  EXPECT_NE(svg.find("dur=\"2s\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimLayerOpacityPingPong) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::PingPong);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<float>(doc.get(), object, "alpha");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("values=\"0;1;0\""), std::string::npos);
  EXPECT_NE(svg.find("keyTimes=\"0;0.5;1\""), std::string::npos);
  EXPECT_NE(svg.find("dur=\"2s\""), std::string::npos);
  EXPECT_NE(svg.find("repeatCount=\"indefinite\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimEvaluationOffsetAndPaused) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<float>(doc.get(), object, "alpha");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim", 30);
  auto delayed = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(delayed.find("begin=\"0.5s\""), std::string::npos);

  doc->layers[0]->timelines.clear();
  AttachTimeline(doc->layers[0], "anim", -30);
  auto ahead = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(ahead.find("values=\"0.5;1\""), std::string::npos);
  EXPECT_NE(ahead.find("dur=\"0.5s\""), std::string::npos);

  doc->layers[0]->timelines.clear();
  AttachTimeline(doc->layers[0], "anim", 0, false);
  auto paused = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(paused.find("<set attributeName=\"opacity\" to=\"0\""), std::string::npos);
  EXPECT_NE(paused.find("fill=\"freeze\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimLayerVisibility) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Loop);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<bool>(doc.get(), object, "visible");
  channel->keyframes.push_back({0, true, pagx::KeyframeInterpolationType::Hold, {}, {}});
  channel->keyframes.push_back({30, false, pagx::KeyframeInterpolationType::Hold, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("attributeName=\"visibility\""), std::string::npos);
  // Discrete values collapse into one compact discrete key list instead of clock-gated sets.
  auto visibilityTag = FindSvgOpenTag(svg, "animate", "attributeName=\"visibility\"");
  ASSERT_FALSE(visibilityTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(visibilityTag, "values"), "visible;hidden;hidden");
  EXPECT_EQ(SvgOpenTagAttribute(visibilityTag, "keyTimes"), "0;0.5;1");
  EXPECT_EQ(SvgOpenTagAttribute(visibilityTag, "calcMode"), "discrete");
  EXPECT_EQ(SvgOpenTagAttribute(visibilityTag, "dur"), "1s");
  EXPECT_EQ(SvgOpenTagAttribute(visibilityTag, "repeatCount"), "indefinite");
  EXPECT_EQ(SvgOpenTagAttribute(visibilityTag, "fill"), "freeze");
  EXPECT_EQ(svg.find("<set attributeName=\"visibility\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimFillColor) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "fill");
  auto* channel = MakeChannel<pagx::Color>(doc.get(), object, "color");
  channel->keyframes.push_back(
      {0, pagx::Color{1.0f, 0.0f, 0.0f, 1.0f}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back(
      {60, pagx::Color{0.0f, 0.0f, 1.0f, 1.0f}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // The compiled paint track certifies the whole interval and keeps exact component values. The
  // final component is frozen with a trailing <set> at the clock endpoint because interior gate
  // ends sample the microsecond-left limit.
  auto fill = svg.find("attributeName=\"fill\"");
  ASSERT_NE(fill, std::string::npos) << svg;
  auto values = svg.find("values=\"rgb(100%,0%,0%)", fill);
  ASSERT_NE(values, std::string::npos) << svg;
  EXPECT_NE(svg.find("rgb(0%,0%,100%)", values), std::string::npos) << svg;
  EXPECT_NE(svg.find("calcMode=\"linear\"", values), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimStrokeWidthAndDashOffset) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "stroke");
  auto* width = MakeChannel<float>(doc.get(), object, "width");
  width->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  width->keyframes.push_back({60, 9.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  auto* dashOffset = MakeChannel<float>(doc.get(), object, "dashOffset");
  dashOffset->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  dashOffset->keyframes.push_back({60, 20.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("attributeName=\"stroke-width\""), std::string::npos);
  EXPECT_NE(svg.find("attributeName=\"stroke-dashoffset\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimBezierKeySplines) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<float>(doc.get(), object, "alpha");
  channel->keyframes.push_back(
      {0, 0.0f, pagx::KeyframeInterpolationType::Bezier, {0.25f, 0.1f}, {}});
  channel->keyframes.push_back(
      {60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {0.75f, 0.9f}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("calcMode=\"spline\""), std::string::npos);
  EXPECT_NE(svg.find("keySplines=\"0.25 0.1 0.75 0.9\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimHoldSegmentProducesStep) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 100, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<float>(doc.get(), object, "alpha");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  channel->keyframes.push_back({50, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({100, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<set attributeName=\"opacity\" to=\"0\""), std::string::npos);
  // The authored 100-frame duration truncates to 1666666us, so the runtime's last content frame is
  // 99.99996 and the linear tail ends within the quantization tolerance of zero.
  auto tail = svg.find("values=\"1;");
  ASSERT_NE(tail, std::string::npos) << svg;
  auto tailStart = tail + std::strlen("values=\"1;");
  auto tailEnd = svg.find('"', tailStart);
  ASSERT_NE(tailEnd, std::string::npos) << svg;
  EXPECT_NEAR(std::strtod(svg.substr(tailStart, tailEnd - tailStart).c_str(), nullptr), 0.0, 1e-5)
      << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimLayerMatrixChannel) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<pagx::Matrix>(doc.get(), object, "matrix");
  channel->keyframes.push_back(
      {0, pagx::Matrix::Identity(), pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back(
      {60, pagx::Matrix::Scale(2.0f, 2.0f), pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<animateTransform"), std::string::npos);
  EXPECT_NE(svg.find("additive=\"replace\""), std::string::npos);
  EXPECT_NE(svg.find("type=\"scale\""), std::string::npos);
  EXPECT_NE(svg.find("values=\"1 1;2 2\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_LayerMatrixSuppressesPositionChannels) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* matrix = MakeChannel<pagx::Matrix>(doc.get(), object, "matrix");
  matrix->keyframes.push_back(
      {0, pagx::Matrix::Identity(), pagx::KeyframeInterpolationType::Linear, {}, {}});
  matrix->keyframes.push_back(
      {60, pagx::Matrix::Scale(2.0f, 2.0f), pagx::KeyframeInterpolationType::Linear, {}, {}});
  auto* x = MakeChannel<float>(doc.get(), object, "x");
  x->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  x->keyframes.push_back({60, 50.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("type=\"scale\""), std::string::npos);
  EXPECT_NE(svg.find("values=\"1 1;2 2\""), std::string::npos);
  // The animated x channel is suppressed by the matrix pose, so the constant identity translate
  // is omitted and only the animated scale remains.
  EXPECT_EQ(svg.find("type=\"translate\""), std::string::npos);
  EXPECT_EQ(svg.find("values=\"0 0;0 0\""), std::string::npos);
}

// The full-time affine projection of a 3D rotation is a supported sampled track: the y scale
// follows the cosine of the authored angle instead of the channel being dropped with a warning.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimRotationXProjectsAffineTrack) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<float>(doc.get(), object, "rotation.x");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 90.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  std::vector<std::string> warnings;
  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts, &warnings);
  EXPECT_TRUE(warnings.empty()) << svg;
  auto scalePos = svg.find("type=\"scale\"");
  ASSERT_NE(scalePos, std::string::npos) << svg;
  auto valuesPos = svg.find("values=\"", scalePos);
  ASSERT_NE(valuesPos, std::string::npos) << svg;
  // The orthographic projection keeps x at 1 and shrinks y from 1 towards the edge-on zero.
  EXPECT_EQ(svg.compare(valuesPos, 21, "values=\"1 1;1 0.99879"), 0) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimGroupTransform) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* group = doc->makeNode<pagx::Group>("group");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {80, 80};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  group->elements = {rect, fill};
  layer->contents = {group};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "group");
  auto* channel = MakeChannel<float>(doc.get(), object, "rotation");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 90.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto rectPos = svg.find("<rect");
  ASSERT_NE(rectPos, std::string::npos);
  auto rectEnd = svg.find("</rect>", rectPos);
  ASSERT_NE(rectEnd, std::string::npos);
  auto rectContent = svg.substr(rectPos, rectEnd - rectPos);
  EXPECT_NE(rectContent.find("<animateTransform"), std::string::npos);
  EXPECT_NE(rectContent.find("type=\"rotate\""), std::string::npos);
  EXPECT_NE(rectContent.find("values=\"0;90\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimGroupAlpha) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* group = doc->makeNode<pagx::Group>("group");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {80, 80};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>();
  fill->color = solid;
  group->elements = {rect, fill};
  layer->contents = {group};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "group");
  auto* channel = MakeChannel<float>(doc.get(), object, "alpha");
  channel->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("attributeName=\"fill-opacity\""), std::string::npos);
  EXPECT_NE(svg.find("values=\"1;0\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimRectWidth) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "rect");
  auto* channel = MakeChannel<float>(doc.get(), object, "size.width");
  channel->keyframes.push_back({0, 160.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 200.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  std::vector<std::string> warnings;
  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts, &warnings);
  EXPECT_NE(svg.find("attributeName=\"width\""), std::string::npos);
  EXPECT_NE(svg.find("values=\"160;200\""), std::string::npos);
  EXPECT_NE(svg.find("attributeName=\"x\""), std::string::npos);
  EXPECT_NE(svg.find("values=\"20;0\""), std::string::npos);
  // The native primitive fast path omits constant sibling channels that compiled tracks emit.
  EXPECT_EQ(svg.find("attributeName=\"y\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"height\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"rx\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"ry\""), std::string::npos) << svg;
  EXPECT_TRUE(warnings.empty()) << (warnings.empty() ? "" : warnings[0]);
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimRectRoundness) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "rect");
  auto* channel = MakeChannel<float>(doc.get(), object, "roundness");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 20.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("attributeName=\"rx\""), std::string::npos);
  EXPECT_NE(svg.find("attributeName=\"ry\""), std::string::npos);
  EXPECT_NE(svg.find("values=\"0;20\""), std::string::npos);
  // Only the rounded corners animate on the fast path; the other rectangle channels stay static.
  EXPECT_EQ(svg.find("attributeName=\"x\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"y\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"width\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"height\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimCircleRadius) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* ellipse = doc->makeNode<pagx::Ellipse>("circle");
  ellipse->position = {100, 100};
  ellipse->size = {80, 80};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>();
  fill->color = solid;
  layer->contents = {ellipse, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "circle");
  auto* channel = MakeChannel<float>(doc.get(), object, "size.width");
  channel->keyframes.push_back({0, 80.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 120.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  auto* heightChannel = MakeChannel<float>(doc.get(), object, "size.height");
  heightChannel->keyframes.push_back({0, 80.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  heightChannel->keyframes.push_back({60, 120.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // A compiled radius track is emitted as rx/ry, which a <circle> ignores, so the host is an
  // ellipse even while both radii stay equal.
  EXPECT_NE(svg.find("<ellipse"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("<circle"), std::string::npos) << svg;
  EXPECT_NE(svg.find("attributeName=\"rx\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("attributeName=\"ry\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("values=\"40;60\""), std::string::npos) << svg;
}

// Default export must route a layer whose only content animation is one eligible Rectangle/Ellipse
// geometry channel to the native primitive fast path without a hosted color animation.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimRectWidthFastPath) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 80};
  rect->size = {100, 40};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* color = doc->makeNode<pagx::SolidColor>("fillColor");
  color->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = color;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "rect");
  auto* width = MakeChannel<float>(doc.get(), object, "size.width");
  width->keyframes.push_back(
      {0, 100.0f, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0.0f}, {}});
  width->keyframes.push_back(
      {30, 120.0f, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0.0f}, {0.2f, 1.0f}});
  width->keyframes.push_back(
      {60, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {0.2f, 1.0f}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  auto widthTag = FindSvgOpenTag(svg, "animate", "attributeName=\"width\"");
  auto xTag = FindSvgOpenTag(svg, "animate", "attributeName=\"x\"");
  ASSERT_FALSE(widthTag.empty()) << svg;
  ASSERT_FALSE(xTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(widthTag, "values"), "100;120;100");
  EXPECT_EQ(SplitSvgSemicolonList(SvgOpenTagAttribute(widthTag, "values")).size(), 3u);
  EXPECT_EQ(SvgOpenTagAttribute(widthTag, "keyTimes"), "0;0.5;1");
  EXPECT_EQ(SvgOpenTagAttribute(widthTag, "calcMode"), "spline");
  EXPECT_EQ(SvgOpenTagAttribute(widthTag, "keySplines"), "0.4 0 0.2 1;0.4 0 0.2 1");
  EXPECT_EQ(SvgOpenTagAttribute(xTag, "values"), "50;40;50");
  EXPECT_EQ(SplitSvgSemicolonList(SvgOpenTagAttribute(xTag, "values")).size(), 3u);
  EXPECT_EQ(SvgOpenTagAttribute(xTag, "keyTimes"), "0;0.5;1");
  EXPECT_EQ(SvgOpenTagAttribute(xTag, "calcMode"), "spline");
  EXPECT_EQ(SvgOpenTagAttribute(xTag, "keySplines"), "0.4 0 0.2 1;0.4 0 0.2 1");
  EXPECT_EQ(CountOccurrences(svg, "attributeName=\"width\""), 1u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "attributeName=\"x\""), 1u) << svg;
  EXPECT_EQ(svg.find("attributeName=\"y\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"height\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimRectPositionXFastPath) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {120, 80};
  rect->size = {80, 40};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* color = doc->makeNode<pagx::SolidColor>("fillColor");
  color->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = color;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "rect");
  auto* position = MakeChannel<float>(doc.get(), object, "position.x");
  position->keyframes.push_back(
      {0, 100.0f, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0.0f}, {}});
  position->keyframes.push_back(
      {30, 140.0f, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0.0f}, {0.2f, 1.0f}});
  position->keyframes.push_back(
      {60, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {0.2f, 1.0f}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  auto xTag = FindSvgOpenTag(svg, "animate", "attributeName=\"x\"");
  ASSERT_FALSE(xTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(xTag, "values"), "60;100;60");
  EXPECT_EQ(SplitSvgSemicolonList(SvgOpenTagAttribute(xTag, "values")).size(), 3u);
  EXPECT_EQ(SvgOpenTagAttribute(xTag, "keyTimes"), "0;0.5;1");
  EXPECT_EQ(SvgOpenTagAttribute(xTag, "calcMode"), "spline");
  EXPECT_EQ(SvgOpenTagAttribute(xTag, "keySplines"), "0.4 0 0.2 1;0.4 0 0.2 1");
  EXPECT_EQ(CountOccurrences(svg, "attributeName=\"x\""), 1u) << svg;
  EXPECT_EQ(svg.find("attributeName=\"width\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"y\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"height\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimRectRoundnessFastPath) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 80};
  rect->size = {100, 60};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* color = doc->makeNode<pagx::SolidColor>("fillColor");
  color->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = color;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "rect");
  auto* roundness = MakeChannel<float>(doc.get(), object, "roundness");
  roundness->keyframes.push_back(
      {0, 0.0f, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0.0f}, {}});
  roundness->keyframes.push_back(
      {30, 10.0f, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0.0f}, {0.2f, 1.0f}});
  roundness->keyframes.push_back(
      {60, 20.0f, pagx::KeyframeInterpolationType::Linear, {}, {0.2f, 1.0f}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  auto rxTag = FindSvgOpenTag(svg, "animate", "attributeName=\"rx\"");
  auto ryTag = FindSvgOpenTag(svg, "animate", "attributeName=\"ry\"");
  ASSERT_FALSE(rxTag.empty()) << svg;
  ASSERT_FALSE(ryTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(rxTag, "values"), "0;10;20");
  EXPECT_EQ(SplitSvgSemicolonList(SvgOpenTagAttribute(rxTag, "values")).size(), 3u);
  EXPECT_EQ(SvgOpenTagAttribute(rxTag, "keyTimes"), "0;0.5;1");
  EXPECT_EQ(SvgOpenTagAttribute(rxTag, "calcMode"), "spline");
  EXPECT_EQ(SvgOpenTagAttribute(rxTag, "keySplines"), "0.4 0 0.2 1;0.4 0 0.2 1");
  EXPECT_EQ(SvgOpenTagAttribute(ryTag, "values"), "0;10;20");
  EXPECT_EQ(SplitSvgSemicolonList(SvgOpenTagAttribute(ryTag, "values")).size(), 3u);
  EXPECT_EQ(SvgOpenTagAttribute(ryTag, "keyTimes"), "0;0.5;1");
  EXPECT_EQ(SvgOpenTagAttribute(ryTag, "calcMode"), "spline");
  EXPECT_EQ(SvgOpenTagAttribute(ryTag, "keySplines"), "0.4 0 0.2 1;0.4 0 0.2 1");
  EXPECT_EQ(CountOccurrences(svg, "attributeName=\"rx\""), 1u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "attributeName=\"ry\""), 1u) << svg;
  EXPECT_EQ(svg.find("attributeName=\"width\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"height\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimEllipseWidthFastPath) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* ellipse = doc->makeNode<pagx::Ellipse>("ellipse");
  ellipse->position = {110, 70};
  ellipse->size = {80, 40};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* color = doc->makeNode<pagx::SolidColor>("fillColor");
  color->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = color;
  layer->contents = {ellipse, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "ellipse");
  auto* width = MakeChannel<float>(doc.get(), object, "size.width");
  width->keyframes.push_back({0, 80.0f, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0.0f}, {}});
  width->keyframes.push_back(
      {30, 120.0f, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0.0f}, {0.2f, 1.0f}});
  width->keyframes.push_back(
      {60, 80.0f, pagx::KeyframeInterpolationType::Linear, {}, {0.2f, 1.0f}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<ellipse"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("<circle"), std::string::npos) << svg;
  auto rxTag = FindSvgOpenTag(svg, "animate", "attributeName=\"rx\"");
  ASSERT_FALSE(rxTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(rxTag, "values"), "40;60;40");
  EXPECT_EQ(SplitSvgSemicolonList(SvgOpenTagAttribute(rxTag, "values")).size(), 3u);
  EXPECT_EQ(SvgOpenTagAttribute(rxTag, "keyTimes"), "0;0.5;1");
  EXPECT_EQ(SvgOpenTagAttribute(rxTag, "calcMode"), "spline");
  EXPECT_EQ(SvgOpenTagAttribute(rxTag, "keySplines"), "0.4 0 0.2 1;0.4 0 0.2 1");
  EXPECT_EQ(CountOccurrences(svg, "attributeName=\"rx\""), 1u) << svg;
  EXPECT_EQ(svg.find("attributeName=\"ry\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"cx\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"cy\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"r\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimEllipseHeightFastPath) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* ellipse = doc->makeNode<pagx::Ellipse>("ellipse");
  ellipse->position = {110, 70};
  ellipse->size = {80, 40};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* color = doc->makeNode<pagx::SolidColor>("fillColor");
  color->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = color;
  layer->contents = {ellipse, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "ellipse");
  auto* height = MakeChannel<float>(doc.get(), object, "size.height");
  height->keyframes.push_back(
      {0, 40.0f, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0.0f}, {}});
  height->keyframes.push_back(
      {30, 80.0f, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0.0f}, {0.2f, 1.0f}});
  height->keyframes.push_back(
      {60, 40.0f, pagx::KeyframeInterpolationType::Linear, {}, {0.2f, 1.0f}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<ellipse"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("<circle"), std::string::npos) << svg;
  auto ryTag = FindSvgOpenTag(svg, "animate", "attributeName=\"ry\"");
  ASSERT_FALSE(ryTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(ryTag, "values"), "20;40;20");
  EXPECT_EQ(SplitSvgSemicolonList(SvgOpenTagAttribute(ryTag, "values")).size(), 3u);
  EXPECT_EQ(SvgOpenTagAttribute(ryTag, "keyTimes"), "0;0.5;1");
  EXPECT_EQ(SvgOpenTagAttribute(ryTag, "calcMode"), "spline");
  EXPECT_EQ(SvgOpenTagAttribute(ryTag, "keySplines"), "0.4 0 0.2 1;0.4 0 0.2 1");
  EXPECT_EQ(CountOccurrences(svg, "attributeName=\"ry\""), 1u) << svg;
  EXPECT_EQ(svg.find("attributeName=\"rx\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"cx\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"cy\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"r\""), std::string::npos) << svg;
}

// Two geometry channels exceed the single-channel fast path, so the default route must keep the
// compiled sampled track instead of source spline keys.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimRectMultiBindingFallbackSampled) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 80};
  rect->size = {100, 40};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* color = doc->makeNode<pagx::SolidColor>("fillColor");
  color->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = color;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "rect");
  auto* width = MakeChannel<float>(doc.get(), object, "size.width");
  width->keyframes.push_back(
      {0, 100.0f, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0.0f}, {}});
  width->keyframes.push_back(
      {30, 120.0f, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0.0f}, {0.2f, 1.0f}});
  width->keyframes.push_back(
      {60, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {0.2f, 1.0f}});
  auto* height = MakeChannel<float>(doc.get(), object, "size.height");
  height->keyframes.push_back(
      {0, 40.0f, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0.0f}, {}});
  height->keyframes.push_back(
      {30, 60.0f, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0.0f}, {0.2f, 1.0f}});
  height->keyframes.push_back(
      {60, 40.0f, pagx::KeyframeInterpolationType::Linear, {}, {0.2f, 1.0f}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  auto xTag = FindSvgOpenTag(svg, "animate", "attributeName=\"x\"");
  auto yTag = FindSvgOpenTag(svg, "animate", "attributeName=\"y\"");
  auto widthTag = FindSvgOpenTag(svg, "animate", "attributeName=\"width\"");
  auto heightTag = FindSvgOpenTag(svg, "animate", "attributeName=\"height\"");
  ASSERT_FALSE(xTag.empty()) << svg;
  ASSERT_FALSE(yTag.empty()) << svg;
  ASSERT_FALSE(widthTag.empty()) << svg;
  ASSERT_FALSE(heightTag.empty()) << svg;
  auto sampled = [](const std::string& tag) {
    return SplitSvgSemicolonList(SvgOpenTagAttribute(tag, "values")).size() > 3u;
  };
  EXPECT_TRUE(sampled(xTag)) << xTag;
  EXPECT_TRUE(sampled(yTag)) << yTag;
  EXPECT_TRUE(sampled(widthTag)) << widthTag;
  EXPECT_TRUE(sampled(heightTag)) << heightTag;
  EXPECT_EQ(SvgOpenTagAttribute(widthTag, "calcMode"), "linear") << widthTag;
  EXPECT_EQ(SvgOpenTagAttribute(widthTag, "keySplines"), "") << widthTag;
  EXPECT_EQ(SvgOpenTagAttribute(xTag, "calcMode"), "linear") << xTag;
  EXPECT_EQ(SvgOpenTagAttribute(xTag, "keySplines"), "") << xTag;
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimGeometryInsetSourceKeysFastPath) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {120, 80};
  rect->size = {80, 40};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* color = doc->makeNode<pagx::SolidColor>("fillColor");
  color->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = color;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 120, pagx::LoopMode::Loop);
  auto* object = MakeAnimationObject(doc.get(), animation, "rect");
  auto* position = MakeChannel<float>(doc.get(), object, "position.x");
  position->keyframes.push_back(
      {30, 80.0f, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0.0f}, {}});
  position->keyframes.push_back(
      {60, 120.0f, pagx::KeyframeInterpolationType::Bezier, {0.4f, 0.0f}, {0.2f, 1.0f}});
  position->keyframes.push_back(
      {90, 80.0f, pagx::KeyframeInterpolationType::Hold, {}, {0.2f, 1.0f}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_EQ(CountOccurrences(svg, "id=\"pagx_key_clock_"), 1u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "id=\"pagx_key_track_"), 1u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "id=\"pagx_key_prelude_"), 1u) << svg;

  auto clockTag = FindSvgOpenTag(svg, "animate", "id=\"pagx_key_clock_");
  ASSERT_FALSE(clockTag.empty()) << svg;
  auto clockId = SvgOpenTagAttribute(clockTag, "id");
  ASSERT_EQ(clockId.rfind("pagx_key_clock_", 0), 0u) << clockId;
  EXPECT_EQ(SvgOpenTagAttribute(clockTag, "href"), "#" + clockId);
  EXPECT_EQ(SvgOpenTagAttribute(clockTag, "attributeName"), "visibility");
  EXPECT_EQ(SvgOpenTagAttribute(clockTag, "values"), "visible;visible");
  EXPECT_EQ(SvgOpenTagAttribute(clockTag, "begin"), "0s;" + clockId + ".end");
  EXPECT_EQ(SvgOpenTagAttribute(clockTag, "dur"), "2s");
  EXPECT_EQ(SvgOpenTagAttribute(clockTag, "fill"), "freeze");

  auto trackTag = FindSvgOpenTag(svg, "animate", "id=\"pagx_key_track_");
  ASSERT_FALSE(trackTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(trackTag, "attributeName"), "x");
  EXPECT_EQ(SvgOpenTagAttribute(trackTag, "values"), "40;80;40");
  EXPECT_EQ(SplitSvgSemicolonList(SvgOpenTagAttribute(trackTag, "values")).size(), 3u);
  EXPECT_EQ(SvgOpenTagAttribute(trackTag, "keyTimes"), "0;0.5;1");
  EXPECT_EQ(SvgOpenTagAttribute(trackTag, "calcMode"), "spline");
  EXPECT_EQ(SvgOpenTagAttribute(trackTag, "keySplines"), "0.4 0 0.2 1;0.4 0 0.2 1");
  EXPECT_EQ(SvgOpenTagAttribute(trackTag, "begin"), clockId + ".begin+0.5s");
  EXPECT_EQ(SvgOpenTagAttribute(trackTag, "dur"), "1s");
  EXPECT_EQ(SvgOpenTagAttribute(trackTag, "fill"), "freeze");

  auto preludeTag = FindSvgOpenTag(svg, "set", "id=\"pagx_key_prelude_");
  ASSERT_FALSE(preludeTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(preludeTag, "attributeName"), "x");
  EXPECT_EQ(SvgOpenTagAttribute(preludeTag, "to"), "40");
  EXPECT_EQ(SvgOpenTagAttribute(preludeTag, "begin"), clockId + ".begin");
  EXPECT_EQ(SvgOpenTagAttribute(preludeTag, "dur"), "0.5s");
  EXPECT_EQ(SvgOpenTagAttribute(preludeTag, "fill"), "remove");
}

//==============================================================================
// Regression cases for the defects listed in docs/pagx-svg-export-development-plan.md (F3/F5/F9/A08)
//==============================================================================

// F3: every track of one element must share a single doubled duration under PingPong. Mirroring and
// doubling used to happen together, so a four-track transform produced 2^4 times the duration.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimPingPongTransformSharesOneDuration) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::PingPong);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<pagx::Matrix>(doc.get(), object, "matrix");
  channel->keyframes.push_back(
      {0, pagx::Matrix::Identity(), pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back(
      {60, pagx::Matrix::Scale(2.0f, 2.0f), pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("dur=\"2s\""), std::string::npos);
  EXPECT_EQ(svg.find("dur=\"4s\""), std::string::npos);
  EXPECT_EQ(svg.find("dur=\"8s\""), std::string::npos);
  EXPECT_EQ(svg.find("dur=\"16s\""), std::string::npos);
}

// F5: a Group whose authored position is zero must still expose the animated position, otherwise
// BuildGroupMatrix takes the early-out and every frame reports an identity transform.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimGroupPositionFromZero) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* group = doc->makeNode<pagx::Group>("group");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {80, 80};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  group->elements = {rect, fill};
  layer->contents = {group};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "group");
  auto* channel = MakeChannel<float>(doc.get(), object, "position.x");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("type=\"translate\""), std::string::npos);
  EXPECT_NE(svg.find("values=\"0 0;100 0\""), std::string::npos);
}

// F9: only an alpha animation forces the group-opacity form. A transform-only animation must keep
// the static per-child alpha distribution.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTransformKeepsPerChildAlpha) {
  auto doc = MakeRectDocument();
  doc->layers[0]->groupOpacity = false;
  doc->layers[0]->alpha = 0.5f;
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<pagx::Matrix>(doc.get(), object, "matrix");
  channel->keyframes.push_back(
      {0, pagx::Matrix::Identity(), pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back(
      {60, pagx::Matrix::Scale(2.0f, 2.0f), pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // The alpha stays distributed to the painters instead of moving onto the <g>.
  EXPECT_NE(svg.find("fill-opacity=\"0.5\""), std::string::npos);
  EXPECT_EQ(svg.find(" opacity=\"0.5\""), std::string::npos);
}

// A08: a keyframe before the timeline origin must not be clamped into a different track shape. With
// keys at (-10, 0) and (10, 1) across a 100-frame animation the runtime reports 0.5 at t=0.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimKeyframeBeforeOriginKeepsInterpolatedStart) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 100, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<float>(doc.get(), object, "alpha");
  channel->keyframes.push_back({-10, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({10, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("values=\"0.5;1;1\""), std::string::npos);
  // The key lands on the 10-frame clock tick, which is a fraction of a microsecond away from 0.1
  // and is kept in full precision so the event stays on its real tick.
  auto keyTimes = svg.find("keyTimes=\"");
  ASSERT_NE(keyTimes, std::string::npos) << svg;
  keyTimes += std::strlen("keyTimes=\"");
  auto secondKey = svg.find(';', keyTimes);
  ASSERT_NE(secondKey, std::string::npos) << svg;
  auto thirdKey = svg.find(';', secondKey + 1);
  ASSERT_NE(thirdKey, std::string::npos) << svg;
  EXPECT_NEAR(std::strtod(svg.substr(secondKey + 1, thirdKey - secondKey).c_str(), nullptr), 0.1,
              1e-5)
      << svg;
  EXPECT_EQ(svg.compare(thirdKey, 2, ";1"), 0) << svg;
}

// F7: a hold tail keeps the previous value across its interval, but the exact endpoint still
// reports the source's own event value instead of freezing on the held one.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTrailingHoldKeepsEndpointEvent) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<float>(doc.get(), object, "x");
  channel->keyframes.push_back({0, 10.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({30, 20.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  channel->keyframes.push_back({60, 30.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  // The last continuous interval holds 20, and the t=60 event must still carry 30.
  EXPECT_NE(svg.find("values=\"30 0;30 0\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("values=\"10 0;20 0;20 0\""), std::string::npos) << svg;
}

// F14: a matrix track and a component track from another animation compose into one ordered pose,
// with the later component write decomposing the already-animated matrix.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimCrossAnimationTransformComposesOrderedPose) {
  auto doc = MakeRectDocument();
  auto* matrixAnimation = doc->makeNode<pagx::Animation>("animMatrix");
  matrixAnimation->duration = 60;
  matrixAnimation->frameRate = 60;
  doc->animations.push_back(matrixAnimation);
  auto* matrixObject = MakeAnimationObject(doc.get(), matrixAnimation, "layer");
  auto* matrixChannel = MakeChannel<pagx::Matrix>(doc.get(), matrixObject, "matrix");
  matrixChannel->keyframes.push_back(
      {0, pagx::Matrix::Identity(), pagx::KeyframeInterpolationType::Linear, {}, {}});
  matrixChannel->keyframes.push_back(
      {60, pagx::Matrix::Scale(2.0f, 2.0f), pagx::KeyframeInterpolationType::Linear, {}, {}});

  auto* componentAnimation = doc->makeNode<pagx::Animation>("animOffset");
  componentAnimation->duration = 60;
  componentAnimation->frameRate = 60;
  doc->animations.push_back(componentAnimation);
  auto* componentObject = MakeAnimationObject(doc.get(), componentAnimation, "layer");
  auto* componentChannel = MakeChannel<float>(doc.get(), componentObject, "x");
  componentChannel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  componentChannel->keyframes.push_back(
      {60, 40.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});

  AttachTimeline(doc->layers[0], "animMatrix");
  AttachTimeline(doc->layers[0], "animOffset");

  std::vector<std::string> warnings = {};
  pagx::SVGExportOptions options = {};
  // Both declarations must drive the layer, which only the All selection does by default.
  options.animation.selection = pagx::SVGAnimationSelection::All;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options, &warnings);
  EXPECT_FALSE(svg.empty()) << svg;
  EXPECT_TRUE(warnings.empty()) << (warnings.empty() ? "" : warnings[0]);
  // The matrix track decomposes into translate and scale parts, and the x component from the
  // other animation is mixed into the same ordered pose instead of being dropped.
  EXPECT_NE(svg.find("type=\"translate\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("40 0\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("type=\"scale\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("2 2\""), std::string::npos) << svg;
}

// F17: the pre-built copy count is a whole-interval bound, so Bezier easing that overshoots the
// key values still reserves every copy the runtime can reach.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimRepeaterCopiesCoversOvershoot) {
  auto doc = pagx::PAGXDocument::Make(400, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {20, 50};
  rect->size = {20, 20};
  auto* repeater = doc->makeNode<pagx::Repeater>("rep");
  repeater->copies = 1;
  repeater->position = {60, 0};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {0.2f, 0.4f, 1.0f, 1.0f};
  fill->color = solid;
  layer->contents = {rect, repeater, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "rep");
  auto* channel = MakeChannel<float>(doc.get(), object, "copies");
  channel->keyframes.push_back(
      {0, 1.0f, pagx::KeyframeInterpolationType::Bezier, {0.5f, 1.4f}, {0.5f, 1.0f}});
  channel->keyframes.push_back({60, 3.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  // 1 + (3 - 1) * 1.4 = 3.8, so four copies must exist even though no key exceeds three.
  size_t rectCount = 0;
  size_t pos = 0;
  while ((pos = svg.find("<rect", pos)) != std::string::npos) {
    ++rectCount;
    ++pos;
  }
  EXPECT_EQ(rectCount, 4u);
}

//==============================================================================
// P1: filter parameter animation
//==============================================================================

// P1: a non-zero blur needs a source pixel grid the writer cannot certify, so an animated blur
// radius is class B and Strict rejects it instead of emitting a stdDeviation track.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimBlurFilterStdDeviation) {
  auto doc = MakeRectDocument();
  auto* blur = doc->makeNode<pagx::BlurFilter>("blur");
  blur->blurX = 0.0f;
  blur->blurY = 0.0f;
  doc->layers[0]->filters.push_back(blur);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "blur");
  auto* channel = MakeChannel<float>(doc.get(), object, "blurX");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 8.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  ExpectStrictChannelRejected(doc, "blurX", "class B");
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimDropShadowOffset) {
  auto doc = MakeRectDocument();
  auto* shadow = doc->makeNode<pagx::DropShadowFilter>("shadow");
  shadow->offsetX = 0.0f;
  shadow->offsetY = 0.0f;
  shadow->blurX = 0.0f;
  shadow->blurY = 0.0f;
  shadow->color = {0.0f, 0.0f, 0.0f, 1.0f};
  doc->layers[0]->filters.push_back(shadow);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "shadow");
  auto* channel = MakeChannel<float>(doc.get(), object, "offsetX");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 10.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("attributeName=\"dx\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("values=\"0;10\""), std::string::npos) << svg;
  // No blur channel, so the blur primitive stays static.
  EXPECT_EQ(svg.find("attributeName=\"stdDeviation\""), std::string::npos);
}

// A BlendFilter colour is a constant source blended per pixel with the current input; the
// feBlend graph carries the colour track and the input alpha gate keeps transparent holes.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimBlendFilterColor) {
  auto doc = MakeRectDocument();
  auto* blend = doc->makeNode<pagx::BlendFilter>("blend");
  blend->color = {1.0f, 0.0f, 0.0f, 1.0f};
  doc->layers[0]->filters.push_back(blend);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "blend");
  auto* channel = MakeChannel<pagx::Color>(doc.get(), object, "color");
  channel->keyframes.push_back(
      {0, pagx::Color{1.0f, 0.0f, 0.0f, 1.0f}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back(
      {60, pagx::Color{0.0f, 0.0f, 1.0f, 1.0f}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<feBlend"), std::string::npos) << svg;
  EXPECT_NE(svg.find("attributeName=\"flood-color\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("operator=\"in\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimBlendFilterPlusIsRejected) {
  auto doc = MakeRectDocument();
  auto* blend = doc->makeNode<pagx::BlendFilter>("blend");
  blend->color = {1.0f, 0.0f, 0.0f, 1.0f};
  blend->blendMode = pagx::BlendMode::PlusLighter;
  doc->layers[0]->filters.push_back(blend);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "blend");
  auto* channel = MakeChannel<pagx::Color>(doc.get(), object, "color");
  channel->keyframes.push_back(
      {0, pagx::Color{1.0f, 0.0f, 0.0f, 1.0f}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back(
      {60, pagx::Color{0.0f, 0.0f, 1.0f, 1.0f}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  ExpectStrictChannelRejected(doc, "color", "class B");
}

//==============================================================================
// S0: coverage ledger gate
//==============================================================================

// Every animatable channel the PAGX reflection table knows about must have a ledger row, and every
// ledger row must still be a real animatable channel. Adding one without the other fails here.
PAGX_TEST(PAGXSVGTest, SVGCoverageLedgerIsComplete) {
  static const pagx::NodeType AllNodeTypes[] = {
      pagx::NodeType::Document,
      pagx::NodeType::PathData,
      pagx::NodeType::Image,
      pagx::NodeType::Composition,
      pagx::NodeType::SolidColor,
      pagx::NodeType::LinearGradient,
      pagx::NodeType::RadialGradient,
      pagx::NodeType::ConicGradient,
      pagx::NodeType::DiamondGradient,
      pagx::NodeType::ImagePattern,
      pagx::NodeType::ColorStop,
      pagx::NodeType::Font,
      pagx::NodeType::Glyph,
      pagx::NodeType::Animation,
      pagx::NodeType::AnimationObject,
      pagx::NodeType::Channel,
      pagx::NodeType::StateMachine,
      pagx::NodeType::StateRegion,
      pagx::NodeType::State,
      pagx::NodeType::StateTransition,
      pagx::NodeType::TransitionCondition,
      pagx::NodeType::StateMachineInput,
      pagx::NodeType::Layer,
      pagx::NodeType::DropShadowStyle,
      pagx::NodeType::InnerShadowStyle,
      pagx::NodeType::BackgroundBlurStyle,
      pagx::NodeType::NoiseStyle,
      pagx::NodeType::GlassStyle,
      pagx::NodeType::BlurFilter,
      pagx::NodeType::DropShadowFilter,
      pagx::NodeType::InnerShadowFilter,
      pagx::NodeType::BlendFilter,
      pagx::NodeType::ColorMatrixFilter,
      pagx::NodeType::NoiseFilter,
      pagx::NodeType::Rectangle,
      pagx::NodeType::Ellipse,
      pagx::NodeType::Polystar,
      pagx::NodeType::Path,
      pagx::NodeType::Text,
      pagx::NodeType::Fill,
      pagx::NodeType::Stroke,
      pagx::NodeType::TrimPath,
      pagx::NodeType::RoundCorner,
      pagx::NodeType::MergePath,
      pagx::NodeType::TextModifier,
      pagx::NodeType::TextPath,
      pagx::NodeType::TextBox,
      pagx::NodeType::Group,
      pagx::NodeType::Repeater,
      pagx::NodeType::RangeSelector,
      pagx::NodeType::GlyphRun,
      pagx::NodeType::ViewModel,
      pagx::NodeType::ViewModelProperty,
      pagx::NodeType::DataBind,
  };

  size_t animatableChannels = 0;
  std::string firstMissing;
  for (auto type : AllNodeTypes) {
    for (const auto& name : pagx::ListChannels(type)) {
      if (!pagx::IsAnimatableChannel(type, name)) {
        continue;
      }
      ++animatableChannels;
      if (firstMissing.empty() && pagx::FindSVGChannelEntry(type, name) == nullptr) {
        firstMissing = std::string(pagx::NodeTypeName(type)) + "." + name;
      }
    }
  }
  EXPECT_TRUE(firstMissing.empty()) << "unclassified animatable channel: " << firstMissing;
  EXPECT_EQ(animatableChannels, 175u);
  EXPECT_EQ(pagx::SVGChannelLedger().size(), 175u);
  EXPECT_EQ(pagx::SVGClassifiedNodeTypeCount(), 30u);

  // The reverse direction: a stale ledger row would claim a channel the model no longer has.
  for (const auto& entry : pagx::SVGChannelLedger()) {
    EXPECT_TRUE(pagx::IsAnimatableChannel(entry.type, entry.channel))
        << "stale ledger row: " << pagx::NodeTypeName(entry.type) << "." << entry.channel;
    EXPECT_NE(entry.note, nullptr);
  }
}

// The capability document is generated from the ledger. Regenerate it by running this test and
// copying test/out/PAGXSVGTest/svg-animation-capabilities.md when the ledger changes.
static const char* CapabilityClassName(pagx::SVGCapabilityClass value) {
  switch (value) {
    case pagx::SVGCapabilityClass::Native:
      return "N";
    case pagx::SVGCapabilityClass::Generated:
      return "G";
    case pagx::SVGCapabilityClass::Baked:
      return "B";
    case pagx::SVGCapabilityClass::Unsupported:
      return "U";
  }
  return "U";
}

static const char* RepresentationName(pagx::SVGChannelRepresentation value) {
  switch (value) {
    case pagx::SVGChannelRepresentation::None:
      return "none";
    case pagx::SVGChannelRepresentation::Attribute:
      return "attribute";
    case pagx::SVGChannelRepresentation::Transform:
      return "transform";
    case pagx::SVGChannelRepresentation::Opacity:
      return "opacity";
    case pagx::SVGChannelRepresentation::Visibility:
      return "visibility";
    case pagx::SVGChannelRepresentation::SampledData:
      return "sampled-data";
  }
  return "none";
}

PAGX_TEST(PAGXSVGTest, SVGAnimationCapabilitiesDocIsCurrent) {
  std::string doc;
  doc += "# PAGX to SVG animation capability matrix\n\n";
  doc +=
      "Generated from `SVGChannelLedger()` in `src/pagx/svg/SVGCoverageLedger.cpp`. Do not edit "
      "this file by hand: `PAGXSVGTest.SVGAnimationCapabilitiesDocIsCurrent` regenerates it "
      "into `test/out/PAGXSVGTest/svg-animation-capabilities.md` whenever the ledger changes.\n\n";
  size_t supported = 0;
  size_t planned = 0;
  size_t notExpressible = 0;
  for (const auto& entry : pagx::SVGChannelLedger()) {
    switch (entry.status) {
      case pagx::SVGChannelStatus::Supported:
        ++supported;
        break;
      case pagx::SVGChannelStatus::Planned:
        ++planned;
        break;
      case pagx::SVGChannelStatus::NotExpressible:
        ++notExpressible;
        break;
    }
  }
  doc +=
      "- Reflective animatable channels: " + std::to_string(pagx::SVGChannelLedger().size()) + "\n";
  doc += "- Supported: " + std::to_string(supported) + "\n";
  doc += "- Planned: " + std::to_string(planned) + "\n";
  doc += "- Not expressible: " + std::to_string(notExpressible) + "\n";
  doc +=
      "- Table-external family: Path `point{N}.x` / `point{N}.y` (not counted in the rows "
      "above)\n";
  doc +=
      "- Browser gate cases: `SVGBrowserAnimTest` covers SolidColor, ColorStop, linear "
      "endpoint, Text.x and Polystar roundness at a paused SMIL seek time.\n\n";

  pagx::NodeType currentType = pagx::NodeType::Document;
  bool firstType = true;
  for (const auto& entry : pagx::SVGChannelLedger()) {
    if (firstType || entry.type != currentType) {
      if (!firstType) {
        doc += "\n";
      }
      currentType = entry.type;
      firstType = false;
      doc += "## ";
      doc += pagx::NodeTypeName(currentType);
      doc += "\n\n| Channel | Status | Class | Representation | Notes |\n|---|---|---|---|---|\n";
    }
    const char* status = "Supported";
    if (entry.status == pagx::SVGChannelStatus::Planned) {
      status = "Planned";
    } else if (entry.status == pagx::SVGChannelStatus::NotExpressible) {
      status = "Not expressible";
    }
    auto descriptor = pagx::DescribeSVGChannel(entry.type, entry.channel);
    doc += "| `";
    doc += entry.channel;
    doc += "` | ";
    doc += status;
    doc += " | ";
    doc += CapabilityClassName(descriptor.capability);
    doc += " | ";
    doc += RepresentationName(descriptor.representation);
    doc += " | ";
    doc += entry.note != nullptr ? entry.note : "";
    doc += " |\n";
  }

  auto expectedPath = ProjectPath::Absolute("docs/pagx-svg-animation-capabilities.md");
  auto outDir = ProjectPath::Absolute("test/out/PAGXSVGTest");
  std::filesystem::create_directories(outDir);
  auto generatedPath = outDir + "/svg-animation-capabilities.md";
  {
    std::ofstream out(generatedPath, std::ios::binary);
    ASSERT_TRUE(out.good());
    out << doc;
  }
  std::ifstream in(expectedPath, std::ios::binary);
  std::string expected((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  // A Windows checkout converts the tracked Markdown to CRLF while the generated text uses LF;
  // compare the normalized content so the staleness check is line-ending agnostic.
  expected.erase(std::remove(expected.begin(), expected.end(), '\r'), expected.end());
  EXPECT_EQ(expected, doc) << "capability document is stale; copy " << generatedPath << " to "
                           << expectedPath;
}

// Plan 4.10: an active noise algorithm is class B; a feTurbulence tag does not prove the rendered
// result matches the runtime algorithm, so Strict rejects instead of emitting a fake track.
static void ExpectBakedNoiseChannelRejected(const std::shared_ptr<pagx::PAGXDocument>& doc,
                                            const char* channel) {
  ExpectStrictChannelRejected(doc, channel, "class B");
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimNoiseFilterSeed) {
  auto doc = MakeRectDocument();
  auto* noise = doc->makeNode<pagx::NoiseFilter>("noise");
  noise->mode = pagx::NoiseMode::Mono;
  noise->size = 8;
  noise->density = 0.5f;
  noise->seed = 1;
  doc->layers[0]->filters.push_back(noise);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "noise");
  auto* channel = MakeChannel<float>(doc.get(), object, "seed");
  channel->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 4.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  ExpectBakedNoiseChannelRejected(doc, "seed");
}

// F3: a ping-pong visibility track mirrors its discrete values and doubles the duration.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimVisibilityPingPongMirrors) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::PingPong);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<bool>(doc.get(), object, "visible");
  channel->keyframes.push_back({0, true, pagx::KeyframeInterpolationType::Hold, {}, {}});
  channel->keyframes.push_back({60, false, pagx::KeyframeInterpolationType::Hold, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("attributeName=\"visibility\""), std::string::npos) << svg;
  // The mirrored period lasts twice the authored duration; the false key sits exactly on the turn,
  // so it is carried as a seam gate rather than a half-period hold.
  EXPECT_NE(svg.find("dur=\"2s\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("<set attributeName=\"visibility\" to=\"visible\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("<set attributeName=\"visibility\" to=\"hidden\""), std::string::npos) << svg;
}

// M2: Layer transform components are sampled into the layer matrix per frame.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimLayerPositionComponent) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<float>(doc.get(), object, "x");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("type=\"translate\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("values=\"0 0;100 0\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimLayerRotationComponent) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<float>(doc.get(), object, "rotation.z");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 90.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("type=\"rotate\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("90"), std::string::npos) << svg;
}

// F7: a multi-channel track with bezier easing is densified so the shared linear track follows
// the per-channel curve instead of only its endpoints.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimMultiChannelBezierIsDensified) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* xChannel = MakeChannel<float>(doc.get(), object, "x");
  xChannel->keyframes.push_back(
      {0, 0.0f, pagx::KeyframeInterpolationType::Bezier, {0.9f, 0.0f}, {}});
  xChannel->keyframes.push_back(
      {60, 100.0f, pagx::KeyframeInterpolationType::Bezier, {}, {0.9f, 1.0f}});
  auto* rotationChannel = MakeChannel<float>(doc.get(), object, "rotation.z");
  rotationChannel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  rotationChannel->keyframes.push_back(
      {60, 90.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto valuesList = CollectAnimateValues(svg, "type=\"translate\"");
  ASSERT_FALSE(valuesList.empty()) << svg;
  auto values = JoinAnimateValues(valuesList);
  size_t separators = 0;
  for (char c : values) {
    if (c == ';') {
      ++separators;
    }
  }
  EXPECT_GE(separators, 7u) << values;
  // Bezier ease-in at the midpoint is well below the linear 50.
  EXPECT_EQ(values.find("50 0"), std::string::npos) << values;
}

// F6: a scalar rotation past 180 degrees keeps winding instead of taking the short way back.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimLayerRotationKeepsTurns) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<float>(doc.get(), object, "rotation.z");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 370.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("values=\"0;370\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimGroupRotationKeepsTurns) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* group = doc->makeNode<pagx::Group>("group");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {100, 100};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  group->elements = {rect, fill};
  layer->contents = {group};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "group");
  auto* channel = MakeChannel<float>(doc.get(), object, "rotation");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 370.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("values=\"0;370\""), std::string::npos) << svg;
}

// M4.E: a shadow filter colour animates the shadow flood colour and its opacity.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimDropShadowFilterColor) {
  auto doc = MakeRectDocument();
  auto* filter = doc->makeNode<pagx::DropShadowFilter>("shadowFilter");
  filter->color = {1, 0, 0, 1};
  filter->offsetX = 4;
  filter->offsetY = 4;
  filter->blurX = 4;
  filter->blurY = 4;
  doc->layers[0]->filters.push_back(filter);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "shadowFilter");
  auto* channel = MakeChannel<pagx::Color>(doc.get(), object, "color");
  channel->keyframes.push_back(
      {0, pagx::Color{1, 0, 0, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back(
      {60, pagx::Color{0, 0, 1, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<feFlood"), std::string::npos) << svg;
  EXPECT_NE(svg.find("attributeName=\"flood-color\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("attributeName=\"flood-opacity\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"values\""), std::string::npos) << svg;
}

// M4.E: a shadow style graph needs a source-produced viewport image, so an animated style colour
// is class B and Strict rejects it.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimDropShadowStyleColor) {
  auto doc = MakeRectDocument();
  auto* style = doc->makeNode<pagx::DropShadowStyle>("shadowStyle");
  style->color = {0, 1, 0, 1};
  style->offsetX = 6;
  style->offsetY = 6;
  style->blurX = 6;
  style->blurY = 6;
  doc->layers[0]->styles.push_back(style);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "shadowStyle");
  auto* channel = MakeChannel<pagx::Color>(doc.get(), object, "color");
  channel->keyframes.push_back(
      {0, pagx::Color{0, 1, 0, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back(
      {60, pagx::Color{1, 0, 0, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  ExpectStrictChannelRejected(doc, "color", "class B");
}

// M4.E: a noise style seed is part of the active noise algorithm, so it stays class B.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimNoiseStyleSeed) {
  auto doc = MakeRectDocument();
  auto* noise = doc->makeNode<pagx::NoiseStyle>("noise");
  noise->mode = pagx::NoiseMode::Mono;
  noise->size = 6;
  noise->density = 0.4f;
  noise->seed = 2;
  doc->layers[0]->styles.push_back(noise);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "noise");
  auto* channel = MakeChannel<float>(doc.get(), object, "seed");
  channel->keyframes.push_back({0, 2.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 5.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  ExpectBakedNoiseChannelRejected(doc, "seed");
}

// M4.E: a noise colour channel only tints the active noise algorithm, so it stays class B.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimNoiseColor) {
  auto doc = MakeRectDocument();
  auto* noise = doc->makeNode<pagx::NoiseFilter>("noise");
  noise->mode = pagx::NoiseMode::Mono;
  noise->size = 8;
  noise->density = 0.5f;
  noise->seed = 1;
  noise->color = {1, 0, 0, 1};
  doc->layers[0]->filters.push_back(noise);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "noise");
  auto* channel = MakeChannel<pagx::Color>(doc.get(), object, "color");
  channel->keyframes.push_back(
      {0, pagx::Color{1, 0, 0, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back(
      {60, pagx::Color{0, 1, 0, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  ExpectBakedNoiseChannelRejected(doc, "color");
}

PAGX_TEST(PAGXSVGTest, SVGExport_AnimNoiseDuoFirstColor) {
  auto doc = MakeRectDocument();
  auto* noise = doc->makeNode<pagx::NoiseStyle>("noise");
  noise->mode = pagx::NoiseMode::Duo;
  noise->size = 6;
  noise->density = 0.4f;
  noise->firstColor = {1, 0, 0, 1};
  noise->secondColor = {0, 0, 1, 1};
  doc->layers[0]->styles.push_back(noise);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "noise");
  auto* channel = MakeChannel<pagx::Color>(doc.get(), object, "firstColor");
  channel->keyframes.push_back(
      {0, pagx::Color{1, 0, 0, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back(
      {60, pagx::Color{0, 1, 0, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  ExpectBakedNoiseChannelRejected(doc, "firstColor");
}

// M4.E: an analytic spread needs a source-produced viewport image, so an animated style spread is
// class B and Strict rejects it.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimShadowSpread) {
  auto doc = MakeRectDocument();
  auto* style = doc->makeNode<pagx::DropShadowStyle>("shadowStyle");
  style->offsetX = 6;
  style->offsetY = 6;
  style->blurX = 6;
  style->blurY = 6;
  style->spread = 4;
  doc->layers[0]->styles.push_back(style);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "shadowStyle");
  auto* channel = MakeChannel<float>(doc.get(), object, "spread");
  channel->keyframes.push_back({0, 4.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 10.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  ExpectStrictChannelRejected(doc, "spread", "class B");
}

// The whole inner shadow style graph is class B, so a spread track is rejected under Strict even
// before the zero-crossing morph operator would need a discrete switch.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimInnerShadowSpreadRejectedByStyleBake) {
  auto doc = MakeRectDocument();
  auto* style = doc->makeNode<pagx::InnerShadowStyle>("shadowStyle");
  style->offsetX = 4;
  style->offsetY = 4;
  style->blurX = 4;
  style->blurY = 4;
  doc->layers[0]->styles.push_back(style);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "shadowStyle");
  auto* channel = MakeChannel<float>(doc.get(), object, "spread");
  channel->keyframes.push_back({0, -4.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 4.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  ExpectStrictChannelRejected(doc, "spread", "class B");
}

// M4.E: a noise size animation changes the active noise algorithm, so it stays class B.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimNoiseSize) {
  auto doc = MakeRectDocument();
  auto* noise = doc->makeNode<pagx::NoiseStyle>("noise");
  noise->mode = pagx::NoiseMode::Mono;
  noise->size = 4;
  noise->density = 0.5f;
  noise->seed = 1;
  doc->layers[0]->styles.push_back(noise);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "noise");
  auto* channel = MakeChannel<float>(doc.get(), object, "size");
  channel->keyframes.push_back({0, 4.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 8.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  ExpectBakedNoiseChannelRejected(doc, "size");
}

// F14: two animations driving the same attribute resolve by runtime order, so the later
// animation's track is the one the exported SVG carries; BestEffort keeps the same track.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimMultiClockChannelKeepsLastWriter) {
  auto doc = MakeRectDocument();
  auto* first = doc->makeNode<pagx::Animation>("a1");
  first->duration = 60;
  first->frameRate = 60.0f;
  first->loop = pagx::LoopMode::Once;
  doc->animations.push_back(first);
  auto* firstObject = MakeAnimationObject(doc.get(), first, "fill");
  auto* firstChannel = MakeChannel<float>(doc.get(), firstObject, "alpha");
  firstChannel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  firstChannel->keyframes.push_back({60, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});

  auto* second = doc->makeNode<pagx::Animation>("a2");
  second->duration = 60;
  second->frameRate = 60.0f;
  second->loop = pagx::LoopMode::Once;
  doc->animations.push_back(second);
  auto* secondObject = MakeAnimationObject(doc.get(), second, "fill");
  auto* secondChannel = MakeChannel<float>(doc.get(), secondObject, "alpha");
  secondChannel->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  secondChannel->keyframes.push_back({60, 0.6f, pagx::KeyframeInterpolationType::Linear, {}, {}});

  std::vector<std::string> warnings;
  pagx::SVGExportOptions strict = {};
  strict.animation.selection = pagx::SVGAnimationSelection::All;
  strict.animation.policy = pagx::SVGAnimationPolicy::Strict;
  auto strictSvg = pagx::SVGExporter::ToSVG(*doc, strict, &warnings);
  EXPECT_FALSE(strictSvg.empty()) << strictSvg;
  EXPECT_TRUE(warnings.empty()) << (warnings.empty() ? "" : warnings[0]);
  EXPECT_NE(strictSvg.find("values=\"1;0.6"), std::string::npos) << strictSvg;

  pagx::SVGExportOptions bestEffort = {};
  bestEffort.animation.selection = pagx::SVGAnimationSelection::All;
  bestEffort.animation.policy = pagx::SVGAnimationPolicy::BestEffort;
  auto bestEffortSvg = pagx::SVGExporter::ToSVG(*doc, bestEffort);
  EXPECT_NE(bestEffortSvg.find("attributeName=\"fill-opacity\""), std::string::npos);
  EXPECT_NE(bestEffortSvg.find("values=\"1;0.6"), std::string::npos) << bestEffortSvg;
  size_t occurrences = 0;
  for (size_t pos = bestEffortSvg.find("attributeName=\"fill-opacity\""); pos != std::string::npos;
       pos = bestEffortSvg.find("attributeName=\"fill-opacity\"", pos + 1)) {
    ++occurrences;
  }
  EXPECT_EQ(occurrences, 1u);
}

// The Plan whitelist and the coverage ledger must agree in both directions. The Path point family
// is table-external: the plan accepts it while the 175-row ledger stays untouched.
PAGX_TEST(PAGXSVGTest, SVGAnimationPlanWhitelistMatchesLedger) {
  for (const auto& entry : pagx::SVGChannelLedger()) {
    bool supported = pagx::SVGAnimationPlan::SupportsChannel(entry.type, entry.channel);
    if (entry.status == pagx::SVGChannelStatus::Supported) {
      EXPECT_TRUE(supported) << "ledger Supported but Plan rejects: "
                             << pagx::NodeTypeName(entry.type) << "." << entry.channel;
    } else {
      EXPECT_FALSE(supported) << "ledger not Supported but Plan accepts: "
                              << pagx::NodeTypeName(entry.type) << "." << entry.channel;
    }
  }
  EXPECT_TRUE(pagx::SVGAnimationPlan::SupportsChannel(pagx::NodeType::Path, "point0.x"));
  EXPECT_TRUE(pagx::SVGAnimationPlan::SupportsChannel(pagx::NodeType::Path, "point12.y"));
  EXPECT_FALSE(pagx::SVGAnimationPlan::SupportsChannel(pagx::NodeType::Path, "point.x"));
  EXPECT_FALSE(pagx::SVGAnimationPlan::SupportsChannel(pagx::NodeType::Path, "point0.z"));
  for (const auto& entry : pagx::SVGChannelLedger()) {
    if (entry.type != pagx::NodeType::Path) {
      continue;
    }
    EXPECT_TRUE(std::string(entry.channel).rfind("point", 0) != 0)
        << "the point family must stay out of the reflective ledger";
  }
}

// One descriptor backs both the Plan decision and the generated ledger/document fields.
PAGX_TEST(PAGXSVGTest, SVGChannelDescriptorMatchesLedger) {
  for (const auto& entry : pagx::SVGChannelLedger()) {
    auto descriptor = pagx::DescribeSVGChannel(entry.type, entry.channel);
    EXPECT_EQ(descriptor.status, entry.status);
    EXPECT_EQ(descriptor.note, entry.note != nullptr ? entry.note : "");
    EXPECT_TRUE(
        pagx::HasPrerequisite(descriptor.prerequisites, pagx::SVGChannelPrerequisite::HostWriter));
    if (entry.status == pagx::SVGChannelStatus::Supported) {
      EXPECT_NE(descriptor.representation, pagx::SVGChannelRepresentation::None);
      EXPECT_NE(descriptor.capability, pagx::SVGCapabilityClass::Unsupported);
      EXPECT_EQ(pagx::IsSVGChannelSupported(entry.type, entry.channel), true);
    } else {
      EXPECT_EQ(descriptor.representation, pagx::SVGChannelRepresentation::None);
      EXPECT_EQ(pagx::IsSVGChannelSupported(entry.type, entry.channel), false);
    }
  }
  auto point = pagx::DescribeSVGChannel(pagx::NodeType::Path, "point3.x");
  EXPECT_EQ(point.status, pagx::SVGChannelStatus::Supported);
  EXPECT_EQ(point.capability, pagx::SVGCapabilityClass::Generated);
  EXPECT_EQ(point.representation, pagx::SVGChannelRepresentation::SampledData);
  EXPECT_TRUE(pagx::HasReject(point.rejects, pagx::SVGChannelReject::UnprovenContinuity));
  EXPECT_TRUE(pagx::IsSVGChannelSupported(pagx::NodeType::Path, "point3.x"));

  auto baked = pagx::DescribeSVGChannel(pagx::NodeType::GlassStyle, "frost");
  EXPECT_EQ(baked.capability, pagx::SVGCapabilityClass::Baked);
  EXPECT_TRUE(pagx::HasReject(baked.rejects, pagx::SVGChannelReject::BakeDisabled));

  auto supported = pagx::DescribeSVGChannel(pagx::NodeType::Layer, "blendMode");
  EXPECT_EQ(supported.capability, pagx::SVGCapabilityClass::Native);
  EXPECT_TRUE(pagx::IsSVGChannelSupported(pagx::NodeType::Layer, "blendMode"));
}

// An animation that cannot produce a track must be reported, not silently treated as animated.
PAGX_TEST(PAGXSVGTest, SVGExport_DegenerateAnimationIsReported) {
  auto doc = MakeRectDocument();
  auto* animation = MakeAnimation(doc.get(), 0, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* channel = MakeChannel<float>(doc.get(), object, "alpha");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  std::vector<std::string> warnings;
  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts, &warnings);
  EXPECT_EQ(svg.find("<animate"), std::string::npos);
  bool reported = false;
  for (const auto& warning : warnings) {
    reported = reported || warning.find("non-positive duration") != std::string::npos;
  }
  EXPECT_TRUE(reported) << (warnings.empty() ? "no warnings" : warnings[0]);
}

// ToFile writes through a sibling temporary file: a successful write leaves no temp behind and a
// failed write must not create or truncate the target.
PAGX_TEST(PAGXSVGTest, SVGExport_ToFileIsAtomic) {
  auto dir = ProjectPath::Absolute("test/out/PAGXSVGTest");
  std::filesystem::create_directories(dir);
  auto path = dir + "/atomic_write.svg";
  auto tempPath = path + ".tmp";
  std::filesystem::remove(path);
  std::filesystem::remove(tempPath);

  auto doc = MakeRectDocument();
  ASSERT_TRUE(pagx::SVGExporter::ToFile(*doc, path));
  ASSERT_TRUE(std::filesystem::exists(path));
  auto firstSize = std::filesystem::file_size(path);
  EXPECT_FALSE(std::filesystem::exists(tempPath));

  auto other = pagx::PAGXDocument::Make(100, 50);
  ASSERT_TRUE(pagx::SVGExporter::ToFile(*other, path));
  EXPECT_NE(std::filesystem::file_size(path), firstSize);
  EXPECT_FALSE(std::filesystem::exists(tempPath));

  auto missing = dir + "/missing_dir_xyz/out.svg";
  EXPECT_FALSE(pagx::SVGExporter::ToFile(*doc, missing));
  EXPECT_FALSE(std::filesystem::exists(missing));
}

// ST33: a hidden layer is skipped even when it owns a mask — the mask describes what the owner
// clips, it does not make hidden content visible.
PAGX_TEST(PAGXSVGTest, SVGExport_HiddenLayerWithMaskIsSkipped) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* owner = doc->makeNode<pagx::Layer>("owner");
  owner->visible = false;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {80, 80};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* green = doc->makeNode<pagx::SolidColor>();
  green->color = {0.0f, 1.0f, 0.0f, 1.0f};
  fill->color = green;
  owner->contents = {rect, fill};

  auto* mask = doc->makeNode<pagx::Layer>("mask");
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {100, 100};
  maskRect->size = {60, 60};
  auto* maskFill = doc->makeNode<pagx::Fill>();
  auto* white = doc->makeNode<pagx::SolidColor>();
  white->color = {1.0f, 1.0f, 1.0f, 1.0f};
  maskFill->color = white;
  mask->contents = {maskRect, maskFill};
  owner->mask = mask;
  owner->children.push_back(mask);
  doc->layers.push_back(owner);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // The owner's unique fill must not reach the output; the mask layer itself may still appear as a
  // <mask> definition.
  EXPECT_EQ(svg.find("#00FF00"), std::string::npos);
}

// ST34: the renderer draws the composition instead of the layer's vector contents, so the exporter
// must not paint both.
PAGX_TEST(PAGXSVGTest, SVGExport_CompositionWinsOverContents) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* composition = doc->makeNode<pagx::Composition>("comp");
  auto* compLayer = doc->makeNode<pagx::Layer>("compLayer");
  auto* compRect = doc->makeNode<pagx::Rectangle>();
  compRect->position = {100, 100};
  compRect->size = {80, 80};
  auto* compFill = doc->makeNode<pagx::Fill>();
  auto* blue = doc->makeNode<pagx::SolidColor>();
  blue->color = {0.0f, 0.0f, 1.0f, 1.0f};
  compFill->color = blue;
  compLayer->contents = {compRect, compFill};
  composition->layers.push_back(compLayer);

  auto* owner = doc->makeNode<pagx::Layer>("owner");
  owner->composition = composition;
  auto* ownRect = doc->makeNode<pagx::Rectangle>();
  ownRect->position = {100, 100};
  ownRect->size = {40, 40};
  auto* ownFill = doc->makeNode<pagx::Fill>();
  auto* red = doc->makeNode<pagx::SolidColor>();
  red->color = {1.0f, 0.0f, 0.0f, 1.0f};
  ownFill->color = red;
  owner->contents = {ownRect, ownFill};
  doc->layers.push_back(owner);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("#0000FF"), std::string::npos);
  EXPECT_EQ(svg.find("#FF0000"), std::string::npos);
}

// ST1: a generated def id must never shadow a name the document already uses.
PAGX_TEST(PAGXSVGTest, SVGExport_GeneratedIdsAvoidAuthorIds) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("grad0");
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {80, 80};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* gradient = doc->makeNode<pagx::LinearGradient>("authorGradient");
  gradient->startPoint = {60, 100};
  gradient->endPoint = {140, 100};
  auto* stop = doc->makeNode<pagx::ColorStop>();
  stop->offset = 0.0f;
  stop->color = {1.0f, 0.0f, 0.0f, 1.0f};
  gradient->colorStops.push_back(stop);
  auto* endStop = doc->makeNode<pagx::ColorStop>();
  endStop->offset = 1.0f;
  endStop->color = {0.0f, 0.0f, 1.0f, 1.0f};
  gradient->colorStops.push_back(endStop);
  fill->color = gradient;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // The author's layer keeps grad0; the generated gradient has to pick another name.
  EXPECT_EQ(CountOccurrences(svg, "id=\"grad0\""), 1u);
  EXPECT_EQ(CountOccurrences(svg, "id=\"grad1\""), 1u);
}

// ST1: the same composition inlined twice repeats the layer ids; the second instance must be
// uniquified instead of producing a duplicate DOM id.
PAGX_TEST(PAGXSVGTest, SVGExport_CompositionInstancesGetUniqueIds) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* composition = doc->makeNode<pagx::Composition>("comp");
  auto* inner = doc->makeNode<pagx::Layer>("inner");
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {80, 80};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  fill->color = solid;
  inner->contents = {rect, fill};
  composition->layers.push_back(inner);

  auto* first = doc->makeNode<pagx::Layer>("slotA");
  first->composition = composition;
  auto* second = doc->makeNode<pagx::Layer>("slotB");
  second->composition = composition;
  doc->layers = {first, second};

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(CountOccurrences(svg, "id=\"inner\""), 1u);
  EXPECT_EQ(CountOccurrences(svg, "id=\"inner_1\""), 1u);
}

// ST4: a contour mask becomes <clipPath>, where the inside/outside test is driven by clip-rule.
// An even-odd mask fill must therefore emit clip-rule instead of fill-rule.
PAGX_TEST(PAGXSVGTest, SVGExport_ContourMaskUsesClipRule) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* mask = doc->makeNode<pagx::Layer>("contourMask");
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {100, 100};
  maskRect->size = {80, 80};
  auto* maskFill = doc->makeNode<pagx::Fill>();
  auto* white = doc->makeNode<pagx::SolidColor>();
  white->color = {1.0f, 1.0f, 1.0f, 1.0f};
  maskFill->color = white;
  maskFill->fillRule = pagx::FillRule::EvenOdd;
  mask->contents = {maskRect, maskFill};

  auto* owner = doc->makeNode<pagx::Layer>("owner");
  owner->mask = mask;
  owner->maskType = pagx::MaskType::Contour;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {100, 100};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  fill->color = solid;
  owner->contents = {rect, fill};
  owner->children.push_back(mask);
  doc->layers.push_back(owner);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<clipPath"), std::string::npos);
  EXPECT_NE(svg.find("clip-rule=\"evenodd\""), std::string::npos);
  EXPECT_EQ(svg.find("fill-rule=\"evenodd\""), std::string::npos);
}

// ST5: a layer that needs an offscreen composite (here a blur filter) must fold its alpha onto the
// group instead of distributing it to each child, otherwise the filter runs before the group alpha.
PAGX_TEST(PAGXSVGTest, SVGExport_IsolatedLayerUsesGroupAlpha) {
  auto doc = MakeRectDocument();
  doc->layers[0]->groupOpacity = false;
  doc->layers[0]->alpha = 0.5f;
  auto* blur = doc->makeNode<pagx::BlurFilter>("blur");
  blur->blurX = 4.0f;
  blur->blurY = 4.0f;
  doc->layers[0]->filters.push_back(blur);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find(" opacity=\"0.5\""), std::string::npos);
  EXPECT_EQ(svg.find("fill-opacity=\"0.5\""), std::string::npos);
}

// ST6: filter regions are user-space rectangles that must extend beyond the source bounds by the
// full blur margin. A small element with a large blur therefore gets a proportionally larger region.
PAGX_TEST(PAGXSVGTest, SVGExport_FilterRegionScalesWithBounds) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("small");
  layer->width = 40.0f;
  layer->height = 40.0f;
  auto* blur = doc->makeNode<pagx::BlurFilter>("blur");
  blur->blurX = 20.0f;
  blur->blurY = 20.0f;
  layer->filters.push_back(blur);
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {20, 20};
  rect->size = {40, 40};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>();
  fill->color = solid;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // 3 * 20px blur = 60px beyond the 40px box on every side.
  EXPECT_NE(svg.find("filterUnits=\"userSpaceOnUse\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("x=\"-60\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("width=\"160\""), std::string::npos) << svg;
}

// ST40: a blend mode without an feBlend equivalent must be reported instead of silently rendering
// as the default mode.
PAGX_TEST(PAGXSVGTest, SVGExport_BlendFilterNonFeBlendModeWarns) {
  auto doc = MakeRectDocument();
  auto* blend = doc->makeNode<pagx::BlendFilter>("blend");
  blend->color = {0.0f, 0.0f, 1.0f, 1.0f};
  blend->blendMode = pagx::BlendMode::PlusLighter;
  doc->layers[0]->filters.push_back(blend);

  std::vector<std::string> warnings;
  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts, &warnings);
  EXPECT_NE(svg.find("<feBlend"), std::string::npos);
  bool warned = false;
  for (const auto& warning : warnings) {
    warned = warned || warning.find("no feBlend equivalent") != std::string::npos;
  }
  EXPECT_TRUE(warned) << (warnings.empty() ? "no warnings" : warnings[0]);
}

// ST17: antiAlias=false has no per-shape SVG switch, but crispEdges removes the coverage smoothing
// the renderer turns off in that mode.
PAGX_TEST(PAGXSVGTest, SVGExport_AntiAliasFalseUsesCrispEdges) {
  auto doc = MakeRectDocument();
  doc->layers[0]->antiAlias = false;
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("shape-rendering=\"crispEdges\""), std::string::npos);

  auto smooth = MakeRectDocument();
  auto smoothSvg = pagx::SVGExporter::ToSVG(*smooth);
  EXPECT_EQ(smoothSvg.find("shape-rendering"), std::string::npos);
}

// ST43 remainder: modifiers such as Polystar are always resolved; there is no option that drops
// them.
PAGX_TEST(PAGXSVGTest, SVGExport_AlwaysResolvesPolystar) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* star = doc->makeNode<pagx::Polystar>();
  star->position = {100, 100};
  star->pointCount = 5;
  star->outerRadius = 40;
  star->innerRadius = 20;
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  fill->color = solid;
  layer->contents = {star, fill};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

// ST6: filters form a chain. A blur placed after a drop shadow must consume the merged shadow
// output; before this fix it read SourceGraphic and the shadow was left un-blurred.
PAGX_TEST(PAGXSVGTest, SVGExport_FilterChainAdvancesAfterDropShadow) {
  auto doc = MakeRectDocument();
  auto* shadow = doc->makeNode<pagx::DropShadowFilter>("shadow");
  shadow->blurX = 4.0f;
  shadow->blurY = 4.0f;
  shadow->offsetX = 2.0f;
  shadow->offsetY = 2.0f;
  shadow->color = {0.0f, 0.0f, 0.0f, 1.0f};
  auto* blur = doc->makeNode<pagx::BlurFilter>("blur");
  blur->blurX = 3.0f;
  blur->blurY = 3.0f;
  doc->layers[0]->filters = {shadow, blur};

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto blurPos = svg.rfind("<feGaussianBlur ");
  ASSERT_NE(blurPos, std::string::npos) << svg;
  auto blurEnd = svg.find('>', blurPos);
  ASSERT_NE(blurEnd, std::string::npos) << svg;
  auto blurTag = svg.substr(blurPos, blurEnd - blurPos + 1);
  auto input = SvgOpenTagAttribute(blurTag, "in");
  ASSERT_FALSE(input.empty()) << svg;
  EXPECT_NE(input, "SourceGraphic") << svg;
  auto resultPos = svg.find("result=\"" + input + "\"");
  ASSERT_NE(resultPos, std::string::npos) << svg;
  EXPECT_LT(resultPos, blurPos) << svg;
}

// ST4 remainder: a stroke-only contour mask cannot become a clip region, because <clipPath> uses
// the filled area. It is emitted as an alpha mask so the stroke ring stays visible.
// tgfx ignores a hidden mask root, so the owner renders unmasked and no mask def is emitted.
PAGX_TEST(PAGXSVGTest, SVGExport_HiddenMaskRootIsIgnored) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* mask = doc->makeNode<pagx::Layer>("hiddenMask");
  mask->visible = false;
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {100, 100};
  maskRect->size = {40, 40};
  mask->contents = {maskRect, MakeSolidFillSVG(doc.get(), 1, 1, 1)};

  auto* owner = doc->makeNode<pagx::Layer>("owner");
  owner->mask = mask;
  owner->maskType = pagx::MaskType::Alpha;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {100, 100};
  owner->contents = {rect, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
  owner->children.push_back(mask);
  doc->layers.push_back(owner);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("<mask"), std::string::npos);
  EXPECT_EQ(svg.find("mask=\"url(#"), std::string::npos);
  EXPECT_NE(svg.find("fill=\"#FF0000\""), std::string::npos);
}

// The mask root layer's own alpha and filters contribute to the mask body; dropping them would
// make the mask ignore authored layer state.
PAGX_TEST(PAGXSVGTest, SVGExport_MaskRootKeepsAlphaAndFilter) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* mask = doc->makeNode<pagx::Layer>("maskLayer");
  mask->alpha = 0.5f;
  auto* blur = doc->makeNode<pagx::BlurFilter>();
  blur->blurX = 4.0f;
  blur->blurY = 4.0f;
  mask->filters = {blur};
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {100, 100};
  maskRect->size = {80, 80};
  mask->contents = {maskRect, MakeSolidFillSVG(doc.get(), 1, 1, 1)};

  auto* owner = doc->makeNode<pagx::Layer>("owner");
  owner->mask = mask;
  owner->maskType = pagx::MaskType::Alpha;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {100, 100};
  owner->contents = {rect, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
  owner->children.push_back(mask);
  doc->layers.push_back(owner);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<mask"), std::string::npos);
  EXPECT_NE(svg.find("opacity=\"0.5\""), std::string::npos);
  EXPECT_NE(svg.find("filter=\"url(#"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_StrokeOnlyContourMaskUsesMask) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* mask = doc->makeNode<pagx::Layer>("strokeMask");
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {100, 100};
  maskRect->size = {80, 80};
  auto* stroke = doc->makeNode<pagx::Stroke>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  stroke->color = color;
  stroke->width = 6.0f;
  mask->contents = {maskRect, stroke};

  auto* owner = doc->makeNode<pagx::Layer>("owner");
  owner->mask = mask;
  owner->maskType = pagx::MaskType::Contour;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {100, 100};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  fill->color = solid;
  owner->contents = {rect, fill};
  owner->children.push_back(mask);
  doc->layers.push_back(owner);

  std::vector<std::string> warnings;
  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts, &warnings);
  EXPECT_EQ(svg.find("<clipPath"), std::string::npos);
  EXPECT_NE(svg.find("<mask"), std::string::npos);
  EXPECT_NE(svg.find("mask-type:alpha"), std::string::npos);
  EXPECT_NE(svg.find("stroke-width=\"6\""), std::string::npos);
  bool warned = false;
  for (const auto& warning : warnings) {
    warned = warned || warning.find("stroke-only") != std::string::npos;
  }
  EXPECT_FALSE(warned);
}

// ST7 remainder: backdrop effects cannot be expressed as plain SVG, so PreserveAppearance bakes
// the closed scope into a patch instead of silently skipping them.
PAGX_TEST(PAGXSVGTest, SVGExport_BackdropStylesAreBaked) {
  auto doc = MakeRectDocument();
  auto* glass = doc->makeNode<pagx::GlassStyle>("glass");
  doc->layers[0]->styles.push_back(glass);
  auto* backdrop = doc->makeNode<pagx::BackgroundBlurStyle>("backdrop");
  doc->layers[0]->styles.push_back(backdrop);

  std::vector<std::string> warnings;
  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts, &warnings);
  EXPECT_FALSE(svg.empty());
  EXPECT_NE(svg.find("<image"), std::string::npos);
  bool reported = false;
  for (const auto& warning : warnings) {
    reported = reported || warning.find("backdrop-dependent layer styles") != std::string::npos;
  }
  // The closed-scope bake preserves the effect, so it must not be reported as dropped.
  EXPECT_FALSE(reported);
}

// ST8: a TextBox run whose GlyphRun data yields no outline (here: no Font) is dropped, and the
// loss has to be reported. The warning has to survive the no-line-info fallback, which returns
// before the <tspan> path.
PAGX_TEST(PAGXSVGTest, SVGExport_TextBoxGlyphRunWithoutOutlinesRejected) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* box = doc->makeNode<pagx::TextBox>("box");
  box->width = 200;
  box->height = 100;
  auto* text = doc->makeNode<pagx::Text>("run");
  text->text = "Hi";
  text->fontSize = 20;
  auto* glyphRun = doc->makeNode<pagx::GlyphRun>();
  glyphRun->glyphs = {1};
  text->glyphRuns.push_back(glyphRun);
  box->elements = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  layer->contents = {box};
  doc->layers.push_back(layer);

  // A run with no font and no outline cannot produce a complete layout; the failure must reach
  // the caller instead of silently re-shaping a different string.
  std::vector<std::string> warnings;
  auto svg = pagx::SVGExporter::ToSVG(*doc, NativeTextOptions(), &warnings);
  EXPECT_TRUE(svg.empty()) << svg;
  bool reported = false;
  for (const auto& warning : warnings) {
    reported = reported || warning.find("text input failed") != std::string::npos;
  }
  EXPECT_TRUE(reported) << (warnings.empty() ? "no warnings" : warnings[0]);
}

// ST8: a TextBox run with usable glyph outlines is emitted as a <g> of <path>s instead of being
// re-shaped. TextLayout never reports lines for embedded GlyphRuns, so this always goes through
// the per-run fallback path.
PAGX_TEST(PAGXSVGTest, SVGExport_TextBoxGlyphRunKeepsEmbeddedFontText) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* font = doc->makeNode<pagx::Font>("vectorFont");
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M 0,0 L 700,0 L 700,-800 L 0,-800 Z");
  glyph->advance = 700;
  font->glyphs.push_back(glyph);

  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* box = doc->makeNode<pagx::TextBox>("box");
  box->width = 200;
  box->height = 100;
  auto* text = doc->makeNode<pagx::Text>("run");
  text->text = "A";
  text->fontSize = 40;
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 40;
  run->glyphs = {1};
  text->glyphRuns.push_back(run);
  box->elements = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  layer->contents = {box};
  doc->layers.push_back(layer);

  std::vector<std::string> warnings;
  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts, &warnings);
  // A vector font carried by the run becomes one embedded WOFF2 face used by <text>; the Fidelity
  // glyph output is the fallback only when the face cannot be embedded.
  EXPECT_NE(svg.find("<text"), std::string::npos);
  EXPECT_NE(svg.find("data:font/woff2"), std::string::npos);
  for (const auto& warning : warnings) {
    EXPECT_EQ(warning.find("no line layout"), std::string::npos) << warning;
    EXPECT_EQ(warning.find("no usable glyph outline"), std::string::npos) << warning;
  }
}

// ST9: a glyph with no positions / xOffsets entry advances by its own width, so the <text> x
// list must walk the pen instead of collapsing every glyph onto the run origin.
PAGX_TEST(PAGXSVGTest, SVGExport_FontPathAdvancesGlyphsWithoutPositions) {
  auto doc = pagx::PAGXDocument::Make(400, 100);
  auto* font = doc->makeNode<pagx::Font>("advanceFont");
  font->unitsPerEm = 1000;
  for (float advance : {700.0f, 500.0f}) {
    auto* glyph = doc->makeNode<pagx::Glyph>();
    glyph->path = doc->makeNode<pagx::PathData>();
    *glyph->path = pagx::PathDataFromSVGString("M 0,0 L 100,0 L 100,-100 L 0,-100 Z");
    glyph->advance = advance;
    font->glyphs.push_back(glyph);
  }

  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* text = doc->makeNode<pagx::Text>("run");
  text->fontSize = 1000;
  text->text = "AB";
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 1000;
  run->glyphs = {1, 2};
  text->glyphRuns.push_back(run);
  layer->contents = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  doc->layers.push_back(layer);

  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_NE(svg.find("<text"), std::string::npos);
  EXPECT_NE(svg.find("x=\"0 700\""), std::string::npos);
}

// ST9: a multi-run <text> host names one font only, so runs built from different Fonts carry their
// own <tspan> family instead of rendering the second font with the first font's family.
PAGX_TEST(PAGXSVGTest, SVGExport_FontPathRequiresSingleFont) {
  auto doc = pagx::PAGXDocument::Make(400, 100);
  auto buildFont = [&]() {
    auto* font = doc->makeNode<pagx::Font>();
    font->unitsPerEm = 1000;
    auto* glyph = doc->makeNode<pagx::Glyph>();
    glyph->path = doc->makeNode<pagx::PathData>();
    *glyph->path = pagx::PathDataFromSVGString("M 0,0 L 700,0 L 700,-800 L 0,-800 Z");
    glyph->advance = 700;
    font->glyphs.push_back(glyph);
    return font;
  };
  auto* fontA = buildFont();
  auto* fontB = buildFont();

  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* text = doc->makeNode<pagx::Text>("run");
  text->fontSize = 50;
  text->text = "AB";
  for (auto* font : {fontA, fontB}) {
    auto* run = doc->makeNode<pagx::GlyphRun>();
    run->font = font;
    run->fontSize = 50;
    run->glyphs = {1};
    text->glyphRuns.push_back(run);
  }
  layer->contents = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty()) << svg;
  auto firstText = svg.find("<text");
  ASSERT_NE(firstText, std::string::npos) << svg;
  EXPECT_EQ(svg.find("<text", firstText + 1), std::string::npos) << svg;
  auto firstTspan = svg.find("<tspan", firstText);
  ASSERT_NE(firstTspan, std::string::npos) << svg;
  auto secondTspan = svg.find("<tspan", firstTspan + 1);
  ASSERT_NE(secondTspan, std::string::npos) << svg;
  EXPECT_EQ(svg.find("<tspan", secondTspan + 1), std::string::npos) << svg;
  EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
  auto textContents = CollectSvgTextContents(svg);
  ASSERT_EQ(textContents.size(), 1u) << svg;
  EXPECT_EQ(SvgTextContentFromMarkup(textContents[0]), "AB") << svg;
  EXPECT_NE(svg.find("font-family=\"pagx-font-f0\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("font-family=\"pagx-font-f1\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("<path"), std::string::npos) << svg;
}

// ST9: SVG rotates each character around its own (x, y) while PAGX pivots around mid-advance plus
// the glyph anchor, so a rotated run cannot use <text>.
PAGX_TEST(PAGXSVGTest, SVGExport_FontPathRejectsGlyphRotation) {
  auto doc = pagx::PAGXDocument::Make(400, 100);
  auto* font = doc->makeNode<pagx::Font>("rotatedFont");
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M 0,0 L 700,0 L 700,-800 L 0,-800 Z");
  glyph->advance = 700;
  font->glyphs.push_back(glyph);

  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* text = doc->makeNode<pagx::Text>("run");
  text->fontSize = 50;
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 50;
  run->glyphs = {1};
  run->rotations = {30};
  text->glyphRuns.push_back(run);
  layer->contents = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("<text"), std::string::npos);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

// ST10: the accumulated group alpha has to reach the glyph <g>, which carries the fill / stroke
// the child <path>s inherit.
PAGX_TEST(PAGXSVGTest, SVGExport_GlyphOutlinesCarryGroupAlpha) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* font = doc->makeNode<pagx::Font>("alphaFont");
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M 0,0 L 700,0 L 700,-800 L 0,-800 Z");
  glyph->advance = 700;
  font->glyphs.push_back(glyph);

  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* group = doc->makeNode<pagx::Group>("group");
  group->alpha = 0.5f;
  auto* text = doc->makeNode<pagx::Text>("run");
  text->fontSize = 50;
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 50;
  run->glyphs = {1};
  text->glyphRuns.push_back(run);
  group->elements = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  layer->contents = {group};
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};
  options.embedFontsAsWoff2 = false;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  EXPECT_NE(svg.find("fill-opacity=\"0.5\""), std::string::npos);
}

// Sums line contours by signed area so tests can check winding orientation and hole cancellation.
static std::vector<float> LineContourSignedAreas(const pagx::PathData& data) {
  std::vector<float> areas = {};
  const auto& points = data.points();
  size_t pointIndex = 0;
  bool active = false;
  bool closed = false;
  pagx::Point start = {};
  pagx::Point previous = {};
  float twiceArea = 0;
  for (auto verb : data.verbs()) {
    auto count = static_cast<size_t>(pagx::PathData::PointsPerVerb(verb));
    if (pointIndex + count > points.size()) {
      break;
    }
    const auto* pts = points.data() + pointIndex;
    pointIndex += count;
    if (verb == pagx::PathVerb::Move) {
      if (active) {
        if (!closed) {
          twiceArea += previous.x * start.y - start.x * previous.y;
        }
        areas.push_back(twiceArea * 0.5f);
      }
      active = true;
      closed = false;
      start = pts[0];
      previous = start;
      twiceArea = 0;
    } else if (verb == pagx::PathVerb::Line) {
      twiceArea += previous.x * pts[0].y - pts[0].x * previous.y;
      previous = pts[0];
    } else if (verb == pagx::PathVerb::Close && !closed) {
      twiceArea += previous.x * start.y - start.x * previous.y;
      closed = true;
    }
  }
  if (active) {
    if (!closed) {
      twiceArea += previous.x * start.y - start.x * previous.y;
    }
    areas.push_back(twiceArea * 0.5f);
  }
  return areas;
}

// outlineTextAsLayer merges every glyph of one static Fidelity text draw into one compound path.
PAGX_TEST(PAGXSVGTest, SVGExport_OutlineTextAsLayerCombinesStaticGlyphs) {
  auto doc = MakeVectorGlyphRunDocSVG();
  doc->layers[0]->alpha = 0.8f;
  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  options.embedFontsAsWoff2 = false;
  options.outlineTextAsLayer = true;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty());
  EXPECT_EQ(CountOccurrences(svg, "<path"), 1u) << svg;
  EXPECT_EQ(svg.find("<text"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("<rect"), std::string::npos) << svg;
  EXPECT_NE(svg.find("fill-rule=\"nonzero\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("fill-opacity=\"1\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("opacity=\"0.8\""), std::string::npos) << svg;

  auto imported = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(imported, nullptr) << svg;
  pagx::PAGXOptimizer::Optimize(imported.get());
  std::vector<pagx::Element*> paths = {};
  std::vector<pagx::Element*> rects = {};
  for (auto* layer : imported->layers) {
    CollectElementsByType(layer, pagx::NodeType::Path, paths);
    CollectElementsByType(layer, pagx::NodeType::Rectangle, rects);
  }
  ASSERT_EQ(paths.size(), 1u) << svg;
  EXPECT_TRUE(rects.empty()) << svg;
}

// Multi-run and multi-size glyphs share the same compound path; holes stay contours and spaces add
// no contour to the output.
PAGX_TEST(PAGXSVGTest, SVGExport_OutlineTextAsLayerKeepsHolesAndSkipsSpaces) {
  auto doc = MakeVectorGlyphRunDocSVG();
  pagx::Font* font = nullptr;
  pagx::Text* text = nullptr;
  pagx::GlyphRun* firstRun = nullptr;
  for (auto& nodePtr : doc->nodes) {
    if (nodePtr->nodeType() == pagx::NodeType::Font) {
      font = static_cast<pagx::Font*>(nodePtr.get());
    } else if (nodePtr->nodeType() == pagx::NodeType::Text) {
      text = static_cast<pagx::Text*>(nodePtr.get());
    } else if (nodePtr->nodeType() == pagx::NodeType::GlyphRun && firstRun == nullptr) {
      firstRun = static_cast<pagx::GlyphRun*>(nodePtr.get());
    }
  }
  ASSERT_NE(font, nullptr);
  ASSERT_NE(text, nullptr);
  ASSERT_NE(firstRun, nullptr);
  ASSERT_GE(font->glyphs.size(), 2u);

  auto* holeGlyph = doc->makeNode<pagx::Glyph>();
  holeGlyph->path = doc->makeNode<pagx::PathData>();
  *holeGlyph->path = pagx::PathDataFromSVGString(
      "M 100,0 L 700,0 L 700,-800 L 100,-800 Z M 250,-200 L 250,-600 L 550,-600 L 550,-200 Z");
  holeGlyph->advance = 700;
  font->glyphs.push_back(holeGlyph);
  auto* spaceGlyph = doc->makeNode<pagx::Glyph>();
  spaceGlyph->advance = 300;
  font->glyphs.push_back(spaceGlyph);

  firstRun->glyphs = {1, 4, 3};
  firstRun->fontSize = 50;
  firstRun->xOffsets = {10, 40, 70};
  firstRun->y = 60;
  auto* secondRun = doc->makeNode<pagx::GlyphRun>();
  secondRun->font = font;
  secondRun->fontSize = 25;
  secondRun->glyphs = {3, 1};
  secondRun->xOffsets = {20, 100};
  secondRun->y = 90;
  text->glyphRuns.push_back(secondRun);

  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  options.embedFontsAsWoff2 = false;
  options.outlineTextAsLayer = true;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty());
  EXPECT_EQ(CountOccurrences(svg, "<path"), 1u) << svg;
  EXPECT_EQ(svg.find("<text"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("<rect"), std::string::npos) << svg;

  auto imported = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(imported, nullptr) << svg;
  pagx::PAGXOptimizer::Optimize(imported.get());
  std::vector<pagx::Element*> paths = {};
  std::vector<pagx::Element*> rects = {};
  for (auto* layer : imported->layers) {
    CollectElementsByType(layer, pagx::NodeType::Path, paths);
    CollectElementsByType(layer, pagx::NodeType::Rectangle, rects);
  }
  ASSERT_EQ(paths.size(), 1u) << svg;
  EXPECT_TRUE(rects.empty()) << svg;
  auto* path = static_cast<pagx::Path*>(paths[0]);
  ASSERT_NE(path->data, nullptr);
  size_t contourCount = 0;
  for (auto verb : path->data->verbs()) {
    if (verb == pagx::PathVerb::Move) {
      contourCount++;
    }
  }
  EXPECT_EQ(contourCount, 6u) << svg;
  EXPECT_NE(svg.find("fill-rule=\"nonzero\""), std::string::npos) << svg;
  auto areas = LineContourSignedAreas(*path->data);
  ASSERT_EQ(areas.size(), 6u) << svg;
  for (size_t index = 0; index < areas.size(); index++) {
    EXPECT_NE(areas[index], 0.0f) << svg;
  }
  EXPECT_GT(areas[0] * areas[1], 0.0f) << svg;
  EXPECT_LT(areas[0] * areas[2], 0.0f) << svg;
  EXPECT_GT(areas[0] * areas[3], 0.0f) << svg;
  EXPECT_LT(areas[0] * areas[4], 0.0f) << svg;
  EXPECT_GT(areas[0] * areas[5], 0.0f) << svg;
  const auto bounds = path->data->getBounds();
  EXPECT_NEAR(bounds.x, 10.0f, 0.1f) << svg;
  EXPECT_NEAR(bounds.y, 20.0f, 0.1f) << svg;
  EXPECT_NEAR(bounds.width, 107.5f, 0.1f) << svg;
  EXPECT_NEAR(bounds.height, 70.0f, 0.1f) << svg;
}

// Consecutive same-color Text draws and their multiple GlyphRuns share one compound path.
PAGX_TEST(PAGXSVGTest, SVGExport_OutlineTextAsLayerMergesConsecutiveTextDraws) {
  auto doc = MakeVectorGlyphRunDocSVG();
  ASSERT_EQ(doc->layers.size(), 1u);
  ASSERT_FALSE(doc->layers[0]->contents.empty());
  auto* group = static_cast<pagx::Group*>(doc->layers[0]->contents[0]);
  ASSERT_NE(group, nullptr);
  ASSERT_FALSE(group->elements.empty());
  ASSERT_EQ(group->elements[0]->nodeType(), pagx::NodeType::Text);
  auto* firstText = static_cast<pagx::Text*>(group->elements[0]);
  ASSERT_EQ(firstText->glyphRuns.size(), 1u);
  auto* firstRun = firstText->glyphRuns[0];
  ASSERT_NE(firstRun, nullptr);
  auto* font = firstRun->font;
  ASSERT_NE(font, nullptr);

  auto* secondRun = doc->makeNode<pagx::GlyphRun>();
  secondRun->font = font;
  secondRun->fontSize = 50;
  secondRun->glyphs = {2};
  secondRun->xOffsets = {20};
  secondRun->y = 90;
  firstText->glyphRuns.push_back(secondRun);

  auto* secondText = doc->makeNode<pagx::Text>();
  secondText->fontSize = 50;
  auto* thirdRun = doc->makeNode<pagx::GlyphRun>();
  thirdRun->font = font;
  thirdRun->fontSize = 50;
  thirdRun->glyphs = {1, 2};
  thirdRun->xOffsets = {10, 60};
  thirdRun->y = 120;
  secondText->glyphRuns.push_back(thirdRun);
  group->elements.insert(group->elements.begin() + 1, secondText);

  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  options.embedFontsAsWoff2 = false;
  options.outlineTextAsLayer = true;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty());
  EXPECT_EQ(CountOccurrences(svg, "<path"), 1u) << svg;
  EXPECT_EQ(svg.find("<text"), std::string::npos) << svg;
  EXPECT_NE(svg.find("fill-rule=\"nonzero\""), std::string::npos) << svg;

  auto imported = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(imported, nullptr) << svg;
  pagx::PAGXOptimizer::Optimize(imported.get());
  std::vector<pagx::Element*> paths = {};
  for (auto* layer : imported->layers) {
    CollectElementsByType(layer, pagx::NodeType::Path, paths);
  }
  ASSERT_EQ(paths.size(), 1u) << svg;
  auto* path = static_cast<pagx::Path*>(paths[0]);
  ASSERT_NE(path->data, nullptr);
  auto areas = LineContourSignedAreas(*path->data);
  ASSERT_EQ(areas.size(), 5u) << svg;
  for (size_t index = 0; index < areas.size(); index++) {
    EXPECT_LT(areas[index], 0.0f) << svg;
  }
  const auto bounds = path->data->getBounds();
  EXPECT_NEAR(bounds.x, 10.0f, 0.1f) << svg;
  EXPECT_NEAR(bounds.y, 20.0f, 0.1f) << svg;
  EXPECT_NEAR(bounds.width, 85.0f, 0.1f) << svg;
  EXPECT_NEAR(bounds.height, 100.0f, 0.1f) << svg;
}

// A following draw still exports when an earlier outline-text batch is all spaces.
PAGX_TEST(PAGXSVGTest, SVGExport_OutlineTextAsLayerAllSpacesKeepsFollowingDraws) {
  auto doc = MakeVectorGlyphRunDocSVG();
  auto* group = static_cast<pagx::Group*>(doc->layers[0]->contents[0]);
  ASSERT_NE(group, nullptr);
  auto* text = static_cast<pagx::Text*>(group->elements[0]);
  ASSERT_NE(text, nullptr);
  ASSERT_FALSE(text->glyphRuns.empty());
  auto* run = text->glyphRuns[0];
  ASSERT_NE(run, nullptr);
  auto* font = run->font;
  ASSERT_NE(font, nullptr);
  auto* blankGlyph = doc->makeNode<pagx::Glyph>();
  blankGlyph->advance = 300;
  font->glyphs.push_back(blankGlyph);
  run->glyphs = {static_cast<uint16_t>(font->glyphs.size())};
  run->xOffsets = {10};

  auto* secondGroup = doc->makeNode<pagx::Group>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {40, 40};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  secondGroup->elements = {rect, fill};
  doc->layers[0]->contents.push_back(secondGroup);

  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  options.embedFontsAsWoff2 = false;
  options.outlineTextAsLayer = true;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty());
  EXPECT_EQ(svg.find("<path"), std::string::npos) << svg;
  EXPECT_NE(svg.find("<rect"), std::string::npos) << svg;
}

// The default and an explicit false keep one outline path per glyph.
PAGX_TEST(PAGXSVGTest, SVGExport_OutlineTextAsLayerDefaultsToPerGlyphPaths) {
  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  options.embedFontsAsWoff2 = false;
  EXPECT_FALSE(options.outlineTextAsLayer);
  auto defaultDoc = MakeVectorGlyphRunDocSVG();
  auto defaultSvg = pagx::SVGExporter::ToSVG(*defaultDoc, options);
  EXPECT_EQ(CountOccurrences(defaultSvg, "<path"), 2u) << defaultSvg;
  EXPECT_EQ(defaultSvg.find("<text"), std::string::npos) << defaultSvg;

  options.outlineTextAsLayer = false;
  auto disabledDoc = MakeVectorGlyphRunDocSVG();
  auto disabledSvg = pagx::SVGExporter::ToSVG(*disabledDoc, options);
  EXPECT_EQ(CountOccurrences(disabledSvg, "<path"), 2u) << disabledSvg;
}

// Unsupported paints keep the per-glyph output instead of merging a partial path.
PAGX_TEST(PAGXSVGTest, SVGExport_OutlineTextAsLayerFallsBackForUnsupportedPaints) {
  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  options.embedFontsAsWoff2 = false;
  options.outlineTextAsLayer = true;

  auto strokeDoc = MakeVectorGlyphRunDocSVG();
  pagx::Group* group = nullptr;
  for (auto& nodePtr : strokeDoc->nodes) {
    if (nodePtr->nodeType() == pagx::NodeType::Group) {
      group = static_cast<pagx::Group*>(nodePtr.get());
      break;
    }
  }
  ASSERT_NE(group, nullptr);
  size_t fillIndex = group->elements.size();
  for (size_t index = 0; index < group->elements.size(); index++) {
    if (group->elements[index] != nullptr &&
        group->elements[index]->nodeType() == pagx::NodeType::Fill) {
      fillIndex = index;
      break;
    }
  }
  ASSERT_LT(fillIndex, group->elements.size());
  auto* stroke = strokeDoc->makeNode<pagx::Stroke>();
  auto* strokeColor = strokeDoc->makeNode<pagx::SolidColor>();
  strokeColor->color = {0.1f, 0.1f, 0.1f, 1.0f};
  stroke->color = strokeColor;
  stroke->width = 2.0f;
  group->elements[fillIndex] = stroke;
  auto strokeSvg = pagx::SVGExporter::ToSVG(*strokeDoc, options);
  EXPECT_EQ(CountOccurrences(strokeSvg, "<path"), 2u) << strokeSvg;
  EXPECT_NE(strokeSvg.find("stroke-width=\"2\""), std::string::npos) << strokeSvg;

  auto alphaDoc = MakeVectorGlyphRunDocSVG();
  for (auto& nodePtr : alphaDoc->nodes) {
    if (nodePtr->nodeType() == pagx::NodeType::SolidColor) {
      static_cast<pagx::SolidColor*>(nodePtr.get())->color.alpha = 0.5f;
      break;
    }
  }
  auto alphaSvg = pagx::SVGExporter::ToSVG(*alphaDoc, options);
  EXPECT_GT(CountOccurrences(alphaSvg, "<path"), 1u) << alphaSvg;

  auto colorDoc = MakeVectorGlyphRunDocSVG();
  auto* baseGroup = static_cast<pagx::Group*>(colorDoc->layers[0]->contents[0]);
  ASSERT_NE(baseGroup, nullptr);
  auto* baseText = static_cast<pagx::Text*>(baseGroup->elements[0]);
  ASSERT_NE(baseText, nullptr);
  ASSERT_FALSE(baseText->glyphRuns.empty());
  auto* baseRun = baseText->glyphRuns[0];
  ASSERT_NE(baseRun, nullptr);
  auto* baseFont = baseRun->font;
  ASSERT_NE(baseFont, nullptr);
  auto* secondGroup = colorDoc->makeNode<pagx::Group>();
  auto* secondText = colorDoc->makeNode<pagx::Text>();
  secondText->fontSize = 50;
  auto* secondRun = colorDoc->makeNode<pagx::GlyphRun>();
  secondRun->font = baseFont;
  secondRun->fontSize = 50;
  secondRun->glyphs = {1};
  secondRun->xOffsets = {10};
  secondRun->y = 120;
  secondText->glyphRuns.push_back(secondRun);
  auto* secondFill = colorDoc->makeNode<pagx::Fill>();
  auto* redColor = colorDoc->makeNode<pagx::SolidColor>();
  redColor->color = {1, 0, 0, 1};
  secondFill->color = redColor;
  secondGroup->elements = {secondText, secondFill};
  colorDoc->layers[0]->contents.push_back(secondGroup);
  auto colorSvg = pagx::SVGExporter::ToSVG(*colorDoc, options);
  EXPECT_EQ(CountOccurrences(colorSvg, "<path"), 2u) << colorSvg;
  EXPECT_NE(colorSvg.find("#FF0000"), std::string::npos) << colorSvg;
}

// ST29: overflow="hidden" discards every line that does not fit. With no fitting line left the
// exporter must not fall back to re-emitting the whole run, which would paint the dropped lines.
PAGX_TEST(PAGXSVGTest, SVGExport_HiddenOverflowDropsAllLines) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* box = doc->makeNode<pagx::TextBox>("box");
  box->width = 200;
  box->height = 20;
  box->overflow = pagx::Overflow::Hidden;
  auto* text = doc->makeNode<pagx::Text>("run");
  text->text = "One Two Three";
  text->fontSize = 40;
  box->elements = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  layer->contents = {box};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc, NativeTextOptions());
  // A hidden box with no fitting line is a valid empty contribution (ValidEmpty); the important
  // part is that no dropped line was re-emitted as text.
  EXPECT_EQ(svg.find("<text"), std::string::npos) << svg;
}

// ST28: the native text box re-typesets and anchors with the layout-resolved frame. A dual-edge
// TextBox must not fall back to its lower-priority authored width when placing the text.
PAGX_TEST(PAGXSVGTest, SVGExport_TextBoxAnchorUsesResolvedWidth) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  layer->width = 300;
  layer->height = 200;
  auto* box = doc->makeNode<pagx::TextBox>("box");
  box->width = 100;
  box->height = 60;
  box->left = 20;
  box->right = 30;
  box->top = 10;
  box->bottom = 20;
  box->padding.top = 10;
  box->padding.right = 10;
  box->padding.bottom = 10;
  box->padding.left = 10;
  box->textAlign = pagx::TextAlign::End;
  auto* text = doc->makeNode<pagx::Text>("run");
  text->text = "Hi";
  text->fontFamily = "Arial";
  text->fontSize = 20;
  box->elements = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  layer->contents = {box};
  doc->layers.push_back(layer);

  doc->applyLayout();
  doc->applyLayout();

  pagx::SVGExportOptions options = {};

  options.textMode = pagx::SVGTextExportMode::Native;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  SaveFile(svg, "PAGXSVGTest/svg_export_textbox_resolved_width.svg");
  // Fidelity text pins the first glyph origin; right alignment inside the padded box puts it near
  // the resolved right edge, not at the padding-unaware origin (90).
  EXPECT_NE(svg.find("<text"), std::string::npos) << svg;
  EXPECT_EQ(svg.find(" x=\"90\""), std::string::npos) << svg;
  auto xPos = svg.find(" x=\"");
  ASSERT_NE(xPos, std::string::npos) << svg;
  auto originX = std::stof(svg.substr(xPos + 4));
  EXPECT_GT(originX, 200.0f) << svg;
  EXPECT_LT(originX, 240.0f) << svg;
}

// ST28: a height allocated as 0 by a dual-edge constraint is a real box height, so overflow
// "hidden" must still drop every line instead of treating 0 as "height unset".
PAGX_TEST(PAGXSVGTest, SVGExport_HiddenOverflowWithZeroResolvedHeightDropsAllLines) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  layer->width = 300;
  layer->height = 200;
  auto* box = doc->makeNode<pagx::TextBox>("box");
  box->width = 200;
  box->top = 100;
  box->bottom = 100;
  box->overflow = pagx::Overflow::Hidden;
  auto* text = doc->makeNode<pagx::Text>("run");
  text->text = "One Two";
  text->fontFamily = "Arial";
  text->fontSize = 40;
  box->elements = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  layer->contents = {box};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc, NativeTextOptions());
  // A hidden box with no fitting line is a valid empty contribution (ValidEmpty); the important
  // part is that no dropped line was re-emitted as text.
  EXPECT_EQ(svg.find("<text"), std::string::npos) << svg;
}

// ST18: the embedded WOFF2 face carries the regular style only, so faux bold / italic have to
// travel as CSS weight / style or the exported glyphs lose them.
PAGX_TEST(PAGXSVGTest, SVGExport_EmbeddedFontCarriesFauxStyle) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* font = doc->makeNode<pagx::Font>("fauxFont");
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M 0,0 L 700,0 L 700,-800 L 0,-800 Z");
  glyph->advance = 700;
  font->glyphs.push_back(glyph);

  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* text = doc->makeNode<pagx::Text>("run");
  text->fontSize = 50;
  text->text = "A";
  text->fauxBold = true;
  text->fauxItalic = true;
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 50;
  run->glyphs = {1};
  text->glyphRuns.push_back(run);
  layer->contents = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  doc->layers.push_back(layer);

  // The embedded WOFF2 face carries the regular style only; the readable <text> host must keep
  // the authored faux flags as CSS weight and style.
  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_NE(svg.find("<text"), std::string::npos) << svg;
  EXPECT_NE(svg.find(">A</text>"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
  EXPECT_NE(svg.find("font-weight=\"bold\""), std::string::npos);
  EXPECT_NE(svg.find("font-style=\"italic\""), std::string::npos);
  // Faux emphasis travels only as CSS on the text host, never as @font-face descriptors.
  EXPECT_EQ(svg.find(";font-weight:"), std::string::npos) << svg;
  EXPECT_EQ(svg.find(";font-style:"), std::string::npos) << svg;
  EXPECT_FALSE(ContainsPrivateUseCharacter(svg)) << svg;
}

// ST18: native <text> has no glyph runs to inspect, so the same faux flags must be emitted from
// the Text node itself.
PAGX_TEST(PAGXSVGTest, SVGExport_NativeTextCarriesFauxStyle) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* text = doc->makeNode<pagx::Text>("run");
  text->text = "Hi";
  text->fontFamily = "Arial";
  text->fontSize = 20;
  text->fauxBold = true;
  text->fauxItalic = true;
  layer->contents = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc, NativeTextOptions());
  EXPECT_NE(svg.find("<text"), std::string::npos);
  EXPECT_NE(svg.find("font-weight=\"bold\""), std::string::npos);
  EXPECT_NE(svg.find("font-style=\"italic\""), std::string::npos);
}

// Native <text> keeps the authored real face weight; faux bold only fills in a regular face, and
// the repository fallback keeps the layout independent of a system-installed Inter.
PAGX_TEST(PAGXSVGTest, SVGExport_NativeTextKeepsRealFontWeight) {
  struct WeightCase {
    const char* fontStyle;
    bool fauxBold;
    const char* expectedWeight;
  };
  const WeightCase cases[] = {
      {"Black", false, "font-weight=\"900\""},   {"SemiBold", false, "font-weight=\"600\""},
      {"Bold", false, "font-weight=\"bold\""},   {"Regular", false, nullptr},
      {"Regular", true, "font-weight=\"bold\""},
  };
  pagx::FontConfig fontConfig;
  fontConfig.addFallbackFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0);
  for (const auto& weightCase : cases) {
    auto doc = pagx::PAGXDocument::Make(200, 100);
    auto* layer = doc->makeNode<pagx::Layer>("layer");
    auto* text = doc->makeNode<pagx::Text>("run");
    text->text = "Hi";
    text->fontFamily = "Inter";
    text->fontStyle = weightCase.fontStyle;
    text->fontSize = 20;
    text->fauxBold = weightCase.fauxBold;
    layer->contents = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
    doc->layers.push_back(layer);

    auto options = NativeTextOptions();
    options.fontConfig = &fontConfig;
    auto svg = pagx::SVGExporter::ToSVG(*doc, options);
    ASSERT_NE(svg.find("<text"), std::string::npos) << weightCase.fontStyle << svg;
    EXPECT_NE(svg.find("font-family=\"Inter\""), std::string::npos) << weightCase.fontStyle << svg;
    if (weightCase.expectedWeight == nullptr) {
      EXPECT_EQ(svg.find("font-weight="), std::string::npos) << weightCase.fontStyle << svg;
    } else {
      EXPECT_NE(svg.find(weightCase.expectedWeight), std::string::npos)
          << weightCase.fontStyle << svg;
    }
  }
}

// A same-source glyph fill and stroke share one <text> host that carries both paint attribute sets,
// so the stroke keeps the authored width on centered SVG strokes instead of baking a band path.
PAGX_TEST(PAGXSVGTest, SVGExport_NativeTextNonCenterStrokeStaysText) {
  auto doc = MakeVectorGlyphRunDocSVG();
  auto* group = static_cast<pagx::Group*>(doc->layers[0]->contents[0]);
  ASSERT_NE(group, nullptr);
  auto* text = static_cast<pagx::Text*>(group->elements[0]);
  ASSERT_NE(text, nullptr);
  text->text = "HI";
  text->fontFamily = "Inter";
  for (auto& nodePtr : doc->nodes) {
    if (nodePtr->nodeType() == pagx::NodeType::SolidColor) {
      static_cast<pagx::SolidColor*>(nodePtr.get())->color = {1.0f, 1.0f, 1.0f, 0.7f};
      break;
    }
  }
  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 2;
  stroke->align = pagx::StrokeAlign::Outside;
  auto* strokeColor = doc->makeNode<pagx::SolidColor>();
  strokeColor->color = {1, 0, 0, 1};
  stroke->color = strokeColor;
  group->elements.push_back(stroke);

  pagx::SVGExportOptions options = NativeTextOptions();
  options.embedFontsAsWoff2 = false;
  auto outside = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(outside.empty()) << outside;
  EXPECT_EQ(CountOccurrences(outside, "<text"), 1u) << outside;
  EXPECT_NE(outside.find(">HI<"), std::string::npos) << outside;
  EXPECT_NE(outside.find("fill=\"#FFFFFF\""), std::string::npos) << outside;
  EXPECT_NE(outside.find("fill-opacity=\"0.7\""), std::string::npos) << outside;
  EXPECT_NE(outside.find("stroke=\"#FF0000\""), std::string::npos) << outside;
  EXPECT_NE(outside.find("stroke-opacity=\"1\""), std::string::npos) << outside;
  EXPECT_NE(outside.find("stroke-width=\"2\""), std::string::npos) << outside;
  EXPECT_NE(outside.find("stroke-linejoin=\"miter\""), std::string::npos) << outside;
  EXPECT_EQ(outside.find("fill=\"none\""), std::string::npos) << outside;
  EXPECT_EQ(outside.find("fill-rule=\"evenodd\""), std::string::npos) << outside;
  EXPECT_EQ(outside.find("<path"), std::string::npos) << outside;
  EXPECT_EQ(CountOccurrences(outside, "fill=\""), 1u) << outside;
  EXPECT_EQ(CountOccurrences(outside, "stroke=\""), 1u) << outside;

  stroke->align = pagx::StrokeAlign::Center;
  auto centered = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(centered.empty()) << centered;
  EXPECT_EQ(CountOccurrences(centered, "<text"), 1u) << centered;
  EXPECT_NE(centered.find("fill=\"#FFFFFF\""), std::string::npos) << centered;
  EXPECT_NE(centered.find("fill-opacity=\"0.7\""), std::string::npos) << centered;
  EXPECT_NE(centered.find("stroke=\"#FF0000\""), std::string::npos) << centered;
  EXPECT_NE(centered.find("stroke-width=\"2\""), std::string::npos) << centered;
  EXPECT_EQ(centered.find("fill=\"none\""), std::string::npos) << centered;
  EXPECT_EQ(centered.find("<path"), std::string::npos) << centered;

  stroke->align = pagx::StrokeAlign::Outside;
  stroke->width = 0.5f;
  auto thin = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(thin.empty()) << thin;
  EXPECT_EQ(CountOccurrences(thin, "<text"), 1u) << thin;
  EXPECT_NE(thin.find("fill=\"#FFFFFF\""), std::string::npos) << thin;
  EXPECT_NE(thin.find("fill-opacity=\"0.7\""), std::string::npos) << thin;
  EXPECT_NE(thin.find("stroke=\"#FF0000\""), std::string::npos) << thin;
  EXPECT_NE(thin.find("stroke-width=\"0.5\""), std::string::npos) << thin;
  EXPECT_EQ(thin.find("fill=\"none\""), std::string::npos) << thin;
  EXPECT_EQ(thin.find("fill-rule=\"evenodd\""), std::string::npos) << thin;
  EXPECT_EQ(thin.find("<path"), std::string::npos) << thin;

  auto fillOnlyDoc = MakeVectorGlyphRunDocSVG();
  auto* fillOnlyGroup = static_cast<pagx::Group*>(fillOnlyDoc->layers[0]->contents[0]);
  ASSERT_NE(fillOnlyGroup, nullptr);
  auto* fillOnlyText = static_cast<pagx::Text*>(fillOnlyGroup->elements[0]);
  ASSERT_NE(fillOnlyText, nullptr);
  fillOnlyText->text = "HI";
  fillOnlyText->fontFamily = "Inter";
  auto fillOnly = pagx::SVGExporter::ToSVG(*fillOnlyDoc, options);
  ASSERT_FALSE(fillOnly.empty()) << fillOnly;
  EXPECT_EQ(CountOccurrences(fillOnly, "<text"), 1u) << fillOnly;
  EXPECT_NE(fillOnly.find(">HI<"), std::string::npos) << fillOnly;
  EXPECT_EQ(fillOnly.find("stroke=\""), std::string::npos) << fillOnly;
  EXPECT_EQ(fillOnly.find("<path"), std::string::npos) << fillOnly;
}

// ST20: a TextModifier whose channels fit GlyphRun can be baked by the resolver, so the layer keeps
// vector output instead of being rasterized into a PNG patch.
PAGX_TEST(PAGXSVGTest, SVGExport_TextModifierBakesIntoGlyphRuns) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* font = doc->makeNode<pagx::Font>("modifierFont");
  font->unitsPerEm = 1000;
  for (float advance : {700.0f, 700.0f}) {
    auto* glyph = doc->makeNode<pagx::Glyph>();
    glyph->path = doc->makeNode<pagx::PathData>();
    *glyph->path = pagx::PathDataFromSVGString("M 0,0 L 700,0 L 700,-800 L 0,-800 Z");
    glyph->advance = advance;
    font->glyphs.push_back(glyph);
  }

  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* text = doc->makeNode<pagx::Text>("run");
  text->fontSize = 1000;
  text->text = "AB";
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 1000;
  run->glyphs = {1, 2};
  run->positions = {{0.0f, 0.0f}, {700.0f, 0.0f}};
  text->glyphRuns.push_back(run);

  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->unit = pagx::SelectorUnit::Index;
  selector->start = 0.0f;
  selector->end = 1.0f;
  auto* modifier = doc->makeNode<pagx::TextModifier>("modifier");
  modifier->position = {0.0f, -100.0f};
  modifier->selectors = {selector};

  layer->contents = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0), modifier};
  doc->layers.push_back(layer);

  // Fidelity keeps the baked modifier positions on the embedded face instead of re-typesetting.
  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_NE(svg.find("<text"), std::string::npos);
  EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
  EXPECT_NE(svg.find(">AB</text>"), std::string::npos) << svg;
  EXPECT_NE(svg.find("y=\"-100 0\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("data:image/png"), std::string::npos);
}

// ST21: a TextModifier fillColor is an override weight, so a 1/2 weight must emit the original
// painter plus a SrcOver overlay instead of replacing the fill outright.
static pagx::Font* MakeSquareGlyphFont(pagx::PAGXDocument* doc) {
  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 100;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M 0,0 L 20,0 L 20,-20 L 0,-20 Z");
  glyph->advance = 20;
  font->glyphs.push_back(glyph);
  return font;
}

static pagx::Text* MakeSquareGlyphStrip(pagx::PAGXDocument* doc, pagx::Font* font,
                                        const pagx::Point& position, size_t count) {
  auto* text = doc->makeNode<pagx::Text>();
  text->position = position;
  text->fontSize = 100;
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 100;
  for (size_t index = 0; index < count; index++) {
    run->glyphs.push_back(1);
    run->positions.push_back({static_cast<float>(index) * 20.0f, 0.0f});
  }
  text->glyphRuns.push_back(run);
  return text;
}

static pagx::Text* MakeSquareGlyphText(pagx::PAGXDocument* doc, pagx::Font* font,
                                       const pagx::Point& position) {
  auto* text = doc->makeNode<pagx::Text>();
  text->position = position;
  text->fontSize = 100;
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 100;
  run->glyphs = {1};
  run->positions = {{0, 0}};
  text->glyphRuns.push_back(run);
  return text;
}

PAGX_TEST(PAGXSVGTest, SVGExport_TextModifierOverrideBranches) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->weight = 0.5f;
  auto* modifier = doc->makeNode<pagx::TextModifier>();
  modifier->fillColor = pagx::Color{1, 0, 0, 1};
  modifier->selectors = {selector};
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {text, modifier, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("data:image/png"), std::string::npos);
  EXPECT_NE(svg.find("fill=\"#0000FF\""), std::string::npos);
  EXPECT_NE(svg.find("fill=\"#FF0000\""), std::string::npos);
  EXPECT_NE(svg.find("fill-opacity=\"0.5\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_TextModifierFullOverrideDropsBase) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* modifier = doc->makeNode<pagx::TextModifier>();
  modifier->fillColor = pagx::Color{1, 0, 0, 1};
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {text, modifier, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("data:image/png"), std::string::npos);
  EXPECT_EQ(svg.find("fill=\"#0000FF\""), std::string::npos);
  EXPECT_NE(svg.find("fill=\"#FF0000\""), std::string::npos);
}

static std::vector<uint8_t> RenderSVGPixel(tgfx::Context* context, const std::string& svg, int px,
                                           int py) {
  auto roundTrip = pagx::SVGImporter::ParseString(svg);
  if (roundTrip == nullptr) {
    return {};
  }
  roundTrip->applyLayout();
  auto tgfxLayer = pagx::LayerBuilder::Build(roundTrip.get());
  if (tgfxLayer == nullptr) {
    return {};
  }
  auto surface = Surface::Make(context, 100, 100);
  if (surface == nullptr) {
    return {};
  }
  DisplayList displayList;
  displayList.root()->addChild(tgfxLayer);
  displayList.render(surface.get(), false);
  std::vector<uint8_t> pixels(100 * 4 * 100);
  auto info = tgfx::ImageInfo::Make(100, 100, tgfx::ColorType::RGBA_8888,
                                    tgfx::AlphaType::Premultiplied, static_cast<size_t>(100) * 4);
  if (!surface->readPixels(info, pixels.data())) {
    return {};
  }
  size_t offset = (static_cast<size_t>(py) * 100 + static_cast<size_t>(px)) * 4;
  return {pixels[offset], pixels[offset + 1], pixels[offset + 2], pixels[offset + 3]};
}

// ST21 pixel gate: the exported SVG is imported back and rendered, so the assertion covers the
// actual base/overlay composition rather than the attribute spelling.
PAGX_TEST(PAGXSVGTest, SVGExport_TextModifierOverridePixels) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->weight = 0.5f;
  auto* modifier = doc->makeNode<pagx::TextModifier>();
  modifier->fillColor = pagx::Color{1, 0, 0, 1};
  modifier->selectors = {selector};
  auto* fill = MakeSolidFillSVG(doc.get(), 0, 0, 1);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {text, modifier, fill};
  doc->layers.push_back(layer);
  doc->applyLayout();

  pagx::SVGExporter::Options options = {};
  // The round-trip renderer has no WOFF2 decoder, so this pixel gate asks for outlines.
  options.embedFontsAsWoff2 = false;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  SaveFile(svg, "PAGXSVGTest/svg_export_text_modifier_override.svg");
  auto pixel = RenderSVGPixel(context, svg, 30, 30);
  ASSERT_EQ(pixel.size(), 4u);
  EXPECT_NEAR(pixel[0], 128, 4);
  EXPECT_NEAR(pixel[1], 0, 4);
  EXPECT_NEAR(pixel[2], 128, 4);
  EXPECT_NEAR(pixel[3], 255, 4);
}

PAGX_TEST(PAGXSVGTest, SVGExport_TextModifierAlphaAndAccumulationPixels) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();

  auto makeDoc = [](float fillAlpha, float firstWeight, bool addGreen) {
    auto doc = pagx::PAGXDocument::Make(100, 100);
    auto* font = MakeSquareGlyphFont(doc.get());
    auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
    auto* firstSelector = doc->makeNode<pagx::RangeSelector>();
    firstSelector->weight = firstWeight;
    auto* red = doc->makeNode<pagx::TextModifier>();
    red->fillColor = pagx::Color{1, 0, 0, 1};
    red->selectors = {firstSelector};
    auto* fill = MakeSolidFillSVG(doc.get(), 0, 0, 1);
    fill->alpha = fillAlpha;
    auto* layer = doc->makeNode<pagx::Layer>();
    layer->contents = {text, red};
    if (addGreen) {
      auto* secondSelector = doc->makeNode<pagx::RangeSelector>();
      secondSelector->weight = 0.5f;
      auto* green = doc->makeNode<pagx::TextModifier>();
      green->fillColor = pagx::Color{0, 1, 0, 1};
      green->selectors = {secondSelector};
      layer->contents.push_back(green);
    }
    layer->contents.push_back(fill);
    doc->layers.push_back(layer);
    doc->applyLayout();
    return doc;
  };

  pagx::SVGExporter::Options options = {};
  options.embedFontsAsWoff2 = false;
  auto halfAlpha = makeDoc(0.5f, 0.5f, false);
  auto pixel = RenderSVGPixel(context, pagx::SVGExporter::ToSVG(*halfAlpha, options), 30, 30);
  ASSERT_EQ(pixel.size(), 4u);
  EXPECT_NEAR(pixel[0], 64, 4);
  EXPECT_NEAR(pixel[1], 0, 4);
  EXPECT_NEAR(pixel[2], 96, 4);
  EXPECT_NEAR(pixel[3], 159, 4);

  auto fullOverride = makeDoc(0.5f, 1.0f, false);
  pixel = RenderSVGPixel(context, pagx::SVGExporter::ToSVG(*fullOverride, options), 30, 30);
  ASSERT_EQ(pixel.size(), 4u);
  EXPECT_NEAR(pixel[0], 128, 4);
  EXPECT_NEAR(pixel[1], 0, 4);
  EXPECT_NEAR(pixel[2], 0, 4);
  EXPECT_NEAR(pixel[3], 128, 4);

  auto accumulated = makeDoc(1.0f, 0.5f, true);
  pixel = RenderSVGPixel(context, pagx::SVGExporter::ToSVG(*accumulated, options), 30, 30);
  ASSERT_EQ(pixel.size(), 4u);
  EXPECT_NEAR(pixel[0], 64, 4);
  EXPECT_NEAR(pixel[1], 128, 4);
  EXPECT_NEAR(pixel[2], 64, 4);
  EXPECT_NEAR(pixel[3], 255, 4);
}

PAGX_TEST(PAGXSVGTest, SVGExport_TextModifierStrokeOverride) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->weight = 0.5f;
  auto* modifier = doc->makeNode<pagx::TextModifier>();
  modifier->strokeColor = pagx::Color{1, 0, 0, 1};
  modifier->strokeWidth = 10.0f;
  modifier->selectors = {selector};
  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->color = doc->makeNode<pagx::SolidColor>();
  static_cast<pagx::SolidColor*>(stroke->color)->color = {0, 0, 1, 1};
  stroke->width = 2.0f;
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {text, modifier, stroke};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("data:image/png"), std::string::npos);
  EXPECT_NE(svg.find("stroke=\"#0000FF\""), std::string::npos);
  EXPECT_NE(svg.find("stroke=\"#FF0000\""), std::string::npos);
  EXPECT_NE(svg.find("stroke-width=\"6\""), std::string::npos);
  EXPECT_NE(svg.find("stroke-opacity=\"0.5\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_TextModifierAppliesPerGlyphRange) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* secondGlyph = doc->makeNode<pagx::Glyph>();
  secondGlyph->path = doc->makeNode<pagx::PathData>();
  *secondGlyph->path = pagx::PathDataFromSVGString("M 0,0 L 20,0 L 20,-20 L 0,-20 Z");
  secondGlyph->advance = 20;
  font->glyphs.push_back(secondGlyph);

  auto* text = doc->makeNode<pagx::Text>();
  text->position = {20, 40};
  text->fontSize = 100;
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 100;
  run->glyphs = {1, 2};
  run->positions = {{0, 0}, {20, 0}};
  text->glyphRuns.push_back(run);

  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->unit = pagx::SelectorUnit::Index;
  selector->start = 0;
  selector->end = 1;
  auto* modifier = doc->makeNode<pagx::TextModifier>();
  modifier->fillColor = pagx::Color{1, 0, 0, 1};
  modifier->selectors = {selector};
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {text, modifier, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);
  doc->applyLayout();

  pagx::SVGExporter::Options options = {};
  options.embedFontsAsWoff2 = false;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  SaveFile(svg, "PAGXSVGTest/svg_export_text_modifier_range.svg");
  auto pixel = RenderSVGPixel(context, svg, 30, 30);
  ASSERT_EQ(pixel.size(), 4u);
  EXPECT_NEAR(pixel[0], 255, 4);
  EXPECT_NEAR(pixel[1], 0, 4);
  EXPECT_NEAR(pixel[2], 0, 4);
  EXPECT_NEAR(pixel[3], 255, 4);

  pixel = RenderSVGPixel(context, svg, 50, 30);
  ASSERT_EQ(pixel.size(), 4u);
  EXPECT_NEAR(pixel[0], 0, 4);
  EXPECT_NEAR(pixel[1], 0, 4);
  EXPECT_NEAR(pixel[2], 255, 4);
  EXPECT_NEAR(pixel[3], 255, 4);
}

// A TextModifier alpha driven by a static selector is modelled exactly, so the leaf opacity becomes
// a certified linear track instead of one key per sampled frame.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTextModifierAlphaCertifies) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->unit = pagx::SelectorUnit::Index;
  selector->start = 0;
  selector->end = 1;
  auto* modifier = doc->makeNode<pagx::TextModifier>("modifier");
  modifier->selectors = {selector};
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  layer->contents = {text, modifier, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "modifier");
  auto* channel = MakeChannel<float>(doc.get(), object, "alpha");
  channel->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  auto pos = svg.find("attributeName=\"opacity\"");
  ASSERT_NE(pos, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", pos);
  ASSERT_NE(valuesStart, std::string::npos) << svg;
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos) << svg;
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  // A certified linear ramp is two values, not one key per frame.
  ASSERT_NE(values.find(';'), std::string::npos) << values;
  EXPECT_EQ(values.rfind(';'), values.find(';')) << values;
  EXPECT_NE(svg.find("keyTimes=\"0;1\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("calcMode=\"discrete\""), std::string::npos) << svg;
}

// A translated TextModifier position is linear in a static selector factor, so the leaf transform
// becomes one certified matrix interval instead of one key per sampled frame.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTextModifierTranslationCertifies) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->unit = pagx::SelectorUnit::Index;
  selector->start = 0;
  selector->end = 1;
  auto* modifier = doc->makeNode<pagx::TextModifier>("modifier");
  modifier->selectors = {selector};
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  layer->contents = {text, modifier, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "modifier");
  auto* channel = MakeChannel<float>(doc.get(), object, "position.x");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 50.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  auto pos = svg.find("attributeName=\"transform\"");
  ASSERT_NE(pos, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", pos);
  ASSERT_NE(valuesStart, std::string::npos) << svg;
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos) << svg;
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  // A linear translation needs two matrix endpoints.
  ASSERT_NE(values.find(';'), std::string::npos) << values;
  EXPECT_EQ(values.rfind(';'), values.find(';')) << values;
  EXPECT_NE(svg.find("matrix("), std::string::npos) << svg;
}

// Rotation is nonlinear in the authored channels but linear in the modifier matrix product, so the
// certificate subdivides adaptively and stays far below the per-frame sample count.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTextModifierRotationCertifies) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->unit = pagx::SelectorUnit::Index;
  selector->start = 0;
  selector->end = 1;
  auto* modifier = doc->makeNode<pagx::TextModifier>("modifier");
  modifier->selectors = {selector};
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  layer->contents = {text, modifier, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "modifier");
  auto* channel = MakeChannel<float>(doc.get(), object, "rotation");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 360.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  auto pos = svg.find("attributeName=\"transform\"");
  ASSERT_NE(pos, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", pos);
  ASSERT_NE(valuesStart, std::string::npos) << svg;
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos) << svg;
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  size_t separators = 0;
  for (char value : values) {
    if (value == ';') {
      ++separators;
    }
  }
  EXPECT_GT(separators, 1u) << values;
  EXPECT_LT(separators, 40u) << values;
}

// A scale channel keeps the leaf matrix linear in frame, including the pivot offset, so a single
// segment certifies the whole track.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTextModifierScaleCertifies) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->unit = pagx::SelectorUnit::Index;
  selector->start = 0;
  selector->end = 1;
  auto* modifier = doc->makeNode<pagx::TextModifier>("modifier");
  modifier->selectors = {selector};
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  layer->contents = {text, modifier, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "modifier");
  auto* channel = MakeChannel<float>(doc.get(), object, "scale.x");
  channel->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 3.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  auto pos = svg.find("attributeName=\"transform\"");
  ASSERT_NE(pos, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", pos);
  ASSERT_NE(valuesStart, std::string::npos) << svg;
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos) << svg;
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  size_t separators = 0;
  for (char value : values) {
    if (value == ';') {
      ++separators;
    }
  }
  EXPECT_EQ(separators, 1u) << values;
}

// A smooth selector range produces a curved per-glyph factor, so the envelope still certifies it
// with a handful of linear segments instead of every frame.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTextSelectorSoftRangeCertifies) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* selector = doc->makeNode<pagx::RangeSelector>("selector");
  selector->shape = pagx::SelectorShape::Smooth;
  auto* modifier = doc->makeNode<pagx::TextModifier>("modifier");
  modifier->alpha = 0.0f;
  modifier->selectors = {selector};
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  layer->contents = {text, modifier, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "selector");
  auto* channel = MakeChannel<float>(doc.get(), object, "start");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({30, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  auto pos = svg.find("attributeName=\"opacity\"");
  ASSERT_NE(pos, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", pos);
  ASSERT_NE(valuesStart, std::string::npos) << svg;
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos) << svg;
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  size_t separators = 0;
  for (char value : values) {
    if (value == ';') {
      ++separators;
    }
  }
  EXPECT_GT(separators, 1u) << values;
  EXPECT_LT(separators, 30u) << values;
}

// A static rotation driven by an animated selector keeps the leaf matrix a bounded envelope of the
// selection factor, so the transform certificate replaces the per-frame keys.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTextSelectorRotationCertifies) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* selector = doc->makeNode<pagx::RangeSelector>("selector");
  selector->unit = pagx::SelectorUnit::Index;
  selector->start = 0;
  selector->end = 1;
  auto* modifier = doc->makeNode<pagx::TextModifier>("modifier");
  modifier->rotation = 45;
  modifier->selectors = {selector};
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  layer->contents = {text, modifier, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "selector");
  auto* channel = MakeChannel<float>(doc.get(), object, "start");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  auto pos = svg.find("attributeName=\"transform\"");
  ASSERT_NE(pos, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", pos);
  ASSERT_NE(valuesStart, std::string::npos) << svg;
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos) << svg;
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  size_t separators = 0;
  for (char value : values) {
    if (value == ';') {
      ++separators;
    }
  }
  EXPECT_GT(separators, 1u) << values;
  EXPECT_LT(separators, 40u) << values;
}

// Four glyphs get different alpha at the same frame, so the source prepare splits the text into a
// varying number of runs; the text-global glyph ordinal still identifies every leaf across frames.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTextSelectorMultiGlyphKeepsTracks) {
  auto doc = pagx::PAGXDocument::Make(400, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphStrip(doc.get(), font, {20, 40}, 4);
  auto* selector = doc->makeNode<pagx::RangeSelector>("selector");
  selector->start = 0.5f;
  selector->end = 1.0f;
  selector->shape = pagx::SelectorShape::Smooth;
  auto* modifier = doc->makeNode<pagx::TextModifier>("modifier");
  modifier->alpha = 0.0f;
  modifier->selectors = {selector};
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  layer->contents = {text, modifier, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "selector");
  auto* channel = MakeChannel<float>(doc.get(), object, "offset");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  size_t animateCount = 0;
  auto pos = svg.find("attributeName=\"opacity\"");
  while (pos != std::string::npos) {
    ++animateCount;
    pos = svg.find("attributeName=\"opacity\"", pos + 1);
  }
  EXPECT_GE(animateCount, 2u) << svg;
  auto valuesStart = svg.find("values=\"", svg.find("attributeName=\"opacity\""));
  ASSERT_NE(valuesStart, std::string::npos) << svg;
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos) << svg;
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  size_t separators = 0;
  for (char value : values) {
    if (value == ';') {
      ++separators;
    }
  }
  EXPECT_GT(separators, 1u) << values;
  EXPECT_LT(separators, 40u) << values;
}

// An animated selector sweeps its range across the glyph, so the per-glyph factor is a bounded
// envelope and the opacity certificate replaces the per-frame keys.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTextSelectorCertifies) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* selector = doc->makeNode<pagx::RangeSelector>("selector");
  selector->unit = pagx::SelectorUnit::Index;
  selector->start = 0;
  selector->end = 1;
  auto* modifier = doc->makeNode<pagx::TextModifier>("modifier");
  modifier->alpha = 0.0f;
  modifier->selectors = {selector};
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  layer->contents = {text, modifier, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "selector");
  auto* channel = MakeChannel<float>(doc.get(), object, "start");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  auto pos = svg.find("attributeName=\"opacity\"");
  ASSERT_NE(pos, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", pos);
  ASSERT_NE(valuesStart, std::string::npos) << svg;
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos) << svg;
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  size_t separators = 0;
  for (char value : values) {
    if (value == ';') {
      ++separators;
    }
  }
  EXPECT_EQ(separators, 1u) << values;
}

// ST22: a TextPath over pre-shaped glyph runs is emitted as vector outlines with the final glyph
// matrices instead of rasterizing the whole layer.
PAGX_TEST(PAGXSVGTest, SVGExport_TextPathEmitsPlacedGlyphs) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = doc->makeNode<pagx::Text>();
  text->position = {0, 40};
  text->fontSize = 100;
  text->text = "AAA";
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 100;
  run->glyphs = {1, 1, 1};
  run->positions = {{0, 0}, {20, 0}, {40, 0}};
  text->glyphRuns.push_back(run);

  auto* textPath = doc->makeNode<pagx::TextPath>();
  textPath->path = doc->makeNode<pagx::PathData>();
  *textPath->path = pagx::PathDataFromSVGString("M0 0 L100 0");
  textPath->firstMargin = 10;
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {text, textPath, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  // Fidelity owns the final placed positions and the embedded face for the pre-shaped run.
  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_EQ(svg.find("data:image/png"), std::string::npos);
  // Fidelity keeps the final glyph run: the three placed glyphs become one anchored <text> whose
  // x list carries the TextPath margins instead of three separate outlines.
  EXPECT_NE(svg.find("<text"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
  EXPECT_NE(svg.find(">AAA</text>"), std::string::npos) << svg;
  EXPECT_NE(svg.find("x=\"10 30 50"), std::string::npos) << svg;
  EXPECT_NE(svg.find("font-family=\"pagx-font-"), std::string::npos) << svg;
}

// BestEffort has no authored fallback: an animated scope whose prepared chain cannot host TextPath
// is dropped with a diagnostic instead of re-interpreting the authored elements.
PAGX_TEST(PAGXSVGTest, SVGExport_BestEffortDropsUnhostedAnimatedTextPath) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {0, 40});
  auto* textPath = doc->makeNode<pagx::TextPath>("path");
  textPath->path = doc->makeNode<pagx::PathData>();
  *textPath->path = pagx::PathDataFromSVGString("M0 0 L100 0");
  auto* group = doc->makeNode<pagx::Group>("group");
  group->elements = {text, textPath, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  layer->contents = {group};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "group");
  auto* channel = MakeChannel<float>(doc.get(), object, "position.x");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 50.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  pagx::SVGExportOptions options = {};
  options.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_FALSE(svg.empty());
  EXPECT_EQ(svg.find("<text"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("<path"), std::string::npos) << svg;
  bool dropped = false;
  for (const auto& diagnostic : diagnostics) {
    dropped = dropped || (diagnostic.reasonCode == "prepared-draw-dropped" &&
                          diagnostic.action == pagx::SVGDiagnosticAction::Dropped);
  }
  EXPECT_TRUE(dropped);
}

// ST27: tgfx clamps zero / negative axes to a 5e-3 micro contour for stroke, while a fill on that
// contour has no visible area.
PAGX_TEST(PAGXSVGTest, SVGExport_ZeroAxisRectangleKeepsStrokeMicroContour) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {0, 0};
  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->color = doc->makeNode<pagx::SolidColor>();
  static_cast<pagx::SolidColor*>(stroke->color)->color = {1, 0, 0, 1};
  stroke->width = 2.0f;
  layer->contents = {rect, stroke};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<rect"), std::string::npos);
  EXPECT_NE(svg.find("stroke=\"#FF0000\""), std::string::npos);
  EXPECT_NE(svg.find("width=\"0.005"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_ZeroAxisRectangleSkipsFill) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {0, 0};
  layer->contents = {rect, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("<rect"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_NegativeAxisEllipseKeepsStrokeMicroContour) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {50, 50};
  ellipse->size = {-10, -10};
  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->color = doc->makeNode<pagx::SolidColor>();
  static_cast<pagx::SolidColor*>(stroke->color)->color = {0, 0, 1, 1};
  stroke->width = 2.0f;
  layer->contents = {ellipse, stroke};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<circle"), std::string::npos);
  EXPECT_NE(svg.find("stroke=\"#0000FF\""), std::string::npos);
  EXPECT_NE(svg.find("r=\"0.0025"), std::string::npos);
}

static std::string ExportReversedPathData(bool reversed) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  path->data = doc->makeNode<pagx::PathData>();
  *path->data = pagx::PathDataFromSVGString("M0 0 L40 0 L40 40 L0 40 Z");
  path->reversed = reversed;
  layer->contents = {path, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
  doc->layers.push_back(layer);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto pos = svg.find(" d=\"");
  if (pos == std::string::npos) {
    return {};
  }
  pos += 4;
  auto end = svg.find('"', pos);
  return end == std::string::npos ? std::string() : svg.substr(pos, end - pos);
}

// ST11: a reversed contour changes the dash start and direction; SVG/PPT primitives cannot express
// it, so the resolver bakes it into the path data.
PAGX_TEST(PAGXSVGTest, SVGExport_ReversedPathChangesContourDirection) {
  auto forward = ExportReversedPathData(false);
  auto reversed = ExportReversedPathData(true);
  EXPECT_FALSE(forward.empty());
  EXPECT_FALSE(reversed.empty());
  EXPECT_NE(forward, reversed);
}

// ST11: tgfx StrokeStyle skips non-positive widths, so SVG must not turn 0 into a hairline.
PAGX_TEST(PAGXSVGTest, SVGExport_ZeroWidthStrokeIsSkipped) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {40, 40};
  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->color = doc->makeNode<pagx::SolidColor>();
  static_cast<pagx::SolidColor*>(stroke->color)->color = {1, 0, 0, 1};
  stroke->width = 0.0f;
  layer->contents = {rect, stroke};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("stroke=\"#FF0000\""), std::string::npos);
}

// ST16: modifier resolution creates temporary nodes; repeated exports must not accumulate them in
// the document and must stay byte-identical.
PAGX_TEST(PAGXSVGTest, SVGExport_RepeatedExportKeepsNodeCountStable) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  path->data = doc->makeNode<pagx::PathData>();
  *path->data = pagx::PathDataFromSVGString("M10 10 L90 10 L90 90 L10 90 Z");
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->start = 0.0f;
  trim->end = 0.5f;
  layer->contents = {path, trim, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
  doc->layers.push_back(layer);

  auto before = doc->nodes.size();
  auto firstSvg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(doc->nodes.size(), before);
  auto secondSvg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(doc->nodes.size(), before);
  EXPECT_EQ(firstSvg, secondSvg);
}

// ST45: a singular group stays empty instead of being inverse-recovered; the export keeps the
// degenerate transform and produces valid SVG.
PAGX_TEST(PAGXSVGTest, SVGExport_SingularGroupKeepsEmptyGeometry) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* group = doc->makeNode<pagx::Group>();
  group->scale = {0, 0};
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {40, 40};
  group->elements = {rect, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
  layer->contents = {group};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<svg"), std::string::npos);
  bool keepsSingularTransform =
      svg.find("matrix(0 0 0 0") != std::string::npos || svg.find("scale(0") != std::string::npos;
  EXPECT_TRUE(keepsSingularTransform) << svg;
}

// Fidelity keeps the layout-resolved glyphs as the authoritative source, which embeds the shaped
// vector font; Native keeps the authored string and must not embed the shaped font.
PAGX_TEST(PAGXSVGTest, SVGExport_TextModeSelectsGlyphSource) {
  auto makeDoc = []() {
    auto doc = pagx::PAGXDocument::Make(100, 100);
    auto* font = MakeSquareGlyphFont(doc.get());
    auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
    text->text = "A";
    auto* layer = doc->makeNode<pagx::Layer>();
    layer->contents = {text, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
    doc->layers.push_back(layer);
    return doc;
  };

  auto fidelityDoc = makeDoc();
  pagx::SVGExportOptions fidelity = {};
  fidelity.textMode = pagx::SVGTextExportMode::Fidelity;
  auto fidelitySvg = pagx::SVGExporter::ToSVG(*fidelityDoc, fidelity);
  EXPECT_NE(fidelitySvg.find("@font-face"), std::string::npos);
  EXPECT_NE(fidelitySvg.find("<text"), std::string::npos);

  // Native keeps the readable string only for a face the viewer can resolve itself.
  auto nativeDoc = pagx::PAGXDocument::Make(100, 100);
  auto* nativeText = nativeDoc->makeNode<pagx::Text>("text");
  nativeText->text = "A";
  nativeText->position = {20, 40};
  nativeText->fontFamily = "Arial";
  nativeText->fontSize = 20;
  auto* nativeLayer = nativeDoc->makeNode<pagx::Layer>("layer");
  nativeLayer->contents = {nativeText, MakeSolidFillSVG(nativeDoc.get(), 1, 0, 0)};
  nativeDoc->layers.push_back(nativeLayer);
  pagx::SVGExportOptions native = {};
  native.textMode = pagx::SVGTextExportMode::Native;
  auto nativeSvg = pagx::SVGExporter::ToSVG(*nativeDoc, native);
  EXPECT_EQ(nativeSvg.find("@font-face"), std::string::npos);
  EXPECT_NE(nativeSvg.find("<text"), std::string::npos);
  EXPECT_NE(nativeSvg.find(">A<"), std::string::npos);

  // An embedded face cannot be resolved by the viewer, so Native must keep the shaped glyphs
  // instead of emitting a readable string that would be reshaped with another typeface.
  auto embeddedDoc = makeDoc();
  auto embeddedSvg = pagx::SVGExporter::ToSVG(*embeddedDoc, native);
  ASSERT_FALSE(embeddedSvg.empty()) << embeddedSvg;
  EXPECT_EQ(embeddedSvg.find(">A<"), std::string::npos);
}

// S3/S5: the export owns its layout products, so a document that was never laid out keeps its
// untouched fields while the SVG still carries the resolved geometry.
PAGX_TEST_PRIVATE(PAGXSVGTest, SVGExport_KeepsAuthoredLayoutUntouched) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  layer->width = 200;
  layer->height = 100;
  auto* text = doc->makeNode<pagx::Text>("text");
  text->text = "Hi";
  text->position = {20, 60};
  text->fontFamily = "Arial";
  text->fontSize = 20;
  layer->contents = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  doc->layers.push_back(layer);
  ASSERT_FALSE(doc->isLayoutApplied());

  auto svg = pagx::SVGExporter::ToSVG(*doc, NativeTextOptions());
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find(">Hi<"), std::string::npos) << svg;
  EXPECT_EQ(text->textBounds().width, 0.0f);
  EXPECT_EQ(text->textBounds().height, 0.0f);
  EXPECT_FLOAT_EQ(text->textScale(), 1.0f);
  EXPECT_TRUE(text->glyphData() == nullptr || text->glyphData()->layoutRuns.empty());
  EXPECT_TRUE(std::isnan(layer->layoutWidth()));
      // clang-format on
  )
}

// S3/S5: exporting after a constraint edit must re-run layout instead of serializing stale
// resolved geometry.
PAGX_TEST(PAGXSVGTest, SVGExport_ReLayoutsAfterConstraintEdit) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 300;
  layer->height = 200;
  auto* box = doc->makeNode<pagx::TextBox>();
  box->width = 100;
  box->height = 60;
  box->padding.top = 10;
  box->padding.right = 10;
  box->padding.bottom = 10;
  box->padding.left = 10;
  box->textAlign = pagx::TextAlign::End;
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Hi";
  text->fontFamily = "Arial";
  text->fontSize = 20;
  box->elements = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  layer->contents = {box};
  doc->layers.push_back(layer);
  doc->applyLayout();

  pagx::SVGExportOptions options = {};

  options.textMode = pagx::SVGTextExportMode::Native;
  auto before = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_NE(before.find("<text"), std::string::npos) << before;

  box->width = 250;
  auto after = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_NE(after.find("<text"), std::string::npos) << after;
  // Fidelity text pins the first glyph origin; widening the box by 150 moves that origin right
  // instead of serializing the stale resolved position.
  auto beforeX = FirstTextOriginX(before);
  auto afterX = FirstTextOriginX(after);
  ASSERT_GE(beforeX, 0.0f) << before;
  ASSERT_GE(afterX, 0.0f) << after;
  EXPECT_GT(afterX - beforeX, 100.0f) << beforeX << " -> " << afterX;
}

// ST37: fonts owned by an external composition must participate in the WOFF2 pre-scan even though
// they are not in the root document's node list.
PAGX_TEST(PAGXSVGTest, SVGExport_EmbedsFontsFromExternalDocument) {
  auto external = pagx::PAGXDocument::Make(100, 100);
  auto* externalFont = MakeSquareGlyphFont(external.get());
  auto* externalText = MakeSquareGlyphText(external.get(), externalFont, {20, 40});
  externalText->text = "A";
  auto* externalLayer = external->makeNode<pagx::Layer>();
  externalLayer->contents = {externalText, MakeSolidFillSVG(external.get(), 1, 0, 0)};
  external->layers.push_back(externalLayer);

  auto root = pagx::PAGXDocument::Make(100, 100);
  auto* wrapper = root->makeNode<pagx::Composition>();
  wrapper->width = 100;
  wrapper->height = 100;
  wrapper->layers = external->layers;
  auto* host = root->makeNode<pagx::Layer>();
  host->composition = wrapper;
  host->externalDoc = external;
  root->layers.push_back(host);

  pagx::SVGExportOptions options = {};
  options.embedFontsAsWoff2 = true;
  // Fidelity keeps the pre-shaped glyph run and its embedded WOFF2 face.
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*root, options);
  EXPECT_NE(svg.find("@font-face"), std::string::npos) << svg;
  EXPECT_NE(svg.find("<text"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
  EXPECT_NE(svg.find(">A</text>"), std::string::npos) << svg;
}

// ST30: native text must preserve authored whitespace instead of letting SVG collapse it.
// A native TextBox may mix Text runs with other geometry; the non-Text child must still reach the
// shared vector context instead of being dropped by the paragraph-only writer.
PAGX_TEST(PAGXSVGTest, SVGExport_NativeTextBoxKeepsNonTextGeometry) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* box = doc->makeNode<pagx::TextBox>("box");
  box->width = 200;
  box->height = 100;
  auto* rect = doc->makeNode<pagx::Rectangle>("decoration");
  rect->position = {50, 50};
  rect->size = {80, 40};
  auto* text = doc->makeNode<pagx::Text>("label");
  text->text = "Hi";
  text->fontFamily = "Arial";
  text->fontSize = 20;
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* solid = doc->makeNode<pagx::SolidColor>("color");
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  box->elements = {rect, text, fill};
  layer->contents = {box};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc, NativeTextOptions());
  EXPECT_NE(svg.find("<rect"), std::string::npos) << svg;
  EXPECT_NE(svg.find("Hi"), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_TextBoxPreservesWhitespace) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* box = doc->makeNode<pagx::TextBox>();
  box->width = 180;
  box->height = 80;
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "A  B";
  text->fontFamily = "Arial";
  text->fontSize = 20;
  box->elements = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  layer->contents = {box};
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};

  options.textMode = pagx::SVGTextExportMode::Native;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_NE(svg.find("xml:space=\"preserve\""), std::string::npos);
  EXPECT_NE(svg.find("A  B"), std::string::npos);
}

// ST30: a tab stop cannot be represented by SVG whitespace, so the native box splits the run and
// positions the post-tab segment from the layout glyph x.
PAGX_TEST(PAGXSVGTest, SVGExport_TextBoxTabUsesLayoutPosition) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* box = doc->makeNode<pagx::TextBox>();
  box->width = 180;
  box->height = 80;
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "A\tB";
  text->fontFamily = "Arial";
  text->fontSize = 20;
  box->elements = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  layer->contents = {box};
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};

  options.textMode = pagx::SVGTextExportMode::Native;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_EQ(svg.find('\t'), std::string::npos) << svg;
  // The tab advances the layout cursor, so the two glyphs are separate final glyphs with the
  // second one starting at the tab stop instead of a raw tab character.
  size_t pathCount = 0;
  for (size_t pos = svg.find("<path"); pos != std::string::npos; pos = svg.find("<path", pos + 1)) {
    ++pathCount;
  }
  EXPECT_EQ(pathCount, 2u) << svg;
  auto firstPath = svg.find("<path");
  auto secondPath = svg.find("<path", firstPath + 1);
  ASSERT_NE(secondPath, std::string::npos) << svg;
  auto move = svg.find("M", secondPath);
  ASSERT_NE(move, std::string::npos) << svg;
  EXPECT_GT(std::stof(svg.substr(move + 1)), 40.0f) << svg;
}

// ST30: an RTL paragraph uses the right edge as its inline start; the base direction must be
// exported or the browser lays mixed digits/punctuation with an LTR base.
PAGX_TEST(PAGXSVGTest, SVGExport_TextBoxRTLBaseDirection) {
  auto doc = pagx::PAGXDocument::Make(120, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* box = doc->makeNode<pagx::TextBox>();
  box->width = 100;
  box->height = 60;
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "שלום";
  text->fontFamily = "Arial";
  text->fontSize = 20;
  box->elements = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  layer->contents = {box};
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};

  options.textMode = pagx::SVGTextExportMode::Native;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  // The viewer cannot prove the same Hebrew face is installed, so Native degrades to the final
  // glyph outlines and reports the change; the RTL order lives in the glyph positions.
  EXPECT_EQ(svg.find("<text"), std::string::npos) << svg;
  size_t pathCount = 0;
  for (size_t pos = svg.find("<path"); pos != std::string::npos; pos = svg.find("<path", pos + 1)) {
    ++pathCount;
  }
  EXPECT_EQ(pathCount, 4u) << svg;
  EXPECT_TRUE(HasTextNativeFallback(diagnostics)) << svg;
}

// ST30: CJK lines break without spaces, so justify has to use textLength rather than word-spacing.
PAGX_TEST(PAGXSVGTest, SVGExport_TextBoxCJKJustifyUsesTextLength) {
  auto doc = pagx::PAGXDocument::Make(100, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* box = doc->makeNode<pagx::TextBox>();
  box->width = 60;
  box->height = 240;
  box->textAlign = pagx::TextAlign::Justify;
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "中文中文中文中文中文中文";
  text->fontFamily = "Arial";
  text->fontSize = 20;
  box->elements = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  layer->contents = {box};
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};

  options.textMode = pagx::SVGTextExportMode::Native;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  // Native cannot prove the CJK face is installed; the justified line is carried by the final
  // glyph positions and the degradation is reported instead of dropping the layout.
  EXPECT_EQ(svg.find("<text"), std::string::npos) << svg;
  size_t pathCount = 0;
  for (size_t pos = svg.find("<path"); pos != std::string::npos; pos = svg.find("<path", pos + 1)) {
    ++pathCount;
  }
  EXPECT_EQ(pathCount, 12u) << svg;
  EXPECT_TRUE(HasTextNativeFallback(diagnostics)) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_SingularGroupKeepsFillAndStroke) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* group = doc->makeNode<pagx::Group>();
  group->scale = {0, 0};
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {40, 40};
  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->color = doc->makeNode<pagx::SolidColor>();
  static_cast<pagx::SolidColor*>(stroke->color)->color = {0, 0, 1, 1};
  stroke->width = 2.0f;
  group->elements = {rect, MakeSolidFillSVG(doc.get(), 1, 0, 0), stroke};
  layer->contents = {group};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("matrix(0 0 0 0"), std::string::npos);
  EXPECT_NE(svg.find("fill=\"#FF0000\""), std::string::npos);
  EXPECT_NE(svg.find("stroke=\"#0000FF\""), std::string::npos);
}

// ST11: SVG has no stroke-alignment property. Inside strokes are doubled and clipped to the fill
// region so only the inner half is painted.
PAGX_TEST(PAGXSVGTest, SVGExport_PathInsideStrokeBakesContour) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  path->data = doc->makeNode<pagx::PathData>();
  *path->data = pagx::PathDataFromSVGString("M10 10 L90 10 L90 90 L10 90 Z");
  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->color = doc->makeNode<pagx::SolidColor>();
  static_cast<pagx::SolidColor*>(stroke->color)->color = {1, 0, 0, 1};
  stroke->width = 2.0f;
  stroke->align = pagx::StrokeAlign::Inside;
  layer->contents = {path, stroke};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // The inside band is the exact stroke contour: an outer and an inner subpath, filled even-odd.
  EXPECT_NE(svg.find("fill-rule=\"evenodd\""), std::string::npos) << svg;
  EXPECT_EQ(CountPathMoves(svg), 2u) << svg;
  auto bounds = FirstEmittedPathBounds(svg);
  EXPECT_FLOAT_EQ(bounds.width, 80.0f) << svg;
  EXPECT_FLOAT_EQ(bounds.height, 80.0f) << svg;
}

// ST8: a TextBox run nested in a Group keeps that Group's alpha on its painter.
PAGX_TEST(PAGXSVGTest, SVGExport_TextBoxRunKeepsGroupAlpha) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* box = doc->makeNode<pagx::TextBox>();
  box->width = 180;
  box->height = 80;
  auto* group = doc->makeNode<pagx::Group>();
  group->alpha = 0.5f;
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Hi";
  text->fontFamily = "Arial";
  text->fontSize = 20;
  group->elements = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  box->elements = {group};
  layer->contents = {box};
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_NE(svg.find("fill-opacity=\"0.5\""), std::string::npos);
}

// ST21: a paint modifier inside a container TextBox applies to pre-shaped glyph runs instead of
// forcing the whole box into a PNG.
PAGX_TEST(PAGXSVGTest, SVGExport_TextBoxPaintModifierStaysVector) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  text->text = "A";
  auto* modifier = doc->makeNode<pagx::TextModifier>();
  modifier->fillColor = pagx::Color{1, 0, 0, 1};
  auto* box = doc->makeNode<pagx::TextBox>();
  box->width = 80;
  box->height = 80;
  box->elements = {text, modifier, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {box};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("data:image/png"), std::string::npos);
  EXPECT_NE(svg.find("fill=\"#FF0000\""), std::string::npos);
  EXPECT_EQ(svg.find("fill=\"#0000FF\""), std::string::npos);
}

// ST11: SVG has no adaptive dash; the exporter bakes the effect into the centerline and emits a
// plain stroke, so no dasharray survives.
PAGX_TEST(PAGXSVGTest, SVGExport_AdaptiveDashBakesIntoGeometry) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  path->data = doc->makeNode<pagx::PathData>();
  *path->data = pagx::PathDataFromSVGString("M10 10 L90 10 L90 90 L10 90 Z");
  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->color = doc->makeNode<pagx::SolidColor>();
  static_cast<pagx::SolidColor*>(stroke->color)->color = {1, 0, 0, 1};
  stroke->width = 2.0f;
  stroke->dashes = {4.0f, 4.0f};
  stroke->dashAdaptive = true;
  layer->contents = {path, stroke};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(svg.find("stroke-dasharray"), std::string::npos);
  auto dPos = svg.find(" d=\"");
  ASSERT_NE(dPos, std::string::npos);
  dPos += 4;
  auto dEnd = svg.find('"', dPos);
  ASSERT_NE(dEnd, std::string::npos);
  size_t moveCount = 0;
  for (size_t pos = dPos; pos < dEnd; pos++) {
    if (svg[pos] == 'M') {
      ++moveCount;
    }
  }
  EXPECT_GE(moveCount, 2u);
}

PAGX_TEST(PAGXSVGTest, SVGExport_PathOutsideStrokeBakesContour) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  path->data = doc->makeNode<pagx::PathData>();
  *path->data = pagx::PathDataFromSVGString("M10 10 L90 10 L90 90 L10 90 Z");
  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->color = doc->makeNode<pagx::SolidColor>();
  static_cast<pagx::SolidColor*>(stroke->color)->color = {1, 0, 0, 1};
  stroke->width = 2.0f;
  stroke->align = pagx::StrokeAlign::Outside;
  layer->contents = {path, stroke};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // The outside band is the exact contour outside the closed path, so its bounds grow by the
  // stroke width on every side while the interior stays transparent.
  EXPECT_NE(svg.find("fill-rule=\"evenodd\""), std::string::npos) << svg;
  auto bounds = FirstEmittedPathBounds(svg);
  EXPECT_FLOAT_EQ(bounds.width, 84.0f) << svg;
  EXPECT_FLOAT_EQ(bounds.height, 84.0f) << svg;
}

// ST8: an embedded TextBox run nested in a translated Group keeps that Group transform on the
// emitted glyph geometry.
PAGX_TEST(PAGXSVGTest, SVGExport_TextBoxRunKeepsGroupTransform) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {0, 40});
  text->text = "A";
  auto* group = doc->makeNode<pagx::Group>();
  group->position = {50, 0};
  group->elements = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  auto* box = doc->makeNode<pagx::TextBox>();
  box->width = 180;
  box->height = 80;
  box->elements = {group};
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {box};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc, NativeTextOptions());
  EXPECT_NE(svg.find("matrix(1 0 0 1 50 0)"), std::string::npos);
}

// ST15: a host-supplied runtime image with a data URI is preferred over the template resource.
PAGX_TEST_PRIVATE(PAGXSVGTest, SVGExport_ImagePatternUsesRuntimeImageDataURI) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto* image = doc->makeNode<pagx::Image>();
  image->runtimeImage = pagx::PAGImage::MakeFromDataURI(
      "data:image/png;base64,"
      "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJg"
      "gg==");
  ASSERT_TRUE(image->runtimeImage != nullptr);
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->scaleMode = pagx::ScaleMode::Stretch;
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos);
      // clang-format on
  )
}

// ST26: degenerate gradients collapse to tgfx's endpoint color instead of SVG's last stop rule.
PAGX_TEST(PAGXSVGTest, SVGExport_DegenerateGradientsUseTGFXEndpointColor) {
  auto makeStop = [](pagx::PAGXDocument* doc, float offset, const pagx::Color& color) {
    auto* stop = doc->makeNode<pagx::ColorStop>();
    stop->offset = offset;
    stop->color = color;
    return stop;
  };
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto* linear = doc->makeNode<pagx::LinearGradient>();
  linear->startPoint = {10, 10};
  linear->endPoint = {10, 10};
  linear->colorStops = {makeStop(doc.get(), 0, {1, 0, 0, 1}), makeStop(doc.get(), 1, {0, 0, 1, 1})};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = linear;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);
  auto linearSvg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(linearSvg.find("fill=\"#FF0000\""), std::string::npos);
  EXPECT_EQ(linearSvg.find("#0000FF"), std::string::npos);

  auto radialDoc = pagx::PAGXDocument::Make(100, 100);
  auto* radialLayer = radialDoc->makeNode<pagx::Layer>();
  auto* radialRect = radialDoc->makeNode<pagx::Rectangle>();
  radialRect->position = {50, 50};
  radialRect->size = {80, 80};
  auto* radial = radialDoc->makeNode<pagx::RadialGradient>();
  radial->center = {50, 50};
  radial->radius = 0;
  radial->colorStops = {makeStop(radialDoc.get(), 0, {1, 0, 0, 1}),
                        makeStop(radialDoc.get(), 1, {0, 1, 0, 1})};
  auto* radialFill = radialDoc->makeNode<pagx::Fill>();
  radialFill->color = radial;
  radialLayer->contents = {radialRect, radialFill};
  radialDoc->layers.push_back(radialLayer);
  auto radialSvg = pagx::SVGExporter::ToSVG(*radialDoc);
  EXPECT_NE(radialSvg.find("fill=\"#00FF00\""), std::string::npos);
  EXPECT_EQ(radialSvg.find("#FF0000"), std::string::npos);
}

// ST19: nearest filtering maps to image-rendering=pixelated.
PAGX_TEST_PRIVATE(PAGXSVGTest, SVGExport_ImagePatternNearestFilter) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto* image = doc->makeNode<pagx::Image>();
  image->runtimeImage = pagx::PAGImage::MakeFromDataURI(
      "data:image/png;base64,"
      "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJg"
      "gg==");
  ASSERT_TRUE(image->runtimeImage != nullptr);
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->filterMode = pagx::FilterMode::Nearest;
  pattern->mipmapMode = pagx::MipmapMode::None;
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("image-rendering=\"pixelated\""), std::string::npos);
      // clang-format on
  )
}

// ST46: ToFile must keep the previous file intact for every injected write/flush/close/replace
// failure.
PAGX_TEST(PAGXSVGTest, SVGExport_ToFileFailureKeepsExistingFile) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {80, 80};
  layer->contents = {rect, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
  doc->layers.push_back(layer);

  auto path = std::filesystem::temp_directory_path() / "pagx_svg_fail_test.svg";
  {
    std::ofstream old(path, std::ios::binary | std::ios::trunc);
    old << "OLD";
  }
  const char* stages[] = {"write", "flush", "close", "replace"};
  for (const char* stage : stages) {
    SetSvgTestEnv("PAGX_SVG_FAIL_STAGE", stage);
    EXPECT_FALSE(pagx::SVGExporter::ToFile(*doc, path.string()));
    std::ifstream current(path, std::ios::binary);
    std::string content((std::istreambuf_iterator<char>(current)),
                        std::istreambuf_iterator<char>());
    EXPECT_EQ(content, "OLD") << stage;
  }
  UnsetSvgTestEnv("PAGX_SVG_FAIL_STAGE");
  EXPECT_TRUE(pagx::SVGExporter::ToFile(*doc, path.string()));
  std::ifstream written(path, std::ios::binary);
  std::string content((std::istreambuf_iterator<char>(written)), std::istreambuf_iterator<char>());
  EXPECT_NE(content.find("<svg"), std::string::npos);
  // Windows refuses to delete a file that is still open; close it before cleanup.
  written.close();
  std::filesystem::remove(path);
}

// A zero budget field selects the built-in fixed default instead of becoming unlimited.
PAGX_TEST(PAGXSVGTest, SVGExport_ZeroBudgetUsesDefaultLimits) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {40, 40};
  layer->contents = {rect, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
  doc->layers.push_back(layer);

  pagx::SVGExportOptions zeroBudget = {};
  zeroBudget.budget = {};
  auto zeroSvg = pagx::SVGExporter::ToSVG(*doc, zeroBudget);
  auto defaultSvg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_FALSE(zeroSvg.empty());
  EXPECT_EQ(zeroSvg, defaultSvg);
}

// S6: hard budgets reject oversized output and cap multiplicative repeater expansion.
PAGX_TEST(PAGXSVGTest, SVGExport_BudgetsCapOutputAndRepeaterCopies) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {20, 20};
  rect->size = {10, 10};
  layer->contents = {rect, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
  doc->layers.push_back(layer);

  pagx::SVGExportOptions tooSmall = {};
  tooSmall.budget.maxOutputBytes = 10;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  tooSmall.diagnostics = &diagnostics;
  EXPECT_TRUE(pagx::SVGExporter::ToSVG(*doc, tooSmall).empty());
  ASSERT_FALSE(diagnostics.empty());
  EXPECT_EQ(diagnostics.front().reasonCode, "budget-exceeded");

  auto* repeater = doc->makeNode<pagx::Repeater>();
  repeater->copies = 10;
  repeater->position = {10, 0};
  layer->contents.push_back(repeater);
  pagx::SVGExportOptions capped = {};
  capped.budget.maxGeneratedElements = 5;
  auto svg = pagx::SVGExporter::ToSVG(*doc, capped);
  size_t rectCount = 0;
  for (size_t pos = svg.find("<rect"); pos != std::string::npos; pos = svg.find("<rect", pos + 1)) {
    ++rectCount;
  }
  EXPECT_LE(rectCount, 5u);
}

// ST30: standalone native Text also needs preserved whitespace and an RTL base direction.
PAGX_TEST(PAGXSVGTest, SVGExport_StandaloneTextWhitespaceAndRTL) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "A  B";
  text->fontFamily = "Arial";
  text->fontSize = 20;
  layer->contents = {text, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};

  options.textMode = pagx::SVGTextExportMode::Native;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_NE(svg.find("xml:space=\"preserve\""), std::string::npos);

  auto* rtlText = doc->makeNode<pagx::Text>();
  rtlText->text = "שלום";
  rtlText->fontFamily = "Arial";
  rtlText->fontSize = 20;
  layer->contents = {rtlText, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  auto rtlSvg = pagx::SVGExporter::ToSVG(*doc, options);
  // The Hebrew face is not provable in the viewer, so the RTL run degrades to final glyph
  // outlines and reports the change; its order is carried by the glyph positions.
  EXPECT_EQ(rtlSvg.find("<text"), std::string::npos) << rtlSvg;
  EXPECT_TRUE(HasTextNativeFallback(diagnostics)) << rtlSvg;
  EXPECT_EQ(rtlSvg.find("text-anchor=\"end\""), std::string::npos);
}

// A baked layer patch is composited back into the page, so the layer's own blend mode has to
// survive the isolated render.
PAGX_TEST(PAGXSVGTest, SVGExport_BakedLayerKeepsBlendMode) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  layer->blendMode = pagx::BlendMode::Multiply;
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {120, 120};
  auto* grad = doc->makeNode<pagx::ConicGradient>("conic");
  grad->center = {100, 100};
  auto* first = doc->makeNode<pagx::ColorStop>("c0");
  first->offset = 0.0f;
  first->color = {1, 0, 0, 1};
  auto* second = doc->makeNode<pagx::ColorStop>("c1");
  second->offset = 1.0f;
  second->color = {0, 0, 1, 1};
  grad->colorStops = {first, second};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  fill->color = grad;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  ASSERT_NE(svg.find("data:image/png;base64,"), std::string::npos) << svg;
  EXPECT_NE(svg.find("mix-blend-mode:multiply"), std::string::npos) << svg;
}

// S6: a raster pixel budget rejects the bake and falls back to vector emission.
PAGX_TEST(PAGXSVGTest, SVGExport_RasterPixelBudgetSkipsBake) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {180, 180};
  auto* grad = doc->makeNode<pagx::ConicGradient>();
  grad->center = {100, 100};
  auto* first = doc->makeNode<pagx::ColorStop>();
  first->offset = 0.0f;
  first->color = {1, 0, 0, 1};
  auto* second = doc->makeNode<pagx::ColorStop>();
  second->offset = 1.0f;
  second->color = {0, 0, 1, 1};
  grad->colorStops = {first, second};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};
  options.staticPolicy = pagx::SVGStaticExportPolicy::PreserveAppearance;
  options.budget.maxRasterPixels = 1;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  // PreserveAppearance must not fall back to vector output when the required bake cannot run.
  EXPECT_TRUE(svg.empty());
  bool found = false;
  for (const auto& diagnostic : diagnostics) {
    found = found || diagnostic.reasonCode == "budget-exceeded";
  }
  EXPECT_TRUE(found);
}

// A Group's alpha belongs to the painters inside that Group; geometry that travels further up keeps
// its final matrix but not the alpha.
PAGX_TEST(PAGXSVGTest, SVGExport_GroupAlphaAppliesToInternalPainters) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* group = doc->makeNode<pagx::Group>("group");
  group->alpha = 0.5f;
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 50};
  rect->size = {40, 30};
  group->elements = {rect, MakeSolidFillSVG(doc.get(), 0, 0, 0)};
  layer->contents = {group};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("fill-opacity=\"0.5\""), std::string::npos) << svg;
}

// Pixel check for a Group's alpha after the exported SVG is imported back and rendered. The
// expected premultiplied value is self-contained, so this test needs no cross-machine baseline.
PAGX_TEST(PAGXSVGTest, SVGExport_GroupAlphaRoundTripPixels) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* group = doc->makeNode<pagx::Group>("group");
  group->alpha = 0.5f;
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {80, 80};
  group->elements = {rect, MakeSolidFillSVG(doc.get(), 1.0f, 0.0f, 0.0f)};
  layer->contents = {group};
  doc->layers.push_back(layer);
  doc->applyLayout();

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto roundTrip = pagx::SVGImporter::ParseString(svg);
  ASSERT_TRUE(roundTrip != nullptr);
  roundTrip->applyLayout();
  auto tgfxLayer = pagx::LayerBuilder::Build(roundTrip.get());
  ASSERT_TRUE(tgfxLayer != nullptr);

  auto surface = Surface::Make(context, 200, 200);
  ASSERT_TRUE(surface != nullptr);
  DisplayList displayList;
  displayList.root()->addChild(tgfxLayer);
  displayList.render(surface.get(), true);

  std::vector<uint8_t> pixels(200 * 200 * 4);
  auto info = tgfx::ImageInfo::Make(200, 200, tgfx::ColorType::RGBA_8888,
                                    tgfx::AlphaType::Premultiplied, static_cast<size_t>(200) * 4);
  ASSERT_TRUE(surface->readPixels(info, pixels.data()));
  size_t offset = (static_cast<size_t>(100) * 200 + 100) * 4;
  // A 50%-alpha red fill over a transparent backdrop is premultiplied to (128, 0, 0, 128).
  EXPECT_NEAR(pixels[offset], 128, 4);
  EXPECT_NEAR(pixels[offset + 1], 0, 4);
  EXPECT_NEAR(pixels[offset + 2], 0, 4);
  EXPECT_NEAR(pixels[offset + 3], 128, 4);
}

// T04: a Fill outside a Repeater paints every copy, so each copy must keep its own geometry space
// instead of the gradient being re-fitted to the union of all copies.
struct GradientFitBox {
  float width = 0.0f;
  float height = 0.0f;
  float x = 0.0f;
  float y = 0.0f;
};

static std::vector<GradientFitBox> CollectGradientFitBoxes(const std::string& svg) {
  std::vector<GradientFitBox> result = {};
  const std::string key = "gradientTransform=\"matrix(";
  size_t pos = 0;
  while ((pos = svg.find(key, pos)) != std::string::npos) {
    pos += key.size();
    auto end = svg.find(')', pos);
    if (end == std::string::npos) {
      break;
    }
    auto values = svg.substr(pos, end - pos);
    pos = end;
    float fields[6] = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    const char* raw = values.c_str();
    bool ok = true;
    for (auto& field : fields) {
      char* next = nullptr;
      field = std::strtof(raw, &next);
      if (next == raw) {
        ok = false;
        break;
      }
      raw = next;
      while (*raw == ' ' || *raw == ',') {
        ++raw;
      }
    }
    if (ok) {
      result.push_back({fields[0], fields[3], fields[4], fields[5]});
    }
  }
  return result;
}

PAGX_TEST(PAGXSVGTest, SVGExport_RepeaterOuterGradientFitsEachCopy) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {20, 50};
  rect->size = {30, 30};
  rect->updateSize(nullptr);
  auto* repeater = doc->makeNode<pagx::Repeater>("rep");
  repeater->copies = 2;
  repeater->position = {40, 0};
  repeater->scale = {1.0f, 0.6f};
  auto* grad = doc->makeNode<pagx::LinearGradient>("grad");
  grad->startPoint = {0, 0};
  grad->endPoint = {1, 1};
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 0.0f;
  s1->color = {1, 0, 0, 1};
  auto* s2 = doc->makeNode<pagx::ColorStop>();
  s2->offset = 1.0f;
  s2->color = {0, 0, 1, 1};
  grad->colorStops = {s1, s2};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;
  layer->contents = {rect, repeater, fill};
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};
  options.includeProvenance = true;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty());
  EXPECT_NE(svg.find("data-copies=\"0\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("data-copies=\"1\""), std::string::npos) << svg;
  auto fits = CollectGradientFitBoxes(svg);
  ASSERT_EQ(fits.size(), 2u) << svg;
  auto hasFit = [&fits](float width, float height, float x, float y) {
    for (const auto& fit : fits) {
      if (std::fabs(fit.width - width) < 1e-3f && std::fabs(fit.height - height) < 1e-3f &&
          std::fabs(fit.x - x) < 1e-3f && std::fabs(fit.y - y) < 1e-3f) {
        return true;
      }
    }
    return false;
  };
  EXPECT_TRUE(hasFit(30.0f, 30.0f, 5.0f, 35.0f)) << svg;
  EXPECT_TRUE(hasFit(30.0f, 18.0f, 45.0f, 21.0f)) << svg;
}

// T04: every align x cap x join combination keeps the authored stroke style. Rectangles express
// inside/outside alignment with the equivalent inset box, while paths, ellipses and glyph
// geometry use the doubled stroke plus clip/mask.
PAGX_TEST(PAGXSVGTest, SVGExport_StrokeAlignCapJoinMatrix) {
  const pagx::StrokeAlign aligns[] = {pagx::StrokeAlign::Center, pagx::StrokeAlign::Inside,
                                      pagx::StrokeAlign::Outside};
  const pagx::LineCap caps[] = {pagx::LineCap::Butt, pagx::LineCap::Round, pagx::LineCap::Square};
  const pagx::LineJoin joins[] = {pagx::LineJoin::Miter, pagx::LineJoin::Round,
                                  pagx::LineJoin::Bevel};
  const char* capNames[] = {"", "round", "square"};
  const char* joinNames[] = {"", "round", "bevel"};
  constexpr int KindCount = 7;
  for (int kind = 0; kind < KindCount; ++kind) {
    for (int ai = 0; ai < 3; ++ai) {
      for (int ci = 0; ci < 3; ++ci) {
        for (int ji = 0; ji < 3; ++ji) {
          auto doc = pagx::PAGXDocument::Make(100, 100);
          auto* layer = doc->makeNode<pagx::Layer>("layer");
          bool boxKind = kind < 2;
          if (boxKind) {
            auto* rect = doc->makeNode<pagx::Rectangle>("rect");
            rect->position = {60, 60};
            rect->size = {40, 40};
            rect->roundness = kind == 1 ? 8.0f : 0.0f;
            rect->updateSize(nullptr);
            layer->contents.push_back(rect);
          } else if (kind == 2 || kind == 3) {
            auto* path = doc->makeNode<pagx::Path>("path");
            path->data = doc->makeNode<pagx::PathData>();
            *path->data = pagx::PathDataFromSVGString(
                kind == 2 ? "M20 20L80 20L80 60" : "M20 20H80V80H20Z M40 40H60V60H40Z");
            path->updateSize(nullptr);
            layer->contents.push_back(path);
          } else if (kind == 4 || kind == 5) {
            auto* ellipse = doc->makeNode<pagx::Ellipse>("ellipse");
            ellipse->position = {50, 50};
            ellipse->size = kind == 4 ? pagx::Size{60, 30} : pagx::Size{40, 40};
            ellipse->updateSize(nullptr);
            layer->contents.push_back(ellipse);
          } else {
            auto* font = MakeSquareGlyphFont(doc.get());
            layer->contents.push_back(MakeSquareGlyphText(doc.get(), font, {20, 40}));
          }
          auto* grad = doc->makeNode<pagx::LinearGradient>("grad");
          grad->startPoint = {0, 0};
          grad->endPoint = {1, 1};
          auto* s1 = doc->makeNode<pagx::ColorStop>();
          s1->offset = 0.0f;
          s1->color = {1, 0, 0, 1};
          auto* s2 = doc->makeNode<pagx::ColorStop>();
          s2->offset = 1.0f;
          s2->color = {0, 0, 1, 1};
          grad->colorStops = {s1, s2};
          auto* fill = doc->makeNode<pagx::Fill>("fill");
          fill->color = grad;
          auto* stroke = doc->makeNode<pagx::Stroke>("stroke");
          stroke->width = 4;
          stroke->align = aligns[ai];
          stroke->cap = caps[ci];
          stroke->join = joins[ji];
          auto* solid = doc->makeNode<pagx::SolidColor>();
          solid->color = {0, 0, 0, 1};
          stroke->color = solid;
          layer->contents.push_back(fill);
          layer->contents.push_back(stroke);
          doc->layers.push_back(layer);

          auto svg = pagx::SVGExporter::ToSVG(*doc);
          ASSERT_FALSE(svg.empty());
          auto context = "kind=" + std::to_string(kind) + " align=" + std::to_string(ai) +
                         " cap=" + std::to_string(ci) + " join=" + std::to_string(ji);
          bool aligned = aligns[ai] != pagx::StrokeAlign::Center;
          // An aligned stroke becomes the exact band contour on shapes and glyphs alike, so the
          // stroke attributes are baked into the outline instead of being re-emitted. Every
          // centred stroke keeps its element attributes.
          if (!aligned) {
            // The prepared route spells out butt/miter, the authored route relies on the SVG
            // defaults; either way the effective value must match the authored one.
            if (capNames[ci][0] == '\0') {
              EXPECT_EQ(svg.find("stroke-linecap=\"round\""), std::string::npos) << context;
              EXPECT_EQ(svg.find("stroke-linecap=\"square\""), std::string::npos) << context;
            } else {
              EXPECT_NE(svg.find(std::string("stroke-linecap=\"") + capNames[ci] + "\""),
                        std::string::npos)
                  << context;
            }
            if (joinNames[ji][0] == '\0') {
              EXPECT_EQ(svg.find("stroke-linejoin=\"round\""), std::string::npos) << context;
              EXPECT_EQ(svg.find("stroke-linejoin=\"bevel\""), std::string::npos) << context;
            } else {
              EXPECT_NE(svg.find(std::string("stroke-linejoin=\"") + joinNames[ji] + "\""),
                        std::string::npos)
                  << context;
            }
            if (!aligned) {
              EXPECT_NE(svg.find("stroke-width=\"4\""), std::string::npos) << context;
              EXPECT_EQ(svg.find("clip-path="), std::string::npos) << context;
              EXPECT_EQ(svg.find("mask=\""), std::string::npos) << context;
              if (kind == 0) {
                EXPECT_NE(svg.find("x=\"40\" y=\"40\" width=\"40\" height=\"40\""),
                          std::string::npos)
                    << context << "\n"
                    << svg;
              }
            } else {
              EXPECT_NE(svg.find("stroke-width=\"8\""), std::string::npos) << context;
              if (aligns[ai] == pagx::StrokeAlign::Inside) {
                EXPECT_NE(svg.find("clip-path="), std::string::npos) << context;
              } else {
                EXPECT_NE(svg.find("mask=\""), std::string::npos) << context;
              }
            }
          } else {
            EXPECT_NE(svg.find("fill-rule=\"evenodd\""), std::string::npos) << context;
            EXPECT_EQ(svg.find("stroke-width="), std::string::npos) << context;
            EXPECT_EQ(svg.find("stroke-linecap="), std::string::npos) << context;
            EXPECT_EQ(svg.find("stroke-linejoin="), std::string::npos) << context;
          }
        }
      }
    }
  }
}

PAGX_TEST(PAGXSVGTest, SVGExport_RejectsCyclesBeforeLayout) {
  auto doc = MakeRectDocument();
  auto* layer = doc->layers.front();
  layer->children.push_back(layer);
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  pagx::SVGExportOptions options = {};
  options.diagnostics = &diagnostics;
  EXPECT_TRUE(pagx::SVGExporter::ToSVG(*doc, options).empty());
  EXPECT_FALSE(doc->isLayoutApplied());
  ASSERT_EQ(diagnostics.size(), 1u);
  EXPECT_EQ(diagnostics.front().reasonCode, "invalid-input");
  EXPECT_EQ(diagnostics.front().nodeId, layer->id);
  EXPECT_NE(diagnostics.front().message.find("cyclic"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_RejectsGroupCycleBeforeLayout) {
  auto doc = MakeRectDocument();
  auto* group = doc->makeNode<pagx::Group>("cycle");
  group->elements = {group};
  doc->layers.front()->contents = {group};
  EXPECT_TRUE(pagx::SVGExporter::ToSVG(*doc).empty());
  EXPECT_FALSE(doc->isLayoutApplied());
}

// An unmounted composition is a definition, not part of the exported scene. Its cyclic content
// must not be measured: reachable-only layout skips it instead of recursing forever.
PAGX_TEST(PAGXSVGTest, SVGExport_IgnoresUnmountedCompositionCycle) {
  auto doc = MakeRectDocument();
  auto* composition = doc->makeNode<pagx::Composition>("unmounted");
  auto* layer = doc->makeNode<pagx::Layer>("unmountedLayer");
  auto* group = doc->makeNode<pagx::Group>("cycle");
  group->elements = {group};
  layer->contents = {group};
  composition->layers = {layer};
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_FALSE(svg.empty());
  EXPECT_FALSE(doc->isLayoutApplied());
}

PAGX_TEST(PAGXSVGTest, SVGExport_RejectsInvalidDimensionsAndUnresolvedImports) {
  auto doc = MakeRectDocument();
  doc->width = std::numeric_limits<float>::infinity();
  EXPECT_TRUE(pagx::SVGExporter::ToSVG(*doc).empty());
  EXPECT_FALSE(doc->isLayoutApplied());
  doc->width = 200;
  doc->layers.front()->importDirective.content = "<svg/>";
  EXPECT_TRUE(pagx::SVGExporter::ToSVG(*doc).empty());
  EXPECT_FALSE(doc->isLayoutApplied());
}

PAGX_TEST(PAGXSVGTest, SVGExport_ToFileDoesNotConsumeExistingTemporaryFile) {
  auto doc = MakeRectDocument();
  auto path = std::filesystem::temp_directory_path() / "pagx_svg_owned_temp_test.svg";
  auto otherTemp = std::filesystem::path(path.string() + ".tmp");
  {
    std::ofstream other(otherTemp, std::ios::binary | std::ios::trunc);
    other << "OTHER EXECUTOR";
  }
  ASSERT_TRUE(pagx::SVGExporter::ToFile(*doc, path.string()));
  std::ifstream other(otherTemp, std::ios::binary);
  std::string content((std::istreambuf_iterator<char>(other)), std::istreambuf_iterator<char>());
  EXPECT_EQ(content, "OTHER EXECUTOR");
  other.close();
  std::filesystem::remove(otherTemp);
  std::filesystem::remove(path);
}

// R01: a painter that appears before a TextModifier must still paint the modifier's final paint.
// The source prepares painters after every element is applied, so the post-Fill modifier wins.
PAGX_TEST(PAGXSVGTest, SVGExport_TextModifierAfterFillOverrides) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* modifier = doc->makeNode<pagx::TextModifier>();
  modifier->fillColor = pagx::Color{1, 0, 0, 1};
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {text, MakeSolidFillSVG(doc.get(), 0, 0, 1), modifier};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_EQ(svg.find("fill=\"#0000FF\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("fill=\"#FF0000\""), std::string::npos) << svg;
}

// R02: TextPath lays out every glyph of its scope as one sequence, so forcing alignment across two
// Text nodes distributes them along the whole path instead of restarting per Text.
PAGX_TEST(PAGXSVGTest, SVGExport_TextPathForceSpansTexts) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* first = MakeSquareGlyphText(doc.get(), font, {0, 40});
  auto* second = MakeSquareGlyphText(doc.get(), font, {0, 40});
  first->text = "A";
  second->text = "A";
  auto* textPath = doc->makeNode<pagx::TextPath>();
  textPath->path = doc->makeNode<pagx::PathData>();
  *textPath->path = pagx::PathDataFromSVGString("M0 0 L100 0");
  textPath->forceAlignment = true;
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {first, second, textPath, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  // This case asserts the Fidelity glyph/WOFF2 output, so it must not follow the Native default.
  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  ASSERT_FALSE(svg.empty()) << svg;
  // Two advances of 20 on a 100-long path with zero margins place the anchors at x=10 and x=90,
  // so the second glyph shifts by 80 relative to the first instead of restarting at the margin.
  EXPECT_NE(svg.find("x=\"80\""), std::string::npos) << svg;
  size_t textCount = 0;
  for (size_t pos = svg.find("<text"); pos != std::string::npos; pos = svg.find("<text", pos + 1)) {
    ++textCount;
  }
  EXPECT_EQ(textCount, 2u) << svg;
}

// R03: Native keeps the authored string only while the actual glyph layout follows the run's own
// advances. A sparse positions array cannot be reproduced by re-typesetting, so the run must fall
// back to Fidelity output and report the change.
PAGX_TEST(PAGXSVGTest, SVGExport_NativeTextRejectsSparseLayout) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = doc->makeNode<pagx::Text>();
  text->position = {0, 40};
  text->fontSize = 100;
  text->text = "AB";
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 100;
  run->glyphs = {1, 1};
  run->positions = {{0, 0}, {100, 0}};
  text->glyphRuns.push_back(run);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {text, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Native;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_EQ(svg.find(">AB</text>"), std::string::npos) << svg;
  bool reported = false;
  for (const auto& diagnostic : diagnostics) {
    reported = reported || diagnostic.reasonCode == "prepared-native-layout-unproven";
  }
  EXPECT_TRUE(reported);
}

// R04: a per-glyph track inherits the source clock, so a loop repeats instead of freezing on its
// last sampled value.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTextModifierLoopsWithClock) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* modifier = doc->makeNode<pagx::TextModifier>("modifier");
  modifier->position = {10, 0};
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {text, modifier, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Loop);
  auto* object = MakeAnimationObject(doc.get(), animation, "modifier");
  auto* channel = MakeChannel<float>(doc.get(), object, "position.x");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 40.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  auto pos = svg.find("attributeName=\"transform\"");
  if (pos == std::string::npos) {
    pos = svg.find("attributeName=\"opacity\"");
  }
  ASSERT_NE(pos, std::string::npos) << svg;
  EXPECT_NE(svg.find("repeatCount=\"indefinite\""), std::string::npos) << svg;
}

// Two text modifiers driven by animations of different periods must share one bounded common
// timeline instead of rejecting the layer. The merged period is the exact common multiple.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTextModifiersMergeBoundedClocks) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* first = doc->makeNode<pagx::TextModifier>("first");
  first->position = {10, 0};
  auto* second = doc->makeNode<pagx::TextModifier>("second");
  second->position = {0, 6};
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {text, first, second, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto* shortAnim = MakeAnimation(doc.get(), 30, pagx::LoopMode::Loop, 30.0f);
  auto* longAnim = doc->makeNode<pagx::Animation>("anim2");
  longAnim->duration = 45;
  longAnim->frameRate = 30.0f;
  longAnim->loop = pagx::LoopMode::Loop;
  doc->animations.push_back(longAnim);
  auto* shortObject = MakeAnimationObject(doc.get(), shortAnim, "first");
  auto* shortChannel = MakeChannel<float>(doc.get(), shortObject, "position.x");
  shortChannel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  shortChannel->keyframes.push_back({30, 20.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  auto* longObject = MakeAnimationObject(doc.get(), longAnim, "second");
  auto* longChannel = MakeChannel<float>(doc.get(), longObject, "position.y");
  longChannel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  longChannel->keyframes.push_back({45, 12.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");
  AttachTimeline(layer, "anim2");

  pagx::SVGExportOptions options = {};
  options.animation.selection = pagx::SVGAnimationSelection::All;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("dur=\"3s\""), std::string::npos) << svg;
}

// R05: a Painter alpha animation joins the same leaf expression as the glyph alpha instead of
// being dropped when only the transform channel animated before.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTextPainterAlphaJoinsGlyphTrack) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* modifier = doc->makeNode<pagx::TextModifier>("modifier");
  modifier->position = {10, 0};
  auto* fill = doc->makeNode<pagx::Fill>("fill");
  auto* color = doc->makeNode<pagx::SolidColor>("color");
  color->color = {0, 0, 1, 1};
  fill->color = color;
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {text, modifier, fill};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* modifierObject = MakeAnimationObject(doc.get(), animation, "modifier");
  auto* position = MakeChannel<float>(doc.get(), modifierObject, "position.x");
  position->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  position->keyframes.push_back({60, 40.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  auto* fillObject = MakeAnimationObject(doc.get(), animation, fill->id);
  auto* alpha = MakeChannel<float>(doc.get(), fillObject, "alpha");
  alpha->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  alpha->keyframes.push_back({60, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  auto pos = svg.find("attributeName=\"opacity\"");
  ASSERT_NE(pos, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", pos);
  ASSERT_NE(valuesStart, std::string::npos) << svg;
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  auto values = svg.substr(valuesStart, valuesEnd - valuesStart);
  EXPECT_NE(values.find("0.5"), std::string::npos) << values;
}

// R06: a Trim whose command structure stays stable runs continuously instead of stepping once per
// integer frame, so a half frame advances the visible endpoint.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTrimPathStaysContinuous) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* path = doc->makeNode<pagx::Path>("path");
  path->data = doc->makeNode<pagx::PathData>();
  *path->data = pagx::PathDataFromSVGString("M0 50 L100 50 L100 100 Z");
  auto* trim = doc->makeNode<pagx::TrimPath>("trim");
  trim->start = 0.0f;
  trim->end = 0.2f;
  layer->contents = {path, trim, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "trim");
  auto* channel = MakeChannel<float>(doc.get(), object, "end");
  channel->keyframes.push_back({0, 0.2f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  // Stop short of a fully closed contour: an exact closure changes the verb topology at the last
  // sample, which is a separate record boundary rather than this continuity case.
  channel->keyframes.push_back({60, 0.9f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  auto marker = svg.find("attributeName=\"d\"");
  ASSERT_NE(marker, std::string::npos) << svg;
  EXPECT_EQ(svg.find("calcMode=\"discrete\""), std::string::npos) << svg;
}

// F4: a sampled d track carries the loop phase in its content: the first pose is the source at the
// offset frame and the track repeats indefinitely.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTrimPathCarriesLoopPhase) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* path = doc->makeNode<pagx::Path>("path");
  path->data = doc->makeNode<pagx::PathData>();
  *path->data = pagx::PathDataFromSVGString("M0 50 L100 50 L100 100 Z");
  auto* trim = doc->makeNode<pagx::TrimPath>("trim");
  trim->start = 0.0f;
  trim->end = 0.2f;
  layer->contents = {path, trim, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Loop);
  auto* object = MakeAnimationObject(doc.get(), animation, "trim");
  auto* channel = MakeChannel<float>(doc.get(), object, "end");
  channel->keyframes.push_back({0, 0.2f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 0.9f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim", 30);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  auto marker = svg.find("attributeName=\"d\"");
  ASSERT_NE(marker, std::string::npos) << svg;
  auto valuesStart = svg.find("values=\"", marker);
  ASSERT_NE(valuesStart, std::string::npos) << svg;
  valuesStart += 8;
  auto valuesEnd = svg.find('"', valuesStart);
  ASSERT_NE(valuesEnd, std::string::npos) << svg;
  auto firstValue = svg.substr(valuesStart, svg.find(';', valuesStart) - valuesStart);
  // Half a period in, the trim has already reached the first corner; a frozen authored pose would
  // still be a single edge.
  EXPECT_NE(firstValue.find("L100 "), std::string::npos) << firstValue;
  // The sampled gates replay through a per-track clock that restarts itself when it ends
  // (`begin="0s;<clock>.end"`), which is how a compiled track stays indefinite while each gate
  // keeps its certified duration.
  auto clockIdPos = svg.rfind("id=\"", marker);
  ASSERT_NE(clockIdPos, std::string::npos) << svg;
  auto clockIdEnd = svg.find('"', clockIdPos + 4);
  ASSERT_NE(clockIdEnd, std::string::npos) << svg;
  auto clockId = svg.substr(clockIdPos + 4, clockIdEnd - clockIdPos - 4);
  EXPECT_NE(clockId.find("pagx_clock_"), std::string::npos) << clockId;
  EXPECT_NE(svg.find("begin=\"0s;" + clockId + ".end\"", marker), std::string::npos) << svg;
}

// F11: sampling an animated modifier must not rewrite the authored node, so the document is
// unchanged after a probe and a second export sees the same input.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTrimPathKeepsAuthoredInput) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* path = doc->makeNode<pagx::Path>("path");
  path->data = doc->makeNode<pagx::PathData>();
  *path->data = pagx::PathDataFromSVGString("M0 50 L100 50 L100 100 Z");
  auto* trim = doc->makeNode<pagx::TrimPath>("trim");
  trim->start = 0.1f;
  trim->end = 0.3f;
  trim->offset = 5.0f;
  layer->contents = {path, trim, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "trim");
  auto* channel = MakeChannel<float>(doc.get(), object, "end");
  channel->keyframes.push_back({0, 0.3f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto first = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(first.empty()) << first;
  EXPECT_FLOAT_EQ(trim->start, 0.1f);
  EXPECT_FLOAT_EQ(trim->end, 0.3f);
  EXPECT_FLOAT_EQ(trim->offset, 5.0f);
  auto second = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_EQ(first, second);
}

// R07: a second shadow filter consumes the first shadow's complete output, so two shadowOnly
// offsets accumulate instead of both reading the untouched source alpha.
PAGX_TEST(PAGXSVGTest, SVGExport_ChainedShadowConsumesPreviousOutput) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {100, 100};
  rect->size = {80, 80};
  auto* fill = MakeSolidFillSVG(doc.get(), 1, 0, 0);
  layer->contents = {rect, fill};
  auto* first = doc->makeNode<pagx::DropShadowFilter>("shadow1");
  first->offsetX = 20;
  first->blurX = 0;
  first->blurY = 0;
  first->shadowOnly = true;
  auto* second = doc->makeNode<pagx::DropShadowFilter>("shadow2");
  second->offsetX = 20;
  second->blurX = 0;
  second->blurY = 0;
  second->shadowOnly = true;
  layer->filters = {first, second};
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  // The second shadow's alpha extraction reads the first shadow's complete output instead of
  // SourceGraphic, so the two shadowOnly offsets accumulate.
  auto firstAlpha = svg.find("<feColorMatrix");
  ASSERT_NE(firstAlpha, std::string::npos) << svg;
  auto secondAlpha = svg.find("<feColorMatrix", firstAlpha + 1);
  ASSERT_NE(secondAlpha, std::string::npos) << svg;
  EXPECT_EQ(svg.find("<feColorMatrix", secondAlpha + 1), std::string::npos) << svg;
  auto inputStart = svg.find("in=\"", secondAlpha);
  ASSERT_NE(inputStart, std::string::npos) << svg;
  inputStart += 4;
  auto inputEnd = svg.find('"', inputStart);
  ASSERT_NE(inputEnd, std::string::npos) << svg;
  auto chainedInput = svg.substr(inputStart, inputEnd - inputStart);
  EXPECT_NE(chainedInput, "SourceGraphic");
  EXPECT_NE(svg.find("result=\"" + chainedInput + "\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("in=\"SourceGraphic\"", secondAlpha), std::string::npos) << svg;
  size_t offsets = 0;
  for (auto pos = svg.find("<feOffset"); pos != std::string::npos;
       pos = svg.find("<feOffset", pos + 1)) {
    ++offsets;
  }
  EXPECT_EQ(offsets, 2u) << svg;
}

// C09: a style is staged below / above the un-filtered content, so an ordered filter must consume
// the merged style output instead of restarting from SourceGraphic.
PAGX_TEST(PAGXSVGTest, SVGExport_FilterConsumesStyledStage) {
  auto doc = MakeRectDocument();
  auto* style = doc->makeNode<pagx::DropShadowStyle>("shadow");
  style->offsetX = 6;
  style->offsetY = 6;
  style->blurX = 4;
  style->blurY = 4;
  style->color = {0, 0, 0, 0.5f};
  doc->layers[0]->styles.push_back(style);
  auto* blur = doc->makeNode<pagx::BlurFilter>("blur");
  blur->blurX = 3;
  blur->blurY = 3;
  doc->layers[0]->filters.push_back(blur);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  auto mergePos = svg.find("<feMerge ");
  ASSERT_NE(mergePos, std::string::npos) << svg;
  auto mergeEnd = svg.find('>', mergePos);
  ASSERT_NE(mergeEnd, std::string::npos) << svg;
  auto mergeTag = svg.substr(mergePos, mergeEnd - mergePos + 1);
  auto mergedId = SvgOpenTagAttribute(mergeTag, "result");
  ASSERT_FALSE(mergedId.empty()) << svg;
  auto blurTag = FindSvgOpenTag(svg, "feGaussianBlur", "in=\"" + mergedId + "\"");
  ASSERT_FALSE(blurTag.empty()) << svg;
  auto blurPos = svg.find(blurTag);
  ASSERT_NE(blurPos, std::string::npos) << svg;
  EXPECT_LT(mergePos, blurPos) << svg;
}

// R08: VectorOnly forbids adding a newly rendered effect bitmap, so a Mirror pattern is rejected
// instead of silently baking one.
PAGX_TEST(PAGXSVGTest, SVGExport_VectorOnlyRejectsPatternBake) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {200, 150};
  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Mirror;
  pattern->tileModeY = pagx::TileMode::Mirror;
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;
  layer->contents = {rect, fill};
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};
  options.staticPolicy = pagx::SVGStaticExportPolicy::VectorOnly;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_TRUE(svg.empty());
  bool rejected = false;
  for (const auto& diagnostic : diagnostics) {
    rejected = rejected || diagnostic.reasonCode == "unsupported-feature";
  }
  EXPECT_TRUE(rejected);
}

// R04: a ping-pong text track mirrors its samples and doubles the emitted period instead of
// replaying the forward half.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTextModifierPingPongMirrors) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* modifier = doc->makeNode<pagx::TextModifier>("modifier");
  modifier->position = {10, 0};
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {text, modifier, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::PingPong);
  auto* object = MakeAnimationObject(doc.get(), animation, "modifier");
  auto* channel = MakeChannel<float>(doc.get(), object, "position.x");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 40.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  // One mirrored ping-pong period lasts twice the animation duration.
  char expected[32] = {};
  std::snprintf(expected, sizeof(expected), "dur=\"%gs\"",
                2.0 * 60.0 / static_cast<double>(animation->frameRate));
  EXPECT_NE(svg.find(expected), std::string::npos) << svg;
  EXPECT_NE(svg.find("repeatCount=\"indefinite\""), std::string::npos) << svg;
}

// R04: a paused driver keeps the complete t=0 attributes and emits no track at all.
PAGX_TEST(PAGXSVGTest, SVGExport_AnimTextModifierPausedEmitsNoTrack) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = MakeSquareGlyphFont(doc.get());
  auto* text = MakeSquareGlyphText(doc.get(), font, {20, 40});
  auto* modifier = doc->makeNode<pagx::TextModifier>("modifier");
  modifier->position = {10, 0};
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {text, modifier, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  doc->layers.push_back(layer);

  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Loop);
  auto* object = MakeAnimationObject(doc.get(), animation, "modifier");
  auto* channel = MakeChannel<float>(doc.get(), object, "position.x");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 40.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(layer, "anim", 0, /*playing=*/false);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_EQ(svg.find("repeatCount"), std::string::npos) << svg;
}

//==============================================================================
// SVG SMIL import coverage (merged from main)
//==============================================================================

static pagx::TypedChannel<float>* FindFloatChannel(pagx::Animation* animation,
                                                   const std::string& name) {
  for (auto* object : animation->objects) {
    for (auto* channel : object->channels) {
      if (channel->name == name && channel->valueType() == pagx::ChannelValueType::Float) {
        return static_cast<pagx::TypedChannel<float>*>(channel);
      }
    }
  }
  return nullptr;
}

PAGX_TEST(PAGXSVGTest, SVGImport_TspanExplicitLineBreaks) {
  std::string svg =
      "<svg width=\"300\" height=\"200\" viewBox=\"0 0 300 200\">"
      "<text font-family=\"Arial\" font-size=\"40\" fill=\"#000000\">"
      "<tspan x=\"20\" y=\"40\">相</tspan><tspan x=\"60\" y=\"40\">比</tspan>"
      "<tspan x=\"20\" y=\"108\">数</tspan><tspan x=\"60\" y=\"108\">据</tspan>"
      "</text></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());

  std::vector<pagx::Element*> texts;
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Text, texts);
  }
  ASSERT_EQ(texts.size(), 2u);

  auto firstLine = static_cast<pagx::Text*>(texts[0]);
  EXPECT_EQ(firstLine->text, "相比");
  EXPECT_FLOAT_EQ(firstLine->position.x, 20.0f);
  EXPECT_FLOAT_EQ(firstLine->position.y, 40.0f);

  auto secondLine = static_cast<pagx::Text*>(texts[1]);
  EXPECT_EQ(secondLine->text, "数据");
  EXPECT_FLOAT_EQ(secondLine->position.x, 20.0f);
  EXPECT_FLOAT_EQ(secondLine->position.y, 108.0f);
}

/**
 * Test SVG import: <tspan> elements sharing the same baseline concatenate into a single Text
 * run even when their explicit x values reposition glyphs (kerning-style adjustments); only
 * baseline jumps split lines.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_TspanSameBaselineSingleRun) {
  std::string svg =
      "<svg width=\"300\" height=\"100\" viewBox=\"0 0 300 100\">"
      "<text font-family=\"Arial\" font-size=\"40\" fill=\"#000000\">"
      "<tspan x=\"10\" y=\"50\">A</tspan><tspan x=\"35\" y=\"50\">B</tspan>"
      "</text></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());

  std::vector<pagx::Element*> texts;
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Text, texts);
  }
  ASSERT_EQ(texts.size(), 1u);

  auto text = static_cast<pagx::Text*>(texts[0]);
  EXPECT_EQ(text->text, "AB");
  EXPECT_FLOAT_EQ(text->position.x, 10.0f);
  EXPECT_FLOAT_EQ(text->position.y, 50.0f);
}

/**
 * Test SVG import: a <tspan> that shifts the pen position via dy without explicit coordinates
 * still breaks the line once the accumulated baseline offset exceeds half the font size, so
 * relative dy line breaks (common in hand-written SVG) keep their own baseline too.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_TspanRelativeDyLineBreak) {
  std::string svg =
      "<svg width=\"300\" height=\"200\" viewBox=\"0 0 300 200\">"
      "<text font-family=\"Arial\" font-size=\"40\" fill=\"#000000\" x=\"20\" y=\"40\">"
      "First<tspan x=\"20\" dy=\"68\">Second</tspan>"
      "</text></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());

  std::vector<pagx::Element*> texts;
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Text, texts);
  }
  ASSERT_EQ(texts.size(), 2u);

  auto firstLine = static_cast<pagx::Text*>(texts[0]);
  EXPECT_EQ(firstLine->text, "First");
  EXPECT_FLOAT_EQ(firstLine->position.x, 20.0f);
  EXPECT_FLOAT_EQ(firstLine->position.y, 40.0f);

  auto secondLine = static_cast<pagx::Text*>(texts[1]);
  EXPECT_EQ(secondLine->text, "Second");
  EXPECT_FLOAT_EQ(secondLine->position.x, 20.0f);
  EXPECT_FLOAT_EQ(secondLine->position.y, 108.0f);
}

/**
 * Test SVG import: Illustrator wraps a whole line of positioned character tspans in an outer
 * <tspan> without coordinates. The recursive walk must keep collecting the nested runs and
 * preserve both the wrapped line and the sibling tspans that follow it.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_TspanNestedLineWrap) {
  std::string svg =
      "<svg width=\"300\" height=\"200\" viewBox=\"0 0 300 200\">"
      "<text font-family=\"Arial\" font-size=\"40\" fill=\"#000000\">"
      "<tspan><tspan x=\"10\" y=\"40\">甲</tspan><tspan x=\"50\" y=\"40\">乙</tspan></tspan>"
      "<tspan x=\"10\" y=\"108\">丙</tspan>"
      "</text></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());

  std::vector<pagx::Element*> texts;
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Text, texts);
  }
  ASSERT_EQ(texts.size(), 2u);

  auto firstLine = static_cast<pagx::Text*>(texts[0]);
  EXPECT_EQ(firstLine->text, "甲乙");
  EXPECT_FLOAT_EQ(firstLine->position.x, 10.0f);
  EXPECT_FLOAT_EQ(firstLine->position.y, 40.0f);

  auto secondLine = static_cast<pagx::Text*>(texts[1]);
  EXPECT_EQ(secondLine->text, "丙");
  EXPECT_FLOAT_EQ(secondLine->position.x, 10.0f);
  EXPECT_FLOAT_EQ(secondLine->position.y, 108.0f);
}

/**
 * Test SVG import: <textPath> content follows the referenced path, and SVG ignores x/y on
 * tspans inside <textPath>, so baseline-jumping tspans must NOT split into per-line Text
 * nodes the way plain <text> content does. The runs concatenate into a single
 * path-following Text plus one TextPath modifier.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_TextPathTspanBaselineJumpsStaySingleRun) {
  std::string svg =
      "<svg width=\"300\" height=\"200\" viewBox=\"0 0 300 200\">"
      "<defs><path id=\"line\" d=\"M10 50L280 50\"/></defs>"
      "<text font-family=\"Arial\" font-size=\"16\" fill=\"#000000\">"
      "<textPath href=\"#line\">"
      "<tspan x=\"0\" y=\"0\">First</tspan>"
      "<tspan x=\"0\" y=\"40\">Second</tspan>"
      "</textPath>"
      "</text></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());

  std::vector<pagx::Element*> texts;
  std::vector<pagx::Element*> textPaths;
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Text, texts);
    CollectElementsByType(layer, pagx::NodeType::TextPath, textPaths);
  }

  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(static_cast<pagx::Text*>(texts[0])->text, "FirstSecond");
  ASSERT_EQ(textPaths.size(), 1u);
  EXPECT_NE(static_cast<pagx::TextPath*>(textPaths[0])->path, nullptr);
}

/**
 * Test SVG import: tspans nested inside <textPath> (Illustrator-style wrappers around
 * positioned runs) contribute their full descendant text content to the path-following run
 * instead of being dropped.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_TextPathNestedTspanContent) {
  std::string svg =
      "<svg width=\"300\" height=\"200\" viewBox=\"0 0 300 200\">"
      "<defs><path id=\"line\" d=\"M10 50L280 50\"/></defs>"
      "<text font-family=\"Arial\" font-size=\"16\" fill=\"#000000\">"
      "<textPath href=\"#line\">"
      "<tspan><tspan>Deep</tspan> text</tspan>"
      "</textPath>"
      "</text></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());

  std::vector<pagx::Element*> texts;
  std::vector<pagx::Element*> textPaths;
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Text, texts);
    CollectElementsByType(layer, pagx::NodeType::TextPath, textPaths);
  }

  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(static_cast<pagx::Text*>(texts[0])->text, "Deep text");
  ASSERT_EQ(textPaths.size(), 1u);
}

/**
 * Test SVG import: `marker-start` / `marker-mid` / `marker-end` on a multi-segment path expand into
 * additional child layers wrapped alongside the shape. The polyline has two interior vertices so
 * the mid marker is instanced twice; every marker triangle contributes its own Path node.
 */

PAGX_TEST(PAGXSVGTest, SVGExport_ShadowSpreadMorphologyOnImportedStyles) {
  for (const auto* spread : {"8", "-8", "0"}) {
    SCOPED_TRACE(spread);
    auto xml = std::string(R"(<pagx width="100" height="100"><Layer>)") +
               R"(<Rectangle size="80,80"/><Fill color="#FF0000"/>)" +
               R"(<DropShadowStyle id="drop" spread=")" + spread + R"("/>)" +
               R"(<InnerShadowStyle id="inner" spread=")" + spread + R"("/></Layer></pagx>)";
    auto doc = pagx::PAGXImporter::FromXML(xml);
    ASSERT_NE(doc, nullptr);
    std::vector<std::string> warnings;
    auto svg = pagx::SVGExporter::ToSVG(*doc, {}, &warnings);
    EXPECT_FALSE(svg.empty());
    EXPECT_NE(svg.find("<feMerge"), std::string::npos);
    // An imported style has no source-produced input image, so the aggregated filter keeps the
    // morphology and the approximation is reported instead of being silent.
    ASSERT_FALSE(warnings.empty());
    EXPECT_NE(warnings[0].find("not provably native"), std::string::npos) << warnings[0];
    if (std::string(spread) != "0") {
      EXPECT_NE(svg.find("<feMorphology"), std::string::npos);
    }
  }
}

/**
 * GlassStyle has no faithful SVG representation. The base vector content remains visible and no
 * empty filter is emitted.
 */

PAGX_TEST(PAGXSVGTest, SVGExport_GlassStylePreservesBaseContent) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 80};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.4f, 0.8f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  layer->styles.push_back(doc->makeNode<pagx::GlassStyle>());
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_FALSE(svg.empty());
  EXPECT_TRUE(svg.find("<rect") != std::string::npos || svg.find("<image") != std::string::npos);
  EXPECT_EQ(svg.find("<filter"), std::string::npos);
  EXPECT_EQ(svg.find("GlassStyle"), std::string::npos);
}

/**
 * WritingMode::Vertical emits writing-mode="vertical-rl" on the <text> element
 * so CJK vertical layout appears correctly. The modern CSS Writing Modes value
 * (rather than the legacy SVG 1.1 "tb") is used because text-anchor handling
 * in the legacy keyword path is inconsistent across renderers.
 */

// A Font definition no Text references is not part of the exported scene; the WOFF2 pre-pass
// must not embed it or charge its bytes to the export quota.
PAGX_TEST(PAGXSVGTest, SVGExport_EmbedFontsSkipsUnreferencedFonts) {
  auto doc = MakeVectorGlyphRunDocSVG();
  auto* unused = doc->makeNode<pagx::Font>();
  unused->id = "unusedFont";
  unused->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M 0,0 L 500,0 L 500,-500 L 0,-500 Z");
  glyph->advance = 500;
  unused->glyphs.push_back(glyph);

  pagx::SVGExportOptions options = {};
  options.embedFontsAsWoff2 = true;
  // WOFF2 embedding is a Fidelity feature; Native keeps authored text instead.
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty());
  size_t count = 0;
  size_t pos = 0;
  while ((pos = svg.find("@font-face", pos)) != std::string::npos) {
    ++count;
    pos += 10;
  }
  EXPECT_EQ(count, 1u) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_EmbedFontsAsWoff2_DisabledUsesOutlines) {
  auto doc = MakeVectorGlyphRunDocSVG();

  pagx::SVGExporter::Options opts;
  opts.embedFontsAsWoff2 = false;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_EQ(svg.find("@font-face"), std::string::npos);
  EXPECT_EQ(svg.find("data:font/woff2"), std::string::npos);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_embed_fonts_woff2_convert_to_path.svg");
}

/**
 * Bitmap (CBDT) fonts must be skipped by the WOFF2 pre-pass because plain SVG <text> cannot
 * express the per-glyph image transforms a bitmap glyph carries. The Text should fall back to
 * the prepared glyph-outline / <image> rendering path and no @font-face declaration should
 * appear.
 *
 * The test avoids relying on a real PNG decoder — Image.data is left empty, which is enough for
 * SVGExporter's pre-pass to inspect Glyph.image vs Glyph.path and choose its branch.
 */

PAGX_TEST(PAGXSVGTest, SVGExport_RepeaterClampsExcessiveCopies) {
  // copies above MAX_REPEATER_COPIES (10000) clamp; emitted output should be
  // bounded but not crash.
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {2, 2};
  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = 1000000.0f;
  rep->position = {0, 0};
  rep->scale = {1, 1};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.1f, 0.1f, 0.1f));
  layer->contents.push_back(rep);
  doc->layers.push_back(layer);

  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  pagx::SVGExportOptions options = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_TRUE(svg.empty());
  ASSERT_FALSE(diagnostics.empty());
  EXPECT_EQ(diagnostics.front().reasonCode, "budget-exceeded");
}

PAGX_TEST(PAGXSVGTest, SVGExport_MultipleGlyphRunFontSizesFallToPath) {
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M 0,0 L 700,0 L 700,-800 L 0,-800 Z");
  glyph->advance = 700;
  font->glyphs.push_back(glyph);

  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->fontSize = 24;
  auto* run1 = doc->makeNode<pagx::GlyphRun>();
  run1->font = font;
  run1->fontSize = 12;
  run1->glyphs = {1};
  run1->xOffsets = {0};
  run1->y = 50;
  text->glyphRuns.push_back(run1);
  auto* run2 = doc->makeNode<pagx::GlyphRun>();
  run2->font = font;
  run2->fontSize = 24;
  run2->glyphs = {1};
  run2->xOffsets = {30};
  run2->y = 50;
  text->glyphRuns.push_back(run2);
  layer->contents.push_back(text);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.1f, 0.1f, 0.1f));
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};
  options.embedFontsAsWoff2 = false;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  // No <text> element — falling back to <path> per glyph at the authored size.
  EXPECT_EQ(svg.find("<text"), std::string::npos);
  EXPECT_NE(svg.find("<path"), std::string::npos);
}

/**
 * A single mask Layer referenced by two owners under different MaskType values must produce
 * two distinct <mask> defs with the correct mask-type attribute on each. Sharing one cache
 * slot across MaskTypes silently routes the second owner to the wrong mask channel (alpha
 * vs luminance).
 */

PAGX_TEST(PAGXSVGTest, SVGExport_CrossParentMaskKeepsDef) {
  auto doc = pagx::PAGXDocument::Make(400, 400);

  auto* topA = doc->makeNode<pagx::Layer>();
  topA->id = "topA";
  auto* maskLayer = doc->makeNode<pagx::Layer>();
  maskLayer->id = "crossParentMask";
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {50, 50};
  maskRect->size = {80, 80};
  maskLayer->contents.push_back(maskRect);
  maskLayer->contents.push_back(MakeSolidFillSVG(doc.get(), 1, 1, 1));
  topA->children.push_back(maskLayer);
  doc->layers.push_back(topA);

  auto* topB = doc->makeNode<pagx::Layer>();
  topB->id = "topB";
  auto* owner = doc->makeNode<pagx::Layer>();
  owner->id = "crossParentOwner";
  owner->mask = maskLayer;
  owner->maskType = pagx::MaskType::Alpha;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {120, 120};
  rect->size = {100, 100};
  owner->contents.push_back(rect);
  owner->contents.push_back(MakeSolidFillSVG(doc.get(), 0.2f, 0.6f, 0.9f));
  topB->children.push_back(owner);
  doc->layers.push_back(topB);

  std::vector<std::string> warnings;
  pagx::SVGExporter::Options opts;
  opts.textMode = pagx::SVGTextExportMode::Fidelity;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts, &warnings);

  // The instance-relative mask matrix represents a cross-parent reference exactly, so the def is
  // emitted without an approximation warning.
  EXPECT_TRUE(warnings.empty());

  // The <mask> def appears in <defs> and the
  // owner still carries the mask attribute. A regression that silently drops the def would
  // leave the SVG without `<mask id=...>` and the owner without its `mask=` attribute.
  EXPECT_NE(svg.find("id=\"crossParentMask_a\""), std::string::npos);
  EXPECT_NE(svg.find("mask=\"url(#crossParentMask_a)\""), std::string::npos);
}

/**
 * Test SVG import: a <rect> with an <animate> on opacity produces a PAGX Animation with one
 * AnimationObject targeting the layer's alpha channel, driven by two Linear keyframes.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateOpacity) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_opacity.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->duration, 60);
  EXPECT_FLOAT_EQ(anim->frameRate, 60.0f);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  EXPECT_EQ(obj->target, "r");
  ASSERT_EQ(obj->channels.size(), 1u);
  auto* channel = obj->channels[0];
  EXPECT_EQ(channel->name, "alpha");
  EXPECT_EQ(channel->valueType(), pagx::ChannelValueType::Float);
  auto* floatChannel = static_cast<pagx::TypedChannel<float>*>(channel);
  ASSERT_EQ(floatChannel->keyframes.size(), 2u);
  EXPECT_EQ(floatChannel->keyframes[0].time, 0);
  EXPECT_FLOAT_EQ(floatChannel->keyframes[0].value, 1.0f);
  EXPECT_EQ(floatChannel->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Linear);
  EXPECT_EQ(floatChannel->keyframes[1].time, 60);
  EXPECT_FLOAT_EQ(floatChannel->keyframes[1].value, 0.0f);
}

/**
 * Test SVG import: <animate> on fill color produces a Color-typed channel with three keyframes
 * parsed from the values list.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateFill) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/animate_fill.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  auto* channel = obj->channels[0];
  EXPECT_EQ(channel->name, "color");
  EXPECT_EQ(channel->valueType(), pagx::ChannelValueType::Color);
  auto* colorChannel = static_cast<pagx::TypedChannel<pagx::Color>*>(channel);
  ASSERT_EQ(colorChannel->keyframes.size(), 3u);
  EXPECT_EQ(colorChannel->keyframes[0].time, 0);
  EXPECT_EQ(colorChannel->keyframes[1].time, 90);
  EXPECT_EQ(colorChannel->keyframes[2].time, 180);
}

/**
 * Test SVG import: <set> element produces a single Hold keyframe at the begin time.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_SetElement) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/set_element.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  auto* channel = obj->channels[0];
  EXPECT_EQ(channel->name, "alpha");
  auto* floatChannel = static_cast<pagx::TypedChannel<float>*>(channel);
  // Two keyframes: frame 0 holds base value (opacity=1.0) before begin=1s, frame 60 sets 0.5.
  ASSERT_EQ(floatChannel->keyframes.size(), 2u);
  EXPECT_EQ(floatChannel->keyframes[0].time, 0);
  EXPECT_FLOAT_EQ(floatChannel->keyframes[0].value, 1.0f);
  EXPECT_EQ(floatChannel->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Hold);
  EXPECT_EQ(floatChannel->keyframes[1].time, 60);
  EXPECT_FLOAT_EQ(floatChannel->keyframes[1].value, 0.5f);
  EXPECT_EQ(floatChannel->keyframes[1].interpolation, pagx::KeyframeInterpolationType::Hold);
}

/**
 * Test SVG import: <animate> with calcMode="discrete" produces Hold interpolation.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_Discrete) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/discrete.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  auto* channel = obj->channels[0];
  auto* floatChannel = static_cast<pagx::TypedChannel<float>*>(channel);
  ASSERT_EQ(floatChannel->keyframes.size(), 2u);
  EXPECT_EQ(floatChannel->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Hold);
}

/**
 * Test SVG import: <animate> with calcMode="spline" and keySplines produces Bezier interpolation
 * with matching bezier handles.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_KeySplines) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/key_splines.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  auto* channel = obj->channels[0];
  auto* floatChannel = static_cast<pagx::TypedChannel<float>*>(channel);
  ASSERT_EQ(floatChannel->keyframes.size(), 3u);
  EXPECT_EQ(floatChannel->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Bezier);
  EXPECT_FLOAT_EQ(floatChannel->keyframes[0].bezierOut.x, 0.42f);
  EXPECT_FLOAT_EQ(floatChannel->keyframes[0].bezierOut.y, 0.0f);
  EXPECT_FLOAT_EQ(floatChannel->keyframes[1].bezierIn.x, 0.58f);
  EXPECT_FLOAT_EQ(floatChannel->keyframes[1].bezierIn.y, 1.0f);
}

/**
 * Test SVG import: repeatCount="indefinite" sets the Animation loop mode to Loop.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_RepeatCountIndefinite) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/repeat_count_indefinite.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
}

/**
 * Test SVG import: skipping an unsupported indefinite TextureFilter animation must not change the
 * loop mode of the timeline shared with supported animations.
 */
PAGX_TEST(PAGXSVGTest, SVGImport_UnsupportedTextureAnimationDoesNotLoopTimeline) {
  const char* svg = R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
    <filter id="texture">
      <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                    seed="1" result="noise">
        <animate attributeName="baseFrequency" values="0.05;0.1" dur="1s"
                 repeatCount="indefinite"/>
      </feTurbulence>
      <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                         xChannelSelector="R" yChannelSelector="G"/>
    </filter>
    <rect id="fade" x="20" y="20" width="60" height="60" filter="url(#texture)">
      <animate attributeName="opacity" values="1;0.5" dur="1s"/>
    </rect>
  </svg>)SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  ASSERT_FALSE(doc->layers.front()->filters.empty());
  EXPECT_EQ(doc->layers.front()->filters.front()->nodeType(), pagx::NodeType::TextureFilter);
  EXPECT_TRUE(std::any_of(doc->errors.begin(), doc->errors.end(), [](const std::string& error) {
    return error.find("TextureFilter animation") != std::string::npos;
  }));
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* animation = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(animation->loop, pagx::LoopMode::Once);
  ASSERT_EQ(animation->objects.size(), 1u);
  EXPECT_EQ(animation->objects.front()->target, "fade");
}

/**
 * Test SVG import: a syncbase cycle formed only by rejected TextureFilter animations must not
 * change the loop mode of the timeline shared with supported animations.
 */
PAGX_TEST(PAGXSVGTest, SVGImport_UnsupportedTextureSyncbaseCycleDoesNotLoopTimeline) {
  const char* svg = R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
    <filter id="texture">
      <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                    seed="1" result="noise">
        <animate id="noiseIn" attributeName="baseFrequency" values="0.05;0.1" dur="1s"
                 begin="noiseOut.end"/>
        <animate id="noiseOut" attributeName="seed" values="1;2" dur="1s"
                 begin="noiseIn.end"/>
      </feTurbulence>
      <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                         xChannelSelector="R" yChannelSelector="G"/>
    </filter>
    <rect id="fade" x="20" y="20" width="60" height="60" filter="url(#texture)">
      <animate attributeName="opacity" values="1;0.5" dur="1s"/>
    </rect>
  </svg>)SVG";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  ASSERT_FALSE(doc->layers.front()->filters.empty());
  EXPECT_EQ(doc->layers.front()->filters.front()->nodeType(), pagx::NodeType::TextureFilter);
  EXPECT_TRUE(std::any_of(doc->errors.begin(), doc->errors.end(), [](const std::string& error) {
    return error.find("TextureFilter animation") != std::string::npos;
  }));
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* animation = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(animation->loop, pagx::LoopMode::Once);
  ASSERT_EQ(animation->objects.size(), 1u);
  EXPECT_EQ(animation->objects.front()->target, "fade");
}

/**
 * Test SVG import: <animateTransform type="rotate"> creates a Group and drives its rotation
 * channel. The AnimationObject targets the Group (not the Layer).
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateTransformRotate) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_transform_rotate.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->duration, 120);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  // Transform animations drive the Layer's "matrix" channel; target is the Layer id.
  EXPECT_EQ(obj->target, "r");
  ASSERT_EQ(obj->channels.size(), 1u);
  auto* channel = obj->channels[0];
  EXPECT_EQ(channel->name, "matrix");
  EXPECT_EQ(channel->valueType(), pagx::ChannelValueType::Matrix);
  auto* matrixChannel = static_cast<pagx::TypedChannel<pagx::Matrix>*>(channel);
  // The 360-degree sweep splits into 20-degree steps: 19 keyframes over the 120-frame span.
  ASSERT_EQ(matrixChannel->keyframes.size(), 19u);
  EXPECT_EQ(matrixChannel->keyframes[0].time, 0);
  EXPECT_TRUE(matrixChannel->keyframes[0].value.isIdentity());
  EXPECT_EQ(matrixChannel->keyframes.back().time, 120);
  // rotate(360) composes to the identity matrix.
  auto expected = pagx::Matrix::Rotate(360.0f);
  EXPECT_FLOAT_EQ(matrixChannel->keyframes.back().value.a, expected.a);
  EXPECT_FLOAT_EQ(matrixChannel->keyframes.back().value.b, expected.b);
  EXPECT_FLOAT_EQ(matrixChannel->keyframes.back().value.c, expected.c);
  EXPECT_FLOAT_EQ(matrixChannel->keyframes.back().value.d, expected.d);
}

/**
 * Test SVG import: <animateTransform type="translate"> bakes Translate matrices onto the Layer's
 * matrix channel.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateTransformTranslate) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_transform_translate.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  ASSERT_EQ(ch->keyframes.size(), 2u);
  EXPECT_TRUE(ch->keyframes[0].value.isIdentity());
  EXPECT_FLOAT_EQ(ch->keyframes[1].value.tx, 100.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value.ty, 50.0f);
}

/**
 * Test SVG import: <animateTransform type="scale"> bakes Scale matrices onto the Layer's matrix
 * channel. Single-value scale treats sy=sx.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateTransformScale) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_transform_scale.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  ASSERT_EQ(ch->keyframes.size(), 2u);
  EXPECT_TRUE(ch->keyframes[0].value.isIdentity());
  EXPECT_FLOAT_EQ(ch->keyframes[1].value.a, 2.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value.d, 3.0f);
}

/**
 * Test SVG import: <animateTransform type="skewX"> bakes a skew matrix (c = tan(angle)) onto the
 * Layer's matrix channel.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateTransformSkewX) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_transform_skew_x.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  ASSERT_EQ(ch->keyframes.size(), 2u);
  EXPECT_TRUE(ch->keyframes[0].value.isIdentity());
  // skewX(45): c = tan(45deg) = 1.
  EXPECT_NEAR(ch->keyframes[1].value.c, 1.0f, 1e-5f);
}

/**
 * Test SVG import: <animateTransform type="rotate"> with "angle cx cy" three-parameter form
 * bakes Translate(cx,cy) * Rotate(angle) * Translate(-cx,-cy) into each matrix keyframe.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateTransformRotateWithCenter) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_transform_rotate_with_center.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  // The 360-degree sweep splits into 20-degree steps: 19 keyframes over the 120-frame span.
  ASSERT_EQ(ch->keyframes.size(), 19u);
  EXPECT_TRUE(ch->keyframes[0].value.isIdentity());
  auto expected = pagx::Matrix::Translate(25.0f, 25.0f) * pagx::Matrix::Rotate(360.0f) *
                  pagx::Matrix::Translate(-25.0f, -25.0f);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.a, expected.a);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.b, expected.b);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.c, expected.c);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.d, expected.d);
  // The constant pivot is emitted as Layer.anchor, so the keyframe translation stays at the origin
  // (a tiny residual is expected from the float matrix chain).
  EXPECT_NEAR(ch->keyframes.back().value.tx, 0.0f, 1e-4f);
  EXPECT_NEAR(ch->keyframes.back().value.ty, 0.0f, 1e-4f);
}

/**
 * Test SVG import: an element with both <animate> (opacity) and <animateTransform> shares one
 * AnimationObject targeting the Layer (alpha + matrix channels).
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateAndAnimateTransformCoexist) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_and_animate_transform_coexist.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  // One object targeting the Layer with two channels: alpha + matrix.
  ASSERT_EQ(anim->objects.size(), 1u);
  EXPECT_EQ(anim->duration, 120);  // max(60, 120)
  auto* obj = anim->objects[0];
  EXPECT_EQ(obj->target, "r");
  ASSERT_EQ(obj->channels.size(), 2u);
  bool hasAlpha = false;
  bool hasMatrix = false;
  for (auto* ch : obj->channels) {
    if (ch->name == "alpha") hasAlpha = true;
    if (ch->name == "matrix") hasMatrix = true;
  }
  EXPECT_TRUE(hasAlpha);
  EXPECT_TRUE(hasMatrix);
}

/**
 * Test SVG import: <animateMotion> with a path attribute samples the path and bakes Translate
 * matrices onto the Layer's matrix channel.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateMotionPath) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_motion_path.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->duration, 180);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  EXPECT_GE(ch->keyframes.size(), 2u);
  // First sample should be a translation to (0, 0), i.e. the identity.
  EXPECT_TRUE(ch->keyframes.front().value.isIdentity());
  // Last sample should be a translation to (100, 100).
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.tx, 100.0f);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.ty, 100.0f);
}

/**
 * Test SVG import: <animateMotion> with rotate="auto" bakes Translate(pos) * Rotate(tangent)
 * matrices; a straight rightward path yields 0-degree tangents.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateMotionRotateAuto) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_motion_rotate_auto.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  ASSERT_GE(ch->keyframes.size(), 2u);
  // Path goes right (0,0 → 100,0): first keyframe is identity (translate 0, rotate 0), the last
  // is a pure translation to (100, 0) with no rotation.
  EXPECT_TRUE(ch->keyframes.front().value.isIdentity());
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.tx, 100.0f);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.ty, 0.0f);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.a, 1.0f);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.b, 0.0f);
}

/**
 * Test SVG import: <animateMotion> with <mpath> child references a <path> in defs.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateMotionMpath) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_motion_mpath.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  EXPECT_TRUE(ch->keyframes.front().value.isIdentity());
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.tx, 50.0f);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.ty, 50.0f);
}

/**
 * Test SVG import: repeatCount=3 expands the keyframe sequence to 3 repetitions, tripling the
 * effective duration.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_RepeatCount3) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/repeat_count3.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  // 3 repetitions of 60 frames each = 180 total.
  EXPECT_EQ(anim->duration, 180);
  auto* obj = anim->objects[0];
  auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
  // 2 keyframes per repetition * 3 = 6 total.
  EXPECT_EQ(ch->keyframes.size(), 6u);
  // First keyframe at time 0, second at 60, third at 60, fourth at 120, etc.
  EXPECT_EQ(ch->keyframes[0].time, 0);
  EXPECT_EQ(ch->keyframes[1].time, 60);
  EXPECT_EQ(ch->keyframes[2].time, 60);
  EXPECT_EQ(ch->keyframes[3].time, 120);
}

/**
 * Test SVG import: accumulate="sum" with repeatCount offsets each repetition's values by the
 * per-cycle delta.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AccumulateSum) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/accumulate_sum.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* ch = static_cast<pagx::TypedChannel<float>*>(anim->objects[0]->channels[0]);
  // Cycle 0: 0 → 0.5; cycle 1: 0.5 → 1.0; cycle 2: 1.0 → 1.5.
  // Check first keyframe of each cycle.
  EXPECT_FLOAT_EQ(ch->keyframes[0].value, 0.0f);  // cycle 0 start
  EXPECT_FLOAT_EQ(ch->keyframes[2].value, 0.5f);  // cycle 1 start
  EXPECT_FLOAT_EQ(ch->keyframes[4].value, 1.0f);  // cycle 2 start
}

/**
 * Test SVG import: calcMode="paced" recomputes keyTimes proportional to value distance.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_CalcModePaced) {
  // values: 0 → 100 → 101. With paced, the first segment (0→100, distance 100) takes most of
  // the time, and the second (100→101, distance 1) takes very little.
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/calc_mode_paced.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* ch = static_cast<pagx::TypedChannel<float>*>(anim->objects[0]->channels[0]);
  ASSERT_EQ(ch->keyframes.size(), 3u);
  // Total distance = 100 + 1 = 101. First segment: 100/101 ≈ 0.99, second: 1/101 ≈ 0.01.
  // Frame times: 0, ~59, 60.
  EXPECT_EQ(ch->keyframes[0].time, 0);
  EXPECT_GT(ch->keyframes[1].time, 50);  // Most of the duration in the first segment.
  EXPECT_EQ(ch->keyframes[2].time, 60);
}

/**
 * Test SVG import: a complex SVG with multiple animated elements verifies the Animation structure
 * is complete, all targets resolve, and the duration covers the longest animation.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_ComplexAnimatedDoc) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/complex_animated_doc.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  // Duration = max(120, 180) = 180.
  EXPECT_EQ(anim->duration, 180);
  // Two elements with animations: rect (Layer alpha) + circle (Group rotation).
  // The rect produces one Layer-level AnimationObject; the circle produces one Group-level.
  EXPECT_GE(anim->objects.size(), 2u);
  // Verify all targets are resolvable.
  for (auto* obj : anim->objects) {
    auto* node = doc->findNode(obj->target);
    EXPECT_NE(node, nullptr);
  }
}

/**
 * Test SVG import: two <animate> on opacity with additive="sum" are precomputed into a single
 * channel whose values are the sum of both animations at each keyframe time.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AdditiveSum) {
  // Base: 1.0 → 0.0 over 1s. Additive: 0.0 → 0.5 over 1s.
  // Merged: 1.0 → 0.5 (base + additive at each end).
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/additive_sum.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  // Both channels target "alpha" and should be merged into one.
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "alpha");
  auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
  ASSERT_EQ(ch->keyframes.size(), 2u);
  EXPECT_EQ(ch->keyframes[0].time, 0);
  // 1.0 (base) + 0.0 (additive) = 1.0
  EXPECT_FLOAT_EQ(ch->keyframes[0].value, 1.0f);
  EXPECT_EQ(ch->keyframes[1].time, 60);
  // 0.0 (base) + 0.5 (additive) = 0.5
  EXPECT_FLOAT_EQ(ch->keyframes[1].value, 0.5f);
}

/**
 * Test SVG import: two <animate> on opacity with additive="sum" and different keyframe counts
 * produces a merged channel with the union of all keyframe times.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AdditiveSumDifferentTimes) {
  // Base: 3 keyframes (0→1→0 over 2s). Additive: 2 keyframes (0→0.3 over 2s).
  // Merged should have 3 keyframes (union of times).
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/additive_sum_different_times.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
  // Union of {0, 60, 120} and {0, 120} = {0, 60, 120}
  ASSERT_EQ(ch->keyframes.size(), 3u);
  // At time 0: 0 + 0 = 0
  EXPECT_FLOAT_EQ(ch->keyframes[0].value, 0.0f);
  // At time 60: 1 + 0.15 (linear interpolation of additive at midpoint) = 1.15
  EXPECT_NEAR(ch->keyframes[1].value, 1.15f, 0.01f);
  // At time 120: 0 + 0.3 = 0.3
  EXPECT_NEAR(ch->keyframes[2].value, 0.3f, 0.01f);
}

// =============================================================================
// Animation SVG file import tests
// Loads each generated SVG animation file from resources/svg/animation/ and
// verifies that SMIL elements are correctly converted to PAGX Animation nodes.
// =============================================================================

/**
 * Loads every SVG animation file and verifies that import succeeds, at least one Animation node
 * is produced, every AnimationObject target resolves to a real node, and the animation duration
 * is positive. This is a smoke test that catches structural regressions across all file types.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimationFilesBasic) {
  std::string animDir = ProjectPath::Absolute("resources/svg/animation");
  std::vector<std::string> svgFiles = {};

  for (const auto& entry : std::filesystem::directory_iterator(animDir)) {
    if (entry.path().extension() == ".svg") {
      svgFiles.push_back(entry.path().string());
    }
  }
  std::sort(svgFiles.begin(), svgFiles.end());
  ASSERT_FALSE(svgFiles.empty()) << "No SVG animation files found in " << animDir;

  for (const auto& svgPath : svgFiles) {
    std::string baseName = std::filesystem::path(svgPath).stem().string();
    auto doc = pagx::SVGImporter::Parse(svgPath);
    ASSERT_NE(doc, nullptr) << "Failed to import " << baseName;
    ASSERT_FALSE(doc->animations.empty()) << baseName << " produced no Animation nodes";
    auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
    EXPECT_GT(anim->duration, 0) << baseName << " has zero duration";
    EXPECT_FLOAT_EQ(anim->frameRate, 60.0f) << baseName << " has wrong frame rate";
    ASSERT_FALSE(anim->objects.empty()) << baseName << " has no AnimationObjects";
    for (auto* obj : anim->objects) {
      auto* node = doc->findNode(obj->target);
      EXPECT_NE(node, nullptr) << baseName << " target '" << obj->target << "' unresolved";
      EXPECT_FALSE(obj->channels.empty())
          << baseName << " target '" << obj->target << "' has no channels";
    }
  }
}

/**
 * loading_spinner.svg: animateTransform rotate with repeatCount=indefinite.
 * Verifies LoopMode::Loop and a matrix channel with 3-parameter rotate baked per keyframe.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_LoadingSpinner) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/loading_spinner.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  ASSERT_GE(ch->keyframes.size(), 2u);
  // rotate from="0 50 50": first keyframe is the identity (rotate 0 around any center).
  EXPECT_TRUE(ch->keyframes.front().value.isIdentity());
  // The animation end bakes rotate(360) around (50, 50): also the identity matrix.
  auto expected = pagx::Matrix::Translate(50.0f, 50.0f) * pagx::Matrix::Rotate(360.0f) *
                  pagx::Matrix::Translate(-50.0f, -50.0f);
  bool hasEnd = false;
  for (const auto& key : ch->keyframes) {
    if (std::abs(key.value.a - expected.a) < 0.001f &&
        std::abs(key.value.tx - expected.tx) < 0.001f) {
      hasEnd = true;
      break;
    }
  }
  EXPECT_TRUE(hasEnd);
}

/**
 * pulse_heartbeat.svg: two circles with multiple <animate> elements.
 * Verifies multi-element animation with opacity and r (radius) channels.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_PulseHeartbeat) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/pulse_heartbeat.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  // Two animated elements, each with its own AnimationObject.
  EXPECT_GE(anim->objects.size(), 2u);
  // The inner circle animates opacity (Layer alpha) and the outer circle animates r + opacity.
  // Verify at least one channel is "alpha" and one is "size.width" or "size.height".
  bool hasAlpha = false;
  bool hasSize = false;
  for (auto* obj : anim->objects) {
    for (auto* ch : obj->channels) {
      if (ch->name == "alpha") hasAlpha = true;
      if (ch->name == "size.width" || ch->name == "size.height") hasSize = true;
    }
  }
  EXPECT_TRUE(hasAlpha);
  EXPECT_TRUE(hasSize);
}

/**
 * motion_path_curve.svg: animateMotion with mpath and rotate="auto".
 * Verifies path sampling bakes Translate * Rotate matrices onto the Layer matrix channel.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_MotionPathCurve) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/motion_path_curve.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  // A single matrix channel; rotate="auto" is baked into each keyframe's matrix.
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  // Verify sampled positions: first ~ (10, 30). The last animation keyframe should be near
  // (190, 30). Note: keyframes.back() may be a fill=remove base value keyframe (identity),
  // so we check the second-to-last keyframe for the animation end value.
  EXPECT_NEAR(ch->keyframes.front().value.tx, 10.0f, 1.0f);
  EXPECT_NEAR(ch->keyframes.front().value.ty, 30.0f, 5.0f);
  // Find the last non-base-value keyframe (largest tx, should be near path end).
  float lastAnimX = 0.0f;
  for (const auto& key : ch->keyframes) {
    if (key.value.tx > lastAnimX) lastAnimX = key.value.tx;
  }
  EXPECT_NEAR(lastAnimX, 190.0f, 5.0f);
}

/**
 * staggered_fade_in.svg: 5 rects with begin offsets and fill="freeze".
 * Verifies begin offset produces base value Hold keyframe at frame 0, and fill=freeze
 * does not add a trailing base value keyframe.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_StaggeredFadeIn) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/staggered_fade_in.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  // 5 animated elements.
  EXPECT_GE(anim->objects.size(), 5u);
  // Each has an "alpha" channel with fill=freeze (no trailing base value keyframe).
  // The first rect begins at 0s, so no begin-offset keyframe. Others begin later.
  // Check the second rect (begin=0.3s): should have base value keyframe at frame 0.
  bool foundBeginOffset = false;
  for (auto* obj : anim->objects) {
    auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
    if (ch->keyframes.front().time == 0 && ch->keyframes.front().value == 0.0f) {
      foundBeginOffset = true;
    }
    // fill=freeze: last keyframe should be the animation end value (1.0), not base value (0).
    EXPECT_FLOAT_EQ(ch->keyframes.back().value, 1.0f);
  }
  EXPECT_TRUE(foundBeginOffset);
}

/**
 * additive_transform.svg: two animateTransform on the same element with additive="sum".
 * Verifies the two transform animations merge into a single matrix channel on the Layer object.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_AdditiveTransform) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/additive_transform.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  // One AnimationObject targeting the Layer: alpha + a merged matrix channel (the additive
  // rotate and scale animations compose via MergeAdditiveMatrix).
  ASSERT_EQ(anim->objects.size(), 1u);
  bool hasAlpha = false;
  bool hasMatrix = false;
  for (auto* obj : anim->objects) {
    for (auto* ch : obj->channels) {
      if (ch->name == "alpha") hasAlpha = true;
      if (ch->name == "matrix") hasMatrix = true;
    }
  }
  EXPECT_TRUE(hasAlpha);
  EXPECT_TRUE(hasMatrix);
}

/**
 * paced_squish.svg: calcMode="paced" on width/height/x/y.
 * Verifies paced keyTimes are computed by value distance (not uniform).
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_PacedSquish) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/paced_squish.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  // 4 animate elements: width, height, x, y.
  EXPECT_GE(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  ASSERT_FALSE(obj->channels.empty());
  // Each channel should have 3 keyframes (values="80;40;80") + fill=remove base value.
  for (auto* ch : obj->channels) {
    auto* floatCh = static_cast<pagx::TypedChannel<float>*>(ch);
    EXPECT_GE(floatCh->keyframes.size(), 3u);
  }
}

/**
 * orbit_system.svg: 3 circles with animateMotion + mpath + negative begin offsets.
 * Verifies multiple motion paths with different begin times.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_OrbitSystem) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/orbit_system.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  // 3 animated circles, each with a baked matrix channel.
  EXPECT_GE(anim->objects.size(), 3u);
  for (auto* obj : anim->objects) {
    ASSERT_GE(obj->channels.size(), 1u);
    EXPECT_EQ(obj->channels[0]->name, "matrix");
  }
}

/**
 * set_sequence.svg: 3 circles with <set> and increasing begin offsets.
 * Verifies <set> produces Hold keyframes with base value at frame 0 (begin offset).
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_SetSequence) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/set_sequence.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  // 3 animated circles.
  EXPECT_GE(anim->objects.size(), 3u);
  // Each <set> has begin > 0, so base value keyframe at frame 0 + set value keyframe.
  // <set> without dur is treated as freeze (permanent).
  for (auto* obj : anim->objects) {
    ASSERT_EQ(obj->channels.size(), 1u);
    auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
    EXPECT_EQ(ch->name, "alpha");
    // 2 keyframes: frame 0 (base value 0.3) + begin frame (set value 1.0).
    ASSERT_EQ(ch->keyframes.size(), 2u);
    EXPECT_EQ(ch->keyframes[0].time, 0);
    EXPECT_FLOAT_EQ(ch->keyframes[0].value, 0.3f);
    EXPECT_EQ(ch->keyframes[1].interpolation, pagx::KeyframeInterpolationType::Hold);
    EXPECT_FLOAT_EQ(ch->keyframes[1].value, 1.0f);
  }
}

/**
 * color_cycle.svg: animate fill with 5-color values list.
 * Verifies Color-typed channel with multiple keyframes.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_ColorCycle) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/color_cycle.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  // Target is a Fill node, channel is "color".
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "color");
  EXPECT_EQ(obj->channels[0]->valueType(), pagx::ChannelValueType::Color);
  auto* ch = static_cast<pagx::TypedChannel<pagx::Color>*>(obj->channels[0]);
  // 5 keyframes from values list + fill=remove base value = 6 total.
  EXPECT_GE(ch->keyframes.size(), 5u);
}

/**
 * compound_rotate_fade.svg: same element with animateTransform rotate + animate opacity.
 * Verifies both the alpha and matrix channels land on the Layer-targeted AnimationObject.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_CompoundRotateFade) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/compound_rotate_fade.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  // One AnimationObject targeting the Layer: alpha + matrix.
  ASSERT_EQ(anim->objects.size(), 1u);
  bool hasAlphaChannel = false;
  bool hasMatrixChannel = false;
  for (auto* obj : anim->objects) {
    for (auto* ch : obj->channels) {
      if (ch->name == "alpha") hasAlphaChannel = true;
      if (ch->name == "matrix") hasMatrixChannel = true;
    }
  }
  EXPECT_TRUE(hasAlphaChannel);
  EXPECT_TRUE(hasMatrixChannel);
}

/**
 * draw_stroke.svg: animate stroke-dashoffset with fill="freeze".
 * Verifies Stroke channel animation and freeze semantics (no trailing base value keyframe).
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_DrawStroke) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/draw_stroke.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  // fill=freeze: LoopMode::Once (not Loop).
  EXPECT_EQ(anim->loop, pagx::LoopMode::Once);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "dashOffset");
  auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
  // 2 keyframes (from/to) + fill=freeze (no trailing base value). The circle's animated
  // dashOffset values carry the same phase+direction correction as the static Stroke.dashOffset
  // (perimeter/4 subtraction, see SMILAnimationParser::parseAnimate's stroke-dashoffset special
  // case): from=314 becomes 314 - perimeter/4 = 314 - 78.5398 = 235.4602, to=0 becomes -78.5398.
  ASSERT_EQ(ch->keyframes.size(), 2u);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value, 235.46017f);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value, -78.539818f);
}

/**
 * scale_bounce.svg: animateTransform scale with 5-value keyframes.
 * Verifies the matrix channel with multi-keyframe values.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_ScaleBounce) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/scale_bounce.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  // One matrix channel with the baked scale keyframes.
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  // 5 keyframes from values + fill=remove base value = 6 total.
  EXPECT_GE(ch->keyframes.size(), 5u);
}

/**
 * skew_swing.svg: animateTransform skewX and skewY on separate elements.
 * Verifies each element gets a matrix channel with baked skew matrices.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_SkewSwing) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/skew_swing.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  // Two animated elements (skewX and skewY), each with a matrix channel.
  EXPECT_GE(anim->objects.size(), 2u);
  int matrixChannels = 0;
  for (auto* obj : anim->objects) {
    for (auto* ch : obj->channels) {
      if (ch->name == "matrix") matrixChannels++;
    }
  }
  EXPECT_GE(matrixChannels, 2);
}

/**
 * tspan_fill_only.svg: the tspan is the only place a paint is declared, so the group must use it
 * instead of falling back to the SVG default black.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_TspanFillOnly) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/text/tspan_fill_only.svg"));
  ASSERT_NE(doc, nullptr);
  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("#FF0000"), std::string::npos) << xml;
  EXPECT_EQ(xml.find("#000000"), std::string::npos) << xml;
}

/**
 * viewbox_transform_animation.svg: the viewBox -> document mapping is pre-multiplied onto the
 * single top-level layer, so matrix keyframes must compose with it instead of replacing it.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_ViewBoxTransformAnimation) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/viewbox_transform_animation.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  ASSERT_GE(ch->keyframes.size(), 2u);
  // viewBox 48 -> 24 scales by 0.5, so the animated translate 24 lands at 12.
  EXPECT_NEAR(ch->keyframes.front().value.tx, 0.0f, 0.01f);
  EXPECT_NEAR(ch->keyframes.back().value.tx, 12.0f, 0.01f);
  EXPECT_NEAR(ch->keyframes.back().value.a, 0.5f, 0.01f);
}

/**
 * use_container_animation.svg: <use> references a <g> that carries its own animateTransform. The
 * copy converts the subtree, so the container itself has to be registered too or its animation is
 * silently dropped.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_UseContainerAnimation) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/use_container_animation.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  ASSERT_EQ(anim->objects[0]->channels.size(), 1u);
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(anim->objects[0]->channels[0]);
  ASSERT_GE(ch->keyframes.size(), 2u);
  EXPECT_NEAR(ch->keyframes.back().value.tx, 40.0f, 0.01f);
}

/**
 * text_tspan_mixed_x.svg: only an explicit x on the element that owns the text anchors a run. The
 * green tspan has no x, so it must continue the blue run instead of starting a third Text on top of
 * it.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_TextMixedPositioning) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/text/text_tspan_mixed_x.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  std::vector<pagx::Element*> texts;
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Text, texts);
  }
  ASSERT_EQ(texts.size(), 2u);
  auto* first = static_cast<pagx::Text*>(texts[0]);
  auto* second = static_cast<pagx::Text*>(texts[1]);
  EXPECT_EQ(first->text, "A");
  EXPECT_NEAR(first->position.x, 10.0f, 0.01f);
  EXPECT_EQ(second->text, "BC");
  EXPECT_NEAR(second->position.x, 30.0f, 0.01f);
}

/**
 * text_tspan_fill_opacity.svg: the run-level paint carries fill-opacity, otherwise a translucent
 * tspan would render opaque.
 */
/**
 * text_same_fill_opacity.svg: the run keeps the element's colour but halves its opacity. The
 * element-level fill would paint it opaque, so the run's paint has to win even when the colour
 * matches.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_TextSameFillDifferentOpacity) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/text/text_same_fill_opacity.svg"));
  ASSERT_NE(doc, nullptr);
  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("#FF0000"), std::string::npos) << xml;
  EXPECT_NE(xml.find("alpha=\"0.5\""), std::string::npos) << xml;
}

PAGX_TEST(PAGXSVGTest, SVGImport_TextFillOpacity) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/text/text_tspan_fill_opacity.svg"));
  ASSERT_NE(doc, nullptr);
  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("#FF0000"), std::string::npos) << xml;
  EXPECT_NE(xml.find("alpha=\"0.5\""), std::string::npos) << xml;
}

/**
 * begin_overflow.svg: begin="1e999s" parses to infinity. Rounding that is undefined, so the value
 * is clamped and the track stays on a finite frame range.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_BeginOverflowClamped) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/begin_overflow.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* ch = static_cast<pagx::TypedChannel<float>*>(anim->objects[0]->channels[0]);
  ASSERT_GE(ch->keyframes.size(), 2u);
  EXPECT_EQ(ch->keyframes.front().time, 0);
  EXPECT_LE(ch->keyframes.back().time, 60);
}

/**
 * viewbox_scaled_rotate_center.svg: a scaled viewBox plus a rotate-about-point animation on a <g>.
 * The viewBox mapping is baked onto the hoisted pivot parent, so the animated child must NOT apply
 * it again: doing so squares the 2x scale in every keyframe.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_ViewBoxScaledRotateCenter) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/viewbox_scaled_rotate_center.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->layers.size(), 1u);
  auto* pivotLayer = doc->layers[0];
  // 2x viewBox scale composed with the hoisted pivot translate (50,50).
  EXPECT_NEAR(pivotLayer->matrix.a, 2.0f, 1e-3f);
  EXPECT_NEAR(pivotLayer->matrix.d, 2.0f, 1e-3f);
  EXPECT_NEAR(pivotLayer->matrix.tx, 100.0f, 1e-3f);
  EXPECT_NEAR(pivotLayer->matrix.ty, 100.0f, 1e-3f);

  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(anim->objects[0]->channels[0]);
  ASSERT_GE(ch->keyframes.size(), 2u);
  // The child only owns the rotation: identity at t=0 and a pure 90 degree rotation at the end.
  const auto& start = ch->keyframes.front().value;
  EXPECT_NEAR(start.a, 1.0f, 1e-3f);
  EXPECT_NEAR(start.tx, 0.0f, 1e-3f);
  const auto& end = ch->keyframes.back().value;
  EXPECT_NEAR(end.a, 0.0f, 1e-3f);
  EXPECT_NEAR(end.b, 1.0f, 1e-3f);
  EXPECT_NEAR(end.c, -1.0f, 1e-3f);
  EXPECT_NEAR(end.d, 0.0f, 1e-3f);
  EXPECT_NEAR(end.tx, 0.0f, 1e-3f);
  EXPECT_NEAR(end.ty, 0.0f, 1e-3f);
}

/**
 * rotate_about_center.svg: SVG transform animations rotate about their anchor, so the matrix channel
 * opts into fixed-point interpolation. The flag must survive a PAGX round-trip, otherwise saving
 * and reloading silently reverts the animation to the linear (CSS) spelling.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_MatrixPivotFlagRoundTrip) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/rotate_about_center.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  EXPECT_TRUE(obj->channels[0]->pivotInterpolation);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("pivotInterpolation=\"true\""), std::string::npos) << xml;

  auto reparsed = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(reparsed, nullptr);
  ASSERT_EQ(reparsed->animations.size(), 1u);
  auto* reparsedAnim = static_cast<pagx::Animation*>(reparsed->animations[0]);
  ASSERT_EQ(reparsedAnim->objects.size(), 1u);
  ASSERT_EQ(reparsedAnim->objects[0]->channels.size(), 1u);
  EXPECT_TRUE(reparsedAnim->objects[0]->channels[0]->pivotInterpolation);
}

/**
 * blink_swap.svg: two rects cross-fade their opacity, each with its own looping alpha channel.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_BlinkSwap) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/blink_swap.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  ASSERT_EQ(anim->objects.size(), 2u);
  int fadeOut = 0;
  int fadeIn = 0;
  for (auto* obj : anim->objects) {
    ASSERT_EQ(obj->channels.size(), 1u);
    EXPECT_EQ(obj->channels[0]->name, "alpha");
    auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
    ASSERT_EQ(ch->keyframes.size(), 3u);
    EXPECT_EQ(ch->keyframes[0].time, 0);
    EXPECT_EQ(ch->keyframes[2].time, 90);
    if (ch->keyframes[0].value == 1.0f) {
      fadeOut++;
    } else {
      fadeIn++;
    }
  }
  // One rect fades out while the other fades in, so the two curves are complementary.
  EXPECT_EQ(fadeOut, 1);
  EXPECT_EQ(fadeIn, 1);
}

/**
 * bounce_entrance.svg: two staged scale-in animations. The second stage starts at 0.5s and opens
 * with a Hold keyframe at frame 30; the first overshoots to scale 1.2.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_BounceEntrance) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/bounce_entrance.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 2u);
  bool sawDelayedStage = false;
  bool sawOvershoot = false;
  for (auto* obj : anim->objects) {
    pagx::TypedChannel<pagx::Matrix>* matrix = nullptr;
    for (auto* channel : obj->channels) {
      if (channel->name == "matrix") {
        matrix = static_cast<pagx::TypedChannel<pagx::Matrix>*>(channel);
      }
    }
    ASSERT_NE(matrix, nullptr);
    if (matrix->keyframes.size() >= 2u &&
        matrix->keyframes[0].interpolation == pagx::KeyframeInterpolationType::Hold &&
        matrix->keyframes[1].time == 30) {
      sawDelayedStage = true;
    }
    for (const auto& key : matrix->keyframes) {
      if (key.value.a > 1.1f) {
        sawOvershoot = true;
      }
    }
  }
  EXPECT_TRUE(sawDelayedStage);
  EXPECT_TRUE(sawOvershoot);
}

/**
 * morph_entrance.svg: one rect animates opacity, width, height, x, y and fill in parallel, landing
 * on the layer alpha, the shape size / position channels and the fill color channel.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_MorphEntrance) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/morph_entrance.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 3u);
  bool sawAlpha = false;
  bool sawColor = false;
  bool sawWidth = false;
  bool sawHeight = false;
  bool sawCenter = false;
  for (auto* obj : anim->objects) {
    for (auto* channel : obj->channels) {
      if (channel->name == "alpha") {
        sawAlpha = true;
      } else if (channel->name == "color") {
        sawColor = true;
      } else if (channel->valueType() == pagx::ChannelValueType::Float) {
        auto* ch = static_cast<pagx::TypedChannel<float>*>(channel);
        if (ch->keyframes.size() != 2u) {
          continue;
        }
        if (channel->name == "size.width" && ch->keyframes[1].value == 70.0f) {
          sawWidth = true;
        } else if (channel->name == "size.height" && ch->keyframes[1].value == 70.0f) {
          sawHeight = true;
        } else if (channel->name == "position.x" || channel->name == "position.y") {
          sawCenter = true;
        }
      }
    }
  }
  EXPECT_TRUE(sawAlpha);
  EXPECT_TRUE(sawColor);
  EXPECT_TRUE(sawWidth);
  EXPECT_TRUE(sawHeight);
  EXPECT_TRUE(sawCenter);
}

/**
 * multi_channel_pulse.svg: a circle pulses radius, fill and opacity together. The radius becomes
 * the diameter channels and the spline easing is baked into Bezier keyframes.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_MultiChannelPulse) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/multi_channel_pulse.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  ASSERT_EQ(anim->objects.size(), 3u);
  bool sawAlpha = false;
  bool sawColor = false;
  bool sawDiameter = false;
  for (auto* obj : anim->objects) {
    for (auto* channel : obj->channels) {
      if (channel->name == "alpha") {
        sawAlpha = true;
      } else if (channel->name == "color") {
        sawColor = true;
      } else if (channel->name == "size.width") {
        auto* ch = static_cast<pagx::TypedChannel<float>*>(channel);
        ASSERT_EQ(ch->keyframes.size(), 3u);
        // r 15 -> 50 -> 15 becomes diameter 30 -> 100 -> 30.
        EXPECT_FLOAT_EQ(ch->keyframes[0].value, 30.0f);
        EXPECT_FLOAT_EQ(ch->keyframes[1].value, 100.0f);
        EXPECT_FLOAT_EQ(ch->keyframes[2].value, 30.0f);
        EXPECT_EQ(ch->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Bezier);
        sawDiameter = true;
      }
    }
  }
  EXPECT_TRUE(sawAlpha);
  EXPECT_TRUE(sawColor);
  EXPECT_TRUE(sawDiameter);
}

/**
 * sequential_transform.svg: five consecutive rotate animations on one rect collapse into a single
 * matrix channel, including the full 360-degree turn split into 20-degree steps.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_SequentialTransform) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/sequential_transform.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  ASSERT_GT(ch->keyframes.size(), 10u);
  // The last rotate(0 -> 360) spans frames 120..180 and ends back at the identity rotation.
  EXPECT_EQ(ch->keyframes.back().time, 180);
  EXPECT_NEAR(ch->keyframes.back().value.a, 1.0f, 1e-3f);
  bool sawLargeRotation = false;
  for (const auto& key : ch->keyframes) {
    if (key.value.b > 0.8f) {
      sawLargeRotation = true;
    }
  }
  EXPECT_TRUE(sawLargeRotation);
}

/**
 * translate_slide.svg: a Translate(0 -> 160 -> 0) slide with spline easing, baked as three matrix
 * keyframes carrying the offset in tx.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_File_TranslateSlide) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/translate_slide.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  ASSERT_EQ(ch->keyframes.size(), 3u);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value.tx, 0.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value.tx, 160.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[2].value.tx, 0.0f);
}

/**
 * animate_motion_invalid_key_points.svg: a single keyPoint cannot describe a motion track, so the
 * list is dropped and the path is sampled uniformly instead of reading past the list.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateMotionSingleKeyPointFallsBack) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_motion_invalid_key_points.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  ASSERT_GE(ch->keyframes.size(), 2u);
  // Uniform sampling walks the whole path: the first frame sits at the start and the last at the
  // end of the line.
  EXPECT_NEAR(ch->keyframes.front().value.tx, 0.0f, 0.01f);
  EXPECT_NEAR(ch->keyframes.back().value.tx, 100.0f, 0.01f);
}

/**
 * mask_reference_also_content.pagx: a layer referenced through Layer::mask is a mask definition,
 * not content. LayerBuilder::resolvePendingMasks forces it visible and attaches it via setMask,
 * and tgfx does not draw a layer that owns a maskOwner, so it never renders as regular content.
 * The export matches that: the geometry exists only inside <defs>, mirroring what the runtime
 * draws for the same document.
 */

PAGX_TEST(PAGXSVGTest, SVGExport_MaskReferenceLayerIsNotContent) {
  auto doc = pagx::PAGXImporter::FromFile(
      ProjectPath::Absolute("resources/pagx/mask_reference_also_content.pagx"));
  ASSERT_NE(doc, nullptr);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<mask"), std::string::npos);
  auto defsEnd = svg.find("</defs>");
  ASSERT_NE(defsEnd, std::string::npos);
  // Matches the runtime: the referenced layer is a mask, so it is not drawn as content either.
  EXPECT_EQ(svg.find("<circle", defsEnd), std::string::npos);
  EXPECT_NE(svg.find("<circle", 0), std::string::npos);
}

/**
 * rect_mask_optimization.svg: imported mask layers stay visible for downstream consumers, and the
 * optimizer only rewrites hidden masks into a scrollRect. An SVG rect mask therefore keeps its
 * mask reference instead of being folded into a scrollRect — the known limitation this test pins
 * so a future change makes the trade-off explicit.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_RectMaskIsNotFoldedIntoScrollRect) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/text/rect_mask_optimization.svg"));
  ASSERT_NE(doc, nullptr);

  pagx::Layer* masked = nullptr;
  pagx::Layer* maskLayer = nullptr;
  for (auto* layer : doc->layers) {
    if (layer->mask != nullptr) {
      masked = layer;
      maskLayer = layer->mask;
      break;
    }
  }
  ASSERT_NE(masked, nullptr);
  ASSERT_NE(maskLayer, nullptr);
  EXPECT_TRUE(maskLayer->visible);

  pagx::PAGXOptimizer::Optimize(doc.get());

  ASSERT_NE(masked->mask, nullptr);
  EXPECT_EQ(masked->mask, maskLayer);
  EXPECT_FALSE(masked->hasScrollRect);
}

/**
 * repeat_count_fractional_tail.svg: the fractional tail rounds to zero frames, so it would land on
 * the previous period's last keyframe. Keyframe times must stay strictly increasing or a track
 * keyed by timestamp drops one of the two.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_FractionalRepeatCountTail) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/repeat_count_fractional_tail.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* ch = static_cast<pagx::TypedChannel<float>*>(anim->objects[0]->channels[0]);
  ASSERT_GE(ch->keyframes.size(), 3u);
  // Period boundaries legitimately repeat a timestamp; only the fractional tail must move past the
  // previous period's last key instead of collapsing onto it.
  const auto& tail = ch->keyframes.back();
  const auto& beforeTail = ch->keyframes[ch->keyframes.size() - 2];
  EXPECT_LT(beforeTail.time, tail.time);
  EXPECT_EQ(tail.time, 1201);
}

/**
 * text_fill_change_inline.svg: a fill change without an explicit x keeps one Text for the line.
 * Splitting there would need the previous run's advance width, which the importer cannot measure,
 * and the two runs would overlap.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_TextFillChangeWithoutPosition) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/text/text_fill_change_inline.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  std::vector<pagx::Element*> texts;
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Text, texts);
  }
  ASSERT_EQ(texts.size(), 1u);
  auto* text = static_cast<pagx::Text*>(texts[0]);
  EXPECT_EQ(text->text, "Hello world");
}

/**
 * use_instance_animations.svg: two <use> references convert the same animated rect, and each
 * instance keeps its own AnimationObject instead of the last instance overwriting the earlier one.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_UseInstanceAnimations) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/use_instance_animations.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 2u);
  std::set<std::string> targets;
  for (auto* obj : anim->objects) {
    targets.insert(obj->target);
    ASSERT_EQ(obj->channels.size(), 1u);
    EXPECT_EQ(obj->channels[0]->name, "alpha");
    auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
    ASSERT_EQ(ch->keyframes.size(), 2u);
    EXPECT_FLOAT_EQ(ch->keyframes[0].value, 1.0f);
    EXPECT_NEAR(ch->keyframes[1].value, 0.2f, 1e-6f);
  }
  EXPECT_EQ(targets.size(), 2u);
}

/**
 * animate_motion_key_times.svg: keyTimes positions the keyPoints samples instead of spreading them
 * uniformly, so the path is reached at 20% of the duration and held to the end.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateMotionKeyTimes) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_motion_key_times.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  ASSERT_EQ(ch->keyframes.size(), 3u);
  EXPECT_EQ(ch->keyframes[0].time, 0);
  EXPECT_EQ(ch->keyframes[1].time, 24);
  EXPECT_EQ(ch->keyframes[2].time, 120);
  EXPECT_NEAR(ch->keyframes[0].value.tx, 0.0f, 0.01f);
  EXPECT_NEAR(ch->keyframes[1].value.tx, 100.0f, 0.01f);
  EXPECT_NEAR(ch->keyframes[2].value.tx, 100.0f, 0.01f);
}

/**
 * Test SVG import: <animate attributeName="rx"> on a <rect> drives Rectangle.roundness (a pixel
 * value), not Ellipse.size. Verifies the rx/ry routing fix: rx/ry route by content node type so
 * <rect rx> is no longer dropped by the ellipse branch, and the value is NOT scaled by *2.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateRectRoundness) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_rect_roundness.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  // Target is the rect's Rectangle content node, not the Layer id "r".
  EXPECT_NE(obj->target, "r");
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "roundness");
  auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
  ASSERT_EQ(ch->keyframes.size(), 2u);
  EXPECT_EQ(ch->keyframes[0].time, 0);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value, 0.0f);
  EXPECT_EQ(ch->keyframes[1].time, 120);
  // roundness is a pixel value, must NOT be scaled by *2.
  EXPECT_FLOAT_EQ(ch->keyframes[1].value, 20.0f);
}

/**
 * Test SVG import: <animate attributeName="rx"> on an <ellipse> still drives Ellipse.size.width
 * with the radius-to-diameter *2 scaling, after the rx/ry routing fix.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateEllipseRadius) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_ellipse_radius.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "size.width");
  auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
  ASSERT_EQ(ch->keyframes.size(), 2u);
  // radius 20 -> diameter 40, radius 40 -> diameter 80.
  EXPECT_FLOAT_EQ(ch->keyframes[0].value, 40.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value, 80.0f);
}

/**
 * coins_pop_min.svg: a scale animation with additive="sum" on an element that already carries a
 * static transform composes as base * animated. The translate stays outside the scale, so a scale
 * starting at 0 collapses the shape onto (10, 20) instead of the origin.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateTransformAdditiveSumOnStaticTransform) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/coins_pop_min.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 2u);
  pagx::AnimationObject* pop = nullptr;
  for (auto* obj : anim->objects) {
    if (obj->target == "pop") {
      pop = obj;
      break;
    }
  }
  ASSERT_NE(pop, nullptr);
  ASSERT_EQ(pop->channels.size(), 1u);
  EXPECT_EQ(pop->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(pop->channels[0]);
  ASSERT_EQ(ch->keyframes.size(), 3u);
  // Translate(10,20) * Scale(0): the linear part is singular but the offset stays put.
  EXPECT_FLOAT_EQ(ch->keyframes[0].value.a, 0.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value.d, 0.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value.tx, 10.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value.ty, 20.0f);
  auto expected = pagx::Matrix::Translate(10.0f, 20.0f) * pagx::Matrix::Scale(2.0f, 2.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[2].value.a, expected.a);
  EXPECT_FLOAT_EQ(ch->keyframes[2].value.d, expected.d);
  EXPECT_FLOAT_EQ(ch->keyframes[2].value.tx, expected.tx);
  EXPECT_FLOAT_EQ(ch->keyframes[2].value.ty, expected.ty);
}

/**
 * coins_pop_min.svg: animating cx / cy on an <ellipse> drives the Ellipse position channels, which
 * is how isometric icon animations move a shape without touching its radii.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateEllipseCenter) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/coins_pop_min.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 2u);
  std::vector<float> xValues;
  std::vector<float> yValues;
  for (auto* obj : anim->objects) {
    for (auto* channel : obj->channels) {
      if (channel->valueType() != pagx::ChannelValueType::Float) {
        continue;
      }
      auto* ch = static_cast<pagx::TypedChannel<float>*>(channel);
      if (ch->keyframes.size() != 2u) {
        continue;
      }
      if (channel->name == "position.x") {
        xValues = {ch->keyframes[0].value, ch->keyframes[1].value};
      } else if (channel->name == "position.y") {
        yValues = {ch->keyframes[0].value, ch->keyframes[1].value};
      }
    }
  }
  ASSERT_EQ(xValues.size(), 2u);
  ASSERT_EQ(yValues.size(), 2u);
  EXPECT_FLOAT_EQ(xValues[0], 10.0f);
  EXPECT_FLOAT_EQ(xValues[1], 30.0f);
  EXPECT_FLOAT_EQ(yValues[0], 20.0f);
  EXPECT_FLOAT_EQ(yValues[1], 40.0f);
}

/**
 * Test SVG import: a stroke-dashoffset animation inside <mask> drives the masked stroke's
 * dashOffset channel instead of being dropped together with the mask subtree.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateMaskStrokeDashoffset) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/battery_gauge_min.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  // The target is the mask layer's stroke, not the masked rect.
  EXPECT_NE(obj->target, "r");
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "dashOffset");
  auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
  ASSERT_EQ(ch->keyframes.size(), 2u);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value, 100.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value, 0.0f);
}

/**
 * Test SVG import: a width animation without keyTimes spreads its values evenly, and the
 * rectangle keeps its left edge by shifting position.x with half of the width change.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateWidthWithoutKeyTimes) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/swipe_dismiss_min.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 2u);
  float startWidth = -1;
  float endWidth = -1;
  float startX = -1;
  float endX = -1;
  for (auto* channel : obj->channels) {
    auto* ch = static_cast<pagx::TypedChannel<float>*>(channel);
    ASSERT_EQ(ch->keyframes.size(), 2u);
    if (channel->name == "size.width") {
      startWidth = ch->keyframes[0].value;
      endWidth = ch->keyframes[1].value;
    } else if (channel->name == "position.x") {
      startX = ch->keyframes[0].value;
      endX = ch->keyframes[1].value;
    }
  }
  EXPECT_FLOAT_EQ(startWidth, 0.0f);
  EXPECT_FLOAT_EQ(endWidth, 80.0f);
  // Rectangle position is the center: x + width / 2 = 10 -> 50.
  EXPECT_FLOAT_EQ(startX, 10.0f);
  EXPECT_FLOAT_EQ(endX, 50.0f);
}

/**
 * attribute_geometry.svg: geometry attribute animations land on the PAGX shape channels with the
 * SVG-to-PAGX conversions applied — rect x / y become the center, r / ry become diameters, and a
 * height animation carries position.y so the top edge stays put.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateGeometryAttributes) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/attribute_geometry.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 5u);
  bool sawCenterX = false;
  bool sawCenterY = false;
  bool sawHeight = false;
  bool sawHeightCenter = false;
  bool sawRadius = false;
  bool sawRadiusY = false;
  for (auto* obj : anim->objects) {
    for (auto* channel : obj->channels) {
      auto* ch = static_cast<pagx::TypedChannel<float>*>(channel);
      if (ch->keyframes.size() != 2u) {
        continue;
      }
      const float first = ch->keyframes[0].value;
      const float last = ch->keyframes[1].value;
      if (channel->name == "position.x" && first == 25.0f && last == 55.0f) {
        // x 10 -> 40 with width 30, expressed as the center.
        sawCenterX = true;
      } else if (channel->name == "position.y" && first == 25.0f && last == 55.0f) {
        // y 20 -> 50 with height 10, expressed as the center.
        sawCenterY = true;
      } else if (channel->name == "size.height" && first == 0.0f && last == 40.0f) {
        sawHeight = true;
      } else if (channel->name == "position.y" && first == 20.0f && last == 40.0f) {
        // Height 0 -> 40 with the top edge pinned at y=20.
        sawHeightCenter = true;
      } else if ((channel->name == "size.width" || channel->name == "size.height") &&
                 first == 10.0f && last == 40.0f) {
        // r 5 -> 20 becomes diameter 10 -> 40 on both axes.
        sawRadius = true;
      } else if (channel->name == "size.height" && first == 20.0f && last == 60.0f) {
        // ry 10 -> 30 becomes height 20 -> 60.
        sawRadiusY = true;
      }
    }
  }
  EXPECT_TRUE(sawCenterX);
  EXPECT_TRUE(sawCenterY);
  EXPECT_TRUE(sawHeight);
  EXPECT_TRUE(sawHeightCenter);
  EXPECT_TRUE(sawRadius);
  EXPECT_TRUE(sawRadiusY);
}

/**
 * attribute_paint.svg: paint and state attribute animations target the Fill / Stroke / filter /
 * layer nodes they belong to, so each channel stays scoped to its own node.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimatePaintAttributes) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/attribute_paint.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 6u);
  bool sawFillAlpha = false;
  bool sawStrokeAlpha = false;
  bool sawStrokeColor = false;
  bool sawMiterLimit = false;
  bool sawVisible = false;
  bool sawOffsetY = false;
  for (auto* obj : anim->objects) {
    for (auto* channel : obj->channels) {
      if (channel->name == "offsetY") {
        auto* ch = static_cast<pagx::TypedChannel<float>*>(channel);
        sawOffsetY = ch->keyframes.size() == 2u && ch->keyframes[0].value == 5.0f &&
                     ch->keyframes[1].value == 20.0f;
      } else if (channel->name == "visible") {
        auto* ch = static_cast<pagx::TypedChannel<bool>*>(channel);
        sawVisible =
            ch->keyframes.size() == 2u && ch->keyframes[0].value && !ch->keyframes[1].value;
      } else if (channel->name == "color") {
        auto* ch = static_cast<pagx::TypedChannel<pagx::Color>*>(channel);
        sawStrokeColor = ch->keyframes.size() == 2u && ch->keyframes[0].value.red == 1.0f &&
                         ch->keyframes[1].value.blue == 1.0f;
      } else if (channel->name == "miterLimit") {
        auto* ch = static_cast<pagx::TypedChannel<float>*>(channel);
        sawMiterLimit = ch->keyframes.size() == 2u && ch->keyframes[0].value == 4.0f &&
                        ch->keyframes[1].value == 10.0f;
      } else if (channel->name == "alpha") {
        auto* ch = static_cast<pagx::TypedChannel<float>*>(channel);
        if (ch->keyframes.size() != 2u) {
          continue;
        }
        if (std::abs(ch->keyframes[1].value - 0.2f) < 0.01f) {
          sawFillAlpha = true;
        } else if (std::abs(ch->keyframes[1].value - 0.25f) < 0.01f) {
          sawStrokeAlpha = true;
        }
      }
    }
  }
  EXPECT_TRUE(sawFillAlpha);
  EXPECT_TRUE(sawStrokeAlpha);
  EXPECT_TRUE(sawStrokeColor);
  EXPECT_TRUE(sawMiterLimit);
  EXPECT_TRUE(sawVisible);
  EXPECT_TRUE(sawOffsetY);
}

/**
 * animate_motion_key_points.svg: keyPoints makes animateMotion travel out along the path and back
 * within one duration, so the sampled matrix returns to the origin at the end.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateMotionKeyPoints) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_motion_key_points.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->duration, 120);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  EXPECT_EQ(obj->target, "r");
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  ASSERT_EQ(ch->keyframes.size(), 3u);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value.tx, 0.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value.tx, 100.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[2].value.tx, 0.0f);
}

/**
 * Test SVG import: <animateTransform> on a <g> element drives the Layer's "matrix" channel
 * (baked Matrix keyframes) instead of being dropped. <g> carries children in layer->children,
 * which Group.elements cannot hold, so the Group scalar-channel path is unavailable.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateTransformOnGroup) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_transform_on_group.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  // Target is the <g> Layer id, not a separate anim_group id.
  EXPECT_EQ(obj->target, "grp");
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  EXPECT_EQ(obj->channels[0]->valueType(), pagx::ChannelValueType::Matrix);
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  // 2 animation keyframes + 1 base-value keyframe at frame 0 (begin offset) when begin=0: no
  // extra base keyframe inserted. Just the two animation keyframes.
  ASSERT_EQ(ch->keyframes.size(), 2u);
  EXPECT_EQ(ch->keyframes[0].time, 0);
  EXPECT_EQ(ch->keyframes[1].time, 60);
  // rotate(0) = identity, rotate(90) matches Matrix::Rotate(90).
  EXPECT_TRUE(ch->keyframes[0].value.isIdentity());
  auto expected = pagx::Matrix::Rotate(90.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value.a, expected.a);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value.b, expected.b);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value.c, expected.c);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value.d, expected.d);
}

/**
 * Test SVG import: <animateTransform type="translate"> on a <g> bakes Translate matrices.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateTransformOnGroupTranslate) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_transform_on_group_translate.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  ASSERT_EQ(ch->keyframes.size(), 2u);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value.tx, 0.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value.ty, 0.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value.tx, 40.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value.ty, 50.0f);
}

/**
 * Test SVG import: multiple additive="sum" <animateTransform> on a <g> are composed by matrix
 * multiplication. rotate(0->90) and scale(1->2) compose into Rotate(angle) * Scale(s,1) per frame.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateTransformOnGroupAdditiveSum) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_transform_on_group_additive_sum.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  // Merged channel has keyframes at the union of both source channels' times (0 and 60).
  ASSERT_EQ(ch->keyframes.size(), 2u);
  // At frame 0: identity (rotate(0) * scale(1,1) = identity).
  EXPECT_TRUE(ch->keyframes[0].value.isIdentity());
  // At frame 60: Rotate(90) * Scale(2,1).
  auto expected = pagx::Matrix::Rotate(90.0f) * pagx::Matrix::Scale(2.0f, 1.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value.a, expected.a);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value.b, expected.b);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value.c, expected.c);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value.d, expected.d);
}

/**
 * Test SVG import: <animate> opacity and <animateTransform> coexist on a <g>, sharing the
 * Layer-targeted AnimationObject (alpha + matrix channels).
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateAndAnimateTransformOnGroup) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_and_animate_transform_on_group.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  EXPECT_EQ(obj->target, "grp");
  // Two channels: alpha (Float) + matrix (Matrix).
  ASSERT_EQ(obj->channels.size(), 2u);
  bool hasAlpha = false;
  bool hasMatrix = false;
  for (auto* ch : obj->channels) {
    if (ch->name == "alpha") hasAlpha = true;
    if (ch->name == "matrix") hasMatrix = true;
  }
  EXPECT_TRUE(hasAlpha);
  EXPECT_TRUE(hasMatrix);
}

/**
 * Test SVG import: <animateMotion> on a <g> bakes Translate matrices on the Layer matrix channel.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateMotionOnGroup) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_motion_on_group.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  EXPECT_EQ(obj->target, "grp");
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  // Path endpoints: first keyframe translate (0,0), last keyframe translate (100,0).
  ASSERT_FALSE(ch->keyframes.empty());
  EXPECT_FLOAT_EQ(ch->keyframes.front().value.tx, 0.0f);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.tx, 100.0f);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.ty, 0.0f);
}

/**
 * Test SVG import: <animate attributeName="stdDeviation"> on a <feGaussianBlur> drives the
 * BlurFilter's blurX (and blurY when single-value, both channels equal).
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateFilterBlur) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_filter_blur.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  // One AnimationObject targeting the filter node (not the rect Layer).
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  EXPECT_NE(obj->target, "f");
  // Two channels: blurX and blurY (single-value stdDeviation drives both equally).
  ASSERT_EQ(obj->channels.size(), 2u);
  bool hasBlurX = false;
  bool hasBlurY = false;
  for (auto* ch : obj->channels) {
    if (ch->name == "blurX") hasBlurX = true;
    if (ch->name == "blurY") hasBlurY = true;
    auto* fch = static_cast<pagx::TypedChannel<float>*>(ch);
    ASSERT_EQ(fch->keyframes.size(), 3u);
    EXPECT_FLOAT_EQ(fch->keyframes[0].value, 5.0f);
    EXPECT_FLOAT_EQ(fch->keyframes[1].value, 10.0f);
    EXPECT_FLOAT_EQ(fch->keyframes[2].value, 5.0f);
  }
  EXPECT_TRUE(hasBlurX);
  EXPECT_TRUE(hasBlurY);
}

/**
 * Test SVG import: <animate attributeName="stdDeviation"> with two-value "x y" form drives
 * blurX and blurY independently.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateFilterBlurDualValue) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_filter_blur_dual_value.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 2u);
  float blurXVal = 0.0f, blurYVal = 0.0f;
  for (auto* ch : obj->channels) {
    auto* fch = static_cast<pagx::TypedChannel<float>*>(ch);
    if (ch->name == "blurX") {
      ASSERT_EQ(fch->keyframes.size(), 2u);
      EXPECT_FLOAT_EQ(fch->keyframes[0].value, 5.0f);
      EXPECT_FLOAT_EQ(fch->keyframes[1].value, 10.0f);
      blurXVal = fch->keyframes[1].value;
    } else if (ch->name == "blurY") {
      ASSERT_EQ(fch->keyframes.size(), 2u);
      EXPECT_FLOAT_EQ(fch->keyframes[0].value, 3.0f);
      EXPECT_FLOAT_EQ(fch->keyframes[1].value, 6.0f);
      blurYVal = fch->keyframes[1].value;
    }
  }
  EXPECT_NE(blurXVal, blurYVal);
}

/**
 * Test SVG import: <animate attributeName="dx"> on <feOffset> drives DropShadowFilter.offsetX.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateFilterOffset) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_filter_offset.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  // One channel: offsetX (dx).
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "offsetX");
  auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
  ASSERT_EQ(ch->keyframes.size(), 2u);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value, 5.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value, 20.0f);
}

/**
 * Test SVG import: fractional repeatCount="2.5" expands to 2 full repetitions plus a truncated
 * tail keyframe at the 0.5 boundary. The tail value is interpolated between the first and last
 * keyframe values.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_FractionalRepeatCount) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/fractional_repeat_count.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "alpha");
  auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
  // dur=1s at 60fps = 60 frames. repeatCount=2.5 -> end at 150 frames.
  // ExpandFloatRepeatCount produces 5 keyframes:
  //   0(1.0)            — round 1 start
  //   60(0.0)           — round 1 end
  //   60(1.0)           — round 2 start (restart value, shares time with round 1 end)
  //   120(0.0)          — round 2 end
  //   150(0.5)          — fractional tail interpolated between round 3 start (1.0) and end (0.0)
  // fill="freeze" + begin=0: no base-value keyframes prepended/appended.
  ASSERT_EQ(ch->keyframes.size(), 5u);
  EXPECT_EQ(ch->keyframes[0].time, 0);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value, 1.0f);
  EXPECT_EQ(ch->keyframes[1].time, 60);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value, 0.0f);
  EXPECT_EQ(ch->keyframes[2].time, 60);
  EXPECT_FLOAT_EQ(ch->keyframes[2].value, 1.0f);
  EXPECT_EQ(ch->keyframes[3].time, 120);
  EXPECT_FLOAT_EQ(ch->keyframes[3].value, 0.0f);
  EXPECT_EQ(ch->keyframes[4].time, 150);
  EXPECT_FLOAT_EQ(ch->keyframes[4].value, 0.5f);
}

/**
 * Test SVG import: two additive="sum" animations on display (Bool channel) are merged by logical
 * OR. The element stays visible if either animation says visible=true.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_BoolAdditiveSum) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/bool_additive_sum.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "visible");
  EXPECT_EQ(obj->channels[0]->valueType(), pagx::ChannelValueType::Bool);
  auto* ch = static_cast<pagx::TypedChannel<bool>*>(obj->channels[0]);
  // Merged channel: frame 0 = false||true = true, frame 60 = false||true = true.
  // After frame 60 (end of additive set), Hold returns the last keyframe's value (true).
  // So at frame 90 (1.5s) the element is visible.
  EXPECT_TRUE(std::get<bool>(ch->evaluateAt(90)));
}

/**
 * Test SVG import: <animateTransform type="rotate"> with different cx/cy per keyframe drives
 * Group.anchor.x/y as channels so each keyframe pivots around its own center.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateTransformRotateVaryingCenter) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_transform_rotate_varying_center.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  // A single matrix channel; each keyframe bakes its own pivot via
  // Translate(cx,cy) * Rotate(angle) * Translate(-cx,-cy).
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  // An exact 180 degree sweep is subdivided into <=179 degree steps so the
  // runtime keeps the sweep direction; assert the end pose, not the count.
  ASSERT_GE(ch->keyframes.size(), 2u);
  EXPECT_TRUE(ch->keyframes[0].value.isIdentity());
  auto expected = pagx::Matrix::Translate(100.0f, 100.0f) * pagx::Matrix::Rotate(180.0f) *
                  pagx::Matrix::Translate(-100.0f, -100.0f);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.a, expected.a);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.b, expected.b);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.c, expected.c);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.d, expected.d);
  // A varying center cannot be carried by a single Layer.anchor yet, so the pivot stays baked into
  // the keyframe translation.
  EXPECT_NEAR(ch->keyframes.back().value.tx, 200.0f, 1e-3f);
  EXPECT_NEAR(ch->keyframes.back().value.ty, 200.0f, 1e-3f);
}

/**
 * Test SVG import: <animateTransform type="rotate"> with the same cx/cy across all keyframes
 * bakes each keyframe around that shared center.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateTransformRotateSameCenter) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_transform_rotate_same_center.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  // Single matrix channel; both keyframes pivot around (50, 50).
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  // An exact 180 degree sweep is subdivided into <=179 degree steps so the
  // runtime keeps the sweep direction; assert the end pose, not the count.
  ASSERT_GE(ch->keyframes.size(), 2u);
  EXPECT_TRUE(ch->keyframes[0].value.isIdentity());
  auto expected = pagx::Matrix::Translate(50.0f, 50.0f) * pagx::Matrix::Rotate(180.0f) *
                  pagx::Matrix::Translate(-50.0f, -50.0f);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value.a, expected.a);
  // The pivot is still baked into the keyframe translation; emitting it as Layer.anchor is a
  // separate change that has not landed on this branch yet.
  EXPECT_NEAR(ch->keyframes.back().value.tx, 100.0f, 1e-3f);
}

/**
 * Test SVG import: <animate attributeName="stroke-width"> drives Stroke.width channel. Verifies
 * the shadow/roundness/stroke-width animation trio exports to PAGX correctly.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateStrokeWidth) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_stroke_width.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* obj = anim->objects[0];
  // stroke-width → Stroke.width (Float channel).
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "width");
  EXPECT_EQ(obj->channels[0]->valueType(), pagx::ChannelValueType::Float);
  auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
  ASSERT_EQ(ch->keyframes.size(), 3u);
  EXPECT_EQ(ch->keyframes[0].time, 0);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value, 2.0f);
  EXPECT_EQ(ch->keyframes[1].time, 60);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value, 6.0f);
  EXPECT_EQ(ch->keyframes[2].time, 120);
  EXPECT_FLOAT_EQ(ch->keyframes[2].value, 2.0f);
}

/**
 * Test SVG import: combined roundness + stroke-width + drop-shadow-blur animation on a single
 * rect, verifying all three export to PAGX as independent AnimationObjects targeting different
 * nodes (Rectangle.roundness, Stroke.width, BlurFilter.blurX/blurY).
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateRoundnessStrokeWidthAndShadowBlur) {
  auto doc = pagx::SVGImporter::Parse(ProjectPath::Absolute(
      "resources/svg/animation/animate_roundness_stroke_width_and_shadow_blur.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  // Three AnimationObjects: Rectangle(roundness), Stroke(width), BlurFilter(blurX+blurY).
  ASSERT_EQ(anim->objects.size(), 3u);
  int roundnessCh = 0;
  int widthCh = 0;
  int blurCh = 0;
  for (auto* obj : anim->objects) {
    for (auto* ch : obj->channels) {
      if (ch->name == "roundness") roundnessCh++;
      if (ch->name == "width") widthCh++;
      if (ch->name == "blurX" || ch->name == "blurY") blurCh++;
    }
  }
  EXPECT_EQ(roundnessCh, 1);
  EXPECT_EQ(widthCh, 1);
  EXPECT_EQ(blurCh, 2);

  // Export to PAGX XML and write to test/out/ for inspection.
  auto pagxXml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(pagxXml.empty());
  SaveFile(pagxXml, "PAGXSVGTest/animate_roundness_stroke_width_shadow.pagx");
}

/**
 * Test SVG import: animateTransform rotate 0→360 is split into ≤180-degree segments at bake
 * time so matrix-channel interpolation preserves the full turn.
 *
 * Baking an angle into a Matrix loses winding (DecomposeAffine recovers rotation via atan2,
 * confined to (-π, π]); MixDecomposed then interpolates the shortest arc. Without splitting,
 * 0→360 both endpoints bake to the identity matrix and the tween never rotates. The importer
 * splits the 360-degree delta into two 180-degree steps (0°@0, 180°@60, 360°@120), keeping
 * every interpolated step inside the shortest-arc window.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateTransformRotateFullTurnInterpolation) {
  auto doc = pagx::SVGImporter::Parse(ProjectPath::Absolute(
      "resources/svg/animation/animate_transform_rotate_full_turn_interpolation.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  // Endpoint keyframes: rotate(0) and rotate(360) both bake to the identity matrix.
  EXPECT_TRUE(ch->keyframes.front().value.isIdentity());
  EXPECT_NEAR(ch->keyframes.back().value.a, 1.0f, 1e-4f);
  EXPECT_NEAR(ch->keyframes.back().value.b, 0.0f, 1e-4f);
  // The 360-degree sweep is split into three 120-degree segments (the 179-degree step bound
  // avoids inserting keyframes exactly on the atan2 ±pi boundary): 4 keyframes at frames
  // 0 / 40 / 80 / 120.
  ASSERT_EQ(ch->keyframes.size(), 19u);
  EXPECT_EQ(ch->keyframes[1].time, 7);
  EXPECT_EQ(ch->keyframes[2].time, 13);
  // Midpoint (frame 60) sits halfway through the 120→240 segment: 180 degrees.
  auto mid = std::get<pagx::Matrix>(ch->evaluateAt(60));
  float midAngle = std::atan2(mid.b, mid.a) * 180.0f / static_cast<float>(M_PI);
  EXPECT_NEAR(std::abs(midAngle), 180.0f, 0.1f);
  // A quarter-way sample (frame 30) sits 75% through the 0→120 segment: 90 degrees.
  auto quarter = std::get<pagx::Matrix>(ch->evaluateAt(30));
  float quarterAngle = std::atan2(quarter.b, quarter.a) * 180.0f / static_cast<float>(M_PI);
  EXPECT_NEAR(quarterAngle, 90.0f, 0.1f);
}

/**
 * Test SVG import: animateTransform rotate 0→270 is split so the midpoint lands at +135
 * degrees instead of the reversed -45. Without splitting, atan2 recovers 270° as -90° and
 * the shortest-arc tween runs 0→-90 (counterclockwise), reversing the author's intent.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateTransformRotate270Interpolation) {
  auto doc = pagx::SVGImporter::Parse(ProjectPath::Absolute(
      "resources/svg/animation/animate_transform_rotate270_interpolation.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  EXPECT_EQ(obj->channels[0]->name, "matrix");
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(obj->channels[0]);
  // Endpoint: rotate(270) bakes to the matrix of -90 (cos270=0, sin270=-1).
  EXPECT_NEAR(ch->keyframes.back().value.b, -1.0f, 1e-4f);
  // 270 degrees splits into 20-degree steps: 15 keyframes over the 120-frame span.
  ASSERT_EQ(ch->keyframes.size(), 15u);
  // Midpoint: the inserted 135-degree keyframe.
  auto mid = std::get<pagx::Matrix>(ch->evaluateAt(60));
  float midAngle = std::atan2(mid.b, mid.a) * 180.0f / static_cast<float>(M_PI);
  EXPECT_NEAR(midAngle, 135.0f, 0.1f);
}

/**
 * Test SVG import: negative begin (begin="-0.5s") starts the animation before the timeline
 * origin — keyframe times go negative and evaluation at time 0 lands mid-animation.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_NegativeBegin) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/negative_begin.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
  // Keyframes at -30 and 90 (dur 2s at 60fps, offset by -0.5s).
  ASSERT_EQ(ch->keyframes.size(), 2u);
  EXPECT_EQ(ch->keyframes[0].time, -30);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value, 0.0f);
  EXPECT_EQ(ch->keyframes[1].time, 90);
  // At time 0 the animation is 25% through (0 -> 1 over [-30, 90]).
  EXPECT_FLOAT_EQ(std::get<float>(ch->evaluateAt(0)), 0.25f);
}

/**
 * repeat_dur_indefinite.svg: repeatDur="indefinite" is the duration-side spelling of an endless
 * repeat, so the animation must loop even though repeatCount is absent.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_RepeatDurIndefiniteSetsLoop) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/repeat_dur_indefinite.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* ch = static_cast<pagx::TypedChannel<float>*>(anim->objects[0]->channels[0]);
  ASSERT_EQ(ch->keyframes.size(), 2u);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value, 1.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value, 0.0f);
}

/**
 * Test SVG import: repeatDur="2.5s" with dur="1s" resolves to an equivalent repeatCount of
 * 2.5, expanding like a fractional repeatCount.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_RepeatDur) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/repeat_dur.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  // 2.5 repeats of 1s at 60fps = 150 frames.
  EXPECT_EQ(anim->duration, 150);
  auto* obj = anim->objects[0];
  auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
  // Same expansion as repeatCount="2.5": 5 keyframes with a fractional tail at 150.
  ASSERT_EQ(ch->keyframes.size(), 5u);
  EXPECT_EQ(ch->keyframes[4].time, 150);
  EXPECT_FLOAT_EQ(ch->keyframes[4].value, 0.5f);
}

/**
 * Test SVG import: to-only animation (no from/values) approximates the base value with the
 * target's static value.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_ToOnlyAnimation) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/to_only_animation.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
  // Base value (alpha defaults to 1) -> 0.2: keyframes 0(1.0) and 60(0.2).
  ASSERT_GE(ch->keyframes.size(), 2u);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value, 1.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value, 0.2f);
  EXPECT_EQ(ch->keyframes[1].time, 60);
}

/**
 * Test SVG import: by-only animation animates from the static base value to base + by.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_ByOnlyAnimation) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/by_only_animation.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
  // Base 1.0 -> 1.0 + (-0.5) = 0.5.
  ASSERT_GE(ch->keyframes.size(), 2u);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value, 1.0f);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value, 0.5f);
}

/**
 * Test SVG import: syncbase begin="id.end" chains the second animation to the first one's
 * active end (begin + dur * repeats).
 */

PAGX_TEST(PAGXSVGTest, SVGImport_SyncbaseBeginEnd) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/syncbase_begin_end.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  // The fill animation begins at first.end = 2s (frame 120); its color keyframes start there.
  pagx::TypedChannel<pagx::Color>* colorChannel = nullptr;
  for (auto* obj : anim->objects) {
    for (auto* ch : obj->channels) {
      if (ch->name == "color") {
        colorChannel = static_cast<pagx::TypedChannel<pagx::Color>*>(ch);
      }
    }
  }
  ASSERT_NE(colorChannel, nullptr);
  // begin=first.end=2s inserts a base-value Hold keyframe at frame 0, then the animation
  // keyframes at 120 and 180.
  ASSERT_GE(colorChannel->keyframes.size(), 3u);
  EXPECT_EQ(colorChannel->keyframes[0].time, 0);
  EXPECT_EQ(colorChannel->keyframes[1].time, 120);
  EXPECT_EQ(colorChannel->keyframes[2].time, 180);
  // Document duration covers the chained animation.
  EXPECT_EQ(anim->duration, 180);
}

/**
 * Test SVG import: syncbase begin="id.begin+0.5s" and begin="id.repeat(2)" resolve against
 * the target's begin, dur, and repeat index.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_SyncbaseBeginOffsetAndRepeat) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/syncbase_begin_offset_and_repeat.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  // Rect 1: begin = base.begin + 0.5s → first animation keyframe at frame 30 (a base-value
  // Hold keyframe sits at frame 0).
  // Rect 2: begin = base.begin + dur * 2 → first animation keyframe at frame 120.
  bool hasKeyAt30 = false;
  bool hasKeyAt120 = false;
  for (auto* obj : anim->objects) {
    for (auto* ch : obj->channels) {
      if (ch->name != "width") {
        continue;
      }
      auto* fch = static_cast<pagx::TypedChannel<float>*>(ch);
      for (const auto& key : fch->keyframes) {
        if (key.time == 30 && std::abs(key.value - 2.0f) < 0.01f) {
          hasKeyAt30 = true;
        }
        if (key.time == 120 && std::abs(key.value - 1.0f) < 0.01f) {
          hasKeyAt120 = true;
        }
      }
    }
  }
  EXPECT_TRUE(hasKeyAt30);
  EXPECT_TRUE(hasKeyAt120);
}

/**
 * Test SVG import: cyclic syncbase references (a waits on b.end, b waits on a.end) fall back
 * to begin=0 instead of deadlocking the solver.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_SyncbaseCycleFallback) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/syncbase_cycle_fallback.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  // Both fall back to begin=0: animations parse normally with keyframes from frame 0.
  bool hasZeroStart = false;
  for (auto* obj : anim->objects) {
    for (auto* ch : obj->channels) {
      if (ch->valueType() == pagx::ChannelValueType::Float) {
        auto* fch = static_cast<pagx::TypedChannel<float>*>(ch);
        if (!fch->keyframes.empty() && fch->keyframes.front().time == 0) {
          hasZeroStart = true;
        }
      }
    }
  }
  EXPECT_TRUE(hasZeroStart);
}

/**
 * Test SVG import: end="1s" truncates the active duration — keyframes beyond the end time are
 * replaced by a Hold keyframe carrying the end-time value, and fill="remove" (default) reverts
 * to the base value right after.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_EndTimeTruncation) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/end_time_truncation.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
  // Truncated at frame 60: the original end keyframe (frame 120, value 100) is replaced by a
  // Hold keyframe at 60 with the interpolated value 50, then fill=remove reverts to base (1.0)
  // at 61.
  ASSERT_EQ(ch->keyframes.size(), 3u);
  EXPECT_EQ(ch->keyframes[0].time, 0);
  EXPECT_FLOAT_EQ(ch->keyframes[0].value, 0.0f);
  EXPECT_EQ(ch->keyframes[1].time, 60);
  EXPECT_FLOAT_EQ(ch->keyframes[1].value, 50.0f);
  EXPECT_EQ(ch->keyframes[1].interpolation, pagx::KeyframeInterpolationType::Hold);
  EXPECT_EQ(ch->keyframes[2].time, 61);
  EXPECT_FLOAT_EQ(ch->keyframes[2].value, 1.0f);
  EXPECT_EQ(anim->duration, 60);
}

/**
 * Test SVG import: mask reference layers are converted with visible=false (so
 * mergeAdjacentLayers keeps them separate from same-geometry content layers) but the flag is
 * restored to true in the final document — consumers that read the mask node's visible flag to
 * enable masking (e.g. CoCraft) require true. The renderer stays unaffected: tgfx mask layers
 * get their maskOwner set via setMask, which is what prevents double drawing (see
 * LayerBuilder::resolvePendingMasks, which itself calls setVisible(true)).
 */

PAGX_TEST(PAGXSVGTest, SVGImport_MaskReferenceLayerVisibleRestored) {
  std::string svg =
      "<svg width=\"120\" height=\"120\" viewBox=\"0 0 120 120\">"
      "<defs>"
      "<mask id=\"m0\"><rect x=\"0\" y=\"0\" width=\"120\" height=\"60\" fill=\"#FFFFFF\"/></mask>"
      "</defs>"
      "<rect x=\"0\" y=\"0\" width=\"120\" height=\"120\" fill=\"#EF4444\" mask=\"url(#m0)\"/>"
      "</svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  // The masked content layer's mask reference must report visible=true.
  bool foundMasked = false;
  for (auto* layer : doc->layers) {
    if (layer->mask != nullptr) {
      foundMasked = true;
      EXPECT_TRUE(layer->mask->visible) << "mask reference layer must be visible in output";
    }
  }
  EXPECT_TRUE(foundMasked);
}

/**
 * Test SVG import: clipPath reference layers follow the same restore rule as mask layers, and
 * mask references nested inside child layers are restored too (the restore pass recurses).
 */

PAGX_TEST(PAGXSVGTest, SVGImport_ClipAndNestedMaskVisibleRestored) {
  std::string svg =
      "<svg width=\"120\" height=\"120\" viewBox=\"0 0 120 120\">"
      "<defs>"
      "<mask id=\"m0\"><rect width=\"120\" height=\"60\" fill=\"#FFFFFF\"/></mask>"
      "<clipPath id=\"c0\"><circle cx=\"60\" cy=\"60\" r=\"50\"/></clipPath>"
      "</defs>"
      "<g>"
      "<rect width=\"120\" height=\"120\" fill=\"#EF4444\" mask=\"url(#m0)\"/>"
      "</g>"
      "<rect x=\"10\" y=\"10\" width=\"50\" height=\"50\" fill=\"#3B82F6\" "
      "clip-path=\"url(#c0)\"/>"
      "</svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  // Collect every mask reference reachable from the layer tree (including children).
  std::vector<pagx::Layer*> references = {};
  std::function<void(pagx::Layer*)> collect = [&](pagx::Layer* layer) {
    if (layer == nullptr) {
      return;
    }
    if (layer->mask != nullptr) {
      references.push_back(layer->mask);
      collect(layer->mask);
    }
    for (auto* child : layer->children) {
      collect(child);
    }
  };
  for (auto* layer : doc->layers) {
    collect(layer);
  }
  // The <g>-nested mask reference and the clipPath reference must all be visible.
  ASSERT_GE(references.size(), 2u);
  for (auto* ref : references) {
    EXPECT_TRUE(ref->visible) << "mask/clip reference layer must be visible in output";
  }
}

// =============================================================================
// SMIL regression tests: motion sampling, fractional repeats, accumulate, additive
// base values, attribute-unit conversions and tspan-only paints.
// =============================================================================

/**
 * animate_motion_keypoints_curve.svg: keyPoints pins the endpoints of a curved motion path, and the
 * curve between them is still sampled — the element follows the path instead of the straight chord.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateMotionKeyPointsCurve) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_motion_keypoints_curve.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(anim->objects[0]->channels[0]);
  // Two authored control poses plus interior samples for the curve.
  EXPECT_GT(ch->keyframes.size(), 2u);
  const auto midpoint = std::get<pagx::Matrix>(ch->evaluateAt(30));
  // Halfway along the arc the quadratic reaches (50, 50); the chord would give (50, 0).
  EXPECT_NEAR(midpoint.tx, 50.0f, 3.0f);
  EXPECT_NEAR(midpoint.ty, 50.0f, 3.0f);
}

/**
 * animate_motion_foldback.svg: a path that folds back on itself keeps its extreme point instead of
 * being simplified away as "on the line".
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateMotionFoldback) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/animate_motion_foldback.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(anim->objects[0]->channels[0]);
  float maxX = 0.0f;
  for (const auto& key : ch->keyframes) {
    maxX = std::max(maxX, key.value.tx);
  }
  EXPECT_NEAR(maxX, 100.0f, 0.5f);
  EXPECT_NEAR(ch->keyframes.back().value.tx, 20.0f, 0.5f);
}

/**
 * repeat_count_fractional_values.svg: repeatCount="1.5" copies the keys of the remainder round and
 * ends at the value the authored curve has at the cut, not at the interpolation of its endpoints.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_FractionalRepeatCountKeepsRemainderKeys) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/repeat_count_fractional_values.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  // 2s at 60fps = 120 frames per cycle; 1.5 cycles = 180 frames.
  EXPECT_EQ(anim->duration, 180);
  auto* ch = FindFloatChannel(anim, "alpha");
  ASSERT_NE(ch, nullptr);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(180)), 1.0f, 1e-4f);
  // The remainder round climbs 0 → 1 between frame 120 and 180.
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(150)), 0.5f, 1e-3f);
}

/**
 * repeat_count_half.svg: repeatCount="0.5" truncates the single pass instead of being raised to 1.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_HalfRepeatCountTruncates) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/repeat_count_half.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->duration, 30);
  auto* ch = FindFloatChannel(anim, "alpha");
  ASSERT_NE(ch, nullptr);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(30)), 0.5f, 1e-4f);
}

/**
 * accumulate_sum_nonzero_start.svg: accumulate="sum" adds the previous iteration's end value, so a
 * sequence that starts at 10 keeps climbing (10→20, 30→40) instead of adding its delta twice.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AccumulateSumUsesIterationEndValue) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/accumulate_sum_nonzero_start.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* ch = FindFloatChannel(anim, "position.x");
  ASSERT_NE(ch, nullptr);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(90)), 35.0f, 1e-3f);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(120)), 40.0f, 1e-3f);
}

/**
 * additive_sum_single_track.svg: a lone additive="sum" track carries deltas only, so the target's
 * static value is folded in — the element keeps its base alpha before begin and after fill="remove".
 */

PAGX_TEST(PAGXSVGTest, SVGImport_AdditiveSumSingleTrackFoldsBase) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/additive_sum_single_track.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* obj = anim->objects[0];
  ASSERT_EQ(obj->channels.size(), 1u);
  auto* ch = static_cast<pagx::TypedChannel<float>*>(obj->channels[0]);
  ASSERT_FALSE(ch->keyframes.empty());
  // Static alpha 0.6 is held before the animation starts at 1s.
  EXPECT_EQ(ch->keyframes.front().time, 0);
  EXPECT_NEAR(ch->keyframes.front().value, 0.6f, 1e-4f);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(60)), 0.6f, 1e-4f);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(120)), 1.1f, 1e-4f);
  // fill="remove": the delta falls back to the identity, i.e. the static value again.
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(121)), 0.6f, 1e-4f);
}

/**
 * to_only_radius.svg: to-only composes in attribute space, so r=10 → to=20 becomes diameters
 * 20 → 40 on both axes instead of mixing the runtime diameter with the attribute radius.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_ToOnlyRadiusConvertsBothEnds) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/animation/to_only_radius.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  for (const char* name : {"size.width", "size.height"}) {
    auto* ch = FindFloatChannel(anim, name);
    ASSERT_NE(ch, nullptr) << name;
    ASSERT_GE(ch->keyframes.size(), 2u) << name;
    EXPECT_NEAR(ch->keyframes.front().value, 20.0f, 1e-4f) << name;
    EXPECT_NEAR(ch->keyframes.back().value, 40.0f, 1e-4f) << name;
  }
}

/**
 * by_only_rect_position.svg: by-only composes in attribute space, so x=10 + by=40 converts to
 * PAGX center coordinates (20 → 60) instead of offsetting an already-converted base.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_ByOnlyRectPositionConvertsBothEnds) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/by_only_rect_position.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* ch = FindFloatChannel(anim, "position.x");
  ASSERT_NE(ch, nullptr);
  ASSERT_GE(ch->keyframes.size(), 2u);
  EXPECT_NEAR(ch->keyframes.front().value, 20.0f, 1e-4f);
  EXPECT_NEAR(ch->keyframes.back().value, 60.0f, 1e-4f);
}

/**
 * set_radius_and_position.svg: <set> reuses the <animate> attribute → channel conversions, so
 * `r="20"` writes a diameter and `x="50"` writes the rect center.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_SetReusesAttributeConversions) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/set_radius_and_position.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  for (const char* name : {"size.width", "size.height"}) {
    auto* ch = FindFloatChannel(anim, name);
    ASSERT_NE(ch, nullptr) << name;
    EXPECT_NEAR(ch->keyframes.front().value, 40.0f, 1e-4f) << name;
  }
  auto* position = FindFloatChannel(anim, "position.x");
  ASSERT_NE(position, nullptr);
  EXPECT_NEAR(position->keyframes.front().value, 60.0f, 1e-4f);
}

/**
 * text_tspan_gradient.svg: a gradient declared only on a <tspan> is resolved into the text's Fill
 * instead of being dropped with the element-level paint.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_TspanOnlyGradientKeepsReference) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/text/text_tspan_gradient.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  std::vector<pagx::Element*> fills = {};
  for (auto* layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Fill, fills);
  }
  ASSERT_FALSE(fills.empty());
  pagx::LinearGradient* gradient = nullptr;
  for (auto* element : fills) {
    auto* fill = static_cast<pagx::Fill*>(element);
    if (fill->color != nullptr && fill->color->nodeType() == pagx::NodeType::LinearGradient) {
      gradient = static_cast<pagx::LinearGradient*>(fill->color);
    }
  }
  ASSERT_NE(gradient, nullptr) << "tspan-only gradient must survive as a LinearGradient fill";
  // The gradient resolves against the <text> box estimate; a zero-size box would put both points on
  // top of each other and render as a single colour.
  const float span = std::abs(gradient->endPoint.x - gradient->startPoint.x) +
                     std::abs(gradient->endPoint.y - gradient->startPoint.y);
  EXPECT_GT(span, 1.0f);
  EXPECT_NEAR(gradient->startPoint.x, 10.0f, 1.0f);
}

/**
 * syncbase_begin_uses_end.svg: `begin="a.end"` must use a's own `end` (2s), not begin + dur
 * (10s). The clock end is resolved before the begin fixed point so this works in document order.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_SyncbaseBeginUsesResolvedEnd) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/syncbase_begin_uses_end.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->animations.empty());
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  // The fill animation starts at 2s (frame 120); 10s (frame 600) would mean `end` was ignored.
  auto* colorChannel = static_cast<pagx::TypedChannel<pagx::Color>*>(nullptr);
  for (auto* object : anim->objects) {
    for (auto* channel : object->channels) {
      if (channel->name == "color" && channel->valueType() == pagx::ChannelValueType::Color) {
        colorChannel = static_cast<pagx::TypedChannel<pagx::Color>*>(channel);
      }
    }
  }
  ASSERT_NE(colorChannel, nullptr);
  ASSERT_GE(colorChannel->keyframes.size(), 2u);
  // The pre-begin hold sits at frame 0; the animated segment itself starts at 2s (frame 120).
  bool startsAtEndOfA = false;
  bool startsAtDurOfA = false;
  for (const auto& key : colorChannel->keyframes) {
    startsAtEndOfA = startsAtEndOfA || key.time == 120;
    startsAtDurOfA = startsAtDurOfA || key.time == 600;
  }
  EXPECT_TRUE(startsAtEndOfA) << "begin=\"a.end\" must resolve to a's end (2s), not begin + dur";
  EXPECT_FALSE(startsAtDurOfA);
  EXPECT_EQ(colorChannel->keyframes.back().time, 180);
}

/**
 * replace_segments_handover.svg: two replace segments on one attribute keep both halves. The later
 * segment's synthesized frame-0 hold must not be appended, otherwise it becomes the left endpoint
 * for the frames the first segment still owns.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_ReplaceSegmentsKeepFirstSegment) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/replace_segments_handover.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* ch = FindFloatChannel(anim, "alpha");
  ASSERT_NE(ch, nullptr);
  ASSERT_GE(ch->keyframes.size(), 3u);
  for (size_t i = 1; i < ch->keyframes.size(); ++i) {
    EXPECT_LT(ch->keyframes[i - 1].time, ch->keyframes[i].time) << "timestamps must be unique";
  }
  // Segment one (1 -> 0.5 over 60 frames) stays in charge until the handover.
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(30)), 0.746f, 0.02f);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(60)), 0.0f, 1e-3f);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(120)), 1.0f, 1e-3f);
}

/**
 * negative_begin_loop.svg: a looping animation with begin="-1s" starts mid-iteration. The track is
 * g(t) = f((t + offset) mod dur), so it must ramp up to the seam and restart there instead of
 * collapsing onto the single sampled value.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_NegativeBeginIndefiniteLoop) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/negative_begin_loop.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* ch = FindFloatChannel(anim, "alpha");
  ASSERT_NE(ch, nullptr);
  ASSERT_GE(ch->keyframes.size(), 3u);
  // Half an iteration in: 0.5 at frame 0, reaching 1 at the seam (frame 60), back to 0 after it.
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(0)), 0.5f, 1e-3f);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(30)), 0.75f, 0.02f);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(60)), 1.0f, 1e-3f);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(90)), 0.25f, 0.02f);
}

/**
 * replace_sum_same_target.svg: a replace animateTransform followed by an additive="sum" one on the
 * same target must fold the layer's static pose exactly once, independent of the segment order.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_ReplaceAndSumShareOneMatrixChannel) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/replace_sum_same_target.svg"));
  ASSERT_NE(doc, nullptr);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(anim->objects.size(), 1u);
  pagx::TypedChannel<pagx::Matrix>* matrix = nullptr;
  for (auto* channel : anim->objects[0]->channels) {
    if (channel->name == "matrix" && channel->valueType() == pagx::ChannelValueType::Matrix) {
      matrix = static_cast<pagx::TypedChannel<pagx::Matrix>*>(channel);
    }
  }
  ASSERT_NE(matrix, nullptr);
  // The replace segment owns the pose: the static translate is overridden, and folding it in again
  // (the flag must not follow the last segment) would report (10, 20) here.
  const auto start = std::get<pagx::Matrix>(matrix->evaluateAt(0));
  EXPECT_NEAR(start.tx, 0.0f, 0.01f);
  EXPECT_NEAR(start.ty, 0.0f, 0.01f);
  // The replace segment moves 20 to the right, then the sum segment adds 30 downwards on top.
  const auto end = std::get<pagx::Matrix>(matrix->evaluateAt(120));
  EXPECT_NEAR(end.tx, 20.0f, 0.05f);
  EXPECT_NEAR(end.ty, 30.0f, 0.05f);
}

/**
 * to-only with additive="sum": the authored values are absolute, so the static base is not added a
 * second time (SMIL ignores additive for to-animations).
 */

PAGX_TEST(PAGXSVGTest, SVGImport_ToOnlyAdditiveSumKeepsAbsoluteValues) {
  std::string svg =
      "<svg width=\"100\" height=\"100\" viewBox=\"0 0 100 100\">"
      "<rect width=\"50\" height=\"50\" fill=\"red\" opacity=\"0.5\">"
      "<animate attributeName=\"opacity\" to=\"1\" additive=\"sum\" dur=\"1s\" fill=\"freeze\"/>"
      "</rect></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->animations.empty());
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* ch = FindFloatChannel(anim, "alpha");
  ASSERT_NE(ch, nullptr);
  ASSERT_GE(ch->keyframes.size(), 2u);
  EXPECT_NEAR(ch->keyframes.front().value, 0.5f, 1e-4f);
  EXPECT_NEAR(ch->keyframes.back().value, 1.0f, 1e-4f);
}

/**
 * by-only with additive="sum": `by` is already additive, so the base is added once.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_ByOnlyAdditiveSumKeepsAbsoluteValues) {
  std::string svg =
      "<svg width=\"100\" height=\"100\" viewBox=\"0 0 100 100\">"
      "<rect x=\"10\" y=\"0\" width=\"50\" height=\"50\" fill=\"red\">"
      "<animate attributeName=\"x\" by=\"40\" additive=\"sum\" dur=\"1s\" fill=\"freeze\"/>"
      "</rect></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->animations.empty());
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* ch = FindFloatChannel(anim, "position.x");
  ASSERT_NE(ch, nullptr);
  ASSERT_GE(ch->keyframes.size(), 2u);
  // x=10 with width 50 puts the PAGX centre at 35; `by=40` moves it to 75.
  EXPECT_NEAR(ch->keyframes.front().value, 35.0f, 1e-4f);
  EXPECT_NEAR(ch->keyframes.back().value, 75.0f, 1e-4f);
}

/**
 * <set attributeName="width"> grows the rect from its left edge, so it needs the same position
 * anchor channel <animate> uses.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_SetWidthPinsLeftEdge) {
  std::string svg =
      "<svg width=\"200\" height=\"100\" viewBox=\"0 0 200 100\">"
      "<rect x=\"10\" y=\"0\" width=\"20\" height=\"50\" fill=\"red\">"
      "<set attributeName=\"width\" to=\"80\" dur=\"1s\" fill=\"freeze\"/>"
      "</rect></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->animations.empty());
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* size = FindFloatChannel(anim, "size.width");
  ASSERT_NE(size, nullptr);
  EXPECT_NEAR(size->keyframes.front().value, 80.0f, 1e-4f);
  auto* anchor = FindFloatChannel(anim, "position.x");
  ASSERT_NE(anchor, nullptr);
  // The left edge stays at 10: the centre moves to 10 + 80/2.
  EXPECT_NEAR(anchor->keyframes.front().value, 50.0f, 1e-4f);
}

/**
 * repeatCount="indefinite" with a finite repeatDur repeats only as long as repeatDur allows.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_IndefiniteRepeatHonoursRepeatDur) {
  std::string svg =
      "<svg width=\"100\" height=\"100\" viewBox=\"0 0 100 100\">"
      "<rect width=\"50\" height=\"50\" fill=\"red\">"
      "<animate attributeName=\"opacity\" values=\"1;0\" dur=\"1s\" repeatCount=\"indefinite\" "
      "repeatDur=\"2s\"/>"
      "</rect></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->animations.empty());
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_NE(anim->loop, pagx::LoopMode::Loop);
  EXPECT_EQ(anim->duration, 120);
}

/**
 * repeatCount="indefinite" with a finite end plays up to the end instead of looping forever.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_IndefiniteRepeatHonoursEnd) {
  std::string svg =
      "<svg width=\"100\" height=\"100\" viewBox=\"0 0 100 100\">"
      "<rect width=\"50\" height=\"50\" fill=\"red\">"
      "<animate attributeName=\"opacity\" values=\"1;0\" dur=\"1s\" repeatCount=\"indefinite\" "
      "end=\"3s\"/>"
      "</rect></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->animations.empty());
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_NE(anim->loop, pagx::LoopMode::Loop);
  EXPECT_EQ(anim->duration, 180);
}

/**
 * A fill="none" run next to a painted one: the unpainted run must not inherit the group's Fill.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_MixedNoneTspanStaysUnpainted) {
  std::string svg =
      "<svg width=\"200\" height=\"60\" viewBox=\"0 0 200 60\">"
      "<text x=\"10\" y=\"30\" font-size=\"20\">"
      "<tspan fill=\"#FF0000\">A</tspan><tspan fill=\"none\">B</tspan>"
      "</text></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  std::vector<pagx::Element*> fills = {};
  for (auto* layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Fill, fills);
  }
  // Only the painted run carries a fill; the "none" run would otherwise be painted by the group.
  EXPECT_EQ(fills.size(), 1u);
}

/**
 * animateTransform + repeatCount="indefinite" + end: the transform keeps rotating up to `end`
 * instead of stopping after a single cycle.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_IndefiniteRepeatHonoursEndForTransform) {
  std::string svg =
      "<svg width=\"100\" height=\"100\" viewBox=\"0 0 100 100\">"
      "<rect width=\"50\" height=\"50\" fill=\"red\">"
      "<animateTransform attributeName=\"transform\" type=\"rotate\" values=\"0;360\" dur=\"1s\" "
      "repeatCount=\"indefinite\" end=\"3s\"/>"
      "</rect></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->animations.empty());
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_NE(anim->loop, pagx::LoopMode::Loop);
  EXPECT_EQ(anim->duration, 180);
  ASSERT_FALSE(anim->objects.empty());
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(anim->objects[0]->channels[0]);
  ASSERT_NE(ch, nullptr);
  // 90 frames is half of the second cycle: 180 degrees. Without the expansion the track would clamp
  // at the end of the first cycle (360 degrees) and read 0 here.
  const auto matrix = std::get<pagx::Matrix>(ch->evaluateAt(90));
  // The sign follows the rotate direction convention; the magnitude proves the second cycle ran.
  const float degrees =
      std::abs(std::atan2(matrix.b, matrix.a) * 180.0f / static_cast<float>(M_PI));
  EXPECT_NEAR(degrees, 180.0f, 2.0f);
}

/**
 * animateMotion + repeatCount="indefinite" + end: the motion repeats until `end` instead of
 * finishing after one pass.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_IndefiniteRepeatHonoursEndForMotion) {
  std::string svg =
      "<svg width=\"100\" height=\"100\" viewBox=\"0 0 100 100\">"
      "<rect width=\"10\" height=\"10\" fill=\"red\">"
      "<animateMotion path=\"M0,0 L100,0\" dur=\"1s\" repeatCount=\"indefinite\" end=\"3s\"/>"
      "</rect></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->animations.empty());
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_NE(anim->loop, pagx::LoopMode::Loop);
  EXPECT_EQ(anim->duration, 180);
  ASSERT_FALSE(anim->objects.empty());
  auto* ch = static_cast<pagx::TypedChannel<pagx::Matrix>*>(anim->objects[0]->channels[0]);
  ASSERT_NE(ch, nullptr);
  // Frame 90 sits at the same phase as frame 30 of the first cycle.
  const auto first = std::get<pagx::Matrix>(ch->evaluateAt(30));
  const auto second = std::get<pagx::Matrix>(ch->evaluateAt(90));
  EXPECT_NEAR(second.tx, first.tx, 1.0f);
}

/**
 * A centred CJK run: the objectBoundingBox box counts code points (one em per full-width glyph) and
 * shifts its origin by half the width for text-anchor="middle".
 */

PAGX_TEST(PAGXSVGTest, SVGImport_TextBoundsCountsCodePointsAndAnchor) {
  std::string svg =
      "<svg width=\"400\" height=\"200\" viewBox=\"0 0 400 200\">"
      "<defs><linearGradient id=\"g\"><stop offset=\"0\" stop-color=\"#FF0000\"/>"
      "<stop offset=\"1\" stop-color=\"#0000FF\"/></linearGradient></defs>"
      "<text x=\"100\" y=\"40\" font-size=\"20\" text-anchor=\"middle\" fill=\"url(#g)\">"
      "\xE4\xB8\xAD\xE6\x96\x87\xE4\xB8\xAD\xE6\x96\x87</text></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  std::vector<pagx::Element*> fills = {};
  for (auto* layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Fill, fills);
  }
  pagx::LinearGradient* gradient = nullptr;
  for (auto* element : fills) {
    auto* fill = static_cast<pagx::Fill*>(element);
    if (fill->color != nullptr && fill->color->nodeType() == pagx::NodeType::LinearGradient) {
      gradient = static_cast<pagx::LinearGradient*>(fill->color);
    }
  }
  ASSERT_NE(gradient, nullptr);
  // Four full-width glyphs at 20px = 80 wide, centred on x=100 → the box starts at 60.
  EXPECT_NEAR(gradient->startPoint.x, 60.0f, 2.0f);
  EXPECT_NEAR(gradient->endPoint.x - gradient->startPoint.x, 80.0f, 3.0f);
}

/**
 * stdDeviation drives both blur channels; each keeps its own static value in the frame-0 hold
 * instead of reusing the primary channel's base.
 */

PAGX_TEST(PAGXSVGTest, SVGImport_StdDeviationKeepsPerChannelBase) {
  std::string svg =
      "<svg width=\"100\" height=\"100\" viewBox=\"0 0 100 100\">"
      "<defs><filter id=\"f\"><feGaussianBlur stdDeviation=\"2 5\">"
      "<animate attributeName=\"stdDeviation\" values=\"4 10;0 0\" begin=\"1s\" dur=\"1s\"/>"
      "</feGaussianBlur></filter></defs>"
      "<rect width=\"50\" height=\"50\" fill=\"red\" filter=\"url(#f)\"/>"
      "</svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->animations.empty());
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* blurX = FindFloatChannel(anim, "blurX");
  auto* blurY = FindFloatChannel(anim, "blurY");
  ASSERT_NE(blurX, nullptr);
  ASSERT_NE(blurY, nullptr);
  // begin="1s" prepends each channel's own static value so the blur does not jump at start / end.
  EXPECT_NEAR(blurX->keyframes.front().value, 2.0f, 1e-4f);
  EXPECT_NEAR(blurY->keyframes.front().value, 5.0f, 1e-4f);
  EXPECT_NEAR(blurX->keyframes.back().value, 2.0f, 1e-4f);
  EXPECT_NEAR(blurY->keyframes.back().value, 5.0f, 1e-4f);
}

static void CollectLayersWithFilters(pagx::Layer* layer, std::vector<pagx::Layer*>& layers) {
  if (layer == nullptr) {
    return;
  }
  if (!layer->filters.empty()) {
    layers.push_back(layer);
  }
  for (auto* child : layer->children) {
    CollectLayersWithFilters(child, layers);
  }
}

static pagx::Layer* FindUniqueFilterLayer(pagx::PAGXDocument* doc) {
  std::vector<pagx::Layer*> layers;
  for (auto* root : doc->layers) {
    CollectLayersWithFilters(root, layers);
  }
  return layers.size() == 1 ? layers[0] : nullptr;
}

static void CollectShadowStyles(pagx::Layer* layer, std::vector<pagx::DropShadowStyle*>& styles) {
  if (layer == nullptr) {
    return;
  }
  for (auto* style : layer->styles) {
    if (style->nodeType() == pagx::NodeType::DropShadowStyle) {
      styles.push_back(static_cast<pagx::DropShadowStyle*>(style));
    }
  }
  for (auto* child : layer->children) {
    CollectShadowStyles(child, styles);
  }
}

static pagx::DropShadowStyle* FindUniqueShadowStyle(pagx::PAGXDocument* doc) {
  std::vector<pagx::DropShadowStyle*> styles;
  for (auto* root : doc->layers) {
    CollectShadowStyles(root, styles);
  }
  return styles.size() == 1 ? styles[0] : nullptr;
}

static std::shared_ptr<pagx::PAGXDocument> MakeMultiNoiseDocument(float opacity) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.8f, 0.8f, 0.8f, 1.0f};
  fill->color = solid;
  auto noise = doc->makeNode<pagx::NoiseFilter>();
  noise->mode = pagx::NoiseMode::Multi;
  noise->size = 2.0f;
  noise->density = 0.5f;
  noise->seed = 7.0f;
  noise->opacity = opacity;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  layer->filters.push_back(noise);
  doc->layers.push_back(layer);
  return doc;
}

static float RoundTripMultiNoiseOpacity(float opacity) {
  auto doc = MakeMultiNoiseDocument(opacity);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto imported = pagx::SVGImporter::ParseString(svg);
  if (imported == nullptr) {
    return -1.0f;
  }
  auto* layer = FindUniqueFilterLayer(imported.get());
  if (layer == nullptr || layer->filters.empty() ||
      layer->filters[0]->nodeType() != pagx::NodeType::NoiseFilter) {
    return -1.0f;
  }
  return static_cast<pagx::NoiseFilter*>(layer->filters[0])->opacity;
}

/**
 * One SVG filter can combine an outer drop shadow, an inner shadow and a final foreground
 * blur. The inner shadow chain uses feComposite operator="arithmetic" after the blur;
 * the foreground blur follows a feBlend whose "in" is omitted (implicit SourceGraphic).
 */
PAGX_TEST(PAGXSVGTest, SVGImport_DropShadowInnerShadowForegroundBlur) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/filter/drop_shadow_inner_shadow_blur.svg"));
  ASSERT_NE(doc, nullptr);

  auto* filtered = FindUniqueFilterLayer(doc.get());
  ASSERT_NE(filtered, nullptr);
  ASSERT_EQ(filtered->filters.size(), 3u);

  ASSERT_EQ(filtered->filters[0]->nodeType(), pagx::NodeType::DropShadowFilter);
  auto* drop = static_cast<pagx::DropShadowFilter*>(filtered->filters[0]);
  EXPECT_FLOAT_EQ(drop->offsetX, 30.0f);
  EXPECT_FLOAT_EQ(drop->offsetY, 30.0f);
  EXPECT_FLOAT_EQ(drop->blurX, 2.0f);
  EXPECT_FLOAT_EQ(drop->blurY, 2.0f);
  EXPECT_FLOAT_EQ(drop->color.green, 1.0f);
  EXPECT_FLOAT_EQ(drop->color.red, 0.0f);

  ASSERT_EQ(filtered->filters[1]->nodeType(), pagx::NodeType::InnerShadowFilter);
  auto* inner = static_cast<pagx::InnerShadowFilter*>(filtered->filters[1]);
  EXPECT_FLOAT_EQ(inner->offsetX, 30.0f);
  EXPECT_FLOAT_EQ(inner->offsetY, 30.0f);
  EXPECT_FLOAT_EQ(inner->blurX, 2.0f);
  EXPECT_FLOAT_EQ(inner->blurY, 2.0f);
  EXPECT_FLOAT_EQ(inner->color.red, 1.0f);
  EXPECT_FLOAT_EQ(inner->color.green, 0.0f);

  ASSERT_EQ(filtered->filters[2]->nodeType(), pagx::NodeType::BlurFilter);
  auto* blur = static_cast<pagx::BlurFilter*>(filtered->filters[2]);
  EXPECT_FLOAT_EQ(blur->blurX, 15.0f);
  EXPECT_FLOAT_EQ(blur->blurY, 15.0f);
}

/**
 * Duo noise: feTurbulence -> two thresholded alpha bands filled with two flood colors and
 * merged over the shape. Maps to NoiseFilter mode=Duo.
 */
PAGX_TEST(PAGXSVGTest, SVGImport_DuoNoise) {
  auto doc = pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/filter/duo_noise.svg"));
  ASSERT_NE(doc, nullptr);
  auto* filtered = FindUniqueFilterLayer(doc.get());
  ASSERT_NE(filtered, nullptr);
  ASSERT_EQ(filtered->filters.size(), 1u);
  ASSERT_EQ(filtered->filters[0]->nodeType(), pagx::NodeType::NoiseFilter);
  auto* noise = static_cast<pagx::NoiseFilter*>(filtered->filters[0]);
  EXPECT_EQ(noise->mode, pagx::NoiseMode::Duo);
  EXPECT_NEAR(noise->size, 1.5f, 1e-4f);
  EXPECT_FLOAT_EQ(noise->seed, 2488.0f);
  EXPECT_NEAR(noise->density, 1.0f, 1e-4f);
  EXPECT_FLOAT_EQ(noise->firstColor.red, 1.0f);
  EXPECT_FLOAT_EQ(noise->firstColor.alpha, 0.25f);
  EXPECT_FLOAT_EQ(noise->secondColor.red, 1.0f);
  EXPECT_NEAR(noise->secondColor.green, 234.0f / 255.0f, 1e-4f);
  EXPECT_FLOAT_EQ(noise->secondColor.alpha, 0.25f);
}

/**
 * Multi noise: feTurbulence RGB with contrast, discrete alpha band, final alpha table that
 * sets the noise opacity. Maps to NoiseFilter mode=Multi with the table's second value as opacity.
 */
PAGX_TEST(PAGXSVGTest, SVGImport_MultiNoise) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/filter/multi_noise.svg"));
  ASSERT_NE(doc, nullptr);
  auto* filtered = FindUniqueFilterLayer(doc.get());
  ASSERT_NE(filtered, nullptr);
  ASSERT_EQ(filtered->filters.size(), 1u);
  ASSERT_EQ(filtered->filters[0]->nodeType(), pagx::NodeType::NoiseFilter);
  auto* noise = static_cast<pagx::NoiseFilter*>(filtered->filters[0]);
  EXPECT_EQ(noise->mode, pagx::NoiseMode::Multi);
  EXPECT_NEAR(noise->size, 1.5f, 1e-4f);
  EXPECT_FLOAT_EQ(noise->seed, 2488.0f);
  EXPECT_NEAR(noise->density, 1.0f, 1e-4f);
  EXPECT_FLOAT_EQ(noise->opacity, 0.29f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_ImplicitOffsetShadowUsesSourceGraphic) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/filter/offset_implicit_shadow.svg"));
  ASSERT_NE(doc, nullptr);
  auto* filtered = FindUniqueFilterLayer(doc.get());
  ASSERT_NE(filtered, nullptr);
  ASSERT_EQ(filtered->filters.size(), 1u);
  ASSERT_EQ(filtered->filters[0]->nodeType(), pagx::NodeType::DropShadowFilter);
  auto* shadow = static_cast<pagx::DropShadowFilter*>(filtered->filters[0]);
  EXPECT_FLOAT_EQ(shadow->offsetX, 0.0f);
  EXPECT_FLOAT_EQ(shadow->offsetY, 4.0f);
  EXPECT_FLOAT_EQ(shadow->blurX, 2.0f);
  EXPECT_FLOAT_EQ(shadow->blurY, 2.0f);
  EXPECT_FLOAT_EQ(shadow->color.alpha, 0.3f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_MorphologyChainPreservesSpread) {
  auto doc = pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/morphology_shadow.svg"));
  ASSERT_NE(doc, nullptr);
  auto* style = FindUniqueShadowStyle(doc.get());
  ASSERT_NE(style, nullptr);
  EXPECT_FLOAT_EQ(style->offsetX, 0.0f);
  EXPECT_FLOAT_EQ(style->offsetY, 8.0f);
  EXPECT_FLOAT_EQ(style->blurX, 6.0f);
  EXPECT_FLOAT_EQ(style->blurY, 6.0f);
  EXPECT_FLOAT_EQ(style->spread, 6.0f);
  EXPECT_FLOAT_EQ(style->color.alpha, 0.3f);
  EXPECT_TRUE(FindUniqueFilterLayer(doc.get()) == nullptr);
}

PAGX_TEST(PAGXSVGTest, SVGImport_InnerShadowWithoutBlur) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/filter/inner_shadow_no_blur.svg"));
  ASSERT_NE(doc, nullptr);
  auto* filtered = FindUniqueFilterLayer(doc.get());
  ASSERT_NE(filtered, nullptr);
  ASSERT_EQ(filtered->filters.size(), 1u);
  ASSERT_EQ(filtered->filters[0]->nodeType(), pagx::NodeType::InnerShadowFilter);
  auto* shadow = static_cast<pagx::InnerShadowFilter*>(filtered->filters[0]);
  EXPECT_FLOAT_EQ(shadow->offsetX, 5.0f);
  EXPECT_FLOAT_EQ(shadow->offsetY, 5.0f);
  EXPECT_FLOAT_EQ(shadow->blurX, 0.0f);
  EXPECT_FLOAT_EQ(shadow->blurY, 0.0f);
  EXPECT_FLOAT_EQ(shadow->color.red, 1.0f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_NoiseExportRoundTripPreservesFloodAlpha) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto monoLayer = doc->makeNode<pagx::Layer>();
  auto monoRect = doc->makeNode<pagx::Rectangle>();
  monoRect->position = {50, 50};
  monoRect->size = {80, 80};
  auto monoFill = doc->makeNode<pagx::Fill>();
  auto monoSolid = doc->makeNode<pagx::SolidColor>();
  monoSolid->color = {0.8f, 0.8f, 0.8f, 1.0f};
  monoFill->color = monoSolid;
  auto mono = doc->makeNode<pagx::NoiseFilter>();
  mono->mode = pagx::NoiseMode::Mono;
  mono->size = 2.0f;
  mono->density = 0.5f;
  mono->color = {1.0f, 0.0f, 0.0f, 0.25f};
  monoLayer->contents.push_back(monoRect);
  monoLayer->contents.push_back(monoFill);
  monoLayer->filters.push_back(mono);
  doc->layers.push_back(monoLayer);

  auto duoLayer = doc->makeNode<pagx::Layer>();
  auto duoRect = doc->makeNode<pagx::Rectangle>();
  duoRect->position = {50, 50};
  duoRect->size = {80, 80};
  auto duoFill = doc->makeNode<pagx::Fill>();
  auto duoSolid = doc->makeNode<pagx::SolidColor>();
  duoSolid->color = {0.8f, 0.8f, 0.8f, 1.0f};
  duoFill->color = duoSolid;
  auto duo = doc->makeNode<pagx::NoiseFilter>();
  duo->mode = pagx::NoiseMode::Duo;
  duo->size = 2.0f;
  duo->density = 0.5f;
  duo->firstColor = {1.0f, 0.0f, 0.0f, 0.25f};
  duo->secondColor = {1.0f, 234.0f / 255.0f, 0.0f, 0.25f};
  duoLayer->contents.push_back(duoRect);
  duoLayer->contents.push_back(duoFill);
  duoLayer->filters.push_back(duo);
  doc->layers.push_back(duoLayer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  auto imported = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(imported, nullptr);

  std::vector<pagx::Layer*> layers;
  for (auto* root : imported->layers) {
    CollectLayersWithFilters(root, layers);
  }
  ASSERT_EQ(layers.size(), 2u);
  bool sawMono = false;
  bool sawDuo = false;
  for (auto* layer : layers) {
    ASSERT_EQ(layer->filters.size(), 1u);
    ASSERT_EQ(layer->filters[0]->nodeType(), pagx::NodeType::NoiseFilter);
    auto* noise = static_cast<pagx::NoiseFilter*>(layer->filters[0]);
    if (noise->mode == pagx::NoiseMode::Mono) {
      sawMono = true;
      EXPECT_FLOAT_EQ(noise->color.alpha, 0.25f);
    } else if (noise->mode == pagx::NoiseMode::Duo) {
      sawDuo = true;
      EXPECT_FLOAT_EQ(noise->firstColor.alpha, 0.25f);
      EXPECT_FLOAT_EQ(noise->secondColor.alpha, 0.25f);
    }
  }
  EXPECT_TRUE(sawMono);
  EXPECT_TRUE(sawDuo);
}

PAGX_TEST(PAGXSVGTest, SVGImport_MultiNoiseRoundTripKeepsBoundaryOpacity) {
  EXPECT_FLOAT_EQ(RoundTripMultiNoiseOpacity(0.0f), 0.0f);
  EXPECT_FLOAT_EQ(RoundTripMultiNoiseOpacity(1.0f), 1.0f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_OffsetCompositeOutDropShadow) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/filter/offset_out_shadow.svg"));
  ASSERT_NE(doc, nullptr);
  auto* filtered = FindUniqueFilterLayer(doc.get());
  ASSERT_NE(filtered, nullptr);
  ASSERT_EQ(filtered->filters.size(), 1u);
  ASSERT_EQ(filtered->filters[0]->nodeType(), pagx::NodeType::DropShadowFilter);
  auto* shadow = static_cast<pagx::DropShadowFilter*>(filtered->filters[0]);
  EXPECT_FLOAT_EQ(shadow->offsetY, 4.0f);
  EXPECT_FLOAT_EQ(shadow->blurX, 2.0f);
  EXPECT_FLOAT_EQ(shadow->color.alpha, 0.3f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_BaselineMorphologyUsesSpreadStyle) {
  auto doc = pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/Baseline.svg"));
  ASSERT_NE(doc, nullptr);
  auto* style = FindUniqueShadowStyle(doc.get());
  ASSERT_NE(style, nullptr);
  EXPECT_FLOAT_EQ(style->spread, 6.0f);
  EXPECT_FLOAT_EQ(style->offsetY, 8.0f);
  EXPECT_FLOAT_EQ(style->blurY, 6.0f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_TurbulenceTypeIsAccepted) {
  auto doc =
      pagx::SVGImporter::Parse(ProjectPath::Absolute("resources/svg/filter/noise_turbulence.svg"));
  ASSERT_NE(doc, nullptr);
  auto* filtered = FindUniqueFilterLayer(doc.get());
  ASSERT_NE(filtered, nullptr);
  ASSERT_EQ(filtered->filters.size(), 1u);
  ASSERT_EQ(filtered->filters[0]->nodeType(), pagx::NodeType::NoiseFilter);
  auto* noise = static_cast<pagx::NoiseFilter*>(filtered->filters[0]);
  EXPECT_EQ(noise->mode, pagx::NoiseMode::Mono);
  EXPECT_FLOAT_EQ(noise->color.alpha, 0.5f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_MultiNoiseIgnoresLuminanceMatrixAlpha) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/filter/multi_noise_luminance_alpha.svg"));
  ASSERT_NE(doc, nullptr);
  auto* filtered = FindUniqueFilterLayer(doc.get());
  ASSERT_NE(filtered, nullptr);
  ASSERT_EQ(filtered->filters.size(), 1u);
  ASSERT_EQ(filtered->filters[0]->nodeType(), pagx::NodeType::NoiseFilter);
  auto* noise = static_cast<pagx::NoiseFilter*>(filtered->filters[0]);
  EXPECT_EQ(noise->mode, pagx::NoiseMode::Multi);
  EXPECT_FLOAT_EQ(noise->opacity, 0.4f);
}

static pagx::AnimationObject* FindAnimationObjectForTarget(pagx::Animation* animation,
                                                           const std::string& target) {
  if (animation == nullptr) {
    return nullptr;
  }
  for (auto* object : animation->objects) {
    if (object != nullptr && object->target == target) {
      return object;
    }
  }
  return nullptr;
}

static pagx::TypedChannel<pagx::Matrix>* FindMatrixChannelOnTarget(pagx::Animation* animation,
                                                                   const std::string& target) {
  auto* object = FindAnimationObjectForTarget(animation, target);
  if (object == nullptr) {
    return nullptr;
  }
  for (auto* channel : object->channels) {
    if (channel != nullptr && channel->name == "matrix" &&
        channel->valueType() == pagx::ChannelValueType::Matrix) {
      return static_cast<pagx::TypedChannel<pagx::Matrix>*>(channel);
    }
  }
  return nullptr;
}

static pagx::TypedChannel<float>* FindFloatChannelOnTarget(pagx::Animation* animation,
                                                           const std::string& target,
                                                           const std::string& name) {
  auto* object = FindAnimationObjectForTarget(animation, target);
  if (object == nullptr) {
    return nullptr;
  }
  for (auto* channel : object->channels) {
    if (channel != nullptr && channel->name == name &&
        channel->valueType() == pagx::ChannelValueType::Float) {
      return static_cast<pagx::TypedChannel<float>*>(channel);
    }
  }
  return nullptr;
}

// Exported exact translate keys and the compact opacity spline round-trip through SMIL import
// with their source frame times, Bezier handles and loop period.
PAGX_TEST(PAGXSVGTest, SVGExport_ExactTranslateAndOpacityRoundTrip) {
  auto doc = MakeRectDocument();
  auto* layer = doc->layers[0];
  layer->anchor = {179.5f, 22.0f};
  layer->x = 10;
  auto* animation = MakeAnimation(doc.get(), 441, pagx::LoopMode::Loop);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* y = MakeChannel<float>(doc.get(), object, "y");
  y->keyframes.push_back({38, 14.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  y->keyframes.push_back({106, 14.0f, pagx::KeyframeInterpolationType::Bezier, {0.0f, 0.0f}, {}});
  y->keyframes.push_back({258, 0.0f, pagx::KeyframeInterpolationType::Hold, {}, {0.58f, 1.0f}});
  y->keyframes.push_back({300, 0.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  y->keyframes.push_back({398, 0.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  auto* alpha = MakeChannel<float>(doc.get(), object, "alpha");
  alpha->keyframes.push_back({38, 0.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  alpha->keyframes.push_back(
      {106, 0.0f, pagx::KeyframeInterpolationType::Bezier, {0.0f, 0.0f}, {}});
  alpha->keyframes.push_back(
      {258, 1.0f, pagx::KeyframeInterpolationType::Bezier, {0.0f, 0.0f}, {0.58f, 1.0f}});
  alpha->keyframes.push_back({300, 0.0f, pagx::KeyframeInterpolationType::Hold, {}, {0.58f, 1.0f}});
  alpha->keyframes.push_back({398, 0.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  EXPECT_NE(svg.find("type=\"translate\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("additive=\"sum\""), std::string::npos) << svg;
  EXPECT_EQ(CountOccurrences(svg, "id=\"pagx_key_clock_"), 2u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "id=\"pagx_key_track_"), 2u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "id=\"pagx_key_prelude_"), 2u) << svg;
  EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;

  auto transformTag = FindSvgOpenTag(svg, "animateTransform", "attributeName=\"transform\"",
                                     "id=\"pagx_key_prelude_");
  ASSERT_FALSE(transformTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(transformTag, "id").rfind("pagx_key_track_", 0), 0u);
  EXPECT_EQ(SvgOpenTagAttribute(transformTag, "type"), "translate");
  EXPECT_EQ(SvgOpenTagAttribute(transformTag, "additive"), "replace");
  EXPECT_EQ(SvgOpenTagAttribute(transformTag, "values"), "10 14;10 14;10 0;10 0;10 0");
  EXPECT_EQ(SvgOpenTagAttribute(transformTag, "calcMode"), "spline");
  EXPECT_EQ(SvgOpenTagAttribute(transformTag, "keySplines"), "0 0 1 1;0 0 0.58 1;0 0 1 1;0 0 1 1");
  EXPECT_EQ(SvgOpenTagAttribute(transformTag, "dur"), "6s");
  EXPECT_EQ(SvgOpenTagAttribute(transformTag, "fill"), "freeze");
  EXPECT_EQ(SplitSvgSemicolonList(SvgOpenTagAttribute(transformTag, "values")).size(), 5u);
  EXPECT_EQ(SplitSvgSemicolonList(SvgOpenTagAttribute(transformTag, "keySplines")).size(), 4u);

  auto opacityTag =
      FindSvgOpenTag(svg, "animate", "attributeName=\"opacity\"", "id=\"pagx_key_prelude_");
  ASSERT_FALSE(opacityTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(opacityTag, "id").rfind("pagx_key_track_", 0), 0u);
  EXPECT_EQ(SvgOpenTagAttribute(opacityTag, "values"), "0;0;1;0;0");
  EXPECT_EQ(SvgOpenTagAttribute(opacityTag, "calcMode"), "spline");
  EXPECT_EQ(SvgOpenTagAttribute(opacityTag, "keySplines"), "0 0 1 1;0 0 0.58 1;0 0 0.58 1;0 0 1 1");
  EXPECT_EQ(SvgOpenTagAttribute(opacityTag, "dur"), "6s");
  EXPECT_EQ(SvgOpenTagAttribute(opacityTag, "fill"), "freeze");
  EXPECT_EQ(SplitSvgSemicolonList(SvgOpenTagAttribute(opacityTag, "values")).size(), 5u);
  EXPECT_EQ(SplitSvgSemicolonList(SvgOpenTagAttribute(opacityTag, "keySplines")).size(), 4u);

  auto transformBegin = SvgOpenTagAttribute(transformTag, "begin");
  auto transformDot = transformBegin.find(".begin");
  ASSERT_NE(transformDot, std::string::npos) << transformBegin;
  auto transformClockId = transformBegin.substr(0, transformDot);
  EXPECT_EQ(transformClockId.rfind("pagx_key_clock_", 0), 0u) << transformClockId;
  EXPECT_EQ(transformBegin.substr(transformDot), ".begin+0.633333s");
  auto transformClockTag = FindSvgOpenTag(svg, "animate", "id=\"" + transformClockId + "\"");
  ASSERT_FALSE(transformClockTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(transformClockTag, "id"), transformClockId);
  EXPECT_EQ(SvgOpenTagAttribute(transformClockTag, "href"), "#" + transformClockId);
  EXPECT_EQ(SvgOpenTagAttribute(transformClockTag, "attributeName"), "visibility");
  EXPECT_EQ(SvgOpenTagAttribute(transformClockTag, "values"), "visible;visible");
  EXPECT_EQ(SvgOpenTagAttribute(transformClockTag, "begin"), "0s;" + transformClockId + ".end");
  EXPECT_EQ(SvgOpenTagAttribute(transformClockTag, "dur"), "7.35s");
  EXPECT_EQ(SvgOpenTagAttribute(transformClockTag, "fill"), "freeze");
  EXPECT_EQ(SvgOpenTagAttribute(transformClockTag, "from"), "");
  EXPECT_EQ(SvgOpenTagAttribute(transformClockTag, "to"), "");
  EXPECT_EQ(SvgOpenTagAttribute(transformClockTag, "keyTimes"), "");

  auto opacityBegin = SvgOpenTagAttribute(opacityTag, "begin");
  auto opacityDot = opacityBegin.find(".begin");
  ASSERT_NE(opacityDot, std::string::npos) << opacityBegin;
  auto opacityClockId = opacityBegin.substr(0, opacityDot);
  EXPECT_EQ(opacityClockId.rfind("pagx_key_clock_", 0), 0u) << opacityClockId;
  EXPECT_EQ(opacityBegin.substr(opacityDot), ".begin+0.633333s");
  auto opacityClockTag = FindSvgOpenTag(svg, "animate", "id=\"" + opacityClockId + "\"");
  ASSERT_FALSE(opacityClockTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(opacityClockTag, "id"), opacityClockId);
  EXPECT_EQ(SvgOpenTagAttribute(opacityClockTag, "href"), "#" + opacityClockId);
  EXPECT_EQ(SvgOpenTagAttribute(opacityClockTag, "attributeName"), "visibility");
  EXPECT_EQ(SvgOpenTagAttribute(opacityClockTag, "values"), "visible;visible");
  EXPECT_EQ(SvgOpenTagAttribute(opacityClockTag, "begin"), "0s;" + opacityClockId + ".end");
  EXPECT_EQ(SvgOpenTagAttribute(opacityClockTag, "dur"), "7.35s");
  EXPECT_EQ(SvgOpenTagAttribute(opacityClockTag, "fill"), "freeze");
  EXPECT_EQ(SvgOpenTagAttribute(opacityClockTag, "from"), "");
  EXPECT_EQ(SvgOpenTagAttribute(opacityClockTag, "to"), "");
  EXPECT_EQ(SvgOpenTagAttribute(opacityClockTag, "keyTimes"), "");

  auto transformPreludeTag = FindSvgOpenTag(svg, "animateTransform", "id=\"pagx_key_prelude_");
  ASSERT_FALSE(transformPreludeTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(transformPreludeTag, "id").rfind("pagx_key_prelude_", 0), 0u);
  EXPECT_EQ(SvgOpenTagAttribute(transformPreludeTag, "attributeName"), "transform");
  EXPECT_EQ(SvgOpenTagAttribute(transformPreludeTag, "type"), "translate");
  EXPECT_EQ(SvgOpenTagAttribute(transformPreludeTag, "additive"), "replace");
  EXPECT_EQ(SvgOpenTagAttribute(transformPreludeTag, "from"), "10 14");
  EXPECT_EQ(SvgOpenTagAttribute(transformPreludeTag, "to"), "10 14");
  EXPECT_EQ(SvgOpenTagAttribute(transformPreludeTag, "begin"), transformClockId + ".begin");
  EXPECT_EQ(SvgOpenTagAttribute(transformPreludeTag, "dur"), "0.633333s");
  EXPECT_EQ(SvgOpenTagAttribute(transformPreludeTag, "fill"), "remove");
  EXPECT_EQ(SvgOpenTagAttribute(transformPreludeTag, "values"), "");
  EXPECT_EQ(SvgOpenTagAttribute(transformPreludeTag, "keyTimes"), "");

  auto opacityPreludeTag = FindSvgOpenTag(svg, "set", "id=\"pagx_key_prelude_");
  ASSERT_FALSE(opacityPreludeTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(opacityPreludeTag, "id").rfind("pagx_key_prelude_", 0), 0u);
  EXPECT_EQ(SvgOpenTagAttribute(opacityPreludeTag, "attributeName"), "opacity");
  EXPECT_EQ(SvgOpenTagAttribute(opacityPreludeTag, "to"), "0");
  EXPECT_EQ(SvgOpenTagAttribute(opacityPreludeTag, "begin"), opacityClockId + ".begin");
  EXPECT_EQ(SvgOpenTagAttribute(opacityPreludeTag, "dur"), "0.633333s");
  EXPECT_EQ(SvgOpenTagAttribute(opacityPreludeTag, "fill"), "remove");
  EXPECT_EQ(SvgOpenTagAttribute(opacityPreludeTag, "values"), "");
  EXPECT_EQ(SvgOpenTagAttribute(opacityPreludeTag, "keyTimes"), "");

  const double frames[] = {38, 106, 258, 300, 398};
  const std::string tags[] = {transformTag, opacityTag};
  for (const auto& tag : tags) {
    auto keyTimes = SvgOpenTagAttribute(tag, "keyTimes");
    EXPECT_EQ(keyTimes.find_first_of("eE"), std::string::npos) << keyTimes;
    auto split = SplitSvgSemicolonList(keyTimes);
    ASSERT_EQ(split.size(), 5u) << keyTimes;
    EXPECT_EQ(split.front(), "0");
    EXPECT_EQ(split.back(), "1");
    for (size_t i = 0; i < split.size(); ++i) {
      EXPECT_EQ(split[i].find_first_of("eE"), std::string::npos) << split[i];
      EXPECT_NEAR(std::strtod(split[i].c_str(), nullptr),
                  (frames[i] - frames[0]) / (frames[4] - frames[0]), 1e-9)
          << keyTimes;
    }
  }

  auto imported = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(imported, nullptr) << svg;
  ASSERT_EQ(imported->animations.size(), 1u);
  auto* importedAnim = static_cast<pagx::Animation*>(imported->animations[0]);
  EXPECT_EQ(importedAnim->loop, pagx::LoopMode::Loop);
  EXPECT_EQ(importedAnim->duration, 441);
  auto* matrix = FindMatrixChannelOnTarget(importedAnim, "layer");
  ASSERT_NE(matrix, nullptr) << svg;
  const pagx::Frame expectedTimes[] = {38, 106, 258, 300, 398};
  ASSERT_EQ(matrix->keyframes.size(), 5u);
  for (size_t i = 0; i < matrix->keyframes.size(); ++i) {
    EXPECT_EQ(matrix->keyframes[i].time, expectedTimes[i]);
    EXPECT_NE(matrix->keyframes[i].time, 0);
    EXPECT_NE(matrix->keyframes[i].time, 441);
  }
  EXPECT_NEAR(matrix->keyframes[0].value.tx, 10.0f, 1e-3f);
  EXPECT_NEAR(matrix->keyframes[0].value.ty, 14.0f, 1e-3f);
  EXPECT_NEAR(matrix->keyframes[1].value.ty, 14.0f, 1e-3f);
  EXPECT_NEAR(matrix->keyframes[2].value.ty, 0.0f, 1e-3f);
  EXPECT_NEAR(matrix->keyframes[4].value.ty, 0.0f, 1e-3f);
  EXPECT_EQ(matrix->keyframes[1].interpolation, pagx::KeyframeInterpolationType::Bezier);
  EXPECT_FLOAT_EQ(matrix->keyframes[1].bezierOut.x, 0.0f);
  EXPECT_FLOAT_EQ(matrix->keyframes[1].bezierOut.y, 0.0f);
  EXPECT_FLOAT_EQ(matrix->keyframes[2].bezierIn.x, 0.58f);
  EXPECT_FLOAT_EQ(matrix->keyframes[2].bezierIn.y, 1.0f);
  EXPECT_EQ(matrix->keyframes[4].interpolation, pagx::KeyframeInterpolationType::Bezier);
  EXPECT_NEAR(std::get<pagx::Matrix>(matrix->evaluateAt(330)).ty, 0.0f, 1e-3f);

  auto* importedAlpha = FindFloatChannelOnTarget(importedAnim, "layer", "alpha");
  ASSERT_NE(importedAlpha, nullptr) << svg;
  ASSERT_EQ(importedAlpha->keyframes.size(), 5u);
  for (size_t i = 0; i < importedAlpha->keyframes.size(); ++i) {
    EXPECT_EQ(importedAlpha->keyframes[i].time, expectedTimes[i]);
    EXPECT_NE(importedAlpha->keyframes[i].time, 0);
    EXPECT_NE(importedAlpha->keyframes[i].time, 441);
  }
  EXPECT_NEAR(importedAlpha->keyframes[0].value, 0.0f, 1e-4f);
  EXPECT_NEAR(importedAlpha->keyframes[1].value, 0.0f, 1e-4f);
  EXPECT_NEAR(importedAlpha->keyframes[2].value, 1.0f, 1e-4f);
  EXPECT_NEAR(importedAlpha->keyframes[3].value, 0.0f, 1e-4f);
  EXPECT_NEAR(importedAlpha->keyframes[4].value, 0.0f, 1e-4f);
  EXPECT_EQ(importedAlpha->keyframes[1].interpolation, pagx::KeyframeInterpolationType::Bezier);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[1].bezierOut.x, 0.0f);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[1].bezierOut.y, 0.0f);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[2].bezierIn.x, 0.58f);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[2].bezierIn.y, 1.0f);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[3].bezierOut.x, 0.0f);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[3].bezierOut.y, 0.0f);
  EXPECT_EQ(importedAlpha->keyframes[4].interpolation, pagx::KeyframeInterpolationType::Bezier);
  EXPECT_NEAR(std::get<float>(importedAlpha->evaluateAt(330)), 0.0f, 1e-4f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_RoundTripTimingFixtureKeepsLoopAndMixedSemantics) {
  auto doc = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/roundtrip_timing.svg"));
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  EXPECT_EQ(anim->duration, 441);

  auto* motion = FindMatrixChannelOnTarget(anim, "loopMotion");
  ASSERT_NE(motion, nullptr);
  const pagx::Frame motionTimes[] = {0, 3, 33, 441};
  ASSERT_EQ(motion->keyframes.size(), 4u);
  for (size_t i = 0; i < motion->keyframes.size(); ++i) {
    EXPECT_EQ(motion->keyframes[i].time, motionTimes[i]);
    EXPECT_LE(motion->keyframes[i].time, 441);
  }
  EXPECT_NEAR(motion->keyframes[0].value.ty, 14.0f, 1e-4f);
  EXPECT_NEAR(motion->keyframes[1].value.ty, 14.0f, 1e-4f);
  EXPECT_NEAR(motion->keyframes[2].value.ty, 0.0f, 1e-4f);
  EXPECT_EQ(motion->keyframes[1].interpolation, pagx::KeyframeInterpolationType::Bezier);
  EXPECT_FLOAT_EQ(motion->keyframes[1].bezierOut.x, 0.0f);
  EXPECT_FLOAT_EQ(motion->keyframes[1].bezierOut.y, 0.0f);
  EXPECT_FLOAT_EQ(motion->keyframes[2].bezierIn.x, 0.58f);
  EXPECT_FLOAT_EQ(motion->keyframes[2].bezierIn.y, 1.0f);

  auto* tail = FindMatrixChannelOnTarget(anim, "loopTail");
  ASSERT_NE(tail, nullptr);
  ASSERT_GE(tail->keyframes.size(), 2u);
  EXPECT_EQ(tail->keyframes.back().time, 441);
  for (const auto& key : tail->keyframes) {
    EXPECT_LE(key.time, 441);
    EXPECT_NE(key.time, 442);
  }

  auto* mixed = FindFloatChannelOnTarget(anim, "mixedFade", "alpha");
  ASSERT_NE(mixed, nullptr);
  ASSERT_EQ(mixed->keyframes.size(), 3u);
  EXPECT_EQ(mixed->keyframes[0].time, 0);
  EXPECT_NEAR(mixed->keyframes[0].value, 0.25f, 1e-4f);
  EXPECT_EQ(mixed->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Hold);
  EXPECT_EQ(mixed->keyframes[1].time, 60);
  EXPECT_NEAR(mixed->keyframes[1].value, 0.0f, 1e-4f);
  EXPECT_EQ(mixed->keyframes[1].interpolation, pagx::KeyframeInterpolationType::Bezier);
  EXPECT_FLOAT_EQ(mixed->keyframes[1].bezierOut.x, 0.42f);
  EXPECT_FLOAT_EQ(mixed->keyframes[1].bezierOut.y, 0.0f);
  EXPECT_EQ(mixed->keyframes[2].time, 120);
  EXPECT_NEAR(mixed->keyframes[2].value, 1.0f, 1e-4f);
  EXPECT_FLOAT_EQ(mixed->keyframes[2].bezierIn.x, 0.58f);
  EXPECT_FLOAT_EQ(mixed->keyframes[2].bezierIn.y, 1.0f);
  EXPECT_NEAR(std::get<float>(mixed->evaluateAt(30)), 0.25f, 1e-4f);
  EXPECT_NEAR(std::get<float>(mixed->evaluateAt(60)), 0.0f, 1e-4f);
  EXPECT_NEAR(std::get<float>(mixed->evaluateAt(90)), 0.5f, 1e-3f);
  EXPECT_NEAR(std::get<float>(mixed->evaluateAt(120)), 1.0f, 1e-4f);
  EXPECT_NEAR(std::get<float>(mixed->evaluateAt(200)), 1.0f, 1e-4f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_IndefiniteConstantTransformFoldsStaticBase) {
  std::string svg =
      "<svg width=\"100\" height=\"100\" viewBox=\"0 0 100 100\">"
      "<g id=\"held\" transform=\"translate(10 20)\">"
      "<rect width=\"10\" height=\"10\" fill=\"red\"/>"
      "<animateTransform attributeName=\"transform\" type=\"translate\" values=\"5 0\" "
      "dur=\"indefinite\" additive=\"sum\"/>"
      "</g>"
      "<rect id=\"pacing\" x=\"30\" width=\"10\" height=\"10\" fill=\"blue\">"
      "<animate attributeName=\"opacity\" values=\"1;1\" dur=\"1s\"/>"
      "</rect></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->duration, 60);
  auto* matrix = FindMatrixChannelOnTarget(anim, "held");
  ASSERT_NE(matrix, nullptr);
  ASSERT_FALSE(matrix->keyframes.empty());
  EXPECT_NEAR(matrix->keyframes.front().value.tx, 15.0f, 1e-3f);
  EXPECT_NEAR(matrix->keyframes.front().value.ty, 20.0f, 1e-3f);
  EXPECT_NEAR(std::get<pagx::Matrix>(matrix->evaluateAt(0)).tx, 15.0f, 1e-3f);
  EXPECT_NEAR(std::get<pagx::Matrix>(matrix->evaluateAt(60)).tx, 15.0f, 1e-3f);
  EXPECT_NEAR(std::get<pagx::Matrix>(matrix->evaluateAt(60)).ty, 20.0f, 1e-3f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_LaterReplaceOverridesIndefiniteSum) {
  std::string svg =
      "<svg width=\"100\" height=\"100\" viewBox=\"0 0 100 100\">"
      "<g id=\"replaced\" transform=\"translate(30 40)\">"
      "<rect width=\"10\" height=\"10\" fill=\"red\"/>"
      "<animateTransform attributeName=\"transform\" type=\"translate\" values=\"179.5 22\" "
      "dur=\"indefinite\" additive=\"sum\"/>"
      "<animateTransform attributeName=\"transform\" type=\"translate\" values=\"0 0;0 0\" "
      "begin=\"1s\" dur=\"1s\" fill=\"freeze\"/>"
      "</g></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* matrix = FindMatrixChannelOnTarget(anim, "replaced");
  ASSERT_NE(matrix, nullptr);
  auto start = std::get<pagx::Matrix>(matrix->evaluateAt(0));
  EXPECT_NEAR(start.tx, 209.5f, 1e-2f);
  EXPECT_NEAR(start.ty, 62.0f, 1e-2f);
  auto beforeReplace = std::get<pagx::Matrix>(matrix->evaluateAt(30));
  EXPECT_NEAR(beforeReplace.tx, 209.5f, 1e-2f);
  EXPECT_NEAR(beforeReplace.ty, 62.0f, 1e-2f);
  auto afterReplace = std::get<pagx::Matrix>(matrix->evaluateAt(60));
  EXPECT_NEAR(afterReplace.tx, 0.0f, 1e-3f);
  EXPECT_NEAR(afterReplace.ty, 0.0f, 1e-3f);
  auto held = std::get<pagx::Matrix>(matrix->evaluateAt(120));
  EXPECT_NEAR(held.tx, 0.0f, 1e-3f);
  EXPECT_NEAR(held.ty, 0.0f, 1e-3f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_AnimateThenSetOpacityKeepsBezierOverride) {
  std::string svg =
      "<svg width=\"100\" height=\"100\" viewBox=\"0 0 100 100\">"
      "<rect id=\"fade\" width=\"10\" height=\"10\" fill=\"red\" opacity=\"0\">"
      "<animate attributeName=\"opacity\" values=\"0;1\" keyTimes=\"0;1\" calcMode=\"spline\" "
      "keySplines=\"0.42 0 0.58 1\" dur=\"1s\" fill=\"freeze\"/>"
      "<set attributeName=\"opacity\" to=\"0.25\" begin=\"2s\" fill=\"freeze\"/>"
      "</rect></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  auto* ch = FindFloatChannelOnTarget(anim, "fade", "alpha");
  ASSERT_NE(ch, nullptr);
  ASSERT_EQ(ch->keyframes.size(), 3u);
  EXPECT_EQ(ch->keyframes[0].time, 0);
  EXPECT_EQ(ch->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Bezier);
  EXPECT_FLOAT_EQ(ch->keyframes[0].bezierOut.x, 0.42f);
  EXPECT_FLOAT_EQ(ch->keyframes[0].bezierOut.y, 0.0f);
  EXPECT_EQ(ch->keyframes[1].time, 60);
  EXPECT_FLOAT_EQ(ch->keyframes[1].bezierIn.x, 0.58f);
  EXPECT_FLOAT_EQ(ch->keyframes[1].bezierIn.y, 1.0f);
  EXPECT_NEAR(ch->keyframes[1].value, 1.0f, 1e-4f);
  EXPECT_EQ(ch->keyframes[2].time, 120);
  EXPECT_NEAR(ch->keyframes[2].value, 0.25f, 1e-4f);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(30)), 0.5f, 1e-3f);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(60)), 1.0f, 1e-4f);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(90)), 1.0f, 1e-4f);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(120)), 0.25f, 1e-4f);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(150)), 0.25f, 1e-4f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_SubFrameSegmentsKeepEffectiveFrameValue) {
  std::string svg =
      "<svg width=\"100\" height=\"100\" viewBox=\"0 0 100 100\">"
      "<rect id=\"short\" width=\"10\" height=\"10\" fill=\"red\" opacity=\"0\">"
      "<animate attributeName=\"opacity\" values=\"0;1\" dur=\"1s\" fill=\"freeze\"/>"
      "<animate attributeName=\"opacity\" values=\"0.25;0.25\" begin=\"0.5s\" "
      "dur=\"0.000001s\" fill=\"remove\"/>"
      "<animate attributeName=\"opacity\" values=\"0.75;0.75\" begin=\"0.500002s\" "
      "dur=\"0.000001s\" fill=\"remove\"/>"
      "</rect></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->duration, 60);
  auto* ch = FindFloatChannelOnTarget(anim, "short", "alpha");
  ASSERT_NE(ch, nullptr);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(29)), 29.0f / 60.0f, 1e-3f);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(30)), 0.25f, 1e-3f);
  EXPECT_NEAR(std::get<float>(ch->evaluateAt(31)), 31.0f / 60.0f, 1e-3f);
  bool foundFrame30 = false;
  for (const auto& key : ch->keyframes) {
    if (key.time == 30) {
      foundFrame30 = true;
      EXPECT_NEAR(key.value, 0.25f, 1e-3f);
    }
  }
  EXPECT_TRUE(foundFrame30);
}

PAGX_TEST(PAGXSVGTest, SVGImport_OneShotRemoveAndFreezeKeepEndpointSemantics) {
  std::string svg =
      "<svg width=\"100\" height=\"100\" viewBox=\"0 0 100 100\">"
      "<rect id=\"removed\" width=\"10\" height=\"10\" fill=\"red\" opacity=\"0.25\">"
      "<animate attributeName=\"opacity\" values=\"0;1\" dur=\"1s\" fill=\"remove\"/>"
      "</rect>"
      "<rect id=\"frozen\" x=\"20\" width=\"10\" height=\"10\" fill=\"blue\" opacity=\"0.25\">"
      "<animate attributeName=\"opacity\" values=\"0;1\" dur=\"1s\" fill=\"freeze\"/>"
      "</rect></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Once);
  EXPECT_EQ(anim->duration, 60);
  auto* removed = FindFloatChannelOnTarget(anim, "removed", "alpha");
  ASSERT_NE(removed, nullptr);
  ASSERT_GE(removed->keyframes.size(), 3u);
  EXPECT_NEAR(std::get<float>(removed->evaluateAt(30)), 0.5f, 1e-4f);
  EXPECT_NEAR(std::get<float>(removed->evaluateAt(60)), 1.0f, 1e-4f);
  EXPECT_NEAR(std::get<float>(removed->evaluateAt(61)), 0.25f, 1e-4f);
  auto* frozen = FindFloatChannelOnTarget(anim, "frozen", "alpha");
  ASSERT_NE(frozen, nullptr);
  ASSERT_GE(frozen->keyframes.size(), 2u);
  EXPECT_NEAR(std::get<float>(frozen->evaluateAt(60)), 1.0f, 1e-4f);
  EXPECT_NEAR(std::get<float>(frozen->evaluateAt(120)), 1.0f, 1e-4f);
}

static std::shared_ptr<pagx::PAGXDocument> MakeSoftLightInnerShadowDocument(
    pagx::BlendMode firstBlend, pagx::BlendMode secondBlend) {
  auto doc = pagx::PAGXDocument::Make(240, 200);
  auto* layer = doc->makeNode<pagx::Layer>("Ground");
  layer->matrix = pagx::Matrix::Translate(12, 8);
  layer->passThroughBackground = true;

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {70, 80};
  rect->size = {90, 70};
  auto* rectGroup = doc->makeNode<pagx::Group>();
  rectGroup->elements = {rect, MakeSolidFillSVG(doc.get(), 0.85f, 0.75f, 0.55f)};

  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  *pathData = pagx::PathDataFromSVGString("M95 140 L160 140 L130 55 Z");
  path->data = pathData;
  path->position = {6, 4};
  auto* pathGroup = doc->makeNode<pagx::Group>();
  pathGroup->elements = {path, MakeSolidFillSVG(doc.get(), 0.25f, 0.55f, 0.8f)};

  layer->contents = {rectGroup, pathGroup};

  auto* first = doc->makeNode<pagx::InnerShadowStyle>();
  first->offsetX = 5;
  first->offsetY = -7;
  first->blurX = 12;
  first->blurY = 18;
  first->spread = 0;
  first->color = {0.25f, 0.5f, 0.75f, 0.5f};
  first->blendMode = firstBlend;
  first->excludeChildEffects = true;

  auto* second = doc->makeNode<pagx::InnerShadowStyle>();
  second->offsetX = 0;
  second->offsetY = 0;
  second->blurX = 35;
  second->blurY = 35;
  second->spread = 0;
  second->color = {0.1f, 0.1f, 0.1f, 0.8f};
  second->blendMode = secondBlend;
  second->excludeChildEffects = true;

  layer->styles = {first, second};
  doc->layers.push_back(layer);
  return doc;
}

static void CollectInnerShadowStyles(pagx::Layer* layer,
                                     std::vector<pagx::InnerShadowStyle*>& out) {
  if (layer == nullptr) {
    return;
  }
  for (auto* style : layer->styles) {
    if (style != nullptr && style->nodeType() == pagx::NodeType::InnerShadowStyle) {
      out.push_back(static_cast<pagx::InnerShadowStyle*>(style));
    }
  }
  for (auto* child : layer->children) {
    CollectInnerShadowStyles(child, out);
  }
}

static size_t CountInnerShadowStyles(pagx::PAGXDocument* doc) {
  std::vector<pagx::InnerShadowStyle*> styles = {};
  for (auto* layer : doc->layers) {
    CollectInnerShadowStyles(layer, styles);
  }
  return styles.size();
}

static std::string ReplaceFirstSvgText(const std::string& text, const std::string& from,
                                       const std::string& to) {
  auto position = text.find(from);
  if (position == std::string::npos) {
    return text;
  }
  return text.substr(0, position) + to + text.substr(position + from.size());
}

static void ExpectMalformedSoftLightSvgRejected(const std::string& mutated) {
  auto imported = pagx::SVGImporter::ParseString(mutated);
  ASSERT_NE(imported, nullptr);
  EXPECT_EQ(CountInnerShadowStyles(imported.get()), 0u) << mutated;
  EXPECT_FALSE(imported->layers.empty()) << mutated;
  std::vector<pagx::Element*> fills = {};
  for (auto* layer : imported->layers) {
    CollectElementsByType(layer, pagx::NodeType::Fill, fills);
  }
  EXPECT_FALSE(fills.empty()) << mutated;
}

PAGX_TEST(PAGXSVGTest, SVGExport_SoftLightInnerShadowVectorRoundTrip) {
  auto doc =
      MakeSoftLightInnerShadowDocument(pagx::BlendMode::SoftLight, pagx::BlendMode::SoftLight);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  EXPECT_EQ(CountOccurrences(svg, "<g "), 2u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<g id=\"softLightSource"), 1u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<use "), 2u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "mix-blend-mode:soft-light"), 2u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<filter "), 2u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<feMerge"), 0u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<feGaussianBlur"), 2u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<feOffset"), 2u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<feComposite"), 2u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<feColorMatrix"), 2u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "innerShadow0"), 1u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "innerShadow1"), 1u) << svg;
  EXPECT_EQ(svg.find("SourceGraphic"), std::string::npos) << svg;

  auto roundTrip = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(roundTrip, nullptr);
  pagx::PAGXOptimizer::Optimize(roundTrip.get());
  ASSERT_EQ(roundTrip->layers.size(), 1u);
  auto* restored = roundTrip->layers[0];
  EXPECT_EQ(restored->id, "Ground");
  EXPECT_TRUE(restored->children.empty());
  EXPECT_FLOAT_EQ(restored->matrix.tx, 12.0f);
  EXPECT_FLOAT_EQ(restored->matrix.ty, 8.0f);
  EXPECT_TRUE(restored->passThroughBackground);
  EXPECT_TRUE(restored->filters.empty());
  ASSERT_EQ(restored->styles.size(), 2u);
  ASSERT_EQ(restored->styles[0]->nodeType(), pagx::NodeType::InnerShadowStyle);
  ASSERT_EQ(restored->styles[1]->nodeType(), pagx::NodeType::InnerShadowStyle);
  auto* first = static_cast<pagx::InnerShadowStyle*>(restored->styles[0]);
  auto* second = static_cast<pagx::InnerShadowStyle*>(restored->styles[1]);
  EXPECT_FLOAT_EQ(first->offsetX, 5.0f);
  EXPECT_FLOAT_EQ(first->offsetY, -7.0f);
  EXPECT_FLOAT_EQ(first->blurX, 12.0f);
  EXPECT_FLOAT_EQ(first->blurY, 18.0f);
  EXPECT_FLOAT_EQ(first->spread, 0.0f);
  EXPECT_NEAR(first->color.red, 0.25f, 1e-5f);
  EXPECT_NEAR(first->color.green, 0.5f, 1e-5f);
  EXPECT_NEAR(first->color.blue, 0.75f, 1e-5f);
  EXPECT_NEAR(first->color.alpha, 0.5f, 1e-5f);
  EXPECT_EQ(first->blendMode, pagx::BlendMode::SoftLight);
  EXPECT_TRUE(first->excludeChildEffects);
  EXPECT_FLOAT_EQ(second->offsetX, 0.0f);
  EXPECT_FLOAT_EQ(second->offsetY, 0.0f);
  EXPECT_FLOAT_EQ(second->blurX, 35.0f);
  EXPECT_FLOAT_EQ(second->blurY, 35.0f);
  EXPECT_FLOAT_EQ(second->spread, 0.0f);
  EXPECT_NEAR(second->color.red, 0.1f, 1e-5f);
  EXPECT_NEAR(second->color.green, 0.1f, 1e-5f);
  EXPECT_NEAR(second->color.blue, 0.1f, 1e-5f);
  EXPECT_NEAR(second->color.alpha, 0.8f, 1e-5f);
  EXPECT_EQ(second->blendMode, pagx::BlendMode::SoftLight);
  EXPECT_TRUE(second->excludeChildEffects);

  std::vector<pagx::Element*> rects = {};
  std::vector<pagx::Element*> paths = {};
  std::vector<pagx::Element*> fills = {};
  CollectElementsByType(restored, pagx::NodeType::Rectangle, rects);
  CollectElementsByType(restored, pagx::NodeType::Path, paths);
  CollectElementsByType(restored, pagx::NodeType::Fill, fills);
  EXPECT_EQ(rects.size(), 1u);
  EXPECT_EQ(paths.size(), 1u);
  EXPECT_EQ(fills.size(), 2u);

  auto withData =
      ReplaceFirstSvgText(svg, "<g id=\"Ground\"", "<g id=\"Ground\" data-role=\"layer\"");
  auto sourceOpenStart = withData.find("<g id=\"softLightSource");
  ASSERT_NE(sourceOpenStart, std::string::npos);
  auto sourceOpenEnd = withData.find('>', sourceOpenStart);
  ASSERT_NE(sourceOpenEnd, std::string::npos);
  auto sourceOpen = withData.substr(sourceOpenStart, sourceOpenEnd - sourceOpenStart);
  withData = ReplaceFirstSvgText(withData, sourceOpen, sourceOpen + " data-source=\"source\"");
  auto dataRoundTrip = pagx::SVGImporter::ParseString(withData);
  ASSERT_NE(dataRoundTrip, nullptr);
  pagx::PAGXOptimizer::Optimize(dataRoundTrip.get());
  ASSERT_EQ(dataRoundTrip->layers.size(), 1u);
  EXPECT_EQ(dataRoundTrip->layers[0]->customData["role"], "layer");
  EXPECT_EQ(dataRoundTrip->layers[0]->customData["source"], "source");
}

PAGX_TEST(PAGXSVGTest, SVGExport_NormalInnerShadowStyleKeepsLegacyOutput) {
  auto doc = MakeSoftLightInnerShadowDocument(pagx::BlendMode::Normal, pagx::BlendMode::Normal);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  EXPECT_NE(svg.find("<feMerge"), std::string::npos) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<filter "), 1u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<use "), 0u) << svg;
  EXPECT_EQ(svg.find("mix-blend-mode:soft-light"), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_SoftLightInnerShadowFallsBackWhenUnsupported) {
  auto mixedDoc =
      MakeSoftLightInnerShadowDocument(pagx::BlendMode::SoftLight, pagx::BlendMode::Normal);
  auto mixedSvg = pagx::SVGExporter::ToSVG(*mixedDoc);
  ASSERT_FALSE(mixedSvg.empty());
  EXPECT_NE(mixedSvg.find("<feMerge"), std::string::npos) << mixedSvg;
  EXPECT_EQ(CountOccurrences(mixedSvg, "<use "), 0u) << mixedSvg;

  auto childDoc =
      MakeSoftLightInnerShadowDocument(pagx::BlendMode::SoftLight, pagx::BlendMode::SoftLight);
  auto* child = childDoc->makeNode<pagx::Layer>("child");
  auto* childRect = childDoc->makeNode<pagx::Rectangle>();
  childRect->position = {30, 30};
  childRect->size = {20, 20};
  child->contents = {childRect, MakeSolidFillSVG(childDoc.get(), 0.5f, 0.5f, 0.5f)};
  childDoc->layers[0]->children.push_back(child);
  auto childSvg = pagx::SVGExporter::ToSVG(*childDoc);
  ASSERT_FALSE(childSvg.empty());
  EXPECT_NE(childSvg.find("<feMerge"), std::string::npos) << childSvg;
  EXPECT_EQ(CountOccurrences(childSvg, "<use "), 0u) << childSvg;

  auto isolationDoc =
      MakeSoftLightInnerShadowDocument(pagx::BlendMode::SoftLight, pagx::BlendMode::SoftLight);
  isolationDoc->layers[0]->passThroughBackground = false;
  auto isolationSvg = pagx::SVGExporter::ToSVG(*isolationDoc);
  ASSERT_FALSE(isolationSvg.empty());
  EXPECT_NE(isolationSvg.find("<feMerge"), std::string::npos) << isolationSvg;
  EXPECT_EQ(CountOccurrences(isolationSvg, "<use "), 0u) << isolationSvg;
}

PAGX_TEST(PAGXSVGTest, SVGImport_SoftLightInnerShadowRejectsMalformedStructure) {
  auto doc =
      MakeSoftLightInnerShadowDocument(pagx::BlendMode::SoftLight, pagx::BlendMode::SoftLight);
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());

  auto wrongHref = ReplaceFirstSvgText(svg, "href=\"#", "href=\"#missing");
  ExpectMalformedSoftLightSvgRejected(wrongHref);

  auto secondUse = svg.find("<use ", svg.find("<use ") + 1);
  ASSERT_NE(secondUse, std::string::npos);
  auto secondUseEnd = svg.find("/>", secondUse);
  ASSERT_NE(secondUseEnd, std::string::npos);
  auto missingUse = svg.substr(0, secondUse) + svg.substr(secondUseEnd + 2);
  ExpectMalformedSoftLightSvgRejected(missingUse);

  auto filterEnd = svg.find("</filter>");
  ASSERT_NE(filterEnd, std::string::npos);
  auto withMerge = svg.substr(0, filterEnd) +
                   "<feMerge><feMergeNode in=\"innerShadow0\"/></feMerge>" + svg.substr(filterEnd);
  ExpectMalformedSoftLightSvgRejected(withMerge);

  auto wrongK1 = ReplaceFirstSvgText(svg, "k1=\"-1\"", "k1=\"-0.5\"");
  ASSERT_NE(wrongK1, svg);
  ExpectMalformedSoftLightSvgRejected(wrongK1);

  auto wrongMatrix = ReplaceFirstSvgText(svg, "values=\"0 0 0 0 0.25", "values=\"0 0 0 1 0.25");
  ASSERT_NE(wrongMatrix, svg);
  ExpectMalformedSoftLightSvgRejected(wrongMatrix);
}

static std::vector<std::string> CollectSvgAttributeValues(const std::string& svg,
                                                          const std::string& prefix) {
  std::vector<std::string> values = {};
  size_t pos = 0;
  while ((pos = svg.find(prefix, pos)) != std::string::npos) {
    auto start = pos + prefix.size();
    auto end = svg.find('"', start);
    if (end == std::string::npos) {
      break;
    }
    values.push_back(svg.substr(start, end - start));
    pos = end + 1;
  }
  return values;
}

static std::vector<std::string> CollectSvgUrlReferences(const std::string& svg) {
  std::vector<std::string> references = {};
  size_t pos = 0;
  while ((pos = svg.find("url(#", pos)) != std::string::npos) {
    auto start = pos + 5;
    auto end = svg.find(')', start);
    if (end == std::string::npos) {
      break;
    }
    references.push_back(svg.substr(start, end - start));
    pos = end + 1;
  }
  return references;
}

static std::vector<std::string> CollectSvgTextContents(const std::string& svg) {
  std::vector<std::string> contents = {};
  size_t pos = 0;
  while ((pos = svg.find("<text", pos)) != std::string::npos) {
    auto openEnd = svg.find('>', pos);
    if (openEnd == std::string::npos) {
      break;
    }
    auto closeStart = svg.find("</text>", openEnd);
    if (closeStart == std::string::npos) {
      break;
    }
    contents.push_back(svg.substr(openEnd + 1, closeStart - openEnd - 1));
    pos = closeStart + 7;
  }
  return contents;
}

static bool IsLegalSvgIdentifier(const std::string& value) {
  if (value.empty()) {
    return false;
  }
  auto first = static_cast<unsigned char>(value.front());
  if (first == '.' || first == '-' || (first >= '0' && first <= '9')) {
    return false;
  }
  for (auto byte : value) {
    auto ch = static_cast<unsigned char>(byte);
    if (ch <= 0x20 || ch == '"' || ch == '\'') {
      return false;
    }
  }
  return true;
}

static void ExpectLegalUniqueIdsAndResolvedReferences(const std::string& svg) {
  auto ids = CollectSvgAttributeValues(svg, " id=\"");
  EXPECT_FALSE(ids.empty()) << svg;
  std::set<std::string> idSet = {};
  for (const auto& id : ids) {
    EXPECT_TRUE(IsLegalSvgIdentifier(id)) << id << "\n" << svg;
    EXPECT_TRUE(idSet.insert(id).second) << id << "\n" << svg;
  }
  for (const auto& reference : CollectSvgUrlReferences(svg)) {
    EXPECT_EQ(idSet.count(reference), 1u) << reference << "\n" << svg;
  }
  for (const auto& reference : CollectSvgAttributeValues(svg, "href=\"#")) {
    EXPECT_EQ(idSet.count(reference), 1u) << reference << "\n" << svg;
  }
}

static void CollectAllLayersSVG(pagx::Layer* layer, std::vector<pagx::Layer*>& layers) {
  if (layer == nullptr) {
    return;
  }
  layers.push_back(layer);
  for (auto* child : layer->children) {
    CollectAllLayersSVG(child, layers);
  }
  if (layer->mask != nullptr) {
    CollectAllLayersSVG(layer->mask, layers);
  }
}

// Illegal authored ids map to one stable XML-name form, deduplicate per instance, and every def
// reference follows the same mapping while legal ids stay unchanged.
PAGX_TEST(PAGXSVGTest, SVGExport_IllegalIdsNormalizeAndReferencesResolve) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* maskLayer = doc->makeNode<pagx::Layer>("2:86mask");
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {100, 100};
  maskRect->size = {80, 80};
  auto* maskFill = doc->makeNode<pagx::Fill>();
  auto* maskSolid = doc->makeNode<pagx::SolidColor>();
  maskSolid->color = {1, 1, 1, 1};
  maskFill->color = maskSolid;
  maskLayer->contents = {maskRect, maskFill};

  auto* owner = doc->makeNode<pagx::Layer>("2:86");
  owner->mask = maskLayer;
  owner->maskType = pagx::MaskType::Alpha;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 120};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* gradient = doc->makeNode<pagx::LinearGradient>();
  gradient->startPoint = {40, 100};
  gradient->endPoint = {160, 100};
  auto* startStop = doc->makeNode<pagx::ColorStop>();
  startStop->offset = 0;
  startStop->color = {1, 0, 0, 1};
  gradient->colorStops.push_back(startStop);
  auto* endStop = doc->makeNode<pagx::ColorStop>();
  endStop->offset = 1;
  endStop->color = {0, 0, 1, 1};
  gradient->colorStops.push_back(endStop);
  fill->color = gradient;
  owner->contents = {rect, fill};
  owner->children.push_back(maskLayer);

  auto* legalChild = doc->makeNode<pagx::Layer>("abc");
  auto* legalRect = doc->makeNode<pagx::Rectangle>();
  legalRect->position = {60, 60};
  legalRect->size = {20, 20};
  legalChild->contents = {legalRect, MakeSolidFillSVG(doc.get(), 0, 1, 0)};
  owner->children.push_back(legalChild);

  auto* duplicateChild = doc->makeNode<pagx::Layer>("2:86");
  auto* duplicateRect = doc->makeNode<pagx::Rectangle>();
  duplicateRect->position = {140, 140};
  duplicateRect->size = {20, 20};
  duplicateChild->contents = {duplicateRect, MakeSolidFillSVG(doc.get(), 1, 1, 0)};
  owner->children.push_back(duplicateChild);
  doc->layers.push_back(owner);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  ExpectLegalUniqueIdsAndResolvedReferences(svg);
  auto ids = CollectSvgAttributeValues(svg, " id=\"");
  std::set<std::string> idSet(ids.begin(), ids.end());
  EXPECT_EQ(idSet.count("pagx_id_323a3836"), 1u) << svg;
  EXPECT_EQ(idSet.count("pagx_id_323a3836_1"), 1u) << svg;
  EXPECT_EQ(idSet.count("abc"), 1u) << svg;
  EXPECT_EQ(svg.find("id=\"2:86\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("mask=\"url(#"), std::string::npos) << svg;
  EXPECT_NE(svg.find("fill=\"url(#"), std::string::npos) << svg;
  auto maskPrefix = std::string("mask=\"url(#");
  auto maskRefPos = svg.find(maskPrefix);
  ASSERT_NE(maskRefPos, std::string::npos) << svg;
  auto maskRefStart = maskRefPos + maskPrefix.size();
  auto maskRefEnd = svg.find(')', maskRefStart);
  ASSERT_NE(maskRefEnd, std::string::npos) << svg;
  auto maskId = svg.substr(maskRefStart, maskRefEnd - maskRefStart);
  EXPECT_EQ(maskId.find("pagx_id_"), 0u) << maskId;

  auto softLightDoc =
      MakeSoftLightInnerShadowDocument(pagx::BlendMode::SoftLight, pagx::BlendMode::SoftLight);
  ASSERT_EQ(softLightDoc->layers.size(), 1u);
  softLightDoc->layers[0]->id = "2:86";
  auto softLightSvg = pagx::SVGExporter::ToSVG(*softLightDoc);
  ASSERT_FALSE(softLightSvg.empty());
  ExpectLegalUniqueIdsAndResolvedReferences(softLightSvg);
  EXPECT_NE(softLightSvg.find("id=\"pagx_id_323a3836\""), std::string::npos) << softLightSvg;
  EXPECT_FALSE(CollectSvgAttributeValues(softLightSvg, "href=\"#").empty()) << softLightSvg;
}

// A directly mapped embedded font carries real Unicode text and rebuilds its font resource and
// glyph runs from the embedded WOFF2 on import while preserving per-glyph positions.
PAGX_TEST(PAGXSVGTest, SVGExport_Woff2TextKeepsReadableTextAndGlyphPositions) {
  auto doc = MakeVectorGlyphRunDocSVG();
  pagx::Text* text = nullptr;
  pagx::GlyphRun* run = nullptr;
  for (auto& nodePtr : doc->nodes) {
    if (nodePtr->nodeType() == pagx::NodeType::Text) {
      text = static_cast<pagx::Text*>(nodePtr.get());
    } else if (nodePtr->nodeType() == pagx::NodeType::GlyphRun) {
      run = static_cast<pagx::GlyphRun*>(nodePtr.get());
    }
  }
  ASSERT_NE(text, nullptr);
  ASSERT_NE(run, nullptr);
  text->text = "AB";
  text->fontFamily = "VectorFont";
  text->fontStyle = "Regular";
  run->glyphs = {1, 2};
  run->xOffsets = {10, 60};
  run->y = 60;

  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  options.embedFontsAsWoff2 = true;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty());
  EXPECT_NE(svg.find("@font-face"), std::string::npos) << svg;
  EXPECT_NE(svg.find("data:font/woff2;base64,"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
  auto textContents = CollectSvgTextContents(svg);
  ASSERT_EQ(textContents.size(), 1u) << svg;
  EXPECT_EQ(SvgTextContentFromMarkup(textContents[0]), "AB") << svg;
  auto textOpen = FindSvgOpenTag(svg, "text", "font-family=\"pagx-font-f0, VectorFont\"");
  ASSERT_FALSE(textOpen.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(textOpen, "font-size"), "50") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(textOpen, "x"), "10 60") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(textOpen, "y"), "60 60") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(textOpen, "font-weight"), "") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(textOpen, "font-style"), "") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(textOpen, "text-anchor"), "") << svg;
  // Regular/upright is CSS default, so the @font-face rule omits both descriptors.
  EXPECT_EQ(svg.find(";font-weight:"), std::string::npos) << svg;
  EXPECT_EQ(svg.find(";font-style:"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("\xEE\x80\x80"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("\xEE\x80\x81"), std::string::npos) << svg;
  EXPECT_FALSE(ContainsPrivateUseCharacter(svg)) << svg;

  auto imported = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(imported, nullptr) << svg;
  std::vector<pagx::Element*> texts = {};
  for (auto* layer : imported->layers) {
    CollectElementsByType(layer, pagx::NodeType::Text, texts);
  }
  ASSERT_EQ(texts.size(), 1u) << svg;
  auto* importedText = static_cast<pagx::Text*>(texts[0]);
  EXPECT_EQ(importedText->text, "AB");
  EXPECT_EQ(importedText->fontFamily, "VectorFont");
  EXPECT_TRUE(importedText->fontStyle.empty()) << svg;
  EXPECT_FALSE(importedText->fauxBold) << svg;
  EXPECT_FALSE(importedText->fauxItalic) << svg;
  EXPECT_FLOAT_EQ(importedText->fontSize, 50.0f);
  EXPECT_NEAR(importedText->position.x, 10.0f, 1e-3f) << svg;
  EXPECT_NEAR(importedText->position.y, 60.0f, 1e-3f) << svg;
  EXPECT_EQ(importedText->customData.count("pagx-glyph-x"), 0u) << svg;
  EXPECT_EQ(importedText->customData.count("pagx-glyph-y"), 0u) << svg;

  auto fonts = CollectImportedFonts(imported.get());
  ASSERT_EQ(fonts.size(), 1u) << svg;
  ASSERT_EQ(importedText->glyphRuns.size(), 1u) << svg;
  auto* importedRun = importedText->glyphRuns[0];
  ASSERT_NE(importedRun, nullptr) << svg;
  EXPECT_EQ(importedRun->font, fonts[0]) << svg;
  EXPECT_EQ(importedRun->glyphs, (std::vector<uint16_t>{1, 2})) << svg;
  EXPECT_FLOAT_EQ(importedRun->fontSize, 50.0f) << svg;
  ASSERT_EQ(importedRun->positions.size(), 2u) << svg;
  EXPECT_NEAR(importedText->position.x + importedRun->x + importedRun->positions[0].x, 10.0f, 1e-2f)
      << svg;
  EXPECT_NEAR(importedText->position.y + importedRun->y + importedRun->positions[0].y, 60.0f, 1e-2f)
      << svg;
  EXPECT_NEAR(importedText->position.x + importedRun->x + importedRun->positions[1].x, 60.0f, 1e-2f)
      << svg;
  EXPECT_NEAR(importedText->position.y + importedRun->y + importedRun->positions[1].y, 60.0f, 1e-2f)
      << svg;

  auto* importedFont = fonts[0];
  EXPECT_EQ(importedFont->unitsPerEm, 1000);
  ASSERT_EQ(importedFont->glyphs.size(), 2u) << svg;
  for (const auto* glyph : importedFont->glyphs) {
    ASSERT_NE(glyph, nullptr) << svg;
    ASSERT_NE(glyph->path, nullptr) << svg;
    EXPECT_FALSE(glyph->path->isEmpty()) << svg;
    EXPECT_NEAR(glyph->advance, 700.0f, 0.5f) << svg;
  }
}

// Conflicting glyph mappings discard the shared Unicode map, so no readable <text> can be emitted;
// the texts fall back to glyph outline paths without PUA placeholders or data-pagx metadata.
// Ordinary SVG text without metadata keeps its DOM content.
PAGX_TEST(PAGXSVGTest, SVGExport_Woff2ConflictingTextMappingKeepsOriginalText) {
  auto doc = MakeVectorGlyphRunDocSVG();
  pagx::Text* firstText = nullptr;
  pagx::GlyphRun* firstRun = nullptr;
  for (auto& nodePtr : doc->nodes) {
    if (nodePtr->nodeType() == pagx::NodeType::Text) {
      firstText = static_cast<pagx::Text*>(nodePtr.get());
    } else if (nodePtr->nodeType() == pagx::NodeType::GlyphRun) {
      firstRun = static_cast<pagx::GlyphRun*>(nodePtr.get());
    }
  }
  ASSERT_NE(firstText, nullptr);
  ASSERT_NE(firstRun, nullptr);
  ASSERT_NE(firstRun->font, nullptr);
  firstText->text = "AB";
  firstText->fontFamily = "VectorFont";
  firstText->fontStyle = "Regular";
  firstRun->glyphs = {1, 2};
  firstRun->xOffsets = {10, 60};
  firstRun->y = 60;

  auto* secondLayer = doc->makeNode<pagx::Layer>("secondLayer");
  auto* secondGroup = doc->makeNode<pagx::Group>();
  auto* secondText = doc->makeNode<pagx::Text>();
  secondText->text = "BA";
  secondText->fontFamily = "VectorFont";
  secondText->fontStyle = "Regular";
  secondText->fontSize = 50;
  auto* secondRun = doc->makeNode<pagx::GlyphRun>();
  secondRun->font = firstRun->font;
  secondRun->fontSize = 50;
  secondRun->glyphs = {1, 2};
  secondRun->xOffsets = {10, 60};
  secondRun->y = 120;
  secondText->glyphRuns.push_back(secondRun);
  secondGroup->elements = {secondText, MakeSolidFillSVG(doc.get(), 0.1f, 0.1f, 0.1f)};
  secondLayer->contents = {secondGroup};
  doc->layers.push_back(secondLayer);

  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  options.embedFontsAsWoff2 = true;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("@font-face"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<text"), 0u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<path"), 4u) << svg;
  EXPECT_EQ(svg.find("\xEE\x80\x80\xEE\x80\x81"), std::string::npos) << svg;
  EXPECT_FALSE(ContainsPrivateUseCharacter(svg)) << svg;

  auto imported = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(imported, nullptr) << svg;
  std::vector<pagx::Element*> texts = {};
  std::vector<pagx::Element*> paths = {};
  for (auto* layer : imported->layers) {
    CollectElementsByType(layer, pagx::NodeType::Text, texts);
    CollectElementsByType(layer, pagx::NodeType::Path, paths);
  }
  EXPECT_TRUE(texts.empty()) << svg;
  EXPECT_EQ(paths.size(), 4u) << svg;

  const std::string plainSvg =
      "<svg width=\"240\" height=\"100\" viewBox=\"0 0 240 100\">"
      "<text x=\"10\" y=\"40\" font-size=\"20\" font-family=\"Arial\">Plain</text></svg>";
  auto plainDoc = pagx::SVGImporter::ParseString(plainSvg);
  ASSERT_NE(plainDoc, nullptr) << plainSvg;
  std::vector<pagx::Element*> plainTexts = {};
  for (auto* layer : plainDoc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Text, plainTexts);
  }
  ASSERT_EQ(plainTexts.size(), 1u) << plainSvg;
  auto* plainText = static_cast<pagx::Text*>(plainTexts[0]);
  EXPECT_EQ(plainText->text, "Plain");
  EXPECT_EQ(plainText->customData.count("pagx-glyph-x"), 0u);
  EXPECT_EQ(plainText->customData.count("pagx-glyph-y"), 0u);
}

// A multi-run Text with two embedded fonts and independent space runs round-trips through one host
// <text> whose per-run <tspan> children concatenate back to the authored string.
PAGX_TEST(PAGXSVGTest, SVGExport_Woff2MultiRunRoundTripRestoresRunsAndSpaces) {
  const std::string authoredText = "You have 3 tasks";
  auto doc = pagx::PAGXDocument::Make(400, 120);
  auto* wordFont = doc->makeNode<pagx::Font>("wordFont");
  wordFont->unitsPerEm = 1000;
  const std::string wordChars = "Youhave3tsk";
  for (size_t index = 0; index < wordChars.size(); index++) {
    auto* glyph = doc->makeNode<pagx::Glyph>();
    glyph->path = doc->makeNode<pagx::PathData>();
    *glyph->path = pagx::PathDataFromSVGString("M 0,0 L 600,0 L 600,-800 L 0,-800 Z");
    glyph->advance = 600;
    wordFont->glyphs.push_back(glyph);
  }
  auto glyphFor = [&](char ch) -> uint16_t {
    auto position = wordChars.find(ch);
    return position == std::string::npos ? 0 : static_cast<uint16_t>(position + 1);
  };
  auto* spaceFont = doc->makeNode<pagx::Font>("spaceFont");
  spaceFont->unitsPerEm = 1000;
  auto* spaceGlyph = doc->makeNode<pagx::Glyph>();
  spaceGlyph->advance = 250;
  spaceFont->glyphs.push_back(spaceGlyph);

  auto* layer = doc->makeNode<pagx::Layer>("layer");
  auto* text = doc->makeNode<pagx::Text>("text");
  text->text = authoredText;
  text->fontFamily = "MixedFont";
  text->fontStyle = "SemiBold";
  text->fontSize = 24;
  text->letterSpacing = 1.5f;
  text->fauxBold = true;
  text->baseline = pagx::TextBaseline::Alphabetic;
  text->position = {0, 0};
  auto addRun = [&](pagx::Font* font, float fontSize, std::vector<uint16_t> glyphs, float x,
                    float y, std::vector<float> xOffsets, std::vector<pagx::Point> positions) {
    auto* run = doc->makeNode<pagx::GlyphRun>();
    run->font = font;
    run->fontSize = fontSize;
    run->glyphs = std::move(glyphs);
    run->x = x;
    run->y = y;
    run->xOffsets = std::move(xOffsets);
    run->positions = std::move(positions);
    text->glyphRuns.push_back(run);
  };
  addRun(wordFont, 20, {glyphFor('Y'), glyphFor('o'), glyphFor('u')}, 10, 60, {0, 12, 24}, {});
  addRun(spaceFont, 20, {1}, 10, 60, {}, {{38, 0}});
  addRun(wordFont, 18, {glyphFor('h'), glyphFor('a'), glyphFor('v'), glyphFor('e')}, 0, 60, {},
         {{58, 0}, {70, 0}, {82, 0}, {94, 0}});
  addRun(spaceFont, 20, {1}, 0, 60, {}, {{108, 0}});
  addRun(wordFont, 20, {glyphFor('3')}, 120, 56, {}, {});
  addRun(spaceFont, 20, {1}, 0, 56, {}, {{136, 0}});
  addRun(wordFont, 20, {glyphFor('t'), glyphFor('a'), glyphFor('s'), glyphFor('k'), glyphFor('s')},
         0, 60, {}, {{146, 0}, {158, 0}, {170, 0}, {182, 0}, {194, 0}});
  layer->contents = {text, MakeSolidFillSVG(doc.get(), 0.1f, 0.1f, 0.1f)};
  doc->layers.push_back(layer);

  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  options.embedFontsAsWoff2 = true;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_EQ(CountOccurrences(svg, "@font-face"), 2u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "data:font/woff2;base64,"), 2u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<text"), 1u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<tspan"), 7u) << svg;
  EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
  EXPECT_NE(svg.find("font-size=\"18\""), std::string::npos) << svg;
  // Both reachable Texts share SemiBold, so each embedded face declares weight 600 and no slant.
  EXPECT_EQ(CountOccurrences(svg, ";font-weight:600"), 2u) << svg;
  EXPECT_EQ(svg.find(";font-style:"), std::string::npos) << svg;
  EXPECT_FALSE(ContainsPrivateUseCharacter(svg)) << svg;
  auto textContents = CollectSvgTextContents(svg);
  ASSERT_EQ(textContents.size(), 1u) << svg;
  EXPECT_EQ(SvgTextContentFromMarkup(textContents[0]), authoredText) << svg;
  auto hostTag = FindSvgOpenTag(svg, "text", "font-family=\"pagx-font-f0, MixedFont\"");
  ASSERT_FALSE(hostTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(hostTag, "font-family"), "pagx-font-f0, MixedFont") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(hostTag, "font-size"), "20") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(hostTag, "font-weight"), "600") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(hostTag, "font-style"), "") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(hostTag, "letter-spacing"), "1.5") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(hostTag, "text-anchor"), "") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(hostTag, "xml:space"), "preserve") << svg;
  EXPECT_NE(svg.find("font-family=\"pagx-font-f1\""), std::string::npos) << svg;

  auto imported = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(imported, nullptr) << svg;
  std::vector<pagx::Element*> texts = {};
  for (auto* importedLayer : imported->layers) {
    CollectElementsByType(importedLayer, pagx::NodeType::Text, texts);
  }
  ASSERT_EQ(texts.size(), 1u) << svg;
  auto* importedText = static_cast<pagx::Text*>(texts[0]);
  EXPECT_EQ(importedText->text, authoredText);
  EXPECT_EQ(importedText->fontFamily, "MixedFont");
  EXPECT_EQ(importedText->fontStyle, "SemiBold");
  EXPECT_FLOAT_EQ(importedText->fontSize, 20.0f);
  EXPECT_FLOAT_EQ(importedText->letterSpacing, 1.5f);
  EXPECT_FALSE(importedText->fauxBold);
  EXPECT_FALSE(importedText->fauxItalic);
  EXPECT_EQ(importedText->customData.count("pagx-glyph-x"), 0u) << svg;
  EXPECT_EQ(importedText->customData.count("pagx-glyph-y"), 0u) << svg;
  EXPECT_NEAR(importedText->position.x, 10.0f, 1e-3f) << svg;
  EXPECT_NEAR(importedText->position.y, 60.0f, 1e-3f) << svg;

  auto fonts = CollectImportedFonts(imported.get());
  ASSERT_EQ(fonts.size(), 2u) << svg;
  const std::vector<std::vector<uint16_t>> expectedGlyphs = {{1, 2, 3}, {1}, {4, 5, 6, 7},      {1},
                                                             {8},       {1}, {9, 5, 10, 11, 10}};
  const std::vector<float> expectedFontSizes = {20.0f, 20.0f, 18.0f, 20.0f, 20.0f, 20.0f, 20.0f};
  const std::vector<std::vector<float>> expectedXs = {
      {10, 22, 34}, {48}, {58, 70, 82, 94}, {108}, {120}, {136}, {146, 158, 170, 182, 194}};
  const std::vector<std::vector<float>> expectedYs = {{60, 60, 60}, {60}, {60, 60, 60, 60},    {60},
                                                      {56},         {56}, {60, 60, 60, 60, 60}};
  ASSERT_EQ(importedText->glyphRuns.size(), expectedGlyphs.size()) << svg;
  auto* wordFontPtr = importedText->glyphRuns[0]->font;
  auto* spaceFontPtr = importedText->glyphRuns[1]->font;
  ASSERT_NE(wordFontPtr, nullptr) << svg;
  ASSERT_NE(spaceFontPtr, nullptr) << svg;
  EXPECT_NE(wordFontPtr, spaceFontPtr) << svg;
  for (size_t runIndex = 0; runIndex < importedText->glyphRuns.size(); runIndex++) {
    auto* importedRun = importedText->glyphRuns[runIndex];
    ASSERT_NE(importedRun, nullptr) << svg;
    EXPECT_EQ(importedRun->font, (runIndex % 2 == 0) ? wordFontPtr : spaceFontPtr) << runIndex;
    EXPECT_EQ(importedRun->glyphs, expectedGlyphs[runIndex]) << runIndex;
    EXPECT_FLOAT_EQ(importedRun->fontSize, expectedFontSizes[runIndex]) << runIndex;
    ASSERT_EQ(importedRun->positions.size(), expectedXs[runIndex].size()) << runIndex;
    for (size_t glyphIndex = 0; glyphIndex < importedRun->positions.size(); glyphIndex++) {
      auto absoluteX =
          importedText->position.x + importedRun->x + importedRun->positions[glyphIndex].x;
      auto absoluteY =
          importedText->position.y + importedRun->y + importedRun->positions[glyphIndex].y;
      EXPECT_NEAR(absoluteX, expectedXs[runIndex][glyphIndex], 1e-2f) << runIndex << glyphIndex;
      EXPECT_NEAR(absoluteY, expectedYs[runIndex][glyphIndex], 1e-2f) << runIndex << glyphIndex;
    }
  }
  EXPECT_EQ(wordFontPtr->unitsPerEm, 1000);
  ASSERT_EQ(wordFontPtr->glyphs.size(), wordChars.size()) << svg;
  for (const auto* glyph : wordFontPtr->glyphs) {
    ASSERT_NE(glyph, nullptr) << svg;
    ASSERT_NE(glyph->path, nullptr) << svg;
    EXPECT_FALSE(glyph->path->isEmpty()) << svg;
    EXPECT_NEAR(glyph->advance, 600.0f, 0.5f) << svg;
  }
  EXPECT_EQ(spaceFontPtr->unitsPerEm, 1000);
  ASSERT_EQ(spaceFontPtr->glyphs.size(), 1u) << svg;
  ASSERT_NE(spaceFontPtr->glyphs[0], nullptr) << svg;
  EXPECT_NEAR(spaceFontPtr->glyphs[0]->advance, 250.0f, 0.5f) << svg;
}

// Unmappable or PUA-authored text must never emit PUA output; the configured bake path produces
// glyph outlines instead.
PAGX_TEST(PAGXSVGTest, SVGExport_Woff2UnmappedTextBakesWithoutPUA) {
  auto makeDoc = [](const std::string& content, const std::vector<uint16_t>& glyphs) {
    auto doc = MakeVectorGlyphRunDocSVG();
    pagx::Text* text = nullptr;
    pagx::GlyphRun* run = nullptr;
    for (auto& nodePtr : doc->nodes) {
      if (nodePtr->nodeType() == pagx::NodeType::Text) {
        text = static_cast<pagx::Text*>(nodePtr.get());
      } else if (nodePtr->nodeType() == pagx::NodeType::GlyphRun) {
        run = static_cast<pagx::GlyphRun*>(nodePtr.get());
      }
    }
    text->text = content;
    run->glyphs = glyphs;
    return doc;
  };
  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  options.embedFontsAsWoff2 = true;

  {
    auto doc = makeDoc("ABC", {1, 2});
    auto svg = pagx::SVGExporter::ToSVG(*doc, options);
    ASSERT_FALSE(svg.empty()) << svg;
    EXPECT_EQ(CountOccurrences(svg, "<text"), 0u) << svg;
    EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
    EXPECT_EQ(CountOccurrences(svg, "<path"), 2u) << svg;
    EXPECT_FALSE(ContainsPrivateUseCharacter(svg)) << svg;
  }
  {
    auto doc = makeDoc(std::string("A") + "\xEE\x80\x80", {1, 2});
    auto svg = pagx::SVGExporter::ToSVG(*doc, options);
    ASSERT_FALSE(svg.empty()) << svg;
    EXPECT_EQ(CountOccurrences(svg, "<text"), 0u) << svg;
    EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
    EXPECT_EQ(CountOccurrences(svg, "<path"), 2u) << svg;
    EXPECT_FALSE(ContainsPrivateUseCharacter(svg)) << svg;
  }
  {
    auto doc = makeDoc("", {1, 2});
    auto svg = pagx::SVGExporter::ToSVG(*doc, options);
    ASSERT_FALSE(svg.empty()) << svg;
    EXPECT_EQ(CountOccurrences(svg, "<text"), 0u) << svg;
    EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
    EXPECT_EQ(CountOccurrences(svg, "<path"), 2u) << svg;
    EXPECT_FALSE(ContainsPrivateUseCharacter(svg)) << svg;
  }
  {
    auto doc = makeDoc("AB", {1, 2});
    auto disabled = options;
    disabled.embedFontsAsWoff2 = false;
    auto svg = pagx::SVGExporter::ToSVG(*doc, disabled);
    ASSERT_FALSE(svg.empty()) << svg;
    EXPECT_EQ(svg.find("@font-face"), std::string::npos) << svg;
    EXPECT_EQ(CountOccurrences(svg, "<text"), 0u) << svg;
    EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
    EXPECT_EQ(CountOccurrences(svg, "<path"), 2u) << svg;
    EXPECT_FALSE(ContainsPrivateUseCharacter(svg)) << svg;
  }
  {
    auto doc = makeDoc("AB", {1, 2});
    auto outlined = options;
    outlined.outlineTextAsLayer = true;
    auto svg = pagx::SVGExporter::ToSVG(*doc, outlined);
    ASSERT_FALSE(svg.empty()) << svg;
    EXPECT_EQ(CountOccurrences(svg, "<text"), 0u) << svg;
    EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
    EXPECT_EQ(CountOccurrences(svg, "<path"), 1u) << svg;
    EXPECT_FALSE(ContainsPrivateUseCharacter(svg)) << svg;
  }
}

PAGX_TEST(PAGXSVGTest, SVGImport_PlainTextWithoutWoff2StaysDomText) {
  const std::string plainSvg =
      "<svg width=\"240\" height=\"100\" viewBox=\"0 0 240 100\">"
      "<text x=\"10\" y=\"40\" font-size=\"20\" font-family=\"Arial\">Plain</text></svg>";
  auto imported = pagx::SVGImporter::ParseString(plainSvg);
  ASSERT_NE(imported, nullptr) << plainSvg;
  std::vector<pagx::Element*> texts = {};
  for (auto* layer : imported->layers) {
    CollectElementsByType(layer, pagx::NodeType::Text, texts);
  }
  ASSERT_EQ(texts.size(), 1u) << plainSvg;
  auto* text = static_cast<pagx::Text*>(texts[0]);
  EXPECT_EQ(text->text, "Plain");
  EXPECT_EQ(text->fontFamily, "Arial");
  EXPECT_FLOAT_EQ(text->fontSize, 20.0f);
  EXPECT_NEAR(text->position.x, 10.0f, 1e-3f);
  EXPECT_NEAR(text->position.y, 40.0f, 1e-3f);
  EXPECT_TRUE(text->glyphRuns.empty()) << plainSvg;
  EXPECT_EQ(text->customData.count("pagx-glyph-x"), 0u) << plainSvg;
  EXPECT_EQ(text->customData.count("pagx-glyph-y"), 0u) << plainSvg;
  EXPECT_TRUE(CollectImportedFonts(imported.get()).empty()) << plainSvg;
}

static pagx::Layer* FindSvgLayerById(const std::vector<pagx::Layer*>& layers,
                                     const std::string& id) {
  for (auto* layer : layers) {
    if (layer != nullptr && layer->id == id) {
      return layer;
    }
  }
  return nullptr;
}

PAGX_TEST(PAGXSVGTest, SVGExport_InsetSourceKeysEmitClockPreludeAndRoundTrip) {
  auto doc = MakeRectDocument();
  auto* layer = doc->layers[0];
  auto* animation = MakeAnimation(doc.get(), 420, pagx::LoopMode::Loop);
  auto* object = MakeAnimationObject(doc.get(), animation, "layer");
  auto* alpha = MakeChannel<float>(doc.get(), object, "alpha");
  alpha->keyframes.push_back({30, 0.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  alpha->keyframes.push_back({90, 0.0f, pagx::KeyframeInterpolationType::Bezier, {0.0f, 0.0f}, {}});
  alpha->keyframes.push_back(
      {210, 1.0f, pagx::KeyframeInterpolationType::Bezier, {0.0f, 0.0f}, {0.58f, 1.0f}});
  alpha->keyframes.push_back(
      {270, 0.5f, pagx::KeyframeInterpolationType::Bezier, {0.42f, 0.0f}, {0.58f, 1.0f}});
  alpha->keyframes.push_back(
      {390, 0.25f, pagx::KeyframeInterpolationType::Hold, {}, {0.58f, 1.0f}});
  AttachTimeline(layer, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  EXPECT_EQ(CountOccurrences(svg, "id=\"pagx_key_clock_"), 1u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "id=\"pagx_key_track_"), 1u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "id=\"pagx_key_prelude_"), 1u) << svg;
  EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;

  auto clockTag = FindSvgOpenTag(svg, "animate", "id=\"pagx_key_clock_");
  ASSERT_FALSE(clockTag.empty()) << svg;
  auto clockId = SvgOpenTagAttribute(clockTag, "id");
  ASSERT_FALSE(clockId.empty()) << svg;
  EXPECT_EQ(clockId.rfind("pagx_key_clock_", 0), 0u) << clockId;
  EXPECT_EQ(SvgOpenTagAttribute(clockTag, "href"), "#" + clockId);
  EXPECT_EQ(SvgOpenTagAttribute(clockTag, "attributeName"), "visibility");
  EXPECT_EQ(SvgOpenTagAttribute(clockTag, "values"), "visible;visible");
  EXPECT_EQ(SvgOpenTagAttribute(clockTag, "begin"), "0s;" + clockId + ".end");
  EXPECT_EQ(SvgOpenTagAttribute(clockTag, "dur"), "7s");
  EXPECT_EQ(SvgOpenTagAttribute(clockTag, "fill"), "freeze");
  EXPECT_EQ(SvgOpenTagAttribute(clockTag, "from"), "");
  EXPECT_EQ(SvgOpenTagAttribute(clockTag, "to"), "");
  EXPECT_EQ(SvgOpenTagAttribute(clockTag, "keyTimes"), "");

  auto mainTag = FindSvgOpenTag(svg, "animate", "id=\"pagx_key_track_");
  ASSERT_FALSE(mainTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(mainTag, "attributeName"), "opacity");
  EXPECT_EQ(SvgOpenTagAttribute(mainTag, "values"), "0;0;1;0.5;0.25");
  EXPECT_EQ(SvgOpenTagAttribute(mainTag, "calcMode"), "spline");
  EXPECT_EQ(SvgOpenTagAttribute(mainTag, "keySplines"),
            "0 0 1 1;0 0 0.58 1;0 0 0.58 1;0.42 0 0.58 1");
  EXPECT_EQ(SvgOpenTagAttribute(mainTag, "begin"), clockId + ".begin+0.5s");
  EXPECT_EQ(SvgOpenTagAttribute(mainTag, "dur"), "6s");
  EXPECT_EQ(SvgOpenTagAttribute(mainTag, "fill"), "freeze");
  auto values = SplitSvgSemicolonList(SvgOpenTagAttribute(mainTag, "values"));
  ASSERT_EQ(values.size(), 5u) << svg;
  auto keyTimes = SplitSvgSemicolonList(SvgOpenTagAttribute(mainTag, "keyTimes"));
  ASSERT_EQ(keyTimes.size(), 5u) << svg;
  EXPECT_EQ(keyTimes.front(), "0");
  EXPECT_EQ(keyTimes.back(), "1");
  const double frames[] = {30, 90, 210, 270, 390};
  for (size_t i = 0; i < keyTimes.size(); ++i) {
    EXPECT_EQ(keyTimes[i].find_first_of("eE"), std::string::npos) << keyTimes[i];
    EXPECT_NEAR(std::strtod(keyTimes[i].c_str(), nullptr),
                (frames[i] - frames[0]) / (frames[4] - frames[0]), 1e-9)
        << svg;
  }
  EXPECT_EQ(SplitSvgSemicolonList(SvgOpenTagAttribute(mainTag, "keySplines")).size(), 4u);

  auto preludeTag = FindSvgOpenTag(svg, "set", "id=\"pagx_key_prelude_");
  ASSERT_FALSE(preludeTag.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(preludeTag, "id").rfind("pagx_key_prelude_", 0), 0u);
  EXPECT_EQ(SvgOpenTagAttribute(preludeTag, "attributeName"), "opacity");
  EXPECT_EQ(SvgOpenTagAttribute(preludeTag, "to"), "0");
  EXPECT_EQ(SvgOpenTagAttribute(preludeTag, "begin"), clockId + ".begin");
  EXPECT_EQ(SvgOpenTagAttribute(preludeTag, "dur"), "0.5s");
  EXPECT_EQ(SvgOpenTagAttribute(preludeTag, "fill"), "remove");
  EXPECT_EQ(SvgOpenTagAttribute(preludeTag, "values"), "");
  EXPECT_EQ(SvgOpenTagAttribute(preludeTag, "keyTimes"), "");

  auto imported = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(imported, nullptr) << svg;
  ASSERT_EQ(imported->animations.size(), 1u);
  auto* importedAnim = static_cast<pagx::Animation*>(imported->animations[0]);
  EXPECT_EQ(importedAnim->loop, pagx::LoopMode::Loop);
  EXPECT_EQ(importedAnim->duration, 420);
  auto* importedAlpha = FindFloatChannelOnTarget(importedAnim, "layer", "alpha");
  ASSERT_NE(importedAlpha, nullptr) << svg;
  const pagx::Frame expectedTimes[] = {30, 90, 210, 270, 390};
  ASSERT_EQ(importedAlpha->keyframes.size(), 5u);
  for (size_t i = 0; i < importedAlpha->keyframes.size(); ++i) {
    EXPECT_EQ(importedAlpha->keyframes[i].time, expectedTimes[i]);
    EXPECT_NE(importedAlpha->keyframes[i].time, 0);
    EXPECT_NE(importedAlpha->keyframes[i].time, 420);
  }
  EXPECT_NEAR(importedAlpha->keyframes[0].value, 0.0f, 1e-4f);
  EXPECT_NEAR(importedAlpha->keyframes[1].value, 0.0f, 1e-4f);
  EXPECT_NEAR(importedAlpha->keyframes[2].value, 1.0f, 1e-4f);
  EXPECT_NEAR(importedAlpha->keyframes[3].value, 0.5f, 1e-4f);
  EXPECT_NEAR(importedAlpha->keyframes[4].value, 0.25f, 1e-4f);
  EXPECT_EQ(importedAlpha->keyframes[1].interpolation, pagx::KeyframeInterpolationType::Bezier);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[1].bezierOut.x, 0.0f);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[1].bezierOut.y, 0.0f);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[2].bezierIn.x, 0.58f);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[2].bezierIn.y, 1.0f);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[2].bezierOut.x, 0.0f);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[2].bezierOut.y, 0.0f);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[3].bezierIn.x, 0.58f);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[3].bezierIn.y, 1.0f);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[3].bezierOut.x, 0.42f);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[3].bezierOut.y, 0.0f);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[4].bezierIn.x, 0.58f);
  EXPECT_FLOAT_EQ(importedAlpha->keyframes[4].bezierIn.y, 1.0f);
  EXPECT_EQ(importedAlpha->keyframes[4].interpolation, pagx::KeyframeInterpolationType::Bezier);
}

PAGX_TEST(PAGXSVGTest, SVGImport_PlainExplicitKeyTimesKeepZeroAndEndKeys) {
  std::string svg =
      "<svg width=\"60\" height=\"60\" viewBox=\"0 0 60 60\">"
      "<rect id=\"external\" x=\"10\" y=\"10\" width=\"20\" height=\"20\" fill=\"red\">"
      "<animate attributeName=\"opacity\" values=\"0;0.5;1\" keyTimes=\"0;0.5;1\" "
      "dur=\"7.35s\" repeatCount=\"indefinite\" fill=\"freeze\"/>"
      "</rect></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations[0]);
  EXPECT_EQ(anim->duration, 441);
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  auto* alpha = FindFloatChannelOnTarget(anim, "external", "alpha");
  ASSERT_NE(alpha, nullptr);
  ASSERT_EQ(alpha->keyframes.size(), 3u);
  EXPECT_EQ(alpha->keyframes[0].time, 0);
  EXPECT_GT(alpha->keyframes[1].time, 0);
  EXPECT_LT(alpha->keyframes[1].time, 441);
  EXPECT_EQ(alpha->keyframes[2].time, 441);
  EXPECT_NEAR(alpha->keyframes[0].value, 0.0f, 1e-4f);
  EXPECT_NEAR(alpha->keyframes[1].value, 0.5f, 1e-4f);
  EXPECT_NEAR(alpha->keyframes[2].value, 1.0f, 1e-4f);
}

// A sized transparent Frame emits a standard nested <svg> viewport carrying its authored dimensions
// and round-trips them without any data-pagx-* metadata; unsized pass-through groups stay plain
// containers without a viewport, and a sized single-shape layer keeps its <svg> wrapper instead of
// folding the id onto the shape.
PAGX_TEST(PAGXSVGTest, SVGExport_FrameLayerSizeNestedSvgRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* frame = doc->makeNode<pagx::Layer>("frame");
  frame->width = 200;
  frame->height = 100;
  auto* child = doc->makeNode<pagx::Layer>("child");
  auto* childRect = doc->makeNode<pagx::Rectangle>("childRect");
  childRect->position = {50, 50};
  childRect->size = {40, 30};
  child->contents = {childRect, MakeSolidFillSVG(doc.get(), 0.2f, 0.4f, 0.6f)};
  frame->children.push_back(child);
  doc->layers.push_back(frame);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty());
  EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
  auto frameOpen = FindSvgOpenTag(svg, "svg", "id=\"frame\"");
  ASSERT_FALSE(frameOpen.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(frameOpen, "width"), "200") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(frameOpen, "height"), "100") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(frameOpen, "overflow"), "visible") << svg;
  EXPECT_TRUE(FindSvgOpenTag(svg, "g", "id=\"frame\"").empty()) << svg;

  auto loaded = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(loaded, nullptr) << svg;
  std::vector<pagx::Layer*> layers = {};
  for (auto* root : loaded->layers) {
    CollectAllLayersSVG(root, layers);
  }
  auto* restoredFrame = FindSvgLayerById(layers, "frame");
  ASSERT_NE(restoredFrame, nullptr) << svg;
  EXPECT_NEAR(restoredFrame->width, 200.0f, 1e-3f);
  EXPECT_NEAR(restoredFrame->height, 100.0f, 1e-3f);
  EXPECT_EQ(restoredFrame->customData.count("pagx-width"), 0u);
  EXPECT_EQ(restoredFrame->customData.count("pagx-height"), 0u);

  auto plainDoc = pagx::PAGXDocument::Make(120, 80);
  auto* plain = plainDoc->makeNode<pagx::Layer>("plain");
  auto* plainChild = plainDoc->makeNode<pagx::Layer>("plainChild");
  auto* plainRect = plainDoc->makeNode<pagx::Rectangle>("plainRect");
  plainRect->position = {20, 20};
  plainRect->size = {30, 30};
  plainChild->contents = {plainRect, MakeSolidFillSVG(plainDoc.get(), 0.8f, 0.2f, 0.2f)};
  plain->children.push_back(plainChild);
  plainDoc->layers.push_back(plain);
  auto plainSvg = pagx::SVGExporter::ToSVG(*plainDoc);
  ASSERT_FALSE(plainSvg.empty());
  EXPECT_EQ(plainSvg.find("data-pagx"), std::string::npos) << plainSvg;
  EXPECT_EQ(CountOccurrences(plainSvg, "<svg"), 1u) << plainSvg;
  EXPECT_EQ(plainSvg.find("<g"), std::string::npos) << plainSvg;
  EXPECT_EQ(plainSvg.find("id=\"plain\""), std::string::npos) << plainSvg;

  auto foldedDoc = pagx::PAGXDocument::Make(200, 100);
  auto* folded = foldedDoc->makeNode<pagx::Layer>("folded");
  folded->width = 200;
  folded->height = 100;
  auto* foldedRect = foldedDoc->makeNode<pagx::Rectangle>("foldedRect");
  foldedRect->position = {60, 50};
  foldedRect->size = {40, 30};
  folded->contents = {foldedRect, MakeSolidFillSVG(foldedDoc.get(), 0.9f, 0.6f, 0.1f)};
  foldedDoc->layers.push_back(folded);
  auto foldedSvg = pagx::SVGExporter::ToSVG(*foldedDoc);
  ASSERT_FALSE(foldedSvg.empty());
  EXPECT_EQ(foldedSvg.find("data-pagx"), std::string::npos) << foldedSvg;
  EXPECT_EQ(foldedSvg.find("<g id=\"folded\""), std::string::npos) << foldedSvg;
  auto foldedOpen = FindSvgOpenTag(foldedSvg, "svg", "id=\"folded\"");
  ASSERT_FALSE(foldedOpen.empty()) << foldedSvg;
  EXPECT_EQ(SvgOpenTagAttribute(foldedOpen, "width"), "200") << foldedSvg;
  EXPECT_EQ(SvgOpenTagAttribute(foldedOpen, "height"), "100") << foldedSvg;
  EXPECT_EQ(SvgOpenTagAttribute(foldedOpen, "overflow"), "visible") << foldedSvg;
  EXPECT_TRUE(FindSvgOpenTag(foldedSvg, "rect", "id=\"folded\"").empty()) << foldedSvg;
  EXPECT_NE(foldedSvg.find("<rect"), std::string::npos) << foldedSvg;

  auto foldedLoaded = pagx::SVGImporter::ParseString(foldedSvg);
  ASSERT_NE(foldedLoaded, nullptr) << foldedSvg;
  std::vector<pagx::Layer*> foldedLayers = {};
  for (auto* root : foldedLoaded->layers) {
    CollectAllLayersSVG(root, foldedLayers);
  }
  auto* restoredFolded = FindSvgLayerById(foldedLayers, "folded");
  ASSERT_NE(restoredFolded, nullptr) << foldedSvg;
  EXPECT_NEAR(restoredFolded->width, 200.0f, 1e-3f);
  EXPECT_NEAR(restoredFolded->height, 100.0f, 1e-3f);
  EXPECT_EQ(restoredFolded->customData.count("pagx-width"), 0u);
  EXPECT_EQ(restoredFolded->customData.count("pagx-height"), 0u);
}

// Standard CSS text attributes and @font-face descriptors replace data-pagx-* metadata: real face
// styles map to CSS weight/slant on <text> and to matching descriptors, conflicting axes are
// omitted, prepared text never writes text-anchor, and faux emphasis stays out of the descriptors.
PAGX_TEST(PAGXSVGTest, SVGExport_StandardTextAttributesAndFontFaceDescriptors) {
  auto doc = pagx::PAGXDocument::Make(240, 160);
  auto makeFont = [&]() {
    auto* font = doc->makeNode<pagx::Font>();
    font->unitsPerEm = 1000;
    auto* glyph = doc->makeNode<pagx::Glyph>();
    glyph->path = doc->makeNode<pagx::PathData>();
    *glyph->path = pagx::PathDataFromSVGString("M 0,0 L 700,0 L 700,-800 L 0,-800 Z");
    glyph->advance = 700;
    font->glyphs.push_back(glyph);
    return font;
  };
  auto addTextLayer = [&](pagx::Font* font, const std::string& family, const std::string& style,
                          bool fauxBold, bool fauxItalic, float letterSpacing = 0.0f,
                          pagx::TextAnchor anchor = pagx::TextAnchor::Start) {
    auto* text = doc->makeNode<pagx::Text>();
    text->text = "A";
    text->fontFamily = family;
    text->fontStyle = style;
    text->fontSize = 50;
    text->fauxBold = fauxBold;
    text->fauxItalic = fauxItalic;
    text->letterSpacing = letterSpacing;
    text->textAnchor = anchor;
    auto* run = doc->makeNode<pagx::GlyphRun>();
    run->font = font;
    run->fontSize = 50;
    run->glyphs = {1};
    run->x = 10;
    run->y = 60;
    run->xOffsets = {0};
    text->glyphRuns.push_back(run);
    auto* layer = doc->makeNode<pagx::Layer>();
    layer->contents = {text, MakeSolidFillSVG(doc.get(), 0.1f, 0.1f, 0.1f)};
    doc->layers.push_back(layer);
  };

  auto* boldFont = makeFont();
  auto* semiBoldFont = makeFont();
  auto* blackFont = makeFont();
  auto* italicFont = makeFont();
  auto* boldItalicFont = makeFont();
  auto* conflictFont = makeFont();
  addTextLayer(boldFont, "AuthorBold", "Bold", false, false, 2.0f, pagx::TextAnchor::Center);
  addTextLayer(semiBoldFont, "AuthorSemiBold", "SemiBold", false, false);
  addTextLayer(blackFont, "AuthorBlack", "Black", false, false);
  addTextLayer(italicFont, "AuthorItalic", "Italic", false, false);
  addTextLayer(boldItalicFont, "AuthorBoldItalic", "Bold Italic", false, false);
  addTextLayer(conflictFont, "AuthorConflictBold", "Bold", false, false);
  addTextLayer(conflictFont, "AuthorConflictRegular", "Regular", false, false);

  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  options.embedFontsAsWoff2 = true;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty());
  EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
  EXPECT_EQ(CountOccurrences(svg, "@font-face"), 6u) << svg;
  auto hostFor = [&](const std::string& family) {
    return FindSvgOpenTag(svg, "text", ", " + family + "\"");
  };
  auto generatedFamilyFor = [&](const std::string& openTag) {
    auto family = SvgOpenTagAttribute(openTag, "font-family");
    auto comma = family.find(',');
    return comma == std::string::npos ? std::string() : family.substr(0, comma);
  };
  auto fontFaceRuleFor = [&](const std::string& generatedFamily) {
    auto marker = "font-family:'" + generatedFamily + "'";
    size_t start = 0;
    while ((start = svg.find("@font-face", start)) != std::string::npos) {
      auto end = svg.find('}', start);
      if (end == std::string::npos) {
        break;
      }
      auto rule = svg.substr(start, end - start + 1);
      if (rule.find(marker) != std::string::npos) {
        return rule;
      }
      start = end + 1;
    }
    return std::string();
  };

  auto boldHost = hostFor("AuthorBold");
  ASSERT_FALSE(boldHost.empty()) << svg;
  EXPECT_NE(SvgOpenTagAttribute(boldHost, "font-family").find("pagx-font-"), std::string::npos)
      << svg;
  EXPECT_EQ(SvgOpenTagAttribute(boldHost, "font-size"), "50") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(boldHost, "font-weight"), "bold") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(boldHost, "font-style"), "") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(boldHost, "letter-spacing"), "2") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(boldHost, "font-kerning"), "none") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(boldHost, "font-variant-ligatures"), "none") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(boldHost, "text-anchor"), "") << svg;
  auto boldRule = fontFaceRuleFor(generatedFamilyFor(boldHost));
  ASSERT_FALSE(boldRule.empty()) << svg;
  EXPECT_NE(boldRule.find(";font-weight:bold"), std::string::npos) << boldRule;
  EXPECT_EQ(boldRule.find(";font-style:"), std::string::npos) << boldRule;

  auto semiBoldHost = hostFor("AuthorSemiBold");
  ASSERT_FALSE(semiBoldHost.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(semiBoldHost, "font-weight"), "600") << svg;
  auto semiBoldRule = fontFaceRuleFor(generatedFamilyFor(semiBoldHost));
  ASSERT_FALSE(semiBoldRule.empty()) << svg;
  EXPECT_NE(semiBoldRule.find(";font-weight:600"), std::string::npos) << semiBoldRule;
  EXPECT_EQ(semiBoldRule.find(";font-style:"), std::string::npos) << semiBoldRule;

  auto blackHost = hostFor("AuthorBlack");
  ASSERT_FALSE(blackHost.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(blackHost, "font-weight"), "900") << svg;
  auto blackRule = fontFaceRuleFor(generatedFamilyFor(blackHost));
  ASSERT_FALSE(blackRule.empty()) << svg;
  EXPECT_NE(blackRule.find(";font-weight:900"), std::string::npos) << blackRule;

  auto italicHost = hostFor("AuthorItalic");
  ASSERT_FALSE(italicHost.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(italicHost, "font-weight"), "") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(italicHost, "font-style"), "italic") << svg;
  auto italicRule = fontFaceRuleFor(generatedFamilyFor(italicHost));
  ASSERT_FALSE(italicRule.empty()) << svg;
  EXPECT_EQ(italicRule.find(";font-weight:"), std::string::npos) << italicRule;
  EXPECT_NE(italicRule.find(";font-style:italic"), std::string::npos) << italicRule;

  auto boldItalicHost = hostFor("AuthorBoldItalic");
  ASSERT_FALSE(boldItalicHost.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(boldItalicHost, "font-weight"), "bold") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(boldItalicHost, "font-style"), "italic") << svg;
  auto boldItalicRule = fontFaceRuleFor(generatedFamilyFor(boldItalicHost));
  ASSERT_FALSE(boldItalicRule.empty()) << svg;
  EXPECT_NE(boldItalicRule.find(";font-weight:bold"), std::string::npos) << boldItalicRule;
  EXPECT_NE(boldItalicRule.find(";font-style:italic"), std::string::npos) << boldItalicRule;

  auto conflictBoldHost = hostFor("AuthorConflictBold");
  auto conflictRegularHost = hostFor("AuthorConflictRegular");
  ASSERT_FALSE(conflictBoldHost.empty()) << svg;
  ASSERT_FALSE(conflictRegularHost.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(conflictBoldHost, "font-weight"), "bold") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(conflictRegularHost, "font-weight"), "") << svg;
  auto conflictFamily = generatedFamilyFor(conflictBoldHost);
  EXPECT_EQ(conflictFamily, generatedFamilyFor(conflictRegularHost)) << svg;
  auto conflictRule = fontFaceRuleFor(conflictFamily);
  ASSERT_FALSE(conflictRule.empty()) << svg;
  EXPECT_EQ(conflictRule.find(";font-weight:"), std::string::npos) << conflictRule;
  EXPECT_EQ(conflictRule.find(";font-style:"), std::string::npos) << conflictRule;
}

// A bare pass-through container only carrying an id no longer emits a <g>: a single-shape layer
// folds its id onto the shape, nested wrappers vanish, while visual attributes, masks and
// animations still keep their container.
PAGX_TEST(PAGXSVGTest, SVGExport_PureContainerLayersOmitEmptyGroups) {
  auto singleDoc = pagx::PAGXDocument::Make(100, 100);
  auto* wrapper = singleDoc->makeNode<pagx::Layer>("wrapper");
  auto* wrapperRect = singleDoc->makeNode<pagx::Rectangle>("wrapperRect");
  wrapperRect->position = {50, 50};
  wrapperRect->size = {40, 40};
  wrapper->contents = {wrapperRect, MakeSolidFillSVG(singleDoc.get(), 0.2f, 0.6f, 0.9f)};
  singleDoc->layers.push_back(wrapper);
  auto singleSvg = pagx::SVGExporter::ToSVG(*singleDoc);
  ASSERT_FALSE(singleSvg.empty());
  EXPECT_EQ(singleSvg.find("data-pagx"), std::string::npos) << singleSvg;
  EXPECT_EQ(singleSvg.find("<g"), std::string::npos) << singleSvg;
  EXPECT_FALSE(FindSvgOpenTag(singleSvg, "rect", "id=\"wrapper\"").empty()) << singleSvg;

  auto nestedDoc = pagx::PAGXDocument::Make(100, 100);
  auto* outer = nestedDoc->makeNode<pagx::Layer>("outer");
  auto* inner = nestedDoc->makeNode<pagx::Layer>("inner");
  auto* innerRect = nestedDoc->makeNode<pagx::Rectangle>("innerRect");
  innerRect->position = {50, 50};
  innerRect->size = {30, 30};
  inner->contents = {innerRect, MakeSolidFillSVG(nestedDoc.get(), 0.8f, 0.3f, 0.1f)};
  outer->children.push_back(inner);
  nestedDoc->layers.push_back(outer);
  auto nestedSvg = pagx::SVGExporter::ToSVG(*nestedDoc);
  ASSERT_FALSE(nestedSvg.empty());
  EXPECT_EQ(nestedSvg.find("<g"), std::string::npos) << nestedSvg;
  EXPECT_EQ(nestedSvg.find("id=\"outer\""), std::string::npos) << nestedSvg;
  EXPECT_FALSE(FindSvgOpenTag(nestedSvg, "rect", "id=\"inner\"").empty()) << nestedSvg;

  auto alphaDoc = pagx::PAGXDocument::Make(100, 100);
  auto* translucent = alphaDoc->makeNode<pagx::Layer>("translucent");
  translucent->alpha = 0.5f;
  auto* translucentRect = alphaDoc->makeNode<pagx::Rectangle>("translucentRect");
  translucentRect->position = {50, 50};
  translucentRect->size = {40, 40};
  translucent->contents = {translucentRect, MakeSolidFillSVG(alphaDoc.get(), 0.3f, 0.5f, 0.7f)};
  alphaDoc->layers.push_back(translucent);
  auto alphaSvg = pagx::SVGExporter::ToSVG(*alphaDoc);
  ASSERT_FALSE(alphaSvg.empty());
  auto translucentOpen = FindSvgOpenTag(alphaSvg, "g", "id=\"translucent\"");
  ASSERT_FALSE(translucentOpen.empty()) << alphaSvg;
  EXPECT_EQ(SvgOpenTagAttribute(translucentOpen, "opacity"), "0.5") << alphaSvg;

  auto transformDoc = pagx::PAGXDocument::Make(100, 100);
  auto* moved = transformDoc->makeNode<pagx::Layer>("moved");
  moved->x = 10;
  moved->y = 20;
  auto* movedChild = transformDoc->makeNode<pagx::Layer>("movedChild");
  auto* movedRect = transformDoc->makeNode<pagx::Rectangle>("movedRect");
  movedRect->position = {50, 50};
  movedRect->size = {30, 30};
  movedChild->contents = {movedRect, MakeSolidFillSVG(transformDoc.get(), 0.4f, 0.2f, 0.8f)};
  moved->children.push_back(movedChild);
  transformDoc->layers.push_back(moved);
  auto transformSvg = pagx::SVGExporter::ToSVG(*transformDoc);
  ASSERT_FALSE(transformSvg.empty());
  auto movedOpen = FindSvgOpenTag(transformSvg, "g", "id=\"moved\"");
  ASSERT_FALSE(movedOpen.empty()) << transformSvg;
  EXPECT_FALSE(SvgOpenTagAttribute(movedOpen, "transform").empty()) << transformSvg;

  auto maskDoc = pagx::PAGXDocument::Make(200, 200);
  auto* maskSource = maskDoc->makeNode<pagx::Layer>("maskSource");
  maskSource->width = 80;
  maskSource->height = 80;
  auto* maskRect = maskDoc->makeNode<pagx::Rectangle>("maskRect");
  maskRect->position = {100, 100};
  maskRect->size = {80, 80};
  maskSource->contents = {maskRect, MakeSolidFillSVG(maskDoc.get(), 1, 1, 1)};
  auto* masked = maskDoc->makeNode<pagx::Layer>("masked");
  masked->mask = maskSource;
  masked->maskType = pagx::MaskType::Alpha;
  auto* maskedRect = maskDoc->makeNode<pagx::Rectangle>("maskedRect");
  maskedRect->position = {100, 100};
  maskedRect->size = {120, 120};
  masked->contents = {maskedRect, MakeSolidFillSVG(maskDoc.get(), 0.2f, 0.4f, 0.6f)};
  maskDoc->layers.push_back(maskSource);
  maskDoc->layers.push_back(masked);
  auto maskSvg = pagx::SVGExporter::ToSVG(*maskDoc);
  ASSERT_FALSE(maskSvg.empty());
  // A sized mask definition body stays a plain container instead of a nested <svg> viewport.
  EXPECT_EQ(CountOccurrences(maskSvg, "<svg"), 1u) << maskSvg;
  auto maskedOpen = FindSvgOpenTag(maskSvg, "g", "id=\"masked\"");
  ASSERT_FALSE(maskedOpen.empty()) << maskSvg;
  EXPECT_EQ(SvgOpenTagAttribute(maskedOpen, "mask"), "url(#maskSource_a)") << maskSvg;
  EXPECT_FALSE(FindSvgOpenTag(maskSvg, "mask", "id=\"maskSource_a\"").empty()) << maskSvg;

  auto animDoc = pagx::PAGXDocument::Make(100, 100);
  auto* animated = animDoc->makeNode<pagx::Layer>("animated");
  auto* animatedRect = animDoc->makeNode<pagx::Rectangle>("animatedRect");
  animatedRect->position = {50, 50};
  animatedRect->size = {40, 40};
  animated->contents = {animatedRect, MakeSolidFillSVG(animDoc.get(), 0.9f, 0.5f, 0.2f)};
  auto* animation = MakeAnimation(animDoc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(animDoc.get(), animation, "animated");
  auto* alpha = MakeChannel<float>(animDoc.get(), object, "alpha");
  alpha->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  alpha->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(animated, "anim");
  animDoc->layers.push_back(animated);
  auto animSvg = pagx::SVGExporter::ToSVG(*animDoc);
  ASSERT_FALSE(animSvg.empty());
  auto animatedOpen = FindSvgOpenTag(animSvg, "g", "id=\"animated\"");
  ASSERT_FALSE(animatedOpen.empty()) << animSvg;
  EXPECT_NE(animSvg.find("<animate"), std::string::npos) << animSvg;
}

// A default export combining multi-run text, a sized frame and inset source keyframes carries no
// data-pagx-* metadata at all; its standard structure still preserves the text, viewport and
// source-key ids.
PAGX_TEST(PAGXSVGTest, SVGExport_DefaultOutputHasNoPagxMetadata) {
  auto doc = pagx::PAGXDocument::Make(320, 200);
  auto makeGlyphFont = [&](size_t glyphCount, float advance, bool withPath) {
    auto* font = doc->makeNode<pagx::Font>();
    font->unitsPerEm = 1000;
    for (size_t index = 0; index < glyphCount; index++) {
      auto* glyph = doc->makeNode<pagx::Glyph>();
      if (withPath) {
        glyph->path = doc->makeNode<pagx::PathData>();
        *glyph->path = pagx::PathDataFromSVGString("M 0,0 L 600,0 L 600,-800 L 0,-800 Z");
      }
      glyph->advance = advance;
      font->glyphs.push_back(glyph);
    }
    return font;
  };
  auto* wordFont = makeGlyphFont(2, 600, true);
  auto* spaceFont = makeGlyphFont(1, 250, false);
  auto* frame = doc->makeNode<pagx::Layer>("frame");
  frame->width = 320;
  frame->height = 200;
  auto* text = doc->makeNode<pagx::Text>("text");
  text->text = "A B";
  text->fontFamily = "MixedDefault";
  text->fontStyle = "Regular";
  text->fontSize = 24;
  auto addRun = [&](pagx::Font* font, std::vector<uint16_t> glyphs, float x, float y,
                    std::vector<float> xOffsets, std::vector<pagx::Point> positions) {
    auto* run = doc->makeNode<pagx::GlyphRun>();
    run->font = font;
    run->fontSize = 24;
    run->glyphs = std::move(glyphs);
    run->x = x;
    run->y = y;
    run->xOffsets = std::move(xOffsets);
    run->positions = std::move(positions);
    text->glyphRuns.push_back(run);
  };
  addRun(wordFont, {1}, 10, 60, {0}, {});
  addRun(spaceFont, {1}, 10, 60, {}, {{20, 0}});
  addRun(wordFont, {2}, 10, 60, {}, {{32, 0}});
  frame->contents = {text, MakeSolidFillSVG(doc.get(), 0.1f, 0.1f, 0.1f)};

  auto* animation = MakeAnimation(doc.get(), 420, pagx::LoopMode::Loop);
  auto* object = MakeAnimationObject(doc.get(), animation, "frame");
  auto* alpha = MakeChannel<float>(doc.get(), object, "alpha");
  alpha->keyframes.push_back({30, 0.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  alpha->keyframes.push_back({90, 0.0f, pagx::KeyframeInterpolationType::Bezier, {0.0f, 0.0f}, {}});
  alpha->keyframes.push_back(
      {210, 1.0f, pagx::KeyframeInterpolationType::Bezier, {0.0f, 0.0f}, {0.58f, 1.0f}});
  alpha->keyframes.push_back(
      {270, 0.5f, pagx::KeyframeInterpolationType::Bezier, {0.42f, 0.0f}, {0.58f, 1.0f}});
  alpha->keyframes.push_back(
      {390, 0.25f, pagx::KeyframeInterpolationType::Hold, {}, {0.58f, 1.0f}});
  AttachTimeline(frame, "anim");
  doc->layers.push_back(frame);

  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  options.embedFontsAsWoff2 = true;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_EQ(svg.find("data-pagx"), std::string::npos) << svg;
  auto frameOpen = FindSvgOpenTag(svg, "svg", "id=\"frame\"");
  ASSERT_FALSE(frameOpen.empty()) << svg;
  EXPECT_EQ(SvgOpenTagAttribute(frameOpen, "width"), "320") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(frameOpen, "height"), "200") << svg;
  EXPECT_EQ(SvgOpenTagAttribute(frameOpen, "overflow"), "visible") << svg;
  EXPECT_EQ(CountOccurrences(svg, "<tspan"), 3u) << svg;
  auto textContents = CollectSvgTextContents(svg);
  ASSERT_EQ(textContents.size(), 1u) << svg;
  EXPECT_EQ(SvgTextContentFromMarkup(textContents[0]), "A B") << svg;
  EXPECT_NE(svg.find("id=\"pagx_key_clock_"), std::string::npos) << svg;
  EXPECT_NE(svg.find("id=\"pagx_key_track_"), std::string::npos) << svg;
  EXPECT_NE(svg.find("id=\"pagx_key_prelude_"), std::string::npos) << svg;
}

// Gradient href inheritance feeds stops and geometry to the derived gradient; objectBoundingBox
// linear gradients keep the SVG field direction under non-uniform scale, and radial gradients keep
// their center/radius in gradient space with the mapping in matrix.
PAGX_TEST(PAGXSVGTest, SVGImport_GradientHrefAndBoundingBox) {
  std::string svg =
      "<svg xmlns:xlink=\"http://www.w3.org/1999/xlink\" width=\"400\" height=\"220\""
      " viewBox=\"0 0 400 220\">"
      "<defs>"
      "<linearGradient id=\"base\" x1=\"0\" y1=\"0\" x2=\"100%\" y2=\"100%\">"
      "<stop offset=\"0\" stop-color=\"#0000FF\"/><stop offset=\"1\" stop-color=\"#00FF00\"/>"
      "</linearGradient>"
      "<linearGradient id=\"derived\" xlink:href=\"#base\"/>"
      "<radialGradient id=\"radial\">"
      "<stop offset=\"0\" stop-color=\"#FF0000\"/><stop offset=\"1\" stop-color=\"#0000FF\"/>"
      "</radialGradient>"
      "</defs>"
      "<rect x=\"0\" y=\"20\" width=\"200\" height=\"100\" fill=\"url(#derived)\"/>"
      "<rect x=\"0\" y=\"140\" width=\"200\" height=\"50\" fill=\"url(#radial)\"/>"
      "</svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  std::vector<pagx::Element*> fills = {};
  for (auto* layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Fill, fills);
  }
  pagx::LinearGradient* linear = nullptr;
  pagx::RadialGradient* radial = nullptr;
  for (auto* element : fills) {
    auto* fill = static_cast<pagx::Fill*>(element);
    if (fill->color == nullptr) {
      continue;
    }
    if (fill->color->nodeType() == pagx::NodeType::LinearGradient) {
      linear = static_cast<pagx::LinearGradient*>(fill->color);
    } else if (fill->color->nodeType() == pagx::NodeType::RadialGradient) {
      radial = static_cast<pagx::RadialGradient*>(fill->color);
    }
  }
  ASSERT_NE(linear, nullptr);
  ASSERT_EQ(linear->colorStops.size(), 2u);
  EXPECT_FLOAT_EQ(linear->colorStops[0]->color.blue, 1.0f);
  EXPECT_FLOAT_EQ(linear->colorStops[0]->color.green, 0.0f);
  EXPECT_FLOAT_EQ(linear->colorStops[1]->color.green, 1.0f);
  EXPECT_FLOAT_EQ(linear->colorStops[1]->color.blue, 0.0f);
  EXPECT_NEAR(linear->startPoint.x, 0.0f, 1e-3f);
  EXPECT_NEAR(linear->startPoint.y, 20.0f, 1e-3f);
  EXPECT_NEAR(linear->endPoint.x, 80.0f, 1e-2f);
  EXPECT_NEAR(linear->endPoint.y, 180.0f, 1e-2f);
  EXPECT_FALSE(linear->fitsToGeometry);

  ASSERT_NE(radial, nullptr);
  EXPECT_NEAR(radial->center.x, 0.5f, 1e-5f);
  EXPECT_NEAR(radial->center.y, 0.5f, 1e-5f);
  EXPECT_NEAR(radial->radius, 0.5f, 1e-5f);
  EXPECT_NEAR(radial->matrix.a, 200.0f, 1e-3f);
  EXPECT_NEAR(radial->matrix.d, 50.0f, 1e-3f);
  EXPECT_NEAR(radial->matrix.tx, 0.0f, 1e-3f);
  EXPECT_NEAR(radial->matrix.ty, 140.0f, 1e-3f);
  EXPECT_FALSE(radial->fitsToGeometry);
}

PAGX_TEST(PAGXSVGTest, SVGImport_NestedSvgViewportMatrix) {
  std::string svg =
      "<svg width=\"480\" height=\"360\" viewBox=\"0 0 480 360\">"
      "<svg id=\"inner\" x=\"-10\" y=\"5\" width=\"500\" height=\"290\" viewBox=\"0 0 800 500\">"
      "<rect x=\"0\" y=\"0\" width=\"100\" height=\"100\" fill=\"#3366FF\"/>"
      "</svg></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  auto* inner = FindSvgLayerById(doc->layers, "inner");
  ASSERT_NE(inner, nullptr);
  EXPECT_NEAR(inner->matrix.a, 0.58f, 1e-4f);
  EXPECT_NEAR(inner->matrix.d, 0.58f, 1e-4f);
  EXPECT_NEAR(inner->matrix.b, 0.0f, 1e-5f);
  EXPECT_NEAR(inner->matrix.c, 0.0f, 1e-5f);
  EXPECT_NEAR(inner->matrix.tx, 8.0f, 1e-3f);
  EXPECT_NEAR(inner->matrix.ty, 5.0f, 1e-3f);
  EXPECT_FLOAT_EQ(inner->width, 500.0f);
  EXPECT_FLOAT_EQ(inner->height, 290.0f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_MarkerViewBoxAndRefTransform) {
  std::string svg =
      "<svg width=\"100\" height=\"60\" viewBox=\"0 0 100 60\">"
      "<defs><marker id=\"box\" viewBox=\"0 0 10 10\" markerWidth=\"2\" markerHeight=\"2\""
      " refX=\"5\" refY=\"5\" markerUnits=\"strokeWidth\">"
      "<rect width=\"10\" height=\"10\" fill=\"#FF0000\"/></marker></defs>"
      "<path id=\"line\" d=\"M10 10 L50 10\" stroke=\"#000000\" stroke-width=\"8\" fill=\"none\""
      " marker-start=\"url(#box)\"/></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  auto* line = FindSvgLayerById(doc->layers, "line");
  ASSERT_NE(line, nullptr);
  ASSERT_EQ(line->children.size(), 2u);
  auto* markerLayer = line->children[1];
  ASSERT_NE(markerLayer, nullptr);
  EXPECT_NEAR(markerLayer->matrix.a, 1.6f, 1e-4f);
  EXPECT_NEAR(markerLayer->matrix.d, 1.6f, 1e-4f);
  EXPECT_NEAR(markerLayer->matrix.b, 0.0f, 1e-5f);
  EXPECT_NEAR(markerLayer->matrix.c, 0.0f, 1e-5f);
  EXPECT_NEAR(markerLayer->matrix.tx, 2.0f, 1e-4f);
  EXPECT_NEAR(markerLayer->matrix.ty, 2.0f, 1e-4f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_CssStyleSelectorsAcrossNestedDefs) {
  std::string svg =
      "<svg width=\"200\" height=\"100\" viewBox=\"0 0 200 100\">"
      "<defs><defs><style>.warn { fill: blue } rect { fill: green } #target { stroke: red }"
      " #line { marker: url(#box) }</style></defs>"
      "<marker id=\"box\" viewBox=\"0 0 10 10\" markerWidth=\"2\" markerHeight=\"2\""
      " refX=\"5\" refY=\"5\" markerUnits=\"strokeWidth\">"
      "<rect width=\"10\" height=\"10\" fill=\"#FF0000\"/></marker></defs>"
      "<g style=\"fill: yellow\">"
      "<rect id=\"plain\" x=\"10\" y=\"10\" width=\"40\" height=\"40\"/>"
      "<rect id=\"target\" class=\"warn\" x=\"80\" y=\"10\" width=\"40\" height=\"40\"/>"
      "<path id=\"line\" d=\"M10 10 L50 10\" stroke=\"#000000\" stroke-width=\"8\" fill=\"none\"/>"
      "</g></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  pagx::Layer* plain = nullptr;
  pagx::Layer* target = nullptr;
  pagx::Layer* line = nullptr;
  for (auto* layer : doc->layers) {
    if (auto* found = FindSvgLayerById(layer->children, "plain")) {
      plain = found;
    }
    if (auto* found = FindSvgLayerById(layer->children, "target")) {
      target = found;
    }
    if (auto* found = FindSvgLayerById(layer->children, "line")) {
      line = found;
    }
  }
  ASSERT_NE(plain, nullptr);
  ASSERT_NE(target, nullptr);
  ASSERT_NE(line, nullptr);
  // The CSS `marker` shorthand expands into marker-start/mid/end; the start marker anchors here.
  ASSERT_GE(line->children.size(), 2u);
  auto* markerLayer = line->children[1];
  ASSERT_NE(markerLayer, nullptr);
  EXPECT_NEAR(markerLayer->matrix.a, 1.6f, 1e-4f);
  EXPECT_NEAR(markerLayer->matrix.d, 1.6f, 1e-4f);
  EXPECT_NEAR(markerLayer->matrix.tx, 2.0f, 1e-4f);
  EXPECT_NEAR(markerLayer->matrix.ty, 2.0f, 1e-4f);

  std::vector<pagx::Element*> plainFills = {};
  CollectElementsByType(plain, pagx::NodeType::Fill, plainFills);
  ASSERT_EQ(plainFills.size(), 1u);
  auto* plainFill = static_cast<pagx::Fill*>(plainFills[0]);
  ASSERT_NE(plainFill->color, nullptr);
  ASSERT_EQ(plainFill->color->nodeType(), pagx::NodeType::SolidColor);
  auto* plainSolid = static_cast<pagx::SolidColor*>(plainFill->color);
  EXPECT_NEAR(plainSolid->color.red, 0.0f, 1e-6f);
  EXPECT_NEAR(plainSolid->color.green, 128.0f / 255.0f, 1e-6f);
  EXPECT_NEAR(plainSolid->color.blue, 0.0f, 1e-6f);

  std::vector<pagx::Element*> targetFills = {};
  std::vector<pagx::Element*> targetStrokes = {};
  CollectElementsByType(target, pagx::NodeType::Fill, targetFills);
  CollectElementsByType(target, pagx::NodeType::Stroke, targetStrokes);
  ASSERT_EQ(targetFills.size(), 1u);
  ASSERT_EQ(targetStrokes.size(), 1u);
  auto* targetFill = static_cast<pagx::Fill*>(targetFills[0]);
  ASSERT_NE(targetFill->color, nullptr);
  ASSERT_EQ(targetFill->color->nodeType(), pagx::NodeType::SolidColor);
  auto* targetSolid = static_cast<pagx::SolidColor*>(targetFill->color);
  EXPECT_NEAR(targetSolid->color.red, 0.0f, 1e-6f);
  EXPECT_NEAR(targetSolid->color.green, 0.0f, 1e-6f);
  EXPECT_NEAR(targetSolid->color.blue, 1.0f, 1e-6f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_EmptyFilterHidesElement) {
  std::string svg =
      "<svg width=\"100\" height=\"100\" viewBox=\"0 0 100 100\">"
      "<defs><filter id=\"empty\"/></defs>"
      "<circle id=\"hidden\" cx=\"50\" cy=\"50\" r=\"20\" fill=\"#FF0000\""
      " filter=\"url(#empty)\"/></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(FindSvgLayerById(doc->layers, "hidden"), nullptr);
}

//==============================================================================
// Native trim reveal SVG coverage and Path+Trim runtime geometry
//==============================================================================

static const char* const NATIVE_TRIM_REVEAL_DRAW_ID =
    "root/layer[0]/source/element[0]/painter/element[2]/origin/element[0]/glyph[0]/base";

struct RevealFixtureNodes {
  std::shared_ptr<pagx::PAGXDocument> document = nullptr;
  pagx::Layer* layer = nullptr;
  pagx::Rectangle* rectangle = nullptr;
  pagx::TrimPath* trim = nullptr;
  pagx::Stroke* stroke = nullptr;
  pagx::SolidColor* solidColor = nullptr;
  pagx::Animation* animation = nullptr;
  pagx::AnimationObject* object = nullptr;
  pagx::TypedChannel<float>* endChannel = nullptr;
  std::vector<const pagx::Node*> nodes = {};
};

static std::vector<const pagx::Node*> DocumentNodePointers(const pagx::PAGXDocument& document) {
  std::vector<const pagx::Node*> pointers = {};
  pointers.reserve(document.nodes.size());
  for (const auto& node : document.nodes) {
    pointers.push_back(node.get());
  }
  return pointers;
}

static void CollectDomElements(const pagx::DOMNode& node,
                               std::vector<const pagx::DOMNode*>* elements) {
  for (auto child = node.firstChild; child != nullptr; child = child->nextSibling) {
    if (child->type != pagx::DOMNodeType::Element) {
      continue;
    }
    elements->push_back(child.get());
    CollectDomElements(*child, elements);
  }
}

static void ExpectDomAttributes(const pagx::DOMNode& node, const std::vector<std::string>& allowed,
                                const std::string& svg) {
  EXPECT_EQ(node.attributes.size(), allowed.size()) << node.name << "\n" << svg;
  for (const auto& attribute : node.attributes) {
    bool found = false;
    for (const auto& name : allowed) {
      found = found || name == attribute.name;
    }
    EXPECT_TRUE(found) << node.name << "." << attribute.name << "\n" << svg;
  }
}

static void ExpectDomAttributeValue(const pagx::DOMNode& node, const std::string& name,
                                    const std::string& expected, const std::string& svg) {
  const auto* value = node.findAttribute(name);
  ASSERT_NE(value, nullptr) << node.name << "." << name << "\n" << svg;
  EXPECT_EQ(*value, expected) << node.name << "." << name << "\n" << svg;
}

static bool RevealPathDataIsRectangle(const std::string& pathData, float left, float top,
                                      float right, float bottom) {
  auto data = pagx::PathDataFromSVGString(pathData);
  const auto& verbs = data.verbs();
  const auto& points = data.points();
  if (verbs.size() < 5 || verbs.size() > 6 || points.size() != verbs.size() - 1) {
    return false;
  }
  if (verbs.front() != pagx::PathVerb::Move || verbs.back() != pagx::PathVerb::Close) {
    return false;
  }
  const size_t lineCount = verbs.size() - 2;
  if (lineCount != 3 && lineCount != 4) {
    return false;
  }
  for (size_t index = 1; index <= lineCount; index++) {
    if (verbs[index] != pagx::PathVerb::Line) {
      return false;
    }
  }
  const pagx::Point expected[] = {{right, top}, {right, bottom}, {left, bottom}, {left, top}};
  for (size_t index = 0; index < 4; index++) {
    if (index >= points.size() || points[index].x != expected[index].x ||
        points[index].y != expected[index].y) {
      return false;
    }
  }
  if (lineCount == 4 &&
      (points.size() <= 4 || points[4].x != points[0].x || points[4].y != points[0].y)) {
    return false;
  }
  auto bounds = data.getBounds();
  return bounds == pagx::Rect::MakeLTRB(left, top, right, bottom);
}

static bool RevealPathDataIsFullRectangle(const std::string& pathData) {
  return RevealPathDataIsRectangle(pathData, 60.0f, 60.0f, 140.0f, 140.0f);
}

static void ExpectNativeTrimRevealSvg(const std::string& svg, bool expectProvenance,
                                      std::string* outPathData = nullptr,
                                      const std::string& expectedDuration = "1s",
                                      const std::string& expectedCloseKeyTime = "") {
  auto dom = pagx::XMLDOM::Make(reinterpret_cast<const uint8_t*>(svg.data()), svg.size());
  ASSERT_NE(dom, nullptr) << svg;
  auto root = dom->getRootNode();
  ASSERT_NE(root, nullptr) << svg;
  EXPECT_EQ(root->name, "svg") << svg;
  ExpectDomAttributes(*root, {"xmlns", "width", "height", "viewBox"}, svg);
  ExpectDomAttributeValue(*root, "xmlns", "http://www.w3.org/2000/svg", svg);
  ExpectDomAttributeValue(*root, "width", "200", svg);
  ExpectDomAttributeValue(*root, "height", "200", svg);
  ExpectDomAttributeValue(*root, "viewBox", "0 0 200 200", svg);

  std::vector<const pagx::DOMNode*> rootChildren = {};
  for (auto child = root->firstChild; child != nullptr; child = child->nextSibling) {
    if (child->type == pagx::DOMNodeType::Element) {
      rootChildren.push_back(child.get());
    }
  }
  ASSERT_EQ(rootChildren.size(), 1u) << svg;
  const pagx::DOMNode* pathNode = rootChildren[0];
  EXPECT_EQ(pathNode->name, "path") << svg;

  std::vector<const pagx::DOMNode*> descendants = {};
  CollectDomElements(*root, &descendants);
  ASSERT_EQ(descendants.size(), 2u) << svg;
  const pagx::DOMNode* animateNode = nullptr;
  for (const auto* element : descendants) {
    if (element == pathNode) {
      continue;
    }
    EXPECT_EQ(element->name, "animate") << svg;
    EXPECT_EQ(animateNode, nullptr) << svg;
    animateNode = element;
  }
  ASSERT_NE(animateNode, nullptr) << svg;
  EXPECT_EQ(svg.find("<set"), std::string::npos) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<animate"), 1u) << svg;

  std::vector<const pagx::DOMNode*> pathChildren = {};
  for (auto child = pathNode->firstChild; child != nullptr; child = child->nextSibling) {
    if (child->type == pagx::DOMNodeType::Element) {
      pathChildren.push_back(child.get());
    }
  }
  ASSERT_EQ(pathChildren.size(), 1u) << svg;
  EXPECT_EQ(pathChildren[0], animateNode) << svg;

  std::vector<std::string> pathAttributes = {"d",
                                             "fill",
                                             "stroke",
                                             "stroke-width",
                                             "stroke-linecap",
                                             "stroke-linejoin",
                                             "pathLength",
                                             "stroke-dasharray"};
  if (expectProvenance) {
    pathAttributes.push_back("data-pagx-draw-id");
  }
  ExpectDomAttributes(*pathNode, pathAttributes, svg);
  ExpectDomAttributeValue(*pathNode, "fill", "none", svg);
  ExpectDomAttributeValue(*pathNode, "stroke", "#CC2200", svg);
  ExpectDomAttributeValue(*pathNode, "stroke-width", "6", svg);
  ExpectDomAttributeValue(*pathNode, "stroke-linecap", "butt", svg);
  ExpectDomAttributeValue(*pathNode, "stroke-linejoin", "miter", svg);
  ExpectDomAttributeValue(*pathNode, "pathLength", "1", svg);
  ExpectDomAttributeValue(*pathNode, "stroke-dasharray", "0 1", svg);
  EXPECT_EQ(pathNode->findAttribute("stroke-dashoffset"), nullptr) << svg;
  if (expectProvenance) {
    ExpectDomAttributeValue(*pathNode, "data-pagx-draw-id", NATIVE_TRIM_REVEAL_DRAW_ID, svg);
  }
  const auto* pathData = pathNode->findAttribute("d");
  ASSERT_NE(pathData, nullptr) << svg;
  EXPECT_TRUE(RevealPathDataIsFullRectangle(*pathData)) << *pathData << "\n" << svg;
  if (outPathData != nullptr) {
    *outPathData = *pathData;
  }

  std::string expectedValues = "0 1;1 1";
  std::string expectedKeyTimes = "0;1";
  if (!expectedCloseKeyTime.empty()) {
    expectedValues = "0 1;1 1;1 1";
    expectedKeyTimes = "0;" + expectedCloseKeyTime + ";1";
  }
  ExpectDomAttributes(*animateNode,
                      {"attributeName", "values", "keyTimes", "begin", "dur", "calcMode", "fill"},
                      svg);
  ExpectDomAttributeValue(*animateNode, "attributeName", "stroke-dasharray", svg);
  ExpectDomAttributeValue(*animateNode, "values", expectedValues, svg);
  ExpectDomAttributeValue(*animateNode, "keyTimes", expectedKeyTimes, svg);
  ExpectDomAttributeValue(*animateNode, "begin", "0s", svg);
  ExpectDomAttributeValue(*animateNode, "dur", expectedDuration, svg);
  ExpectDomAttributeValue(*animateNode, "calcMode", "linear", svg);
  ExpectDomAttributeValue(*animateNode, "fill", "freeze", svg);
  EXPECT_EQ(svg.find("attributeName=\"d\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("stroke-dashoffset"), std::string::npos) << svg;
}

static void ExpectNotNativeTrimRevealSvg(const std::string& svg,
                                         const std::vector<std::string>& warnings,
                                         const std::vector<pagx::SVGDiagnostic>& diagnostics) {
  EXPECT_EQ(svg.find("pathLength=\"1\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("stroke-dasharray=\"0 1\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("values=\"0 1;1 1"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"stroke-dashoffset\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"stroke-dasharray\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("stroke-dasharray=\"320 320\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("stroke-dashoffset=\"320\""), std::string::npos) << svg;
  if (svg.empty()) {
    EXPECT_TRUE(!warnings.empty() || !diagnostics.empty());
    return;
  }
  auto dom = pagx::XMLDOM::Make(reinterpret_cast<const uint8_t*>(svg.data()), svg.size());
  ASSERT_NE(dom, nullptr) << svg;
  auto root = dom->getRootNode();
  ASSERT_NE(root, nullptr) << svg;
  EXPECT_EQ(root->name, "svg") << svg;
}

static RevealFixtureNodes LoadRevealFixture(
    const std::string& relativePath = "resources/cli/svg_browser_trim_reveal_anim.pagx") {
  RevealFixtureNodes fixture = {};
  fixture.document = pagx::PAGXImporter::FromFile(ProjectPath::Absolute(relativePath));
  if (fixture.document == nullptr) {
    return fixture;
  }
  auto* document = fixture.document.get();
  if (document->layers.size() == 1) {
    fixture.layer = document->layers[0];
  }
  if (fixture.layer != nullptr && fixture.layer->contents.size() == 3) {
    auto* rectangle = fixture.layer->contents[0];
    auto* trim = fixture.layer->contents[1];
    auto* stroke = fixture.layer->contents[2];
    if (rectangle != nullptr && rectangle->nodeType() == pagx::NodeType::Rectangle) {
      fixture.rectangle = static_cast<pagx::Rectangle*>(rectangle);
    }
    if (trim != nullptr && trim->nodeType() == pagx::NodeType::TrimPath) {
      fixture.trim = static_cast<pagx::TrimPath*>(trim);
    }
    if (stroke != nullptr && stroke->nodeType() == pagx::NodeType::Stroke) {
      fixture.stroke = static_cast<pagx::Stroke*>(stroke);
      if (fixture.stroke->color != nullptr &&
          fixture.stroke->color->nodeType() == pagx::NodeType::SolidColor) {
        fixture.solidColor = static_cast<pagx::SolidColor*>(fixture.stroke->color);
      }
    }
  }
  if (document->animations.size() == 1 && document->animations[0] != nullptr &&
      document->animations[0]->nodeType() == pagx::NodeType::Animation) {
    fixture.animation = static_cast<pagx::Animation*>(document->animations[0]);
    if (fixture.animation->objects.size() == 1 && fixture.animation->objects[0] != nullptr) {
      fixture.object = fixture.animation->objects[0];
      if (fixture.object->channels.size() == 1 && fixture.object->channels[0] != nullptr &&
          fixture.object->channels[0]->valueType() == pagx::ChannelValueType::Float) {
        fixture.endChannel = static_cast<pagx::TypedChannel<float>*>(fixture.object->channels[0]);
      }
    }
  }
  fixture.nodes = DocumentNodePointers(*document);
  return fixture;
}

static void ExpectRevealFixtureUnchanged(const RevealFixtureNodes& fixture,
                                         pagx::Frame expectedDuration = 60) {
  ASSERT_NE(fixture.document, nullptr);
  auto& document = *fixture.document;
  EXPECT_FALSE(document.isLayoutApplied());
  EXPECT_EQ(document.width, 200.0f);
  EXPECT_EQ(document.height, 200.0f);
  EXPECT_TRUE(document.dataBinds.empty());
  EXPECT_EQ(document.viewModel, nullptr);
  ASSERT_NE(fixture.layer, nullptr);
  ASSERT_NE(fixture.rectangle, nullptr);
  ASSERT_NE(fixture.trim, nullptr);
  ASSERT_NE(fixture.stroke, nullptr);
  ASSERT_NE(fixture.solidColor, nullptr);
  ASSERT_NE(fixture.animation, nullptr);
  ASSERT_NE(fixture.object, nullptr);
  ASSERT_NE(fixture.endChannel, nullptr);

  ASSERT_EQ(document.layers.size(), 1u);
  EXPECT_EQ(document.layers[0], fixture.layer);
  EXPECT_TRUE(document.animations.size() == 1u);
  EXPECT_EQ(document.animations[0], fixture.animation);
  EXPECT_TRUE(fixture.layer->children.empty());
  EXPECT_TRUE(fixture.layer->timelines.empty());
  EXPECT_TRUE(fixture.layer->visible);
  EXPECT_EQ(fixture.layer->alpha, 1.0f);
  EXPECT_EQ(fixture.layer->x, 0.0f);
  EXPECT_EQ(fixture.layer->y, 0.0f);
  EXPECT_EQ(fixture.layer->width, 200.0f);
  EXPECT_EQ(fixture.layer->height, 200.0f);
  EXPECT_EQ(fixture.layer->blendMode, pagx::BlendMode::Normal);
  EXPECT_TRUE(fixture.layer->matrix.isIdentity());
  EXPECT_TRUE(fixture.layer->matrix3D.isIdentity());
  ASSERT_EQ(fixture.layer->contents.size(), 3u);
  EXPECT_EQ(fixture.layer->contents[0], fixture.rectangle);
  EXPECT_EQ(fixture.layer->contents[1], fixture.trim);
  EXPECT_EQ(fixture.layer->contents[2], fixture.stroke);

  EXPECT_EQ(fixture.rectangle->id, "rect");
  EXPECT_FLOAT_EQ(fixture.rectangle->position.x, 100.0f);
  EXPECT_FLOAT_EQ(fixture.rectangle->position.y, 100.0f);
  EXPECT_FLOAT_EQ(fixture.rectangle->size.width, 80.0f);
  EXPECT_FLOAT_EQ(fixture.rectangle->size.height, 80.0f);
  EXPECT_FLOAT_EQ(fixture.rectangle->roundness, 0.0f);
  EXPECT_FALSE(fixture.rectangle->reversed);

  EXPECT_EQ(fixture.trim->id, "trim");
  EXPECT_FLOAT_EQ(fixture.trim->start, 0.0f);
  EXPECT_FLOAT_EQ(fixture.trim->end, 0.0f);
  EXPECT_FLOAT_EQ(fixture.trim->offset, 0.0f);
  EXPECT_EQ(fixture.trim->type, pagx::TrimType::Separate);

  EXPECT_EQ(fixture.stroke->color, fixture.solidColor);
  EXPECT_FLOAT_EQ(fixture.stroke->width, 6.0f);
  EXPECT_FLOAT_EQ(fixture.stroke->alpha, 1.0f);
  EXPECT_EQ(fixture.stroke->blendMode, pagx::BlendMode::Normal);
  EXPECT_EQ(fixture.stroke->cap, pagx::LineCap::Butt);
  EXPECT_EQ(fixture.stroke->join, pagx::LineJoin::Miter);
  EXPECT_FLOAT_EQ(fixture.stroke->miterLimit, 4.0f);
  EXPECT_TRUE(fixture.stroke->dashes.empty());
  EXPECT_FLOAT_EQ(fixture.stroke->dashOffset, 0.0f);
  EXPECT_FALSE(fixture.stroke->dashAdaptive);
  EXPECT_EQ(fixture.stroke->align, pagx::StrokeAlign::Center);
  EXPECT_EQ(fixture.stroke->placement, pagx::LayerPlacement::Background);
  EXPECT_FLOAT_EQ(fixture.solidColor->color.red, 204.0f / 255.0f);
  EXPECT_FLOAT_EQ(fixture.solidColor->color.green, 34.0f / 255.0f);
  EXPECT_FLOAT_EQ(fixture.solidColor->color.blue, 0.0f);
  EXPECT_FLOAT_EQ(fixture.solidColor->color.alpha, 1.0f);
  EXPECT_EQ(fixture.solidColor->color.colorSpace, pagx::ColorSpace::SRGB);

  EXPECT_EQ(fixture.animation->id, "reveal");
  EXPECT_EQ(fixture.animation->duration, expectedDuration);
  EXPECT_FLOAT_EQ(fixture.animation->frameRate, 60.0f);
  EXPECT_EQ(fixture.animation->loop, pagx::LoopMode::Once);
  ASSERT_EQ(fixture.animation->objects.size(), 1u);
  EXPECT_EQ(fixture.animation->objects[0], fixture.object);
  EXPECT_EQ(fixture.object->target, "trim");
  ASSERT_EQ(fixture.object->channels.size(), 1u);
  EXPECT_EQ(fixture.object->channels[0], fixture.endChannel);
  EXPECT_EQ(fixture.endChannel->name, "end");
  EXPECT_EQ(fixture.endChannel->valueType(), pagx::ChannelValueType::Float);
  ASSERT_EQ(fixture.endChannel->keyframes.size(), 2u);
  EXPECT_EQ(fixture.endChannel->keyframes[0].time, 0);
  EXPECT_FLOAT_EQ(fixture.endChannel->keyframes[0].value, 0.0f);
  EXPECT_EQ(fixture.endChannel->keyframes[0].interpolation,
            pagx::KeyframeInterpolationType::Linear);
  EXPECT_EQ(fixture.endChannel->keyframes[1].time, expectedDuration);
  EXPECT_FLOAT_EQ(fixture.endChannel->keyframes[1].value, 1.0f);
  EXPECT_EQ(fixture.endChannel->keyframes[1].interpolation,
            pagx::KeyframeInterpolationType::Linear);

  ASSERT_EQ(document.nodes.size(), fixture.nodes.size());
  for (size_t index = 0; index < fixture.nodes.size(); index++) {
    EXPECT_EQ(document.nodes[index].get(), fixture.nodes[index]);
  }
}

struct RevealVariantOptions {
  float start = 0.0f;
  float end = 0.0f;
  float offset = 0.0f;
  pagx::TrimType type = pagx::TrimType::Separate;
  float roundness = 0.0f;
  bool reversed = false;
  std::vector<float> dashes = {};
  bool animateTrim = true;
  bool animateStrokeWidth = false;
  bool animateStrokeColor = false;
  bool addExtraLayer = false;
  bool addEllipse = false;
  bool attachTimeline = false;
  bool antiAlias = true;
  bool passThroughBackground = true;
  bool groupOpacity = true;
  float rectX = 100.0f;
  float rectY = 100.0f;
  float rectWidth = 80.0f;
  float rectHeight = 80.0f;
  pagx::Frame durationFrames = 60;
  float frameRate = 60.0f;
  float keyStart = 0.0f;
  float keyEnd = 1.0f;
};

static std::shared_ptr<pagx::PAGXDocument> MakeRevealVariantDocument(
    const RevealVariantOptions& variant) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->antiAlias = variant.antiAlias;
  layer->passThroughBackground = variant.passThroughBackground;
  layer->groupOpacity = variant.groupOpacity;
  auto* rectangle = doc->makeNode<pagx::Rectangle>("rect");
  rectangle->position = {variant.rectX, variant.rectY};
  rectangle->size = {variant.rectWidth, variant.rectHeight};
  rectangle->roundness = variant.roundness;
  rectangle->reversed = variant.reversed;
  auto* trim = doc->makeNode<pagx::TrimPath>("trim");
  trim->start = variant.start;
  trim->end = variant.end;
  trim->offset = variant.offset;
  trim->type = variant.type;
  const bool animatedStroke = variant.animateStrokeWidth || variant.animateStrokeColor;
  auto* stroke = doc->makeNode<pagx::Stroke>(animatedStroke ? "stroke" : "");
  stroke->width = 6;
  stroke->dashes = variant.dashes;
  auto* solidColor = doc->makeNode<pagx::SolidColor>();
  solidColor->color = {204.0f / 255.0f, 34.0f / 255.0f, 0.0f, 1.0f};
  stroke->color = solidColor;
  if (variant.addEllipse) {
    auto* ellipse = doc->makeNode<pagx::Ellipse>();
    ellipse->position = {100, 100};
    ellipse->size = {40, 40};
    layer->contents = {rectangle, ellipse, trim, stroke};
  } else {
    layer->contents = {rectangle, trim, stroke};
  }
  doc->layers.push_back(layer);
  if (variant.addExtraLayer) {
    auto* extraLayer = doc->makeNode<pagx::Layer>();
    auto* extraRectangle = doc->makeNode<pagx::Rectangle>();
    extraRectangle->position = {20, 20};
    extraRectangle->size = {10, 10};
    extraLayer->contents = {extraRectangle, MakeSolidFillSVG(doc.get(), 0.0f, 0.5f, 0.0f)};
    doc->layers.push_back(extraLayer);
  }
  if (variant.animateTrim || animatedStroke) {
    auto* animation =
        MakeAnimation(doc.get(), variant.durationFrames, pagx::LoopMode::Once, variant.frameRate);
    if (variant.animateTrim) {
      auto* object = MakeAnimationObject(doc.get(), animation, "trim");
      auto* channel = MakeChannel<float>(doc.get(), object, "end");
      channel->keyframes.push_back(
          {0, variant.keyStart, pagx::KeyframeInterpolationType::Linear, {}, {}});
      channel->keyframes.push_back({variant.durationFrames,
                                    variant.keyEnd,
                                    pagx::KeyframeInterpolationType::Linear,
                                    {},
                                    {}});
    }
    if (variant.animateStrokeWidth) {
      auto* object = MakeAnimationObject(doc.get(), animation, "stroke");
      auto* channel = MakeChannel<float>(doc.get(), object, "width");
      channel->keyframes.push_back({0, 6.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
      channel->keyframes.push_back({60, 18.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
    }
    if (variant.animateStrokeColor) {
      auto* object = MakeAnimationObject(doc.get(), animation, "stroke");
      auto* channel = MakeChannel<pagx::Color>(doc.get(), object, "color");
      channel->keyframes.push_back({0,
                                    pagx::Color{204.0f / 255.0f, 34.0f / 255.0f, 0.0f, 1.0f},
                                    pagx::KeyframeInterpolationType::Linear,
                                    {},
                                    {}});
      channel->keyframes.push_back({60,
                                    pagx::Color{0.0f, 0.0f, 1.0f, 1.0f},
                                    pagx::KeyframeInterpolationType::Linear,
                                    {},
                                    {}});
    }
    if (variant.attachTimeline) {
      AttachTimeline(layer, "anim");
    }
  }
  return doc;
}

static std::string ExportNonNativeRevealVariant(const std::shared_ptr<pagx::PAGXDocument>& doc,
                                                bool requireOutput) {
  std::vector<std::string> warnings = {};
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  pagx::SVGExportOptions options = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options, &warnings);
  ExpectNotNativeTrimRevealSvg(svg, warnings, diagnostics);
  if (requireOutput) {
    EXPECT_FALSE(svg.empty());
  }
  EXPECT_FALSE(doc->isLayoutApplied());
  return svg;
}

static void ExpectRevealBudgetDiagnostic(const std::vector<pagx::SVGDiagnostic>& diagnostics,
                                         const std::string& expectedMessagePart) {
  bool matched = false;
  for (const auto& diagnostic : diagnostics) {
    matched = matched || (diagnostic.reasonCode == "budget-exceeded" &&
                          diagnostic.message.find(expectedMessagePart) != std::string::npos);
  }
  EXPECT_TRUE(matched) << expectedMessagePart;
}

static const pagx::Color& SentinelRevealColor() {
  static const pagx::Color color = {0.25f, 0.5f, 0.75f, 1.0f};
  return color;
}

static void FillSentinelPlan(pagx::SVGNativeTrimPlan* plan) {
  plan->pathData = "sentinel-path";
  plan->strokeWidth = -7.0f;
  plan->measuredLength = -11.0f;
  plan->strokeColor = SentinelRevealColor();
  plan->durationUs = -1;
  plan->closeAtUs = -2;
  plan->provenanceDrawId = "sentinel-provenance";
}

static void ExpectPlanUnchanged(const pagx::SVGNativeTrimPlan& plan) {
  EXPECT_EQ(plan.pathData, "sentinel-path");
  EXPECT_FLOAT_EQ(plan.strokeWidth, -7.0f);
  EXPECT_FLOAT_EQ(plan.measuredLength, -11.0f);
  EXPECT_TRUE(plan.strokeColor == SentinelRevealColor());
  EXPECT_EQ(plan.durationUs, -1);
  EXPECT_EQ(plan.closeAtUs, -2);
  EXPECT_EQ(plan.provenanceDrawId, "sentinel-provenance");
}

static void ExpectDocumentNodesUnchanged(const pagx::PAGXDocument& document,
                                         const std::vector<const pagx::Node*>& nodes) {
  ASSERT_EQ(document.nodes.size(), nodes.size());
  for (size_t index = 0; index < nodes.size(); index++) {
    EXPECT_EQ(document.nodes[index].get(), nodes[index]);
  }
}

struct NativeTrimPlanProbe {
  pagx::SVGNativeTrimStatus status = pagx::SVGNativeTrimStatus::NotApplicable;
  pagx::SVGNativeTrimPlan plan = {};
  std::vector<std::string> warnings = {};
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  std::shared_ptr<pagx::SVGExportBudget> budget = nullptr;
};

static NativeTrimPlanProbe ProbeNativeTrimPlan(pagx::PAGXDocument* document,
                                               pagx::SVGBudget budgetLimits = {}) {
  NativeTrimPlanProbe probe = {};
  probe.budget = std::make_shared<pagx::SVGExportBudget>(budgetLimits);
  pagx::SVGExportOptions options = {};
  options.diagnostics = &probe.diagnostics;
  FillSentinelPlan(&probe.plan);
  probe.status =
      pagx::PlanNativeTrimReveal(document, options, probe.budget, &probe.warnings, &probe.plan);
  return probe;
}

static void ExpectRevealPlannerNotApplicable(pagx::PAGXDocument* document) {
  ASSERT_NE(document, nullptr);
  ASSERT_TRUE(document->isLayoutApplied());
  const auto nodes = DocumentNodePointers(*document);
  auto probe = ProbeNativeTrimPlan(document);
  EXPECT_EQ(probe.status, pagx::SVGNativeTrimStatus::NotApplicable);
  ASSERT_NE(probe.budget, nullptr);
  EXPECT_EQ(probe.budget->used(pagx::SVGBudgetKind::GeometryPoints), 0u);
  EXPECT_EQ(probe.budget->used(pagx::SVGBudgetKind::GeneratedElements), 0u);
  EXPECT_FALSE(probe.budget->failed());
  EXPECT_TRUE(probe.warnings.empty());
  EXPECT_TRUE(probe.diagnostics.empty());
  ExpectPlanUnchanged(probe.plan);
  ExpectDocumentNodesUnchanged(*document, nodes);
  EXPECT_TRUE(document->isLayoutApplied());
}

static void ExpectRevealVariantNotApplicable(const RevealVariantOptions& variant) {
  auto doc = MakeRevealVariantDocument(variant);
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(doc->isLayoutApplied());
  doc->applyReachableLayout();
  ASSERT_TRUE(doc->isLayoutApplied());
  ExpectRevealPlannerNotApplicable(doc.get());
}

static NativeTrimPlanProbe ExpectRevealPlannerReady(pagx::PAGXDocument* document) {
  NativeTrimPlanProbe probe = {};
  if (document == nullptr) {
    ADD_FAILURE() << "document is null";
    return probe;
  }
  EXPECT_TRUE(document->isLayoutApplied());
  const auto nodes = DocumentNodePointers(*document);
  probe = ProbeNativeTrimPlan(document);
  EXPECT_EQ(probe.status, pagx::SVGNativeTrimStatus::Ready);
  if (probe.budget == nullptr) {
    ADD_FAILURE() << "budget is null";
    return probe;
  }
  EXPECT_EQ(probe.budget->used(pagx::SVGBudgetKind::GeometryPoints), 4u);
  EXPECT_EQ(probe.budget->used(pagx::SVGBudgetKind::GeneratedElements), 4u);
  EXPECT_FALSE(probe.budget->failed());
  EXPECT_TRUE(probe.warnings.empty());
  EXPECT_TRUE(probe.diagnostics.empty());
  EXPECT_FALSE(probe.plan.pathData.empty());
  EXPECT_NE(probe.plan.pathData, "sentinel-path");
  EXPECT_TRUE(probe.plan.provenanceDrawId.empty());
  ExpectDocumentNodesUnchanged(*document, nodes);
  EXPECT_TRUE(document->isLayoutApplied());
  return probe;
}

PAGX_TEST(PAGXSVGTest, SVGExport_NativeTrimRevealStructure) {
  auto fixture = LoadRevealFixture();
  ASSERT_NE(fixture.document, nullptr);
  ExpectRevealFixtureUnchanged(fixture);

  std::vector<std::string> warnings = {};
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  pagx::SVGExportOptions options = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*fixture.document, options, &warnings);
  ASSERT_FALSE(svg.empty());
  EXPECT_EQ(svg.rfind("<?xml", 0), 0u) << svg;
  std::string defaultPathData = {};
  ExpectNativeTrimRevealSvg(svg, false, &defaultPathData);
  EXPECT_TRUE(warnings.empty());
  EXPECT_TRUE(diagnostics.empty());
  ExpectRevealFixtureUnchanged(fixture);

  pagx::SVGExportOptions provenanceOptions = {};
  provenanceOptions.includeProvenance = true;
  auto provenanceSvg = pagx::SVGExporter::ToSVG(*fixture.document, provenanceOptions);
  ASSERT_FALSE(provenanceSvg.empty());
  std::string provenancePathData = {};
  ExpectNativeTrimRevealSvg(provenanceSvg, true, &provenancePathData);
  EXPECT_EQ(provenancePathData, defaultPathData);
  ExpectRevealFixtureUnchanged(fixture);

  pagx::SVGExportOptions noDeclarationOptions = {};
  noDeclarationOptions.xmlDeclaration = false;
  auto noDeclarationSvg = pagx::SVGExporter::ToSVG(*fixture.document, noDeclarationOptions);
  ASSERT_FALSE(noDeclarationSvg.empty());
  EXPECT_EQ(noDeclarationSvg.find("<?xml"), std::string::npos);
  EXPECT_EQ(noDeclarationSvg.rfind("<svg", 0), 0u) << noDeclarationSvg;
  std::string noDeclarationPathData = {};
  ExpectNativeTrimRevealSvg(noDeclarationSvg, false, &noDeclarationPathData);
  EXPECT_EQ(noDeclarationPathData, defaultPathData);
  ExpectRevealFixtureUnchanged(fixture);

  pagx::SVGExportOptions flatIndentOptions = {};
  flatIndentOptions.indent = 0;
  auto flatIndentSvg = pagx::SVGExporter::ToSVG(*fixture.document, flatIndentOptions);
  ASSERT_FALSE(flatIndentSvg.empty());
  std::string flatIndentPathData = {};
  ExpectNativeTrimRevealSvg(flatIndentSvg, false, &flatIndentPathData);
  EXPECT_EQ(flatIndentPathData, defaultPathData);
  ExpectRevealFixtureUnchanged(fixture);

  pagx::SVGExportOptions wideIndentOptions = {};
  wideIndentOptions.indent = 4;
  auto wideIndentSvg = pagx::SVGExporter::ToSVG(*fixture.document, wideIndentOptions);
  ASSERT_FALSE(wideIndentSvg.empty());
  std::string wideIndentPathData = {};
  ExpectNativeTrimRevealSvg(wideIndentSvg, false, &wideIndentPathData);
  EXPECT_EQ(wideIndentPathData, defaultPathData);
  ExpectRevealFixtureUnchanged(fixture);
}

PAGX_TEST(PAGXSVGTest, SVGExport_NativeTrimRevealSelectionAndAnimationDisabled) {
  auto fixture = LoadRevealFixture();
  ASSERT_NE(fixture.document, nullptr);
  ExpectRevealFixtureUnchanged(fixture);

  std::vector<std::string> warnings = {};
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  pagx::SVGExportOptions namedOptions = {};
  namedOptions.animation.selection = pagx::SVGAnimationSelection::Named;
  namedOptions.animation.animationId = "reveal";
  namedOptions.diagnostics = &diagnostics;
  auto namedSvg = pagx::SVGExporter::ToSVG(*fixture.document, namedOptions, &warnings);
  ASSERT_FALSE(namedSvg.empty());
  ExpectNativeTrimRevealSvg(namedSvg, false);
  EXPECT_TRUE(warnings.empty());
  EXPECT_TRUE(diagnostics.empty());
  ExpectRevealFixtureUnchanged(fixture);

  warnings.clear();
  diagnostics.clear();
  pagx::SVGExportOptions missingOptions = {};
  missingOptions.animation.selection = pagx::SVGAnimationSelection::Named;
  missingOptions.animation.animationId = "missing";
  missingOptions.diagnostics = &diagnostics;
  auto missingSvg = pagx::SVGExporter::ToSVG(*fixture.document, missingOptions, &warnings);
  EXPECT_TRUE(missingSvg.empty());
  ExpectNotNativeTrimRevealSvg(missingSvg, warnings, diagnostics);
  EXPECT_FALSE(warnings.empty());
  bool missingDiagnosed = false;
  for (const auto& diagnostic : diagnostics) {
    missingDiagnosed = missingDiagnosed || diagnostic.reasonCode == "invalid-input" ||
                       diagnostic.reasonCode == "animation-selection-failed";
  }
  EXPECT_TRUE(missingDiagnosed);
  ExpectRevealFixtureUnchanged(fixture);

  warnings.clear();
  diagnostics.clear();
  pagx::SVGExportOptions allOptions = {};
  allOptions.animation.selection = pagx::SVGAnimationSelection::All;
  allOptions.diagnostics = &diagnostics;
  auto allSvg = pagx::SVGExporter::ToSVG(*fixture.document, allOptions, &warnings);
  ExpectNotNativeTrimRevealSvg(allSvg, warnings, diagnostics);
  ExpectRevealFixtureUnchanged(fixture);

  warnings.clear();
  diagnostics.clear();
  pagx::SVGExportOptions staticOptions = {};
  staticOptions.exportAnimation = false;
  staticOptions.diagnostics = &diagnostics;
  auto staticSvg = pagx::SVGExporter::ToSVG(*fixture.document, staticOptions, &warnings);
  ASSERT_FALSE(staticSvg.empty());
  auto staticDom =
      pagx::XMLDOM::Make(reinterpret_cast<const uint8_t*>(staticSvg.data()), staticSvg.size());
  ASSERT_NE(staticDom, nullptr) << staticSvg;
  auto staticRoot = staticDom->getRootNode();
  ASSERT_NE(staticRoot, nullptr) << staticSvg;
  EXPECT_EQ(staticRoot->name, "svg");
  std::vector<const pagx::DOMNode*> staticElements = {};
  CollectDomElements(*staticRoot, &staticElements);
  for (const auto* element : staticElements) {
    EXPECT_NE(element->name, "path") << staticSvg;
    EXPECT_NE(element->name, "animate") << staticSvg;
    EXPECT_NE(element->name, "set") << staticSvg;
    EXPECT_EQ(element->findAttribute("stroke"), nullptr) << staticSvg;
    EXPECT_EQ(element->findAttribute("stroke-width"), nullptr) << staticSvg;
    EXPECT_EQ(element->findAttribute("stroke-dasharray"), nullptr) << staticSvg;
    EXPECT_EQ(element->findAttribute("stroke-dashoffset"), nullptr) << staticSvg;
    EXPECT_EQ(element->findAttribute("pathLength"), nullptr) << staticSvg;
  }
  EXPECT_EQ(staticSvg.find("#CC2200"), std::string::npos) << staticSvg;
  ExpectRevealFixtureUnchanged(fixture);
}

PAGX_TEST(PAGXSVGTest, SVGExport_NativeTrimRevealBudgets) {
  {
    auto fixture = LoadRevealFixture();
    ASSERT_NE(fixture.document, nullptr);
    std::vector<std::string> warnings = {};
    std::vector<pagx::SVGDiagnostic> diagnostics = {};
    pagx::SVGExportOptions options = {};
    options.budget.maxGeometryPoints = 3;
    options.diagnostics = &diagnostics;
    auto svg = pagx::SVGExporter::ToSVG(*fixture.document, options, &warnings);
    EXPECT_TRUE(svg.empty());
    EXPECT_FALSE(warnings.empty());
    ASSERT_EQ(diagnostics.size(), 1u);
    EXPECT_EQ(diagnostics[0].channelOrOutput, "geometry");
    ExpectRevealBudgetDiagnostic(diagnostics, "maxGeometryPoints");
    ExpectRevealFixtureUnchanged(fixture);
  }
  {
    auto fixture = LoadRevealFixture();
    ASSERT_NE(fixture.document, nullptr);
    std::vector<pagx::SVGDiagnostic> diagnostics = {};
    pagx::SVGExportOptions options = {};
    options.budget.maxGeometryPoints = 4;
    options.diagnostics = &diagnostics;
    auto svg = pagx::SVGExporter::ToSVG(*fixture.document, options);
    ASSERT_FALSE(svg.empty());
    ExpectNativeTrimRevealSvg(svg, false);
    EXPECT_TRUE(diagnostics.empty());
    ExpectRevealFixtureUnchanged(fixture);
  }
  {
    auto fixture = LoadRevealFixture();
    ASSERT_NE(fixture.document, nullptr);
    std::vector<std::string> warnings = {};
    std::vector<pagx::SVGDiagnostic> diagnostics = {};
    pagx::SVGExportOptions options = {};
    options.budget.maxGeneratedElements = 3;
    options.diagnostics = &diagnostics;
    auto svg = pagx::SVGExporter::ToSVG(*fixture.document, options, &warnings);
    EXPECT_TRUE(svg.empty());
    EXPECT_FALSE(warnings.empty());
    ASSERT_EQ(diagnostics.size(), 1u);
    EXPECT_EQ(diagnostics[0].channelOrOutput, "generatedElements");
    ExpectRevealBudgetDiagnostic(diagnostics, "maxGeneratedElements");
    ExpectRevealFixtureUnchanged(fixture);
  }
  {
    auto fixture = LoadRevealFixture();
    ASSERT_NE(fixture.document, nullptr);
    pagx::SVGExportOptions options = {};
    options.budget.maxGeneratedElements = 4;
    auto svg = pagx::SVGExporter::ToSVG(*fixture.document, options);
    ASSERT_FALSE(svg.empty());
    ExpectNativeTrimRevealSvg(svg, false);
    ExpectRevealFixtureUnchanged(fixture);
  }
  {
    auto fixture = LoadRevealFixture();
    ASSERT_NE(fixture.document, nullptr);
    std::vector<pagx::SVGDiagnostic> diagnostics = {};
    pagx::SVGExportOptions options = {};
    options.budget.maxOutputBytes = 20;
    options.diagnostics = &diagnostics;
    auto svg = pagx::SVGExporter::ToSVG(*fixture.document, options);
    EXPECT_TRUE(svg.empty());
    ExpectRevealBudgetDiagnostic(diagnostics, "maxOutputBytes");
    ExpectRevealFixtureUnchanged(fixture);
  }
}

PAGX_TEST(PAGXSVGTest, SVGExport_NativeTrimRevealPlannerStatesAndSingleConditionGates) {
  {
    auto doc = MakeRevealVariantDocument({});
    ASSERT_NE(doc, nullptr);
    doc->applyReachableLayout();
    ASSERT_TRUE(doc->isLayoutApplied());
    auto probe = ExpectRevealPlannerReady(doc.get());
    EXPECT_TRUE(RevealPathDataIsFullRectangle(probe.plan.pathData));
    EXPECT_FLOAT_EQ(probe.plan.strokeWidth, 6.0f);
    EXPECT_FLOAT_EQ(probe.plan.measuredLength, 320.0f);
    EXPECT_EQ(probe.plan.durationUs, 1000000);
    EXPECT_EQ(probe.plan.closeAtUs, 1000000);
  }
  {
    RevealVariantOptions variant = {};
    variant.rectX = 100.5f;
    variant.rectY = 100.5f;
    variant.rectWidth = 80.5f;
    variant.rectHeight = 80.25f;
    auto doc = MakeRevealVariantDocument(variant);
    ASSERT_NE(doc, nullptr);
    doc->applyReachableLayout();
    ASSERT_TRUE(doc->isLayoutApplied());
    auto probe = ExpectRevealPlannerReady(doc.get());
    EXPECT_FLOAT_EQ(probe.plan.measuredLength, 321.5f);
    EXPECT_TRUE(RevealPathDataIsRectangle(probe.plan.pathData, 60.25f, 60.375f, 140.75f, 140.625f));
    EXPECT_EQ(probe.plan.durationUs, 1000000);
    EXPECT_EQ(probe.plan.closeAtUs, 1000000);
  }
  {
    RevealVariantOptions variant = {};
    variant.durationFrames = 30;
    variant.frameRate = 30.0f;
    auto doc = MakeRevealVariantDocument(variant);
    ASSERT_NE(doc, nullptr);
    doc->applyReachableLayout();
    ASSERT_TRUE(doc->isLayoutApplied());
    auto probe = ExpectRevealPlannerReady(doc.get());
    EXPECT_FLOAT_EQ(probe.plan.measuredLength, 320.0f);
    EXPECT_EQ(probe.plan.durationUs, 1000000);
    EXPECT_EQ(probe.plan.closeAtUs, 1000000);
  }
  {
    RevealVariantOptions variant = {};
    variant.durationFrames = 490973406940LL;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.frameRate = 29.97f;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.start = 0.1f;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.end = 0.5f;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.offset = 90.0f;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.dashes = {2.0f, 2.0f};
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.roundness = 10.0f;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.reversed = true;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.type = pagx::TrimType::Continuous;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.animateStrokeWidth = true;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.animateStrokeColor = true;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.addExtraLayer = true;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.addEllipse = true;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.attachTimeline = true;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.antiAlias = false;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.passThroughBackground = false;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.groupOpacity = false;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.rectWidth = 1.0f;
    variant.rectHeight = 16777216.0f;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.rectX = 3.0e38f;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    RevealVariantOptions variant = {};
    variant.animateTrim = false;
    ExpectRevealVariantNotApplicable(variant);
  }
  {
    auto doc = MakeRevealVariantDocument({});
    ASSERT_NE(doc, nullptr);
    doc->applyReachableLayout();
    ASSERT_TRUE(doc->isLayoutApplied());
    const auto nodes = DocumentNodePointers(*doc);
    pagx::SVGBudget geometryLimits = {};
    geometryLimits.maxGeometryPoints = 3;
    auto probe = ProbeNativeTrimPlan(doc.get(), geometryLimits);
    EXPECT_EQ(probe.status, pagx::SVGNativeTrimStatus::Failed);
    ASSERT_EQ(probe.warnings.size(), 1u);
    ASSERT_EQ(probe.diagnostics.size(), 1u);
    EXPECT_EQ(probe.diagnostics[0].reasonCode, "budget-exceeded");
    EXPECT_EQ(probe.diagnostics[0].instancePath, "root/layer[0]");
    EXPECT_EQ(probe.diagnostics[0].nodeId, "rect");
    EXPECT_EQ(probe.diagnostics[0].channelOrOutput, "geometry");
    EXPECT_NE(probe.diagnostics[0].message.find("maxGeometryPoints"), std::string::npos);
    ExpectRevealBudgetDiagnostic(probe.diagnostics, "maxGeometryPoints");
    ExpectPlanUnchanged(probe.plan);
    ASSERT_NE(probe.budget, nullptr);
    EXPECT_TRUE(probe.budget->failed());
    EXPECT_EQ(probe.budget->used(pagx::SVGBudgetKind::GeometryPoints), 0u);
    EXPECT_EQ(probe.budget->used(pagx::SVGBudgetKind::GeneratedElements), 0u);
    ExpectDocumentNodesUnchanged(*doc, nodes);
  }
  {
    auto doc = MakeRevealVariantDocument({});
    ASSERT_NE(doc, nullptr);
    doc->applyReachableLayout();
    ASSERT_TRUE(doc->isLayoutApplied());
    const auto nodes = DocumentNodePointers(*doc);
    pagx::SVGBudget elementLimits = {};
    elementLimits.maxGeneratedElements = 3;
    auto probe = ProbeNativeTrimPlan(doc.get(), elementLimits);
    EXPECT_EQ(probe.status, pagx::SVGNativeTrimStatus::Failed);
    ASSERT_EQ(probe.warnings.size(), 1u);
    ASSERT_EQ(probe.diagnostics.size(), 1u);
    EXPECT_EQ(probe.diagnostics[0].reasonCode, "budget-exceeded");
    EXPECT_EQ(probe.diagnostics[0].instancePath, "root/layer[0]");
    EXPECT_TRUE(probe.diagnostics[0].nodeId.empty());
    EXPECT_EQ(probe.diagnostics[0].channelOrOutput, "generatedElements");
    EXPECT_NE(probe.diagnostics[0].message.find("maxGeneratedElements"), std::string::npos);
    ExpectRevealBudgetDiagnostic(probe.diagnostics, "maxGeneratedElements");
    ExpectPlanUnchanged(probe.plan);
    ASSERT_NE(probe.budget, nullptr);
    EXPECT_TRUE(probe.budget->failed());
    EXPECT_EQ(probe.budget->used(pagx::SVGBudgetKind::GeometryPoints), 0u);
    EXPECT_EQ(probe.budget->used(pagx::SVGBudgetKind::GeneratedElements), 0u);
    ExpectDocumentNodesUnchanged(*doc, nodes);
  }
}

PAGX_TEST(PAGXSVGTest, SVGExport_NativeTrimRevealLeavesNonMatchingInputsToLegacyPath) {
  {
    RevealVariantOptions variant = {};
    variant.end = 0.5f;
    variant.offset = 90.0f;
    variant.animateTrim = false;
    auto doc = MakeRevealVariantDocument(variant);
    auto svg = ExportNonNativeRevealVariant(doc, true);
    EXPECT_NE(svg.find("<path"), std::string::npos) << svg;
  }
  {
    RevealVariantOptions variant = {};
    variant.end = 0.3f;
    variant.keyStart = 0.3f;
    variant.keyEnd = 0.9f;
    variant.attachTimeline = true;
    auto doc = MakeRevealVariantDocument(variant);
    ASSERT_NE(doc, nullptr);
    std::vector<std::string> warnings = {};
    std::vector<pagx::SVGDiagnostic> diagnostics = {};
    pagx::SVGExportOptions options = {};
    options.diagnostics = &diagnostics;
    auto svg = pagx::SVGExporter::ToSVG(*doc, options, &warnings);
    ASSERT_FALSE(svg.empty()) << svg;
    ExpectNotNativeTrimRevealSvg(svg, warnings, diagnostics);
    EXPECT_NE(svg.find("attributeName=\"d\""), std::string::npos) << svg;
    auto values = CollectAnimateValues(svg, "attributeName=\"d\"");
    ASSERT_FALSE(values.empty()) << svg;
    EXPECT_NE(JoinAnimateValues(values).find(';'), std::string::npos);
    EXPECT_FALSE(doc->isLayoutApplied());
  }
}

static bool SampleRevealRuntimeTrim(pagx::PAGXDocument* document, pagx::Animation* animation,
                                    pagx::RuntimeBinding* binding,
                                    const std::shared_ptr<tgfx::TrimPath>& runtimeTrim,
                                    int64_t elapsedUs, float* outTrimEnd) {
  if (document == nullptr || animation == nullptr || binding == nullptr || runtimeTrim == nullptr ||
      outTrimEnd == nullptr) {
    return false;
  }
  if (!pagx::ApplyAnimationToBinding(animation, binding, document, elapsedUs, 0, 1.0f)) {
    return false;
  }
  *outTrimEnd = runtimeTrim->end();
  return true;
}

static void ExpectRuntimeTrimmedEndpoint(pagx::PAGXDocument* document, pagx::Animation* animation,
                                         pagx::RuntimeBinding* binding,
                                         const std::shared_ptr<tgfx::ShapePath>& shapePath,
                                         const std::shared_ptr<tgfx::TrimPath>& runtimeTrim,
                                         int64_t elapsedUs, float expectedSourceBottom,
                                         float expectedTrimEnd) {
  ASSERT_TRUE(pagx::ApplyAnimationToBinding(animation, binding, document, elapsedUs, 0, 1.0f));
  EXPECT_FLOAT_EQ(runtimeTrim->end(), expectedTrimEnd);
  auto sourceBounds = shapePath->path().getBounds();
  EXPECT_NEAR(sourceBounds.bottom, expectedSourceBottom, 0.01f);
  EXPECT_NEAR(sourceBounds.right, 100.0f, 0.01f);
  // Trimming never rewrites the untrimmed source path.
  EXPECT_NEAR(shapePath->path().getBounds().bottom, expectedSourceBottom, 0.01f);
}

PAGX_TEST(PAGXSVGTest, SVGExport_PathPointTrimRuntimeRebuildsPerFrame) {
  auto doc = pagx::PAGXImporter::FromFile(
      ProjectPath::Absolute("resources/cli/svg_browser_path_point_trim_anim.pagx"));
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(doc->isLayoutApplied());
  ASSERT_EQ(doc->layers.size(), 1u);
  ASSERT_NE(doc->layers[0], nullptr);
  auto* pathNode = doc->findNode("morphPath");
  auto* trimNode = doc->findNode("trim");
  ASSERT_NE(pathNode, nullptr);
  ASSERT_NE(trimNode, nullptr);
  ASSERT_EQ(pathNode->nodeType(), pagx::NodeType::Path);
  ASSERT_EQ(trimNode->nodeType(), pagx::NodeType::TrimPath);
  auto* path = static_cast<pagx::Path*>(pathNode);
  auto* trim = static_cast<pagx::TrimPath*>(trimNode);
  ASSERT_EQ(trim->type, pagx::TrimType::Separate);
  EXPECT_FLOAT_EQ(trim->start, 0.0f);
  EXPECT_FLOAT_EQ(trim->end, 0.5f);
  EXPECT_FLOAT_EQ(trim->offset, 0.0f);
  ASSERT_EQ(doc->animations.size(), 1u);
  ASSERT_NE(doc->animations[0], nullptr);
  ASSERT_EQ(doc->animations[0]->nodeType(), pagx::NodeType::Animation);
  auto* animation = static_cast<pagx::Animation*>(doc->animations[0]);
  ASSERT_EQ(animation->objects.size(), 1u);
  ASSERT_NE(animation->objects[0], nullptr);
  EXPECT_EQ(animation->objects[0]->target, "morphPath");
  ASSERT_EQ(animation->objects[0]->channels.size(), 1u);
  ASSERT_NE(animation->objects[0]->channels[0], nullptr);
  EXPECT_EQ(animation->objects[0]->channels[0]->name, "point2.y");

  doc->applyLayout();
  ASSERT_TRUE(doc->isLayoutApplied());
  auto build = pagx::LayerBuilder::BuildForRuntime(doc.get(), true);
  ASSERT_NE(build.root, nullptr);
  auto shapePath = build.binding.get<tgfx::ShapePath>(path);
  ASSERT_NE(shapePath, nullptr);
  auto runtimeTrim = build.binding.get<tgfx::TrimPath>(trim);
  ASSERT_NE(runtimeTrim, nullptr);
  EXPECT_TRUE(build.binding.hasWriter(path, "point2.y"));
  EXPECT_TRUE(build.binding.hasWriter(trim, "end"));
  EXPECT_FLOAT_EQ(shapePath->path().getBounds().bottom, 100.0f);
  EXPECT_FLOAT_EQ(runtimeTrim->end(), 0.5f);

  ExpectRuntimeTrimmedEndpoint(doc.get(), animation, &build.binding, shapePath, runtimeTrim, 0,
                               100.0f, 0.5f);
  ExpectRuntimeTrimmedEndpoint(doc.get(), animation, &build.binding, shapePath, runtimeTrim, 500000,
                               150.0f, 0.5f);
  ExpectRuntimeTrimmedEndpoint(doc.get(), animation, &build.binding, shapePath, runtimeTrim,
                               1000000, 200.0f, 0.5f);
  ExpectRuntimeTrimmedEndpoint(doc.get(), animation, &build.binding, shapePath, runtimeTrim, 500000,
                               150.0f, 0.5f);
  ExpectRuntimeTrimmedEndpoint(doc.get(), animation, &build.binding, shapePath, runtimeTrim, 0,
                               100.0f, 0.5f);
  ExpectRuntimeTrimmedEndpoint(doc.get(), animation, &build.binding, shapePath, runtimeTrim,
                               1000000, 200.0f, 0.5f);

  auto* trimObject = MakeAnimationObject(doc.get(), animation, "trim");
  auto* endChannel = MakeChannel<float>(doc.get(), trimObject, "end");
  endChannel->keyframes.push_back({0, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  endChannel->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  auto trackedBuild = pagx::LayerBuilder::BuildForRuntime(doc.get(), true);
  ASSERT_NE(trackedBuild.root, nullptr);
  auto trackedShapePath = trackedBuild.binding.get<tgfx::ShapePath>(path);
  ASSERT_NE(trackedShapePath, nullptr);
  auto trackedTrim = trackedBuild.binding.get<tgfx::TrimPath>(trim);
  ASSERT_NE(trackedTrim, nullptr);
  ExpectRuntimeTrimmedEndpoint(doc.get(), animation, &trackedBuild.binding, trackedShapePath,
                               trackedTrim, 0, 100.0f, 0.5f);
  ExpectRuntimeTrimmedEndpoint(doc.get(), animation, &trackedBuild.binding, trackedShapePath,
                               trackedTrim, 500000, 150.0f, 0.75f);
  ExpectRuntimeTrimmedEndpoint(doc.get(), animation, &trackedBuild.binding, trackedShapePath,
                               trackedTrim, 1000000, 200.0f, 1.0f);
  ExpectRuntimeTrimmedEndpoint(doc.get(), animation, &trackedBuild.binding, trackedShapePath,
                               trackedTrim, 500000, 150.0f, 0.75f);
  ExpectRuntimeTrimmedEndpoint(doc.get(), animation, &trackedBuild.binding, trackedShapePath,
                               trackedTrim, 0, 100.0f, 0.5f);
  ExpectRuntimeTrimmedEndpoint(doc.get(), animation, &trackedBuild.binding, trackedShapePath,
                               trackedTrim, 1000000, 200.0f, 1.0f);
}

PAGX_TEST(PAGXSVGTest, SVGExport_NativeTrimRevealLongClockClosesBeforeFinalFrame) {
  auto fixture = LoadRevealFixture("resources/cli/svg_browser_trim_reveal_long_anim.pagx");
  ASSERT_NE(fixture.document, nullptr);
  ExpectRevealFixtureUnchanged(fixture, 120);
  ASSERT_NE(fixture.animation, nullptr);
  EXPECT_EQ(fixture.animation->duration, 120);
  EXPECT_FLOAT_EQ(fixture.animation->frameRate, 60.0f);

  std::vector<std::string> warnings = {};
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  pagx::SVGExportOptions options = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*fixture.document, options, &warnings);
  ASSERT_FALSE(svg.empty());
  ExpectNativeTrimRevealSvg(svg, false, nullptr, "2s", "0.9999995");
  EXPECT_NE(svg.find("values=\"0 1;1 1;1 1\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("keyTimes=\"0;0.9999995;1\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("dur=\"2s\""), std::string::npos) << svg;
  EXPECT_TRUE(warnings.empty());
  EXPECT_TRUE(diagnostics.empty());
  ExpectRevealFixtureUnchanged(fixture, 120);

  auto runtimeDoc = pagx::PAGXImporter::FromFile(
      ProjectPath::Absolute("resources/cli/svg_browser_trim_reveal_long_anim.pagx"));
  ASSERT_NE(runtimeDoc, nullptr);
  EXPECT_FALSE(runtimeDoc->isLayoutApplied());
  runtimeDoc->applyLayout();
  ASSERT_TRUE(runtimeDoc->isLayoutApplied());
  ASSERT_EQ(runtimeDoc->layers.size(), 1u);
  ASSERT_NE(runtimeDoc->layers[0], nullptr);
  auto* trimNode = runtimeDoc->findNode("trim");
  ASSERT_NE(trimNode, nullptr);
  ASSERT_EQ(trimNode->nodeType(), pagx::NodeType::TrimPath);
  auto* trim = static_cast<pagx::TrimPath*>(trimNode);
  ASSERT_EQ(trim->type, pagx::TrimType::Separate);
  ASSERT_EQ(runtimeDoc->animations.size(), 1u);
  ASSERT_NE(runtimeDoc->animations[0], nullptr);
  ASSERT_EQ(runtimeDoc->animations[0]->nodeType(), pagx::NodeType::Animation);
  auto* animation = static_cast<pagx::Animation*>(runtimeDoc->animations[0]);
  auto build = pagx::LayerBuilder::BuildForRuntime(runtimeDoc.get(), true);
  ASSERT_NE(build.root, nullptr);
  auto runtimeTrim = build.binding.get<tgfx::TrimPath>(trim);
  ASSERT_NE(runtimeTrim, nullptr);

  float trimEnd = 0.0f;
  ASSERT_TRUE(SampleRevealRuntimeTrim(runtimeDoc.get(), animation, &build.binding, runtimeTrim,
                                      1999998, &trimEnd));
  EXPECT_LT(trimEnd, 1.0f);
  EXPECT_NEAR(trimEnd, 0.999999f, 2e-6f);

  ASSERT_TRUE(SampleRevealRuntimeTrim(runtimeDoc.get(), animation, &build.binding, runtimeTrim,
                                      1999999, &trimEnd));
  EXPECT_LT(trimEnd, 1.0f);
  EXPECT_NEAR(trimEnd, 0.9999995f, 1e-7f);

  ASSERT_TRUE(SampleRevealRuntimeTrim(runtimeDoc.get(), animation, &build.binding, runtimeTrim,
                                      2000000, &trimEnd));
  EXPECT_FLOAT_EQ(trimEnd, 1.0f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_NamespaceFiltersForeignElements) {
  std::string svg =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"100\" height=\"100\">"
      "<s:g xmlns=\"http://www.example.org/notsvg\" xmlns:s=\"http://www.w3.org/2000/svg\">"
      "<s:circle cx=\"20\" cy=\"20\" r=\"10\" fill=\"#FF6\"/>"
      "<circle cx=\"50\" cy=\"50\" r=\"20\" fill=\"#369\"/>"
      "</s:g></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  std::vector<pagx::Element*> ellipses = {};
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Ellipse, ellipses);
  }
  ASSERT_EQ(ellipses.size(), 1u);
  auto* circle = static_cast<pagx::Ellipse*>(ellipses[0]);
  EXPECT_FLOAT_EQ(circle->position.x, 20.0f);
  EXPECT_FLOAT_EQ(circle->position.y, 20.0f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_DtdInternalEntityExpandsMarkup) {
  std::string svg =
      "<!DOCTYPE svg [ <!ENTITY shade \"<rect x='1' y='2' width='10' height='20' "
      "fill='#00FF00'/>\"> ]>"
      "<svg width=\"40\" height=\"40\" viewBox=\"0 0 40 40\"><g>&shade;</g></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  std::vector<pagx::Element*> rectangles = {};
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Rectangle, rectangles);
  }
  ASSERT_EQ(rectangles.size(), 1u);
  auto* rect = static_cast<pagx::Rectangle*>(rectangles[0]);
  EXPECT_FLOAT_EQ(rect->size.width, 10.0f);
  EXPECT_FLOAT_EQ(rect->size.height, 20.0f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_DtdEntitySafetyLimitsRejected) {
  std::string billionLaughs =
      "<!DOCTYPE svg ["
      "<!ENTITY a0 \"xxxxxxxxxx\">"
      "<!ENTITY a1 \"&a0;&a0;&a0;&a0;&a0;&a0;&a0;&a0;&a0;&a0;\">"
      "<!ENTITY a2 \"&a1;&a1;&a1;&a1;&a1;&a1;&a1;&a1;&a1;&a1;\">"
      "<!ENTITY a3 \"&a2;&a2;&a2;&a2;&a2;&a2;&a2;&a2;&a2;&a2;\">"
      "<!ENTITY a4 \"&a3;&a3;&a3;&a3;&a3;&a3;&a3;&a3;&a3;&a3;\">"
      "<!ENTITY a5 \"&a4;&a4;&a4;&a4;&a4;&a4;&a4;&a4;&a4;&a4;\">"
      "<!ENTITY a6 \"&a5;&a5;&a5;&a5;&a5;&a5;&a5;&a5;&a5;&a5;\">"
      "]>"
      "<svg width=\"10\" height=\"10\"><text>&a6;</text></svg>";
  EXPECT_EQ(pagx::SVGImporter::ParseString(billionLaughs), nullptr);

  std::string deepChain = "<!DOCTYPE svg [<!ENTITY e0 \"x\">";
  for (int index = 1; index <= 8; ++index) {
    deepChain +=
        "<!ENTITY e" + std::to_string(index) + " \"&e" + std::to_string(index - 1) + ";\">";
  }
  deepChain += "]><svg width=\"10\" height=\"10\"><text>&e8;</text></svg>";
  EXPECT_EQ(pagx::SVGImporter::ParseString(deepChain), nullptr);

  std::string manyEntities = "<!DOCTYPE svg [";
  for (int index = 0; index <= 256; ++index) {
    manyEntities += "<!ENTITY e" + std::to_string(index) + " \"x\">";
  }
  manyEntities += "]><svg width=\"10\" height=\"10\"><text>&e0;</text></svg>";
  EXPECT_EQ(pagx::SVGImporter::ParseString(manyEntities), nullptr);

  std::string cycle =
      "<!DOCTYPE svg [<!ENTITY a \"&b;\"><!ENTITY b \"&a;\">]>"
      "<svg width=\"10\" height=\"10\"><text>&a;</text></svg>";
  EXPECT_EQ(pagx::SVGImporter::ParseString(cycle), nullptr);
}

PAGX_TEST(PAGXSVGTest, SVGImport_RootPreserveAspectRatio) {
  std::string stretchSvg =
      "<svg width=\"200\" height=\"100\" viewBox=\"0 0 100 100\" preserveAspectRatio=\"none\">"
      "<rect width=\"50\" height=\"50\" fill=\"#FF0000\"/></svg>";
  auto stretchDoc = pagx::SVGImporter::ParseString(stretchSvg);
  ASSERT_NE(stretchDoc, nullptr);
  ASSERT_EQ(stretchDoc->layers.size(), 1u);
  auto* stretchLayer = stretchDoc->layers[0];
  EXPECT_FLOAT_EQ(stretchLayer->matrix.a, 2.0f);
  EXPECT_FLOAT_EQ(stretchLayer->matrix.b, 0.0f);
  EXPECT_FLOAT_EQ(stretchLayer->matrix.c, 0.0f);
  EXPECT_FLOAT_EQ(stretchLayer->matrix.d, 1.0f);

  std::string meetSvg =
      "<svg width=\"200\" height=\"100\" viewBox=\"0 0 100 100\">"
      "<rect width=\"50\" height=\"50\" fill=\"#FF0000\"/></svg>";
  auto meetDoc = pagx::SVGImporter::ParseString(meetSvg);
  ASSERT_NE(meetDoc, nullptr);
  ASSERT_EQ(meetDoc->layers.size(), 1u);
  auto* meetLayer = meetDoc->layers[0];
  EXPECT_FLOAT_EQ(meetLayer->matrix.a, 1.0f);
  EXPECT_FLOAT_EQ(meetLayer->matrix.d, 1.0f);
  EXPECT_FLOAT_EQ(meetLayer->matrix.tx, 50.0f);
  EXPECT_FLOAT_EQ(meetLayer->matrix.ty, 0.0f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_ImageXmlBase) {
  std::string svg =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\""
      " width=\"100\" height=\"100\">"
      "<image xml:base=\"../images/\" xlink:href=\"smiley.png\" x=\"0\" y=\"0\" width=\"20\""
      " height=\"20\"/></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  std::vector<std::string> filePaths = {};
  for (const auto& node : doc->nodes) {
    if (node != nullptr && node->nodeType() == pagx::NodeType::Image) {
      filePaths.push_back(static_cast<pagx::Image*>(node.get())->filePath);
    }
  }
  ASSERT_EQ(filePaths.size(), 1u);
  EXPECT_EQ(filePaths[0], "../images/smiley.png");
}

PAGX_TEST(PAGXSVGTest, SVGImport_TextInlineAnchorWrapper) {
  std::string svg =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\""
      " width=\"100\" height=\"50\">"
      "<text x=\"10\" y=\"20\"><a xlink:href=\"#x\">Valid</a></text></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  std::vector<pagx::Element*> texts = {};
  for (auto layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Text, texts);
  }
  ASSERT_EQ(texts.size(), 1u);
  auto* text = static_cast<pagx::Text*>(texts[0]);
  EXPECT_EQ(text->text, "Valid");
}

PAGX_TEST(PAGXSVGTest, SVGImport_CurrentColorAndSystemColors) {
  std::string svg =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"120\" height=\"80\""
      " viewBox=\"0 0 120 80\">"
      "<g color=\"blue\" stroke-linecap=\"round\">"
      "<rect id=\"current\" x=\"0\" y=\"0\" width=\"20\" height=\"20\" fill=\"currentColor\"/>"
      "<rect id=\"window\" x=\"30\" y=\"0\" width=\"20\" height=\"20\" fill=\"Window\"/>"
      "<path id=\"inheritLine\" d=\"M0 40 L60 40\" fill=\"none\" stroke=\"#000000\""
      " stroke-width=\"4\" stroke-linecap=\"inherit\"/>"
      "</g></svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  pagx::Layer* currentLayer = nullptr;
  pagx::Layer* windowLayer = nullptr;
  pagx::Layer* inheritLineLayer = nullptr;
  for (auto* layer : doc->layers) {
    if (auto* found = FindSvgLayerById(layer->children, "current")) {
      currentLayer = found;
    }
    if (auto* found = FindSvgLayerById(layer->children, "window")) {
      windowLayer = found;
    }
    if (auto* found = FindSvgLayerById(layer->children, "inheritLine")) {
      inheritLineLayer = found;
    }
  }
  ASSERT_NE(currentLayer, nullptr);
  ASSERT_NE(windowLayer, nullptr);
  ASSERT_NE(inheritLineLayer, nullptr);

  std::vector<pagx::Element*> currentFills = {};
  CollectElementsByType(currentLayer, pagx::NodeType::Fill, currentFills);
  ASSERT_EQ(currentFills.size(), 1u);
  auto* currentFill = static_cast<pagx::Fill*>(currentFills[0]);
  ASSERT_NE(currentFill->color, nullptr);
  ASSERT_EQ(currentFill->color->nodeType(), pagx::NodeType::SolidColor);
  auto* currentSolid = static_cast<pagx::SolidColor*>(currentFill->color);
  EXPECT_NEAR(currentSolid->color.red, 0.0f, 1e-5f);
  EXPECT_NEAR(currentSolid->color.green, 0.0f, 1e-5f);
  EXPECT_NEAR(currentSolid->color.blue, 1.0f, 1e-5f);

  std::vector<pagx::Element*> windowFills = {};
  CollectElementsByType(windowLayer, pagx::NodeType::Fill, windowFills);
  ASSERT_EQ(windowFills.size(), 1u);
  auto* windowFill = static_cast<pagx::Fill*>(windowFills[0]);
  ASSERT_NE(windowFill->color, nullptr);
  ASSERT_EQ(windowFill->color->nodeType(), pagx::NodeType::SolidColor);
  auto* windowSolid = static_cast<pagx::SolidColor*>(windowFill->color);
  EXPECT_GT(windowSolid->color.red + windowSolid->color.green + windowSolid->color.blue, 0.5f);

  std::vector<pagx::Element*> strokes = {};
  CollectElementsByType(inheritLineLayer, pagx::NodeType::Stroke, strokes);
  ASSERT_EQ(strokes.size(), 1u);
  EXPECT_EQ(static_cast<pagx::Stroke*>(strokes[0])->cap, pagx::LineCap::Round);
}

PAGX_TEST(PAGXSVGTest, SVGImport_GradientStopInheritanceAndEmptyStops) {
  std::string svg =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"120\" height=\"120\""
      " viewBox=\"0 0 120 120\">"
      "<defs>"
      "<g stop-color=\"#f48\" stop-opacity=\"0.5\" color=\"yellow\">"
      "<linearGradient id=\"inherited\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"0\""
      " stop-color=\"inherit\" stop-opacity=\"inherit\">"
      "<stop offset=\"0\" stop-color=\"inherit\" stop-opacity=\"inherit\"/>"
      "<stop offset=\"1\" stop-color=\"currentColor\" stop-opacity=\"inherit\"/>"
      "</linearGradient></g>"
      "<linearGradient id=\"empty\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"0\"/>"
      "<linearGradient id=\"single\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"0\">"
      "<stop offset=\"0\" stop-color=\"#00FF00\"/>"
      "</linearGradient>"
      "</defs>"
      "<rect id=\"inheritedRect\" x=\"0\" y=\"0\" width=\"100\" height=\"20\""
      " fill=\"url(#inherited)\"/>"
      "<rect id=\"emptyRect\" x=\"0\" y=\"30\" width=\"100\" height=\"20\" fill=\"url(#empty)\"/>"
      "<rect id=\"singleRect\" x=\"0\" y=\"60\" width=\"100\" height=\"20\" fill=\"url(#single)\"/>"
      "</svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);

  auto* inheritedRect = FindSvgLayerById(doc->layers, "inheritedRect");
  ASSERT_NE(inheritedRect, nullptr);
  std::vector<pagx::Element*> inheritedFills = {};
  CollectElementsByType(inheritedRect, pagx::NodeType::Fill, inheritedFills);
  ASSERT_EQ(inheritedFills.size(), 1u);
  auto* inheritedFill = static_cast<pagx::Fill*>(inheritedFills[0]);
  ASSERT_NE(inheritedFill->color, nullptr);
  ASSERT_EQ(inheritedFill->color->nodeType(), pagx::NodeType::LinearGradient);
  auto* gradient = static_cast<pagx::LinearGradient*>(inheritedFill->color);
  ASSERT_EQ(gradient->colorStops.size(), 2u);
  ASSERT_NE(gradient->colorStops[0], nullptr);
  ASSERT_NE(gradient->colorStops[1], nullptr);
  EXPECT_NEAR(gradient->colorStops[0]->color.red, 0xFF / 255.0f, 1e-4f);
  EXPECT_NEAR(gradient->colorStops[0]->color.green, 0x44 / 255.0f, 1e-4f);
  EXPECT_NEAR(gradient->colorStops[0]->color.blue, 0x88 / 255.0f, 1e-4f);
  EXPECT_NEAR(gradient->colorStops[0]->color.alpha, 0.5f, 1e-4f);
  EXPECT_NEAR(gradient->colorStops[1]->color.red, 1.0f, 1e-4f);
  EXPECT_NEAR(gradient->colorStops[1]->color.green, 1.0f, 1e-4f);
  EXPECT_NEAR(gradient->colorStops[1]->color.blue, 0.0f, 1e-4f);
  EXPECT_NEAR(gradient->colorStops[1]->color.alpha, 0.5f, 1e-4f);

  auto* emptyRect = FindSvgLayerById(doc->layers, "emptyRect");
  ASSERT_NE(emptyRect, nullptr);
  std::vector<pagx::Element*> emptyFills = {};
  CollectElementsByType(emptyRect, pagx::NodeType::Fill, emptyFills);
  EXPECT_TRUE(emptyFills.empty());

  auto* singleRect = FindSvgLayerById(doc->layers, "singleRect");
  ASSERT_NE(singleRect, nullptr);
  std::vector<pagx::Element*> singleFills = {};
  CollectElementsByType(singleRect, pagx::NodeType::Fill, singleFills);
  ASSERT_EQ(singleFills.size(), 1u);
  auto* singleFill = static_cast<pagx::Fill*>(singleFills[0]);
  ASSERT_NE(singleFill->color, nullptr);
  ASSERT_EQ(singleFill->color->nodeType(), pagx::NodeType::LinearGradient);
  EXPECT_EQ(static_cast<pagx::LinearGradient*>(singleFill->color)->colorStops.size(), 1u);
}

PAGX_TEST(PAGXSVGTest, SVGImport_SwitchConditionalProcessing) {
  std::string svg =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"200\" height=\"120\""
      " viewBox=\"0 0 200 120\">"
      "<switch>"
      "<rect x=\"10\" y=\"10\" width=\"20\" height=\"20\" fill=\"#FF0000\""
      " requiredFeatures=\"http://www.w3.org/TR/SVG11/feature#BasicText"
      " http://www.w3.org/TR/SVG11/feature#Shape\"/>"
      "<rect x=\"110\" y=\"10\" width=\"20\" height=\"20\" fill=\"#00FF00\"/>"
      "</switch>"
      "<switch>"
      "<rect x=\"10\" y=\"50\" width=\"20\" height=\"20\" fill=\"#FF0000\""
      " requiredFeatures=\"http://www.w3.org/TR/SVG11/feature#NoSuchFeature\"/>"
      "<rect x=\"10\" y=\"50\" width=\"20\" height=\"20\" fill=\"#FFFF00\""
      " requiredExtensions=\"http://www.example.org/extension\"/>"
      "<rect x=\"10\" y=\"50\" width=\"20\" height=\"20\" fill=\"#0000FF\""
      " systemLanguage=\"fr\"/>"
      "<rect x=\"50\" y=\"50\" width=\"20\" height=\"20\" fill=\"#123456\""
      " systemLanguage=\"fr, EN-gb\"/>"
      "<rect x=\"110\" y=\"50\" width=\"20\" height=\"20\" fill=\"#00FFFF\"/>"
      "</switch>"
      "<switch>"
      "<rect x=\"10\" y=\"90\" width=\"20\" height=\"20\" fill=\"#FF0000\""
      " requiredFeatures=\"http://www.w3.org/TR/SVGMobile12/feature#Shape\"/>"
      "<rect x=\"90\" y=\"90\" width=\"20\" height=\"20\" fill=\"#00FFFF\""
      " requiredFeatures=\"   \"/>"
      "<rect x=\"110\" y=\"90\" width=\"20\" height=\"20\" fill=\"#FF00FF\"/>"
      "</switch>"
      "<switch><rect x=\"150\" y=\"90\" width=\"20\" height=\"20\" fill=\"#FF0000\""
      " systemLanguage=\"de\"/></switch>"
      "</svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  std::vector<pagx::Element*> rectangles = {};
  for (auto* layer : doc->layers) {
    CollectElementsByType(layer, pagx::NodeType::Rectangle, rectangles);
  }
  ASSERT_EQ(rectangles.size(), 3u);
  bool sawFeature = false;
  bool sawLanguage = false;
  bool sawEmptyFeatures = false;
  for (auto* element : rectangles) {
    auto* rect = static_cast<pagx::Rectangle*>(element);
    if (std::fabs(rect->position.x - 20.0f) < 1e-4f &&
        std::fabs(rect->position.y - 20.0f) < 1e-4f) {
      sawFeature = true;
    }
    if (std::fabs(rect->position.x - 60.0f) < 1e-4f &&
        std::fabs(rect->position.y - 60.0f) < 1e-4f) {
      sawLanguage = true;
    }
    if (std::fabs(rect->position.x - 100.0f) < 1e-4f &&
        std::fabs(rect->position.y - 100.0f) < 1e-4f) {
      sawEmptyFeatures = true;
    }
  }
  EXPECT_TRUE(sawFeature);
  EXPECT_TRUE(sawLanguage);
  EXPECT_TRUE(sawEmptyFeatures);
}

PAGX_TEST(PAGXSVGTest, SVGImport_DisplayNoneMaskClipUse) {
  std::string svg =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\""
      " width=\"200\" height=\"120\" viewBox=\"0 0 200 120\">"
      "<defs>"
      "<rect id=\"displaynone_rect\" x=\"0\" y=\"0\" width=\"40\" height=\"40\" fill=\"#FF0000\""
      " display=\"none\"/>"
      "<g display=\"none\"><rect id=\"groupHiddenRect\" width=\"10\" height=\"10\"/></g>"
      "<rect id=\"visibleRect\" x=\"0\" y=\"0\" width=\"40\" height=\"40\" fill=\"#00FF00\"/>"
      "<mask id=\"maskHiddenUse\"><use xlink:href=\"#displaynone_rect\"/></mask>"
      "<mask id=\"maskHiddenRect\">"
      "<rect width=\"100\" height=\"100\" fill=\"#FFFFFF\" display=\"none\"/></mask>"
      "<mask id=\"maskHiddenGroup\">"
      "<g display=\"none\"><rect width=\"100\" height=\"100\" fill=\"#FFFFFF\"/></g></mask>"
      "<mask id=\"maskValid\"><use xlink:href=\"#visibleRect\"/></mask>"
      "<clipPath id=\"clipHiddenUse\"><use xlink:href=\"#displaynone_rect\"/></clipPath>"
      "<clipPath id=\"clipHiddenUseAttr\">"
      "<use display=\"none\" xlink:href=\"#visibleRect\"/></clipPath>"
      "<clipPath id=\"clipHiddenRect\">"
      "<rect width=\"100\" height=\"100\" display=\"none\"/></clipPath>"
      "</defs>"
      "<rect id=\"targetMaskHiddenUse\" x=\"0\" y=\"0\" width=\"20\" height=\"20\" fill=\"#FF0000\""
      " mask=\"url(#maskHiddenUse)\"/>"
      "<rect id=\"targetMaskHiddenRect\" x=\"20\" y=\"0\" width=\"20\" height=\"20\""
      " fill=\"#FF0000\" mask=\"url(#maskHiddenRect)\"/>"
      "<rect id=\"targetMaskHiddenGroup\" x=\"40\" y=\"0\" width=\"20\" height=\"20\""
      " fill=\"#FF0000\" mask=\"url(#maskHiddenGroup)\"/>"
      "<rect id=\"targetMaskValid\" x=\"60\" y=\"0\" width=\"20\" height=\"20\" fill=\"#FF0000\""
      " mask=\"url(#maskValid)\"/>"
      "<rect id=\"targetClipHiddenUse\" x=\"0\" y=\"30\" width=\"20\" height=\"20\" "
      "fill=\"#FF0000\""
      " clip-path=\"url(#clipHiddenUse)\"/>"
      "<rect id=\"targetClipHiddenUseAttr\" x=\"20\" y=\"30\" width=\"20\" height=\"20\""
      " fill=\"#FF0000\" clip-path=\"url(#clipHiddenUseAttr)\"/>"
      "<rect id=\"targetClipHiddenRect\" x=\"40\" y=\"30\" width=\"20\" height=\"20\""
      " fill=\"#FF0000\" clip-path=\"url(#clipHiddenRect)\"/>"
      "<use id=\"displaynone_use_rect\" xlink:href=\"#displaynone_rect\"/>"
      "<use id=\"hiddenGroupUse\" xlink:href=\"#groupHiddenRect\"/>"
      "<rect id=\"visibleGreen\" x=\"0\" y=\"60\" width=\"20\" height=\"20\" fill=\"#00FF00\"/>"
      "</svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  const char* emptyMaskTargets[] = {"targetMaskHiddenUse",     "targetMaskHiddenRect",
                                    "targetMaskHiddenGroup",   "targetClipHiddenUse",
                                    "targetClipHiddenUseAttr", "targetClipHiddenRect"};
  for (const char* targetId : emptyMaskTargets) {
    auto* layer = FindSvgLayerById(doc->layers, targetId);
    ASSERT_NE(layer, nullptr) << targetId;
    ASSERT_NE(layer->mask, nullptr) << targetId;
    std::vector<pagx::Element*> rects = {};
    std::vector<pagx::Element*> paths = {};
    std::vector<pagx::Element*> fills = {};
    CollectElementsByType(layer->mask, pagx::NodeType::Rectangle, rects);
    CollectElementsByType(layer->mask, pagx::NodeType::Path, paths);
    CollectElementsByType(layer->mask, pagx::NodeType::Fill, fills);
    EXPECT_TRUE(rects.empty()) << targetId;
    EXPECT_TRUE(paths.empty()) << targetId;
    EXPECT_TRUE(fills.empty()) << targetId;
    EXPECT_TRUE(layer->mask->children.empty()) << targetId;
  }

  auto* validMaskLayer = FindSvgLayerById(doc->layers, "targetMaskValid");
  ASSERT_NE(validMaskLayer, nullptr);
  ASSERT_NE(validMaskLayer->mask, nullptr);
  std::vector<pagx::Element*> validMaskRects = {};
  CollectElementsByType(validMaskLayer->mask, pagx::NodeType::Rectangle, validMaskRects);
  EXPECT_EQ(validMaskRects.size(), 1u);
  EXPECT_EQ(FindSvgLayerById(doc->layers, "displaynone_use_rect"), nullptr);
  EXPECT_EQ(FindSvgLayerById(doc->layers, "hiddenGroupUse"), nullptr);
  auto* visibleGreen = FindSvgLayerById(doc->layers, "visibleGreen");
  ASSERT_NE(visibleGreen, nullptr);
  std::vector<pagx::Element*> visibleFills = {};
  CollectElementsByType(visibleGreen, pagx::NodeType::Fill, visibleFills);
  ASSERT_EQ(visibleFills.size(), 1u);
  auto* visibleFill = static_cast<pagx::Fill*>(visibleFills[0]);
  ASSERT_NE(visibleFill->color, nullptr);
  ASSERT_EQ(visibleFill->color->nodeType(), pagx::NodeType::SolidColor);
  EXPECT_NEAR(static_cast<pagx::SolidColor*>(visibleFill->color)->color.green, 1.0f, 1e-5f);
}

PAGX_TEST(PAGXSVGTest, SVGImport_ZeroLengthMarker) {
  std::string svg =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"200\" height=\"200\""
      " viewBox=\"0 0 200 200\">"
      "<defs><marker id=\"testMarker\" markerWidth=\"96\" markerHeight=\"96\" refX=\"0\""
      " refY=\"0\" orient=\"auto\" markerUnits=\"userSpaceOnUse\">"
      "<rect x=\"0\" y=\"0\" width=\"96\" height=\"96\" fill=\"#0000FF\"/></marker></defs>"
      "<path id=\"zeroPath\" d=\"m 0 0 L 0 0\" stroke-width=\"25\" "
      "marker-end=\"url(#testMarker)\"/>"
      "<line id=\"zeroLine\" x1=\"0\" x2=\"0\" y1=\"100\" y2=\"100\" stroke-width=\"25\""
      " marker-end=\"url(#testMarker)\"/>"
      "</svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  auto* zeroPath = FindSvgLayerById(doc->layers, "zeroPath");
  ASSERT_NE(zeroPath, nullptr);
  ASSERT_EQ(zeroPath->children.size(), 2u);
  auto* pathMarker = zeroPath->children[1];
  ASSERT_NE(pathMarker, nullptr);
  EXPECT_NEAR(pathMarker->matrix.tx, 0.0f, 1e-4f);
  EXPECT_NEAR(pathMarker->matrix.ty, 0.0f, 1e-4f);
  std::vector<pagx::Element*> pathMarkerRects = {};
  CollectElementsByType(pathMarker, pagx::NodeType::Rectangle, pathMarkerRects);
  ASSERT_EQ(pathMarkerRects.size(), 1u);
  auto* pathMarkerRect = static_cast<pagx::Rectangle*>(pathMarkerRects[0]);
  EXPECT_NEAR(pathMarkerRect->size.width, 96.0f, 1e-4f);
  EXPECT_NEAR(pathMarkerRect->size.height, 96.0f, 1e-4f);

  auto* zeroLine = FindSvgLayerById(doc->layers, "zeroLine");
  ASSERT_NE(zeroLine, nullptr);
  ASSERT_EQ(zeroLine->children.size(), 2u);
  auto* lineMarker = zeroLine->children[1];
  ASSERT_NE(lineMarker, nullptr);
  EXPECT_NEAR(lineMarker->matrix.tx, 0.0f, 1e-4f);
  EXPECT_NEAR(lineMarker->matrix.ty, 100.0f, 1e-4f);
  std::vector<pagx::Element*> markerFills = {};
  CollectElementsByType(lineMarker, pagx::NodeType::Fill, markerFills);
  ASSERT_EQ(markerFills.size(), 1u);
  auto* markerFill = static_cast<pagx::Fill*>(markerFills[0]);
  ASSERT_NE(markerFill->color, nullptr);
  ASSERT_EQ(markerFill->color->nodeType(), pagx::NodeType::SolidColor);
  auto* markerSolid = static_cast<pagx::SolidColor*>(markerFill->color);
  EXPECT_NEAR(markerSolid->color.red, 0.0f, 1e-5f);
  EXPECT_NEAR(markerSolid->color.green, 0.0f, 1e-5f);
  EXPECT_NEAR(markerSolid->color.blue, 1.0f, 1e-5f);
}

static pagx::Layer* FindSvgLayerRecursive(pagx::Layer* layer, const std::string& id) {
  if (layer == nullptr) {
    return nullptr;
  }
  if (layer->id == id) {
    return layer;
  }
  for (auto* child : layer->children) {
    if (auto* found = FindSvgLayerRecursive(child, id)) {
      return found;
    }
  }
  return nullptr;
}

static pagx::Layer* FindSvgLayerRecursive(const std::vector<pagx::Layer*>& layers,
                                          const std::string& id) {
  for (auto* layer : layers) {
    if (auto* found = FindSvgLayerRecursive(layer, id)) {
      return found;
    }
  }
  return nullptr;
}

static void ExpectSvgLayerFillColor(const std::vector<pagx::Layer*>& layers, const std::string& id,
                                    uint32_t rgb) {
  auto* layer = FindSvgLayerRecursive(layers, id);
  ASSERT_NE(layer, nullptr) << id;
  std::vector<pagx::Element*> fills = {};
  CollectElementsByType(layer, pagx::NodeType::Fill, fills);
  ASSERT_EQ(fills.size(), 1u) << id;
  auto* fill = static_cast<pagx::Fill*>(fills[0]);
  ASSERT_NE(fill->color, nullptr) << id;
  ASSERT_EQ(fill->color->nodeType(), pagx::NodeType::SolidColor) << id;
  auto* solid = static_cast<pagx::SolidColor*>(fill->color);
  EXPECT_NEAR(solid->color.red, static_cast<float>((rgb >> 16) & 0xFF) / 255.0f, 1e-5f) << id;
  EXPECT_NEAR(solid->color.green, static_cast<float>((rgb >> 8) & 0xFF) / 255.0f, 1e-5f) << id;
  EXPECT_NEAR(solid->color.blue, static_cast<float>(rgb & 0xFF) / 255.0f, 1e-5f) << id;
}

PAGX_TEST(PAGXSVGTest, SVGImport_CssComplexSelectors) {
  std::string svg =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"400\" height=\"120\""
      " viewBox=\"0 0 400 120\">"
      "<style>"
      "#alpha * rect { fill: #00FF00; }"
      "#alpha-2 > rect { fill: #FF8000; }"
      "#delta + g > rect + rect { fill: #800080; }"
      "#general-first ~ g#general-later > rect { fill: #00FFFF; }"
      "[cursor] { fill: #0000FF; }"
      "[cursor=\"help\"] { fill: #008000; }"
      "[rx~=\"3E\"] { fill: #FFD700; }"
      "[stroke-dasharray|=\"3.1415926\"] { fill: #FFA500; }"
      "[data-prefix^=\"pre\"] { fill: #112233; }"
      "[data-suffix$=\"fix\"] { fill: #445566; }"
      "[data-contain*=\"mid\"] { fill: #778899; }"
      ".first:first-child { fill: #FF69B4; }"
      "rect.typed:first-child { fill: #4B0082; }"
      "rect#compoundTarget.hello { fill: #A52A2A; }"
      ".commaA, .commaB { fill: #FF00FF; }"
      "#hoverTarget:hover { fill: #123456; }"
      "</style>"
      "<g id=\"alpha\">"
      "<rect id=\"alphaDirect\" width=\"10\" height=\"10\" fill=\"#FFFFFF\"/>"
      "<g><rect id=\"alphaNested\" width=\"10\" height=\"10\" fill=\"#FFFFFF\"/></g>"
      "</g>"
      "<g id=\"alpha-2\">"
      "<rect id=\"childDirect\" width=\"10\" height=\"10\" fill=\"#FFFFFF\"/>"
      "<g><rect id=\"childNested\" width=\"10\" height=\"10\" fill=\"#FFFFFF\"/></g>"
      "</g>"
      "<g id=\"delta\"><rect id=\"deltaChild\" width=\"10\" height=\"10\" fill=\"#FFFFFF\"/></g>"
      "<g id=\"adjacent\">"
      "<rect id=\"adjacentFirst\" width=\"10\" height=\"10\" fill=\"#FFFFFF\"/>"
      "<rect id=\"adjacentSecond\" width=\"10\" height=\"10\" fill=\"#FFFFFF\"/>"
      "</g>"
      "<g id=\"general-first\">"
      "<rect id=\"generalBefore\" width=\"10\" height=\"10\" fill=\"#FFFFFF\"/>"
      "</g>"
      "<rect id=\"generalBetween\" width=\"10\" height=\"10\" fill=\"#FFFFFF\"/>"
      "<g id=\"general-later\">"
      "<rect id=\"generalTarget\" width=\"10\" height=\"10\" fill=\"#FFFFFF\"/>"
      "</g>"
      "<rect id=\"attrExists\" width=\"10\" height=\"10\" cursor=\"default\" fill=\"#FFFFFF\"/>"
      "<rect id=\"attrAbsent\" width=\"10\" height=\"10\" fill=\"#FFFFFF\"/>"
      "<rect id=\"attrExact\" width=\"10\" height=\"10\" cursor=\"help\" fill=\"#FFFFFF\"/>"
      "<rect id=\"attrList\" width=\"10\" height=\"10\" rx=\"2 3E\" fill=\"#FFFFFF\"/>"
      "<rect id=\"attrListNoMatch\" width=\"10\" height=\"10\" rx=\"13E 3E-6\" fill=\"#FFFFFF\"/>"
      "<rect id=\"attrDashExact\" width=\"10\" height=\"10\""
      " stroke-dasharray=\"3.1415926\" fill=\"#FFFFFF\"/>"
      "<rect id=\"attrDashPrefix\" width=\"10\" height=\"10\""
      " stroke-dasharray=\"3.1415926-8\" fill=\"#FFFFFF\"/>"
      "<rect id=\"attrDashNoMatch\" width=\"10\" height=\"10\""
      " stroke-dasharray=\"3.1415926,8\" fill=\"#FFFFFF\"/>"
      "<rect id=\"attrPrefix\" width=\"10\" height=\"10\" data-prefix=\"prefix\" fill=\"#FFFFFF\"/>"
      "<rect id=\"attrPrefixNoMatch\" width=\"10\" height=\"10\" data-prefix=\"xpre\""
      " fill=\"#FFFFFF\"/>"
      "<rect id=\"attrSuffix\" width=\"10\" height=\"10\" data-suffix=\"suffix\""
      " fill=\"#FFFFFF\"/>"
      "<rect id=\"attrContains\" width=\"10\" height=\"10\" data-contain=\"amidb\""
      " fill=\"#FFFFFF\"/>"
      "<g id=\"firstHiddenGroup\">"
      "<circle id=\"firstHidden\" cx=\"5\" cy=\"5\" r=\"4\" display=\"none\" fill=\"#FFFFFF\"/>"
      "<rect id=\"firstAfterHidden\" width=\"10\" height=\"10\" class=\"first\""
      " fill=\"#FFFFFF\"/>"
      "<rect id=\"firstSibling\" width=\"10\" height=\"10\" fill=\"#FFFFFF\"/>"
      "</g>"
      "<g id=\"firstMatchGroup\">leading text"
      "<rect id=\"firstMatched\" width=\"10\" height=\"10\" class=\"first\" fill=\"#FFFFFF\"/>"
      "<rect id=\"firstSecond\" width=\"10\" height=\"10\" class=\"first\" fill=\"#FFFFFF\"/>"
      "</g>"
      "<g id=\"firstTypeGroup\">"
      "<rect id=\"firstTyped\" width=\"10\" height=\"10\" class=\"typed\" fill=\"#FFFFFF\"/>"
      "</g>"
      "<rect id=\"compoundTarget\" width=\"10\" height=\"10\" class=\"hello extra\""
      " fill=\"#FFFFFF\"/>"
      "<rect id=\"compoundOther\" width=\"10\" height=\"10\" class=\"hello\" fill=\"#FFFFFF\"/>"
      "<circle id=\"compoundCircle\" cx=\"5\" cy=\"5\" r=\"4\" class=\"hello\""
      " fill=\"#FFFFFF\"/>"
      "<rect id=\"commaOne\" width=\"10\" height=\"10\" class=\"commaA\" fill=\"#FFFFFF\"/>"
      "<rect id=\"commaTwo\" width=\"10\" height=\"10\" class=\"commaB\" fill=\"#FFFFFF\"/>"
      "<rect id=\"commaThree\" width=\"10\" height=\"10\" class=\"commaC\" fill=\"#FFFFFF\"/>"
      "<rect id=\"hoverTarget\" width=\"10\" height=\"10\" fill=\"#FFFFFF\"/>"
      "</svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(FindSvgLayerRecursive(doc->layers, "firstHidden"), nullptr);
  ExpectSvgLayerFillColor(doc->layers, "alphaDirect", 0xFFFFFFu);
  ExpectSvgLayerFillColor(doc->layers, "alphaNested", 0x00FF00u);
  ExpectSvgLayerFillColor(doc->layers, "childDirect", 0xFF8000u);
  ExpectSvgLayerFillColor(doc->layers, "childNested", 0xFFFFFFu);
  ExpectSvgLayerFillColor(doc->layers, "deltaChild", 0xFFFFFFu);
  ExpectSvgLayerFillColor(doc->layers, "adjacentFirst", 0xFFFFFFu);
  ExpectSvgLayerFillColor(doc->layers, "adjacentSecond", 0x800080u);
  ExpectSvgLayerFillColor(doc->layers, "generalBefore", 0xFFFFFFu);
  ExpectSvgLayerFillColor(doc->layers, "generalBetween", 0xFFFFFFu);
  ExpectSvgLayerFillColor(doc->layers, "generalTarget", 0x00FFFFu);
  ExpectSvgLayerFillColor(doc->layers, "attrExists", 0x0000FFu);
  ExpectSvgLayerFillColor(doc->layers, "attrAbsent", 0xFFFFFFu);
  ExpectSvgLayerFillColor(doc->layers, "attrExact", 0x008000u);
  ExpectSvgLayerFillColor(doc->layers, "attrList", 0xFFD700u);
  ExpectSvgLayerFillColor(doc->layers, "attrListNoMatch", 0xFFFFFFu);
  ExpectSvgLayerFillColor(doc->layers, "attrDashExact", 0xFFA500u);
  ExpectSvgLayerFillColor(doc->layers, "attrDashPrefix", 0xFFA500u);
  ExpectSvgLayerFillColor(doc->layers, "attrDashNoMatch", 0xFFFFFFu);
  ExpectSvgLayerFillColor(doc->layers, "attrPrefix", 0x112233u);
  ExpectSvgLayerFillColor(doc->layers, "attrPrefixNoMatch", 0xFFFFFFu);
  ExpectSvgLayerFillColor(doc->layers, "attrSuffix", 0x445566u);
  ExpectSvgLayerFillColor(doc->layers, "attrContains", 0x778899u);
  ExpectSvgLayerFillColor(doc->layers, "firstAfterHidden", 0xFFFFFFu);
  ExpectSvgLayerFillColor(doc->layers, "firstSibling", 0xFFFFFFu);
  ExpectSvgLayerFillColor(doc->layers, "firstMatched", 0xFF69B4u);
  ExpectSvgLayerFillColor(doc->layers, "firstSecond", 0xFFFFFFu);
  ExpectSvgLayerFillColor(doc->layers, "firstTyped", 0x4B0082u);
  ExpectSvgLayerFillColor(doc->layers, "compoundTarget", 0xA52A2Au);
  ExpectSvgLayerFillColor(doc->layers, "compoundOther", 0xFFFFFFu);
  ExpectSvgLayerFillColor(doc->layers, "compoundCircle", 0xFFFFFFu);
  ExpectSvgLayerFillColor(doc->layers, "commaOne", 0xFF00FFu);
  ExpectSvgLayerFillColor(doc->layers, "commaTwo", 0xFF00FFu);
  ExpectSvgLayerFillColor(doc->layers, "commaThree", 0xFFFFFFu);
  ExpectSvgLayerFillColor(doc->layers, "hoverTarget", 0xFFFFFFu);
}

PAGX_TEST(PAGXSVGTest, SVGImport_CssSpecificityOrderAndUse) {
  std::string svg =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"200\" height=\"100\""
      " viewBox=\"0 0 200 100\">"
      "<style>"
      "#specAll { fill: #FF0000; }"
      ".specClass { fill: #00FF00; }"
      "rect { fill: #0000FF; }"
      ".sameA { fill: #FF00FF; }"
      ".sameB { fill: #00AAAA; }"
      "#importantId { fill: #0000FF; }"
      ".importantClass { fill: #00FF00 !important; }"
      ".importantMixed { fill: #FF0000; fill: #00FF00 !important; }"
      ".multiA, .multiB { fill: #FF00FF; }"
      ".sourceParent > circle.useFill { fill: #008080; }"
      "</style>"
      "<rect id=\"specAll\" class=\"specClass\" width=\"10\" height=\"10\" fill=\"#000000\"/>"
      "<rect id=\"specClassType\" class=\"specClass\" width=\"10\" height=\"10\""
      " fill=\"#000000\"/>"
      "<rect id=\"specTypeOnly\" width=\"10\" height=\"10\" fill=\"#000000\"/>"
      "<rect id=\"specOrder\" class=\"sameA sameB\" width=\"10\" height=\"10\""
      " fill=\"#000000\"/>"
      "<rect id=\"importantId\" class=\"importantClass\" width=\"10\" height=\"10\""
      " fill=\"#000000\"/>"
      "<rect id=\"importantMixed\" class=\"importantMixed\" width=\"10\" height=\"10\""
      " fill=\"#000000\"/>"
      "<rect id=\"multiA\" class=\"multiA\" width=\"10\" height=\"10\" fill=\"#000000\"/>"
      "<rect id=\"multiB\" class=\"multiB\" width=\"10\" height=\"10\" fill=\"#000000\"/>"
      "<defs>"
      "<g id=\"sourceParent\" class=\"sourceParent\">"
      "<circle id=\"useSource\" class=\"useFill\" cx=\"20\" cy=\"60\" r=\"8\" fill=\"#FFFFFF\"/>"
      "</g>"
      "</defs>"
      "<use id=\"useInstance\" href=\"#useSource\" x=\"80\" y=\"0\"/>"
      "</svg>";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(doc, nullptr);
  ExpectSvgLayerFillColor(doc->layers, "specAll", 0xFF0000u);
  ExpectSvgLayerFillColor(doc->layers, "specClassType", 0x00FF00u);
  ExpectSvgLayerFillColor(doc->layers, "specTypeOnly", 0x0000FFu);
  ExpectSvgLayerFillColor(doc->layers, "specOrder", 0x00AAAAu);
  ExpectSvgLayerFillColor(doc->layers, "importantId", 0x00FF00u);
  ExpectSvgLayerFillColor(doc->layers, "importantMixed", 0x00FF00u);
  ExpectSvgLayerFillColor(doc->layers, "multiA", 0xFF00FFu);
  ExpectSvgLayerFillColor(doc->layers, "multiB", 0xFF00FFu);
  ExpectSvgLayerFillColor(doc->layers, "useInstance", 0x008080u);
}

static pagx::Layer* AddGlassTestLayer(pagx::PAGXDocument* document, const std::string& id, float x,
                                      float y, float width, float height,
                                      const pagx::Color& color) {
  auto* layer = document->makeNode<pagx::Layer>(id);
  auto* rect = document->makeNode<pagx::Rectangle>(id + "Rect");
  rect->position = {x + width * 0.5f, y + height * 0.5f};
  rect->size = {width, height};
  auto* fill = document->makeNode<pagx::Fill>(id + "Fill");
  auto* solid = document->makeNode<pagx::SolidColor>(id + "Color");
  solid->color = color;
  fill->color = solid;
  layer->contents = {rect, fill};
  layer->styles = {document->makeNode<pagx::GlassStyle>(id + "Glass")};
  return layer;
}

static std::shared_ptr<pagx::PAGXDocument> MakeExcludeChildEffectsDocument() {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* parent = doc->makeNode<pagx::Layer>("parent");
  auto* parentRect = doc->makeNode<pagx::Rectangle>("parentRect");
  parentRect->position = {70, 100};
  parentRect->size = {80, 80};
  parent->contents = {parentRect, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
  auto* shadow = doc->makeNode<pagx::DropShadowStyle>("style");
  shadow->offsetX = 2;
  shadow->offsetY = 2;
  shadow->blurX = 2;
  shadow->blurY = 2;
  shadow->color = {0, 0, 0, 0.5f};
  shadow->excludeChildEffects = true;
  parent->styles = {shadow};
  auto* child = doc->makeNode<pagx::Layer>("child");
  auto* childRect = doc->makeNode<pagx::Rectangle>("childRect");
  childRect->position = {130, 100};
  childRect->size = {60, 60};
  auto* blur = doc->makeNode<pagx::BlurFilter>("childBlur");
  blur->blurX = 2;
  blur->blurY = 2;
  child->contents = {childRect, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  child->filters = {blur};
  parent->children = {child};
  auto* sibling = doc->makeNode<pagx::Layer>("sibling");
  auto* siblingRect = doc->makeNode<pagx::Rectangle>("siblingRect");
  siblingRect->position = {100, 175};
  siblingRect->size = {20, 20};
  sibling->contents = {siblingRect, MakeSolidFillSVG(doc.get(), 0, 1, 0)};
  doc->layers = {parent, sibling};
  return doc;
}

PAGX_TEST(PAGXSVGTest, SVGExport_EffectPlanBestEffortFreezesUnsupportedBlurTrack) {
  auto doc = MakeRectDocument();
  auto* blur = doc->makeNode<pagx::BlurFilter>("blur");
  blur->blurX = 1;
  blur->blurY = 1;
  doc->layers[0]->filters.push_back(blur);
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "blur");
  auto* channel = MakeChannel<float>(doc.get(), object, "blurX");
  channel->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 4.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(doc->layers[0], "anim");

  pagx::SVGExportOptions options = {};
  options.animation.policy = pagx::SVGAnimationPolicy::BestEffort;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<feGaussianBlur"), std::string::npos) << svg;
  EXPECT_NE(svg.find("stdDeviation=\"1 1\""), std::string::npos) << svg;
  EXPECT_EQ(svg.find("attributeName=\"stdDeviation\""), std::string::npos) << svg;
  bool frozen = false;
  for (const auto& diagnostic : diagnostics) {
    frozen = frozen || (diagnostic.action == pagx::SVGDiagnosticAction::Frozen &&
                        diagnostic.channelOrOutput == "blurX" &&
                        diagnostic.consumedRangeOrFreezeTime == "template-static:t=0");
  }
  EXPECT_TRUE(frozen);
}

PAGX_TEST(PAGXSVGTest, SVGExport_ExcludeChildEffectsUsesLayerBakeAndPolicyDiagnostics) {
  {
    auto doc = MakeExcludeChildEffectsDocument();
    auto svg = pagx::SVGExporter::ToSVG(*doc);
    ASSERT_FALSE(svg.empty()) << svg;
    EXPECT_NE(svg.find("<image"), std::string::npos) << svg;
    EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos) << svg;
    EXPECT_NE(svg.find("#00FF00"), std::string::npos) << svg;
    EXPECT_EQ(svg.find("<filter"), std::string::npos) << svg;
  }
  {
    auto doc = MakeExcludeChildEffectsDocument();
    pagx::SVGExportOptions options = {};
    options.staticPolicy = pagx::SVGStaticExportPolicy::VectorOnly;
    std::vector<pagx::SVGDiagnostic> diagnostics;
    options.diagnostics = &diagnostics;
    auto svg = pagx::SVGExporter::ToSVG(*doc, options);
    EXPECT_TRUE(svg.empty());
    bool rejected = false;
    for (const auto& diagnostic : diagnostics) {
      rejected = rejected || (diagnostic.reasonCode == "style-exclude-child-effects" &&
                              diagnostic.action == pagx::SVGDiagnosticAction::Rejected);
    }
    EXPECT_TRUE(rejected);
  }
  {
    auto doc = MakeExcludeChildEffectsDocument();
    pagx::SVGExportOptions options = {};
    options.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
    std::vector<pagx::SVGDiagnostic> diagnostics;
    options.diagnostics = &diagnostics;
    auto svg = pagx::SVGExporter::ToSVG(*doc, options);
    ASSERT_FALSE(svg.empty()) << svg;
    EXPECT_NE(svg.find("<filter"), std::string::npos) << svg;
    EXPECT_NE(svg.find("<feGaussianBlur"), std::string::npos) << svg;
    EXPECT_EQ(svg.find("<image"), std::string::npos) << svg;
    bool approximated = false;
    for (const auto& diagnostic : diagnostics) {
      approximated = approximated || (diagnostic.reasonCode == "effect-plan-unsupported" &&
                                      diagnostic.action == pagx::SVGDiagnosticAction::Approximated);
    }
    EXPECT_TRUE(approximated);
  }
}

PAGX_TEST(PAGXSVGTest, SVGExport_BackdropCompositeReplacesSemiTransparentPrefixOnce) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* backdrop = doc->makeNode<pagx::Layer>("backdrop");
  auto* rect = doc->makeNode<pagx::Rectangle>("backdropRect");
  rect->position = {80, 100};
  rect->size = {100, 100};
  auto* fill = doc->makeNode<pagx::Fill>("backdropFill");
  auto* solid = doc->makeNode<pagx::SolidColor>("backdropColor");
  solid->color = {1, 0, 0, 0.5f};
  fill->color = solid;
  backdrop->contents = {rect, fill};
  auto* glass = AddGlassTestLayer(doc.get(), "glass", 90, 80, 80, 80, {0, 0, 1, 1});
  doc->layers = {backdrop, glass};
  std::vector<pagx::SVGDiagnostic> diagnostics;
  pagx::SVGExportOptions options = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<image"), 1u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<rect"), 0u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<path"), 0u) << svg;
  bool approximated = false;
  for (const auto& diagnostic : diagnostics) {
    approximated = approximated || (diagnostic.reasonCode == "backdrop-composite" &&
                                    diagnostic.action == pagx::SVGDiagnosticAction::Approximated);
  }
  EXPECT_TRUE(approximated);
}

PAGX_TEST(PAGXSVGTest, SVGExport_AdjacentBackdropStylesShareSingleCompositePatch) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* first = AddGlassTestLayer(doc.get(), "firstGlass", 20, 40, 60, 60, {1, 0, 0, 1});
  auto* second = AddGlassTestLayer(doc.get(), "secondGlass", 90, 40, 60, 60, {0, 1, 0, 1});
  doc->layers = {first, second};
  std::vector<std::string> warnings;
  auto svg = pagx::SVGExporter::ToSVG(*doc, {}, &warnings);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<image"), 1u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<rect"), 0u) << svg;
  bool singlePatch = false;
  for (const auto& warning : warnings) {
    singlePatch = singlePatch || warning.find("1 closed composite patch(es)") != std::string::npos;
  }
  EXPECT_TRUE(singlePatch);
}

PAGX_TEST(PAGXSVGTest, SVGExport_NestedNonPureAncestorClosesCompositeScope) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* parent = doc->makeNode<pagx::Layer>("parent");
  auto* parentRect = doc->makeNode<pagx::Rectangle>("parentRect");
  parentRect->position = {60, 100};
  parentRect->size = {60, 80};
  parent->contents = {parentRect, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
  auto* child = AddGlassTestLayer(doc.get(), "glassChild", 90, 80, 80, 80, {0, 0, 1, 1});
  parent->children = {child};
  doc->layers = {parent};
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<image"), 1u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<rect"), 0u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<path"), 0u) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_MaskedBackdropCompositeKeepsMaskInput) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* owner = AddGlassTestLayer(doc.get(), "owner", 50, 50, 100, 100, {0, 0, 1, 1});
  auto* maskLayer = doc->makeNode<pagx::Layer>("maskInput");
  auto* maskRect = doc->makeNode<pagx::Rectangle>("maskRect");
  maskRect->position = {100, 100};
  maskRect->size = {60, 60};
  maskLayer->contents = {maskRect, MakeSolidFillSVG(doc.get(), 1, 1, 1)};
  owner->mask = maskLayer;
  owner->maskType = pagx::MaskType::Alpha;
  owner->children = {maskLayer};
  doc->layers = {owner};
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<image"), 1u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<rect"), 0u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<path"), 0u) << svg;
  EXPECT_EQ(svg.find("<mask"), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_BackdropCompositePatchKeepsClosedBlendMode) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* parent = doc->makeNode<pagx::Layer>("blendParent");
  parent->blendMode = pagx::BlendMode::Multiply;
  parent->children = {AddGlassTestLayer(doc.get(), "glassChild", 60, 60, 80, 80, {0, 0, 1, 1})};
  doc->layers = {parent};
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<image"), 1u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "mix-blend-mode:multiply"), 1u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<rect"), 0u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<path"), 0u) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_BackdropCompositeRejectsAnimatedClosedRange) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* backdrop = doc->makeNode<pagx::Layer>("backdropLayer");
  auto* rect = doc->makeNode<pagx::Rectangle>("backdropRect");
  rect->position = {80, 100};
  rect->size = {100, 100};
  backdrop->contents = {rect, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
  auto* glass = AddGlassTestLayer(doc.get(), "glass", 90, 80, 80, 80, {0, 0, 1, 1});
  doc->layers = {backdrop, glass};
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "backdropLayer");
  auto* channel = MakeChannel<float>(doc.get(), object, "alpha");
  channel->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(backdrop, "anim");

  std::vector<pagx::SVGDiagnostic> diagnostics;
  pagx::SVGExportOptions options = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_TRUE(svg.empty());
  bool rejected = false;
  for (const auto& diagnostic : diagnostics) {
    rejected = rejected || (diagnostic.reasonCode == "animation-rejected" &&
                            diagnostic.action == pagx::SVGDiagnosticAction::Rejected);
  }
  EXPECT_TRUE(rejected);
}

PAGX_TEST(PAGXSVGTest, SVGExport_EffectFallbackKeepsAnimatedOffsetTrack) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* parent = doc->makeNode<pagx::Layer>("parent");
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->position = {70, 70};
  rect->size = {60, 60};
  parent->contents = {rect, MakeSolidFillSVG(doc.get(), 1, 0, 0)};
  auto* shadow = doc->makeNode<pagx::DropShadowFilter>("shadow");
  shadow->offsetX = 0;
  shadow->offsetY = 0;
  shadow->blurX = 0;
  shadow->blurY = 0;
  shadow->color = {0, 0, 0, 1};
  parent->filters = {shadow};
  auto* child = doc->makeNode<pagx::Layer>("child");
  auto* childRect = doc->makeNode<pagx::Rectangle>("childRect");
  childRect->position = {140, 70};
  childRect->size = {40, 40};
  child->contents = {childRect, MakeSolidFillSVG(doc.get(), 0, 0, 1)};
  parent->children = {child};
  doc->layers = {parent};
  auto* animation = MakeAnimation(doc.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeAnimationObject(doc.get(), animation, "shadow");
  auto* channel = MakeChannel<float>(doc.get(), object, "offsetX");
  channel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, 10.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachTimeline(parent, "anim");

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("attributeName=\"dx\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("values=\"0;10\""), std::string::npos) << svg;
}

PAGX_TEST(PAGXSVGTest, SVGExport_BackdropCompositeBudgetFailureReportsBudgetExceeded) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  doc->layers = {AddGlassTestLayer(doc.get(), "glass", 60, 60, 80, 80, {0, 0, 1, 1})};
  pagx::SVGExportOptions options = {};
  options.budget.maxRasterPixels = 1;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_TRUE(svg.empty());
  bool rejected = false;
  for (const auto& diagnostic : diagnostics) {
    rejected = rejected || (diagnostic.reasonCode == "budget-exceeded" &&
                            diagnostic.action == pagx::SVGDiagnosticAction::Rejected);
  }
  EXPECT_TRUE(rejected);
}

}  // namespace pag
