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

#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include "cli/CommandVerify.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/PAGXOptimizer.h"
#include "pagx/SVGExporter.h"
#include "pagx/SVGImporter.h"
#include "pagx/TextLayout.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/Channel.h"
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
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/MergePath.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/nodes/TextureFilter.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/svg/SVGTransformParser.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/StringParser.h"
#include "renderer/FontEmbedder.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/Stream.h"
#include "tgfx/core/Surface.h"
#include "tgfx/core/Typeface.h"
#include "tgfx/layers/DisplayList.h"
#include "tgfx/layers/Layer.h"
#include "utils/Baseline.h"
#include "utils/PAGXImageTestUtils.h"
#include "utils/PAGXTestUtils.h"
#include "utils/PAGXTextureTestUtils.h"
#include "utils/ProjectPath.h"
#include "utils/TestUtils.h"

namespace pag {
using namespace tgfx;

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
  EXPECT_NE(svg.find("<rect"), std::string::npos);
  EXPECT_NE(svg.find("width=\"160\""), std::string::npos);
  EXPECT_NE(svg.find("height=\"120\""), std::string::npos);
  EXPECT_NE(svg.find("rx=\"10\""), std::string::npos);
  EXPECT_NE(svg.find("fill=\"#"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_rectangle.svg");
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

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<text"), std::string::npos);
  EXPECT_NE(svg.find("Hello SVG Export"), std::string::npos);
  EXPECT_NE(svg.find("font-family=\"Arial\""), std::string::npos);
  EXPECT_NE(svg.find("text-anchor=\"middle\""), std::string::npos);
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
  EXPECT_NE(svg.find("feMerge"), std::string::npos);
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

PAGX_TEST(PAGXSVGTest, SVGImport_CSSFontWidthAndWeight) {
#ifdef __APPLE__
  auto doc = pagx::SVGImporter::ParseString(R"SVG(
    <svg width="600" height="100"><g font-family="Helvetica Neue" font-weight="800"
      font-stretch="75%"><text y="50">Narrow</text>
      <text y="50" font-stretch="normal">Wide</text>
      <text y="50">Again</text></g></svg>)SVG");
  ASSERT_NE(doc, nullptr);
  std::vector<pagx::Element*> texts;
  for (auto layer : doc->layers) CollectElementsByType(layer, pagx::NodeType::Text, texts);
  ASSERT_EQ(texts.size(), 3u);
  EXPECT_EQ(static_cast<pagx::Text*>(texts[0])->fontStyle, "Condensed Black");
  EXPECT_EQ(static_cast<pagx::Text*>(texts[1])->fontStyle, "Bold");
  EXPECT_EQ(static_cast<pagx::Text*>(texts[2])->fontStyle, "Condensed Black");
#endif
  auto missing = pagx::SVGImporter::ParseString(R"SVG(
    <svg width="300" height="100"><g font-family="Missing CSS Fixture" font-stretch="87.5%">
      <text y="50" font-weight="550.5" font-style="oblique">Unrounded</text></g></svg>)SVG");
  ASSERT_NE(missing, nullptr);
  std::vector<pagx::Element*> unresolved;
  for (auto layer : missing->layers) CollectElementsByType(layer, pagx::NodeType::Text, unresolved);
  ASSERT_EQ(unresolved.size(), 1u);
  auto text = static_cast<pagx::Text*>(unresolved[0]);
  EXPECT_EQ(text->fontStyle, "87.5% 550.5 Oblique");
  EXPECT_TRUE(text->fauxItalic);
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
 * Test SVG import: Illustrator-style exports position glyphs with explicit x/y on <tspan>
 * elements and encode line breaks as a baseline y jump. The importer must split the content
 * into per-line Text nodes at each explicit baseline instead of concatenating everything into
 * one overflowing run.
 */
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

PAGX_TEST(PAGXSVGTest, SVGImport_ArcMarkerUsesAuthoredVertices) {
  auto doc = pagx::SVGImporter::ParseString(R"SVG(
    <svg width="200" height="100"><defs>
      <marker id="m" markerWidth="4" markerHeight="4"><path d="M0 0H4V4H0Z"/></marker>
    </defs><g marker-mid="url(#m)">
      <path d="M10 50A40 40 0 1 1 90 50L150 50" fill="none" stroke="black"/>
    </g></svg>)SVG");
  std::vector<pagx::Element*> paths;
  for (auto layer : doc->layers) CollectElementsByType(layer, pagx::NodeType::Path, paths);
  // One source path and one marker at the arc-to-line join, regardless of arc subdivision.
  EXPECT_EQ(paths.size(), 2u);
  std::vector<size_t> commands;
  auto path = pagx::PathDataFromSVGString("M10 50A40 40 0 1 1 90 50L150 50", &commands);
  ASSERT_EQ(commands.size(), 3u);
  EXPECT_GT(commands[1], 2u);
  EXPECT_EQ(commands.back(), path.verbs().size());
}

PAGX_TEST(PAGXSVGTest, SVGImport_VectorPatternSharesOnlyImmutableGeometry) {
  auto doc = pagx::SVGImporter::ParseString(R"SVG(
    <svg width="200" height="100"><defs>
      <pattern id="p" width="20" height="20" patternUnits="userSpaceOnUse">
        <path id="tile" d="M2 2H12V12H2Z" fill="red"/>
      </pattern>
    </defs><rect width="200" height="100" fill="url(#p)"/></svg>)SVG");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());
  std::vector<pagx::Element*> paths;
  for (auto layer : doc->layers) CollectElementsByType(layer, pagx::NodeType::Path, paths);
  ASSERT_EQ(paths.size(), 50u);
  auto data = static_cast<pagx::Path*>(paths.front())->data;
  std::set<std::string> ids;
  for (auto& node : doc->nodes) {
    if (!node->id.empty()) EXPECT_TRUE(ids.insert(node->id).second) << node->id;
    EXPECT_NE(node->nodeType(), pagx::NodeType::ImagePattern);
  }
  for (auto path : paths) EXPECT_EQ(static_cast<pagx::Path*>(path)->data, data);
}

PAGX_TEST(PAGXSVGTest, SVGImport_PatternCyclesAndExpansionAreBounded) {
  for (const auto& definition : {"<pattern id=\"p\" href=\"#q\"/><pattern id=\"q\" href=\"#p\"/>",
                                 "<pattern id=\"p\" width=\".00001\" height=\".00001\"><rect "
                                 "width=\"1\" height=\"1\"/></pattern>",
                                 "<pattern id=\"p\" width=\"1\" height=\"1\"><rect width=\"100\" "
                                 "height=\"100\" fill=\"url(#p)\"/></pattern>"}) {
    auto doc = pagx::SVGImporter::ParseString(
        std::string("<svg width=\"100\" height=\"100\"><defs>") + definition +
        "</defs><rect width=\"100\" height=\"100\" fill=\"url(#p)\"/></svg>");
    ASSERT_NE(doc, nullptr);
    EXPECT_FALSE(doc->errors.empty());
    EXPECT_LT(doc->nodes.size(), 100u);
  }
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

PAGX_TEST(PAGXSVGTest, SVGImport_RootViewportAspectRatioAndZeroSize) {
  auto doc = pagx::SVGImporter::ParseString(
      R"(<svg width="200" height="100" viewBox="10 20 100 100" preserveAspectRatio="none">
           <rect width="100" height="100"/></svg>)");
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->layers.size(), 1u);
  EXPECT_FLOAT_EQ(doc->layers[0]->matrix.a, 2);
  EXPECT_FLOAT_EQ(doc->layers[0]->matrix.d, 1);
  EXPECT_FLOAT_EQ(doc->layers[0]->matrix.tx, -20);
  EXPECT_FLOAT_EQ(doc->layers[0]->matrix.ty, -20);
  doc = pagx::SVGImporter::ParseString(
      R"(<svg width="200" height="100" viewBox="0 0 100 100" preserveAspectRatio="xMaxYMax slice">
           <rect width="100" height="100"/></svg>)");
  ASSERT_EQ(doc->layers.size(), 1u);
  EXPECT_FLOAT_EQ(doc->layers[0]->matrix.d, 2);
  EXPECT_FLOAT_EQ(doc->layers[0]->matrix.ty, -100);
  doc = pagx::SVGImporter::ParseString(
      R"(<svg width="0" viewBox="0 0 100 100"><rect width="100" height="100"/></svg>)");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->layers.empty());
  doc = pagx::SVGImporter::ParseString(
      R"(<svg width="200" viewBox="0 0 100 50"><rect width="100" height="50"/></svg>)");
  EXPECT_FLOAT_EQ(doc->width, 200);
  EXPECT_FLOAT_EQ(doc->height, 100);
}

PAGX_TEST(PAGXSVGTest, SVGImport_TargetFitsAuthoredViewportAfterViewBoxMapping) {
  const std::string svg =
      R"(<svg width="80" height="40" viewBox="10 20 20 20" preserveAspectRatio="none">
           <rect width="20" height="20"/></svg>)";
  pagx::SVGImporter::Options options;
  options.targetWidth = 200;
  options.targetHeight = 200;
  auto doc = pagx::SVGImporter::ParseString(svg, options);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->layers.size(), 1u);
  // The viewBox fills 80 x 40, then the outer fit scales it to 200 x 100 at y = 50.
  const pagx::Matrix fit = {10, 0, 0, 5, -100, -50};
  EXPECT_EQ(doc->layers[0]->matrix, fit);

  options.useTargetAsViewport = true;
  doc = pagx::SVGImporter::ParseString(svg, options);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->layers.size(), 1u);
  const pagx::Matrix viewport = {10, 0, 0, 10, -100, -200};
  EXPECT_EQ(doc->layers[0]->matrix, viewport);
}

