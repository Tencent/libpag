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

#ifdef PAG_BUILD_PPT

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include "pagx/LayoutContext.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/PPTExporter.h"
#include "pagx/SVGImporter.h"
#include "pagx/TextLayout.h"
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
#include "pagx/nodes/TextureFilter.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/ppt/PPTBoilerplate.h"
#include "pagx/ppt/PPTFeatureProbe.h"
#include "pagx/ppt/PPTGeomEmitter.h"
#include "pagx/ppt/PPTWriter.h"
#include "pagx/ppt/PPTWriterContext.h"
#include "pagx/utils/RasterUtils.h"
#include "pagx/utils/TextUtils.h"
#include "pagx/xml/XMLBuilder.h"
#include "renderer/LayerBuilder.h"
#include "utils/PAGXImageTestUtils.h"
#include "utils/PAGXTextureTestUtils.h"
#include "utils/ProjectPath.h"
#include "utils/TestUtils.h"
#include "utils/ZipTestUtils.h"

namespace pag {

static std::string PPTOutDir() {
  auto dir = ProjectPath::Absolute("test/out/PAGXPPTTest");
  if (!std::filesystem::exists(dir)) {
    std::filesystem::create_directories(dir);
  }
  return dir;
}

static uint32_t ReadPngWidth(const std::string& png) {
  if (png.size() < 20) {
    return 0;
  }
  return (static_cast<uint32_t>(static_cast<uint8_t>(png[16])) << 24) |
         (static_cast<uint32_t>(static_cast<uint8_t>(png[17])) << 16) |
         (static_cast<uint32_t>(static_cast<uint8_t>(png[18])) << 8) |
         static_cast<uint32_t>(static_cast<uint8_t>(png[19]));
}

static bool ExportAndVerify(pagx::PAGXDocument& doc, const std::string& name,
                            const pagx::PPTExportOptions& options = {}) {
  auto path = PPTOutDir() + "/" + name + ".pptx";
  bool ok = pagx::PPTExporter::ToFile({&doc}, path, options);
  if (ok) {
    ok = std::filesystem::exists(path) && std::filesystem::file_size(path) > 0;
  }
  return ok;
}

/**
 * Read all SVG files from resources/svg, convert each to PAGX, then export to PPTX.
 */
PAGX_TEST(PAGXPPTTest, PPTExport_FromSVG) {
  std::string svgDir = ProjectPath::Absolute("resources/svg");
  std::vector<std::string> svgFiles;

  for (const auto& entry : std::filesystem::directory_iterator(svgDir)) {
    if (entry.path().extension() == ".svg") {
      svgFiles.push_back(entry.path().string());
    }
  }
  std::sort(svgFiles.begin(), svgFiles.end());
  ASSERT_FALSE(svgFiles.empty()) << "No SVG files found in resources/svg";

  auto outDir = PPTOutDir();

  for (const auto& svgPath : svgFiles) {
    std::string baseName = std::filesystem::path(svgPath).stem().string();

    auto doc = pagx::SVGImporter::Parse(svgPath);
    if (!doc) {
      continue;
    }
    if (doc->width <= 0 || doc->height <= 0) {
      continue;
    }

    auto pagxXml = pagx::PAGXExporter::ToXML(*doc);
    ASSERT_FALSE(pagxXml.empty()) << baseName << " PAGX export failed";

    auto pagxPath = outDir + "/" + baseName + ".pagx";
    {
      std::ofstream file(pagxPath, std::ios::binary);
      ASSERT_TRUE(file.good()) << "Failed to write " << pagxPath;
      file.write(pagxXml.data(), static_cast<std::streamsize>(pagxXml.size()));
    }

    auto reimported = pagx::PAGXImporter::FromFile(pagxPath);
    ASSERT_NE(reimported, nullptr) << baseName << " PAGX re-import failed";

    auto pptxPath = outDir + "/" + baseName + ".pptx";
    ASSERT_TRUE(pagx::PPTExporter::ToFile({reimported.get()}, pptxPath))
        << baseName << " PPT export failed";
    EXPECT_TRUE(std::filesystem::exists(pptxPath));
    EXPECT_GT(std::filesystem::file_size(pptxPath), 0u) << baseName << " PPTX file is empty";
  }
}

PAGX_TEST(PAGXPPTTest, EmptyDocument) {
  auto doc = pagx::PAGXDocument::Make(800, 600);
  ASSERT_TRUE(ExportAndVerify(*doc, "empty_doc"));
}

/**
 * Test case: PPT export rejects a deck when any page declares a target view, reports that reason
 * from ToData, and rejects before laying out earlier pages.
 */
PAGX_TEST(PAGXPPTTest, TargetViewExportRejected) {
  auto normal = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\"><Layer><Rectangle position=\"50,50\" "
      "size=\"100,100\"/><Fill color=\"#3366FF\"/></Layer></pagx>");
  auto target = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" outputBounds=\"0,0,50,50\">"
      "<Layer id=\"target\"><Rectangle position=\"50,50\" size=\"100,100\"/>"
      "<Fill color=\"#3366FF\"/></Layer></pagx>");
  ASSERT_NE(normal, nullptr);
  ASSERT_NE(target, nullptr);
  const std::string expected =
      "PPT export does not support documents with targetLayer/outputBounds.";
  std::vector<pagx::PAGXDocument*> documents = {normal.get(), target.get()};

  std::string error;
  EXPECT_EQ(pagx::PPTExporter::ToData(documents, {}, &error), nullptr);
  EXPECT_EQ(error, expected);
  EXPECT_FALSE(normal->isLayoutApplied());
  EXPECT_FALSE(target->isLayoutApplied());

  auto outPath = PPTOutDir() + "/target_view_rejected.pptx";
  std::filesystem::remove(outPath);
  EXPECT_FALSE(pagx::PPTExporter::ToFile(documents, outPath));
  EXPECT_FALSE(std::filesystem::exists(outPath));

  EXPECT_NE(pagx::PPTExporter::ToData({normal.get()}, {}), nullptr);
}

PAGX_TEST(PAGXPPTTest, RectangleSolidFill) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 100};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "rect_solid_fill"));
}

PAGX_TEST(PAGXPPTTest, RectangleRoundCorners) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 100};
  rect->roundness = 20.0f;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.5f, 1.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "rect_round_corners"));
}

PAGX_TEST(PAGXPPTTest, EllipseSolidFill) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {200, 150};
  ellipse->size = {180, 120};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 1.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(ellipse);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "ellipse_solid_fill"));
}

PAGX_TEST(PAGXPPTTest, PathWithCubicBezier) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 250);
  pathData->cubicTo(100, 50, 300, 50, 350, 250);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.5f, 0.0f, 0.8f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "path_cubic_bezier"));
}

PAGX_TEST(PAGXPPTTest, PathWithQuadBezier) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 250);
  pathData->quadTo(200, 20, 350, 250);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.6f, 0.3f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "path_quad_bezier"));
}

PAGX_TEST(PAGXPPTTest, PathEvenOddFillRule) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  // Outer square
  pathData->moveTo(50, 50);
  pathData->lineTo(350, 50);
  pathData->lineTo(350, 350);
  pathData->lineTo(50, 350);
  pathData->close();
  // Inner square (will be a hole with EvenOdd)
  pathData->moveTo(150, 150);
  pathData->lineTo(250, 150);
  pathData->lineTo(250, 250);
  pathData->lineTo(150, 250);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.4f, 0.8f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "path_even_odd"));
}

PAGX_TEST(PAGXPPTTest, EmptyPathSkipped) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "empty_path_skipped"));
}

PAGX_TEST(PAGXPPTTest, NullPathDataSkipped) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "null_pathdata_skipped"));
}

PAGX_TEST(PAGXPPTTest, LinearGradientFill) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {300, 200};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* grad = doc->makeNode<pagx::LinearGradient>();
  grad->startPoint = {0, 0};
  grad->endPoint = {1, 1};
  auto* stop1 = doc->makeNode<pagx::ColorStop>();
  stop1->offset = 0.0f;
  stop1->color = {1.0f, 0.0f, 0.0f, 1.0f};
  auto* stop2 = doc->makeNode<pagx::ColorStop>();
  stop2->offset = 1.0f;
  stop2->color = {0.0f, 0.0f, 1.0f, 1.0f};
  grad->colorStops.push_back(stop1);
  grad->colorStops.push_back(stop2);
  fill->color = grad;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "linear_gradient"));
}

PAGX_TEST(PAGXPPTTest, RadialGradientFill) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {200, 150};
  ellipse->size = {250, 250};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* grad = doc->makeNode<pagx::RadialGradient>();
  grad->center = {0.5f, 0.5f};
  grad->radius = 0.5f;
  auto* stop1 = doc->makeNode<pagx::ColorStop>();
  stop1->offset = 0.0f;
  stop1->color = {1.0f, 1.0f, 0.0f, 1.0f};
  auto* stop2 = doc->makeNode<pagx::ColorStop>();
  stop2->offset = 1.0f;
  stop2->color = {1.0f, 0.0f, 1.0f, 0.5f};
  grad->colorStops.push_back(stop1);
  grad->colorStops.push_back(stop2);
  fill->color = grad;

  layer->contents.push_back(ellipse);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "radial_gradient"));
}

PAGX_TEST(PAGXPPTTest, GradientStopWithAlpha) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {300, 200};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* grad = doc->makeNode<pagx::LinearGradient>();
  grad->startPoint = {0, 0};
  grad->endPoint = {1, 0};
  auto* stop1 = doc->makeNode<pagx::ColorStop>();
  stop1->offset = 0.0f;
  stop1->color = {1.0f, 0.0f, 0.0f, 0.3f};
  auto* stop2 = doc->makeNode<pagx::ColorStop>();
  stop2->offset = 0.5f;
  stop2->color = {0.0f, 1.0f, 0.0f, 1.0f};
  auto* stop3 = doc->makeNode<pagx::ColorStop>();
  stop3->offset = 1.0f;
  stop3->color = {0.0f, 0.0f, 1.0f, 0.7f};
  grad->colorStops.push_back(stop1);
  grad->colorStops.push_back(stop2);
  grad->colorStops.push_back(stop3);
  fill->color = grad;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "gradient_stop_alpha"));
}

PAGX_TEST(PAGXPPTTest, SolidColorWithAlpha) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 100};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->alpha = 0.5f;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 1.0f, 0.8f};
  fill->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "solid_color_alpha"));
}

PAGX_TEST(PAGXPPTTest, NoFillNoStroke) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 100};

  layer->contents.push_back(rect);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "no_fill_no_stroke"));
}

PAGX_TEST(PAGXPPTTest, FillWithNullColor) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 100};
  auto* fill = doc->makeNode<pagx::Fill>();

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "fill_null_color"));
}

PAGX_TEST(PAGXPPTTest, StrokeSolidColor) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 100};

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "stroke_solid_color"));
}

PAGX_TEST(PAGXPPTTest, StrokeRoundCapAndJoin) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 150);
  pathData->lineTo(200, 50);
  pathData->lineTo(350, 150);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 8.0f;
  stroke->cap = pagx::LineCap::Round;
  stroke->join = pagx::LineJoin::Round;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.8f, 0.2f, 0.2f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "stroke_round_cap_join"));
}

PAGX_TEST(PAGXPPTTest, StrokeSquareCapBevelJoin) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 250);
  pathData->lineTo(200, 50);
  pathData->lineTo(350, 250);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 6.0f;
  stroke->cap = pagx::LineCap::Square;
  stroke->join = pagx::LineJoin::Bevel;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.5f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "stroke_square_bevel"));
}

PAGX_TEST(PAGXPPTTest, StrokeMiterJoin) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 250);
  pathData->lineTo(200, 50);
  pathData->lineTo(350, 250);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 6.0f;
  stroke->join = pagx::LineJoin::Miter;
  stroke->miterLimit = 10.0f;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.3f, 0.3f, 0.8f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "stroke_miter"));
}

PAGX_TEST(PAGXPPTTest, StrokeNoColor) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 100};

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;

  layer->contents.push_back(rect);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "stroke_no_color"));
}

PAGX_TEST(PAGXPPTTest, StrokeDashSysDot) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 150);
  pathData->lineTo(350, 150);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  stroke->dashes = {4.0f, 4.0f};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "stroke_dash_sysdot"));
}

PAGX_TEST(PAGXPPTTest, StrokeDashLong) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 150);
  pathData->lineTo(350, 150);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  stroke->dashes = {24.0f, 12.0f};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "stroke_dash_long"));
}

PAGX_TEST(PAGXPPTTest, StrokeDashDot4) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 150);
  pathData->lineTo(350, 150);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  stroke->dashes = {12.0f, 4.0f, 4.0f, 4.0f};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "stroke_dash_dot4"));
}

PAGX_TEST(PAGXPPTTest, StrokeDashDotDot6) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 150);
  pathData->lineTo(350, 150);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  stroke->dashes = {12.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "stroke_dash_dotdot6"));
}

PAGX_TEST(PAGXPPTTest, StrokeCustomDash) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 150);
  pathData->lineTo(350, 150);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  stroke->dashes = {20.0f, 8.0f, 4.0f, 8.0f, 4.0f, 8.0f, 4.0f, 8.0f};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "stroke_custom_dash"));
}

PAGX_TEST(PAGXPPTTest, StrokeOddDashCount) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 150);
  pathData->lineTo(350, 150);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  stroke->dashes = {20.0f, 8.0f, 12.0f, 6.0f, 8.0f};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "stroke_odd_dash_count"));
}

PAGX_TEST(PAGXPPTTest, StrokeWithAlpha) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 100};

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 5.0f;
  stroke->alpha = 0.5f;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "stroke_with_alpha"));
}

PAGX_TEST(PAGXPPTTest, FillAndStrokeCombined) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 100};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* fillColor = doc->makeNode<pagx::SolidColor>();
  fillColor->color = {0.9f, 0.9f, 0.2f, 1.0f};
  fill->color = fillColor;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 3.0f;
  auto* strokeColor = doc->makeNode<pagx::SolidColor>();
  strokeColor->color = {0.2f, 0.2f, 0.2f, 1.0f};
  stroke->color = strokeColor;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "fill_and_stroke"));
}

PAGX_TEST(PAGXPPTTest, NativeText) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Hello PPT";
  text->position = {100, 150};
  text->fontFamily = "Arial";
  text->fontSize = 36.0f;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "native_text", options));
}

PAGX_TEST(PAGXPPTTest, NativeTextEmpty) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->position = {100, 150};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "native_text_empty", options));
}

PAGX_TEST(PAGXPPTTest, NativeTextBoldItalic) {
  auto doc = pagx::PAGXDocument::Make(500, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Bold Italic";
  text->position = {50, 150};
  text->fontFamily = "\"Times New Roman\"";
  text->fontStyle = "Bold Italic";
  text->fontSize = 32.0f;
  text->letterSpacing = 2.0f;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.0f, 0.5f, 0.8f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "native_text_bold_italic", options));
}

PAGX_TEST(PAGXPPTTest, NativeTextCenterAlign) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Centered";
  text->position = {200, 150};
  text->fontSize = 28.0f;
  text->textAnchor = pagx::TextAnchor::Center;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "native_text_center", options));
}

PAGX_TEST(PAGXPPTTest, NativeTextEndAlign) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Right Aligned";
  text->position = {350, 150};
  text->fontSize = 24.0f;
  text->textAnchor = pagx::TextAnchor::End;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "native_text_end_align", options));
}

PAGX_TEST(PAGXPPTTest, NativeTextMultiline) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Line 1\nLine 2\nLine 3";
  text->position = {50, 100};
  text->fontSize = 24.0f;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "native_text_multiline", options));
}

PAGX_TEST(PAGXPPTTest, NativeTextWithTextBox) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "In Box";
  text->position = {50, 100};
  text->fontSize = 24.0f;

  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->position = {50, 50};
  textBox->width = 300;
  textBox->height = 200;
  textBox->textAlign = pagx::TextAlign::Center;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(textBox);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = false;
  doc->applyLayout();
  pagx::PPTWriterContext writerContext;
  pagx::FontConfig fontConfig;
  pagx::LayoutContext layoutContext(&fontConfig);
  pagx::PPTWriter writer(&writerContext, doc.get(), options, &layoutContext);
  pagx::XMLBuilder xml;
  writer.writeDocument(xml);
  auto body = xml.release();
  // Ordinary editable text keeps PowerPoint's bounded wrapping as a cross-platform fallback when
  // the export host cannot reproduce the authored font metrics.
  EXPECT_NE(body.find("<a:bodyPr wrap=\"square\""), std::string::npos);
  EXPECT_EQ(body.find("<a:bodyPr wrap=\"none\""), std::string::npos);
  ASSERT_TRUE(ExportAndVerify(*doc, "native_text_textbox", options));
}

PAGX_TEST(PAGXPPTTest, NativeTextWithTextBoxEndAlign) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Right";
  text->position = {50, 100};
  text->fontSize = 24.0f;

  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->position = {50, 50};
  textBox->width = 300;
  textBox->height = 200;
  textBox->textAlign = pagx::TextAlign::End;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(textBox);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "native_text_textbox_end", options));
}

PAGX_TEST(PAGXPPTTest, NativeTextNoFontFamily) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "No Font";
  text->position = {100, 150};
  text->fontSize = 24.0f;

  layer->contents.push_back(text);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "native_text_no_font", options));
}

PAGX_TEST(PAGXPPTTest, NativeTextNoFill) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "No fill";
  text->position = {100, 150};
  text->fontSize = 28.0f;
  text->fontFamily = "Arial";

  layer->contents.push_back(text);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "native_text_no_fill", options));
}

PAGX_TEST(PAGXPPTTest, GroupWithTransform) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();

  auto* group = doc->makeNode<pagx::Group>();
  group->position = {200, 200};
  group->rotation = 45.0f;
  group->scale = {1.5f, 1.5f};
  group->alpha = 0.8f;

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {0, 0};
  rect->size = {80, 60};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.7f, 0.3f, 1.0f};
  fill->color = solid;

  group->elements.push_back(rect);
  group->elements.push_back(fill);
  layer->contents.push_back(group);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "group_with_transform"));
}

PAGX_TEST(PAGXPPTTest, GroupWithAnchor) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();

  auto* group = doc->makeNode<pagx::Group>();
  group->anchor = {40, 30};
  group->position = {200, 200};
  group->rotation = 30.0f;

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {40, 30};
  rect->size = {80, 60};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.8f, 0.4f, 0.0f, 1.0f};
  fill->color = solid;

  group->elements.push_back(rect);
  group->elements.push_back(fill);
  layer->contents.push_back(group);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "group_with_anchor"));
}

PAGX_TEST(PAGXPPTTest, GroupWithSkew) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();

  auto* group = doc->makeNode<pagx::Group>();
  group->position = {200, 200};
  group->skew = 20.0f;
  group->skewAxis = 45.0f;

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {0, 0};
  rect->size = {100, 80};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.6f, 0.2f, 0.8f, 1.0f};
  fill->color = solid;

  group->elements.push_back(rect);
  group->elements.push_back(fill);
  layer->contents.push_back(group);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "group_with_skew"));
}

PAGX_TEST(PAGXPPTTest, NestedGroups) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();

  auto* outerGroup = doc->makeNode<pagx::Group>();
  outerGroup->position = {100, 100};

  auto* innerGroup = doc->makeNode<pagx::Group>();
  innerGroup->position = {50, 50};
  innerGroup->rotation = 15.0f;

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {0, 0};
  rect->size = {60, 40};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.3f, 0.6f, 0.9f, 1.0f};
  fill->color = solid;

  innerGroup->elements.push_back(rect);
  innerGroup->elements.push_back(fill);
  outerGroup->elements.push_back(innerGroup);
  layer->contents.push_back(outerGroup);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "nested_groups"));
}

PAGX_TEST(PAGXPPTTest, LayerWithTranslation) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->x = 50;
  layer->y = 30;

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {80, 60};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.5f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "layer_with_translation"));
}

PAGX_TEST(PAGXPPTTest, LayerWithMatrix) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->matrix = pagx::Matrix::Scale(2.0f, 1.5f);

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {60, 40};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.5f, 0.8f, 0.2f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "layer_with_matrix"));
}

PAGX_TEST(PAGXPPTTest, LayerWithAlpha) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->alpha = 0.5f;

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 100};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 1.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "layer_with_alpha"));
}

PAGX_TEST(PAGXPPTTest, InvisibleLayerSkipped) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->visible = false;

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 100};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "invisible_layer"));
}

PAGX_TEST(PAGXPPTTest, ChildLayers) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* parentLayer = doc->makeNode<pagx::Layer>();
  parentLayer->x = 10;
  parentLayer->y = 10;

  auto* childLayer = doc->makeNode<pagx::Layer>();
  childLayer->x = 50;
  childLayer->y = 50;

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {80, 60};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.5f, 0.0f, 0.5f, 1.0f};
  fill->color = solid;

  childLayer->contents.push_back(rect);
  childLayer->contents.push_back(fill);
  parentLayer->children.push_back(childLayer);
  doc->layers.push_back(parentLayer);

  ASSERT_TRUE(ExportAndVerify(*doc, "child_layers"));
}

PAGX_TEST(PAGXPPTTest, MultipleLayers) {
  auto doc = pagx::PAGXDocument::Make(400, 400);

  auto* layer1 = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {150, 100};
  auto* fill1 = doc->makeNode<pagx::Fill>();
  auto* solid1 = doc->makeNode<pagx::SolidColor>();
  solid1->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill1->color = solid1;
  layer1->contents.push_back(rect);
  layer1->contents.push_back(fill1);

  auto* layer2 = doc->makeNode<pagx::Layer>();
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {300, 300};
  ellipse->size = {100, 100};
  auto* fill2 = doc->makeNode<pagx::Fill>();
  auto* solid2 = doc->makeNode<pagx::SolidColor>();
  solid2->color = {0.0f, 0.0f, 1.0f, 1.0f};
  fill2->color = solid2;
  layer2->contents.push_back(ellipse);
  layer2->contents.push_back(fill2);

  doc->layers.push_back(layer1);
  doc->layers.push_back(layer2);

  ASSERT_TRUE(ExportAndVerify(*doc, "multiple_layers"));
}

PAGX_TEST(PAGXPPTTest, DropShadowFilter) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {150, 100};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.6f, 0.9f, 1.0f};
  fill->color = solid;

  auto* shadow = doc->makeNode<pagx::DropShadowFilter>();
  shadow->offsetX = 5.0f;
  shadow->offsetY = 5.0f;
  shadow->blurX = 10.0f;
  shadow->blurY = 10.0f;
  shadow->color = {0.0f, 0.0f, 0.0f, 0.5f};

  layer->filters.push_back(shadow);
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "drop_shadow"));
}

PAGX_TEST(PAGXPPTTest, InnerShadowFilter) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {150, 100};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.9f, 0.9f, 0.2f, 1.0f};
  fill->color = solid;

  auto* shadow = doc->makeNode<pagx::InnerShadowFilter>();
  shadow->offsetX = 3.0f;
  shadow->offsetY = 3.0f;
  shadow->blurX = 8.0f;
  shadow->blurY = 8.0f;
  shadow->color = {0.0f, 0.0f, 0.0f, 0.4f};

  layer->filters.push_back(shadow);
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "inner_shadow"));
}

PAGX_TEST(PAGXPPTTest, BothShadowFilters) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {150, 100};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.7f, 0.3f, 0.9f, 1.0f};
  fill->color = solid;

  auto* dropShadow = doc->makeNode<pagx::DropShadowFilter>();
  dropShadow->offsetX = 4.0f;
  dropShadow->offsetY = 4.0f;
  dropShadow->blurX = 6.0f;
  dropShadow->blurY = 6.0f;
  dropShadow->color = {0.0f, 0.0f, 0.0f, 0.6f};

  auto* innerShadow = doc->makeNode<pagx::InnerShadowFilter>();
  innerShadow->offsetX = 2.0f;
  innerShadow->offsetY = 2.0f;
  innerShadow->blurX = 4.0f;
  innerShadow->blurY = 4.0f;
  innerShadow->color = {1.0f, 1.0f, 1.0f, 0.3f};

  layer->filters.push_back(dropShadow);
  layer->filters.push_back(innerShadow);
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "both_shadows"));
}

PAGX_TEST(PAGXPPTTest, PathWithStrokePadding) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(200, 100);
  pathData->lineTo(200, 200);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 10.0f;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "path_stroke_padding"));
}

PAGX_TEST(PAGXPPTTest, RotatedLayer) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->matrix = pagx::Matrix::Rotate(45.0f);

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 200};
  rect->size = {100, 100};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.8f, 0.4f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "rotated_layer"));
}

PAGX_TEST(PAGXPPTTest, TextWithRotation) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->matrix = pagx::Matrix::Rotate(30.0f);

  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Rotated Text";
  text->position = {200, 200};
  text->fontSize = 24.0f;
  text->fontFamily = "Arial";

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "text_rotated", options));
}

PAGX_TEST(PAGXPPTTest, ConvertTextToPathDefault) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Path Text";
  text->position = {100, 150};
  text->fontSize = 24.0f;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "text_to_path_default"));
}

PAGX_TEST(PAGXPPTTest, TextWithGlyphRuns) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();

  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->advance = 500;
  glyph->path = doc->makeNode<pagx::PathData>();
  glyph->path->moveTo(100, 0);
  glyph->path->lineTo(400, 0);
  glyph->path->lineTo(400, 800);
  glyph->path->lineTo(100, 800);
  glyph->path->close();
  font->glyphs.push_back(glyph);

  auto* text = doc->makeNode<pagx::Text>();
  text->text = "A";
  text->position = {100, 200};
  text->fontSize = 48.0f;

  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 48.0f;
  run->glyphs = {1};
  text->glyphRuns.push_back(run);

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "text_glyph_runs", options));
}

// ignoreGlyphRuns forces the native-text path even when a Text carries GlyphRun
// data, so the exporter derives editable runs from Text::text instead of
// walking the pre-shaped glyphs. Exercises the branch in emitGeometryWithFs.
PAGX_TEST(PAGXPPTTest, TextIgnoreGlyphRuns) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();

  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->advance = 500;
  glyph->path = doc->makeNode<pagx::PathData>();
  glyph->path->moveTo(100, 0);
  glyph->path->lineTo(400, 0);
  glyph->path->lineTo(400, 800);
  glyph->path->lineTo(100, 800);
  glyph->path->close();
  font->glyphs.push_back(glyph);

  auto* text = doc->makeNode<pagx::Text>();
  text->text = "A";
  text->position = {100, 200};
  text->fontSize = 48.0f;

  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 48.0f;
  run->glyphs = {1};
  // Non-zero run offset: native fallback must fold this into the shape frame
  // (mirroring writeTextAsPath) so per-line Texts that separate purely through
  // run->y don't collapse onto a shared origin.
  run->y = 36.0f;
  text->glyphRuns.push_back(run);

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.ignoreGlyphRuns = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "text_ignore_glyph_runs", options));

  auto writeBody = [&](const pagx::PPTExportOptions& opts) {
    pagx::PPTWriterContext writerContext;
    pagx::FontConfig fontConfig;
    pagx::LayoutContext layoutContext(&fontConfig);
    pagx::PPTWriter writer(&writerContext, doc.get(), opts, &layoutContext);
    pagx::XMLBuilder xml;
    writer.writeDocument(xml);
    return xml.release();
  };
  // The flag replaces the glyph outlines with an editable run carrying the readable text.
  auto editableBody = writeBody(options);
  EXPECT_NE(editableBody.find("<a:t>A</a:t>"), std::string::npos);
  EXPECT_EQ(editableBody.find("a:custGeom"), std::string::npos);

  // convertTextToPath asks for the opposite and is the stronger guarantee (the slide renders the
  // same without the reader's fonts), so it wins when both are set instead of one flag silently
  // cancelling the other depending on which branch is evaluated first.
  pagx::PPTExportOptions conflictingOptions;
  conflictingOptions.ignoreGlyphRuns = true;
  conflictingOptions.convertTextToPath = true;
  pagx::PPTExportOptions pathOnlyOptions;
  pathOnlyOptions.convertTextToPath = true;
  EXPECT_EQ(writeBody(conflictingOptions), writeBody(pathOnlyOptions));
  EXPECT_EQ(writeBody(conflictingOptions).find("<a:t>A</a:t>"), std::string::npos);
}

PAGX_TEST(PAGXPPTTest, TextIgnoreGlyphRunsPreservesLineBoxVerticalAlignment) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* group = doc->makeNode<pagx::Group>();

  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->advance = 500;
  glyph->path = doc->makeNode<pagx::PathData>();
  glyph->path->moveTo(100, -700);
  glyph->path->lineTo(400, -700);
  glyph->path->lineTo(400, 0);
  glyph->path->lineTo(100, 0);
  glyph->path->close();
  font->glyphs.push_back(glyph);

  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Q1 2025";
  text->fontFamily = "Arial";
  text->fontSize = 22.0f;
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 22.0f;
  run->glyphs = {1, 1, 1, 1, 1, 1, 1};
  run->x = 21.5f;
  run->y = 28.0f;
  run->positions = {{0.0f, 0.0f},  {16.0f, 0.0f}, {32.0f, 0.0f}, {48.0f, 0.0f},
                    {64.0f, 0.0f}, {80.0f, 0.0f}, {96.0f, 0.0f}};
  run->bounds = pagx::Rect::MakeXYWH(0, 0, 120, 40);
  text->glyphRuns.push_back(run);

  group->elements.push_back(text);
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.1f, 0.3f, 0.9f, 1.0f};
  fill->color = solid;
  group->elements.push_back(fill);
  layer->contents.push_back(group);

  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->width = 120;
  textBox->height = 40;
  textBox->textAlign = pagx::TextAlign::Center;
  textBox->paragraphAlign = pagx::ParagraphAlign::Middle;
  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);
  doc->applyLayout();

  pagx::PPTExportOptions options;
  options.ignoreGlyphRuns = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "text_ignore_glyph_runs_linebox_alignment", options));

  pagx::PPTWriterContext writerContext;
  pagx::FontConfig fontConfig;
  pagx::LayoutContext layoutContext(&fontConfig);
  pagx::PPTWriter writer(&writerContext, doc.get(), options, &layoutContext);
  pagx::XMLBuilder xml;
  writer.writeDocument(xml);
  auto body = xml.release();

  // Complete single-baseline GlyphRun positions disable PowerPoint's metric-dependent second
  // wrapping pass.
  EXPECT_NE(body.find("<a:bodyPr wrap=\"none\" lIns=\"0\" tIns=\"0\" rIns=\"0\" "
                      "bIns=\"0\" anchor=\"ctr\"/>"),
            std::string::npos);
  // Horizontal textAlign is already encoded by run->x, so centering must not
  // also be applied on a:pPr.
  EXPECT_EQ(body.find("<a:pPr algn=\"ctr\""), std::string::npos);
}

PAGX_TEST(PAGXPPTTest, TextIgnoreGlyphRunsPreservesBitmapGlyphPosition) {
  auto doc = pagx::PAGXDocument::Make(500, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* group = doc->makeNode<pagx::Group>();

  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 160;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->advance = 160;
  // Match an embedded emoji glyph: it has bitmap content but no vector
  // outline, and its owning GlyphRun carries no authored bounds.
  glyph->image = doc->makeNode<pagx::Image>();
  font->glyphs.push_back(glyph);

  auto* text = doc->makeNode<pagx::Text>();
  text->text = "🤣";
  text->fontFamily = "Arial";
  text->fontSize = 32.0f;
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 32.0f;
  run->glyphs = {1};
  run->y = 31.0f;
  run->positions = {{160.0f, 0.0f}};
  text->glyphRuns.push_back(run);

  group->elements.push_back(text);
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  group->elements.push_back(fill);
  layer->contents.push_back(group);

  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->width = 440.0f;
  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);
  doc->applyLayout();

  pagx::PPTExportOptions options;
  options.ignoreGlyphRuns = true;
  pagx::PPTWriterContext writerContext;
  pagx::FontConfig fontConfig;
  // The ignoreGlyphRuns path still re-shapes Text::text to recover line metadata; web has no
  // system fonts, so the emoji needs a fallback or the editable lines stay empty and the embedded
  // position/baseline adjustments are skipped.
  fontConfig.addFallbackFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0);
  fontConfig.addFallbackFont(ProjectPath::Absolute("resources/font/NotoColorEmoji.ttf"), 0);
  pagx::LayoutContext layoutContext(&fontConfig);
  pagx::PPTWriter writer(&writerContext, doc.get(), options, &layoutContext);
  pagx::XMLBuilder xml;
  writer.writeDocument(xml);
  auto body = xml.release();

  // positions[0].x = 160px must become the shape's left edge. The old fallback
  // discarded it and emitted x="0", placing the emoji at the start of the line.
  EXPECT_NE(body.find("<a:off x=\"1524000\""), std::string::npos);
}

PAGX_TEST(PAGXPPTTest, TextIgnoreGlyphRunsCombinesModifierTextBoxRuns) {
  auto doc = pagx::PAGXDocument::Make(500, 100);
  auto* layer = doc->makeNode<pagx::Layer>();

  auto* vectorFont = doc->makeNode<pagx::Font>();
  vectorFont->unitsPerEm = 160;
  auto* vectorGlyph = doc->makeNode<pagx::Glyph>();
  vectorGlyph->advance = 160;
  vectorGlyph->path = doc->makeNode<pagx::PathData>();
  vectorGlyph->path->moveTo(0, -140);
  vectorGlyph->path->lineTo(140, -140);
  vectorGlyph->path->lineTo(140, 0);
  vectorGlyph->path->lineTo(0, 0);
  vectorGlyph->path->close();
  vectorFont->glyphs.push_back(vectorGlyph);

  auto* title = doc->makeNode<pagx::Text>();
  title->text = "云原生架构";
  title->fontFamily = "Inter";
  title->fontStyle = "SemiBold";
  title->fontSize = 32.0f;
  auto* titleRun = doc->makeNode<pagx::GlyphRun>();
  titleRun->font = vectorFont;
  titleRun->fontSize = 32.0f;
  titleRun->glyphs = {1, 1, 1, 1, 1};
  titleRun->y = 31.0f;
  titleRun->positions = {{0.0f, 0.0f}, {32.0f, 0.0f}, {64.0f, 0.0f}, {96.0f, 0.0f}, {128.0f, 0.0f}};
  title->glyphRuns.push_back(titleRun);

  auto* bitmapFont = doc->makeNode<pagx::Font>();
  bitmapFont->unitsPerEm = 160;
  auto* bitmapGlyph = doc->makeNode<pagx::Glyph>();
  bitmapGlyph->advance = 160;
  bitmapGlyph->offset = {0.0f, -160.0f};
  bitmapGlyph->image = doc->makeNode<pagx::Image>();
  bitmapGlyph->image->filePath = "emoji:1F923";
  bitmapFont->glyphs.push_back(bitmapGlyph);

  auto* emoji = doc->makeNode<pagx::Text>();
  emoji->text = "🤣";
  emoji->fontFamily = "Inter";
  emoji->fontStyle = "SemiBold";
  emoji->fontSize = 32.0f;
  auto* emojiRun = doc->makeNode<pagx::GlyphRun>();
  emojiRun->font = bitmapFont;
  emojiRun->fontSize = 32.0f;
  emojiRun->glyphs = {1};
  emojiRun->y = 31.0f;
  emojiRun->positions = {{160.0f, 0.0f}};
  emoji->glyphRuns.push_back(emojiRun);

  auto addTextGroup = [&](pagx::Text* text) {
    auto* group = doc->makeNode<pagx::Group>();
    group->elements.push_back(text);
    auto* fill = doc->makeNode<pagx::Fill>();
    auto* solid = doc->makeNode<pagx::SolidColor>();
    solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
    fill->color = solid;
    group->elements.push_back(fill);
    layer->contents.push_back(group);
    return group;
  };
  auto* titleGroup = addTextGroup(title);
  addTextGroup(emoji);

  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->width = 440.0f;
  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);
  doc->applyLayout();

  pagx::PPTExportOptions options;
  options.ignoreGlyphRuns = true;
  pagx::PPTWriterContext writerContext;
  pagx::FontConfig fontConfig;
  // Same as TextIgnoreGlyphRunsPreservesBitmapGlyphPosition: the emoji and CJK runs must resolve
  // through fallbacks on web so the editable line metadata (and the embedded-derived emoji
  // baseline/size adjustments) is produced.
  fontConfig.addFallbackFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0);
  fontConfig.addFallbackFont(ProjectPath::Absolute("resources/font/NotoColorEmoji.ttf"), 0);
  pagx::LayoutContext layoutContext(&fontConfig);
  pagx::PPTWriter writer(&writerContext, doc.get(), options, &layoutContext);
  pagx::XMLBuilder xml;
  writer.writeDocument(xml);
  auto body = xml.release();

  auto firstShape = body.find("<p:sp>");
  ASSERT_NE(firstShape, std::string::npos);
  EXPECT_EQ(body.find("<p:sp>", firstShape + 1), std::string::npos);
  EXPECT_NE(body.find("<a:bodyPr wrap=\"none\""), std::string::npos);
  auto titleText = body.find("<a:t>云原生架构</a:t>");
  auto emojiText = body.find("<a:t>🤣</a:t>");
  ASSERT_NE(titleText, std::string::npos);
  ASSERT_NE(emojiText, std::string::npos);
  EXPECT_LT(titleText, emojiText);
  EXPECT_LT(emojiText, body.find("</a:p>", emojiText));
  auto titleRunStart = body.rfind("<a:r>", titleText);
  auto emojiRunStart = body.rfind("<a:r>", emojiText);
  ASSERT_NE(titleRunStart, std::string::npos);
  ASSERT_NE(emojiRunStart, std::string::npos);
  auto titleProperties = body.substr(titleRunStart, titleText - titleRunStart);
  auto emojiProperties = body.substr(emojiRunStart, emojiText - emojiRunStart);
  EXPECT_EQ(titleProperties.find("baseline="), std::string::npos);
  EXPECT_NE(titleProperties.find("sz=\"2400\""), std::string::npos);
  EXPECT_NE(emojiProperties.find("baseline=\"-10000\""), std::string::npos);
  EXPECT_NE(emojiProperties.find("sz=\"4000\""), std::string::npos);

  // An emoji on another line must not be shifted merely because the TextBox contains normal text.
  emoji->text = "\n🤣";
  pagx::PPTWriterContext separateLineWriterContext;
  pagx::PPTWriter separateLineWriter(&separateLineWriterContext, doc.get(), options,
                                     &layoutContext);
  pagx::XMLBuilder separateLineXML;
  separateLineWriter.writeDocument(separateLineXML);
  auto separateLineBody = separateLineXML.release();
  auto separateLineEmojiText = separateLineBody.find("<a:t>🤣</a:t>");
  ASSERT_NE(separateLineEmojiText, std::string::npos);
  auto separateLineEmojiRun = separateLineBody.rfind("<a:r>", separateLineEmojiText);
  ASSERT_NE(separateLineEmojiRun, std::string::npos);
  EXPECT_EQ(
      separateLineBody.substr(separateLineEmojiRun, separateLineEmojiText - separateLineEmojiRun)
          .find("baseline="),
      std::string::npos);
  emoji->text = "🤣";

  // Bitmap glyphs that are not explicit emoji resources must retain their authored style.
  bitmapGlyph->image->filePath = "icon.png";
  pagx::PPTWriterContext bitmapIconWriterContext;
  pagx::PPTWriter bitmapIconWriter(&bitmapIconWriterContext, doc.get(), options, &layoutContext);
  pagx::XMLBuilder bitmapIconXML;
  bitmapIconWriter.writeDocument(bitmapIconXML);
  auto bitmapIconBody = bitmapIconXML.release();
  auto bitmapIconText = bitmapIconBody.find("<a:t>🤣</a:t>");
  ASSERT_NE(bitmapIconText, std::string::npos);
  auto bitmapIconRun = bitmapIconBody.rfind("<a:r>", bitmapIconText);
  ASSERT_NE(bitmapIconRun, std::string::npos);
  EXPECT_EQ(bitmapIconBody.substr(bitmapIconRun, bitmapIconText - bitmapIconRun).find("baseline="),
            std::string::npos);
  bitmapGlyph->image->filePath = "emoji:1F923";

  // A transformed child is not safe to flatten into the TextBox transform. Verify that the
  // exporter keeps the original per-geometry path instead of applying the rich-text optimization.
  titleGroup->rotation = 1.0f;
  pagx::PPTWriterContext fallbackWriterContext;
  pagx::PPTWriter fallbackWriter(&fallbackWriterContext, doc.get(), options, &layoutContext);
  pagx::XMLBuilder fallbackXML;
  fallbackWriter.writeDocument(fallbackXML);
  auto fallbackBody = fallbackXML.release();
  auto fallbackFirstShape = fallbackBody.find("<p:sp>");
  ASSERT_NE(fallbackFirstShape, std::string::npos);
  EXPECT_NE(fallbackBody.find("<p:sp>", fallbackFirstShape + 1), std::string::npos);
}

PAGX_TEST(PAGXPPTTest, TextIgnoreGlyphRunsAutoTextBoxUsesEmbeddedBounds) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();

  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->advance = 500;
  glyph->path = doc->makeNode<pagx::PathData>();
  glyph->path->moveTo(0, -800);
  glyph->path->lineTo(500, -800);
  glyph->path->lineTo(500, 0);
  glyph->path->lineTo(0, 0);
  glyph->path->close();
  font->glyphs.push_back(glyph);

  auto* firstLine = doc->makeNode<pagx::Text>();
  // Deliberately use readable content whose runtime fallback estimate is much wider than the
  // authored block. This reproduces Web/WASM builds where the requested typeface is unavailable.
  firstLine->text = "MMMMMMMM\n";
  firstLine->fontFamily = "Unavailable Test Font";
  firstLine->fontSize = 52.0f;
  auto* firstRun = doc->makeNode<pagx::GlyphRun>();
  firstRun->font = font;
  firstRun->fontSize = 52.0f;
  firstRun->glyphs = {1, 1, 1, 1, 1, 1, 1, 1};
  firstRun->y = 48.0f;
  firstRun->bounds = pagx::Rect::MakeXYWH(0, 0, 161, 116);
  firstLine->glyphRuns.push_back(firstRun);

  auto* secondLine = doc->makeNode<pagx::Text>();
  secondLine->text = "亿";
  secondLine->fontFamily = "Unavailable Test Font";
  secondLine->fontSize = 52.0f;
  auto* secondRun = doc->makeNode<pagx::GlyphRun>();
  secondRun->font = font;
  secondRun->fontSize = 52.0f;
  secondRun->glyphs = {1};
  secondRun->x = 54.0f;
  secondRun->y = 106.0f;
  secondLine->glyphRuns.push_back(secondRun);

  layer->contents.push_back(firstLine);
  layer->contents.push_back(secondLine);
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {1.0f, 0.8f, 0.3f, 1.0f};
  fill->color = color;
  layer->contents.push_back(fill);
  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->textAlign = pagx::TextAlign::Center;
  textBox->paragraphAlign = pagx::ParagraphAlign::Middle;
  textBox->lineHeight = 58.0f;
  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);
  doc->applyLayout();

  ASSERT_TRUE(std::isnan(pagx::EffectiveTextBoxWidth(textBox)));
  ASSERT_TRUE(std::isnan(pagx::EffectiveTextBoxHeight(textBox)));

  pagx::PPTExportOptions options;
  options.ignoreGlyphRuns = true;
  pagx::PPTWriterContext writerContext;
  pagx::FontConfig fontConfig;
  pagx::LayoutContext layoutContext(&fontConfig);
  pagx::PPTWriter writer(&writerContext, doc.get(), options, &layoutContext);
  pagx::XMLBuilder xml;
  writer.writeDocument(xml);
  auto body = xml.release();

  // The native text remains editable, but its auto-sized frame must use the embedded 161x116
  // authoring bounds instead of the platform-dependent runtime fallback width.
  EXPECT_NE(body.find("<a:ext cx=\"1533525\" cy=\"1104900\"/>"), std::string::npos);
  EXPECT_NE(body.find("<a:t>MMMMMMMM</a:t>"), std::string::npos);
  EXPECT_NE(body.find("<a:t>亿</a:t>"), std::string::npos);
}

PAGX_TEST(PAGXPPTTest, MultipleElementsInLayer) {
  auto doc = pagx::PAGXDocument::Make(500, 400);
  auto* layer = doc->makeNode<pagx::Layer>();

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {100, 80};

  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {350, 100};
  ellipse->size = {120, 80};

  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(200, 300);
  pathData->lineTo(300, 200);
  pathData->lineTo(400, 300);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.5f, 0.8f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(ellipse);
  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "multiple_elements"));
}

PAGX_TEST(PAGXPPTTest, InvalidFilePath) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  EXPECT_FALSE(pagx::PPTExporter::ToFile({doc.get()}, "/nonexistent/dir/file.pptx"));
}

PAGX_TEST(PAGXPPTTest, LargeCanvas) {
  auto doc = pagx::PAGXDocument::Make(3840, 2160);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {1920, 1080};
  rect->size = {500, 300};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.1f, 0.1f, 0.1f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "large_canvas"));
}

PAGX_TEST(PAGXPPTTest, ComplexSceneAllShapes) {
  auto doc = pagx::PAGXDocument::Make(800, 600);

  auto* layer = doc->makeNode<pagx::Layer>();

  auto* group1 = doc->makeNode<pagx::Group>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {150, 100};
  rect->roundness = 10.0f;
  auto* fillRect = doc->makeNode<pagx::Fill>();
  auto* solidRect = doc->makeNode<pagx::SolidColor>();
  solidRect->color = {0.9f, 0.3f, 0.1f, 1.0f};
  fillRect->color = solidRect;
  auto* strokeRect = doc->makeNode<pagx::Stroke>();
  strokeRect->width = 2.0f;
  auto* strokeColor = doc->makeNode<pagx::SolidColor>();
  strokeColor->color = {0.0f, 0.0f, 0.0f, 1.0f};
  strokeRect->color = strokeColor;
  group1->elements.push_back(rect);
  group1->elements.push_back(fillRect);
  group1->elements.push_back(strokeRect);

  auto* group2 = doc->makeNode<pagx::Group>();
  group2->position = {400, 0};
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {200, 150};
  ellipse->size = {120, 120};
  auto* gradFill = doc->makeNode<pagx::Fill>();
  auto* grad = doc->makeNode<pagx::RadialGradient>();
  grad->center = {0.5f, 0.5f};
  grad->radius = 0.5f;
  auto* gs1 = doc->makeNode<pagx::ColorStop>();
  gs1->offset = 0.0f;
  gs1->color = {1.0f, 1.0f, 0.0f, 1.0f};
  auto* gs2 = doc->makeNode<pagx::ColorStop>();
  gs2->offset = 1.0f;
  gs2->color = {1.0f, 0.0f, 0.0f, 1.0f};
  grad->colorStops.push_back(gs1);
  grad->colorStops.push_back(gs2);
  gradFill->color = grad;
  group2->elements.push_back(ellipse);
  group2->elements.push_back(gradFill);

  auto* path = doc->makeNode<pagx::Path>();
  auto* pd = doc->makeNode<pagx::PathData>();
  pd->moveTo(100, 400);
  pd->cubicTo(200, 300, 500, 300, 700, 400);
  pd->lineTo(700, 550);
  pd->lineTo(100, 550);
  pd->close();
  path->data = pd;
  auto* fillPath = doc->makeNode<pagx::Fill>();
  auto* lgFill = doc->makeNode<pagx::LinearGradient>();
  lgFill->startPoint = {0, 0};
  lgFill->endPoint = {0, 1};
  auto* lgs1 = doc->makeNode<pagx::ColorStop>();
  lgs1->offset = 0.0f;
  lgs1->color = {0.3f, 0.7f, 1.0f, 1.0f};
  auto* lgs2 = doc->makeNode<pagx::ColorStop>();
  lgs2->offset = 1.0f;
  lgs2->color = {0.0f, 0.2f, 0.5f, 1.0f};
  lgFill->colorStops.push_back(lgs1);
  lgFill->colorStops.push_back(lgs2);
  fillPath->color = lgFill;

  auto* shadow = doc->makeNode<pagx::DropShadowFilter>();
  shadow->offsetX = 3.0f;
  shadow->offsetY = 3.0f;
  shadow->blurX = 5.0f;
  shadow->blurY = 5.0f;
  shadow->color = {0.0f, 0.0f, 0.0f, 0.4f};
  layer->filters.push_back(shadow);

  layer->contents.push_back(group1);
  layer->contents.push_back(group2);
  layer->contents.push_back(path);
  layer->contents.push_back(fillPath);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "complex_scene"));
}