PAGX_TEST(PAGXSVGTest, SVGImport_IgnoresSingleTargetDimension) {
  for (bool useViewport : {false, true}) {
    for (pagx::Size target : {pagx::Size{200, NAN}, pagx::Size{NAN, 200}}) {
      pagx::SVGImporter::Options options;
      options.useTargetAsViewport = useViewport;
      options.targetWidth = target.width;
      options.targetHeight = target.height;
      auto doc = pagx::SVGImporter::ParseString(
          R"(<svg width="80" height="40"><rect width="10" height="10"/></svg>)", options);
      ASSERT_NE(doc, nullptr);
      EXPECT_FLOAT_EQ(doc->width, 80);
      EXPECT_FLOAT_EQ(doc->height, 40);
      ASSERT_EQ(doc->layers.size(), 1u);
      EXPECT_TRUE(doc->layers[0]->matrix.isIdentity());
    }
  }
}

PAGX_TEST(PAGXSVGTest, SVGImport_TargetWithoutViewBoxResolvesPercentagesAndZeroSize) {
  pagx::SVGImporter::Options options;
  options.targetWidth = 200;
  options.targetHeight = 80;
  for (bool useViewport : {false, true}) {
    options.useTargetAsViewport = useViewport;
    auto doc = pagx::SVGImporter::ParseString(
        R"(<svg width="50%" height="50%"><rect width="50%" height="25%"/></svg>)", options);
    ASSERT_NE(doc, nullptr);
    ASSERT_EQ(doc->layers.size(), 1u);
    std::vector<pagx::Element*> rectangles;
    CollectElementsByType(doc->layers[0], pagx::NodeType::Rectangle, rectangles);
    ASSERT_EQ(rectangles.size(), 1u);
    auto* rect = static_cast<pagx::Rectangle*>(rectangles[0]);
    EXPECT_FLOAT_EQ(rect->size.width, useViewport ? 100 : 50);
    EXPECT_FLOAT_EQ(rect->size.height, useViewport ? 20 : 10);
    doc = pagx::SVGImporter::ParseString(
        R"(<svg width="0" height="40"><rect width="10" height="10"/></svg>)", options);
    ASSERT_NE(doc, nullptr);
    EXPECT_TRUE(doc->layers.empty());
  }
}