PAGX_TEST(PAGXPPTTest, StrokeDashPresetSysDash) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 100);
  pathData->lineTo(350, 100);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  stroke->dashes = {4.0f, 4.0f};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "dash_sysdot"));
}

PAGX_TEST(PAGXPPTTest, StrokeDashPresetDot) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 100);
  pathData->lineTo(350, 100);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  stroke->dashes = {4.0f, 12.0f};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "dash_dot"));
}

PAGX_TEST(PAGXPPTTest, StrokeDashPresetDash) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 100);
  pathData->lineTo(350, 100);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  stroke->dashes = {12.0f, 12.0f};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "dash_preset_dash"));
}

PAGX_TEST(PAGXPPTTest, StrokeDashPresetLgDash) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 100);
  pathData->lineTo(350, 100);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  stroke->dashes = {24.0f, 4.0f};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "dash_lg_dash"));
}

PAGX_TEST(PAGXPPTTest, StrokeDashPresetLgDashDot) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 100);
  pathData->lineTo(350, 100);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  stroke->dashes = {24.0f, 4.0f, 4.0f, 4.0f};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "dash_lg_dash_dot"));
}

PAGX_TEST(PAGXPPTTest, StrokeDashPresetDashDot) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 100);
  pathData->lineTo(350, 100);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  stroke->dashes = {12.0f, 4.0f, 4.0f, 4.0f};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "dash_preset_dashDot"));
}

PAGX_TEST(PAGXPPTTest, StrokeDashPresetLgDashDotDot) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 100);
  pathData->lineTo(350, 100);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  stroke->dashes = {24.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "dash_lg_dashDotDot"));
}

PAGX_TEST(PAGXPPTTest, StrokeDashPresetSysDashDotDot) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 100);
  pathData->lineTo(350, 100);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  stroke->dashes = {12.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "dash_sys_dashDotDot"));
}

PAGX_TEST(PAGXPPTTest, EllipseWithStrokeAndFill) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {200, 150};
  ellipse->size = {200, 140};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* fillSolid = doc->makeNode<pagx::SolidColor>();
  fillSolid->color = {0.9f, 0.8f, 0.1f, 1.0f};
  fill->color = fillSolid;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 3.0f;
  auto* strokeSolid = doc->makeNode<pagx::SolidColor>();
  strokeSolid->color = {0.1f, 0.1f, 0.1f, 1.0f};
  stroke->color = strokeSolid;

  layer->contents.push_back(ellipse);
  layer->contents.push_back(fill);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "ellipse_fill_and_stroke"));
}

PAGX_TEST(PAGXPPTTest, PathOnlyLines) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 50);
  pathData->lineTo(350, 50);
  pathData->lineTo(350, 250);
  pathData->lineTo(50, 250);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.5f, 0.5f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "path_only_lines"));
}

PAGX_TEST(PAGXPPTTest, PathEvenOddSingleContour) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(100, 100);
  pathData->lineTo(300, 100);
  pathData->lineTo(300, 300);
  pathData->lineTo(100, 300);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.6f, 0.3f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "path_even_odd_single"));
}

PAGX_TEST(PAGXPPTTest, PathEvenOddThreeContours) {
  auto doc = pagx::PAGXDocument::Make(500, 500);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(10, 10);
  pathData->lineTo(490, 10);
  pathData->lineTo(490, 490);
  pathData->lineTo(10, 490);
  pathData->close();
  pathData->moveTo(80, 80);
  pathData->lineTo(420, 80);
  pathData->lineTo(420, 420);
  pathData->lineTo(80, 420);
  pathData->close();
  pathData->moveTo(160, 160);
  pathData->lineTo(340, 160);
  pathData->lineTo(340, 340);
  pathData->lineTo(160, 340);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.8f, 0.2f, 0.2f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "path_even_odd_three"));
}

PAGX_TEST(PAGXPPTTest, PathEvenOddWithCurves) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 200);
  pathData->cubicTo(50, 50, 350, 50, 350, 200);
  pathData->cubicTo(350, 350, 50, 350, 50, 200);
  pathData->close();
  pathData->moveTo(150, 200);
  pathData->cubicTo(150, 130, 250, 130, 250, 200);
  pathData->cubicTo(250, 270, 150, 270, 150, 200);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.1f, 0.5f, 0.9f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "path_even_odd_curves"));
}

PAGX_TEST(PAGXPPTTest, PathEvenOddWithQuads) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 200);
  pathData->quadTo(200, 20, 350, 200);
  pathData->quadTo(200, 380, 50, 200);
  pathData->close();
  pathData->moveTo(130, 200);
  pathData->quadTo(200, 100, 270, 200);
  pathData->quadTo(200, 300, 130, 200);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.4f, 0.8f, 0.2f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "path_even_odd_quads"));
}

PAGX_TEST(PAGXPPTTest, MaskBakeDefault) {
  auto doc = pagx::PAGXDocument::Make(400, 300);

  auto* maskLayer = doc->makeNode<pagx::Layer>();
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {200, 150};
  maskRect->size = {150, 100};
  auto* maskFill = doc->makeNode<pagx::Fill>();
  auto* maskSolid = doc->makeNode<pagx::SolidColor>();
  maskSolid->color = {1.0f, 1.0f, 1.0f, 1.0f};
  maskFill->color = maskSolid;
  maskLayer->contents.push_back(maskRect);
  maskLayer->contents.push_back(maskFill);

  auto* contentLayer = doc->makeNode<pagx::Layer>();
  auto* contentEllipse = doc->makeNode<pagx::Ellipse>();
  contentEllipse->position = {200, 150};
  contentEllipse->size = {250, 200};
  auto* contentFill = doc->makeNode<pagx::Fill>();
  auto* contentSolid = doc->makeNode<pagx::SolidColor>();
  contentSolid->color = {0.0f, 0.5f, 1.0f, 1.0f};
  contentFill->color = contentSolid;
  contentLayer->contents.push_back(contentEllipse);
  contentLayer->contents.push_back(contentFill);
  contentLayer->mask = maskLayer;

  doc->layers.push_back(contentLayer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "mask_bake_default", options));
}

PAGX_TEST(PAGXPPTTest, MaskNoBake) {
  auto doc = pagx::PAGXDocument::Make(400, 300);

  auto* maskLayer = doc->makeNode<pagx::Layer>();
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {200, 150};
  maskRect->size = {150, 100};
  auto* maskFill = doc->makeNode<pagx::Fill>();
  auto* maskSolid = doc->makeNode<pagx::SolidColor>();
  maskSolid->color = {1.0f, 1.0f, 1.0f, 1.0f};
  maskFill->color = maskSolid;
  maskLayer->contents.push_back(maskRect);
  maskLayer->contents.push_back(maskFill);

  auto* contentLayer = doc->makeNode<pagx::Layer>();
  auto* contentEllipse = doc->makeNode<pagx::Ellipse>();
  contentEllipse->position = {200, 150};
  contentEllipse->size = {250, 200};
  auto* contentFill = doc->makeNode<pagx::Fill>();
  auto* contentSolid = doc->makeNode<pagx::SolidColor>();
  contentSolid->color = {0.0f, 0.5f, 1.0f, 1.0f};
  contentFill->color = contentSolid;
  contentLayer->contents.push_back(contentEllipse);
  contentLayer->contents.push_back(contentFill);
  contentLayer->mask = maskLayer;

  doc->layers.push_back(contentLayer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "mask_no_bake", options));
}

PAGX_TEST(PAGXPPTTest, MaskNoBakeProducesSmaller) {
  auto doc = pagx::PAGXDocument::Make(400, 300);

  auto* maskLayer = doc->makeNode<pagx::Layer>();
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {200, 150};
  maskRect->size = {150, 100};
  auto* maskFill = doc->makeNode<pagx::Fill>();
  auto* maskSolid = doc->makeNode<pagx::SolidColor>();
  maskSolid->color = {1.0f, 1.0f, 1.0f, 1.0f};
  maskFill->color = maskSolid;
  maskLayer->contents.push_back(maskRect);
  maskLayer->contents.push_back(maskFill);

  auto* contentLayer = doc->makeNode<pagx::Layer>();
  auto* contentEllipse = doc->makeNode<pagx::Ellipse>();
  contentEllipse->position = {200, 150};
  contentEllipse->size = {250, 200};
  auto* contentFill = doc->makeNode<pagx::Fill>();
  auto* contentSolid = doc->makeNode<pagx::SolidColor>();
  contentSolid->color = {0.0f, 0.5f, 1.0f, 1.0f};
  contentFill->color = contentSolid;
  contentLayer->contents.push_back(contentEllipse);
  contentLayer->contents.push_back(contentFill);
  contentLayer->mask = maskLayer;

  doc->layers.push_back(contentLayer);

  auto outDir = PPTOutDir();
  auto bakedPath = outDir + "/mask_size_baked.pptx";
  auto vectorPath = outDir + "/mask_size_vector.pptx";

  pagx::PPTExportOptions bakedOpts;
  bakedOpts.bakeUnsupported = true;
  ASSERT_TRUE(pagx::PPTExporter::ToFile({doc.get()}, bakedPath, bakedOpts));

  pagx::PPTExportOptions vectorOpts;
  vectorOpts.bakeUnsupported = false;
  ASSERT_TRUE(pagx::PPTExporter::ToFile({doc.get()}, vectorPath, vectorOpts));

  auto bakedSize = std::filesystem::file_size(bakedPath);
  auto vectorSize = std::filesystem::file_size(vectorPath);
  EXPECT_GT(bakedSize, vectorSize);
}

PAGX_TEST(PAGXPPTTest, BakedMaskUsesRoundedIntegerLayerBounds) {
  auto doc = pagx::PAGXDocument::Make(200, 200);

  auto* maskLayer = doc->makeNode<pagx::Layer>();
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {100.25f, 80.25f};
  maskRect->size = {80.5f, 60.5f};
  auto* maskFill = doc->makeNode<pagx::Fill>();
  auto* maskColor = doc->makeNode<pagx::SolidColor>();
  maskColor->color = {1, 1, 1, 1};
  maskFill->color = maskColor;
  maskLayer->contents = {maskRect, maskFill};

  auto* contentLayer = doc->makeNode<pagx::Layer>();
  auto* contentRect = doc->makeNode<pagx::Rectangle>();
  contentRect->position = {100.25f, 80.25f};
  contentRect->size = {80.5f, 50.375f};
  auto* contentFill = doc->makeNode<pagx::Fill>();
  auto* contentColor = doc->makeNode<pagx::SolidColor>();
  contentColor->color = {0.2f, 0.6f, 0.9f, 1.0f};
  contentFill->color = contentColor;
  contentLayer->contents = {contentRect, contentFill};
  contentLayer->mask = maskLayer;
  contentLayer->maskType = pagx::MaskType::Alpha;
  doc->layers = {contentLayer};
  doc->applyLayout();

  auto buildResult = pagx::LayerBuilder::BuildWithMap(doc.get());
  auto runtimeLayer = buildResult.getLayer(contentLayer);
  ASSERT_NE(runtimeLayer, nullptr);
  auto bounds = pagx::ComputeRasterizedLayerBounds(buildResult.root, runtimeLayer);
  ASSERT_FALSE(bounds.isEmpty());
  bounds.roundOut();

  pagx::PPTExportOptions options;
  options.rasterScale = 2.0f;
  auto data = pagx::PPTExporter::ToData({doc.get()}, options);
  ASSERT_NE(data, nullptr);
  std::unordered_map<std::string, std::string> entries;
  std::string error;
  ASSERT_TRUE(ExtractZipEntries(data.get(), &entries, &error)) << error;
  const auto& slide = entries.at("ppt/slides/slide1.xml");
  auto picturePos = slide.find("<p:pic>");
  ASSERT_NE(picturePos, std::string::npos) << slide;
  auto xfrmPos = slide.find("<a:xfrm", picturePos);
  ASSERT_NE(xfrmPos, std::string::npos) << slide;
  auto xfrmEnd = slide.find("</a:xfrm>", xfrmPos);
  ASSERT_NE(xfrmEnd, std::string::npos) << slide;
  auto xfrm = slide.substr(xfrmPos, xfrmEnd - xfrmPos);
  EXPECT_NE(xfrm.find("x=\"" + std::to_string(pagx::PxToEMU(bounds.left)) + "\""),
            std::string::npos)
      << xfrm;
  EXPECT_NE(xfrm.find("y=\"" + std::to_string(pagx::PxToEMU(bounds.top)) + "\""), std::string::npos)
      << xfrm;
  EXPECT_NE(xfrm.find("cx=\"" + std::to_string(pagx::PxToEMU(bounds.width())) + "\""),
            std::string::npos)
      << xfrm;
  EXPECT_NE(xfrm.find("cy=\"" + std::to_string(pagx::PxToEMU(bounds.height())) + "\""),
            std::string::npos)
      << xfrm;
  const auto& png = entries.at("ppt/media/image1.png");
  EXPECT_EQ(ReadPngWidth(png),
            static_cast<uint32_t>(std::ceil(bounds.width() * options.rasterScale)));
}

PAGX_TEST(PAGXPPTTest, MaskNoBakeWithChildLayers) {
  auto doc = pagx::PAGXDocument::Make(400, 400);

  auto* maskLayer = doc->makeNode<pagx::Layer>();
  auto* maskPath = doc->makeNode<pagx::Path>();
  auto* maskPathData = doc->makeNode<pagx::PathData>();
  maskPathData->moveTo(100, 100);
  maskPathData->lineTo(300, 100);
  maskPathData->lineTo(300, 300);
  maskPathData->lineTo(100, 300);
  maskPathData->close();
  maskPath->data = maskPathData;
  auto* maskFill = doc->makeNode<pagx::Fill>();
  auto* maskSolid = doc->makeNode<pagx::SolidColor>();
  maskSolid->color = {1.0f, 1.0f, 1.0f, 1.0f};
  maskFill->color = maskSolid;
  maskLayer->contents.push_back(maskPath);
  maskLayer->contents.push_back(maskFill);

  auto* parentLayer = doc->makeNode<pagx::Layer>();
  auto* parentRect = doc->makeNode<pagx::Rectangle>();
  parentRect->position = {200, 200};
  parentRect->size = {300, 300};
  auto* parentFill = doc->makeNode<pagx::Fill>();
  auto* parentSolid = doc->makeNode<pagx::SolidColor>();
  parentSolid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  parentFill->color = parentSolid;
  parentLayer->contents.push_back(parentRect);
  parentLayer->contents.push_back(parentFill);

  auto* childLayer = doc->makeNode<pagx::Layer>();
  childLayer->x = 50;
  childLayer->y = 50;
  auto* childEllipse = doc->makeNode<pagx::Ellipse>();
  childEllipse->position = {100, 100};
  childEllipse->size = {80, 80};
  auto* childFill = doc->makeNode<pagx::Fill>();
  auto* childSolid = doc->makeNode<pagx::SolidColor>();
  childSolid->color = {0.0f, 0.0f, 1.0f, 1.0f};
  childFill->color = childSolid;
  childLayer->contents.push_back(childEllipse);
  childLayer->contents.push_back(childFill);

  parentLayer->children.push_back(childLayer);
  parentLayer->mask = maskLayer;

  doc->layers.push_back(parentLayer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "mask_no_bake_children", options));
}

// Regression: a mask layer authored as an INVISIBLE CHILD of the layer it masks
// (the pattern the PAGX / HTML importer produces) must not be emitted as visible
// content when the mask clip is dropped in the no-bake vector path. Previously
// the mask layer's own fill (here a solid rect covering the whole slide) painted
// on top of the masked content as an opaque patch — the "white cover layer" seen
// in exported website decks. The fix skips the child that equals layer->mask.
//
// Verify via deck size: exporting with the mask layer also linked as a child
// must match exporting without the mask child present at all (the mask
// contributes zero visible shapes either way). Both paths keep bakeUnsupported
// off so the clip is dropped rather than rasterized, isolating the child-
// emission behaviour.
PAGX_TEST(PAGXPPTTest, MaskAsChildNotEmittedAsContent) {
  // Build a layer masked by a full-slide white rectangle that is ALSO one of the
  // layer's children (the real-world importer pattern that triggered the bug).
  auto makeDoc = [](bool linkMaskAsChild) {
    auto doc = pagx::PAGXDocument::Make(400, 300);

    auto* contentLayer = doc->makeNode<pagx::Layer>();
    auto* contentEllipse = doc->makeNode<pagx::Ellipse>();
    contentEllipse->position = {200, 150};
    contentEllipse->size = {250, 200};
    auto* contentFill = doc->makeNode<pagx::Fill>();
    auto* contentSolid = doc->makeNode<pagx::SolidColor>();
    contentSolid->color = {0.0f, 0.5f, 1.0f, 1.0f};
    contentFill->color = contentSolid;
    contentLayer->contents.push_back(contentEllipse);
    contentLayer->contents.push_back(contentFill);

    // The mask: a full-slide opaque white rect. If wrongly emitted it covers all.
    auto* maskLayer = doc->makeNode<pagx::Layer>();
    auto* maskRect = doc->makeNode<pagx::Rectangle>();
    maskRect->position = {200, 150};
    maskRect->size = {400, 300};
    auto* maskFill = doc->makeNode<pagx::Fill>();
    auto* maskSolid = doc->makeNode<pagx::SolidColor>();
    maskSolid->color = {1.0f, 1.0f, 1.0f, 1.0f};
    maskFill->color = maskSolid;
    maskLayer->contents.push_back(maskRect);
    maskLayer->contents.push_back(maskFill);

    contentLayer->mask = maskLayer;
    if (linkMaskAsChild) {
      contentLayer->children.push_back(maskLayer);
    }
    doc->layers.push_back(contentLayer);
    return doc;
  };

  auto outDir = PPTOutDir();
  auto withChildPath = outDir + "/mask_as_child.pptx";
  auto withoutChildPath = outDir + "/mask_not_child.pptx";

  pagx::PPTExportOptions opts;
  opts.bakeUnsupported = false;
  auto docWithChild = makeDoc(true);
  auto docWithoutChild = makeDoc(false);
  ASSERT_TRUE(pagx::PPTExporter::ToFile({docWithChild.get()}, withChildPath, opts));
  ASSERT_TRUE(pagx::PPTExporter::ToFile({docWithoutChild.get()}, withoutChildPath, opts));

  // The mask layer must contribute no visible shapes in either case, so linking
  // it as a child must not change the exported deck size. Before the fix the
  // child path emitted two extra shapes (the mask rect + its fill), inflating
  // the archive; equal sizes prove the mask child is now skipped.
  auto withChildSize = std::filesystem::file_size(withChildPath);
  auto withoutChildSize = std::filesystem::file_size(withoutChildPath);
  EXPECT_EQ(withChildSize, withoutChildSize);
}

PAGX_TEST(PAGXPPTTest, MaskNoBakeWithTransformAndAlpha) {
  auto doc = pagx::PAGXDocument::Make(400, 400);

  auto* maskLayer = doc->makeNode<pagx::Layer>();
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {200, 200};
  maskRect->size = {200, 200};
  auto* maskFill = doc->makeNode<pagx::Fill>();
  auto* maskSolid = doc->makeNode<pagx::SolidColor>();
  maskSolid->color = {1.0f, 1.0f, 1.0f, 1.0f};
  maskFill->color = maskSolid;
  maskLayer->contents.push_back(maskRect);
  maskLayer->contents.push_back(maskFill);

  auto* contentLayer = doc->makeNode<pagx::Layer>();
  contentLayer->x = 20;
  contentLayer->y = 20;
  contentLayer->alpha = 0.8f;
  contentLayer->matrix = pagx::Matrix::Rotate(15.0f);

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 200};
  rect->size = {300, 300};
  rect->roundness = 15.0f;
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* grad = doc->makeNode<pagx::LinearGradient>();
  grad->startPoint = {0, 0};
  grad->endPoint = {1, 1};
  auto* stop1 = doc->makeNode<pagx::ColorStop>();
  stop1->offset = 0.0f;
  stop1->color = {1.0f, 0.0f, 0.0f, 1.0f};
  auto* stop2 = doc->makeNode<pagx::ColorStop>();
  stop2->offset = 1.0f;
  stop2->color = {0.0f, 0.0f, 1.0f, 1.0f};
  grad->colorStops.push_back(stop1);
  grad->colorStops.push_back(stop2);
  fill->color = grad;
  contentLayer->contents.push_back(rect);
  contentLayer->contents.push_back(fill);
  contentLayer->mask = maskLayer;

  doc->layers.push_back(contentLayer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "mask_no_bake_transform_alpha", options));
}

PAGX_TEST(PAGXPPTTest, StrokeDashPresetSysDash2) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 100);
  pathData->lineTo(350, 100);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  // dr = 12/4 = 3.0 (> 1.5 and <= 4.5), sr = 4/4 = 1.0 (<= 2.0) → sysDash
  stroke->dashes = {12.0f, 4.0f};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "dash_preset_sysDash2"));
}

PAGX_TEST(PAGXPPTTest, StrokeDashEmptyDashes) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 100);
  pathData->lineTo(350, 100);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "dash_empty"));
}

PAGX_TEST(PAGXPPTTest, NativeTextWithTextBoxZeroHeight) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Zero Height Box";
  text->position = {50, 100};
  text->fontSize = 24.0f;

  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->position = {50, 50};
  textBox->width = 300;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(textBox);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "native_text_textbox_zero_height", options));
}

PAGX_TEST(PAGXPPTTest, NativeTextNoLetterSpacing) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "No Spacing";
  text->position = {50, 150};
  text->fontSize = 24.0f;
  text->fontFamily = "Arial";
  text->letterSpacing = 0.0f;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.2f, 0.2f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "native_text_no_spacing", options));
}

PAGX_TEST(PAGXPPTTest, NativeTextWithFillAlpha) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Alpha Text";
  text->position = {50, 150};
  text->fontSize = 28.0f;
  text->fontFamily = "Arial";

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->alpha = 0.6f;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 1.0f, 0.5f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "native_text_fill_alpha", options));
}

PAGX_TEST(PAGXPPTTest, PathEvenOddOpenInnerContour) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  // Outer square
  pathData->moveTo(50, 50);
  pathData->lineTo(350, 50);
  pathData->lineTo(350, 350);
  pathData->lineTo(50, 350);
  pathData->close();
  // Inner open contour (not closed) - should be kept as-is
  pathData->moveTo(150, 150);
  pathData->lineTo(250, 150);
  pathData->lineTo(250, 250);
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.6f, 0.2f, 0.4f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "path_even_odd_open_inner"));
}

PAGX_TEST(PAGXPPTTest, PathEvenOddOppositeWinding) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  // Outer square (CW)
  pathData->moveTo(50, 50);
  pathData->lineTo(350, 50);
  pathData->lineTo(350, 350);
  pathData->lineTo(50, 350);
  pathData->close();
  // Inner square (CCW) - opposite winding, should not be reversed
  pathData->moveTo(150, 150);
  pathData->lineTo(150, 250);
  pathData->lineTo(250, 250);
  pathData->lineTo(250, 150);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.3f, 0.7f, 0.3f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "path_even_odd_opposite_winding"));
}

PAGX_TEST(PAGXPPTTest, NativeTextWithShadow) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Shadow Text";
  text->position = {50, 150};
  text->fontSize = 30.0f;
  text->fontFamily = "Arial";

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  auto* shadow = doc->makeNode<pagx::DropShadowFilter>();
  shadow->offsetX = 3.0f;
  shadow->offsetY = 3.0f;
  shadow->blurX = 5.0f;
  shadow->blurY = 5.0f;
  shadow->color = {0.0f, 0.0f, 0.0f, 0.5f};
  layer->filters.push_back(shadow);

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "native_text_shadow", options));
}