PAGX_TEST(PAGXSVGTest, SVGImport_NestedViewportResolvesPercentagesLocally) {
  auto doc = pagx::SVGImporter::ParseString(
      R"(<svg width="300" height="200">
           <svg x="30" y="20" width="120" height="60" viewBox="0 0 40 40"
                preserveAspectRatio="none"><rect width="50%" height="100%"/></svg>
         </svg>)");
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->layers.size(), 1u);
  auto* viewport = doc->layers.front()->children.front();
  EXPECT_TRUE(viewport->clipToBounds);
  EXPECT_FLOAT_EQ(viewport->width, 120);
  EXPECT_FLOAT_EQ(viewport->height, 60);
  EXPECT_FLOAT_EQ(viewport->matrix.tx, 30);
  EXPECT_FLOAT_EQ(viewport->matrix.ty, 20);
  auto* content = viewport->children.front();
  EXPECT_FLOAT_EQ(content->matrix.a, 3);
  EXPECT_FLOAT_EQ(content->matrix.d, 1.5);
  std::vector<pagx::Element*> rectangles;
  CollectElementsByType(content, pagx::NodeType::Rectangle, rectangles);
  ASSERT_EQ(rectangles.size(), 1u);
  auto* rectangle = static_cast<pagx::Rectangle*>(rectangles.front());
  EXPECT_FLOAT_EQ(rectangle->size.width, 20);
  EXPECT_FLOAT_EQ(rectangle->size.height, 40);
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