PAGX_TEST(PAGXPPTTest, ParentLayerEffectsDoNotLeakIntoChildTextRun) {
  auto doc = pagx::PAGXDocument::Make(400, 300);

  auto* card = doc->makeNode<pagx::Layer>();
  card->name = "Card";
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {260, 160};
  auto* cardFill = doc->makeNode<pagx::Fill>();
  auto* cardColor = doc->makeNode<pagx::SolidColor>();
  cardColor->color = {1.0f, 1.0f, 1.0f, 1.0f};
  cardFill->color = cardColor;
  card->contents.push_back(rect);
  card->contents.push_back(cardFill);

  auto* shadow = doc->makeNode<pagx::DropShadowStyle>();
  shadow->offsetY = 14;
  shadow->blurX = 17;
  shadow->blurY = 17;
  shadow->color = {1.0f, 0.54f, 0.12f, 0.16f};
  card->styles.push_back(shadow);

  auto* blur = doc->makeNode<pagx::BlurFilter>();
  blur->blurX = 3;
  blur->blurY = 3;
  card->filters.push_back(blur);

  auto* label = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Child Label";
  text->position = {125, 155};
  text->fontFamily = "Arial";
  text->fontSize = 28;
  auto* textFill = doc->makeNode<pagx::Fill>();
  auto* textColor = doc->makeNode<pagx::SolidColor>();
  textColor->color = {0.2f, 0.25f, 0.35f, 1.0f};
  textFill->color = textColor;
  label->contents.push_back(text);
  label->contents.push_back(textFill);
  card->children.push_back(label);
  doc->layers.push_back(card);

  pagx::PPTExportOptions options;
  options.convertTextToPath = false;
  auto data = pagx::PPTExporter::ToData({doc.get()}, options);
  ASSERT_NE(data, nullptr);

  std::unordered_map<std::string, std::string> entries;
  std::string error;
  ASSERT_TRUE(ExtractZipEntries(data.get(), &entries, &error)) << error;
  const auto& slide = entries.at("ppt/slides/slide1.xml");

  auto shadowPos = slide.find("<a:outerShdw");
  ASSERT_NE(shadowPos, std::string::npos);
  EXPECT_EQ(slide.find("<a:outerShdw", shadowPos + 1), std::string::npos);
  auto blurPos = slide.find("<a:blur");
  ASSERT_NE(blurPos, std::string::npos);
  EXPECT_EQ(slide.find("<a:blur", blurPos + 1), std::string::npos);

  auto textPos = slide.find("<a:t>Child Label</a:t>");
  ASSERT_NE(textPos, std::string::npos);
  auto runStart = slide.rfind("<a:rPr", textPos);
  auto runEnd = slide.find("</a:rPr>", runStart);
  ASSERT_NE(runStart, std::string::npos);
  ASSERT_NE(runEnd, std::string::npos);
  auto runProperties = slide.substr(runStart, runEnd - runStart);
  EXPECT_EQ(runProperties.find("outerShdw"), std::string::npos);
  EXPECT_EQ(runProperties.find("<a:blur"), std::string::npos);

  auto groupPropsStart = slide.rfind("<p:grpSpPr>", shadowPos);
  auto groupPropsEnd = slide.find("</p:grpSpPr>", shadowPos);
  ASSERT_NE(groupPropsStart, std::string::npos);
  ASSERT_NE(groupPropsEnd, std::string::npos);
  EXPECT_LT(groupPropsStart, shadowPos);
  EXPECT_LT(shadowPos, groupPropsEnd);
  EXPECT_LT(groupPropsStart, blurPos);
  EXPECT_LT(blurPos, groupPropsEnd);
}

PAGX_TEST(PAGXPPTTest, NoOpEffectsDoNotCreateGroups) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.3f, 0.5f, 0.7f, 1.0f};
  fill->color = color;
  layer->contents = {rect, fill};
  auto* blur = doc->makeNode<pagx::BlurFilter>();
  blur->blurX = 0;
  blur->blurY = 0;
  auto* blend = doc->makeNode<pagx::BlendFilter>();
  blend->blendMode = pagx::BlendMode::ColorBurn;
  layer->filters = {blur, blend};
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = false;
  auto data = pagx::PPTExporter::ToData({doc.get()}, options);
  ASSERT_NE(data, nullptr);
  std::unordered_map<std::string, std::string> entries;
  std::string error;
  ASSERT_TRUE(ExtractZipEntries(data.get(), &entries, &error)) << error;
  const auto& slide = entries.at("ppt/slides/slide1.xml");
  EXPECT_NE(slide.find("<p:sp>"), std::string::npos);
  EXPECT_EQ(slide.find("<p:grpSp>"), std::string::npos);
  EXPECT_EQ(slide.find("<a:effectLst"), std::string::npos);

  // A supported effect still creates its group when paired with a dropped effect.
  blur->blurX = 3;
  blur->blurY = 3;
  data = pagx::PPTExporter::ToData({doc.get()}, options);
  ASSERT_NE(data, nullptr);
  entries.clear();
  ASSERT_TRUE(ExtractZipEntries(data.get(), &entries, &error)) << error;
  const auto& blurredSlide = entries.at("ppt/slides/slide1.xml");
  EXPECT_NE(blurredSlide.find("<p:grpSp>"), std::string::npos);
  EXPECT_NE(blurredSlide.find("<a:blur"), std::string::npos);
  EXPECT_EQ(blurredSlide.find("<a:fillOverlay"), std::string::npos);
}

PAGX_TEST(PAGXPPTTest, PathZeroBoundsSkipped) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  // Single point → zero width and height
  pathData->moveTo(100, 100);
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "path_zero_bounds"));
}

PAGX_TEST(PAGXPPTTest, BlurFilterIgnored) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {150, 100};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.5f, 0.5f, 0.9f, 1.0f};
  fill->color = solid;

  auto* blur = doc->makeNode<pagx::BlurFilter>();
  blur->blurX = 5.0f;
  blur->blurY = 5.0f;
  layer->filters.push_back(blur);

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "blur_filter_ignored"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternFill_Stretch) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->matrix = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_stretch"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternFill_TileRepeat) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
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

  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_tile_repeat"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternFill_TileMirror) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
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

  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_tile_mirror"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternFill_MirrorXOnly) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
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

  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_mirror_x"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternFill_MirrorYOnly) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Repeat;
  pattern->tileModeY = pagx::TileMode::Mirror;
  pattern->matrix = {0.5f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_mirror_y"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternFill_NullImage) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* pattern = doc->makeNode<pagx::ImagePattern>();

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_null_image"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternFill_WithTransform) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->matrix = {100.0f, 0.0f, 0.0f, 75.0f, 100.0f, 75.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_transform"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternFill_WithAlpha) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->matrix = {100.0f, 0.0f, 0.0f, 75.0f, 0.0f, 0.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->alpha = 0.5f;
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_alpha"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternAsSmallPicture) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  // Scale image to be smaller than the shape (1px wide, 1px tall at position 150,100)
  pattern->matrix = {1.0f, 0.0f, 0.0f, 1.0f, 150.0f, 100.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_small_picture"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternOnEllipse) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {200, 150};
  ellipse->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->matrix = {100.0f, 0.0f, 0.0f, 75.0f, 0.0f, 0.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(ellipse);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_ellipse"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternOnPath) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(100, 50);
  pathData->lineTo(300, 50);
  pathData->lineTo(300, 250);
  pathData->lineTo(100, 250);
  pathData->close();
  path->data = pathData;

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->matrix = {100.0f, 0.0f, 0.0f, 100.0f, 0.0f, 0.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_path"));
}

PAGX_TEST(PAGXPPTTest, MaskNoBakeContourType) {
  auto doc = pagx::PAGXDocument::Make(400, 300);

  auto* maskLayer = doc->makeNode<pagx::Layer>();
  auto* maskEllipse = doc->makeNode<pagx::Ellipse>();
  maskEllipse->position = {200, 150};
  maskEllipse->size = {180, 120};
  auto* maskFill = doc->makeNode<pagx::Fill>();
  auto* maskSolid = doc->makeNode<pagx::SolidColor>();
  maskSolid->color = {1.0f, 1.0f, 1.0f, 1.0f};
  maskFill->color = maskSolid;
  maskLayer->contents.push_back(maskEllipse);
  maskLayer->contents.push_back(maskFill);

  auto* contentLayer = doc->makeNode<pagx::Layer>();
  contentLayer->maskType = pagx::MaskType::Contour;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {300, 200};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.8f, 0.4f, 1.0f};
  fill->color = solid;
  contentLayer->contents.push_back(rect);
  contentLayer->contents.push_back(fill);
  contentLayer->mask = maskLayer;

  doc->layers.push_back(contentLayer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "mask_no_bake_contour", options));
}

PAGX_TEST(PAGXPPTTest, NativeTextTextAnchorCenter) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Centered";
  text->fontFamily = "Arial";
  text->fontSize = 24;
  text->position = {200, 150};
  text->textAnchor = pagx::TextAnchor::Center;
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "text_anchor_center"));
}

PAGX_TEST(PAGXPPTTest, NativeTextTextAnchorEnd) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Right";
  text->fontFamily = "Arial";
  text->fontSize = 24;
  text->position = {200, 150};
  text->textAnchor = pagx::TextAnchor::End;
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "text_anchor_end"));
}

PAGX_TEST(PAGXPPTTest, NativeTextTextBoxCenterAlign) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "TextBox Center";
  text->fontFamily = "Arial";
  text->fontSize = 20;
  text->position = {100, 100};
  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->position = {50, 80};
  textBox->width = 300;
  textBox->height = 60;
  textBox->textAlign = pagx::TextAlign::Center;
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(text);
  layer->contents.push_back(textBox);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "text_textbox_center"));
}

PAGX_TEST(PAGXPPTTest, NativeTextTextBoxEndAlign) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "TextBox End";
  text->fontFamily = "Arial";
  text->fontSize = 20;
  text->position = {100, 100};
  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->position = {50, 80};
  textBox->width = 300;
  textBox->height = 60;
  textBox->textAlign = pagx::TextAlign::End;
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(text);
  layer->contents.push_back(textBox);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "text_textbox_end"));
}

PAGX_TEST(PAGXPPTTest, NativeTextWithInnerShadow) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Inner Shadow Text";
  text->fontFamily = "Arial";
  text->fontSize = 28;
  text->position = {200, 150};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.1f, 0.1f, 0.1f, 1.0f};
  fill->color = solid;
  auto* innerShadow = doc->makeNode<pagx::InnerShadowFilter>();
  innerShadow->blurX = 3.0f;
  innerShadow->blurY = 3.0f;
  innerShadow->offsetX = 1.0f;
  innerShadow->offsetY = 1.0f;
  innerShadow->color = {0.0f, 0.0f, 0.0f, 0.6f};
  layer->filters.push_back(innerShadow);
  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "text_inner_shadow"));
}

PAGX_TEST(PAGXPPTTest, StrokeWithGradient) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 100);
  pathData->lineTo(350, 100);
  path->data = pathData;
  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 6.0f;
  auto* grad = doc->makeNode<pagx::LinearGradient>();
  auto* stop1 = doc->makeNode<pagx::ColorStop>();
  stop1->offset = 0.0f;
  stop1->color = {1.0f, 0.0f, 0.0f, 1.0f};
  auto* stop2 = doc->makeNode<pagx::ColorStop>();
  stop2->offset = 1.0f;
  stop2->color = {0.0f, 0.0f, 1.0f, 1.0f};
  grad->colorStops.push_back(stop1);
  grad->colorStops.push_back(stop2);
  grad->startPoint = {0.0f, 0.0f};
  grad->endPoint = {1.0f, 0.0f};
  stroke->color = grad;
  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "stroke_gradient"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternOnStroke) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 100);
  pathData->lineTo(350, 100);
  path->data = pathData;
  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 10.0f;
  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->matrix = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
  stroke->color = pattern;
  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_stroke"));
}

PAGX_TEST(PAGXPPTTest, ImageWithJPEGData) {
  // Minimal but fully decodable 1x1 grayscale baseline JPEG with a JFIF APP0 header
  // at 96 DPI, so the hasJPEG() / JPEG DPI probe paths are exercised and the PPT
  // bake path can also decode the pixels without hitting libjpeg error_exit.
  static const uint8_t kMinimalJPEG[] = {
      0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 0x4A, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x01, 0x00,
      0x60, 0x00, 0x60, 0x00, 0x00, 0xFF, 0xDB, 0x00, 0x43, 0x00, 0x10, 0x10, 0x10, 0x10, 0x10,
      0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
      0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
      0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
      0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0xFF,
      0xC0, 0x00, 0x0B, 0x08, 0x00, 0x01, 0x00, 0x01, 0x01, 0x01, 0x11, 0x00, 0xFF, 0xC4, 0x00,
      0x1F, 0x00, 0x00, 0x01, 0x05, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B,
      0xFF, 0xC4, 0x00, 0xB5, 0x10, 0x00, 0x02, 0x01, 0x03, 0x03, 0x02, 0x04, 0x03, 0x05, 0x05,
      0x04, 0x04, 0x00, 0x00, 0x01, 0x7D, 0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21,
      0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xA1, 0x08,
      0x23, 0x42, 0xB1, 0xC1, 0x15, 0x52, 0xD1, 0xF0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0A,
      0x16, 0x17, 0x18, 0x19, 0x1A, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x34, 0x35, 0x36, 0x37,
      0x38, 0x39, 0x3A, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x53, 0x54, 0x55, 0x56,
      0x57, 0x58, 0x59, 0x5A, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x73, 0x74, 0x75,
      0x76, 0x77, 0x78, 0x79, 0x7A, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x92, 0x93,
      0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9,
      0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6,
      0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE1, 0xE2,
      0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF1, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7,
      0xF8, 0xF9, 0xFA, 0xFF, 0xDA, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3F, 0x00, 0x00, 0xAF,
      0xFF, 0xD9,
  };

  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* image = doc->makeNode<pagx::Image>();
  image->data = pagx::Data::MakeWithCopy(kMinimalJPEG, sizeof(kMinimalJPEG));
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->matrix = {100.0f, 0.0f, 0.0f, 75.0f, 0.0f, 0.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_jpeg"));
}

PAGX_TEST(PAGXPPTTest, GroupWithAlpha) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* group = doc->makeNode<pagx::Group>();
  group->alpha = 0.5f;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {150, 100};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  group->elements.push_back(rect);
  group->elements.push_back(fill);
  layer->contents.push_back(group);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "group_alpha"));
}

PAGX_TEST(PAGXPPTTest, NativeTextWithLetterSpacing) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Spaced";
  text->fontFamily = "Arial";
  text->fontSize = 24;
  text->position = {200, 150};
  text->letterSpacing = 5.0f;
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "text_letter_spacing"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternFill_ImageNoData) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* image = doc->makeNode<pagx::Image>();
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->matrix = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_no_data"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternFill_TileWithDPI) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  // Use a PNG with pHYs chunk encoding 144 DPI (5669 pixels/meter)
  static const uint8_t kPNG144DPI[] = {
      0x89,
      0x50,
      0x4E,
      0x47,
      0x0D,
      0x0A,
      0x1A,
      0x0A,  // PNG signature
      // IHDR: 4x4 RGB
      0x00,
      0x00,
      0x00,
      0x0D,
      0x49,
      0x48,
      0x44,
      0x52,
      0x00,
      0x00,
      0x00,
      0x04,
      0x00,
      0x00,
      0x00,
      0x04,
      0x08,
      0x02,
      0x00,
      0x00,
      0x00,
      0x26,
      0x93,
      0x09,
      0x29,
      // pHYs: 5669 pixels/meter (~144 DPI), unit = 1
      0x00,
      0x00,
      0x00,
      0x09,
      0x70,
      0x48,
      0x59,
      0x73,
      0x00,
      0x00,
      0x16,
      0x25,
      0x00,
      0x00,
      0x16,
      0x25,
      0x01,
      0x49,
      0x52,
      0x24,
      0xF0,
      // IDAT
      0x00,
      0x00,
      0x00,
      0x14,
      0x49,
      0x44,
      0x41,
      0x54,
      0x78,
      0x9C,
      0x62,
      0xF8,
      0xCF,
      0xC0,
      0xF0,
      0x1F,
      0x01,
      0x18,
      0x18,
      0x18,
      0x00,
      0x09,
      0x04,
      0x01,
      0x01,
      0xE2,
      0x2D,
      0x42,
      0xA3,
      // IEND
      0x00,
      0x00,
      0x00,
      0x00,
      0x49,
      0x45,
      0x4E,
      0x44,
      0xAE,
      0x42,
      0x60,
      0x82,
  };
  auto* image = doc->makeNode<pagx::Image>();
  image->data = pagx::Data::MakeWithCopy(kPNG144DPI, sizeof(kPNG144DPI));
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Repeat;
  pattern->tileModeY = pagx::TileMode::Repeat;
  pattern->matrix = {0.5f, 0.0f, 0.0f, 0.5f, 10.0f, 20.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_tile_dpi"));
}

PAGX_TEST(PAGXPPTTest, RectangleWithImagePatternAndStroke) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->matrix = {1.0f, 0.0f, 0.0f, 1.0f, 150.0f, 100.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 3.0f;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "rect_imagepattern_stroke"));
}

PAGX_TEST(PAGXPPTTest, EllipseWithImagePatternAndShadow) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {200, 150};
  ellipse->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->matrix = {1.0f, 0.0f, 0.0f, 1.0f, 150.0f, 100.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  auto* shadow = doc->makeNode<pagx::DropShadowFilter>();
  shadow->blurX = 4.0f;
  shadow->blurY = 4.0f;
  shadow->offsetX = 3.0f;
  shadow->offsetY = 3.0f;
  shadow->color = {0.0f, 0.0f, 0.0f, 0.5f};
  layer->filters.push_back(shadow);

  layer->contents.push_back(ellipse);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "ellipse_imagepattern_shadow"));
}

PAGX_TEST(PAGXPPTTest, NativeTextWithFillNoSolidColor) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Gradient Fill Text";
  text->fontFamily = "Arial";
  text->fontSize = 24;
  text->position = {200, 150};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* grad = doc->makeNode<pagx::LinearGradient>();
  auto* stop1 = doc->makeNode<pagx::ColorStop>();
  stop1->offset = 0.0f;
  stop1->color = {1.0f, 0.0f, 0.0f, 1.0f};
  auto* stop2 = doc->makeNode<pagx::ColorStop>();
  stop2->offset = 1.0f;
  stop2->color = {0.0f, 0.0f, 1.0f, 1.0f};
  grad->colorStops.push_back(stop1);
  grad->colorStops.push_back(stop2);
  fill->color = grad;
  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "text_gradient_fill"));
}

PAGX_TEST(PAGXPPTTest, LayerWithScaleMatrix) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->matrix = {2.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f};
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 75};
  rect->size = {100, 75};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 1.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "layer_scale"));
}

PAGX_TEST(PAGXPPTTest, LayerWithRotationMatrix) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  float rad = 0.7853981f;  // 45 degrees
  layer->matrix = {std::cos(rad), std::sin(rad), -std::sin(rad), std::cos(rad), 100.0f, 75.0f};
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 75};
  rect->size = {100, 75};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 1.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "layer_rotation"));
}

PAGX_TEST(PAGXPPTTest, StrokeDashWithZeroWidth) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 100);
  pathData->lineTo(350, 100);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 0.0f;
  stroke->dashes = {10.0f, 5.0f};
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "stroke_dash_zero_width"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternSmallPictureRotated) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  float rad = 0.5236f;  // 30 degrees
  layer->matrix = {std::cos(rad), std::sin(rad), -std::sin(rad), std::cos(rad), 0.0f, 0.0f};

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->matrix = {1.0f, 0.0f, 0.0f, 1.0f, 150.0f, 100.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_small_rotated"));
}

PAGX_TEST(PAGXPPTTest, PathEvenOddQuadSameWinding) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  // Outer square (CW in screen coords, positive signed area)
  pathData->moveTo(50, 50);
  pathData->lineTo(350, 50);
  pathData->lineTo(350, 350);
  pathData->lineTo(50, 350);
  pathData->close();
  // Inner contour using quadTo with SAME winding direction as outer
  pathData->moveTo(150, 150);
  pathData->quadTo(200, 100, 250, 150);
  pathData->lineTo(250, 250);
  pathData->lineTo(150, 250);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.5f, 0.3f, 0.7f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  ASSERT_TRUE(ExportAndVerify(*doc, "path_even_odd_quad_same_winding"));
}

PAGX_TEST(PAGXPPTTest, TextToPathEmptyGlyphRuns) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();

  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;

  auto* text = doc->makeNode<pagx::Text>();
  text->text = "A";
  text->position = {100, 200};
  text->fontSize = 48.0f;

  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 48.0f;
  run->glyphs = {0};
  text->glyphRuns.push_back(run);

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "text_to_path_empty_glyphs", options));
}

//==============================================================================
// Coverage boost: ModifierResolver paths (Polystar / Repeater / TrimPath /
// RoundCorner / MergePath) plus PPTFeatureProbe escalation paths.
//==============================================================================

static pagx::Fill* MakeSolidFill(pagx::PAGXDocument* doc, pagx::Color color) {
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = color;
  fill->color = solid;
  return fill;
}

static pagx::GlyphRun* MakeEmbeddedGlyphRun(pagx::PAGXDocument* doc,
                                            const std::vector<pagx::Point>& positions,
                                            const pagx::Rect& bounds, float baseline,
                                            float fontSize) {
  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->advance = 1000;
  font->glyphs.push_back(glyph);

  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = fontSize;
  run->glyphs.assign(positions.size(), 1);
  run->y = baseline;
  run->positions = positions;
  run->bounds = bounds;
  return run;
}

static std::string WritePPTDocumentXML(pagx::PAGXDocument* doc,
                                       const pagx::PPTExportOptions& options) {
  pagx::PPTWriterContext writerContext;
  pagx::FontConfig fontConfig;
  pagx::LayoutContext layoutContext(&fontConfig);
  pagx::PPTWriter writer(&writerContext, doc, options, &layoutContext);
  pagx::XMLBuilder xml;
  writer.writeDocument(xml);
  return xml.release();
}

PAGX_TEST(PAGXPPTTest, PolystarStarShape) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* star = doc->makeNode<pagx::Polystar>();
  star->type = pagx::PolystarType::Star;
  star->position = {200, 150};
  star->pointCount = 5;
  star->outerRadius = 80;
  star->innerRadius = 40;
  star->rotation = 15;
  layer->contents.push_back(star);
  layer->contents.push_back(MakeSolidFill(doc.get(), {1.0f, 0.8f, 0.0f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "polystar_star"));
}

PAGX_TEST(PAGXPPTTest, PolystarPolygonShape) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* poly = doc->makeNode<pagx::Polystar>();
  poly->type = pagx::PolystarType::Polygon;
  poly->position = {200, 150};
  poly->pointCount = 6;
  poly->outerRadius = 80;
  layer->contents.push_back(poly);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.3f, 0.6f, 0.9f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "polystar_polygon"));
}

PAGX_TEST(PAGXPPTTest, PolystarStarWithRoundness) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* star = doc->makeNode<pagx::Polystar>();
  star->type = pagx::PolystarType::Star;
  star->position = {200, 150};
  star->pointCount = 6;
  star->outerRadius = 90;
  star->innerRadius = 45;
  star->outerRoundness = 0.6f;
  star->innerRoundness = 0.3f;
  star->reversed = true;
  layer->contents.push_back(star);
  layer->contents.push_back(MakeSolidFill(doc.get(), {1.0f, 0.2f, 0.5f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "polystar_star_round"));
}

PAGX_TEST(PAGXPPTTest, PolystarPolygonWithRoundness) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* poly = doc->makeNode<pagx::Polystar>();
  poly->type = pagx::PolystarType::Polygon;
  poly->position = {200, 150};
  poly->pointCount = 5;
  poly->outerRadius = 80;
  poly->outerRoundness = 0.5f;
  poly->reversed = true;
  layer->contents.push_back(poly);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.2f, 0.8f, 0.2f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "polystar_polygon_round"));
}

PAGX_TEST(PAGXPPTTest, PolystarFractionalPoints) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* star = doc->makeNode<pagx::Polystar>();
  star->type = pagx::PolystarType::Star;
  star->position = {200, 150};
  star->pointCount = 5.5f;
  star->outerRadius = 80;
  star->innerRadius = 40;
  layer->contents.push_back(star);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.9f, 0.4f, 0.1f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "polystar_fractional"));
}

PAGX_TEST(PAGXPPTTest, PolystarZeroPoints) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* star = doc->makeNode<pagx::Polystar>();
  star->type = pagx::PolystarType::Star;
  star->pointCount = 0;
  layer->contents.push_back(star);
  layer->contents.push_back(MakeSolidFill(doc.get(), {1.0f, 1.0f, 1.0f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "polystar_zero_points"));
}

PAGX_TEST(PAGXPPTTest, TrimPathSeparate) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 120};

  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->start = 0.1f;
  trim->end = 0.7f;
  trim->offset = 45;
  trim->type = pagx::TrimType::Separate;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(trim);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "trim_path_separate"));
}

PAGX_TEST(PAGXPPTTest, TrimPathContinuous) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {120, 150};
  rect->size = {80, 80};

  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {280, 150};
  ellipse->size = {80, 80};

  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->start = 0.0f;
  trim->end = 0.5f;
  trim->type = pagx::TrimType::Continuous;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(ellipse);
  layer->contents.push_back(trim);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "trim_path_continuous"));
}

PAGX_TEST(PAGXPPTTest, TrimPathWithoutShape) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->start = 0.0f;
  trim->end = 0.5f;
  layer->contents.push_back(trim);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "trim_path_no_shape"));
}

PAGX_TEST(PAGXPPTTest, RoundCornerModifier) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 50);
  pathData->lineTo(350, 50);
  pathData->lineTo(350, 250);
  pathData->lineTo(50, 250);
  pathData->close();
  path->data = pathData;

  auto* rc = doc->makeNode<pagx::RoundCorner>();
  rc->radius = 30;

  layer->contents.push_back(path);
  layer->contents.push_back(rc);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.5f, 0.5f, 0.9f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "round_corner_mod"));
}

PAGX_TEST(PAGXPPTTest, RoundCornerZeroRadius) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 120};

  auto* rc = doc->makeNode<pagx::RoundCorner>();
  rc->radius = 0;

  layer->contents.push_back(rect);
  layer->contents.push_back(rc);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.6f, 0.3f, 0.7f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "round_corner_zero"));
}

PAGX_TEST(PAGXPPTTest, MergePathUnion) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* r1 = doc->makeNode<pagx::Rectangle>();
  r1->position = {160, 150};
  r1->size = {120, 120};
  auto* r2 = doc->makeNode<pagx::Rectangle>();
  r2->position = {240, 150};
  r2->size = {120, 120};

  auto* mp = doc->makeNode<pagx::MergePath>();
  mp->mode = pagx::MergePathMode::Union;

  layer->contents.push_back(r1);
  layer->contents.push_back(r2);
  layer->contents.push_back(mp);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.2f, 0.7f, 0.3f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "merge_union"));
}

PAGX_TEST(PAGXPPTTest, MergePathDifference) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* r1 = doc->makeNode<pagx::Rectangle>();
  r1->position = {200, 150};
  r1->size = {200, 200};
  auto* r2 = doc->makeNode<pagx::Rectangle>();
  r2->position = {200, 150};
  r2->size = {100, 100};

  auto* mp = doc->makeNode<pagx::MergePath>();
  mp->mode = pagx::MergePathMode::Difference;

  layer->contents.push_back(r1);
  layer->contents.push_back(r2);
  layer->contents.push_back(mp);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.8f, 0.3f, 0.3f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "merge_difference"));
}

PAGX_TEST(PAGXPPTTest, MergePathIntersect) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* r1 = doc->makeNode<pagx::Rectangle>();
  r1->position = {170, 150};
  r1->size = {160, 160};
  auto* r2 = doc->makeNode<pagx::Rectangle>();
  r2->position = {230, 150};
  r2->size = {160, 160};

  auto* mp = doc->makeNode<pagx::MergePath>();
  mp->mode = pagx::MergePathMode::Intersect;

  layer->contents.push_back(r1);
  layer->contents.push_back(r2);
  layer->contents.push_back(mp);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.4f, 0.4f, 0.9f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "merge_intersect"));
}

PAGX_TEST(PAGXPPTTest, MergePathXor) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* r1 = doc->makeNode<pagx::Rectangle>();
  r1->position = {170, 150};
  r1->size = {140, 140};
  auto* r2 = doc->makeNode<pagx::Rectangle>();
  r2->position = {230, 150};
  r2->size = {140, 140};

  auto* mp = doc->makeNode<pagx::MergePath>();
  mp->mode = pagx::MergePathMode::Xor;

  layer->contents.push_back(r1);
  layer->contents.push_back(r2);
  layer->contents.push_back(mp);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.9f, 0.7f, 0.1f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "merge_xor"));
}

PAGX_TEST(PAGXPPTTest, MergePathAppend) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* e1 = doc->makeNode<pagx::Ellipse>();
  e1->position = {150, 150};
  e1->size = {100, 100};
  auto* e2 = doc->makeNode<pagx::Ellipse>();
  e2->position = {270, 150};
  e2->size = {100, 100};

  auto* mp = doc->makeNode<pagx::MergePath>();
  mp->mode = pagx::MergePathMode::Append;

  layer->contents.push_back(e1);
  layer->contents.push_back(e2);
  layer->contents.push_back(mp);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.1f, 0.5f, 0.5f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "merge_append"));
}

PAGX_TEST(PAGXPPTTest, MergePathNoShape) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* mp = doc->makeNode<pagx::MergePath>();
  mp->mode = pagx::MergePathMode::Union;
  layer->contents.push_back(mp);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "merge_no_shape"));
}

PAGX_TEST(PAGXPPTTest, RepeaterBasic) {
  auto doc = pagx::PAGXDocument::Make(500, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {60, 150};
  rect->size = {40, 40};

  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.3f, 0.7f, 0.5f, 1.0f}));

  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = 4;
  rep->position = {80, 0};
  rep->rotation = 10;
  rep->scale = {0.9f, 0.9f};
  rep->order = pagx::RepeaterOrder::BelowOriginal;
  rep->startAlpha = 1.0f;
  rep->endAlpha = 0.3f;
  layer->contents.push_back(rep);

  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "repeater_basic"));
}

PAGX_TEST(PAGXPPTTest, RepeaterAboveOrder) {
  auto doc = pagx::PAGXDocument::Make(500, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {60, 150};
  ellipse->size = {50, 50};

  layer->contents.push_back(ellipse);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.8f, 0.3f, 0.3f, 1.0f}));

  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = 3;
  rep->position = {100, 30};
  rep->order = pagx::RepeaterOrder::AboveOriginal;
  layer->contents.push_back(rep);

  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "repeater_above"));
}

PAGX_TEST(PAGXPPTTest, RepeaterFractionalCopies) {
  auto doc = pagx::PAGXDocument::Make(500, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {60, 150};
  rect->size = {40, 40};

  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.2f, 0.5f, 0.8f, 1.0f}));

  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = 3.5f;
  rep->offset = 0.2f;
  rep->position = {60, 0};
  rep->anchor = {20, 20};
  rep->startAlpha = 1.0f;
  rep->endAlpha = 0.5f;
  layer->contents.push_back(rep);

  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "repeater_fractional"));
}

PAGX_TEST(PAGXPPTTest, RepeaterZeroCopies) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 150};
  rect->size = {60, 60};

  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.5f, 0.5f, 0.5f, 1.0f}));

  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = 0;
  layer->contents.push_back(rep);

  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "repeater_zero"));
}

PAGX_TEST(PAGXPPTTest, RepeaterNegativeCopies) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 150};
  rect->size = {60, 60};

  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.5f, 0.5f, 0.5f, 1.0f}));

  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = -2;
  layer->contents.push_back(rep);

  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "repeater_negative"));
}

PAGX_TEST(PAGXPPTTest, RepeaterNoPrecedingElements) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = 3;
  rep->position = {50, 0};
  layer->contents.push_back(rep);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "repeater_empty"));
}

PAGX_TEST(PAGXPPTTest, ResolveModifiersDisabled) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 120};

  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->start = 0.0f;
  trim->end = 0.6f;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 3;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(trim);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.resolveModifiers = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "modifiers_disabled", options));
}

//==============================================================================
// Feature probe escalation tests: these layers contain features OOXML can't
// express natively, triggering rasterization (or the clamp path when disabled).
//==============================================================================

PAGX_TEST(PAGXPPTTest, ConicGradientFillEscalated) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 200};

  auto* grad = doc->makeNode<pagx::ConicGradient>();
  grad->center = {200, 150};
  grad->startAngle = 0;
  grad->endAngle = 360;
  auto* s0 = doc->makeNode<pagx::ColorStop>();
  s0->offset = 0;
  s0->color = {1.0f, 0.0f, 0.0f, 1.0f};
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 1;
  s1->color = {0.0f, 0.0f, 1.0f, 1.0f};
  grad->colorStops.push_back(s0);
  grad->colorStops.push_back(s1);

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "conic_gradient_raster"));
}

PAGX_TEST(PAGXPPTTest, DiamondGradientFillEscalated) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 200};

  auto* grad = doc->makeNode<pagx::DiamondGradient>();
  grad->center = {200, 150};
  grad->radius = 100;
  auto* s0 = doc->makeNode<pagx::ColorStop>();
  s0->offset = 0;
  s0->color = {1.0f, 0.8f, 0.0f, 1.0f};
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 1;
  s1->color = {0.0f, 0.2f, 0.6f, 1.0f};
  grad->colorStops.push_back(s0);
  grad->colorStops.push_back(s1);

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "diamond_gradient_raster"));
}

PAGX_TEST(PAGXPPTTest, ColorMatrixFilterEscalated) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.5f, 0.5f, 0.5f, 1.0f}));

  auto* cm = doc->makeNode<pagx::ColorMatrixFilter>();
  cm->matrix = {0.3f, 0.6f, 0.1f, 0.0f, 0.0f, 0.3f, 0.6f, 0.1f, 0.0f, 0.0f,
                0.3f, 0.6f, 0.1f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
  layer->filters.push_back(cm);

  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "colormatrix_raster"));
}

PAGX_TEST(PAGXPPTTest, LayerNonNormalBlendModeEscalated) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* bgLayer = doc->makeNode<pagx::Layer>();
  auto* bgRect = doc->makeNode<pagx::Rectangle>();
  bgRect->position = {200, 150};
  bgRect->size = {300, 200};
  bgLayer->contents.push_back(bgRect);
  bgLayer->contents.push_back(MakeSolidFill(doc.get(), {0.2f, 0.8f, 0.3f, 1.0f}));
  doc->layers.push_back(bgLayer);

  auto* fgLayer = doc->makeNode<pagx::Layer>();
  fgLayer->blendMode = pagx::BlendMode::Overlay;
  auto* fgRect = doc->makeNode<pagx::Rectangle>();
  fgRect->position = {200, 150};
  fgRect->size = {200, 150};
  fgLayer->contents.push_back(fgRect);
  fgLayer->contents.push_back(MakeSolidFill(doc.get(), {0.9f, 0.1f, 0.5f, 1.0f}));
  doc->layers.push_back(fgLayer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "layer_blend_overlay", options));
}

PAGX_TEST(PAGXPPTTest, LayerNonNormalBlendWithBackdrop) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* bg = doc->makeNode<pagx::Layer>();
  auto* bgRect = doc->makeNode<pagx::Rectangle>();
  bgRect->position = {200, 150};
  bgRect->size = {400, 300};
  bg->contents.push_back(bgRect);
  bg->contents.push_back(MakeSolidFill(doc.get(), {0.6f, 0.2f, 0.8f, 1.0f}));
  doc->layers.push_back(bg);

  auto* fg = doc->makeNode<pagx::Layer>();
  fg->blendMode = pagx::BlendMode::ColorDodge;
  auto* fgEllipse = doc->makeNode<pagx::Ellipse>();
  fgEllipse->position = {200, 150};
  fgEllipse->size = {200, 200};
  fg->contents.push_back(fgEllipse);
  fg->contents.push_back(MakeSolidFill(doc.get(), {1.0f, 0.8f, 0.1f, 1.0f}));
  doc->layers.push_back(fg);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "layer_blend_with_backdrop", options));
}

PAGX_TEST(PAGXPPTTest, FillBlendModeEscalated) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->blendMode = pagx::BlendMode::HardLight;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.9f, 0.3f, 0.1f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  pagx::PPTExportOptions options;
  options.bakeUnsupported = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "fill_blend_hardlight", options));
}

PAGX_TEST(PAGXPPTTest, BakeUnsupportedBlendDisabled) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->blendMode = pagx::BlendMode::Overlay;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.4f, 0.6f, 0.8f, 1.0f}));
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "raster_blend_disabled", options));
}

PAGX_TEST(PAGXPPTTest, BlendFilterSupportedMode) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.3f, 0.5f, 0.7f, 1.0f}));

  auto* bf = doc->makeNode<pagx::BlendFilter>();
  bf->color = {1.0f, 0.5f, 0.0f, 0.6f};
  bf->blendMode = pagx::BlendMode::Multiply;
  layer->filters.push_back(bf);

  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "blend_filter_multiply"));
}

PAGX_TEST(PAGXPPTTest, BlendFilterUnsupportedMode) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.3f, 0.5f, 0.7f, 1.0f}));

  auto* bf = doc->makeNode<pagx::BlendFilter>();
  bf->color = {1.0f, 0.5f, 0.0f, 0.7f};
  bf->blendMode = pagx::BlendMode::ColorBurn;
  layer->filters.push_back(bf);

  doc->layers.push_back(layer);
  pagx::PPTExportOptions options;
  options.bakeUnsupported = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "blend_filter_unsupported", options));
}

PAGX_TEST(PAGXPPTTest, WideGamutColorEscalated) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.2f, 0.3f, 1.0f};
  solid->color.colorSpace = pagx::ColorSpace::DisplayP3;
  fill->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  pagx::PPTExportOptions options;
  options.bakeUnsupported = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "wide_gamut_raster", options));
}

PAGX_TEST(PAGXPPTTest, WideGamutGradientEscalated) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* grad = doc->makeNode<pagx::LinearGradient>();
  grad->startPoint = {100, 100};
  grad->endPoint = {300, 200};
  auto* s0 = doc->makeNode<pagx::ColorStop>();
  s0->offset = 0;
  s0->color = {1.0f, 0.2f, 0.1f, 1.0f};
  s0->color.colorSpace = pagx::ColorSpace::DisplayP3;
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 1;
  s1->color = {0.1f, 0.4f, 0.9f, 1.0f};
  grad->colorStops.push_back(s0);
  grad->colorStops.push_back(s1);

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  pagx::PPTExportOptions options;
  options.bakeUnsupported = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "wide_gamut_grad_raster", options));
}

PAGX_TEST(PAGXPPTTest, WideGamutDisabled) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.2f, 0.3f, 1.0f};
  solid->color.colorSpace = pagx::ColorSpace::DisplayP3;
  fill->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "wide_gamut_disabled", options));
}

PAGX_TEST(PAGXPPTTest, GroupShearTransformEscalated) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* group = doc->makeNode<pagx::Group>();
  group->position = {200, 150};
  group->skew = 20;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {0, 0};
  rect->size = {160, 100};
  group->elements.push_back(rect);
  group->elements.push_back(MakeSolidFill(doc.get(), {0.5f, 0.3f, 0.7f, 1.0f}));

  layer->contents.push_back(group);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "group_skew_raster"));
}

PAGX_TEST(PAGXPPTTest, LayerMatrixShearEscalated) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  // Shear matrix: non-zero off-diagonal with different signs so a·c + b·d != 0.
  layer->matrix = {1.0f, 0.0f, 0.5f, 1.0f, 0.0f, 0.0f};
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {150, 150};
  rect->size = {150, 120};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.1f, 0.5f, 0.9f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "layer_shear_raster"));
}

PAGX_TEST(PAGXPPTTest, TextPathFeatureEscalated) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Curve";
  text->position = {50, 150};
  text->fontFamily = "Arial";
  text->fontSize = 24;

  auto* tp = doc->makeNode<pagx::TextPath>();
  auto* tpData = doc->makeNode<pagx::PathData>();
  tpData->moveTo(50, 150);
  tpData->cubicTo(150, 50, 250, 250, 350, 150);
  tp->path = tpData;

  layer->contents.push_back(text);
  layer->contents.push_back(tp);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textpath_raster"));
}

PAGX_TEST(PAGXPPTTest, TextModifierFeatureEscalated) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Anim";
  text->position = {100, 150};
  text->fontFamily = "Arial";
  text->fontSize = 32;

  auto* tm = doc->makeNode<pagx::TextModifier>();
  tm->rotation = 15;
  auto* sel = doc->makeNode<pagx::RangeSelector>();
  sel->start = 0;
  sel->end = 1;
  tm->selectors.push_back(sel);

  layer->contents.push_back(text);
  layer->contents.push_back(tm);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textmodifier_raster"));
}

//==============================================================================
// Layer style tests: DropShadowStyle / InnerShadowStyle / BackgroundBlurStyle
// exercise writeEffects's style-collection path, which is separate from the
// filter-based DropShadowFilter / InnerShadowFilter / BlurFilter.
//==============================================================================

PAGX_TEST(PAGXPPTTest, DropShadowStyleEmitted) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {160, 120};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.9f, 0.2f, 0.4f, 1.0f}));

  auto* ds = doc->makeNode<pagx::DropShadowStyle>();
  ds->offsetX = 4;
  ds->offsetY = 5;
  ds->blurX = 3;
  ds->blurY = 3;
  ds->color = {0.0f, 0.0f, 0.0f, 0.5f};
  layer->styles.push_back(ds);

  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "dropshadow_style"));
}

PAGX_TEST(PAGXPPTTest, InnerShadowStyleEmitted) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {160, 120};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.8f, 0.6f, 0.2f, 1.0f}));

  auto* is = doc->makeNode<pagx::InnerShadowStyle>();
  is->offsetX = 3;
  is->offsetY = 3;
  is->blurX = 4;
  is->blurY = 4;
  is->color = {0.0f, 0.0f, 0.0f, 0.6f};
  layer->styles.push_back(is);

  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "innershadow_style"));
}

PAGX_TEST(PAGXPPTTest, BackgroundBlurStyleEmitted) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {160, 120};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.5f, 0.7f, 0.5f, 0.7f}));

  auto* bb = doc->makeNode<pagx::BackgroundBlurStyle>();
  bb->blurX = 8;
  bb->blurY = 8;
  layer->styles.push_back(bb);

  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "bg_blur_style"));
}

PAGX_TEST(PAGXPPTTest, GlassStyleUsesBackdropRasterization) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* background = doc->makeNode<pagx::Layer>();
  auto* backgroundRect = doc->makeNode<pagx::Rectangle>();
  backgroundRect->position = {200, 150};
  backgroundRect->size = {400, 300};
  background->contents.push_back(backgroundRect);
  background->contents.push_back(MakeSolidFill(doc.get(), {0.2f, 0.4f, 0.8f, 1.0f}));
  doc->layers.push_back(background);

  auto* glassLayer = doc->makeNode<pagx::Layer>();
  auto* glassRect = doc->makeNode<pagx::Rectangle>();
  glassRect->position = {200, 150};
  glassRect->size = {180, 120};
  glassRect->roundness = 24;
  glassLayer->contents.push_back(glassRect);
  glassLayer->contents.push_back(MakeSolidFill(doc.get(), {1.0f, 1.0f, 1.0f, 0.35f}));
  glassLayer->styles.push_back(doc->makeNode<pagx::GlassStyle>());
  doc->layers.push_back(glassLayer);

  auto features = pagx::ProbeLayerFeatures(glassLayer);
  EXPECT_TRUE(features.hasBackdropStyle);
  EXPECT_TRUE(features.needsRasterization(true));
  EXPECT_TRUE(features.requiresBackdrop(true));
  EXPECT_FALSE(features.needsRasterization(false));
  EXPECT_FALSE(features.requiresBackdrop(false));

  pagx::PPTExportOptions options;
  options.bakeUnsupported = true;
  auto data = pagx::PPTExporter::ToData({doc.get()}, options);
  ASSERT_NE(data, nullptr);
  std::string bytes(reinterpret_cast<const char*>(data->bytes()), data->size());
  EXPECT_NE(bytes.find("ppt/media/image1.png"), std::string::npos);
  ASSERT_TRUE(ExportAndVerify(*doc, "glass_style_with_backdrop", options));
}

// An x/y-varying perspective cannot be flattened into a 2D affine, so the layer must bake even
// when the caller did not opt into baking unsupported features. A pure z-axis perspective matches
// tgfx's flattening of a non-preserve3D layer (a constant w divide), so it stays on the vector
// path, as does a Z translation on its own. preserve3D keeps shared depth and bakes.
PAGX_TEST(PAGXPPTTest, PerspectiveLayerBakes) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->perspective = 500;
  layer->rotationY = 30;
  doc->layers.push_back(layer);

  auto features = pagx::ProbeLayerFeatures(layer);
  EXPECT_TRUE(features.hasPerspectiveTransform);
  EXPECT_TRUE(features.needsRasterization(false));

  layer->rotationY = 0;
  features = pagx::ProbeLayerFeatures(layer);
  EXPECT_FALSE(features.hasPerspectiveTransform);
  EXPECT_FALSE(features.needsRasterization(false));

  layer->perspective = 0;
  layer->z = -500;
  features = pagx::ProbeLayerFeatures(layer);
  EXPECT_FALSE(features.hasPerspectiveTransform);
  EXPECT_FALSE(features.needsRasterization(false));

  layer->z = 0;
  layer->perspective = 500;
  features = pagx::ProbeLayerFeatures(layer);
  EXPECT_FALSE(features.hasPerspectiveTransform);

  layer->preserve3D = true;
  features = pagx::ProbeLayerFeatures(layer);
  EXPECT_TRUE(features.hasPreserve3D);
  EXPECT_TRUE(features.needsRasterization(false));
}

PAGX_TEST(PAGXPPTTest, TextureFilterAlwaysUsesRasterFallback) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.rectWidth = 120;
  fixtureOptions.rectHeight = 120;
  fixtureOptions.sizeX = 18;
  fixtureOptions.sizeY = 14;
  fixtureOptions.radius = 10;
  fixtureOptions.color = {0.3f, 0.6f, 0.9f, 1.0f};
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;

  auto features = pagx::ProbeLayerFeatures(fixture.layer);
  EXPECT_TRUE(features.hasTextureFilter);
  EXPECT_TRUE(features.needsRasterization(false));
  EXPECT_TRUE(features.needsRasterization(true));

  pagx::PPTExportOptions options;
  options.bakeUnsupported = true;
  auto data = pagx::PPTExporter::ToData({doc.get()}, options);
  ASSERT_NE(data, nullptr);
  std::string bytes(reinterpret_cast<const char*>(data->bytes()), data->size());
  EXPECT_NE(bytes.find("ppt/media/image1.png"), std::string::npos);

  options.bakeUnsupported = false;
  data = pagx::PPTExporter::ToData({doc.get()}, options);
  ASSERT_NE(data, nullptr);
  bytes.assign(reinterpret_cast<const char*>(data->bytes()), data->size());
  EXPECT_NE(bytes.find("ppt/media/image1.png"), std::string::npos);
}

PAGX_TEST(PAGXPPTTest, IdentityTextureFilterDoesNotRasterize) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.rectWidth = 120;
  fixtureOptions.rectHeight = 120;
  fixtureOptions.sizeX = 0;
  fixtureOptions.sizeY = 18;
  fixtureOptions.radius = 10;
  fixtureOptions.color = {0.3f, 0.6f, 0.9f, 1.0f};
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;

  auto features = pagx::ProbeLayerFeatures(fixture.layer);
  EXPECT_FALSE(features.hasTextureFilter);
  EXPECT_FALSE(features.needsRasterization(false));

  pagx::PPTExportOptions options;
  options.bakeUnsupported = false;
  auto identityData = pagx::PPTExporter::ToData({doc.get()}, options);
  ASSERT_NE(identityData, nullptr);
  std::unordered_map<std::string, std::string> identityEntries;
  std::string error;
  ASSERT_TRUE(ExtractZipEntries(identityData.get(), &identityEntries, &error)) << error;
  EXPECT_TRUE(identityEntries.find("ppt/media/image1.png") == identityEntries.end());

  fixture.texture->sizeX = 18;
  features = pagx::ProbeLayerFeatures(fixture.layer);
  EXPECT_TRUE(features.hasTextureFilter);
  EXPECT_TRUE(features.needsRasterization(false));

  auto texturedData = pagx::PPTExporter::ToData({doc.get()}, options);
  ASSERT_NE(texturedData, nullptr);
  std::unordered_map<std::string, std::string> texturedEntries;
  ASSERT_TRUE(ExtractZipEntries(texturedData.get(), &texturedEntries, &error)) << error;
  EXPECT_TRUE(texturedEntries.find("ppt/media/image1.png") != texturedEntries.end());
}