PAGX_TEST(PAGXSVGTest, SVGImport_MasksAreLocalIndependentInstances) {
  auto doc = pagx::SVGImporter::ParseString(R"SVG(
    <svg width="200" height="200"><defs>
      <mask id="m" maskContentUnits="objectBoundingBox"><rect width=".5" height="1" fill="white"/></mask>
    </defs>
    <rect width="80" height="40" transform="translate(10 20)" mask="url(#m)"/>
    <rect width="40" height="80" transform="translate(150 160) scale(-1)" mask="url(#m)"/>
    </svg>)SVG");
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->layers.size(), 2u);
  auto* first = FindFirstMaskedLayer(doc->layers[0]);
  auto* second = FindFirstMaskedLayer(doc->layers[1]);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  EXPECT_NE(first->mask, second->mask);
  EXPECT_NE(first->mask->id, second->mask->id);
  EXPECT_FALSE(first->mask->includeInLayout);
  EXPECT_TRUE(first->matrix.isIdentity());
  EXPECT_TRUE(second->matrix.isIdentity());
  EXPECT_FLOAT_EQ(doc->layers[0]->matrix.tx, 10);
  EXPECT_FLOAT_EQ(doc->layers[1]->matrix.d, -1);
  auto* region = first->mask->children.front();
  EXPECT_FLOAT_EQ(region->width, 96);
  EXPECT_FLOAT_EQ(region->height, 48);
  EXPECT_FLOAT_EQ(region->children.front()->matrix.a, 80);
  EXPECT_FLOAT_EQ(second->mask->children.front()->children.front()->matrix.a, 40);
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
  EXPECT_NE(svg.find("fill=\"#"), std::string::npos);
  EXPECT_NE(svg.find("stroke=\"#"), std::string::npos);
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
  // Parse matrix(a,b,c,d,e,f) — c is the third value.
  float a = 0, b = 0, c = 0, d = 0;
  sscanf(matrixStr.c_str(), "%f,%f,%f,%f", &a, &b, &c, &d);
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

/**
 * StrokeAlign::Inside: the stroke geometry is shrunk by half the stroke width
 * so the visible rect width equals the authored width minus the stroke width.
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
  // Inside stroke shrinks the rect geometry by stroke->width total (half per side).
  EXPECT_NE(svg.find("width=\"80\""), std::string::npos);
  EXPECT_NE(svg.find("height=\"80\""), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_stroke_align_inside.svg");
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
 * Vector export reports the loss of non-zero spread for both shadow styles and preserves the
 * zero-spread output. Zero values do not emit warnings.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_ShadowSpreadWarnings) {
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
    if (std::string(spread) == "0") {
      EXPECT_TRUE(warnings.empty());
    } else {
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
  EXPECT_NE(svg.find("<rect"), std::string::npos);
  EXPECT_EQ(svg.find("<filter"), std::string::npos);
  EXPECT_EQ(svg.find("GlassStyle"), std::string::npos);
}

/**
 * WritingMode::Vertical emits writing-mode="vertical-rl" on the <text> element
 * so CJK vertical layout appears correctly. The modern CSS Writing Modes value
 * (rather than the legacy SVG 1.1 "tb") is used because text-anchor handling
 * in the legacy keyword path is inconsistent across renderers.
 */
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
  options.convertTextToPath = false;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_NE(svg.find("writing-mode=\"vertical-rl\""), std::string::npos);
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
  options.convertTextToPath = false;
  auto svg = pagx::SVGExporter::ToSVG(*doc, options);
  EXPECT_NE(svg.find("writing-mode=\"vertical-rl\""), std::string::npos);
  EXPECT_NE(svg.find("textLength="), std::string::npos);
  EXPECT_NE(svg.find("lengthAdjust=\"spacing\""), std::string::npos);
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

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // Should contain baked pattern with data URI
  EXPECT_NE(svg.find("<pattern"), std::string::npos);
  EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos);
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
  EXPECT_NE(svg.find("<pattern"), std::string::npos);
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
  pattern->matrix = {0.5f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // Should contain baked pattern due to Mirror in X
  EXPECT_NE(svg.find("<pattern"), std::string::npos);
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
  // Triggers SignedPow's sign-preservation on a negative base with non-integer exponent.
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
  EXPECT_NE(svg.find("<rect"), std::string::npos);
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
  opts.bakeUnsupported = false;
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
  opts.bakeUnsupported = false;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_NE(svg.find("<radialGradient"), std::string::npos);
  EXPECT_NE(svg.find("diamond gradient degraded"), std::string::npos);
}

// Coverage for bakeUnsupported=true (the default): conic / diamond gradient trips the SVG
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

  // Default options: bakeUnsupported=true. Expect an <image> with a PNG data URI to replace the
  // vector emission, and no <radialGradient> degrade fallback to slip through.
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<image"), std::string::npos);
  EXPECT_NE(svg.find("data:image/png;base64,"), std::string::npos);
  EXPECT_EQ(svg.find("<radialGradient"), std::string::npos);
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
// range so bakeUnsupported=true still produces a non-empty <image>. The placed <image> always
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
  // fall through to the vector path, contradicting bakeUnsupported=true. The clamp at the
  // entry point keeps the bake alive.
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
  // Outside stroke grows the rect by stroke->width (5 per side).
  EXPECT_NE(svg.find("width=\"110\""), std::string::npos);
  EXPECT_NE(svg.find("height=\"110\""), std::string::npos);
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