PAGX_TEST(PAGXPPTTest, ExportOptionsUseDeclaredStructSize) {
  auto doc = pag::MakeTextureTestDocument().document;
  pagx::PPTExportOptions options;
  EXPECT_EQ(options.structSize, sizeof(options));
  EXPECT_EQ(options.version, pagx::PPTExportOptions::CURRENT_VERSION);
  options.rasterScale = 1.0f;

  auto readImageWidth = [&](const pagx::PPTExportOptions& exportOptions) {
    auto data = pagx::PPTExporter::ToData({doc.get()}, exportOptions);
    if (data == nullptr) {
      return uint32_t(0);
    }
    std::unordered_map<std::string, std::string> entries;
    std::string error;
    if (!ExtractZipEntries(data.get(), &entries, &error)) {
      return uint32_t(0);
    }
    auto image = entries.find("ppt/media/image1.png");
    return image != entries.end() ? ReadPngWidth(image->second) : uint32_t(0);
  };

  options.structSize = offsetof(pagx::PPTExportOptions, rasterScale);
  auto partialWidth = readImageWidth(options);

  options.structSize = 0;
  auto legacyWidth = readImageWidth(options);

  options.structSize = sizeof(options);
  auto completeWidth = readImageWidth(options);
  ASSERT_GT(completeWidth, 0u);
  EXPECT_EQ(partialWidth, completeWidth * 2);
  EXPECT_EQ(legacyWidth, partialWidth);
}

PAGX_TEST(PAGXPPTTest, MultipleShadowStylesAndFilters) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {160, 120};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.3f, 0.7f, 0.9f, 1.0f}));

  auto* ds1 = doc->makeNode<pagx::DropShadowStyle>();
  ds1->offsetX = 5;
  ds1->offsetY = 5;
  ds1->blurX = 3;
  ds1->blurY = 3;
  ds1->color = {0.0f, 0.0f, 0.0f, 0.5f};
  layer->styles.push_back(ds1);

  auto* ds2 = doc->makeNode<pagx::DropShadowStyle>();
  ds2->offsetX = 10;
  ds2->offsetY = 10;
  ds2->blurX = 6;
  ds2->blurY = 6;
  ds2->color = {0.2f, 0.0f, 0.4f, 0.4f};
  layer->styles.push_back(ds2);

  auto* blur = doc->makeNode<pagx::BlurFilter>();
  blur->blurX = 2;
  blur->blurY = 2;
  layer->filters.push_back(blur);

  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "multi_shadow"));
}

//==============================================================================
// TextBox container (writeTextBoxGroup) — exercised by nesting Text inside a
// TextBox with explicit size so the textbox shape frame is emitted.
//==============================================================================

PAGX_TEST(PAGXPPTTest, TextBoxContainerSingleText) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->position = {50, 50};
  textBox->width = 300;
  textBox->height = 200;
  textBox->textAlign = pagx::TextAlign::Center;
  textBox->lineHeight = 28;

  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Hello World";
  text->fontFamily = "Arial";
  text->fontSize = 24;

  auto* fill = MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f});

  textBox->elements.push_back(text);
  textBox->elements.push_back(fill);

  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);
  doc->applyLayout();
  auto body = WritePPTDocumentXML(doc.get(), {});
  EXPECT_NE(body.find("<a:bodyPr wrap=\"square\""), std::string::npos);
  EXPECT_EQ(body.find("<a:bodyPr wrap=\"none\""), std::string::npos);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_container_single"));
}

PAGX_TEST(PAGXPPTTest, TextBoxEmbeddedSingleLineDisablesAutoWrap) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->position = {40, 40};
  textBox->width = 120;
  textBox->height = 60;

  auto* text = doc->makeNode<pagx::Text>();
  text->text = "ABCD";
  text->fontFamily = "Arial";
  text->fontSize = 32;
  text->letterSpacing = 8;

  // Embedded text normally takes the bounds-only TextLayout path. Complete glyph positions prove
  // that this authored text has one horizontal baseline, so native PPT export can safely suppress
  // PowerPoint's independent wrapping pass.
  auto* glyphRun =
      MakeEmbeddedGlyphRun(doc.get(), {{0.0f, 0.0f}, {30.0f, 0.0f}, {60.0f, 0.0f}, {90.0f, 0.0f}},
                           pagx::Rect::MakeXYWH(0, 0, 120, 40), 36.0f, text->fontSize);
  text->glyphRuns.push_back(glyphRun);

  pagx::TextLayoutParams params = {};
  params.boxWidth = textBox->width;
  params.boxHeight = textBox->height;
  pagx::FontConfig fontConfig;
  // The editable pass re-shapes "ABCD" from scratch through the platform font stack; web has no
  // system fonts, so the repo fixture keeps the editable lines non-empty there.
  fontConfig.addFallbackFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0);
  pagx::LayoutContext layoutContext(&fontConfig);
  auto textElements = pagx::TextLayout::MakeElements({text});
  auto embeddedLayout = pagx::TextLayout::Layout(textElements, params, &layoutContext);
  EXPECT_EQ(embeddedLayout.getTextLines(text), nullptr);
  auto editableLayout = pagx::TextLayout::Layout(textElements, params, &layoutContext, false);
  auto* editableLines = editableLayout.getTextLines(text);
  ASSERT_NE(editableLines, nullptr);
  ASSERT_EQ(editableLines->size(), 1u);
  EXPECT_EQ(editableLines->front().byteStart, 0u);
  EXPECT_EQ(editableLines->front().byteEnd, text->text.size());

  textBox->elements.push_back(text);
  textBox->elements.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);
  doc->applyLayout();

  pagx::PPTExportOptions options;
  options.ignoreGlyphRuns = true;
  auto body = WritePPTDocumentXML(doc.get(), options);
  EXPECT_NE(body.find("<a:t>ABCD</a:t>"), std::string::npos);
  EXPECT_NE(body.find("<a:bodyPr wrap=\"none\""), std::string::npos);
  EXPECT_EQ(body.find("<a:bodyPr wrap=\"square\""), std::string::npos);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_embedded_editable_lines", options));
}

PAGX_TEST(PAGXPPTTest, TextBoxEmbeddedSingleLineRejectsHostInferredBreaks) {
  auto doc = pagx::PAGXDocument::Make(400, 240);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->position = {40, 40};
  textBox->width = 100;
  textBox->height = 180;

  auto* text = doc->makeNode<pagx::Text>();
  text->text = "石破天惊";
  text->fontFamily = "Noto Serif SC";
  text->fontStyle = "Black";
  text->fontSize = 72;
  text->letterSpacing = 8;
  text->glyphRuns.push_back(
      MakeEmbeddedGlyphRun(doc.get(), {{0.0f, 0.0f}, {80.0f, 0.0f}, {160.0f, 0.0f}, {240.0f, 0.0f}},
                           pagx::Rect::MakeXYWH(0, 0, 320, 103), 83.0f, text->fontSize));

  pagx::TextLayoutParams params = {};
  params.boxWidth = textBox->width;
  params.boxHeight = textBox->height;
  pagx::FontConfig fontConfig;
  // Same as TextBoxEmbeddedSingleLineDisablesAutoWrap: web has no system fonts, so register the
  // serif fixture (matching the authored family) as the fallback for the editable re-shaping pass.
  fontConfig.addFallbackFont(ProjectPath::Absolute("resources/font/NotoSerifSC-Regular.otf"), 0);
  pagx::LayoutContext layoutContext(&fontConfig);
  auto editableLayout = pagx::TextLayout::Layout(pagx::TextLayout::MakeElements({text}), params,
                                                 &layoutContext, false);
  auto* editableLines = editableLayout.getTextLines(text);
  ASSERT_NE(editableLines, nullptr);
  ASSERT_GT(editableLines->size(), 1u);

  textBox->elements.push_back(text);
  textBox->elements.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);
  doc->applyLayout();

  pagx::PPTExportOptions options;
  options.ignoreGlyphRuns = true;
  auto body = WritePPTDocumentXML(doc.get(), options);
  EXPECT_NE(body.find("<a:bodyPr wrap=\"none\""), std::string::npos);
  EXPECT_NE(body.find("<a:t>石破天惊</a:t>"), std::string::npos);
  EXPECT_EQ(body.find("<a:br"), std::string::npos);
}

PAGX_TEST(PAGXPPTTest, ModifierTextBoxEmbeddedSingleLineDisablesAutoWrap) {
  auto doc = pagx::PAGXDocument::Make(1200, 240);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* group = doc->makeNode<pagx::Group>();

  auto* text = doc->makeNode<pagx::Text>();
  text->text = "石破天惊";
  text->fontFamily = "Noto Serif SC";
  text->fontStyle = "Black";
  text->fontSize = 72;
  text->letterSpacing = 8;
  text->glyphRuns.push_back(
      MakeEmbeddedGlyphRun(doc.get(), {{0.0f, 0.0f}, {80.0f, 0.0f}, {160.0f, 0.0f}, {240.0f, 0.0f}},
                           pagx::Rect::MakeXYWH(0, 0, 940, 103), 83.0f, text->fontSize));
  group->elements.push_back(text);
  group->elements.push_back(MakeSolidFill(doc.get(), {0.1f, 0.1f, 0.1f, 1.0f}));
  layer->contents.push_back(group);

  // This sibling TextBox is a modifier for the preceding Text group, matching the imported PAGX
  // structure that exposed the 石破天惊 3+1 line split in PowerPoint/LibreOffice.
  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->width = 940;
  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);
  doc->applyLayout();

  pagx::PPTExportOptions options;
  options.ignoreGlyphRuns = true;
  auto body = WritePPTDocumentXML(doc.get(), options);
  EXPECT_NE(body.find("<a:bodyPr wrap=\"none\""), std::string::npos);
  EXPECT_NE(body.find("<a:t>石破天惊</a:t>"), std::string::npos);
  EXPECT_EQ(body.find("<a:br"), std::string::npos);
  ASSERT_TRUE(ExportAndVerify(*doc, "modifier_textbox_embedded_single_line", options));
}

PAGX_TEST(PAGXPPTTest, ModifierTextBoxEmbeddedMultipleLinesKeepsBoundedWrapFallback) {
  auto doc = pagx::PAGXDocument::Make(1200, 240);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* group = doc->makeNode<pagx::Group>();

  auto* text = doc->makeNode<pagx::Text>();
  text->text = "石破天惊";
  text->fontFamily = "Noto Serif SC";
  text->fontSize = 72;
  text->glyphRuns.push_back(
      MakeEmbeddedGlyphRun(doc.get(), {{0.0f, 0.0f}, {80.0f, 0.0f}, {0.0f, 96.0f}, {80.0f, 96.0f}},
                           pagx::Rect::MakeXYWH(0, 0, 940, 206), 83.0f, text->fontSize));
  group->elements.push_back(text);
  group->elements.push_back(MakeSolidFill(doc.get(), {0.1f, 0.1f, 0.1f, 1.0f}));
  layer->contents.push_back(group);

  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->width = 940;
  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);
  doc->applyLayout();

  pagx::PPTExportOptions options;
  options.ignoreGlyphRuns = true;
  auto body = WritePPTDocumentXML(doc.get(), options);
  EXPECT_NE(body.find("<a:bodyPr wrap=\"square\""), std::string::npos);
  EXPECT_EQ(body.find("<a:bodyPr wrap=\"none\""), std::string::npos);
}

PAGX_TEST(PAGXPPTTest, ModifierTextBoxSiblingRenderPositionsRemainSeparateLines) {
  auto doc = pagx::PAGXDocument::Make(400, 240);
  auto* layer = doc->makeNode<pagx::Layer>();

  auto makeText = [&](const char* content, float y) {
    auto* text = doc->makeNode<pagx::Text>();
    text->text = content;
    text->position = {40.0f, y};
    text->fontFamily = "Arial";
    text->fontSize = 32.0f;
    text->glyphRuns.push_back(MakeEmbeddedGlyphRun(
        doc.get(), {{0.0f, 0.0f}}, pagx::Rect::MakeXYWH(0, 0, 32, 40), 36.0f, text->fontSize));
    layer->contents.push_back(text);
  };
  makeText("A", 40.0f);
  makeText("B", 120.0f);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));

  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->position = {40.0f, 40.0f};
  textBox->width = 200.0f;
  textBox->height = 160.0f;
  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);
  doc->applyLayout();

  pagx::PPTExportOptions options;
  options.ignoreGlyphRuns = true;
  auto body = WritePPTDocumentXML(doc.get(), options);
  // Both runs use the same GlyphRun-local baseline, but their Text render positions place them on
  // different visual lines. Comparing absolute baselines must retain bounded wrapping.
  EXPECT_NE(body.find("<a:bodyPr wrap=\"square\""), std::string::npos);
  EXPECT_EQ(body.find("<a:bodyPr wrap=\"none\""), std::string::npos);
}

PAGX_TEST(PAGXPPTTest, TextBoxContainerMultipleTexts) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->position = {50, 50};
  textBox->width = 300;
  textBox->height = 200;
  textBox->textAlign = pagx::TextAlign::Justify;

  auto* t1 = doc->makeNode<pagx::Text>();
  t1->text = "Line one ";
  t1->fontFamily = "Arial";
  t1->fontSize = 20;

  auto* t2 = doc->makeNode<pagx::Text>();
  t2->text = "and line two";
  t2->fontFamily = "Arial";
  t2->fontSize = 20;

  textBox->elements.push_back(t1);
  textBox->elements.push_back(t2);
  textBox->elements.push_back(MakeSolidFill(doc.get(), {0.2f, 0.2f, 0.2f, 1.0f}));

  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_container_multi"));
}

PAGX_TEST(PAGXPPTTest, TextBoxContainerEmpty) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->position = {50, 50};
  textBox->width = 200;
  textBox->height = 100;
  // No Text children — CollectRichTextRuns returns empty, writeTextBoxGroup
  // should early-return without emitting a shape.
  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_container_empty"));
}

PAGX_TEST(PAGXPPTTest, TextBoxContainerWithNestedGroupFill) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->position = {50, 50};
  textBox->width = 300;
  textBox->height = 200;

  auto* outerText = doc->makeNode<pagx::Text>();
  outerText->text = "Outer ";
  outerText->fontFamily = "Arial";
  outerText->fontSize = 22;

  auto* innerGroup = doc->makeNode<pagx::Group>();
  auto* innerText = doc->makeNode<pagx::Text>();
  innerText->text = "Inner";
  innerText->fontFamily = "Arial";
  innerText->fontSize = 22;
  innerGroup->elements.push_back(innerText);
  innerGroup->elements.push_back(MakeSolidFill(doc.get(), {1.0f, 0.0f, 0.0f, 1.0f}));

  textBox->elements.push_back(outerText);
  textBox->elements.push_back(innerGroup);
  textBox->elements.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 1.0f, 1.0f}));

  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_nested_group_fill"));
}

PAGX_TEST(PAGXPPTTest, TextBoxContainerVerticalWriting) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->position = {50, 50};
  textBox->width = 100;
  textBox->height = 300;
  textBox->writingMode = pagx::WritingMode::Vertical;

  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Vertical";
  text->fontFamily = "Arial";
  text->fontSize = 24;

  textBox->elements.push_back(text);
  textBox->elements.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));

  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_vertical"));
}

PAGX_TEST(PAGXPPTTest, TextBoxContainerAutoSize) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->position = {50, 100};
  // width/height unset (NaN default) so the writer falls back to the
  // character-count heuristic inside writeTextBoxGroup.
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Auto";
  text->fontFamily = "Arial";
  text->fontSize = 24;

  textBox->elements.push_back(text);
  textBox->elements.push_back(MakeSolidFill(doc.get(), {0.1f, 0.1f, 0.1f, 1.0f}));

  layer->contents.push_back(textBox);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_auto_size"));
}

//==============================================================================
// Native text feature coverage: multiline, run stroke, run gradient.
//==============================================================================

PAGX_TEST(PAGXPPTTest, NativeTextMultilineWrittenAsParagraphs) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "a\nb\n\nc";
  text->position = {100, 100};
  text->fontFamily = "Arial";
  text->fontSize = 20;

  layer->contents.push_back(text);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "text_multiline_blank"));
}

PAGX_TEST(PAGXPPTTest, NativeTextWithStrokeOnRun) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Outline";
  text->position = {100, 150};
  text->fontFamily = "Arial";
  text->fontSize = 36;

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* fSolid = doc->makeNode<pagx::SolidColor>();
  fSolid->color = {1.0f, 1.0f, 1.0f, 1.0f};
  fill->color = fSolid;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 2;
  auto* sSolid = doc->makeNode<pagx::SolidColor>();
  sSolid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = sSolid;

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "text_stroke_on_run"));
}

PAGX_TEST(PAGXPPTTest, NativeTextWithRadialGradientFill) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Radial";
  text->position = {100, 150};
  text->fontFamily = "Arial";
  text->fontSize = 32;

  auto* grad = doc->makeNode<pagx::RadialGradient>();
  grad->center = {200, 150};
  grad->radius = 100;
  auto* s0 = doc->makeNode<pagx::ColorStop>();
  s0->offset = 0;
  s0->color = {1.0f, 0.9f, 0.2f, 1.0f};
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 1;
  s1->color = {0.8f, 0.2f, 0.1f, 1.0f};
  grad->colorStops.push_back(s0);
  grad->colorStops.push_back(s1);

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "text_radial_fill"));
}

//==============================================================================
// scrollRect rasterization toggle. The bake-vs-drop path for masks is covered
// by the Mask* tests above, and tiled patterns are always baked so no toggle
// test is needed for them.
//==============================================================================

PAGX_TEST(PAGXPPTTest, ScrollRectBakeDefault) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->hasScrollRect = true;
  layer->scrollRect = {50, 50, 200, 150};
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {300, 200};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.6f, 0.8f, 0.4f, 1.0f}));
  doc->layers.push_back(layer);
  pagx::PPTExportOptions options;
  options.bakeUnsupported = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "scrollrect_bake_default", options));
}

PAGX_TEST(PAGXPPTTest, ScrollRectBakeDisabled) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->hasScrollRect = true;
  layer->scrollRect = {50, 50, 200, 150};
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {300, 200};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.6f, 0.8f, 0.4f, 1.0f}));
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "scrollrect_bake_disabled", options));
}

PAGX_TEST(PAGXPPTTest, BridgeContoursDisabled) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 50);
  pathData->lineTo(350, 50);
  pathData->lineTo(350, 350);
  pathData->lineTo(50, 350);
  pathData->close();
  pathData->moveTo(150, 150);
  pathData->lineTo(250, 150);
  pathData->lineTo(250, 250);
  pathData->lineTo(150, 250);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.5f, 0.5f, 0.7f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bridgeContours = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "bridge_disabled", options));
}

//==============================================================================
// ImagePattern non-decal (clamp) + tile x/y only variants to exercise
// writeImagePatternAsPicture early-return branches.
//==============================================================================

PAGX_TEST(PAGXPPTTest, ImagePatternClampX) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};
  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Clamp;
  pattern->tileModeY = pagx::TileMode::Decal;
  pattern->matrix = {20, 0, 0, 20, 140, 100};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_clamp_x"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternIdentityMatrix) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};
  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  // Identity matrix triggers the hasTransform=false branch in
  // writeImagePatternFill so WriteDefaultStretch is used.
  pattern->matrix = {1, 0, 0, 1, 0, 0};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_identity_matrix"));
}

//==============================================================================
// Composition instance layer: a Layer referencing a Composition propagates
// children through writeLayer's composition loop (separate from layer->children).
//==============================================================================

PAGX_TEST(PAGXPPTTest, LayerWithCompositionInstance) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* comp = doc->makeNode<pagx::Composition>();
  comp->width = 400;
  comp->height = 300;
  auto* inner = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {150, 100};
  inner->contents.push_back(rect);
  inner->contents.push_back(MakeSolidFill(doc.get(), {0.3f, 0.6f, 0.3f, 1.0f}));
  comp->layers.push_back(inner);

  auto* outer = doc->makeNode<pagx::Layer>();
  outer->composition = comp;
  doc->layers.push_back(outer);
  ASSERT_TRUE(ExportAndVerify(*doc, "layer_composition"));
}

//==============================================================================
// Probe-friendly content that stays on the vector (non-raster) path so the
// feature probe returns cleanly with no unsupported features — covers the
// "no escalation" branch of ProbeLayerFeatures / needsRasterization.
//==============================================================================

PAGX_TEST(PAGXPPTTest, AllSupportedFeaturesNoEscalation) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->blendMode = pagx::BlendMode::Multiply;

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* grad = doc->makeNode<pagx::LinearGradient>();
  grad->startPoint = {100, 100};
  grad->endPoint = {300, 200};
  auto* s0 = doc->makeNode<pagx::ColorStop>();
  s0->offset = 0;
  s0->color = {1.0f, 0.2f, 0.1f, 1.0f};
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 1;
  s1->color = {0.1f, 0.4f, 0.9f, 1.0f};
  grad->colorStops.push_back(s0);
  grad->colorStops.push_back(s1);
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "all_supported"));
}

//==============================================================================
// Edge cases for PPTContourUtils: reversed opposite-winding contour groups and
// grouping multiple outer/inner pairs.
//==============================================================================

PAGX_TEST(PAGXPPTTest, PathEvenOddMultipleNestedHoles) {
  auto doc = pagx::PAGXDocument::Make(600, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  // Outer A
  pathData->moveTo(50, 50);
  pathData->lineTo(250, 50);
  pathData->lineTo(250, 350);
  pathData->lineTo(50, 350);
  pathData->close();
  // Hole in A
  pathData->moveTo(100, 100);
  pathData->lineTo(200, 100);
  pathData->lineTo(200, 300);
  pathData->lineTo(100, 300);
  pathData->close();
  // Outer B
  pathData->moveTo(350, 50);
  pathData->lineTo(550, 50);
  pathData->lineTo(550, 350);
  pathData->lineTo(350, 350);
  pathData->close();
  // Hole in B
  pathData->moveTo(400, 100);
  pathData->lineTo(500, 100);
  pathData->lineTo(500, 300);
  pathData->lineTo(400, 300);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.4f, 0.6f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "path_multi_nested"));
}

PAGX_TEST(PAGXPPTTest, PathEvenOddCubicContour) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 200);
  pathData->cubicTo(50, 50, 350, 50, 350, 200);
  pathData->cubicTo(350, 350, 50, 350, 50, 200);
  pathData->close();
  pathData->moveTo(150, 200);
  pathData->cubicTo(150, 150, 250, 150, 250, 200);
  pathData->cubicTo(250, 250, 150, 250, 150, 200);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.3f, 0.7f, 0.2f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "path_cubic_evenodd"));
}

//==============================================================================
// Coverage boost: bridgeContours=true exercises PPTContourUtils ParsePathContours
// branches plus PPTGeomEmitter EmitBridgedGroup and EmitGroupCustGeom paths that
// the default options never reach.
//==============================================================================

PAGX_TEST(PAGXPPTTest, BridgeContoursLineEvenOdd) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 50);
  pathData->lineTo(350, 50);
  pathData->lineTo(350, 350);
  pathData->lineTo(50, 350);
  pathData->close();
  pathData->moveTo(150, 150);
  pathData->lineTo(250, 150);
  pathData->lineTo(250, 250);
  pathData->lineTo(150, 250);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  fill->color = MakeSolidFill(doc.get(), {0.2f, 0.6f, 0.4f, 1.0f})->color;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bridgeContours = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "bridge_line_evenodd", options));
}

PAGX_TEST(PAGXPPTTest, BridgeContoursOpenInnerContour) {
  // Inner ring is unclosed: exercises PathContour::closed=false branches in
  // EmitContour / EmitBridgedGroup and the inner.segs.empty() guard.
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 50);
  pathData->lineTo(350, 50);
  pathData->lineTo(350, 350);
  pathData->lineTo(50, 350);
  pathData->close();
  pathData->moveTo(150, 150);
  pathData->lineTo(250, 150);
  pathData->lineTo(250, 250);
  pathData->lineTo(150, 250);
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  fill->color = MakeSolidFill(doc.get(), {0.4f, 0.5f, 0.7f, 1.0f})->color;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bridgeContours = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "bridge_open_inner", options));
}

PAGX_TEST(PAGXPPTTest, BridgeContoursCubicNested) {
  // Cubic outer + cubic inner: drives SegmentTwiceSignedArea cubic branch, the
  // SegmentMidpoint cubic branch, and ReverseContour's Cubic verb branch when
  // AdjustWindingForEvenOdd flips the inner.
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 200);
  pathData->cubicTo(50, 50, 350, 50, 350, 200);
  pathData->cubicTo(350, 350, 50, 350, 50, 200);
  pathData->close();
  pathData->moveTo(150, 200);
  pathData->cubicTo(150, 130, 250, 130, 250, 200);
  pathData->cubicTo(250, 270, 150, 270, 150, 200);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  fill->color = MakeSolidFill(doc.get(), {0.6f, 0.4f, 0.3f, 1.0f})->color;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bridgeContours = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "bridge_cubic_nested", options));
}