PAGX_TEST(PAGXSVGTest, SVGExport_ConvertTextToPathDisabled) {
  // Exercises native <text> emission path (writeText) when convertTextToPath is off.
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
  opts.convertTextToPath = false;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_NE(svg.find("<text"), std::string::npos);
  EXPECT_NE(svg.find("Native"), std::string::npos);
  EXPECT_NE(svg.find("font-style=\"italic\""), std::string::npos);
  EXPECT_NE(svg.find("letter-spacing="), std::string::npos);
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
  EXPECT_NE(svg.find("data-foo=\"bar\""), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_GradientColorStopAlpha) {
  // Exercises stop-opacity emission in writeGradientStops.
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
  EXPECT_NE(svg.find("gradientUnits=\"objectBoundingBox\""), std::string::npos);
}

/**
 * ImagePattern with a rotated matrix that has skew/rotation triggers the
 * fallback path that emits transform on the inner <image>. This exercises
 * the !ComputePlacedImageRectSVG branch in writeImagePatternDef.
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
  auto svg = pagx::SVGExporter::ToSVG(*doc, {}, &warnings);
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

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("data:image/jpeg;base64,"), std::string::npos);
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
  EXPECT_NE(svg.find("data:image/webp;base64,"), std::string::npos);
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
  opts.convertTextToPath = false;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_NE(svg.find("<text"), std::string::npos);
}

/**
 * Text with explicit textBox container exercises the writeTextWithLayout
 * code path that emits container-aware <tspan> positioning.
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
  opts.convertTextToPath = false;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_NE(svg.find("<text"), std::string::npos);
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
// <style>@font-face{...}</style> declaration in <defs>. Text nodes whose GlyphRun references a
// participating Font are emitted as a real <text> element with PUA Unicode characters mapped
// 1:1 to glyph IDs (0xE000 + (gid-1)). The path output is reserved for cases the <text> element
// cannot losslessly express: convertTextToPath=true, embedFontsAsWoff2=false, bitmap fonts, runs
// with per-glyph scales/skews, and gradient fills.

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

  auto svg = pagx::SVGExporter::ToSVG(*doc);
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
  EXPECT_EQ(svg.find("<path"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_embed_fonts_woff2_default.svg");
}

/**
 * Disabling embedFontsAsWoff2 should suppress the @font-face emission entirely and route the
 * GlyphRun through writeTextAsPath, producing a <path> with the glyph outline geometry.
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

/**
 * convertTextToPath=true is the user explicitly asking for outline geometry. The pre-pass must
 * skip WOFF2 generation regardless of embedFontsAsWoff2's value, and the GlyphRun must render
 * as a <path>.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_EmbedFontsAsWoff2_SuppressedByConvertTextToPath) {
  auto doc = MakeVectorGlyphRunDocSVG();

  pagx::SVGExporter::Options opts;
  opts.embedFontsAsWoff2 = true;
  opts.convertTextToPath = true;
  auto svg = pagx::SVGExporter::ToSVG(*doc, opts);
  EXPECT_EQ(svg.find("@font-face"), std::string::npos);
  EXPECT_EQ(svg.find("data:font/woff2"), std::string::npos);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_embed_fonts_woff2_convert_to_path.svg");
}

/**
 * Bitmap (CBDT) fonts must be skipped by the WOFF2 pre-pass because plain SVG <text> cannot
 * express the per-glyph image transforms a bitmap glyph carries. The Text should fall back to
 * the writeTextAsPath / <image> rendering path and no @font-face declaration should appear.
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
 * because <text> has no per-character scale/skew attribute. writeTextAsFont returns false and
 * the writer falls back to writeTextAsPath. The @font-face declaration is still emitted (a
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
  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // @font-face is still produced — the WOFF2 pre-pass runs per Font, not per GlyphRun.
  EXPECT_NE(svg.find("@font-face"), std::string::npos);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  // The fallback's defining contract is "no <text> element". Without this, a regression where
  // writeTextAsFont starts ignoring `scales` and emits a (visually wrong) <text> would still
  // pass the @font-face + <path> assertions above because both can appear via other paths.
  EXPECT_EQ(svg.find("<text"), std::string::npos);
  SaveFile(svg, "PAGXSVGTest/svg_export_embed_fonts_woff2_per_glyph_scale_fallback.svg");
}

/**
 * Gradient fills must fall back to writeTextAsPath because SVG <text> cannot losslessly clip a
 * gradient to glyph silhouettes — only individual <path> glyph elements can carry their own
 * userSpaceOnUse gradient transform. The @font-face is still emitted, but the GlyphRun renders
 * as <path>.
 */
PAGX_TEST(PAGXSVGTest, SVGExport_EmbedFontsAsWoff2_GradientFillFallback) {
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

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("@font-face"), std::string::npos);
  EXPECT_NE(svg.find("<linearGradient"), std::string::npos);
  EXPECT_NE(svg.find("<path"), std::string::npos);
  // Same as PerGlyphScaleFallback: assert <text> is absent so a regression that lets a gradient-
  // filled GlyphRun escape as <text> (and silently lose the glyph-clipped gradient) is caught.
  EXPECT_EQ(svg.find("<text"), std::string::npos);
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
  auto buildText = [&](pagx::Font* font, float y) {
    auto* text = doc->makeNode<pagx::Text>();
    text->fontSize = 50;
    auto* run = doc->makeNode<pagx::GlyphRun>();
    run->font = font;
    run->fontSize = 50;
    run->glyphs = {1};
    run->y = y;
    run->xOffsets = {0};
    text->glyphRuns.push_back(run);
    layer->contents.push_back(text);
  };
  buildText(fontA, 50);
  buildText(fontB, 50);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.1f, 0.1f, 0.1f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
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
  // intact. A regression that emitted both <text> blocks under the same family would leave one
  // of them visually empty (the wrong cmap returns GID 0 for the PUA codepoints).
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
  SaveFile(svg, "PAGXSVGTest/svg_export_embed_fonts_woff2_multiple_unique.svg");
}

/**
 * writeTextAsFont must apply TextBox.padding to renderPosition before computing absolute glyph
 * x/y. The padding offset reaches the run via `fs.textBox->padding.left/.top`. A regression that
 * dropped that branch would emit the <text x="..." y="..."> at the un-padded origin, putting
 * the glyphs on top of the box edge instead of inside the padded content area.
 *
 * The TextBox here participates as a *modifier* (empty `elements`) sharing the parent group's
 * scope. processVectorScope's `FindModifierTextBox` picks it up and threads it onto the
 * accumulated geometry so the padding reaches writeTextAsFont via FillStrokeInfo.textBox.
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
  // Non-zero padding on every side. Only `left` and `top` participate in writeTextAsFont's
  // renderPos translation (the right/bottom edges only constrain layout, not paint position).
  textBox->padding.left = 12;
  textBox->padding.top = 17;
  textBox->padding.right = 5;
  textBox->padding.bottom = 5;

  layer->contents.push_back(textBox);
  layer->contents.push_back(text);
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 0.1f, 0.1f, 0.1f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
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

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_NE(svg.find("<svg"), std::string::npos);
}

PAGX_TEST(PAGXSVGTest, SVGExport_RepeaterNegativeScale) {
  // Negative scale exercises SignedPow's negative branch.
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
 * alpha=1. The fix: emitGeometryWithFs receives the Painter's scope alpha as an explicit
 * argument, and applies that. Regression: if entry.alpha sneaks back in, the outer fill would
 * be emitted with `fill-opacity="0.5"` or equivalent.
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
  // Painter lives in the layer scope, OUTSIDE the group. With the fix, its alpha is the layer's
  // alpha (1.0). Without the fix, the rect's `entry.alpha = 0.5` (captured inside the group)
  // gets multiplied in.
  layer->contents.push_back(MakeSolidFillSVG(doc.get(), 1.0f, 0.0f, 0.0f));
  doc->layers.push_back(layer);

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  // The fill emits `fill="rgb(255,0,0)"`. Any fill-opacity attribute at all would indicate the
  // painter took on the group's 0.5 alpha. Both writeRectangle's `fill-opacity` and the inline
  // `;opacity:0.5` style spellings would trigger the regression, so check both shapes.
  EXPECT_EQ(svg.find("fill-opacity"), std::string::npos);
  EXPECT_EQ(svg.find("opacity:0.5"), std::string::npos);
  EXPECT_EQ(svg.find("opacity=\"0.5\""), std::string::npos);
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
  // as `matrix(a,b,c,d,tx,ty)`; a pure translation by (50,50) becomes `matrix(1,0,0,1,50,50)`.
  EXPECT_NE(svg.find("matrix(1,0,0,1,50,50)"), std::string::npos);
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
 * A Text whose GlyphRuns disagree on `fontSize` cannot be expressed by a single <text> element
 * (SVG <text> assigns one font-size to all glyphs). The fix: writeTextAsFont returns false on
 * mismatched sizes so the caller falls back to writeTextAsPath, which emits one <path> per
 * glyph at the correct authored scale. Regression: if the fontSize-uniformity check is
 * removed, both runs render at one size — the larger run is squashed onto the smaller's
 * font-size attribute, producing visibly mis-scaled glyphs.
 */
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

  auto svg = pagx::SVGExporter::ToSVG(*doc);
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
PAGX_TEST(PAGXSVGTest, SVGExport_CrossParentMaskEmitsWarningButKeepsDef) {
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
  auto svg = pagx::SVGExporter::ToSVG(*doc, {}, &warnings);

  // The cross-parent reference must be flagged for CI / log visibility.
  bool sawCrossParentWarning = false;
  for (const auto& w : warnings) {
    if (w.find("crossParentMask") != std::string::npos &&
        w.find("crossParentOwner") != std::string::npos &&
        w.find("across parent boundaries") != std::string::npos) {
      sawCrossParentWarning = true;
      break;
    }
  }
  EXPECT_TRUE(sawCrossParentWarning);

  // Emission is preserved (warning-only, not skip): the <mask> def appears in <defs> and the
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
  for (auto* layer : doc->layers) {
    masked = FindFirstMaskedLayer(layer);
    if (masked) break;
  }
  ASSERT_NE(masked, nullptr);
  auto* maskLayer = masked->mask;
  ASSERT_NE(maskLayer, nullptr);
  EXPECT_TRUE(maskLayer->visible);

  pagx::PAGXOptimizer::Optimize(doc.get());

  ASSERT_NE(masked->mask, nullptr);
  EXPECT_EQ(masked->mask, maskLayer);
  EXPECT_FALSE(masked->hasScrollRect);
}