PAGX_TEST(PAGXPPTTest, BridgeContoursQuadNested) {
  // Quad outer + quad inner: drives SegmentTwiceSignedArea quad branch and the
  // SegmentMidpoint / ReverseContour quad branches.
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 200);
  pathData->quadTo(50, 50, 200, 50);
  pathData->quadTo(350, 50, 350, 200);
  pathData->quadTo(350, 350, 200, 350);
  pathData->quadTo(50, 350, 50, 200);
  pathData->close();
  pathData->moveTo(150, 200);
  pathData->quadTo(150, 130, 200, 130);
  pathData->quadTo(250, 130, 250, 200);
  pathData->quadTo(250, 270, 200, 270);
  pathData->quadTo(150, 270, 150, 200);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  fill->color = MakeSolidFill(doc.get(), {0.2f, 0.5f, 0.8f, 1.0f})->color;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bridgeContours = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "bridge_quad_nested", options));
}

PAGX_TEST(PAGXPPTTest, BridgeContoursMultipleDisjointGroups) {
  // Two disjoint outer rings each with a hole: PrepareContourGroups produces
  // multiple groups so writePath emits one <p:sp> per group via
  // EmitGroupCustGeom + StandaloneStrokelessPath marker.
  auto doc = pagx::PAGXDocument::Make(600, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 50);
  pathData->lineTo(250, 50);
  pathData->lineTo(250, 350);
  pathData->lineTo(50, 350);
  pathData->close();
  pathData->moveTo(100, 100);
  pathData->lineTo(200, 100);
  pathData->lineTo(200, 300);
  pathData->lineTo(100, 300);
  pathData->close();
  pathData->moveTo(350, 50);
  pathData->lineTo(550, 50);
  pathData->lineTo(550, 350);
  pathData->lineTo(350, 350);
  pathData->close();
  pathData->moveTo(400, 100);
  pathData->lineTo(500, 100);
  pathData->lineTo(500, 300);
  pathData->lineTo(400, 300);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  fill->color = MakeSolidFill(doc.get(), {0.3f, 0.6f, 0.4f, 1.0f})->color;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bridgeContours = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "bridge_multi_disjoint", options));
}

PAGX_TEST(PAGXPPTTest, BridgeContoursMultipleDisjointWithStroke) {
  // Same multi-group geometry as above but with a Stroke painter so the
  // per-group <p:sp> goes through writeShapeTail with a stroke.
  auto doc = pagx::PAGXDocument::Make(600, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 50);
  pathData->lineTo(250, 50);
  pathData->lineTo(250, 350);
  pathData->lineTo(50, 350);
  pathData->close();
  pathData->moveTo(350, 50);
  pathData->lineTo(550, 50);
  pathData->lineTo(550, 350);
  pathData->lineTo(350, 350);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  fill->color = MakeSolidFill(doc.get(), {0.5f, 0.7f, 0.4f, 1.0f})->color;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4;
  stroke->cap = pagx::LineCap::Round;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bridgeContours = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "bridge_multi_disjoint_stroke", options));
}

PAGX_TEST(PAGXPPTTest, BridgeContoursWindingFillRule) {
  // Bridging with FillRule::Winding: AdjustWindingForEvenOdd is skipped so the
  // fillRule != EvenOdd branch in PrepareContourGroups runs.
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 50);
  pathData->lineTo(350, 50);
  pathData->lineTo(350, 350);
  pathData->lineTo(50, 350);
  pathData->close();
  pathData->moveTo(150, 150);
  pathData->lineTo(250, 150);
  pathData->lineTo(250, 250);
  pathData->lineTo(150, 250);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::Winding;
  fill->color = MakeSolidFill(doc.get(), {0.7f, 0.5f, 0.3f, 1.0f})->color;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bridgeContours = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "bridge_winding", options));
}

PAGX_TEST(PAGXPPTTest, BridgeContoursTextToPath) {
  // GlyphRun text under bridgeContours: writeTextAsPath drives
  // PrepareContourGroups + EmitGroupCustGeom for each glyph group.
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();

  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  // Glyph 1: rectangular outer + smaller inner rect → bridged group
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->advance = 600;
  glyph->path = doc->makeNode<pagx::PathData>();
  glyph->path->moveTo(50, 50);
  glyph->path->lineTo(550, 50);
  glyph->path->lineTo(550, 700);
  glyph->path->lineTo(50, 700);
  glyph->path->close();
  glyph->path->moveTo(150, 150);
  glyph->path->lineTo(450, 150);
  glyph->path->lineTo(450, 600);
  glyph->path->lineTo(150, 600);
  glyph->path->close();
  font->glyphs.push_back(glyph);

  auto* text = doc->makeNode<pagx::Text>();
  text->text = "O";
  text->position = {100, 130};
  text->fontSize = 96.0f;

  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 96.0f;
  run->glyphs = {1};
  text->glyphRuns.push_back(run);

  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.1f, 0.1f, 0.1f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.convertTextToPath = true;
  options.bridgeContours = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "bridge_text_to_path", options));
}

//==============================================================================
// Coverage boost: PPTStyleEmitter and PPTFeatureProbe edge cases.
//==============================================================================

PAGX_TEST(PAGXPPTTest, ConicGradientFillVectorFallback) {
  // bakeUnsupported=false: ProbeLayerFeatures still flags conic but the
  // raster path is skipped so writeColorSource emits the last-resort circular
  // gradient (covers PPTStyleEmitter ConicGradient branch lines 231-238).
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 200};

  auto* grad = doc->makeNode<pagx::ConicGradient>();
  grad->center = {200, 150};
  grad->startAngle = 0;
  grad->endAngle = 360;
  auto* s0 = doc->makeNode<pagx::ColorStop>();
  s0->offset = 0;
  s0->color = {1.0f, 0.0f, 0.0f, 1.0f};
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 1;
  s1->color = {0.0f, 0.0f, 1.0f, 1.0f};
  grad->colorStops.push_back(s0);
  grad->colorStops.push_back(s1);

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "conic_vector_fallback", options));
}

PAGX_TEST(PAGXPPTTest, DiamondGradientFillVectorFallback) {
  // Same idea as conic fallback: emits the diamond-as-rect gradient via
  // PPTStyleEmitter DiamondGradient branch lines 244-251.
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 200};

  auto* grad = doc->makeNode<pagx::DiamondGradient>();
  grad->center = {200, 150};
  grad->radius = 100;
  auto* s0 = doc->makeNode<pagx::ColorStop>();
  s0->offset = 0;
  s0->color = {1.0f, 0.6f, 0.0f, 1.0f};
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 1;
  s1->color = {0.0f, 0.3f, 0.6f, 1.0f};
  grad->colorStops.push_back(s0);
  grad->colorStops.push_back(s1);

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "diamond_vector_fallback", options));
}

PAGX_TEST(PAGXPPTTest, FillRuleEvenOddSinglePathDataFlat) {
  // Single-contour path with EvenOdd: PrepareContourGroups path is bypassed
  // (contours.size() <= 1), exercising writeContourGeom's flat-emit fast path.
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 50);
  pathData->lineTo(350, 50);
  pathData->lineTo(350, 250);
  pathData->lineTo(50, 250);
  pathData->close();
  path->data = pathData;

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  fill->color = MakeSolidFill(doc.get(), {0.4f, 0.6f, 0.9f, 1.0f})->color;

  layer->contents.push_back(path);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bridgeContours = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "single_contour_evenodd_bridge", options));
}

PAGX_TEST(PAGXPPTTest, FillBlendNonRasterizedDropped) {
  // Fill has non-Normal blendMode but bakeUnsupported=false: the
  // PPTFeatureProbe Fill branch (lines 159-160) flags it but writePath emits
  // the geometry without rasterizing, so the blend mode is silently dropped.
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->blendMode = pagx::BlendMode::HardLight;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.7f, 0.4f, 0.2f, 1.0f};
  fill->color = solid;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = false;
  ASSERT_TRUE(ExportAndVerify(*doc, "fill_blend_dropped", options));
}

PAGX_TEST(PAGXPPTTest, StrokeBlendNonNormalProbed) {
  // Stroke->blendMode != Normal: covers PPTFeatureProbe Stroke branch
  // (lines 167-169 hasUnsupportedBlend on the stroke probe).
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* path = doc->makeNode<pagx::Path>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(50, 100);
  pathData->lineTo(350, 100);
  path->data = pathData;

  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 5;
  stroke->blendMode = pagx::BlendMode::HardLight;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.4f, 0.8f, 1.0f};
  stroke->color = solid;

  layer->contents.push_back(path);
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "stroke_blend_probed", options));
}

PAGX_TEST(PAGXPPTTest, RadialGradientWideGamutEscalated) {
  // Radial gradient with a wide-gamut stop: covers
  // PPTFeatureProbe::ProbeColorSource RadialGradient branch (lines 122-124).
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 200};

  auto* grad = doc->makeNode<pagx::RadialGradient>();
  grad->center = {200, 150};
  grad->radius = 100;
  auto* s0 = doc->makeNode<pagx::ColorStop>();
  s0->offset = 0;
  s0->color = {1.0f, 0.2f, 0.1f, 1.0f};
  s0->color.colorSpace = pagx::ColorSpace::DisplayP3;
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 1;
  s1->color = {0.1f, 0.4f, 0.9f, 1.0f};
  grad->colorStops.push_back(s0);
  grad->colorStops.push_back(s1);

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "radial_widegamut_raster", options));
}

PAGX_TEST(PAGXPPTTest, ConicGradientWideGamutEscalated) {
  // Conic gradient with a wide-gamut stop: covers
  // PPTFeatureProbe::ProbeColorSource ConicGradient wide-gamut branch (line 129).
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 200};

  auto* grad = doc->makeNode<pagx::ConicGradient>();
  grad->center = {200, 150};
  auto* s0 = doc->makeNode<pagx::ColorStop>();
  s0->offset = 0;
  s0->color = {1.0f, 0.0f, 0.0f, 1.0f};
  s0->color.colorSpace = pagx::ColorSpace::DisplayP3;
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 1;
  s1->color = {0.0f, 0.0f, 1.0f, 1.0f};
  grad->colorStops.push_back(s0);
  grad->colorStops.push_back(s1);

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "conic_widegamut_raster", options));
}

PAGX_TEST(PAGXPPTTest, DiamondGradientWideGamutEscalated) {
  // Diamond gradient with a wide-gamut stop: covers
  // PPTFeatureProbe::ProbeColorSource DiamondGradient wide-gamut branch (line 135).
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 200};

  auto* grad = doc->makeNode<pagx::DiamondGradient>();
  grad->center = {200, 150};
  grad->radius = 100;
  auto* s0 = doc->makeNode<pagx::ColorStop>();
  s0->offset = 0;
  s0->color = {1.0f, 0.5f, 0.0f, 1.0f};
  s0->color.colorSpace = pagx::ColorSpace::DisplayP3;
  auto* s1 = doc->makeNode<pagx::ColorStop>();
  s1->offset = 1;
  s1->color = {0.0f, 0.3f, 0.6f, 1.0f};
  grad->colorStops.push_back(s0);
  grad->colorStops.push_back(s1);

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = grad;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  pagx::PPTExportOptions options;
  options.bakeUnsupported = true;
  ASSERT_TRUE(ExportAndVerify(*doc, "diamond_widegamut_raster", options));
}

PAGX_TEST(PAGXPPTTest, NestedTextBoxFeatureProbe) {
  // TextBox containing nested TextPath: ProbeElementsFeatures TextBox branch
  // recurses into the box's elements (covers lines 181-185).
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* tb = doc->makeNode<pagx::TextBox>();
  tb->position = {200, 150};
  tb->width = 200;
  tb->height = 100;
  auto* txt = doc->makeNode<pagx::Text>();
  txt->text = "Hello";
  txt->fontSize = 18;
  auto* tp = doc->makeNode<pagx::TextPath>();
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(0, 0);
  pathData->lineTo(200, 0);
  tp->path = pathData;
  tb->elements.push_back(txt);
  tb->elements.push_back(tp);
  layer->contents.push_back(tb);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_nested_textpath_probe"));
}

//==============================================================================
// Coverage boost: ModifierResolver edge branches.
//==============================================================================

PAGX_TEST(PAGXPPTTest, PolystarZeroPointsResolved) {
  // Polystar with pointCount=0 returns empty path inside StarToTGFXPath /
  // PolygonToTGFXPath (covers the early-return guard).
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* star = doc->makeNode<pagx::Polystar>();
  star->type = pagx::PolystarType::Polygon;
  star->position = {200, 150};
  star->pointCount = 0;
  star->outerRadius = 80;
  layer->contents.push_back(star);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.4f, 0.4f, 0.4f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "polystar_zero_points"));
}

PAGX_TEST(PAGXPPTTest, PolygonTooFewPoints) {
  // Polygon with <3 points: PolygonToTGFXPath returns empty (numPoints<3 guard
  // at line 208-210).
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* poly = doc->makeNode<pagx::Polystar>();
  poly->type = pagx::PolystarType::Polygon;
  poly->position = {200, 150};
  poly->pointCount = 2;
  poly->outerRadius = 80;
  layer->contents.push_back(poly);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.5f, 0.5f, 0.5f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "polygon_two_points"));
}

PAGX_TEST(PAGXPPTTest, TrimPathOnPolystarPath) {
  // TrimPath applied to a Polystar (after resolveModifiers expands it): drives
  // PrimitiveToTGFXPath through the Path branch with renderScale path applied
  // because the wrapper Path keeps position=(0,0).
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* star = doc->makeNode<pagx::Polystar>();
  star->type = pagx::PolystarType::Star;
  star->position = {200, 150};
  star->pointCount = 5;
  star->outerRadius = 80;
  star->innerRadius = 40;
  star->outerRoundness = 0.2f;
  star->innerRoundness = 0.2f;
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->start = 0.1f;
  trim->end = 0.7f;
  trim->offset = 30;
  layer->contents.push_back(star);
  layer->contents.push_back(trim);
  auto* stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 3;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.2f, 0.2f, 0.6f, 1.0f};
  stroke->color = solid;
  layer->contents.push_back(stroke);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "trim_on_polystar"));
}

PAGX_TEST(PAGXPPTTest, RoundCornerZeroRadiusNoOp) {
  // RoundCorner with radius<=0 returns shape unchanged via the early-return
  // branch at ModifierResolver applyRoundCornerToElement.
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 100};
  auto* rc = doc->makeNode<pagx::RoundCorner>();
  rc->radius = 0;
  layer->contents.push_back(rect);
  layer->contents.push_back(rc);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.6f, 0.4f, 0.2f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "roundcorner_zero_noop"));
}

PAGX_TEST(PAGXPPTTest, MergePathInsideGroupResolved) {
  // MergePath inside a Group: resolveModifiers recurses into the group via
  // processVectorScope's Group branch and resolver re-runs scoped to the group.
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* group = doc->makeNode<pagx::Group>();
  group->position = {200, 150};
  auto* r1 = doc->makeNode<pagx::Rectangle>();
  r1->position = {-30, 0};
  r1->size = {120, 80};
  auto* r2 = doc->makeNode<pagx::Rectangle>();
  r2->position = {30, 0};
  r2->size = {120, 80};
  auto* mp = doc->makeNode<pagx::MergePath>();
  mp->mode = pagx::MergePathMode::Union;
  group->elements.push_back(r1);
  group->elements.push_back(r2);
  group->elements.push_back(mp);
  group->elements.push_back(MakeSolidFill(doc.get(), {0.7f, 0.4f, 0.4f, 1.0f}));
  layer->contents.push_back(group);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "mergepath_in_group"));
}

PAGX_TEST(PAGXPPTTest, RepeaterInsideGroupExpansion) {
  // Group containing a Repeater: covers Group->Group recursion + Repeater body
  // snapshot path inside resolve().
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* group = doc->makeNode<pagx::Group>();
  group->position = {100, 150};
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {0, 0};
  rect->size = {40, 40};
  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = 3;
  rep->position = {60, 0};
  group->elements.push_back(rect);
  group->elements.push_back(rep);
  group->elements.push_back(MakeSolidFill(doc.get(), {0.3f, 0.6f, 0.5f, 1.0f}));
  layer->contents.push_back(group);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "repeater_in_group"));
}

PAGX_TEST(PAGXPPTTest, RepeaterReversedScale) {
  // Repeater scale.x negative + fractional: SignedPow's negative branch (line
  // 47) and the fractional alpha multiplier branch (line 562-563) fire.
  auto doc = pagx::PAGXDocument::Make(500, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {120, 150};
  rect->size = {40, 40};
  auto* rep = doc->makeNode<pagx::Repeater>();
  rep->copies = 2.5f;
  rep->position = {60, 0};
  rep->scale = {-0.9f, 1.0f};
  rep->offset = 0.0f;
  rep->startAlpha = 1.0f;
  rep->endAlpha = 0.5f;
  layer->contents.push_back(rect);
  layer->contents.push_back(rep);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.5f, 0.3f, 0.7f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "repeater_negscale_frac"));
}

//==============================================================================
// Coverage boost: PPTTextWriter writeNativeText + writeTextBoxGroup paths the
// existing tests don't reach (multiline run with newlines, fauxBold/fauxItalic
// run-level effects, multiline TextBox via paragraph emitter).
//==============================================================================

PAGX_TEST(PAGXPPTTest, NativeTextFauxBoldItalic) {
  // fauxBold/fauxItalic without "Bold"/"Italic" font style: BuildRunStyle takes
  // the fauxBold-only branch (style.hasBold=true), and writeParagraphRun emits
  // the b="1" / i="1" attributes (PPTTextWriter lines 502, 505).
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Faux";
  text->position = {120, 100};
  text->fontFamily = "Arial";
  text->fontSize = 28;
  text->fauxBold = true;
  text->fauxItalic = true;
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "text_faux_bold_italic"));
}

PAGX_TEST(PAGXPPTTest, TextBoxJustifyTextAlign) {
  // TextBox with TextAlign::Justify: drives the algn="just" branch
  // (PPTTextWriter line 421).
  auto doc = pagx::PAGXDocument::Make(400, 250);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* tb = doc->makeNode<pagx::TextBox>();
  tb->position = {200, 100};
  tb->width = 220;
  tb->height = 100;
  tb->textAlign = pagx::TextAlign::Justify;
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Justified text content here.";
  text->fontFamily = "Arial";
  text->fontSize = 16;
  tb->elements.push_back(text);
  tb->elements.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  layer->contents.push_back(tb);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_justify"));
}

// Justify needs a bounded text area: with wrap="none" PowerPoint has no target line width to
// distribute the extra space across and silently falls back to start alignment. A modifier TextBox
// is a bare typography carrier with no resolved layout box, so it has no authored inline extent to
// wrap against — the exporter must still turn wrapping on for the justified paragraph.
PAGX_TEST(PAGXPPTTest, TextBoxJustifyAutoInlineExtentKeepsWrap) {
  auto doc = pagx::PAGXDocument::Make(400, 250);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Justified text content here.";
  text->fontFamily = "Arial";
  text->fontSize = 16;
  text->position = {40, 100};
  layer->contents.push_back(text);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  auto* tb = doc->makeNode<pagx::TextBox>();
  tb->textAlign = pagx::TextAlign::Justify;
  layer->contents.push_back(tb);
  doc->layers.push_back(layer);
  doc->applyLayout();

  ASSERT_TRUE(std::isnan(pagx::EffectiveTextBoxWidth(tb)))
      << "the box must stay auto-sized for this test to cover the justify fallback";

  pagx::PPTWriterContext writerContext;
  pagx::FontConfig fontConfig;
  pagx::LayoutContext layoutContext(&fontConfig);
  pagx::PPTWriter writer(&writerContext, doc.get(), {}, &layoutContext);
  pagx::XMLBuilder xml;
  writer.writeDocument(xml);
  auto body = xml.release();

  EXPECT_NE(body.find("<a:bodyPr wrap=\"square\""), std::string::npos);
  EXPECT_NE(body.find("algn=\"just\""), std::string::npos);
}

PAGX_TEST(PAGXPPTTest, TextBoxParagraphAlignMiddle) {
  // ParagraphAlign::Middle → bodyPr@anchor="ctr" via AddBodyPrAttrsForTextBox
  // line 528-531.
  auto doc = pagx::PAGXDocument::Make(400, 250);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* tb = doc->makeNode<pagx::TextBox>();
  tb->position = {200, 100};
  tb->width = 220;
  tb->height = 120;
  tb->paragraphAlign = pagx::ParagraphAlign::Middle;
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Center";
  text->fontFamily = "Arial";
  text->fontSize = 18;
  tb->elements.push_back(text);
  tb->elements.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  layer->contents.push_back(tb);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_paragraph_middle"));
}

PAGX_TEST(PAGXPPTTest, TextBoxParagraphAlignFar) {
  // ParagraphAlign::Far → bodyPr@anchor="b" via AddBodyPrAttrsForTextBox
  // line 528, 530-532.
  auto doc = pagx::PAGXDocument::Make(400, 250);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* tb = doc->makeNode<pagx::TextBox>();
  tb->position = {200, 100};
  tb->width = 220;
  tb->height = 120;
  tb->paragraphAlign = pagx::ParagraphAlign::Far;
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Far";
  text->fontFamily = "Arial";
  text->fontSize = 18;
  tb->elements.push_back(text);
  tb->elements.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  layer->contents.push_back(tb);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_paragraph_far"));
}

PAGX_TEST(PAGXPPTTest, TextBoxAnchorWidthZero) {
  // width=0 anchor mode with TextAlign::Center / End: drives the
  // emitTextBoxShapeFrame inline-anchor branch (lines 661-664).
  auto doc = pagx::PAGXDocument::Make(400, 250);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* tb = doc->makeNode<pagx::TextBox>();
  tb->position = {200, 100};
  tb->width = 0;
  tb->textAlign = pagx::TextAlign::Center;
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Anchor";
  text->fontFamily = "Arial";
  text->fontSize = 18;
  tb->elements.push_back(text);
  tb->elements.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  layer->contents.push_back(tb);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_anchor_width0_center"));
}

PAGX_TEST(PAGXPPTTest, TextBoxAnchorWidthZeroEnd) {
  auto doc = pagx::PAGXDocument::Make(400, 250);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* tb = doc->makeNode<pagx::TextBox>();
  tb->position = {300, 100};
  tb->width = 0;
  tb->textAlign = pagx::TextAlign::End;
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "AnchorEnd";
  text->fontFamily = "Arial";
  text->fontSize = 18;
  tb->elements.push_back(text);
  tb->elements.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  layer->contents.push_back(tb);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_anchor_width0_end"));
}

PAGX_TEST(PAGXPPTTest, TextBoxAnchorHeightZeroMiddle) {
  // height=0 anchor + ParagraphAlign::Middle / Far in horizontal mode: drives
  // the block-axis anchor branch (lines 673-676).
  auto doc = pagx::PAGXDocument::Make(400, 250);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* tb = doc->makeNode<pagx::TextBox>();
  tb->position = {200, 100};
  tb->width = 200;
  tb->height = 0;
  tb->paragraphAlign = pagx::ParagraphAlign::Middle;
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Mid";
  text->fontFamily = "Arial";
  text->fontSize = 18;
  tb->elements.push_back(text);
  tb->elements.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  layer->contents.push_back(tb);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_anchor_height0_middle"));
}

PAGX_TEST(PAGXPPTTest, TextBoxAnchorHeightZeroFar) {
  auto doc = pagx::PAGXDocument::Make(400, 250);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* tb = doc->makeNode<pagx::TextBox>();
  tb->position = {200, 200};
  tb->width = 200;
  tb->height = 0;
  tb->paragraphAlign = pagx::ParagraphAlign::Far;
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Far";
  text->fontFamily = "Arial";
  text->fontSize = 18;
  tb->elements.push_back(text);
  tb->elements.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  layer->contents.push_back(tb);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_anchor_height0_far"));
}