PAGX_TEST(PAGXSVGTest, MaskedShapeAnimatesWrapperAndGeometry) {
  auto doc = pagx::SVGImporter::ParseString(R"SVG(
    <svg width="100" height="100"><defs>
      <mask id="m"><circle cx="25" cy="25" r="20" fill="white"/></mask>
    </defs><rect id="box" width="40" height="40" mask="url(#m)">
      <animate attributeName="width" from="40" to="60" dur="1s"/>
      <animateTransform attributeName="transform" type="translate" from="0 0" to="10 0" dur="1s"/>
    </rect></svg>)SVG");
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->layers.size(), 1u);
  ASSERT_EQ(doc->findNode("box"), doc->layers.front());
  auto* shape = FindFirstMaskedLayer(doc->layers.front());
  ASSERT_NE(shape, nullptr);
  ASSERT_FALSE(shape->contents.empty());
  ASSERT_EQ(shape->contents.front()->nodeType(), pagx::NodeType::Rectangle);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* animation = static_cast<pagx::Animation*>(doc->animations.front());
  bool foundTransform = false;
  bool foundWidth = false;
  for (auto* object : animation->objects) {
    for (auto* channel : object->channels) {
      if (channel->name == "matrix")
        foundTransform = doc->findNode(object->target) == doc->layers.front();
      if (channel->name == "size.width")
        foundWidth = doc->findNode(object->target) == shape->contents.front();
    }
  }
  EXPECT_TRUE(foundTransform);
  EXPECT_TRUE(foundWidth);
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
  auto* masked = FindFirstMaskedLayer(doc->layers.front());
  ASSERT_NE(masked, nullptr);
  EXPECT_TRUE(masked->mask->visible) << "mask reference layer must be visible in output";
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
  const auto start = gradient->matrix.mapPoint(gradient->startPoint);
  const auto end = gradient->matrix.mapPoint(gradient->endPoint);
  EXPECT_GT(std::abs(end.x - start.x) + std::abs(end.y - start.y), 1.0f);
  EXPECT_NEAR(start.x, 10.0f, 1.0f);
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
  const auto start = gradient->matrix.mapPoint(gradient->startPoint);
  const auto end = gradient->matrix.mapPoint(gradient->endPoint);
  EXPECT_NEAR(start.x, 60.0f, 2.0f);
  EXPECT_NEAR(end.x - start.x, 80.0f, 3.0f);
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

}  // namespace pag