PAGX_TEST(PAGXPPTTest, TextBoxRichTextWithMultipleRuns) {
  // TextBox with two Text children sharing one Fill: CollectRichTextRuns
  // produces multiple runs that share style; the writeTextBoxGroup line-layout
  // path emits them inside a single <a:p>.
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* tb = doc->makeNode<pagx::TextBox>();
  tb->position = {200, 100};
  tb->width = 240;
  tb->height = 80;
  auto* t1 = doc->makeNode<pagx::Text>();
  t1->text = "Hello ";
  t1->fontFamily = "Arial";
  t1->fontSize = 18;
  auto* t2 = doc->makeNode<pagx::Text>();
  t2->text = "World";
  t2->fontFamily = "Arial";
  t2->fontSize = 18;
  tb->elements.push_back(t1);
  tb->elements.push_back(t2);
  tb->elements.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  layer->contents.push_back(tb);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_multi_runs"));
}

PAGX_TEST(PAGXPPTTest, TextBoxEmptyTextRunsSkipped) {
  // TextBox with all-empty Text children: CollectRichTextRuns rejects them
  // (line 585) and writeTextBoxGroup early-returns at runs.empty() (line 815).
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* tb = doc->makeNode<pagx::TextBox>();
  tb->position = {200, 100};
  tb->width = 200;
  tb->height = 60;
  auto* t = doc->makeNode<pagx::Text>();
  t->text = "";
  t->fontFamily = "Arial";
  t->fontSize = 14;
  tb->elements.push_back(t);
  tb->elements.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  layer->contents.push_back(tb);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "textbox_all_empty_runs"));
}

PAGX_TEST(PAGXPPTTest, NativeTextRtlBaseDirection) {
  // RTL paragraph base direction: HasRTLParagraphBase returns true so
  // emitNativeTextBody emits pPr@rtl=1 via WriteParagraphProperties.
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "אבג";  // Hebrew aleph-bet-gimel
  text->position = {200, 100};
  text->fontSize = 24;
  layer->contents.push_back(text);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "text_rtl"));
}

PAGX_TEST(PAGXPPTTest, NativeTextRtlAnchorEnd) {
  // RTL + TextAnchor::End: covers the rtl ? "l" : "r" branch in writeNativeText
  // (line 410-411).
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "אבג";
  text->position = {200, 100};
  text->fontSize = 24;
  text->textAnchor = pagx::TextAnchor::End;
  layer->contents.push_back(text);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.0f, 0.0f, 0.0f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "text_rtl_anchor_end"));
}

PAGX_TEST(PAGXPPTTest, NativeTextEmptyEarlyReturn) {
  // Text with empty string but non-empty fill: writeNativeText hits line 367-369
  // early return, but the surrounding scope still emits other shapes.
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 100};
  rect->size = {100, 60};
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "";
  text->position = {200, 100};
  text->fontSize = 24;
  layer->contents.push_back(rect);
  layer->contents.push_back(text);
  layer->contents.push_back(MakeSolidFill(doc.get(), {0.0f, 0.5f, 0.5f, 1.0f}));
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "text_empty_early_return"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternFill_NativeTilePathWithDimensions) {
  // ImagePattern + Repeat tiling on a real PNG: the bake fallback fails (no GPU
  // returns nullptr from RenderTiledPattern in tests), so the code falls
  // through to the native <a:tile> emit path (PPTStyleEmitter lines 328-353).
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Repeat;
  pattern->tileModeY = pagx::TileMode::Mirror;
  pattern->matrix = {2.0f, 0.0f, 0.0f, 1.5f, 5.0f, 7.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_native_tile"));
}

PAGX_TEST(PAGXPPTTest, ImagePatternFill_TileFlipNone) {
  // Tile with both axes Repeat (flip == "none" branch line 338).
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Repeat;
  pattern->tileModeY = pagx::TileMode::Repeat;
  pattern->matrix = {1.5f, 0.0f, 0.0f, 1.5f, 0.0f, 0.0f};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  ASSERT_TRUE(ExportAndVerify(*doc, "imagepattern_tile_flip_none"));
}

//==============================================================================
// PPTExporter::ToData — in-memory export
//==============================================================================

static std::string ReadFileBytes(const std::string& path) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file.good()) {
    return {};
  }
  auto size = static_cast<std::streamsize>(file.tellg());
  std::string contents(static_cast<size_t>(size), '\0');
  file.seekg(0);
  file.read(contents.data(), size);
  return contents;
}

// Every ZIP (and therefore every PPTX/OOXML container) begins with the local
// file header signature "PK\x03\x04".
static bool HasZipMagic(const pagx::Data* data) {
  if (data == nullptr || data->size() < 4) {
    return false;
  }
  const auto* bytes = data->bytes();
  return bytes[0] == 0x50 && bytes[1] == 0x4B && bytes[2] == 0x03 && bytes[3] == 0x04;
}

static std::shared_ptr<pagx::PAGXDocument> MakeSimplePPTDoc() {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 100};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {1.0f, 0.0f, 0.0f, 1.0f}));
  doc->layers.push_back(layer);
  return doc;
}

PAGX_TEST(PAGXPPTTest, ToData_SimpleDocument) {
  auto doc = MakeSimplePPTDoc();
  auto data = pagx::PPTExporter::ToData({doc.get()});
  ASSERT_NE(data, nullptr);
  EXPECT_GT(data->size(), 0u);
  EXPECT_TRUE(HasZipMagic(data.get()));
}

PAGX_TEST(PAGXPPTTest, ToData_EmptyDocument) {
  auto doc = pagx::PAGXDocument::Make(800, 600);
  auto data = pagx::PPTExporter::ToData({doc.get()});
  ASSERT_NE(data, nullptr);
  EXPECT_GT(data->size(), 0u);
  EXPECT_TRUE(HasZipMagic(data.get()));
}

// The in-memory archive is assembled from the same parts as the on-disk one and
// minizip zeroes the per-entry timestamps (zip_fileinfo{}), so ToData must be
// byte-for-byte identical to ToFile.
PAGX_TEST(PAGXPPTTest, ToData_MatchesToFile) {
  auto doc = MakeSimplePPTDoc();

  auto data = pagx::PPTExporter::ToData({doc.get()});
  ASSERT_NE(data, nullptr);
  ASSERT_GT(data->size(), 0u);

  auto path = PPTOutDir() + "/to_data_parity.pptx";
  ASSERT_TRUE(pagx::PPTExporter::ToFile({doc.get()}, path));
  auto fileBytes = ReadFileBytes(path);
  ASSERT_FALSE(fileBytes.empty());

  ASSERT_EQ(data->size(), fileBytes.size());
  EXPECT_EQ(0, std::memcmp(data->data(), fileBytes.data(), fileBytes.size()));
}

// A document with an embedded image produces media entries in the archive; the
// in-memory path must handle those binary parts the same way ToFile does.
PAGX_TEST(PAGXPPTTest, ToData_WithImageMedia) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 150};

  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->matrix = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto data = pagx::PPTExporter::ToData({doc.get()});
  ASSERT_NE(data, nullptr);
  EXPECT_TRUE(HasZipMagic(data.get()));

  auto path = PPTOutDir() + "/to_data_with_image.pptx";
  ASSERT_TRUE(pagx::PPTExporter::ToFile({doc.get()}, path));
  auto fileBytes = ReadFileBytes(path);
  ASSERT_FALSE(fileBytes.empty());
  ASSERT_EQ(data->size(), fileBytes.size());
  EXPECT_EQ(0, std::memcmp(data->data(), fileBytes.data(), fileBytes.size()));
}

// The buffer is a real ZIP whose local file headers store each part name in the
// clear, so we can spot-check the slide part without pulling in an unzip lib.
PAGX_TEST(PAGXPPTTest, ToData_ContainsSlidePart) {
  auto doc = MakeSimplePPTDoc();
  auto data = pagx::PPTExporter::ToData({doc.get()});
  ASSERT_NE(data, nullptr);

  std::string bytes(reinterpret_cast<const char*>(data->bytes()), data->size());
  EXPECT_NE(bytes.find("ppt/slides/slide1.xml"), std::string::npos);
  EXPECT_NE(bytes.find("[Content_Types].xml"), std::string::npos);
}

// Options that route through the rasterizer (bakeUnsupported) must not crash the
// in-memory path and still yield a valid archive.
PAGX_TEST(PAGXPPTTest, ToData_RespectsOptions) {
  auto doc = MakeSimplePPTDoc();
  pagx::PPTExportOptions options;
  options.bakeUnsupported = false;
  options.convertTextToPath = true;
  auto data = pagx::PPTExporter::ToData({doc.get()}, options);
  ASSERT_NE(data, nullptr);
  EXPECT_TRUE(HasZipMagic(data.get()));
}

//==============================================================================
// PPTExporter — multi-slide export
//==============================================================================

// Counts non-overlapping occurrences of `needle` in `haystack`. Used to spot-
// check how many times a part name appears in the raw ZIP bytes.
static size_t CountOccurrences(const std::string& haystack, const std::string& needle) {
  if (needle.empty()) {
    return 0;
  }
  size_t count = 0;
  for (size_t pos = haystack.find(needle); pos != std::string::npos;
       pos = haystack.find(needle, pos + needle.size())) {
    ++count;
  }
  return count;
}

// Builds a one-rectangle document with a distinct fill colour so each slide in a
// deck is visually different.
static std::shared_ptr<pagx::PAGXDocument> MakeColoredPPTDoc(float r, float g, float b) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {200, 150};
  rect->size = {200, 100};
  layer->contents.push_back(rect);
  layer->contents.push_back(MakeSolidFill(doc.get(), {r, g, b, 1.0f}));
  doc->layers.push_back(layer);
  return doc;
}

PAGX_TEST(PAGXPPTTest, MultiPage_ToFileThreeSlides) {
  auto page1 = MakeColoredPPTDoc(1.0f, 0.0f, 0.0f);
  auto page2 = MakeColoredPPTDoc(0.0f, 1.0f, 0.0f);
  auto page3 = MakeColoredPPTDoc(0.0f, 0.0f, 1.0f);
  std::vector<pagx::PAGXDocument*> docs = {page1.get(), page2.get(), page3.get()};

  auto path = PPTOutDir() + "/multi_page_three.pptx";
  ASSERT_TRUE(pagx::PPTExporter::ToFile(docs, path));
  EXPECT_TRUE(std::filesystem::exists(path));
  EXPECT_GT(std::filesystem::file_size(path), 0u);

  auto bytes = ReadFileBytes(path);
  ASSERT_FALSE(bytes.empty());
  EXPECT_NE(bytes.find("ppt/slides/slide1.xml"), std::string::npos);
  EXPECT_NE(bytes.find("ppt/slides/slide2.xml"), std::string::npos);
  EXPECT_NE(bytes.find("ppt/slides/slide3.xml"), std::string::npos);
}

PAGX_TEST(PAGXPPTTest, MultiPage_ToDataContainsAllSlideParts) {
  auto page1 = MakeColoredPPTDoc(1.0f, 0.0f, 0.0f);
  auto page2 = MakeColoredPPTDoc(0.0f, 1.0f, 0.0f);
  std::vector<pagx::PAGXDocument*> docs = {page1.get(), page2.get()};

  auto data = pagx::PPTExporter::ToData(docs);
  ASSERT_NE(data, nullptr);
  EXPECT_TRUE(HasZipMagic(data.get()));

  std::string bytes(reinterpret_cast<const char*>(data->bytes()), data->size());
  // Both slide parts and both slide-rels parts must be present as local file
  // entries in the archive.
  EXPECT_NE(bytes.find("ppt/slides/slide1.xml"), std::string::npos);
  EXPECT_NE(bytes.find("ppt/slides/slide2.xml"), std::string::npos);
  EXPECT_NE(bytes.find("ppt/slides/_rels/slide1.xml.rels"), std::string::npos);
  EXPECT_NE(bytes.find("ppt/slides/_rels/slide2.xml.rels"), std::string::npos);
  // A third slide part must not exist for a two-document deck.
  EXPECT_EQ(bytes.find("ppt/slides/slide3.xml"), std::string::npos);
}

// A one-element list yields a valid single-slide deck: exactly one slide part,
// and no second slide. This is the common single-document case expressed through
// the multi-document API.
PAGX_TEST(PAGXPPTTest, MultiPage_SingleElementYieldsOneSlide) {
  auto doc = MakeSimplePPTDoc();
  std::vector<pagx::PAGXDocument*> docs = {doc.get()};

  auto data = pagx::PPTExporter::ToData(docs);
  ASSERT_NE(data, nullptr);
  EXPECT_TRUE(HasZipMagic(data.get()));

  std::string bytes(reinterpret_cast<const char*>(data->bytes()), data->size());
  EXPECT_NE(bytes.find("ppt/slides/slide1.xml"), std::string::npos);
  EXPECT_EQ(bytes.find("ppt/slides/slide2.xml"), std::string::npos);
}

// Media from different slides must land in distinct ppt/media/ files so nothing
// is overwritten inside the shared media directory.
PAGX_TEST(PAGXPPTTest, MultiPage_ImageMediaNamesAreUnique) {
  auto MakeImageDoc = []() {
    auto doc = pagx::PAGXDocument::Make(400, 300);
    auto* layer = doc->makeNode<pagx::Layer>();
    auto* rect = doc->makeNode<pagx::Rectangle>();
    rect->position = {200, 150};
    rect->size = {200, 150};
    auto* image = MakeTestPNGImage(doc.get());
    auto* pattern = doc->makeNode<pagx::ImagePattern>();
    pattern->image = image;
    pattern->matrix = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    auto* fill = doc->makeNode<pagx::Fill>();
    fill->color = pattern;
    layer->contents.push_back(rect);
    layer->contents.push_back(fill);
    doc->layers.push_back(layer);
    return doc;
  };

  auto page1 = MakeImageDoc();
  auto page2 = MakeImageDoc();
  std::vector<pagx::PAGXDocument*> docs = {page1.get(), page2.get()};

  auto data = pagx::PPTExporter::ToData(docs);
  ASSERT_NE(data, nullptr);
  std::string bytes(reinterpret_cast<const char*>(data->bytes()), data->size());

  // Each slide contributes its own media file with a distinct index; the second
  // slide's image must not reuse image1's path.
  EXPECT_NE(bytes.find("ppt/media/image1.png"), std::string::npos);
  EXPECT_NE(bytes.find("ppt/media/image2.png"), std::string::npos);
  // The full media path "ppt/media/image1.png" is stored once in each entry's
  // local file header and once in the central directory — so exactly twice.
  // Seeing it more than that would mean a name collision wrote it repeatedly.
  EXPECT_EQ(CountOccurrences(bytes, "ppt/media/image1.png"), 2u);
  EXPECT_EQ(CountOccurrences(bytes, "ppt/media/image2.png"), 2u);
}

PAGX_TEST(PAGXPPTTest, MultiPage_EmptyListFails) {
  std::vector<pagx::PAGXDocument*> docs;
  auto path = PPTOutDir() + "/multi_page_empty.pptx";
  EXPECT_FALSE(pagx::PPTExporter::ToFile(docs, path));
  std::string error;
  EXPECT_EQ(pagx::PPTExporter::ToData(docs, {}, &error), nullptr);
  EXPECT_FALSE(error.empty());
}

PAGX_TEST(PAGXPPTTest, MultiPage_NullEntryFails) {
  auto page1 = MakeSimplePPTDoc();
  std::vector<pagx::PAGXDocument*> docs = {page1.get(), nullptr};
  auto path = PPTOutDir() + "/multi_page_null.pptx";
  EXPECT_FALSE(pagx::PPTExporter::ToFile(docs, path));
  EXPECT_EQ(pagx::PPTExporter::ToData(docs), nullptr);
}

PAGX_TEST(PAGXPPTTest, MultiPage_UnresolvedImportFailsWholeExport) {
  auto page1 = MakeSimplePPTDoc();
  auto page2 = MakeSimplePPTDoc();
  page2->layers.front()->importDirective.source = "missing.svg";
  auto page3 = MakeSimplePPTDoc();

  EXPECT_EQ(pagx::PPTExporter::ToData({page1.get(), page2.get(), page3.get()}), nullptr);
}

PAGX_TEST(PAGXPPTTest, MultiPage_LayoutErrorFailsWholeExport) {
  auto page1 = MakeSimplePPTDoc();
  auto page2 = pagx::PAGXDocument::Make(400, 300);
  auto* cyclicLayer = page2->makeNode<pagx::Layer>();
  cyclicLayer->externalDoc = page2;
  page2->layers.push_back(cyclicLayer);
  auto page3 = MakeSimplePPTDoc();

  EXPECT_EQ(pagx::PPTExporter::ToData({page1.get(), page2.get(), page3.get()}), nullptr);
  EXPECT_FALSE(page2->errors.empty());
  // Break the shared_ptr cycle created specifically for this regression case.
  cyclicLayer->externalDoc.reset();
}

// Slides may declare different canvas sizes; the deck adopts the first document's
// size and still produces a valid archive with a slide per document.
PAGX_TEST(PAGXPPTTest, MultiPage_MixedDocumentSizes) {
  auto page1 = pagx::PAGXDocument::Make(800, 600);
  auto page2 = MakeColoredPPTDoc(0.2f, 0.4f, 0.6f);  // 400x300
  std::vector<pagx::PAGXDocument*> docs = {page1.get(), page2.get()};

  auto data = pagx::PPTExporter::ToData(docs);
  ASSERT_NE(data, nullptr);
  EXPECT_TRUE(HasZipMagic(data.get()));

  std::string bytes(reinterpret_cast<const char*>(data->bytes()), data->size());
  EXPECT_NE(bytes.find("ppt/slides/slide2.xml"), std::string::npos);

  auto presentation = pagx::GeneratePresentation(page1->width, page1->height, docs.size());
  EXPECT_NE(presentation.find("<p:sldSz cx=\"7620000\" cy=\"5715000\"/>"), std::string::npos);
}

PAGX_TEST(PAGXPPTTest, ZeroSizedDocumentUsesMinimumSlideSize) {
  auto doc = pagx::PAGXDocument::Make(0, 0);
  auto data = pagx::PPTExporter::ToData({doc.get()});
  ASSERT_NE(data, nullptr);
  EXPECT_TRUE(HasZipMagic(data.get()));

  auto presentation = pagx::GeneratePresentation(doc->width, doc->height, 1);
  EXPECT_NE(presentation.find("<p:sldSz cx=\"914400\" cy=\"914400\"/>"), std::string::npos);
}

PAGX_TEST(PAGXPPTTest, RectangleCornerRadiiUseCustomGeometry) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="150">
    <Layer id="L" width="200" height="150">
      <Rectangle id="R" position="100,75" size="160,100" roundness="10"
                 topLeftRadius="0" topRightRadius="30" bottomRightRadius="10" bottomLeftRadius="20"/>
      <Fill color="#2758EB"/>
    </Layer>
  </pagx>)");
  ASSERT_NE(doc, nullptr);
  ASSERT_TRUE(doc->errors.empty());
  auto data = pagx::PPTExporter::ToData({doc.get()});
  ASSERT_NE(data, nullptr);
  std::unordered_map<std::string, std::string> entries;
  std::string error;
  ASSERT_TRUE(ExtractZipEntries(data.get(), &entries, &error)) << error;
  const auto& slide = entries.at("ppt/slides/slide1.xml");
  EXPECT_NE(slide.find("<a:custGeom>"), std::string::npos) << slide;
  EXPECT_EQ(slide.find("prst=\"roundRect\""), std::string::npos) << slide;
}

PAGX_TEST(PAGXPPTTest, RectangleSmoothnessUsesCustomGeometry) {
  auto uniform = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="150">
    <Layer id="L" width="200" height="150">
      <Rectangle id="R" position="100,75" size="160,100" roundness="16" smoothness="0.6"/>
      <Fill color="#2758EB"/>
    </Layer>
  </pagx>)");
  ASSERT_NE(uniform, nullptr);
  ASSERT_TRUE(uniform->errors.empty());
  auto uniformData = pagx::PPTExporter::ToData({uniform.get()});
  ASSERT_NE(uniformData, nullptr);
  std::unordered_map<std::string, std::string> entries;
  std::string error;
  ASSERT_TRUE(ExtractZipEntries(uniformData.get(), &entries, &error)) << error;
  const auto& uniformSlide = entries.at("ppt/slides/slide1.xml");
  EXPECT_NE(uniformSlide.find("<a:custGeom>"), std::string::npos) << uniformSlide;
  EXPECT_EQ(uniformSlide.find("prst=\"roundRect\""), std::string::npos) << uniformSlide;
  EXPECT_EQ(uniformSlide.find("prst=\"rect\""), std::string::npos) << uniformSlide;

  auto perCorner = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="150">
    <Layer id="L" width="200" height="150" rotationZ="15">
      <Rectangle id="R" position="100,75" size="160,100" roundness="10"
                 topLeftRadius="0" topRightRadius="30" bottomRightRadius="10" bottomLeftRadius="20"
                 smoothness="0.5"/>
      <Fill color="#2758EB"/>
    </Layer>
  </pagx>)");
  ASSERT_NE(perCorner, nullptr);
  ASSERT_TRUE(perCorner->errors.empty());
  auto cornerData = pagx::PPTExporter::ToData({perCorner.get()});
  ASSERT_NE(cornerData, nullptr);
  entries.clear();
  ASSERT_TRUE(ExtractZipEntries(cornerData.get(), &entries, &error)) << error;
  const auto& cornerSlide = entries.at("ppt/slides/slide1.xml");
  EXPECT_NE(cornerSlide.find("<a:custGeom>"), std::string::npos) << cornerSlide;
  EXPECT_EQ(cornerSlide.find("prst=\"roundRect\""), std::string::npos) << cornerSlide;
  EXPECT_NE(cornerSlide.find("rot=\""), std::string::npos) << cornerSlide;

  auto sharp = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="150">
    <Layer id="L" width="200" height="150">
      <Rectangle id="R" position="100,75" size="160,100" roundness="16" smoothness="0"/>
      <Fill color="#2758EB"/>
    </Layer>
  </pagx>)");
  ASSERT_NE(sharp, nullptr);
  ASSERT_TRUE(sharp->errors.empty());
  auto sharpData = pagx::PPTExporter::ToData({sharp.get()});
  ASSERT_NE(sharpData, nullptr);
  entries.clear();
  ASSERT_TRUE(ExtractZipEntries(sharpData.get(), &entries, &error)) << error;
  const auto& sharpSlide = entries.at("ppt/slides/slide1.xml");
  EXPECT_NE(sharpSlide.find("prst=\"roundRect\""), std::string::npos) << sharpSlide;
}

PAGX_TEST(PAGXPPTTest, RectangleSmoothnessImagePatternKeepsShapeClip) {
  auto doc = pagx::PAGXDocument::Make(200, 150);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 200;
  layer->height = 150;
  auto* rect = doc->makeNode<pagx::Rectangle>("R");
  rect->position = {100, 75};
  rect->size = {160, 100};
  rect->roundness = 30;
  rect->smoothness = 0.6f;
  auto* image = MakeTestPNGImage(doc.get());
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->matrix = {8.0f, 0.0f, 0.0f, 8.0f, 0.0f, 0.0f};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;
  layer->contents = {rect, fill};
  doc->layers = {layer};

  auto data = pagx::PPTExporter::ToData({doc.get()});
  ASSERT_NE(data, nullptr);
  std::unordered_map<std::string, std::string> entries;
  std::string error;
  ASSERT_TRUE(ExtractZipEntries(data.get(), &entries, &error)) << error;
  const auto& slide = entries.at("ppt/slides/slide1.xml");
  EXPECT_NE(slide.find("<a:custGeom>"), std::string::npos) << slide;
  EXPECT_NE(slide.find("<a:blipFill>"), std::string::npos) << slide;
  EXPECT_EQ(slide.find("<p:pic>"), std::string::npos) << slide;
  EXPECT_EQ(slide.find("prst=\"roundRect\""), std::string::npos) << slide;
  EXPECT_NE(entries.find("ppt/media/image1.png"), entries.end());

  rect->smoothness = 0.0f;
  auto sharpData = pagx::PPTExporter::ToData({doc.get()});
  ASSERT_NE(sharpData, nullptr);
  entries.clear();
  ASSERT_TRUE(ExtractZipEntries(sharpData.get(), &entries, &error)) << error;
  const auto& sharpSlide = entries.at("ppt/slides/slide1.xml");
  EXPECT_EQ(sharpSlide.find("<a:custGeom>"), std::string::npos) << sharpSlide;
}

}  // namespace pag

#endif
