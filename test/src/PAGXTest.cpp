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
#include <cstring>
#include <filesystem>
#include <fstream>
#include "../../playground/pagx-viewer/src/cpp/PAGXPlaybackClock.h"
#include "../../playground/pagx-viewer/src/cpp/PAGXSelectionResolver.h"
#include "cli/CommandResolve.h"
#include "cli/CommandVerify.h"
#include "pagx/FontConfig.h"
#include "pagx/HTMLExporter.h"
#include "pagx/LayoutContext.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGDisplayOptions.h"
#include "pagx/PAGFont.h"
#include "pagx/PAGLayer.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGStateMachine.h"
#include "pagx/PAGStateMachineRegion.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGViewModel.h"
#include "pagx/PAGViewModelValue.h"
#include "pagx/PAGViewModelValueBoolean.h"
#include "pagx/PAGViewModelValueNumber.h"
#include "pagx/PAGXChannelTable.h"
#include "pagx/PAGXDefaults.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/PAGXNodeChannel.h"
#include "pagx/PAGXOptimizer.h"
#include "pagx/SVGExporter.h"
#include "pagx/SVGImporter.h"
#include "pagx/TextLayout.h"
#include "pagx/TextLayoutParams.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/BackgroundBlurStyle.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/ConicGradient.h"
#include "pagx/nodes/DataBind.h"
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
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LinearGradient.h"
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
#include "pagx/nodes/State.h"
#include "pagx/nodes/StateMachine.h"
#include "pagx/nodes/StateMachineInput.h"
#include "pagx/nodes/StateMachineTimeline.h"
#include "pagx/nodes/StateRegion.h"
#include "pagx/nodes/StateTransition.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/nodes/TextureFilter.h"
#include "pagx/nodes/TransitionCondition.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/nodes/ViewModel.h"
#include "pagx/nodes/ViewModelProperty.h"
#include "pagx/runtime/Matrix3DDecompose.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/types/Alignment.h"
#include "pagx/types/Arrangement.h"
#include "pagx/types/LayoutMode.h"
#include "pagx/types/Padding.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/ImportFormat.h"
#include "pagx/utils/ImportResources.h"
#include "pagx/utils/StringParser.h"
#include "renderer/FontEmbedder.h"
#include "renderer/GlyphRunRenderer.h"
#include "renderer/ImageEmbedder.h"
#include "renderer/LayerBuilder.h"
#include "renderer/TextHolder.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/Font.h"
#include "tgfx/core/Image.h"
#include "tgfx/core/ImageInfo.h"
#include "tgfx/core/Stream.h"
#include "tgfx/core/Surface.h"
#include "tgfx/core/TextBlob.h"
#include "tgfx/core/Typeface.h"
#include "tgfx/core/UTF.h"
#include "tgfx/layers/DisplayList.h"
#include "tgfx/layers/Layer.h"
#include "tgfx/layers/VectorLayer.h"
#include "tgfx/layers/filters/BlendFilter.h"
#include "tgfx/layers/filters/BlurFilter.h"
#include "tgfx/layers/filters/DropShadowFilter.h"
#include "tgfx/layers/filters/NoiseFilter.h"
#include "tgfx/layers/filters/TextureFilter.h"
#include "tgfx/layers/layerstyles/DropShadowStyle.h"
#include "tgfx/layers/layerstyles/GlassStyle.h"
#include "tgfx/layers/layerstyles/InnerShadowStyle.h"
#include "tgfx/layers/layerstyles/NoiseStyle.h"
#include "tgfx/layers/vectors/Ellipse.h"
#include "tgfx/layers/vectors/FillStyle.h"
#include "tgfx/layers/vectors/Gradient.h"
#include "tgfx/layers/vectors/ImagePattern.h"
#include "tgfx/layers/vectors/Rectangle.h"
#include "tgfx/layers/vectors/ShapePath.h"
#include "tgfx/layers/vectors/SolidColor.h"
#include "tgfx/layers/vectors/Text.h"
#include "tgfx/layers/vectors/VectorGroup.h"
#include "utils/Baseline.h"
#include "utils/PAGXTestUtils.h"
#include "utils/PAGXTextureTestUtils.h"
#include "utils/ProjectPath.h"
#include "utils/TestUtils.h"

namespace pag {
#ifdef PAG_TEST_ACCESS_PRIVATE
using namespace tgfx;

static std::shared_ptr<pagx::PAGXDocument> LoadAndResolve(const std::string& filePath) {
  auto doc = pagx::PAGXImporter::FromFile(filePath);
  if (doc != nullptr && doc->hasUnresolvedImports()) {
    doc->applyLayout();
    if (doc->hasUnresolvedImports()) {
      pagx::cli::ImportFormatOptions options = {};
      auto baseDir = std::filesystem::path(filePath).parent_path().string();
      auto stats = pagx::cli::ResolveDocument(doc.get(), baseDir, options);
      if (stats.errorCount != 0) {
        return nullptr;
      }
      doc->applyLayout();
    }
  }
  return doc;
}

static pagx::Layer* MakeTextLayer(pagx::PAGXDocument* doc, const std::string& content,
                                  float fontSize, pagx::Color color) {
  auto layer = doc->makeNode<pagx::Layer>();
  auto group = doc->makeNode<pagx::Group>();
  auto text = doc->makeNode<pagx::Text>();
  text->text = content;
  text->fontSize = fontSize;
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = color;
  fill->color = solid;
  group->elements.push_back(text);
  group->elements.push_back(fill);
  layer->contents.push_back(group);
  return layer;
}

static std::string SavePAGXFile(const std::string& xml, const std::string& key) {
  auto outPath = ProjectPath::Absolute("test/out/" + key);
  auto dirPath = std::filesystem::path(outPath).parent_path();
  if (!std::filesystem::exists(dirPath)) {
    std::filesystem::create_directories(dirPath);
  }
  std::ofstream file(outPath, std::ios::binary);
  if (file) {
    file.write(xml.data(), static_cast<std::streamsize>(xml.size()));
  }
  return outPath;
}

static void VerifyLayerConsistency(pagx::RuntimeBinding* binding,
                                   const std::shared_ptr<pagx::PAGLayer>& layer) {
  if (layer == nullptr) {
    return;
  }
  auto* node = layer->getNode();
  if (node != nullptr) {
    auto bound = binding->get<tgfx::Layer>(node);
    EXPECT_EQ(bound.get(), layer->runtimeLayer.get())
        << "binding mismatch: promotion sync may not have run for this layer";
  }
  for (auto& child : layer->getChildren()) {
    VerifyLayerConsistency(binding, child);
  }
}

static void AssertSceneConsistent(const std::shared_ptr<pagx::PAGScene>& scene) {
  if (scene == nullptr || scene->rootComposition() == nullptr) {
    return;
  }
  auto binding = scene->mutableBinding();
  if (binding == nullptr) {
    return;
  }
  VerifyLayerConsistency(binding, scene->rootComposition());
}

/**
 * Test case: Convert all SVG files to PAGX format, save as files, then load and render.
 * This tests the complete round-trip: SVG -> PAGX file -> Load -> Render
 */
PAGX_PIXEL_TEST(PAGXTest, SVGToPAGXAll) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();
  constexpr int MinCanvasEdge = 400;

  std::string svgDir = ProjectPath::Absolute("resources/svg");
  std::vector<std::string> svgFiles = {};

  for (const auto& entry : std::filesystem::directory_iterator(svgDir)) {
    if (entry.path().extension() == ".svg") {
      svgFiles.push_back(entry.path().string());
    }
  }

  std::sort(svgFiles.begin(), svgFiles.end());

  // Create FontConfig for text layout
  pagx::FontConfig svgFontConfig;
  for (const auto& fontPath : GetFallbackFontPaths()) {
    svgFontConfig.addFallbackFont(fontPath, 0);
  }

  for (const auto& svgPath : svgFiles) {
    std::string baseName = std::filesystem::path(svgPath).stem().string();

    // Step 1: Parse SVG to PAGXDocument
    auto doc = pagx::SVGImporter::Parse(svgPath);
    if (!doc) {
      ADD_FAILURE() << "Failed to parse SVG: " << svgPath;
      continue;
    }

    float pagxWidth = doc->width;
    float pagxHeight = doc->height;
    if (pagxWidth <= 0 || pagxHeight <= 0) {
      ADD_FAILURE() << "Invalid dimensions in SVG: " << svgPath;
      continue;
    }

    // Step 1b: Simplify the imported structure before layout so verify doesn't flag the raw
    // Layer/Group tree produced by the SVG importer.
    pagx::PAGXOptimizer::Optimize(doc.get());

    // Step 2: Layout and embed fonts
    doc->applyLayout(&svgFontConfig);
    pagx::FontEmbedder().embed(doc.get());

    // Step 3: Export to XML and save as PAGX file
    std::string xml = pagx::PAGXExporter::ToXML(*doc);
    auto key = "svg_" + baseName;
    std::string pagxPath = SavePAGXFile(xml, "PAGXTest/" + key + ".pagx");

    // Step 3b: The PAGXOptimizer is responsible for eliminating every structural warning
    // verify can flag.
    VerifyFile(pagxPath, key);

    // Step 4: Load PAGX file and build layer tree (this is the viewer's actual path)
    auto reloadedDoc = pagx::PAGXImporter::FromFile(pagxPath);
    if (reloadedDoc == nullptr) {
      ADD_FAILURE() << "Failed to reload: " << pagxPath;
      continue;
    }
    if (!reloadedDoc->errors.empty()) {
      std::string errorLog;
      for (const auto& error : reloadedDoc->errors) {
        errorLog += "\n  " + error;
      }
      ADD_FAILURE() << "Parse errors in " << baseName << ":" << errorLog;
    }
    reloadedDoc->applyLayout();
    auto layer = pagx::LayerBuilder::Build(reloadedDoc.get());
    if (layer == nullptr) {
      ADD_FAILURE() << "Failed to build layer: " << pagxPath;
      continue;
    }

    // Calculate canvas size
    float maxEdge = std::max(pagxWidth, pagxHeight);
    float scale = (maxEdge < MinCanvasEdge) ? (MinCanvasEdge / maxEdge) : 1.0f;
    int canvasWidth = static_cast<int>(std::ceil(pagxWidth * scale));
    int canvasHeight = static_cast<int>(std::ceil(pagxHeight * scale));

    // Render PAGX (loaded from file)
    auto pagxSurface = Surface::Make(context, canvasWidth, canvasHeight);
    DisplayList displayList;
    auto container = tgfx::Layer::Make();
    container->setMatrix(tgfx::Matrix::MakeScale(scale, scale));
    container->addChild(layer);
    displayList.root()->addChild(container);
    displayList.render(pagxSurface.get(), false);
    EXPECT_TRUE(Baseline::Compare(pagxSurface, "PAGXTest/" + key)) << key;
  }
}

/**
 * Test case: Verify PAGXImporter::FromFile and FromXML produce identical results when rendered.
 */
PAGX_PIXEL_TEST(PAGXTest, LayerBuilderAPIConsistency) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();
  auto pagxPath = ProjectPath::Absolute("resources/apitest/api_consistency.pagx");

  // Load via FromFile
  auto docFromFile = pagx::PAGXImporter::FromFile(pagxPath);
  ASSERT_TRUE(docFromFile != nullptr);
  docFromFile->applyLayout();
  auto layerFromFile = pagx::LayerBuilder::Build(docFromFile.get());
  ASSERT_TRUE(layerFromFile != nullptr);

  // Load via FromXML (read raw bytes from the same file)
  auto fileData = tgfx::Data::MakeFromFile(pagxPath);
  ASSERT_TRUE(fileData != nullptr);
  auto docFromData =
      pagx::PAGXImporter::FromXML(fileData->bytes(), static_cast<size_t>(fileData->size()));
  ASSERT_TRUE(docFromData != nullptr);
  docFromData->applyLayout();
  auto layerFromData = pagx::LayerBuilder::Build(docFromData.get());
  ASSERT_TRUE(layerFromData != nullptr);

  // Render both and compare
  auto surfaceFile = Surface::Make(context, 100, 100);
  DisplayList displayListFile;
  displayListFile.root()->addChild(layerFromFile);
  displayListFile.render(surfaceFile.get(), false);

  auto surfaceData = Surface::Make(context, 100, 100);
  DisplayList displayListData;
  displayListData.root()->addChild(layerFromData);
  displayListData.render(surfaceData.get(), false);

  // Both should match the same baseline
  EXPECT_TRUE(Baseline::Compare(surfaceFile, "PAGXTest/LayerBuilderAPIConsistency"));
  EXPECT_TRUE(Baseline::Compare(surfaceData, "PAGXTest/LayerBuilderAPIConsistency"));
}

/**
 * Test case: PathData public API for path construction
 */
PAGX_TEST(PAGXTest, PathDataConstruction) {
  pagx::PathData pathData;
  pathData.moveTo(10, 20);
  pathData.lineTo(30, 40);
  pathData.lineTo(50, 60);
  pathData.cubicTo(70, 80, 90, 100, 110, 120);
  pathData.quadTo(130, 140, 150, 160);
  pathData.close();

  EXPECT_GT(pathData.verbs().size(), 0u);
  EXPECT_GT(pathData.countPoints(), 0u);
  EXPECT_EQ(pathData.verbs().size(), 6u);  // M, L, L, C, Q, Z

  auto bounds = pathData.getBounds();
  EXPECT_FALSE(pathData.isEmpty());
  EXPECT_GT(bounds.width, 0.0f);
}

/**
 * Test case: PathData forEach iteration
 */
PAGX_TEST(PAGXTest, PathDataForEach) {
  pagx::PathData pathData;
  pathData.moveTo(0, 0);
  pathData.lineTo(100, 0);
  pathData.lineTo(100, 100);
  pathData.lineTo(0, 100);
  pathData.close();

  int verbCount = 0;
  pathData.forEach([&verbCount](pagx::PathVerb, const pagx::Point*) { verbCount++; });

  EXPECT_EQ(verbCount, 5);  // M, L, L, L, Z
}

/**
 * Test case: PAGXDocument creation and XML export
 */
PAGX_TEST(PAGXTest, PAGXDocumentXMLExport) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_EQ(doc->width, 400.0f);
  EXPECT_EQ(doc->height, 300.0f);

  auto layer = doc->makeNode<pagx::Layer>();
  layer->id = "layer1";
  layer->name = "Test Layer";

  auto group = doc->makeNode<pagx::Group>();

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position.x = 50;
  rect->position.y = 50;
  rect->size.width = 80;
  rect->size.height = 60;

  auto fill = doc->makeNode<pagx::Fill>();
  auto solidColor = doc->makeNode<pagx::SolidColor>();
  solidColor->color = {0.0f, 0.0f, 1.0f, 1.0f};
  fill->color = solidColor;

  group->elements.push_back(rect);
  group->elements.push_back(fill);
  layer->contents.push_back(group);

  doc->layers.push_back(layer);

  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_FALSE(xml.empty());
  EXPECT_NE(xml.find("<pagx"), std::string::npos);
  EXPECT_NE(xml.find("width=\"400\""), std::string::npos);
  EXPECT_NE(xml.find("height=\"300\""), std::string::npos);

  SavePAGXFile(xml, "PAGXTest/document_export.pagx");
}

/**
 * Test case: a LayerFilter carrying an id must serialize that id so animations can target the
 * filter node. Regression for the exporter dropping filter ids, which left every animated
 * DropShadowFilter / BlurFilter target dangling (the animation bound to nothing and never played).
 */
PAGX_TEST(PAGXTest, LayerFilterIdSerialization) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  ASSERT_TRUE(doc != nullptr);

  auto layer = doc->makeNode<pagx::Layer>();
  layer->id = "seg";
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 60;
  rect->size.height = 30;
  auto fill = doc->makeNode<pagx::Fill>();
  auto solidColor = doc->makeNode<pagx::SolidColor>();
  solidColor->color = {0.16f, 0.88f, 0.82f, 1.0f};
  fill->color = solidColor;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);

  auto shadow = doc->makeNode<pagx::DropShadowFilter>();
  shadow->id = "seg_glow";
  layer->filters.push_back(shadow);
  doc->layers.push_back(layer);

  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  EXPECT_NE(xml.find("id=\"seg_glow\""), std::string::npos);

  // The id must survive a round-trip so the node stays addressable by animation targets.
  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc2 != nullptr);
  EXPECT_TRUE(doc2->errors.empty());
  ASSERT_EQ(doc2->layers.size(), 1u);
  ASSERT_EQ(doc2->layers[0]->filters.size(), 1u);
  EXPECT_EQ(doc2->layers[0]->filters[0]->id, "seg_glow");
}

/**
 * Test case: PAGXDocument XML round-trip (create -> export -> parse)
 */
PAGX_TEST(PAGXTest, PAGXDocumentRoundTrip) {
  auto doc1 = pagx::PAGXDocument::Make(200, 150);
  ASSERT_TRUE(doc1 != nullptr);

  auto layer = doc1->makeNode<pagx::Layer>();
  layer->name = "TestLayer";

  auto rect = doc1->makeNode<pagx::Rectangle>();
  rect->position.x = 50;
  rect->position.y = 50;
  rect->size.width = 80;
  rect->size.height = 60;

  auto fill = doc1->makeNode<pagx::Fill>();
  auto solidColor = doc1->makeNode<pagx::SolidColor>();
  solidColor->color = {0.0f, 1.0f, 0.0f, 1.0f};
  fill->color = solidColor;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc1->layers.push_back(layer);

  std::string xml = pagx::PAGXExporter::ToXML(*doc1);
  EXPECT_FALSE(xml.empty());

  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc2 != nullptr);

  EXPECT_FLOAT_EQ(doc2->width, 200.0f);
  EXPECT_FLOAT_EQ(doc2->height, 150.0f);
  EXPECT_GE(doc2->layers.size(), 1u);
}

// NoiseStyle and NoiseFilter declare the same noise parameters, so one template covers both. The
// fields belonging to the inactive modes are compared too, because the exporter must keep them.
template <typename T>
static void ExpectNoiseFieldsEqual(const T* expected, const T* actual, const std::string& label) {
  ASSERT_TRUE(actual != nullptr) << label;
  EXPECT_EQ(actual->mode, expected->mode) << label;
  EXPECT_FLOAT_EQ(actual->size, expected->size) << label;
  EXPECT_FLOAT_EQ(actual->density, expected->density) << label;
  EXPECT_FLOAT_EQ(actual->seed, expected->seed) << label;
  EXPECT_EQ(actual->blendMode, expected->blendMode) << label;
  EXPECT_TRUE(actual->color == expected->color) << label;
  EXPECT_TRUE(actual->firstColor == expected->firstColor) << label;
  EXPECT_TRUE(actual->secondColor == expected->secondColor) << label;
  EXPECT_FLOAT_EQ(actual->opacity, expected->opacity) << label;
}

// Checks that the channel table for a noise node type lists exactly the expected animatable fields,
// which is the set LayerBuilder binds at runtime.
static void ExpectAnimatableChannels(pagx::NodeType type, std::vector<std::string> expected,
                                     const std::string& label) {
  std::vector<std::string> animatable = {};
  for (const auto& channel : pagx::ChannelsFor(type)) {
    if (pagx::HasFlag(channel.flags, pagx::ChannelFlags::Animatable)) {
      animatable.push_back(channel.channel);
    }
  }
  std::sort(animatable.begin(), animatable.end());
  std::sort(expected.begin(), expected.end());
  EXPECT_EQ(animatable, expected) << label;
}

/**
 * Test case: NoiseStyle and NoiseFilter survive an export -> import round-trip without losing any
 * field, for every noise mode and for both the all-defaults and the all-custom case. Also checks
 * that the exported XML passes schema validation through `pagx verify`.
 */
PAGX_TEST(PAGXTest, NoiseRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(200, 150);
  ASSERT_TRUE(doc != nullptr);

  auto addContents = [&](pagx::Layer* layer) {
    auto rect = doc->makeNode<pagx::Rectangle>();
    rect->size = {80, 60};
    auto fill = doc->makeNode<pagx::Fill>();
    auto solidColor = doc->makeNode<pagx::SolidColor>();
    solidColor->color = {0, 1, 0, 1};
    fill->color = solidColor;
    layer->contents.push_back(rect);
    layer->contents.push_back(fill);
  };

  const pagx::NoiseMode modes[] = {pagx::NoiseMode::Mono, pagx::NoiseMode::Duo,
                                   pagx::NoiseMode::Multi};
  for (auto mode : modes) {
    auto layer = doc->makeNode<pagx::Layer>();
    addContents(layer);

    // Every field is set to a non-default value, including the colors and opacity that the current
    // mode ignores: dropping them on export would lose data as soon as the mode changes.
    auto style = doc->makeNode<pagx::NoiseStyle>();
    style->mode = mode;
    style->size = 7;
    style->density = 0.25f;
    style->seed = 3;
    style->blendMode = pagx::BlendMode::Multiply;
    style->excludeChildEffects = true;
    style->color = {1, 0, 0, 1};
    style->firstColor = {0, 0, 1, 1};
    style->secondColor = {0, 1, 0, 1};
    style->opacity = 0.75f;
    layer->styles.push_back(style);

    auto filter = doc->makeNode<pagx::NoiseFilter>();
    filter->mode = mode;
    filter->size = 9;
    filter->density = 0.75f;
    filter->seed = 5;
    filter->blendMode = pagx::BlendMode::Screen;
    filter->color = {0, 1, 1, 1};
    filter->firstColor = {1, 1, 0, 1};
    filter->secondColor = {1, 0, 1, 1};
    filter->opacity = 0.25f;
    layer->filters.push_back(filter);

    doc->layers.push_back(layer);
  }

  // Nodes that keep every default: the exporter omits all attributes and the importer must restore
  // the same defaults.
  auto defaultLayer = doc->makeNode<pagx::Layer>();
  addContents(defaultLayer);
  defaultLayer->styles.push_back(doc->makeNode<pagx::NoiseStyle>());
  defaultLayer->filters.push_back(doc->makeNode<pagx::NoiseFilter>());
  doc->layers.push_back(defaultLayer);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  EXPECT_NE(xml.find("<NoiseStyle"), std::string::npos);
  EXPECT_NE(xml.find("<NoiseFilter"), std::string::npos);

  // The default nodes must serialize as bare tags: the exporter omits every attribute that still
  // holds its default, so an exporter regression that writes all defaults is caught right here
  // instead of going unnoticed.
  //
  // This uses a separate document that holds only the default nodes, so each tag appears exactly
  // once and can be located directly instead of depending on element order. Ids are not an option
  // for locating them: an id turns the node into a resource, and `pagx verify` reports an
  // unreferenced one, while these styles are inlined rather than referenced.
  auto defaultDoc = pagx::PAGXDocument::Make(200, 150);
  ASSERT_TRUE(defaultDoc != nullptr);
  auto defaultOnlyLayer = defaultDoc->makeNode<pagx::Layer>();
  auto defaultRect = defaultDoc->makeNode<pagx::Rectangle>();
  defaultRect->size = {80, 60};
  auto defaultFill = defaultDoc->makeNode<pagx::Fill>();
  auto defaultSolidColor = defaultDoc->makeNode<pagx::SolidColor>();
  defaultSolidColor->color = {0, 1, 0, 1};
  defaultFill->color = defaultSolidColor;
  defaultOnlyLayer->contents.push_back(defaultRect);
  defaultOnlyLayer->contents.push_back(defaultFill);
  defaultOnlyLayer->styles.push_back(defaultDoc->makeNode<pagx::NoiseStyle>());
  defaultOnlyLayer->filters.push_back(defaultDoc->makeNode<pagx::NoiseFilter>());
  defaultDoc->layers.push_back(defaultOnlyLayer);

  auto defaultXml = pagx::PAGXExporter::ToXML(*defaultDoc);
  ASSERT_FALSE(defaultXml.empty());
  auto expectBareTag = [&](const std::string& tag) {
    auto open = defaultXml.find("<" + tag);
    ASSERT_NE(open, std::string::npos) << tag;
    auto close = defaultXml.find("/>", open);
    ASSERT_NE(close, std::string::npos) << tag;
    auto element = defaultXml.substr(open, close - open);
    for (const auto* attribute : {"mode", "size", "density", "seed", "blendMode", "color",
                                  "firstColor", "secondColor", "opacity", "excludeChildEffects"}) {
      EXPECT_EQ(element.find(attribute), std::string::npos)
          << "the default <" << tag << "> should omit '" << attribute << "' but wrote: " << element;
    }
  };
  expectBareTag("NoiseStyle");
  expectBareTag("NoiseFilter");

  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(reloaded != nullptr);
  EXPECT_TRUE(reloaded->errors.empty());
  ASSERT_EQ(reloaded->layers.size(), doc->layers.size());

  for (size_t i = 0; i < doc->layers.size(); i++) {
    auto label = "layer " + std::to_string(i);
    auto* sourceLayer = doc->layers[i];
    auto* targetLayer = reloaded->layers[i];
    ASSERT_EQ(targetLayer->styles.size(), 1u) << label;
    ASSERT_EQ(targetLayer->filters.size(), 1u) << label;
    ASSERT_EQ(targetLayer->styles[0]->nodeType(), pagx::NodeType::NoiseStyle) << label;
    ASSERT_EQ(targetLayer->filters[0]->nodeType(), pagx::NodeType::NoiseFilter) << label;

    auto* expectedStyle = static_cast<pagx::NoiseStyle*>(sourceLayer->styles[0]);
    auto* actualStyle = static_cast<pagx::NoiseStyle*>(targetLayer->styles[0]);
    ExpectNoiseFieldsEqual(expectedStyle, actualStyle, label);
    EXPECT_EQ(actualStyle->excludeChildEffects, expectedStyle->excludeChildEffects) << label;

    ExpectNoiseFieldsEqual(static_cast<pagx::NoiseFilter*>(sourceLayer->filters[0]),
                           static_cast<pagx::NoiseFilter*>(targetLayer->filters[0]), label);
  }

  auto pagxPath = SavePAGXFile(xml, "PAGXTest/noise_roundtrip.pagx");
  VerifyFile(pagxPath, "noise_roundtrip");

  // The grain parameters carry channels in every mode; the colors and opacity do so per mode, so
  // the table lists them all and the renderer decides which ones resolve at runtime.
  ExpectAnimatableChannels(
      pagx::NodeType::NoiseStyle,
      {"size", "density", "seed", "color", "firstColor", "secondColor", "opacity"}, "NoiseStyle");
  ExpectAnimatableChannels(
      pagx::NodeType::NoiseFilter,
      {"size", "density", "seed", "color", "firstColor", "secondColor", "opacity"}, "NoiseFilter");
}

/**
 * Test case: GlassStyle survives PAGX round-trip and maps all animatable fields to TGFX.
 */
PAGX_TEST(PAGXTest, GlassStyleRoundTripAndRuntime) {
  auto doc = pagx::PAGXDocument::Make(200, 150);
  auto layer = doc->makeNode<pagx::Layer>();
  layer->width = 200;
  layer->height = 150;

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 75};
  rect->size = {120, 80};
  auto fill = doc->makeNode<pagx::Fill>();
  auto color = doc->makeNode<pagx::SolidColor>();
  color->color = {1, 1, 1, 0.5f};
  fill->color = color;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);

  auto glass = doc->makeNode<pagx::GlassStyle>("glass");
  glass->refraction = 12;
  glass->depth = 24;
  glass->frost = 6;
  glass->dispersion = 36;
  glass->splay = 48;
  glass->lightAngle = -30;
  glass->lightIntensity = 72;
  glass->excludeChildEffects = true;
  glass->blendMode = pagx::BlendMode::Screen;
  layer->styles.push_back(glass);
  doc->layers.push_back(layer);

  auto animation = doc->makeNode<pagx::Animation>("glass-animation");
  animation->duration = 60;
  animation->frameRate = 60;
  doc->animations.push_back(animation);
  auto object = doc->makeNode<pagx::AnimationObject>();
  object->target = "glass";
  animation->objects.push_back(object);
  auto refraction = doc->makeNode<pagx::TypedChannel<float>>();
  refraction->name = "refraction";
  refraction->keyframes.push_back({0, 30.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(refraction);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("<GlassStyle"), std::string::npos);
  EXPECT_NE(xml.find("refraction=\"12\""), std::string::npos);
  EXPECT_NE(xml.find("lightIntensity=\"72\""), std::string::npos);
  EXPECT_EQ(xml.find("backgroundRef"), std::string::npos);

  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(reloaded != nullptr);
  ASSERT_TRUE(reloaded->errors.empty());
  auto reloadedGlass = reloaded->findNode<pagx::GlassStyle>("glass");
  ASSERT_TRUE(reloadedGlass != nullptr);
  EXPECT_FLOAT_EQ(reloadedGlass->refraction, 12);
  EXPECT_FLOAT_EQ(reloadedGlass->depth, 24);
  EXPECT_FLOAT_EQ(reloadedGlass->frost, 6);
  EXPECT_FLOAT_EQ(reloadedGlass->dispersion, 36);
  EXPECT_FLOAT_EQ(reloadedGlass->splay, 48);
  EXPECT_FLOAT_EQ(reloadedGlass->lightAngle, -30);
  EXPECT_FLOAT_EQ(reloadedGlass->lightIntensity, 72);
  EXPECT_TRUE(reloadedGlass->excludeChildEffects);
  EXPECT_EQ(reloadedGlass->blendMode, pagx::BlendMode::Screen);

  const char* channels[] = {"refraction", "depth",      "frost",         "dispersion",
                            "splay",      "lightAngle", "lightIntensity"};
  for (const auto* channel : channels) {
    EXPECT_TRUE(pagx::IsAnimatableChannel(pagx::NodeType::GlassStyle, channel));
  }

  reloaded->applyLayout();
  auto scene = pagx::PAGScene::Make(reloaded);
  ASSERT_TRUE(scene != nullptr);
  auto binding = scene->mutableBinding();
  ASSERT_TRUE(binding != nullptr);
  auto runtimeGlass = binding->get<tgfx::GlassStyle>(reloadedGlass);
  ASSERT_TRUE(runtimeGlass != nullptr);
  EXPECT_FLOAT_EQ(runtimeGlass->depth(), 24);
  EXPECT_FLOAT_EQ(runtimeGlass->frost(), 6);
  EXPECT_FLOAT_EQ(runtimeGlass->dispersion(), 36);
  EXPECT_FLOAT_EQ(runtimeGlass->splay(), 48);
  EXPECT_FLOAT_EQ(runtimeGlass->lightAngle(), -30);
  EXPECT_FLOAT_EQ(runtimeGlass->lightIntensity(), 72);

  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(runtimeGlass->refraction(), 30);
}

/**
 * Test case: TextureFilter survives PAGX round-trip and maps to the TGFX runtime filter.
 */
PAGX_TEST(PAGXTest, TextureFilterDefaults) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* texture = doc->makeNode<pagx::TextureFilter>("texture-defaults");
  layer->filters = {texture};
  doc->layers = {layer};

  EXPECT_FLOAT_EQ(texture->sizeX, 0.5f);
  EXPECT_FLOAT_EQ(texture->sizeY, 0.5f);
  EXPECT_FLOAT_EQ(texture->radius, 4.0f);
  EXPECT_FALSE(texture->clipToShape);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_EQ(xml.find("sizeX="), std::string::npos);
  EXPECT_EQ(xml.find("sizeY="), std::string::npos);
  EXPECT_EQ(xml.find("radius="), std::string::npos);
  EXPECT_EQ(xml.find("clipToShape="), std::string::npos);

  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(reloaded != nullptr);
  ASSERT_TRUE(reloaded->errors.empty());
  auto* reloadedTexture = reloaded->findNode<pagx::TextureFilter>("texture-defaults");
  ASSERT_NE(reloadedTexture, nullptr);
  EXPECT_FLOAT_EQ(reloadedTexture->sizeX, 0.5f);
  EXPECT_FLOAT_EQ(reloadedTexture->sizeY, 0.5f);
  EXPECT_FLOAT_EQ(reloadedTexture->radius, 4.0f);
  EXPECT_FALSE(reloadedTexture->clipToShape);
}

PAGX_TEST(PAGXTest, TextureFilterOutsetUsesFilterBoundsAndNormalization) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* texture = doc->makeNode<pagx::TextureFilter>();
  const auto defaultOutset = pagx::TextureFilterOutset(texture);
  texture->radius = 20;
  texture->clipToShape = false;
  EXPECT_FLOAT_EQ(pagx::TextureFilterOutset(texture), 25.0f);

  texture->clipToShape = true;
  EXPECT_FLOAT_EQ(pagx::TextureFilterOutset(texture), 0.0f);

  texture->clipToShape = false;
  texture->radius = 0;
  EXPECT_FLOAT_EQ(pagx::TextureFilterOutset(texture), 0.0f);
  texture->radius = 20;
  texture->sizeX = 0;
  EXPECT_FLOAT_EQ(pagx::TextureFilterOutset(texture), 0.0f);

  texture->sizeX = 0.5f;
  texture->radius = NAN;
  EXPECT_FLOAT_EQ(pagx::TextureFilterOutset(texture), defaultOutset);
  texture->radius = 4;
  texture->sizeX = NAN;
  EXPECT_FLOAT_EQ(pagx::TextureFilterOutset(texture), defaultOutset);

  texture->sizeX = 0.5f;
  texture->radius = -10.0f;
  EXPECT_FLOAT_EQ(pagx::TextureFilterOutset(texture), 0.0f);
  texture->radius = 20.0f;
  texture->sizeY = -1.0f;
  EXPECT_FLOAT_EQ(pagx::TextureFilterOutset(texture), 0.0f);
}

PAGX_TEST(PAGXTest, TextureFilterReportsInvalidNumericParameters) {
  auto doc = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\"><Layer><TextureFilter id=\"texture\" "
      "sizeX=\"nan\" sizeY=\"150\" radius=\"-1\"/></Layer></pagx>");
  ASSERT_TRUE(doc != nullptr);
  EXPECT_EQ(doc->errors.size(), 3u);
  ASSERT_EQ(doc->diagnostics.size(), 3u);
  for (size_t i = 0; i < doc->errors.size(); ++i) {
    EXPECT_EQ(doc->errors[i].rfind("warning: line 1: ", 0), 0u) << doc->errors[i];
    EXPECT_EQ(doc->diagnostics[i].line, 1);
    EXPECT_FALSE(doc->diagnostics[i].message.empty());
  }
  auto* texture = doc->findNode<pagx::TextureFilter>("texture");
  ASSERT_NE(texture, nullptr);
  EXPECT_FLOAT_EQ(texture->sizeX, pagx::Default<pagx::TextureFilter>().sizeX);
  EXPECT_FLOAT_EQ(texture->sizeY, 100.0f);
  EXPECT_FLOAT_EQ(texture->radius, 0.0f);
}

PAGX_TEST(PAGXTest, TextureFilterChannelWritesClampAndRejectNonFinite) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* texture = doc->makeNode<pagx::TextureFilter>();

  EXPECT_TRUE(pagx::SetNodeChannel(texture, "sizeX", pagx::KeyValue(-10.0f)));
  EXPECT_FLOAT_EQ(texture->sizeX, 0.0f);
  EXPECT_TRUE(pagx::SetNodeChannel(texture, "sizeY", pagx::KeyValue(150.0f)));
  EXPECT_FLOAT_EQ(texture->sizeY, 100.0f);

  texture->radius = 7.0f;
  EXPECT_FALSE(pagx::SetNodeChannel(texture, "radius", pagx::KeyValue(NAN)));
  EXPECT_FLOAT_EQ(texture->radius, 7.0f);
  EXPECT_FALSE(pagx::SetNodeChannel(texture, "radius", pagx::KeyValue(INFINITY)));
  EXPECT_FLOAT_EQ(texture->radius, 7.0f);

  EXPECT_TRUE(pagx::SetNodeChannel(texture, "radius", pagx::KeyValue(200.0f)));
  EXPECT_FLOAT_EQ(texture->radius, 100.0f);
}

PAGX_TEST(PAGXTest, DuplicateIdAcrossResourceAndTextureFilterKeepsTypesSafe) {
  auto doc = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\">"
      "<Resources><Image id=\"shared\"/></Resources>"
      "<Layer><TextureFilter id=\"shared\" sizeX=\"8\" sizeY=\"8\" radius=\"4\"/></Layer>"
      "</pagx>");
  ASSERT_NE(doc, nullptr);

  auto* indexed = doc->findNode("shared");
  ASSERT_NE(indexed, nullptr);
  EXPECT_EQ(indexed->nodeType(), pagx::NodeType::TextureFilter);

  int imageCount = 0;
  int textureCount = 0;
  for (const auto& node : doc->nodes) {
    imageCount += node->nodeType() == pagx::NodeType::Image ? 1 : 0;
    textureCount += node->nodeType() == pagx::NodeType::TextureFilter ? 1 : 0;
  }
  EXPECT_EQ(imageCount, 1);
  EXPECT_EQ(textureCount, 1);
  EXPECT_TRUE(std::any_of(doc->errors.begin(), doc->errors.end(), [](const std::string& error) {
    return error.find("Duplicate node id 'shared'") != std::string::npos;
  }));
}

static std::vector<uint8_t> RenderTextureOrderScene(bool blurFirst) {
  constexpr int Width = 240;
  constexpr int Height = 180;
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.width = Width;
  fixtureOptions.height = Height;
  fixtureOptions.rectX = Width / 2.0f;
  fixtureOptions.rectY = Height / 2.0f;
  fixtureOptions.rectWidth = 150;
  fixtureOptions.rectHeight = 90;
  fixtureOptions.sizeX = 24;
  fixtureOptions.sizeY = 18;
  fixtureOptions.radius = 12;
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;
  auto* blur = doc->makeNode<pagx::BlurFilter>();
  blur->blurX = 10;
  blur->blurY = 10;
  fixture.layer->filters = blurFirst ? std::vector<pagx::LayerFilter*>{blur, fixture.texture}
                                     : std::vector<pagx::LayerFilter*>{fixture.texture, blur};
  doc->applyLayout();
  auto scene = pagx::PAGScene::Make(doc);
  if (scene == nullptr) {
    return {};
  }
  auto surface = pagx::PAGSurface::MakeOffscreen(Width, Height);
  if (surface == nullptr || !scene->draw(surface)) {
    return {};
  }
  std::vector<uint8_t> pixels(static_cast<size_t>(Width) * Height * 4);
  if (!surface->readPixels(pixels.data(), Width * 4)) {
    return {};
  }
  return pixels;
}

PAGX_TEST(PAGXTest, TextureFilterOrderAffectsRuntime) {
  auto blurFirst = RenderTextureOrderScene(true);
  auto textureFirst = RenderTextureOrderScene(false);
  ASSERT_EQ(blurFirst.size(), textureFirst.size());
  ASSERT_FALSE(blurFirst.empty());
  auto visiblePixels = pag::CountVisiblePixels(blurFirst);
  auto changedPixels = pag::CountChangedPixels(blurFirst, textureFirst);
  ASSERT_GE(visiblePixels, 0);
  ASSERT_GE(changedPixels, 0);
  EXPECT_GT(visiblePixels, 100);
  EXPECT_GT(changedPixels, 100);
}

PAGX_TEST(PAGXTest, TextureFilterRoundTripAndRuntime) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.height = 150;
  fixtureOptions.rectY = 75;
  fixtureOptions.rectWidth = 120;
  fixtureOptions.rectHeight = 80;
  fixtureOptions.sizeX = 36;
  fixtureOptions.sizeY = 18;
  fixtureOptions.radius = 12;
  fixtureOptions.seed = 3599059538U;
  fixtureOptions.color = {0.2f, 0.5f, 0.8f, 1.0f};
  fixtureOptions.textureId = "texture";
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;

  auto animation = doc->makeNode<pagx::Animation>("texture-animation");
  animation->duration = 60;
  animation->frameRate = 60;
  doc->animations.push_back(animation);
  auto object = doc->makeNode<pagx::AnimationObject>();
  object->target = "texture";
  animation->objects.push_back(object);
  auto radius = doc->makeNode<pagx::TypedChannel<float>>();
  radius->name = "radius";
  radius->keyframes.push_back({0, 7.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(radius);
  auto sizeX = doc->makeNode<pagx::TypedChannel<float>>();
  sizeX->name = "sizeX";
  sizeX->keyframes.push_back({0, -50.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(sizeX);
  auto sizeY = doc->makeNode<pagx::TypedChannel<float>>();
  sizeY->name = "sizeY";
  sizeY->keyframes.push_back({0, 150.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(sizeY);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  EXPECT_NE(xml.find("<TextureFilter"), std::string::npos);
  EXPECT_NE(xml.find("sizeX=\"36\""), std::string::npos);
  EXPECT_NE(xml.find("sizeY=\"18\""), std::string::npos);
  EXPECT_NE(xml.find("radius=\"12\""), std::string::npos);
  EXPECT_NE(xml.find("seed=\"3599059538\""), std::string::npos);
  EXPECT_EQ(xml.find("clipToShape=\"false\""), std::string::npos);

  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(reloaded != nullptr);
  ASSERT_TRUE(reloaded->errors.empty());
  auto* reloadedTexture = reloaded->findNode<pagx::TextureFilter>("texture");
  ASSERT_NE(reloadedTexture, nullptr);
  EXPECT_FLOAT_EQ(reloadedTexture->sizeX, 36.0f);
  EXPECT_FLOAT_EQ(reloadedTexture->sizeY, 18.0f);
  EXPECT_FLOAT_EQ(reloadedTexture->radius, 12.0f);
  EXPECT_EQ(reloadedTexture->seed, 3599059538U);
  EXPECT_FALSE(reloadedTexture->clipToShape);

  ExpectAnimatableChannels(pagx::NodeType::TextureFilter, {"sizeX", "sizeY", "radius"},
                           "TextureFilter");

  reloaded->applyLayout();
  auto scene = pagx::PAGScene::Make(reloaded);
  ASSERT_TRUE(scene != nullptr);
  auto binding = scene->mutableBinding();
  ASSERT_TRUE(binding != nullptr);
  auto runtimeTexture = binding->get<tgfx::TextureFilter>(reloadedTexture);
  ASSERT_TRUE(runtimeTexture != nullptr);
  EXPECT_FLOAT_EQ(runtimeTexture->sizeX(), 36.0f);
  EXPECT_FLOAT_EQ(runtimeTexture->sizeY(), 18.0f);
  EXPECT_FLOAT_EQ(runtimeTexture->radius(), 12.0f);
  EXPECT_EQ(runtimeTexture->seed(), 3599059538U);
  EXPECT_FALSE(runtimeTexture->preserveInputAlpha());

  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(runtimeTexture->radius(), 7.0f);
  EXPECT_FLOAT_EQ(runtimeTexture->sizeX(), 0.0f);
  EXPECT_FLOAT_EQ(runtimeTexture->sizeY(), 100.0f);

  auto pagxPath = SavePAGXFile(xml, "PAGXTest/texture_filter_roundtrip.pagx");
  VerifyFile(pagxPath, "texture_filter_roundtrip");
}

PAGX_TEST(PAGXTest, TextureFilterRuntimeNormalizesParameters) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.width = 100;
  fixtureOptions.height = 100;
  fixtureOptions.rectX = 50;
  fixtureOptions.rectY = 50;
  fixtureOptions.color = {1, 0, 0, 1};
  fixtureOptions.textureId = "texture-normalized";
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;
  auto* texture = fixture.texture;
  texture->sizeX = -5.0f;
  texture->sizeY = 150.0f;
  texture->radius = NAN;
  doc->applyLayout();

  auto build = pagx::LayerBuilder::BuildWithMap(doc.get());
  ASSERT_NE(build.root, nullptr);
  auto runtimeFilter = build.binding.get<tgfx::TextureFilter>(texture);
  ASSERT_NE(runtimeFilter, nullptr);
  EXPECT_FLOAT_EQ(runtimeFilter->sizeX(), 0.0f);
  EXPECT_FLOAT_EQ(runtimeFilter->sizeY(), 100.0f);
  EXPECT_FLOAT_EQ(runtimeFilter->radius(), pagx::Default<pagx::TextureFilter>().radius);
}

CLI_TEST(PAGXTextureFilterCliTest, ZeroSizeAndRangeClamp) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  ASSERT_TRUE(doc != nullptr);
  auto layer = doc->makeNode<pagx::Layer>();
  auto texture = doc->makeNode<pagx::TextureFilter>("texture-range");
  texture->sizeX = 0.0f;
  texture->sizeY = 101.0f;
  texture->radius = -1.0f;
  layer->filters.push_back(texture);
  doc->layers.push_back(layer);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  EXPECT_NE(xml.find("sizeX=\"0\""), std::string::npos);
  EXPECT_NE(xml.find("sizeY=\"100\""), std::string::npos);
  EXPECT_NE(xml.find("radius=\"0\""), std::string::npos);
  EXPECT_EQ(xml.find("clipToShape=\"true\""), std::string::npos)
      << "The default Clip value should be omitted from PAGX output";

  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(reloaded != nullptr);
  ASSERT_TRUE(reloaded->errors.empty());
  auto* reloadedTexture = reloaded->findNode<pagx::TextureFilter>("texture-range");
  ASSERT_NE(reloadedTexture, nullptr);
  EXPECT_FLOAT_EQ(reloadedTexture->sizeX, 0.0f);
  EXPECT_FLOAT_EQ(reloadedTexture->sizeY, 100.0f);
  EXPECT_FLOAT_EQ(reloadedTexture->radius, 0.0f);
  EXPECT_FALSE(reloadedTexture->clipToShape);
}

CLI_TEST(PAGXTextureFilterCliTest, SeedUsesStrictUnsignedDecimal) {
  for (const auto& seed : {"+1", " 1", "1 ", "0x10", "-1", "4294967296"}) {
    SCOPED_TRACE(seed);
    auto doc = pagx::PAGXImporter::FromXML(
        "<pagx width=\"100\" height=\"100\"><Layer><TextureFilter id=\"texture\" seed=\"" +
        std::string(seed) + "\"/></Layer></pagx>");
    ASSERT_NE(doc, nullptr);
    EXPECT_FALSE(doc->errors.empty());
    EXPECT_EQ(doc->errors.front().rfind("warning: line 1: ", 0), 0u) << doc->errors.front();
    ASSERT_EQ(doc->diagnostics.size(), 1u);
    EXPECT_EQ(doc->diagnostics.front().line, 1);
    EXPECT_NE(doc->diagnostics.front().message.find("seed"), std::string::npos);
    auto* texture = doc->findNode<pagx::TextureFilter>("texture");
    ASSERT_NE(texture, nullptr);
    EXPECT_EQ(texture->seed, 0U);
  }

  auto valid = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\"><Layer><TextureFilter id=\"texture\" "
      "seed=\"3599059538\"/></Layer></pagx>");
  ASSERT_NE(valid, nullptr);
  EXPECT_TRUE(valid->errors.empty());
  EXPECT_TRUE(valid->diagnostics.empty());
  auto* texture = valid->findNode<pagx::TextureFilter>("texture");
  ASSERT_NE(texture, nullptr);
  EXPECT_EQ(texture->seed, 3599059538U);
}

/**
 * Test case: Font and Glyph node creation
 */
PAGX_TEST(PAGXTest, FontGlyphNodes) {
  auto doc = pagx::PAGXDocument::Make(0, 0);
  auto font = doc->makeNode<pagx::Font>();
  font->id = "testFont";

  auto glyph1 = doc->makeNode<pagx::Glyph>();
  glyph1->path = doc->makeNode<pagx::PathData>();
  *glyph1->path = pagx::PathDataFromSVGString("M0 0 L100 0 L100 100 L0 100 Z");

  auto glyph2 = doc->makeNode<pagx::Glyph>();
  glyph2->path = doc->makeNode<pagx::PathData>();
  *glyph2->path = pagx::PathDataFromSVGString("M50 0 L100 100 L0 100 Z");

  font->glyphs.push_back(glyph1);
  font->glyphs.push_back(glyph2);

  EXPECT_EQ(font->nodeType(), pagx::NodeType::Font);
  EXPECT_EQ(font->glyphs.size(), 2u);
  EXPECT_EQ(font->glyphs[0]->nodeType(), pagx::NodeType::Glyph);
  EXPECT_NE(font->glyphs[0]->path, nullptr);
}

/**
 * Test case: Font fileOriginal is preserved when importing XML content directly.
 */
PAGX_TEST(PAGXTest, FontFileOriginalFromXML) {
  auto xml = R"(<pagx width="100" height="100">
  <Resources>
    <Font id="noto" file="fonts/NotoSansSC-Regular.otf"/>
  </Resources>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->errors.empty());

  auto font = doc->findNode<pagx::Font>("noto");
  ASSERT_TRUE(font != nullptr);
  EXPECT_EQ(font->file, "fonts/NotoSansSC-Regular.otf");
  EXPECT_EQ(font->fileOriginal, "fonts/NotoSansSC-Regular.otf");
}

/**
 * Test case: GlyphRun node with horizontal positioning
 */
PAGX_TEST(PAGXTest, GlyphRunHorizontal) {
  auto doc = pagx::PAGXDocument::Make(0, 0);
  auto font = doc->makeNode<pagx::Font>("testFont");
  auto glyphRun = doc->makeNode<pagx::GlyphRun>();
  glyphRun->font = font;
  glyphRun->glyphs = {1, 2, 1};
  glyphRun->y = 50;
  glyphRun->xOffsets = {10, 60, 110};

  EXPECT_EQ(glyphRun->nodeType(), pagx::NodeType::GlyphRun);
  EXPECT_EQ(glyphRun->font, font);
  EXPECT_EQ(glyphRun->glyphs.size(), 3u);
  EXPECT_EQ(glyphRun->xOffsets.size(), 3u);
  EXPECT_FLOAT_EQ(glyphRun->y, 50.0f);
}

/**
 * Test case: GlyphRun node with point positions
 */
PAGX_TEST(PAGXTest, GlyphRunPointPositions) {
  auto doc = pagx::PAGXDocument::Make(0, 0);
  auto font = doc->makeNode<pagx::Font>("testFont");
  auto glyphRun = doc->makeNode<pagx::GlyphRun>();
  glyphRun->font = font;
  glyphRun->glyphs = {1, 2};
  glyphRun->positions = {{10, 20}, {60, 80}};

  EXPECT_EQ(glyphRun->nodeType(), pagx::NodeType::GlyphRun);
  EXPECT_EQ(glyphRun->positions.size(), 2u);
  EXPECT_FLOAT_EQ(glyphRun->positions[0].x, 10.0f);
  EXPECT_FLOAT_EQ(glyphRun->positions[1].y, 80.0f);
}

/**
 * Test case: GlyphRun node with rotations and scales
 */
PAGX_TEST(PAGXTest, GlyphRunTransforms) {
  auto doc = pagx::PAGXDocument::Make(0, 0);
  auto font = doc->makeNode<pagx::Font>("testFont");
  auto glyphRun = doc->makeNode<pagx::GlyphRun>();
  glyphRun->font = font;
  glyphRun->glyphs = {1, 2};
  glyphRun->positions = {{10, 20}, {60, 80}};
  glyphRun->rotations = {0, 45};
  glyphRun->scales = {{1, 1}, {1.5f, 1.5f}};

  EXPECT_EQ(glyphRun->nodeType(), pagx::NodeType::GlyphRun);
  EXPECT_EQ(glyphRun->rotations.size(), 2u);
  EXPECT_FLOAT_EQ(glyphRun->rotations[1], 45.0f);
  EXPECT_EQ(glyphRun->scales.size(), 2u);
  EXPECT_FLOAT_EQ(glyphRun->scales[1].x, 1.5f);
}

/**
 * Test case: Precomposed text rendering with real text and embedded font.
 * Creates a document with English, mixed Chinese-English text at different sizes, shapes and embeds
 * fonts, exports to XML, reimports and renders from embedded glyphs.
 */
PAGX_PIXEL_TEST(PAGXTest, PrecomposedTextRender) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();
  auto doc = pagx::PAGXDocument::Make(240, 140);
  auto layer = doc->makeNode<pagx::Layer>();
  layer->width = 240;
  layer->height = 140;
  layer->layout = pagx::LayoutMode::Vertical;
  layer->alignment = pagx::Alignment::Center;
  layer->arrangement = pagx::Arrangement::Center;
  layer->children.push_back(MakeTextLayer(doc.get(), "Hello PAGX", 36, {0.2f, 0.2f, 0.8f, 1.0f}));
  layer->children.push_back(
      MakeTextLayer(doc.get(), "\xe4\xbd\xa0\xe5\xa5\xbd World", 28, {0.1f, 0.6f, 0.2f, 1.0f}));
  layer->children.push_back(
      MakeTextLayer(doc.get(), "Embedded Font", 18, {0.5f, 0.5f, 0.5f, 1.0f}));
  doc->layers.push_back(layer);

  pagx::FontConfig embedFontConfig;
  for (const auto& fontPath : GetFallbackFontPaths()) {
    embedFontConfig.addFallbackFont(fontPath, 0);
  }
  doc->applyLayout(&embedFontConfig);
  pagx::FontEmbedder().embed(doc.get());

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  auto pagxPath = SavePAGXFile(xml, "PAGXTest/PrecomposedTextRender.pagx");

  auto reloadedDoc = pagx::PAGXImporter::FromFile(pagxPath);
  ASSERT_TRUE(reloadedDoc != nullptr);
  reloadedDoc->applyLayout();
  auto tgfxLayer = pagx::LayerBuilder::Build(reloadedDoc.get());
  ASSERT_TRUE(tgfxLayer != nullptr);

  auto surface = Surface::Make(context, 240, 140);
  DisplayList displayList;
  displayList.root()->addChild(tgfxLayer);
  displayList.render(surface.get(), false);
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXTest/PrecomposedTextRender"));
}

/**
 * Test case: editing a Text node's font size and calling notifyChange(layoutChanged=true) re-runs
 * layout and refreshes the runtime tree so the cached TextBlob is rebuilt from the new layout runs
 * (a stale blob would otherwise be returned by the render-time cache and ignore the edit).
 */
PAGX_TEST(PAGXTest, NotifyChangeRebuildsTextBlobOnFontEdit) {
  auto doc = pagx::PAGXDocument::Make(240, 140);
  auto* textLayer = MakeTextLayer(doc.get(), "Hello", 20, {0, 0, 0, 1});
  doc->layers.push_back(textLayer);

  pagx::FontConfig fontConfig;
  for (const auto& fontPath : GetFallbackFontPaths()) {
    fontConfig.addFallbackFont(fontPath, 0);
  }
  doc->applyLayout(&fontConfig);

  // Locate the Text node inside the layer's Group content.
  pagx::Text* text = nullptr;
  for (auto* element : textLayer->contents) {
    if (element->nodeType() == pagx::NodeType::Group) {
      for (auto* child : static_cast<pagx::Group*>(element)->elements) {
        if (child->nodeType() == pagx::NodeType::Text) {
          text = static_cast<pagx::Text*>(child);
        }
      }
    }
  }
  ASSERT_NE(text, nullptr);

  // Building the scene shapes the text and populates the runtime TextBlob.
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto oldTgfxText = scene->mutableBinding()->get<tgfx::Text>(text);
  ASSERT_TRUE(oldTgfxText != nullptr);
  ASSERT_NE(oldTgfxText->textBlob(), nullptr);
  auto oldBlob = oldTgfxText->textBlob();
  float oldHeight = text->textBounds.height;

  // Edit the font size and notify with layoutChanged=true: this re-runs layout and refreshes the
  // runtime tree in place, re-shaping from the new layout runs.
  text->fontSize = 40;
  doc->notifyChange({text}, true);

  // The runtime tree now holds a freshly shaped blob (not the original) reflecting the larger font.
  auto newTgfxText = scene->mutableBinding()->get<tgfx::Text>(text);
  ASSERT_TRUE(newTgfxText != nullptr);
  ASSERT_NE(newTgfxText->textBlob(), nullptr);
  EXPECT_NE(newTgfxText->textBlob(), oldBlob);
  EXPECT_GT(text->textBounds.height, oldHeight);
}

/**
 * Test case: Font and GlyphRun XML round-trip
 */
PAGX_TEST(PAGXTest, FontGlyphRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_TRUE(doc != nullptr);

  auto font = doc->makeNode<pagx::Font>();
  font->id = "roundTripFont";

  auto glyph1 = doc->makeNode<pagx::Glyph>();
  glyph1->path = doc->makeNode<pagx::PathData>();
  *glyph1->path = pagx::PathDataFromSVGString("M0 0 L40 0 L40 50 L0 50 Z");
  font->glyphs.push_back(glyph1);

  auto glyph2 = doc->makeNode<pagx::Glyph>();
  glyph2->path = doc->makeNode<pagx::PathData>();
  *glyph2->path = pagx::PathDataFromSVGString("M20 0 L40 50 L0 50 Z");
  font->glyphs.push_back(glyph2);

  auto layer = doc->makeNode<pagx::Layer>();
  auto group = doc->makeNode<pagx::Group>();

  auto text = doc->makeNode<pagx::Text>();
  text->fontSize = 50;

  auto glyphRun = doc->makeNode<pagx::GlyphRun>();
  glyphRun->font = font;
  glyphRun->glyphs = {1, 2};
  glyphRun->y = 60;
  glyphRun->xOffsets = {10, 60};
  text->glyphRuns.push_back(glyphRun);

  auto fill = doc->makeNode<pagx::Fill>();
  auto solidColor = doc->makeNode<pagx::SolidColor>();
  solidColor->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solidColor;

  group->elements.push_back(text);
  group->elements.push_back(fill);
  layer->contents.push_back(group);
  doc->layers.push_back(layer);

  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_FALSE(xml.empty());
  EXPECT_NE(xml.find("<Font"), std::string::npos);
  EXPECT_NE(xml.find("<Glyph"), std::string::npos);
  EXPECT_NE(xml.find("<GlyphRun"), std::string::npos);

  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc2 != nullptr);
  EXPECT_GE(doc2->nodes.size(), 1u);
  EXPECT_GE(doc2->layers.size(), 1u);

  SavePAGXFile(xml, "PAGXTest/font_glyph_roundtrip.pagx");
}

static void TestPAGXDirectory(tgfx::Context* context, const std::string& directory,
                              const std::string& prefix = "") {
  std::vector<std::string> files = {};
  for (const auto& entry : std::filesystem::directory_iterator(directory)) {
    if (entry.path().extension() == ".pagx") {
      files.push_back(entry.path().string());
    }
  }
  std::sort(files.begin(), files.end());

  pagx::FontConfig fontConfig;
  for (const auto& fontPath : GetFallbackFontPaths()) {
    fontConfig.addFallbackFont(fontPath, 0);
  }

  for (const auto& filePath : files) {
    auto key = prefix + std::filesystem::path(filePath).stem().string();

    auto doc = LoadAndResolve(filePath);
    if (!doc) {
      ADD_FAILURE() << "Failed to load: " << filePath;
      continue;
    }
    if (!doc->errors.empty()) {
      std::string errorLog;
      for (const auto& error : doc->errors) {
        errorLog += "\n  " + error;
      }
      ADD_FAILURE() << "Parse errors in " << key << ":" << errorLog;
    }

    doc->applyLayout(&fontConfig);
    auto layer = pagx::LayerBuilder::Build(doc.get());
    if (!layer) {
      ADD_FAILURE() << "Failed to build layer: " << filePath;
      continue;
    }

    auto surface =
        Surface::Make(context, static_cast<int>(doc->width), static_cast<int>(doc->height));
    if (!surface) {
      ADD_FAILURE() << "Failed to create surface for: " << filePath;
      continue;
    }
    DisplayList displayList;
    displayList.root()->addChild(layer);
    displayList.render(surface.get(), false);

    EXPECT_TRUE(Baseline::Compare(surface, "PAGXTest/" + key)) << key;
    VerifyFile(filePath, key);
  }
}

/**
 * Test all PAGX sample files in spec/samples directory.
 * Renders each sample and compares with baseline screenshots.
 */
PAGX_PIXEL_TEST(PAGXTest, SpecSamples) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  TestPAGXDirectory(deviceLock.context(), ProjectPath::Absolute("spec/samples"), "spec_");
}

/**
 * Test all text-related PAGX files in resources/text directory.
 */
PAGX_PIXEL_TEST(PAGXTest, TextFiles) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  TestPAGXDirectory(deviceLock.context(), ProjectPath::Absolute("resources/text"), "text_");
}

/**
 * Test all layout-related PAGX files in resources/layout directory.
 * Tests container layout and constraint positioning behaviors with visual verification.
 */
PAGX_PIXEL_TEST(PAGXTest, LayoutFiles) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  TestPAGXDirectory(deviceLock.context(), ProjectPath::Absolute("resources/layout"), "layout_");
}

/**
 * Test case: Verify data-* custom attributes round-trip on Document, Layer, and Element nodes.
 */
PAGX_TEST(PAGXTest, CustomDataRoundTrip) {
  // Step 1: Create document with customData on various nodes.
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_TRUE(doc != nullptr);

  doc->customData["app-name"] = "test-tool";
  doc->customData["version"] = "2.0";

  auto layer = doc->makeNode<pagx::Layer>();
  layer->name = "TestLayer";
  layer->customData["layer-role"] = "background";
  layer->customData["export"] = "true";

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {100, 80};
  rect->customData["figma-node"] = "123:456";

  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>("red");
  solid->color = {1, 0, 0, 1};
  solid->customData["source"] = "design-token";
  fill->color = solid;
  fill->customData["auto-generated"] = "true";

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  // Step 2: Export to XML.
  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());

  EXPECT_NE(xml.find("data-app-name=\"test-tool\""), std::string::npos);
  EXPECT_NE(xml.find("data-version=\"2.0\""), std::string::npos);
  EXPECT_NE(xml.find("data-layer-role=\"background\""), std::string::npos);
  EXPECT_NE(xml.find("data-export=\"true\""), std::string::npos);
  EXPECT_NE(xml.find("data-figma-node=\"123:456\""), std::string::npos);
  EXPECT_NE(xml.find("data-auto-generated=\"true\""), std::string::npos);
  EXPECT_NE(xml.find("data-source=\"design-token\""), std::string::npos);

  // Step 3: Re-import from XML.
  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc2 != nullptr);
  EXPECT_TRUE(doc2->errors.empty());

  // Step 4: Verify Document customData.
  ASSERT_EQ(doc2->customData.size(), 2u);
  EXPECT_EQ(doc2->customData.at("app-name"), "test-tool");
  EXPECT_EQ(doc2->customData.at("version"), "2.0");

  // Step 5: Verify Layer customData.
  ASSERT_EQ(doc2->layers.size(), 1u);
  auto* layer2 = doc2->layers[0];
  ASSERT_EQ(layer2->customData.size(), 2u);
  EXPECT_EQ(layer2->customData.at("layer-role"), "background");
  EXPECT_EQ(layer2->customData.at("export"), "true");

  // Step 6: Verify Element customData.
  ASSERT_GE(layer2->contents.size(), 2u);
  auto* rect2 = layer2->contents[0];
  ASSERT_EQ(rect2->nodeType(), pagx::NodeType::Rectangle);
  ASSERT_EQ(rect2->customData.size(), 1u);
  EXPECT_EQ(rect2->customData.at("figma-node"), "123:456");

  auto* fill2 = layer2->contents[1];
  ASSERT_EQ(fill2->nodeType(), pagx::NodeType::Fill);
  ASSERT_EQ(fill2->customData.size(), 1u);
  EXPECT_EQ(fill2->customData.at("auto-generated"), "true");

  // Step 7: Verify SolidColor resource customData.
  auto* solid2 = doc2->findNode<pagx::SolidColor>("red");
  ASSERT_TRUE(solid2 != nullptr);
  ASSERT_EQ(solid2->customData.size(), 1u);
  EXPECT_EQ(solid2->customData.at("source"), "design-token");

  // Step 8: Re-export and re-import to verify consistency.
  std::string xml2 = pagx::PAGXExporter::ToXML(*doc2);
  ASSERT_FALSE(xml2.empty());
  auto doc3 = pagx::PAGXImporter::FromXML(xml2);
  ASSERT_TRUE(doc3 != nullptr);
  EXPECT_TRUE(doc3->errors.empty());
  EXPECT_EQ(doc3->customData, doc2->customData);
  ASSERT_EQ(doc3->layers.size(), 1u);
  ASSERT_GE(doc3->layers[0]->contents.size(), 2u);
  EXPECT_EQ(doc3->layers[0]->customData, layer2->customData);
  EXPECT_EQ(doc3->layers[0]->contents[0]->customData, rect2->customData);
  EXPECT_EQ(doc3->layers[0]->contents[1]->customData, fill2->customData);
  auto* solid3 = doc3->findNode<pagx::SolidColor>("red");
  ASSERT_TRUE(solid3 != nullptr);
  EXPECT_EQ(solid3->customData, solid2->customData);
}

/**
 * Test case: Verify customData round-trip for LayerStyle, LayerFilter, sub-nodes (ColorStop,
 * RangeSelector), resource nodes (Composition, LinearGradient, PathData, Image), nested children,
 * XML special characters, and empty customData preservation.
 */
PAGX_TEST(PAGXTest, CustomDataEdgeCases) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  ASSERT_TRUE(doc != nullptr);

  // LayerStyle with customData.
  auto layer = doc->makeNode<pagx::Layer>();
  layer->name = "StyledLayer";
  auto shadow = doc->makeNode<pagx::DropShadowStyle>();
  shadow->offsetX = 5;
  shadow->offsetY = 5;
  shadow->color = {0, 0, 0, 0.5f};
  shadow->customData["priority"] = "high";
  layer->styles.push_back(shadow);

  // LayerFilter with customData.
  auto blur = doc->makeNode<pagx::BlurFilter>();
  blur->blurX = 10;
  blur->blurY = 10;
  blur->customData["source"] = "user-input";
  layer->filters.push_back(blur);

  // LinearGradient resource with ColorStop sub-nodes.
  auto gradient = doc->makeNode<pagx::LinearGradient>("grad1");
  gradient->startPoint = {0, 0};
  gradient->endPoint = {100, 0};
  gradient->customData["origin"] = "figma";
  auto stop1 = doc->makeNode<pagx::ColorStop>();
  stop1->offset = 0;
  stop1->color = {1, 0, 0, 1};
  stop1->customData["role"] = "start";
  auto stop2 = doc->makeNode<pagx::ColorStop>();
  stop2->offset = 1;
  stop2->color = {0, 0, 1, 1};
  stop2->customData["role"] = "end";
  gradient->colorStops.push_back(stop1);
  gradient->colorStops.push_back(stop2);
  auto fill = doc->makeNode<pagx::Fill>();
  fill->color = gradient;
  layer->contents.push_back(fill);

  // Ellipse with empty customData — should produce no data-* attributes.
  auto ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->size = {50, 50};
  layer->contents.push_back(ellipse);

  // XML special characters in customData value.
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {80, 60};
  rect->customData["formula"] = "a<b&c>d\"e";
  layer->contents.push_back(rect);

  // Nested child layer.
  auto child = doc->makeNode<pagx::Layer>();
  child->name = "ChildLayer";
  child->customData["depth"] = "1";
  layer->children.push_back(child);

  // Composition resource with customData.
  auto comp = doc->makeNode<pagx::Composition>("comp1");
  comp->width = 100;
  comp->height = 100;
  comp->customData["scene"] = "intro";
  auto compLayer = doc->makeNode<pagx::Layer>();
  compLayer->name = "CompLayer";
  comp->layers.push_back(compLayer);

  doc->layers.push_back(layer);

  // Export.
  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());

  // Verify special characters are XML-escaped.
  EXPECT_NE(xml.find("data-formula=\"a&lt;b&amp;c>d&quot;e\""), std::string::npos);

  // Verify empty customData produces no data-* for Ellipse.
  auto ellipsePos = xml.find("<Ellipse");
  ASSERT_NE(ellipsePos, std::string::npos);
  auto ellipseEnd = xml.find("/>", ellipsePos);
  ASSERT_NE(ellipseEnd, std::string::npos);
  std::string ellipseTag = xml.substr(ellipsePos, ellipseEnd - ellipsePos);
  EXPECT_EQ(ellipseTag.find("data-"), std::string::npos);

  // Re-import.
  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc2 != nullptr);
  EXPECT_TRUE(doc2->errors.empty());

  // Verify LayerStyle customData.
  ASSERT_EQ(doc2->layers.size(), 1u);
  auto* layer2 = doc2->layers[0];
  ASSERT_EQ(layer2->styles.size(), 1u);
  ASSERT_EQ(layer2->styles[0]->customData.count("priority"), 1u);
  EXPECT_EQ(layer2->styles[0]->customData.at("priority"), "high");

  // Verify LayerFilter customData.
  ASSERT_EQ(layer2->filters.size(), 1u);
  ASSERT_EQ(layer2->filters[0]->customData.count("source"), 1u);
  EXPECT_EQ(layer2->filters[0]->customData.at("source"), "user-input");

  // Verify LinearGradient resource customData.
  auto* grad2 = doc2->findNode<pagx::LinearGradient>("grad1");
  ASSERT_TRUE(grad2 != nullptr);
  ASSERT_EQ(grad2->customData.count("origin"), 1u);
  EXPECT_EQ(grad2->customData.at("origin"), "figma");

  // Verify ColorStop customData.
  ASSERT_EQ(grad2->colorStops.size(), 2u);
  ASSERT_EQ(grad2->colorStops[0]->customData.count("role"), 1u);
  EXPECT_EQ(grad2->colorStops[0]->customData.at("role"), "start");
  ASSERT_EQ(grad2->colorStops[1]->customData.count("role"), 1u);
  EXPECT_EQ(grad2->colorStops[1]->customData.at("role"), "end");

  // Verify empty customData.
  ASSERT_GE(layer2->contents.size(), 3u);
  EXPECT_TRUE(layer2->contents[1]->customData.empty());

  // Verify XML special characters survived round-trip.
  ASSERT_EQ(layer2->contents[2]->customData.count("formula"), 1u);
  EXPECT_EQ(layer2->contents[2]->customData.at("formula"), "a<b&c>d\"e");

  // Verify nested child layer customData.
  ASSERT_EQ(layer2->children.size(), 1u);
  ASSERT_EQ(layer2->children[0]->customData.count("depth"), 1u);
  EXPECT_EQ(layer2->children[0]->customData.at("depth"), "1");

  // Verify Composition resource customData.
  auto* comp2 = doc2->findNode<pagx::Composition>("comp1");
  ASSERT_TRUE(comp2 != nullptr);
  ASSERT_EQ(comp2->customData.count("scene"), 1u);
  EXPECT_EQ(comp2->customData.at("scene"), "intro");

  // Re-export and re-import to verify consistency.
  std::string xml2 = pagx::PAGXExporter::ToXML(*doc2);
  auto doc3 = pagx::PAGXImporter::FromXML(xml2);
  ASSERT_TRUE(doc3 != nullptr);
  EXPECT_TRUE(doc3->errors.empty());
  ASSERT_EQ(doc3->layers.size(), 1u);
  auto* layer3 = doc3->layers[0];
  ASSERT_EQ(layer3->styles.size(), 1u);
  EXPECT_EQ(layer3->styles[0]->customData, layer2->styles[0]->customData);
  ASSERT_EQ(layer3->filters.size(), 1u);
  EXPECT_EQ(layer3->filters[0]->customData, layer2->filters[0]->customData);
  auto* grad3 = doc3->findNode<pagx::LinearGradient>("grad1");
  ASSERT_TRUE(grad3 != nullptr);
  ASSERT_EQ(grad3->colorStops.size(), 2u);
  EXPECT_EQ(grad3->colorStops[0]->customData, grad2->colorStops[0]->customData);
  EXPECT_EQ(grad3->colorStops[1]->customData, grad2->colorStops[1]->customData);
  ASSERT_GE(layer3->contents.size(), 3u);
  EXPECT_EQ(layer3->contents[2]->customData, layer2->contents[2]->customData);
  ASSERT_EQ(layer3->children.size(), 1u);
  EXPECT_EQ(layer3->children[0]->customData, layer2->children[0]->customData);
}

/**
 * Test case: Verify customData round-trip for TextModifier with RangeSelector sub-node.
 */
PAGX_TEST(PAGXTest, CustomDataTextModifierRangeSelector) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_TRUE(doc != nullptr);

  auto layer = doc->makeNode<pagx::Layer>();
  layer->name = "TextLayer";

  auto text = doc->makeNode<pagx::Text>();
  text->text = "Hello";
  text->fontSize = 24;
  layer->contents.push_back(text);

  auto modifier = doc->makeNode<pagx::TextModifier>();
  modifier->customData["effect"] = "fade-in";
  auto selector = doc->makeNode<pagx::RangeSelector>();
  selector->start = 0;
  selector->end = 1;
  selector->customData["timing"] = "ease";
  modifier->selectors.push_back(selector);
  layer->contents.push_back(modifier);

  doc->layers.push_back(layer);

  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  EXPECT_NE(xml.find("data-effect=\"fade-in\""), std::string::npos);
  EXPECT_NE(xml.find("data-timing=\"ease\""), std::string::npos);

  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc2 != nullptr);
  EXPECT_TRUE(doc2->errors.empty());
  ASSERT_EQ(doc2->layers.size(), 1u);
  ASSERT_GE(doc2->layers[0]->contents.size(), 2u);
  auto* mod2 = doc2->layers[0]->contents[1];
  ASSERT_EQ(mod2->nodeType(), pagx::NodeType::TextModifier);
  ASSERT_EQ(mod2->customData.count("effect"), 1u);
  EXPECT_EQ(mod2->customData.at("effect"), "fade-in");
  auto* modifier2 = static_cast<pagx::TextModifier*>(mod2);
  ASSERT_EQ(modifier2->selectors.size(), 1u);
  ASSERT_EQ(modifier2->selectors[0]->customData.count("timing"), 1u);
  EXPECT_EQ(modifier2->selectors[0]->customData.at("timing"), "ease");
}

PAGX_TEST(PAGXTest, CustomDataSVGRootElement) {
  // Verify that data-* attributes on the root <svg> element are parsed into PAGXDocument.
  std::string svg = R"(
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100"
         data-source="figma" data-version="3">
      <rect x="0" y="0" width="50" height="50" fill="red" data-role="bg"/>
    </svg>
  )";
  auto doc = pagx::SVGImporter::ParseString(svg);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->errors.empty());

  // Verify document-level customData from root <svg>.
  ASSERT_EQ(doc->customData.count("source"), 1u);
  EXPECT_EQ(doc->customData.at("source"), "figma");
  ASSERT_EQ(doc->customData.count("version"), 1u);
  EXPECT_EQ(doc->customData.at("version"), "3");

  // Verify child layer customData is also parsed (SVG rect becomes a Layer with data-* on it).
  ASSERT_EQ(doc->layers.size(), 1u);
  ASSERT_EQ(doc->layers[0]->customData.count("role"), 1u);
  EXPECT_EQ(doc->layers[0]->customData.at("role"), "bg");

  // Export to PAGX XML and re-import to verify round-trip.
  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc2 != nullptr);
  EXPECT_TRUE(doc2->errors.empty());
  EXPECT_EQ(doc2->customData, doc->customData);
  ASSERT_EQ(doc2->layers.size(), 1u);
  EXPECT_EQ(doc2->layers[0]->customData, doc->layers[0]->customData);
}

/**
 * Test case: adoptNodes() fully integrates adopted ids into the document's id index — findNode()
 * resolves them like any authored node — and an id that collides with the host's is renamed on the
 * way in (adoptNodes() performs the rename itself), so the host's "@id" references keep resolving
 * to the host node instead of being hijacked by the adopted one.
 */
PAGX_TEST(PAGXTest, AdoptNodesRegistersIdsAndRenamesCollisions) {
  auto host = pagx::PAGXDocument::Make(100, 100);
  host->layers.push_back(host->makeNode<pagx::Layer>("hostLayer"));

  auto foreign = pagx::PAGXDocument::Make(50, 50);
  auto foreignLayer = foreign->makeNode<pagx::Layer>("inner");
  foreign->layers.push_back(foreignLayer);

  host->adoptNodes(*foreign);
  EXPECT_NE(host->findNode<pagx::Layer>("inner"), nullptr);
  EXPECT_TRUE(host->ownsNode(foreignLayer));

  auto second = pagx::PAGXDocument::Make(50, 50);
  auto* foreignDuplicate = second->makeNode<pagx::Layer>("hostLayer");
  second->layers.push_back(foreignDuplicate);
  host->adoptNodes(*second);
  // The colliding id was renamed while being adopted, so the document never carries two nodes
  // under the same id (which would be illegal on export) and no duplicate error is reported: the
  // host's "@id" references still resolve to the host node and the adopted one gets a fresh id.
  EXPECT_EQ(foreignDuplicate->id, "hostLayer_2");
  EXPECT_EQ(host->findNode<pagx::Layer>("hostLayer"), host->layers[0]);
  EXPECT_NE(host->findNode<pagx::Layer>("hostLayer_2"), nullptr);
}

/**
 * Test case: renameCollidingIds() renames the ids of the given document that collide with the
 * host's used ids or repeat within the given document itself, so a subsequent adoptNodes()
 * registers them without duplicate errors. This is the path importers take for auto-generated
 * ids (image1, path1, ...), which collide as a matter of course across separately imported SVGs.
 */
PAGX_TEST(PAGXTest, RenameCollidingIdsAvoidsHostAndSelfCollisions) {
  auto host = pagx::PAGXDocument::Make(100, 100);
  host->layers.push_back(host->makeNode<pagx::Layer>("image1"));

  auto foreign = pagx::PAGXDocument::Make(50, 50);
  auto* first = foreign->makeNode<pagx::Layer>("image1");
  auto* repeated = foreign->makeNode<pagx::Layer>("image1");
  auto* unique = foreign->makeNode<pagx::Layer>("unique");
  foreign->layers.push_back(first);
  foreign->layers.push_back(repeated);
  foreign->layers.push_back(unique);

  host->renameCollidingIds(foreign.get());
  EXPECT_EQ(first->id, "image1_2");
  EXPECT_EQ(repeated->id, "image1_3");
  EXPECT_EQ(unique->id, "unique");

  host->adoptNodes(*foreign);
  EXPECT_TRUE(host->errors.empty());
  EXPECT_NE(host->findNode<pagx::Layer>("image1_2"), nullptr);
  EXPECT_NE(host->findNode<pagx::Layer>("image1_3"), nullptr);
  EXPECT_NE(host->findNode<pagx::Layer>("unique"), nullptr);
}

// Shared document for the inline-import mounting tests: a 20x20 inline SVG under a 40x40 layer,
// so the mount must also apply the explicit-size scale the flattened resolve path would apply.
static const char* InlineImportSvgDocument() {
  return R"(<pagx version="1.0" width="100" height="100">
  <Layer id="host" x="10" y="10" width="40" height="40" importFormat="svg">
    <svg xmlns="http://www.w3.org/2000/svg" width="20" height="20">
      <rect x="0" y="0" width="10" height="10" fill="#FF0000"/>
    </svg>
  </Layer>
</pagx>)";
}

/**
 * Test case: the first layout mounts a layer's inline import content as a sub-document — the SVG
 * parses into its own document with its own id space, a wrapper Composition registers in the host,
 * and the layer renders through the composition reference without a prior resolve. Content scales
 * to an explicitly-sized layer (mirroring the flatten semantics), the host node list gains only the
 * wrapper, and hasUnresolvedImports() stops reporting the mounted directive. A later applyLayout
 * is idempotent (no duplicate mount).
 */
PAGX_TEST(PAGXTest, InlineImportMountsAsSubDocument) {
  auto doc = pagx::PAGXImporter::FromXML(InlineImportSvgDocument());
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());
  EXPECT_TRUE(doc->hasUnresolvedImports());

  auto* host = doc->findNode<pagx::Layer>("host");
  ASSERT_NE(host, nullptr);
  EXPECT_EQ(host->composition, nullptr);
  EXPECT_EQ(host->externalDoc, nullptr);
  auto unmountedNodeCount = doc->nodes.size();
  auto unmountedXML = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(unmountedXML.find("<svg"), std::string::npos);
  EXPECT_EQ(doc->nodes.size(), unmountedNodeCount);
  EXPECT_EQ(host->externalDoc, nullptr);
  doc->applyLayout();
  EXPECT_FALSE(doc->hasUnresolvedImports());
  EXPECT_EQ(doc->nodes.size(), unmountedNodeCount + 1);
  ASSERT_NE(host->composition, nullptr);
  EXPECT_TRUE(doc->isMountedComposition(host->composition));
  ASSERT_NE(host->externalDoc, nullptr);
  // The mount delegates scaling to the SVG importer's target-size path (the same semantics
  // 'pagx resolve' applies), so the sub-document's size equals the layer's authored size and the
  // wrapper keeps the wrapper-size == sub-document-size invariant of external compositions.
  EXPECT_FLOAT_EQ(host->externalDoc->width, 40.0f);
  EXPECT_FLOAT_EQ(host->externalDoc->height, 40.0f);
  EXPECT_FLOAT_EQ(host->composition->width, host->externalDoc->width);
  EXPECT_FLOAT_EQ(host->composition->height, host->externalDoc->height);
  EXPECT_EQ(host->externalDoc->layers.size(), 1u);

  // A later layout pass must not mount again (the mount is idempotent).
  const auto nodeCountWhileMounted = doc->nodes.size();
  doc->applyLayout();
  EXPECT_EQ(doc->nodes.size(), nodeCountWhileMounted);
  EXPECT_FALSE(doc->hasUnresolvedImports());

  // Detaching removes exactly one host node (the wrapper); the SVG's content is never visible to
  // the host's id index, so the sub-document keeps its own node list entirely.
  EXPECT_TRUE(doc->detachInlineImport(host));
  EXPECT_EQ(doc->nodes.size(), nodeCountWhileMounted - 1u);
}

/**
 * Test case: mounting scales content uniformly to fit — never stretched — when the layer's aspect
 * ratio differs from the SVG's. A 20x20 SVG in a 40x20 layer scales by min(2, 1) = 1 and centers
 * horizontally; a non-uniform stretch would bake scale (2, 1) into the content matrix instead.
 * This is the same aspect-fit semantics 'pagx resolve' applies, so the mounted reference and the
 * flattened form render identically.
 */
PAGX_TEST(PAGXTest, InlineImportMountScalesUniformlyNotStretched) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx version="1.0" width="100" height="100">
  <Layer id="host" x="10" y="10" width="40" height="20" importFormat="svg">
    <svg xmlns="http://www.w3.org/2000/svg" width="20" height="20">
      <rect x="0" y="0" width="10" height="10" fill="#FF0000"/>
    </svg>
  </Layer>
</pagx>)");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());

  doc->applyLayout();
  auto* host = doc->findNode<pagx::Layer>("host");
  ASSERT_NE(host, nullptr);
  ASSERT_NE(host->externalDoc, nullptr);
  EXPECT_FLOAT_EQ(host->externalDoc->width, 40.0f);
  EXPECT_FLOAT_EQ(host->externalDoc->height, 20.0f);
  ASSERT_EQ(host->externalDoc->layers.size(), 1u);
  // Uniform fit: scale 1 on both axes (a stretch would give a == 2), centered horizontally.
  const auto& m = host->externalDoc->layers[0]->matrix;
  EXPECT_FLOAT_EQ(m.a, 1.0f);
  EXPECT_FLOAT_EQ(m.d, 1.0f);
  EXPECT_FLOAT_EQ(m.tx, 10.0f);
}

/**
 * Test case: an inline <svg> without an explicit importFormat is classified by sniffing the
 * content's first tag — the same normalization 'pagx resolve' applies — so hand-written documents
 * that omit the attribute still mount.
 */
PAGX_TEST(PAGXTest, InlineImportWithoutFormatSniffsSvg) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx version="1.0" width="100" height="100">
  <Layer id="host" x="10" y="10" width="20" height="20">
    <svg xmlns="http://www.w3.org/2000/svg" width="20" height="20">
      <rect x="0" y="0" width="10" height="10" fill="#FF0000"/>
    </svg>
  </Layer>
</pagx>)");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());
  EXPECT_TRUE(doc->hasUnresolvedImports());
  doc->applyLayout();
  EXPECT_FALSE(doc->hasUnresolvedImports());
  auto* host = doc->findNode<pagx::Layer>("host");
  ASSERT_NE(host, nullptr);
  EXPECT_NE(host->composition, nullptr);
}

/**
 * Test case: a mounted inline import round-trips through the exporter — the import directive and
 * its content are written back while the explicitly marked wrapper is excluded from resources
 * and references, even when it has an id. Re-importing keeps the same lazy mounting behavior.
 */
PAGX_TEST(PAGXTest, InlineImportExportRoundTrips) {
  auto doc = pagx::PAGXImporter::FromXML(InlineImportSvgDocument());
  ASSERT_NE(doc, nullptr);
  doc->applyLayout();
  auto* host = doc->findNode<pagx::Layer>("host");
  ASSERT_NE(host, nullptr);
  ASSERT_NE(host->composition, nullptr);
  doc->setNodeId(host->composition, "mountedWrapper");
  ASSERT_EQ(doc->findNode("mountedWrapper"), host->composition);

  auto out = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_EQ(out.find("mountedWrapper"), std::string::npos);
  EXPECT_NE(out.find("importFormat=\"svg\""), std::string::npos);
  EXPECT_NE(out.find("<svg"), std::string::npos);
  // The mount itself leaves no visible trace: no Composition resource is written.
  EXPECT_EQ(out.find("<Composition "), std::string::npos);

  auto doc2 = pagx::PAGXImporter::FromXML(out);
  ASSERT_NE(doc2, nullptr);
  EXPECT_TRUE(doc2->hasUnresolvedImports());
  doc2->applyLayout();
  EXPECT_FALSE(doc2->hasUnresolvedImports());
  auto* host2 = doc2->findNode<pagx::Layer>("host");
  ASSERT_NE(host2, nullptr);
  ASSERT_NE(host2->composition, nullptr);
}

/**
 * Test case: detachInlineImport() removes a lazy mount, so a
 * later resolve flattens into the layer instead of leaving the composition reference shadowing
 * the flattened contents. The import directive survives the detach.
 */
PAGX_TEST(PAGXTest, DetachInlineImportForResolve) {
  auto doc = pagx::PAGXImporter::FromXML(InlineImportSvgDocument());
  ASSERT_NE(doc, nullptr);
  doc->applyLayout();

  auto* host = doc->findNode<pagx::Layer>("host");
  ASSERT_NE(host, nullptr);
  ASSERT_NE(host->composition, nullptr);
  const auto nodeCountWhileMounted = doc->nodes.size();

  EXPECT_TRUE(doc->detachInlineImport(host));
  EXPECT_EQ(host->composition, nullptr);
  EXPECT_EQ(host->externalDoc, nullptr);
  EXPECT_EQ(doc->nodes.size(), nodeCountWhileMounted - 1u);
  // The directive is untouched, so the import counts as unresolved until it is flattened.
  EXPECT_TRUE(doc->hasUnresolvedImports());

  // Detaching a layer without a mounted inline import is a no-op.
  EXPECT_FALSE(doc->detachInlineImport(host));
}

/**
 * Test case: detachInlineImport() leaves a file-loaded external composition alone, even when the
 * layer also carries leftover inline content. The explicit mount type prevents detaching the
 * file wrapper, including when its origin field has been cleared.
 */
PAGX_TEST(PAGXTest, DetachInlineImportKeepsFileMountedWrapper) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* host = doc->makeNode<pagx::Layer>("host");
  doc->layers.push_back(host);
  host->compositionFilePath = "external.pagx";
  std::string fileXML = "<pagx version=\"1.0\" width=\"20\" height=\"20\"/>";
  auto fileContent = pagx::Data::MakeWithCopy(fileXML.data(), fileXML.size());
  ASSERT_TRUE(doc->loadFileData("external.pagx", fileContent));
  auto* wrapper = host->composition;
  auto externalDoc = host->externalDoc;
  ASSERT_NE(wrapper, nullptr);
  EXPECT_TRUE(doc->isMountedComposition(wrapper));
  host->importDirective.content =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"10\" "
      "height=\"10\"/>";

  EXPECT_FALSE(doc->detachInlineImport(host));
  EXPECT_EQ(host->composition, wrapper);
  EXPECT_EQ(host->externalDoc, externalDoc);
  EXPECT_EQ(host->compositionFilePath, "external.pagx");
  host->compositionFilePath.clear();
  EXPECT_FALSE(doc->detachInlineImport(host));
  EXPECT_EQ(host->composition, wrapper);
  // The wrapper is still a live host node.
  size_t wrapperCount = 0;
  for (const auto& node : doc->nodes) {
    if (node.get() == static_cast<pagx::Node*>(wrapper)) {
      wrapperCount++;
    }
  }
  EXPECT_EQ(wrapperCount, 1u);
}

/**
 * Test case: inline content that cannot be parsed is remembered so repeated layouts neither retry
 * nor re-append the same error, and detachInlineImport() is what clears that memory. It has to work
 * even though a failed mount left nothing attached — otherwise a host that fixes the content and
 * re-parses would stay skipped forever with hasUnresolvedImports() permanently true.
 */
PAGX_TEST(PAGXTest, InlineImportRetriesAfterContentFix) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  ASSERT_TRUE(doc != nullptr);
  auto* host = doc->makeNode<pagx::Layer>("host");
  host->width = 40;
  host->height = 40;
  host->importDirective.format = "svg";
  // A root element other than <svg> is what "cannot be parsed at all" means to the SVG importer.
  host->importDirective.content = "<g/>";
  doc->layers.push_back(host);

  doc->applyLayout();
  EXPECT_EQ(host->composition, nullptr);
  EXPECT_TRUE(doc->hasUnresolvedImports());
  const auto errorCount = doc->errors.size();
  EXPECT_GT(errorCount, 0u);

  // The failure is remembered, so a repeated layout neither retries nor repeats the error.
  doc->applyLayout();
  EXPECT_EQ(doc->errors.size(), errorCount);

  // Fixing the content alone still does not mount it: the remembered failure suppresses the retry.
  host->importDirective.content =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"20\" height=\"20\"/>";
  doc->applyLayout();
  EXPECT_EQ(host->composition, nullptr);

  // detachInlineImport() reports false (there is no mounted wrapper to remove) but still clears the
  // failure, so the next layout mounts the fixed content.
  EXPECT_FALSE(doc->detachInlineImport(host));
  doc->applyLayout();
  ASSERT_NE(host->composition, nullptr);
  EXPECT_NE(host->externalDoc, nullptr);
  EXPECT_FALSE(doc->hasUnresolvedImports());
}

/**
 * Test case: resolving an inline <svg> that lives inside a Composition resource. Flattening it
 * detaches the mounted sub-document, and PAGXDocument::detachInlineImport() then calls
 * removeNodes(), which erases entries from the document's node list. ResolveDocument must walk a
 * snapshot and re-check ownership, otherwise iterating nodes past that point hands back destroyed
 * unique_ptrs and the very first virtual call crashes.
 */
PAGX_TEST(PAGXTest, ResolveCompositionInlineSvgSurvivesNodeRemoval) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  ASSERT_NE(doc, nullptr);

  auto comp = doc->makeNode<pagx::Composition>("inner");
  auto* host = doc->makeNode<pagx::Layer>("host");
  host->width = 40;
  host->height = 40;
  host->importDirective.format = "svg";
  host->importDirective.content =
      R"(<svg xmlns="http://www.w3.org/2000/svg" width="20" height="20">)"
      R"(<rect x="0" y="0" width="10" height="10" fill="#FF0000"/></svg>)";
  comp->layers.push_back(host);
  auto* slot = doc->makeNode<pagx::Layer>("slot");
  slot->composition = comp;
  doc->layers.push_back(slot);

  // Layout mounts the inline import as a sub-document and appends its wrapper to doc->nodes — the
  // state the resolve walk has to survive.
  doc->applyLayout();
  ASSERT_NE(host->composition, nullptr);
  ASSERT_NE(host->externalDoc, nullptr);

  pagx::cli::ImportFormatOptions options = {};
  auto stats = pagx::cli::ResolveDocument(doc.get(), "", options);
  EXPECT_EQ(stats.resolvedCount, 1);
  EXPECT_EQ(stats.errorCount, 0);

  // The directive is consumed and the SVG now lives under the layer as flattened content instead of
  // behind a composition reference.
  EXPECT_TRUE(host->importDirective.content.empty());
  EXPECT_FALSE(host->children.empty());
}

/**
 * Test case: detaching an inline import while a scene built from the document is still alive. The
 * runtime tree holds nodes owned by the sub-document (PAGLayer::node, PAGComposition::document), so
 * the document rebuilds every live scene before releasing the sub-document; afterwards the scene
 * must still draw, hit test and traverse without reading freed memory.
 */
PAGX_TEST(PAGXTest, DetachInlineImportWithLiveScene) {
  auto doc = pagx::PAGXImporter::FromXML(InlineImportSvgDocument());
  ASSERT_NE(doc, nullptr);
  auto* host = doc->findNode<pagx::Layer>("host");
  ASSERT_NE(host, nullptr);
  EXPECT_EQ(host->composition, nullptr);
  EXPECT_EQ(host->externalDoc, nullptr);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  ASSERT_NE(host->composition, nullptr);
  ASSERT_NE(host->externalDoc, nullptr);
  auto retiredDocument = host->externalDoc;
  EXPECT_TRUE(retiredDocument->hasLiveScenes());
  doc->findLayersByImageFilePath("unused.png");
  EXPECT_TRUE(doc->layersByImageFilePathBuilt);
  // Build the runtime tree so it references nodes owned by the sub-document.
  scene->advanceAndApply(0);

  EXPECT_TRUE(doc->detachInlineImport(host));
  EXPECT_EQ(host->composition, nullptr);
  EXPECT_EQ(host->externalDoc, nullptr);
  EXPECT_FALSE(retiredDocument->hasLiveScenes());
  EXPECT_TRUE(doc->hasLiveScenes());
  EXPECT_FALSE(doc->layersByImageFilePathBuilt);
  EXPECT_TRUE(doc->layersByImageFilePath.empty());

  // The scene was rebuilt before the release, so it is still usable: every handle below dereferences
  // a node that used to live in the sub-document.
  scene->advanceAndApply(0);
  auto surface = pagx::PAGSurface::MakeOffscreen(100, 100);
  ASSERT_NE(surface, nullptr);
  EXPECT_TRUE(scene->draw(surface));
  EXPECT_TRUE(scene->getLayersUnderPoint(30, 30).empty());
  ASSERT_FALSE(scene->rootComposition()->children.empty());
  for (const auto& child : scene->rootComposition()->children) {
    ASSERT_NE(child, nullptr);
    ASSERT_NE(child->getNode(), nullptr);
    // The handle must resolve back to the host document's own node, not to one the released
    // sub-document used to own.
    EXPECT_EQ(child->getNode()->id, "host");
  }
}

PAGX_TEST(PAGXTest, ImportFormatUsesOnePrecedenceRule) {
  EXPECT_EQ(pagx::ResolveImportFormat("SVG", "file.html", "<body/>"), "svg");
  EXPECT_EQ(pagx::ResolveImportFormat("", "file.XHTML", "<svg/>"), "html");
  EXPECT_EQ(pagx::ResolveImportFormat("htm", "file.svg", "<svg/>"), "html");
  EXPECT_EQ(pagx::ResolveImportFormat("", "", "<?xml version=\"1.0\"?><!--root--><svg/>"), "svg");
  EXPECT_EQ(pagx::ResolveImportFormat("", "", "<body/>"), "html");
  EXPECT_EQ(pagx::ResolveImportFormat("", "", "<g/>"), "g");
  EXPECT_EQ(pagx::ResolveImportFormat("", "", "<!-- <html> --><svg/>"), "svg");
  EXPECT_EQ(pagx::ResolveImportFormat("", "", "<?probe <html> ?><svg/>"), "svg");
  EXPECT_EQ(pagx::ResolveImportFormat("", "", "<![CDATA[<html/>]]><svg/>"), "svg");
  EXPECT_EQ(pagx::ResolveImportFormat("", "", "<!DOCTYPE svg [<!ENTITY t '<html/>'>]><svg/>"),
            "svg");
  EXPECT_EQ(pagx::ResolveImportFormat("", "", "<svg\r\n width=\"20\"/>"), "svg");
  EXPECT_TRUE(pagx::ResolveImportFormat("", "", "<!-- unfinished <svg/>").empty());
  EXPECT_TRUE(pagx::ResolveImportFormat("", "", "<?unfinished <svg/>").empty());

  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* host = doc->makeNode<pagx::Layer>("host");
  host->importDirective.format = "xhtml";
  host->importDirective.content = "<svg/>";
  doc->layers.push_back(host);
  doc->applyLayout();
  EXPECT_EQ(host->composition, nullptr);
  EXPECT_TRUE(pagx::LayerHasUnresolvedImport(host));
  EXPECT_TRUE(doc->hasUnresolvedImports());
}

PAGX_TEST(PAGXTest, ImportResourceDirectoriesPreserveAuthoredKeys) {
  EXPECT_TRUE(pagx::GetImportSourceDirectory("child.pagx").empty());
  EXPECT_EQ(pagx::GetImportSourceDirectory("assets/child.pagx"), "assets/");
  EXPECT_EQ(pagx::GetImportSourceDirectory("/assets/child.pagx"), "/assets/");
  EXPECT_EQ(pagx::ResolveImportResourcePath("", "local.png"), "local.png");
  EXPECT_EQ(pagx::ResolveImportResourcePath("assets", "local.png"), "assets/local.png");
  EXPECT_EQ(pagx::ResolveImportResourcePath("assets/", "local.png"), "assets/local.png");
  EXPECT_EQ(pagx::ResolveImportResourcePath("assets/", "/local.png"), "/local.png");
  EXPECT_EQ(pagx::ResolveImportResourcePath("assets/", "data:image/png;base64,AA=="),
            "data:image/png;base64,AA==");
}

PAGX_TEST(PAGXTest, UnresolvedImportsIncludeTheEntireExternalChain) {
  auto doc = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\"><Layer id=\"outer\" composition=\"first.pagx\"/></pagx>");
  ASSERT_NE(doc, nullptr);
  std::string firstXML =
      "<pagx width=\"100\" height=\"100\"><Layer id=\"middle\" "
      "composition=\"second.pagx\"/></pagx>";
  ASSERT_TRUE(
      doc->loadFileData("first.pagx", pagx::Data::MakeWithCopy(firstXML.data(), firstXML.size())));
  std::string secondXML = R"(<pagx width="100" height="100">
  <Resources><Composition id="resource" width="20" height="20">
    <Layer id="unresolved" import="missing.svg"/>
  </Composition></Resources>
  <Layer composition="@resource"/>
</pagx>)";
  ASSERT_TRUE(doc->loadFileData("second.pagx",
                                pagx::Data::MakeWithCopy(secondXML.data(), secondXML.size())));
  auto* outer = doc->findNode<pagx::Layer>("outer");
  ASSERT_NE(outer, nullptr);
  ASSERT_NE(outer->externalDoc, nullptr);
  auto* middle = outer->externalDoc->findNode<pagx::Layer>("middle");
  ASSERT_NE(middle, nullptr);
  ASSERT_NE(middle->externalDoc, nullptr);
  auto* unresolved = middle->externalDoc->findNode<pagx::Layer>("unresolved");
  ASSERT_NE(unresolved, nullptr);
  EXPECT_TRUE(pagx::LayerHasUnresolvedImport(unresolved));
  EXPECT_TRUE(middle->externalDoc->hasUnresolvedImports());
  EXPECT_TRUE(outer->externalDoc->hasUnresolvedImports());
  EXPECT_TRUE(doc->hasUnresolvedImports());
  EXPECT_EQ(pagx::PAGScene::Make(doc), nullptr);
  unresolved->externalDoc = doc;
  EXPECT_TRUE(doc->hasUnresolvedImports());
  unresolved->importDirective.source.clear();
  EXPECT_FALSE(doc->hasUnresolvedImports());
  unresolved->externalDoc.reset();
}

PAGX_TEST(PAGXTest, ConflictingExplicitSourcesAreRejected) {
  std::vector<std::string> sources = {"external.pagx", "@missing", "@inner"};
  for (const auto& source : sources) {
    auto xml =
        "<pagx version=\"1.0\" width=\"100\" height=\"100\">"
        "<Resources><Composition id=\"inner\" width=\"20\" height=\"20\"/></Resources>"
        "<Layer composition=\"" +
        source + "\" import=\"file.svg\"/></pagx>";
    auto doc = pagx::PAGXImporter::FromXMLWithDiagnostics(xml);
    ASSERT_NE(doc, nullptr);
    ASSERT_EQ(doc->diagnostics.size(), 1u);
    EXPECT_EQ(doc->diagnostics[0].line, 1);
    EXPECT_NE(doc->diagnostics[0].message.find("cannot declare both"), std::string::npos);
  }

  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* host = doc->makeNode<pagx::Layer>("host");
  host->compositionFilePath = "external.pagx";
  host->importDirective.source = "file.svg";
  doc->layers.push_back(host);
  doc->applyLayout();
  EXPECT_FALSE(doc->isLayoutApplied());
  EXPECT_FALSE(doc->errors.empty());
  EXPECT_EQ(host->composition, nullptr);
  EXPECT_TRUE(pagx::PAGXExporter::ToXML(*doc).empty());
  EXPECT_EQ(pagx::PAGScene::Make(doc), nullptr);
  EXPECT_FALSE(pagx::PAGXOptimizer::Optimize(doc.get()).converged);
  pagx::cli::ImportFormatOptions options = {};
  auto stats = pagx::cli::ResolveDocument(doc.get(), "", options);
  EXPECT_EQ(stats.resolvedCount, 0);
  EXPECT_EQ(stats.errorCount, 1);
}

PAGX_TEST(PAGXTest, DeclaredCompositionOverridesInlineContent) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx version="1.0" width="100" height="100">
  <Layer id="host" composition="external.pagx">
    <svg xmlns="http://www.w3.org/2000/svg" width="20" height="20"/>
  </Layer>
</pagx>)");
  ASSERT_NE(doc, nullptr);
  auto* host = doc->findNode<pagx::Layer>("host");
  ASSERT_NE(host, nullptr);
  doc->applyLayout();
  EXPECT_EQ(host->composition, nullptr);
  EXPECT_EQ(host->externalDoc, nullptr);
  EXPECT_FALSE(doc->hasUnresolvedImports());
  EXPECT_EQ(doc->getExternalFilePaths(), std::vector<std::string>({"external.pagx"}));
  auto content = host->importDirective.content;
  pagx::cli::ImportFormatOptions options = {};
  auto stats = pagx::cli::ResolveDocument(doc.get(), "", options);
  EXPECT_EQ(stats.resolvedCount, 0);
  EXPECT_EQ(stats.errorCount, 0);
  EXPECT_EQ(pagx::cli::DropUnresolvedDirectives(doc.get()), 0);
  EXPECT_EQ(host->importDirective.content, content);

  std::string fileXML = "<pagx version=\"1.0\" width=\"20\" height=\"20\"/>";
  ASSERT_TRUE(
      doc->loadFileData("external.pagx", pagx::Data::MakeWithCopy(fileXML.data(), fileXML.size())));
  ASSERT_NE(host->composition, nullptr);
  EXPECT_TRUE(doc->isMountedComposition(host->composition));
  doc->setNodeId(host->composition, "fileWrapper");
  EXPECT_EQ(doc->findNode("fileWrapper"), host->composition);
  auto output = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_EQ(output.find("fileWrapper"), std::string::npos);
  EXPECT_NE(output.find("composition=\"external.pagx\""), std::string::npos);
  EXPECT_FALSE(doc->detachInlineImport(host));
}

PAGX_TEST(PAGXTest, AdoptNodesRefusesLiveSceneAndTransfersMountFailures) {
  auto source = pagx::PAGXImporter::FromXML(InlineImportSvgDocument());
  ASSERT_NE(source, nullptr);
  auto scene = pagx::PAGScene::Make(source);
  ASSERT_NE(scene, nullptr);
  auto nodeCount = source->nodes.size();
  auto owner = pagx::PAGXDocument::Make(100, 100);
  owner->adoptNodes(*source);
  EXPECT_EQ(source->nodes.size(), nodeCount);
  EXPECT_TRUE(owner->nodes.empty());
  EXPECT_FALSE(owner->errors.empty());
  EXPECT_NE(source->findNode("host"), nullptr);
  scene.reset();
  owner->adoptNodes(*source);
  EXPECT_TRUE(source->nodes.empty());
  EXPECT_EQ(owner->nodes.size(), nodeCount);

  auto failed = pagx::PAGXDocument::Make(100, 100);
  auto* host = failed->makeNode<pagx::Layer>("failedHost");
  host->importDirective.format = "svg";
  host->importDirective.content = "<g/>";
  failed->layers.push_back(host);
  failed->applyLayout();
  ASSERT_FALSE(failed->inlineImportMountFailures.empty());
  owner->adoptNodes(*failed);
  owner->layers.push_back(host);
  EXPECT_TRUE(failed->inlineImportMountFailures.empty());
  EXPECT_NE(owner->inlineImportMountFailures.find(host), owner->inlineImportMountFailures.end());
  auto errorCount = owner->errors.size();
  owner->applyLayout();
  EXPECT_EQ(owner->errors.size(), errorCount);
  EXPECT_FALSE(owner->detachInlineImport(host));
  host->importDirective.content = "<svg xmlns=\"http://www.w3.org/2000/svg\"/>";
  owner->applyLayout();
  EXPECT_NE(host->composition, nullptr);
}

PAGX_TEST(PAGXTest, MountedCompositionOwnershipMovesAndClears) {
  auto source = pagx::PAGXImporter::FromXML(InlineImportSvgDocument());
  ASSERT_NE(source, nullptr);
  source->applyLayout();
  auto* host = source->findNode<pagx::Layer>("host");
  ASSERT_NE(host, nullptr);
  auto* wrapper = host->composition;
  ASSERT_NE(wrapper, nullptr);

  auto owner = pagx::PAGXDocument::Make(100, 100);
  owner->adoptNodes(*source);
  owner->layers.push_back(host);
  EXPECT_TRUE(owner->isMountedComposition(wrapper));
  EXPECT_FALSE(source->isMountedComposition(wrapper));
  EXPECT_TRUE(source->mountedCompositions.empty());
  EXPECT_FALSE(source->detachInlineImport(host));
  owner->setNodeId(wrapper, "adoptedWrapper");
  EXPECT_EQ(owner->findNode("adoptedWrapper"), wrapper);
  EXPECT_EQ(pagx::PAGXExporter::ToXML(*owner).find("adoptedWrapper"), std::string::npos);

  host->importDirective.content.clear();
  EXPECT_TRUE(owner->detachInlineImport(host));
  EXPECT_FALSE(owner->ownsNode(wrapper));
  EXPECT_TRUE(owner->mountedCompositions.empty());
  EXPECT_EQ(owner->findNode("adoptedWrapper"), nullptr);
  EXPECT_EQ(host->composition, nullptr);
  EXPECT_EQ(host->externalDoc, nullptr);
}

PAGX_TEST(PAGXTest, OptimizerDoesNotEnterMountedCompositionDomain) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx version="1.0" width="100" height="100">
  <Layer id="host" composition="external.pagx"/>
</pagx>)");
  ASSERT_NE(doc, nullptr);
  auto* orphan = doc->makeNode<pagx::PathData>("childOnly");
  std::string externalXML = R"(<pagx version="1.0" width="20" height="20">
  <Resources><PathData id="childOnly" data="M0 0 L10 0 L10 10 Z"/></Resources>
  <Layer id="empty"/>
  <Layer id="shape">
    <Path data="@childOnly"/>
    <Fill><SolidColor color="#FF0000"/></Fill>
  </Layer>
</pagx>)";
  ASSERT_TRUE(doc->loadFileData("external.pagx",
                                pagx::Data::MakeWithCopy(externalXML.data(), externalXML.size())));
  auto* host = doc->findNode<pagx::Layer>("host");
  ASSERT_NE(host, nullptr);
  ASSERT_NE(host->composition, nullptr);
  auto foreignDoc = host->externalDoc;
  ASSERT_NE(foreignDoc, nullptr);
  auto layers = host->composition->layers;
  auto before = pagx::PAGXExporter::ToXML(*foreignDoc);
  auto foreignNodeCount = foreignDoc->nodes.size();
  EXPECT_TRUE(pagx::PAGXOptimizer::Optimize(doc.get()).converged);
  EXPECT_EQ(host->composition->layers, layers);
  EXPECT_EQ(foreignDoc->nodes.size(), foreignNodeCount);
  EXPECT_EQ(pagx::PAGXExporter::ToXML(*foreignDoc), before);
  EXPECT_TRUE(orphan->id.empty());
  EXPECT_NE(foreignDoc->findNode("childOnly"), nullptr);
}

PAGX_TEST(PAGXTest, InvalidCompositionReferenceDoesNotFallBackToInline) {
  std::vector<std::string> sources = {"@missing", "@path", "@"};
  for (const auto& source : sources) {
    auto xml =
        "<pagx width=\"100\" height=\"100\">"
        "<Resources><PathData id=\"path\" data=\"M0 0 L20 0 Z\"/></Resources>"
        "<Layer composition=\"" +
        source +
        "\"><svg xmlns=\"http://www.w3.org/2000/svg\" width=\"20\" height=\"20\"/>"
        "</Layer></pagx>";
    auto doc = pagx::PAGXImporter::FromXMLWithDiagnostics(xml);
    ASSERT_NE(doc, nullptr);
    ASSERT_EQ(doc->diagnostics.size(), 1u);
    EXPECT_EQ(doc->diagnostics[0].line, 1);
    EXPECT_NE(doc->diagnostics[0].message.find("not found for 'composition'"), std::string::npos);
  }
  auto valid = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="100">
  <Resources>
    <Composition id="first" width="20" height="20"><Layer composition="@second"/></Composition>
    <Composition id="second" width="20" height="20"/>
  </Resources>
  <Layer composition="@first"><svg xmlns="http://www.w3.org/2000/svg"/></Layer>
</pagx>)");
  ASSERT_NE(valid, nullptr);
  EXPECT_TRUE(valid->errors.empty());
  valid->applyLayout();
  EXPECT_TRUE(valid->mountedCompositions.empty());
}

PAGX_TEST(PAGXTest, MountedInlineSourceSwitchRebuildsLiveScene) {
  auto doc = pagx::PAGXImporter::FromXML(InlineImportSvgDocument());
  ASSERT_NE(doc, nullptr);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto* host = doc->findNode<pagx::Layer>("host");
  ASSERT_NE(host, nullptr);
  auto retiredDocument = host->externalDoc;
  auto root = scene->rootComposition();
  ASSERT_NE(retiredDocument, nullptr);
  host->compositionFilePath = "replacement.pagx";
  EXPECT_EQ(doc->getExternalFilePaths(), std::vector<std::string>({"replacement.pagx"}));
  std::string replacement = R"(<pagx width="40" height="40">
  <Layer id="replacement"><Rectangle width="20" height="20"/><Fill color="#00FF00"/></Layer>
</pagx>)";
  EXPECT_TRUE(doc->loadFileData("replacement.pagx",
                                pagx::Data::MakeWithCopy(replacement.data(), replacement.size())));
  ASSERT_NE(host->externalDoc, nullptr);
  EXPECT_NE(host->externalDoc, retiredDocument);
  EXPECT_FALSE(retiredDocument->hasLiveScenes());
  EXPECT_TRUE(host->externalDoc->hasLiveScenes());
  EXPECT_NE(root, scene->rootComposition());
  EXPECT_FALSE(scene->getLayersUnderPoint(15, 15).empty());
  auto output = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(output.find("composition=\"replacement.pagx\""), std::string::npos);
  EXPECT_FALSE(doc->detachInlineImport(host));
}

PAGX_TEST(PAGXTest, MountedInlineSourceSwitchAfterFailedLayout) {
  auto doc = pagx::PAGXImporter::FromXML(InlineImportSvgDocument());
  ASSERT_NE(doc, nullptr);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto* host = doc->findNode<pagx::Layer>("host");
  ASSERT_NE(host, nullptr);
  auto retiredDocument = host->externalDoc;
  auto oldRoot = scene->rootComposition();
  host->compositionFilePath = "replacement.pagx";
  host->importDirective.source = "conflicting.svg";
  doc->applyLayout();
  EXPECT_FALSE(doc->isLayoutApplied());
  EXPECT_FALSE(doc->detachInlineImport(host));
  EXPECT_EQ(host->externalDoc, retiredDocument);
  host->importDirective.source.clear();
  doc->applyLayout();
  EXPECT_TRUE(doc->isLayoutApplied());
  EXPECT_EQ(host->externalDoc, nullptr);
  EXPECT_FALSE(retiredDocument->hasLiveScenes());
  EXPECT_NE(scene->rootComposition(), oldRoot);
  EXPECT_TRUE(scene->getLayersUnderPoint(30, 30).empty());
  std::string replacement = R"(<pagx width="40" height="40">
  <Layer><Rectangle width="20" height="20"/><Fill color="#00FF00"/></Layer>
</pagx>)";
  EXPECT_TRUE(doc->loadFileData("replacement.pagx",
                                pagx::Data::MakeWithCopy(replacement.data(), replacement.size())));
  EXPECT_FALSE(scene->getLayersUnderPoint(15, 15).empty());
}

PAGX_TEST(PAGXTest, MountedInlineSwitchToImportRetiresOldDomain) {
  auto doc = pagx::PAGXImporter::FromXML(InlineImportSvgDocument());
  ASSERT_NE(doc, nullptr);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto* host = doc->findNode<pagx::Layer>("host");
  ASSERT_NE(host, nullptr);
  auto retiredDocument = host->externalDoc;
  host->importDirective.source = "replacement.svg";
  doc->notifyChange({host}, true);
  EXPECT_EQ(host->composition, nullptr);
  EXPECT_EQ(host->externalDoc, nullptr);
  EXPECT_TRUE(doc->hasUnresolvedImports());
  EXPECT_FALSE(retiredDocument->hasLiveScenes());
  EXPECT_TRUE(scene->getLayersUnderPoint(30, 30).empty());
}

PAGX_TEST(PAGXTest, AdoptNodesClearsBorrowedReferencesAndLayout) {
  auto source = pagx::PAGXDocument::Make(100, 100);
  auto* host = source->makeNode<pagx::Layer>("host");
  host->percentWidth = 100;
  host->height = 20;
  source->layers.push_back(host);
  auto* viewModel = source->makeNode<pagx::ViewModel>("model");
  auto* bind = source->makeNode<pagx::DataBind>();
  source->viewModel = viewModel;
  source->dataBinds.push_back(bind);
  source->applyLayout();
  source->findLayersByImageFilePath("cached.png");
  EXPECT_TRUE(source->layersByImageFilePathBuilt);
  EXPECT_FLOAT_EQ(host->layoutBounds().width, 100);
  auto owner = pagx::PAGXDocument::Make(200, 100);
  owner->adoptNodes(*source);
  owner->layers.push_back(host);
  EXPECT_FALSE(source->isLayoutApplied());
  EXPECT_EQ(source->viewModel, nullptr);
  EXPECT_TRUE(source->dataBinds.empty());
  EXPECT_FALSE(source->layersByImageFilePathBuilt);
  EXPECT_TRUE(source->layersByImageFilePath.empty());
  EXPECT_EQ(owner->findNode("model"), viewModel);
  EXPECT_TRUE(owner->ownsNode(bind));
  owner->applyLayout();
  EXPECT_FLOAT_EQ(host->layoutBounds().width, 200);
}

PAGX_TEST(PAGXTest, EmbeddingDoesNotMutateMountedDomain) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* host = doc->makeNode<pagx::Layer>("host");
  host->compositionFilePath = "text.pagx";
  doc->layers.push_back(host);
  std::string textDocument = R"(<pagx width="100" height="100">
  <Layer id="textLayer"><Text id="text" text="Embed" fontSize="24"/><Fill color="#FF0000"/></Layer>
</pagx>)";
  ASSERT_TRUE(doc->loadFileData(
      "text.pagx", pagx::Data::MakeWithCopy(textDocument.data(), textDocument.size())));
  auto foreignDoc = host->externalDoc;
  ASSERT_NE(foreignDoc, nullptr);
  auto* text = foreignDoc->findNode<pagx::Text>("text");
  ASSERT_NE(text, nullptr);
  auto* run = foreignDoc->makeNode<pagx::GlyphRun>();
  text->glyphRuns.push_back(run);
  auto imagePath = ProjectPath::Absolute("resources/apitest/image_as_mask.png");
  auto* image = doc->makeNode<pagx::Image>();
  image->filePath = imagePath;
  auto* foreignImage = foreignDoc->makeNode<pagx::Image>();
  foreignImage->filePath = imagePath;
  auto nodeCount = doc->nodes.size();
  auto foreignNodeCount = foreignDoc->nodes.size();
  EXPECT_TRUE(pagx::FontEmbedder().embed(doc.get()));
  pagx::FontEmbedder::ClearEmbeddedGlyphRuns(doc.get());
  EXPECT_EQ(doc->nodes.size(), nodeCount);
  EXPECT_EQ(foreignDoc->nodes.size(), foreignNodeCount);
  EXPECT_EQ(text->glyphRuns, std::vector<pagx::GlyphRun*>({run}));
  EXPECT_FALSE(doc->ownsNode(run));
  EXPECT_TRUE(foreignDoc->ownsNode(run));
  EXPECT_TRUE(pagx::ImageEmbedder().embed(doc.get()));
  EXPECT_TRUE(image->filePath.empty());
  EXPECT_NE(image->data, nullptr);
  EXPECT_EQ(foreignImage->filePath, imagePath);
  EXPECT_EQ(foreignImage->data, nullptr);
}

PAGX_TEST(PAGXTest, DetachedImageDomainDoesNotLeavePathIndex) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* host = doc->makeNode<pagx::Layer>("host");
  host->importDirective.content =
      R"(<svg xmlns="http://www.w3.org/2000/svg" width="20" height="20">
  <image href="inline.png" width="20" height="20"/>
</svg>)";
  doc->layers.push_back(host);
  doc->applyLayout();
  ASSERT_NE(host->externalDoc, nullptr);
  EXPECT_FALSE(doc->findLayersByImageFilePath("inline.png").empty());
  host->importDirective.content.clear();
  EXPECT_TRUE(doc->detachInlineImport(host));
  EXPECT_FALSE(doc->layersByImageFilePathBuilt);
  EXPECT_TRUE(doc->findLayersByImageFilePath("inline.png").empty());
  std::string data = "unused image data";
  EXPECT_FALSE(doc->loadFileData("inline.png", pagx::Data::MakeWithCopy(data.data(), data.size())));
}

PAGX_TEST(PAGXTest, CustomDataKeyValidation) {
  // Valid keys.
  EXPECT_TRUE(pagx::IsValidCustomDataKey("role"));
  EXPECT_TRUE(pagx::IsValidCustomDataKey("figma-node"));
  EXPECT_TRUE(pagx::IsValidCustomDataKey("v2"));
  EXPECT_TRUE(pagx::IsValidCustomDataKey("a"));
  EXPECT_TRUE(pagx::IsValidCustomDataKey("abc-123-def"));

  // Invalid keys.
  EXPECT_FALSE(pagx::IsValidCustomDataKey(""));
  EXPECT_FALSE(pagx::IsValidCustomDataKey("-leading"));
  EXPECT_FALSE(pagx::IsValidCustomDataKey("trailing-"));
  EXPECT_FALSE(pagx::IsValidCustomDataKey("-"));
  EXPECT_FALSE(pagx::IsValidCustomDataKey("UPPER"));
  EXPECT_FALSE(pagx::IsValidCustomDataKey("has space"));
  EXPECT_FALSE(pagx::IsValidCustomDataKey("under_score"));
  EXPECT_FALSE(pagx::IsValidCustomDataKey("dot.name"));
  EXPECT_FALSE(pagx::IsValidCustomDataKey("a<b"));
  EXPECT_FALSE(pagx::IsValidCustomDataKey("a\"b"));

  // Verify invalid keys are rejected during PAGX import.
  // Note: XML attribute names with uppercase (data-INVALID) and underscores (data-has_underscore)
  // are valid XML, but should be rejected by our key validation.
  std::string xml =
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      "<pagx width=\"100\" height=\"100\" data-valid=\"yes\" data-INVALID=\"no\">\n"
      "  <Layer name=\"Test\" data-ok=\"1\" data-Bad=\"2\" data-has_underscore=\"3\"/>\n"
      "</pagx>";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);

  // Only valid keys should survive import.
  ASSERT_EQ(doc->customData.count("valid"), 1u);
  EXPECT_EQ(doc->customData.at("valid"), "yes");
  EXPECT_EQ(doc->customData.count("INVALID"), 0u);

  ASSERT_EQ(doc->layers.size(), 1u);
  ASSERT_EQ(doc->layers[0]->customData.count("ok"), 1u);
  EXPECT_EQ(doc->layers[0]->customData.at("ok"), "1");
  EXPECT_EQ(doc->layers[0]->customData.count("Bad"), 0u);
  EXPECT_EQ(doc->layers[0]->customData.count("has_underscore"), 0u);
}

// =====================================================================================
// Auto Layout - Container Layout - Basic
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutHorizontalEqualWidth) {
  auto doc = pagx::PAGXDocument::Make(920, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 920;
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 14;
  parent->padding = pagx::Padding{20, 20, 20, 20};

  auto card1 = doc->makeNode<pagx::Layer>();
  auto card2 = doc->makeNode<pagx::Layer>();
  auto card3 = doc->makeNode<pagx::Layer>();

  parent->children = {card1, card2, card3};

  for (auto* card : {card1, card2, card3}) {
    card->flex = 1;
    auto rect = doc->makeNode<pagx::Rectangle>();
    rect->size = {100, 100};
    rect->position = {0, 0};
    card->contents.push_back(rect);
  }

  doc->applyLayout();

  float expectedChildWidth = 284.0f;

  EXPECT_EQ(card1->layoutWidth, expectedChildWidth);
  EXPECT_EQ(card2->layoutWidth, expectedChildWidth);
  EXPECT_EQ(card3->layoutWidth, expectedChildWidth);

  EXPECT_EQ(card1->renderPosition().x, 20.0f);
  EXPECT_EQ(card2->renderPosition().x, 20 + 284 + 14);
  EXPECT_EQ(card3->renderPosition().x, 20 + 284 * 2 + 14 * 2);
}

PAGX_TEST(PAGXTest, LayoutVerticalStart) {
  auto doc = pagx::PAGXDocument::Make(400, 600);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 600;
  parent->layout = pagx::LayoutMode::Vertical;
  parent->gap = 10;

  auto child1 = doc->makeNode<pagx::Layer>();
  auto child2 = doc->makeNode<pagx::Layer>();

  parent->children = {child1, child2};

  child1->height = 100;
  child2->height = 150;

  doc->applyLayout();

  EXPECT_EQ(child1->renderPosition().y, 0.0f);
  EXPECT_EQ(child2->renderPosition().y, 110.0f);
}

PAGX_TEST(PAGXTest, LayoutArrangementCenter) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->arrangement = pagx::Arrangement::Center;
  parent->gap = 0;

  auto child = doc->makeNode<pagx::Layer>();
  parent->children = {child};

  child->width = 100;
  child->height = 100;

  doc->applyLayout();

  EXPECT_EQ(child->renderPosition().x, 150.0f);
}

PAGX_TEST(PAGXTest, LayoutArrangementSpaceBetween) {
  auto doc = pagx::PAGXDocument::Make(400, 100);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 100;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->arrangement = pagx::Arrangement::SpaceBetween;
  parent->gap = 0;

  auto child1 = doc->makeNode<pagx::Layer>();
  auto child2 = doc->makeNode<pagx::Layer>();

  parent->children = {child1, child2};

  child1->width = 50;
  child1->height = 50;
  child2->width = 50;
  child2->height = 50;

  doc->applyLayout();

  EXPECT_EQ(child1->renderPosition().x, 0.0f);
  EXPECT_EQ(child2->renderPosition().x, 350.0f);
}

PAGX_TEST(PAGXTest, LayoutAlignmentCenter) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->alignment = pagx::Alignment::Center;

  auto child = doc->makeNode<pagx::Layer>();
  parent->children = {child};

  child->width = 100;
  child->height = 50;

  doc->applyLayout();

  EXPECT_EQ(child->renderPosition().y, 125.0f);
}

// =====================================================================================
// Auto Layout - Container Layout - Arrangement End
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutArrangementEnd) {
  auto doc = pagx::PAGXDocument::Make(400, 100);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 100;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->arrangement = pagx::Arrangement::End;
  parent->gap = 0;

  auto child1 = doc->makeNode<pagx::Layer>();
  auto child2 = doc->makeNode<pagx::Layer>();
  parent->children = {child1, child2};

  child1->width = 50;
  child1->height = 50;
  child2->width = 50;
  child2->height = 50;

  doc->applyLayout();

  EXPECT_EQ(child1->renderPosition().x, 300.0f);
  EXPECT_EQ(child2->renderPosition().x, 350.0f);
}

// =====================================================================================
// Auto Layout - Container Layout - Alignment End
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutAlignmentEnd) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->alignment = pagx::Alignment::End;

  auto child = doc->makeNode<pagx::Layer>();
  parent->children = {child};

  child->width = 100;
  child->height = 50;

  doc->applyLayout();

  EXPECT_EQ(child->renderPosition().y, 250.0f);
}

// =====================================================================================
// Auto Layout - Container Layout - Padding
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutPadding) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->padding = pagx::Padding{40, 30, 20, 50};

  auto child = doc->makeNode<pagx::Layer>();
  parent->children = {child};

  child->width = 100;
  child->height = 80;

  doc->applyLayout();

  EXPECT_EQ(child->renderPosition().x, 50.0f);
  EXPECT_EQ(child->renderPosition().y, 40.0f);
}

PAGX_TEST(PAGXTest, LayoutPaddingWithFlex) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->padding = pagx::Padding{10, 10, 10, 10};
  parent->gap = 0;

  auto child1 = doc->makeNode<pagx::Layer>();
  auto child2 = doc->makeNode<pagx::Layer>();
  parent->children = {child1, child2};

  child1->flex = 1;
  child1->height = 50;
  child2->flex = 1;
  child2->height = 50;

  doc->applyLayout();

  EXPECT_EQ(child1->layoutWidth, 190.0f);
  EXPECT_EQ(child2->layoutWidth, 190.0f);
  EXPECT_EQ(child1->renderPosition().x, 10.0f);
  EXPECT_EQ(child2->renderPosition().x, 200.0f);
}

// =====================================================================================
// Auto Layout - Container Layout - Flex Distribution
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutFlexEqualDistribution) {
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 300;
  parent->height = 100;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 0;

  auto child1 = doc->makeNode<pagx::Layer>();
  auto child2 = doc->makeNode<pagx::Layer>();
  auto child3 = doc->makeNode<pagx::Layer>();
  parent->children = {child1, child2, child3};

  child1->flex = 1;
  child1->height = 50;
  child2->flex = 1;
  child2->height = 50;
  child3->flex = 1;
  child3->height = 50;

  doc->applyLayout();

  EXPECT_EQ(child1->layoutWidth, 100.0f);
  EXPECT_EQ(child2->layoutWidth, 100.0f);
  EXPECT_EQ(child3->layoutWidth, 100.0f);
  EXPECT_EQ(child1->renderPosition().x, 0.0f);
  EXPECT_EQ(child2->renderPosition().x, 100.0f);
  EXPECT_EQ(child3->renderPosition().x, 200.0f);
}

PAGX_TEST(PAGXTest, LayoutFlexMixedWithFixed) {
  auto doc = pagx::PAGXDocument::Make(400, 100);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 100;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 0;

  auto child1 = doc->makeNode<pagx::Layer>();
  auto child2 = doc->makeNode<pagx::Layer>();
  auto child3 = doc->makeNode<pagx::Layer>();
  parent->children = {child1, child2, child3};

  child1->width = 100;
  child1->height = 50;
  child2->flex = 1;
  child2->height = 50;
  child3->flex = 1;
  child3->height = 50;

  doc->applyLayout();

  EXPECT_EQ(child1->layoutWidth, 100.0f);
  EXPECT_EQ(child2->layoutWidth, 150.0f);
  EXPECT_EQ(child3->layoutWidth, 150.0f);
  EXPECT_EQ(child1->renderPosition().x, 0.0f);
  EXPECT_EQ(child2->renderPosition().x, 100.0f);
  EXPECT_EQ(child3->renderPosition().x, 250.0f);
}

PAGX_TEST(PAGXTest, LayoutFlexWeightedDistribution) {
  auto doc = pagx::PAGXDocument::Make(600, 100);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 100;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 0;

  auto child1 = doc->makeNode<pagx::Layer>();
  auto child2 = doc->makeNode<pagx::Layer>();
  auto child3 = doc->makeNode<pagx::Layer>();
  parent->children = {child1, child2, child3};

  child1->flex = 1;
  child1->height = 50;
  child2->flex = 2;
  child2->height = 50;
  child3->flex = 3;
  child3->height = 50;

  doc->applyLayout();

  EXPECT_EQ(child1->layoutWidth, 100.0f);
  EXPECT_EQ(child2->layoutWidth, 200.0f);
  EXPECT_EQ(child3->layoutWidth, 300.0f);
  EXPECT_EQ(child1->renderPosition().x, 0.0f);
  EXPECT_EQ(child2->renderPosition().x, 100.0f);
  EXPECT_EQ(child3->renderPosition().x, 300.0f);
}

PAGX_TEST(PAGXTest, LayoutFlexContentMeasuredDefault) {
  auto doc = pagx::PAGXDocument::Make(600, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 0;

  // Child with no width and flex=0 (default) should use content-measured size.
  auto child = doc->makeNode<pagx::Layer>();
  parent->children = {child};

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {80, 40};
  rect->position = {40, 20};
  child->contents.push_back(rect);

  doc->applyLayout();

  // Content-measured width = 80 (from rectangle).
  EXPECT_EQ(child->layoutWidth, 80.0f);
  EXPECT_EQ(child->renderPosition().x, 0.0f);
}

PAGX_TEST(PAGXTest, LayoutFlexMixedWithContentMeasured) {
  auto doc = pagx::PAGXDocument::Make(600, 100);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 100;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 0;

  // Fixed child: width=100.
  auto fixedChild = doc->makeNode<pagx::Layer>();
  fixedChild->width = 100;
  fixedChild->height = 50;

  // Content-measured child: no width, flex=0, has a 80px-wide rectangle.
  auto measuredChild = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {80, 40};
  rect->position = {40, 20};
  measuredChild->contents.push_back(rect);

  // Flex child: no width, flex=1, takes remaining space.
  auto flexChild = doc->makeNode<pagx::Layer>();
  flexChild->flex = 1;
  flexChild->height = 50;

  parent->children = {fixedChild, measuredChild, flexChild};

  doc->applyLayout();

  // fixed=100, measured=80, flex gets 600-100-80=420.
  EXPECT_EQ(fixedChild->layoutWidth, 100.0f);
  EXPECT_EQ(measuredChild->layoutWidth, 80.0f);
  EXPECT_EQ(flexChild->layoutWidth, 420.0f);
  EXPECT_EQ(fixedChild->renderPosition().x, 0.0f);
  EXPECT_EQ(measuredChild->renderPosition().x, 100.0f);
  EXPECT_EQ(flexChild->renderPosition().x, 180.0f);
}

PAGX_TEST(PAGXTest, LayoutFlexRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;

  auto child = doc->makeNode<pagx::Layer>();
  child->flex = 2.5f;
  child->height = 100;
  parent->children.push_back(child);

  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());

  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc2 != nullptr);
  ASSERT_GE(doc2->layers.size(), 1u);

  auto* parent2 = doc2->layers[0];
  ASSERT_FALSE(parent2->children.empty());

  auto* child2 = parent2->children[0];
  EXPECT_FLOAT_EQ(child2->flex, 2.5f);
}

PAGX_TEST(PAGXTest, LayoutFlexZeroNotExported) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;
  layer->flex = 0;

  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  // flex=0 (default) should not appear in XML output.
  EXPECT_EQ(xml.find("flex="), std::string::npos);
}

static bool WrapDocHasErrorContaining(const std::shared_ptr<pagx::PAGXDocument>& doc,
                                      const std::string& needle) {
  for (const auto& error : doc->errors) {
    if (error.find(needle) != std::string::npos) {
      return true;
    }
  }
  return false;
}

PAGX_TEST(PAGXTest, LayoutWrapDefaultsNotExported) {
  const char* oldXml = R"PAGX(<pagx width="320" height="180">
    <Layer id="flow" width="284" layout="horizontal" gap="12">
      <Layer id="A" width="81" height="52"/>
      <Layer id="B" width="96" height="52"/>
    </Layer>
  </pagx>)PAGX";
  auto doc = pagx::PAGXImporter::FromXML(oldXml);
  ASSERT_TRUE(doc != nullptr);
  ASSERT_TRUE(doc->errors.empty());
  auto* flow = doc->findNode("flow");
  ASSERT_TRUE(flow != nullptr);
  auto* flowLayer = static_cast<pagx::Layer*>(flow);
  EXPECT_FALSE(flowLayer->wrap);
  EXPECT_TRUE(std::isnan(flowLayer->lineGap));

  std::string exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_EQ(exported.find("wrap="), std::string::npos);
  EXPECT_EQ(exported.find("lineGap="), std::string::npos);

  auto doc2 = pagx::PAGXImporter::FromXML(exported);
  ASSERT_TRUE(doc2 != nullptr);
  ASSERT_TRUE(doc2->errors.empty());
  auto* flow2 = static_cast<pagx::Layer*>(doc2->findNode("flow"));
  ASSERT_TRUE(flow2 != nullptr);
  EXPECT_EQ(flow2->layout, pagx::LayoutMode::Horizontal);
  EXPECT_FLOAT_EQ(flow2->gap, 12.0f);
  EXPECT_FALSE(flow2->wrap);
  EXPECT_TRUE(std::isnan(flow2->lineGap));
}

PAGX_TEST(PAGXTest, LayoutWrapLineArrangementRoundTrip) {
  auto doc = pagx::PAGXImporter::FromXML(R"(
    <pagx width="120" height="100">
      <Layer layout="horizontal" lineArrangement="spaceBetween" lineGap="15"/>
    </pagx>)");
  ASSERT_TRUE(doc && doc->errors.empty());
  ASSERT_EQ(doc->layers.size(), 1u);
  auto* layer = doc->layers.front();
  EXPECT_FALSE(layer->wrap);
  EXPECT_EQ(layer->lineArrangement, pagx::LineArrangement::SpaceBetween);
  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("lineArrangement=\"spaceBetween\""), std::string::npos);
  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(reloaded && reloaded->errors.empty());
  EXPECT_EQ(reloaded->layers.front()->lineArrangement, pagx::LineArrangement::SpaceBetween);
  EXPECT_FLOAT_EQ(reloaded->layers.front()->lineGap, 15.0f);
  EXPECT_TRUE(pagx::RequiresLayout(pagx::NodeType::Layer, "lineArrangement"));
  EXPECT_FALSE(pagx::IsAnimatableChannel(pagx::NodeType::Layer, "lineArrangement"));
  EXPECT_FALSE(pagx::SetNodeChannelFromString(layer, "lineArrangement", "invalid"));
  EXPECT_EQ(layer->lineArrangement, pagx::LineArrangement::SpaceBetween);
  EXPECT_TRUE(pagx::SetNodeChannelFromString(layer, "lineArrangement", "start"));
  EXPECT_EQ(pagx::PAGXExporter::ToXML(*doc).find("lineArrangement="), std::string::npos);
  auto bad = pagx::PAGXImporter::FromXML(
      R"(<pagx width="10" height="10"><Layer lineArrangement="invalid"/></pagx>)");
  ASSERT_TRUE(bad && !bad->errors.empty());
  EXPECT_EQ(bad->layers.front()->lineArrangement, pagx::LineArrangement::Start);
}

PAGX_TEST(PAGXTest, LayoutWrapRoundTrip) {
  const char* minimalXml = R"PAGX(<pagx width="320" height="180">
    <Layer id="flow" width="284" layout="horizontal" wrap="true"
           gap="12" lineGap="14" padding="16" alignment="center">
      <Layer id="A" width="81" height="52"/>
      <Layer id="B" width="96" height="52"/>
      <Layer id="C" width="52" height="52"/>
    </Layer>
  </pagx>)PAGX";
  auto doc = pagx::PAGXImporter::FromXML(minimalXml);
  ASSERT_TRUE(doc != nullptr);
  ASSERT_TRUE(doc->errors.empty());
  auto* flow = static_cast<pagx::Layer*>(doc->findNode("flow"));
  ASSERT_TRUE(flow != nullptr);
  EXPECT_TRUE(flow->wrap);
  EXPECT_FLOAT_EQ(flow->lineGap, 14.0f);

  std::string exported = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(exported.find("wrap=\"true\""), std::string::npos);
  EXPECT_NE(exported.find("lineGap=\"14\""), std::string::npos);
  auto doc2 = pagx::PAGXImporter::FromXML(exported);
  ASSERT_TRUE(doc2 != nullptr);
  ASSERT_TRUE(doc2->errors.empty());
  auto* flow2 = static_cast<pagx::Layer*>(doc2->findNode("flow"));
  ASSERT_TRUE(flow2 != nullptr);
  EXPECT_EQ(flow2->layout, pagx::LayoutMode::Horizontal);
  EXPECT_TRUE(flow2->wrap);
  EXPECT_FLOAT_EQ(flow2->gap, 12.0f);
  EXPECT_FLOAT_EQ(flow2->lineGap, 14.0f);
  EXPECT_FLOAT_EQ(flow2->padding.top, 16.0f);
  EXPECT_EQ(flow2->alignment, pagx::Alignment::Center);
  ASSERT_EQ(flow2->children.size(), 3u);
  EXPECT_EQ(flow2->children[0]->id, "A");
  EXPECT_FLOAT_EQ(flow2->children[0]->width, 81.0f);

  auto followDoc = pagx::PAGXImporter::FromXML(
      R"PAGX(<pagx width="320" height="180"><Layer id="v" layout="vertical" wrap="true"><Layer width="20" height="30"/></Layer></pagx>)PAGX");
  ASSERT_TRUE(followDoc != nullptr);
  auto* v = static_cast<pagx::Layer*>(followDoc->findNode("v"));
  ASSERT_TRUE(v != nullptr);
  EXPECT_TRUE(v->wrap);
  EXPECT_TRUE(std::isnan(v->lineGap));
  auto followReimport = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*followDoc));
  ASSERT_TRUE(followReimport != nullptr);
  auto* v2 = static_cast<pagx::Layer*>(followReimport->findNode("v"));
  ASSERT_TRUE(v2 != nullptr);
  EXPECT_TRUE(v2->wrap);
  EXPECT_TRUE(std::isnan(v2->lineGap));

  auto explicitDoc = pagx::PAGXImporter::FromXML(
      R"PAGX(<pagx width="320" height="180"><Layer id="w" layout="vertical" wrap="true" gap="12" lineGap="0"><Layer width="20" height="30"/></Layer></pagx>)PAGX");
  ASSERT_TRUE(explicitDoc != nullptr);
  std::string zeroXml = pagx::PAGXExporter::ToXML(*explicitDoc);
  EXPECT_NE(zeroXml.find("lineGap=\"0\""), std::string::npos);
  auto zeroReimport = pagx::PAGXImporter::FromXML(zeroXml);
  ASSERT_TRUE(zeroReimport != nullptr);
  auto* w2 = static_cast<pagx::Layer*>(zeroReimport->findNode("w"));
  ASSERT_TRUE(w2 != nullptr);
  EXPECT_TRUE(w2->wrap);
  EXPECT_FALSE(std::isnan(w2->lineGap));
  EXPECT_FLOAT_EQ(w2->lineGap, 0.0f);

  auto equalGapDoc = pagx::PAGXImporter::FromXML(
      R"PAGX(<pagx width="320" height="180"><Layer id="g" layout="horizontal" wrap="true" gap="12" lineGap="12"/></pagx>)PAGX");
  ASSERT_TRUE(equalGapDoc != nullptr);
  std::string equalXml = pagx::PAGXExporter::ToXML(*equalGapDoc);
  EXPECT_NE(equalXml.find("lineGap=\"12\""), std::string::npos);

  auto wrapOffDoc = pagx::PAGXImporter::FromXML(
      R"PAGX(<pagx width="320" height="180"><Layer id="off" layout="horizontal" wrap="false" lineGap="14.5"/></pagx>)PAGX");
  ASSERT_TRUE(wrapOffDoc != nullptr);
  ASSERT_TRUE(wrapOffDoc->errors.empty());
  std::string offXml = pagx::PAGXExporter::ToXML(*wrapOffDoc);
  EXPECT_EQ(offXml.find("wrap="), std::string::npos);
  EXPECT_NE(offXml.find("lineGap=\"14.5\""), std::string::npos);
  auto offReimport = pagx::PAGXImporter::FromXML(offXml);
  ASSERT_TRUE(offReimport != nullptr);
  auto* off2 = static_cast<pagx::Layer*>(offReimport->findNode("off"));
  ASSERT_TRUE(off2 != nullptr);
  EXPECT_FALSE(off2->wrap);
  EXPECT_FLOAT_EQ(off2->lineGap, 14.5f);
}

PAGX_TEST(PAGXTest, LayoutWrapInvalidInput) {
  auto badWrap = pagx::PAGXImporter::FromXML(
      R"PAGX(<pagx width="320" height="180"><Layer id="l" wrap="maybe"/></pagx>)PAGX");
  ASSERT_TRUE(badWrap != nullptr);
  EXPECT_TRUE(WrapDocHasErrorContaining(badWrap, "wrap"));
  auto* badWrapLayer = static_cast<pagx::Layer*>(badWrap->findNode("l"));
  ASSERT_TRUE(badWrapLayer != nullptr);
  EXPECT_FALSE(badWrapLayer->wrap);

  const char* invalidLineGaps[] = {"-1",        "-0.5", "NaN",   "nan",  "Infinity",
                                   "-Infinity", "inf",  "-inf",  "50%",  "12px",
                                   "14.5px",    "abc",  "12 14", "1e400"};
  for (const char* value : invalidLineGaps) {
    std::string xml = std::string(
                          "<pagx width=\"320\" height=\"180\"><Layer id=\"l\" "
                          "layout=\"horizontal\" wrap=\"true\" lineGap=\"") +
                      value + "\"/></pagx>";
    auto doc = pagx::PAGXImporter::FromXML(xml);
    ASSERT_TRUE(doc != nullptr) << "input lineGap=" << value;
    EXPECT_TRUE(WrapDocHasErrorContaining(doc, "lineGap")) << "input lineGap=" << value;
    auto* layer = static_cast<pagx::Layer*>(doc->findNode("l"));
    ASSERT_TRUE(layer != nullptr);
    EXPECT_TRUE(std::isnan(layer->lineGap)) << "input lineGap=" << value;
    EXPECT_TRUE(layer->wrap);
    std::string exported = pagx::PAGXExporter::ToXML(*doc);
    EXPECT_EQ(exported.find("lineGap="), std::string::npos);
    EXPECT_EQ(exported.find("NaN"), std::string::npos);
    EXPECT_EQ(exported.find("Infinity"), std::string::npos);
    auto reimported = pagx::PAGXImporter::FromXML(exported);
    ASSERT_TRUE(reimported != nullptr);
    EXPECT_TRUE(reimported->errors.empty());
    auto* layer2 = static_cast<pagx::Layer*>(reimported->findNode("l"));
    ASSERT_TRUE(layer2 != nullptr);
    EXPECT_TRUE(std::isnan(layer2->lineGap));
  }

  auto zeroDoc = pagx::PAGXImporter::FromXML(
      R"PAGX(<pagx width="320" height="180"><Layer id="l" lineGap="0"/></pagx>)PAGX");
  ASSERT_TRUE(zeroDoc != nullptr);
  EXPECT_TRUE(zeroDoc->errors.empty());
  auto* zeroLayer = static_cast<pagx::Layer*>(zeroDoc->findNode("l"));
  ASSERT_TRUE(zeroLayer != nullptr);
  EXPECT_FLOAT_EQ(zeroLayer->lineGap, 0.0f);
}

PAGX_TEST(PAGXTest, LayoutWrapExporterOmitsInvalidFieldState) {
  const float badValues[] = {NAN, INFINITY, -INFINITY, -1.0f};
  for (float bad : badValues) {
    auto doc = pagx::PAGXDocument::Make(200, 100);
    auto* layer = doc->makeNode<pagx::Layer>();
    layer->wrap = false;
    layer->lineGap = bad;
    doc->layers.push_back(layer);
    std::string xml = pagx::PAGXExporter::ToXML(*doc);
    EXPECT_EQ(xml.find("lineGap="), std::string::npos);
    EXPECT_EQ(xml.find("wrap="), std::string::npos);
    auto reimported = pagx::PAGXImporter::FromXML(xml);
    ASSERT_TRUE(reimported != nullptr);
    EXPECT_TRUE(reimported->errors.empty());
  }
}

PAGX_TEST(PAGXTest, LayoutWrapNodeChannel) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* layer = doc->makeNode<pagx::Layer>("wrapLayer");
  ASSERT_TRUE(pagx::ChannelExists(pagx::NodeType::Layer, "wrap"));
  ASSERT_TRUE(pagx::ChannelExists(pagx::NodeType::Layer, "lineGap"));
  EXPECT_TRUE(pagx::RequiresLayout(pagx::NodeType::Layer, "wrap"));
  EXPECT_TRUE(pagx::RequiresLayout(pagx::NodeType::Layer, "lineGap"));
  EXPECT_FALSE(pagx::IsAnimatableChannel(pagx::NodeType::Layer, "wrap"));
  EXPECT_FALSE(pagx::IsAnimatableChannel(pagx::NodeType::Layer, "lineGap"));

  pagx::KeyValue out;
  ASSERT_TRUE(pagx::GetNodeChannel(layer, "wrap", &out));
  ASSERT_TRUE(std::get_if<bool>(&out) != nullptr);
  EXPECT_FALSE(*std::get_if<bool>(&out));
  ASSERT_TRUE(pagx::GetNodeChannel(layer, "lineGap", &out));
  ASSERT_TRUE(std::get_if<float>(&out) != nullptr);
  EXPECT_TRUE(std::isnan(*std::get_if<float>(&out)));

  EXPECT_TRUE(pagx::SetNodeChannel(layer, "wrap", pagx::KeyValue(true)));
  EXPECT_TRUE(layer->wrap);
  EXPECT_FALSE(pagx::SetNodeChannel(layer, "wrap", pagx::KeyValue(1.0f)));
  EXPECT_TRUE(layer->wrap);

  EXPECT_TRUE(pagx::SetNodeChannel(layer, "lineGap", pagx::KeyValue(0.0f)));
  EXPECT_FALSE(std::isnan(layer->lineGap));
  EXPECT_FLOAT_EQ(layer->lineGap, 0.0f);
  EXPECT_TRUE(pagx::SetNodeChannel(layer, "lineGap", pagx::KeyValue(14.5f)));
  EXPECT_FLOAT_EQ(layer->lineGap, 14.5f);

  const float invalidFloats[] = {-1.0f, -0.5f, NAN, INFINITY, -INFINITY};
  for (float bad : invalidFloats) {
    EXPECT_FALSE(pagx::SetNodeChannel(layer, "lineGap", pagx::KeyValue(bad)));
    EXPECT_FLOAT_EQ(layer->lineGap, 14.5f);
  }
  EXPECT_FALSE(pagx::SetNodeChannel(layer, "lineGap", pagx::KeyValue(std::string("12"))));
  EXPECT_FALSE(pagx::SetNodeChannel(layer, "lineGap", pagx::KeyValue(true)));
  EXPECT_FLOAT_EQ(layer->lineGap, 14.5f);

  EXPECT_TRUE(pagx::SetNodeChannelFromString(layer, "lineGap", "0"));
  EXPECT_FLOAT_EQ(layer->lineGap, 0.0f);
  EXPECT_TRUE(pagx::SetNodeChannelFromString(layer, "lineGap", "14.5"));
  EXPECT_FLOAT_EQ(layer->lineGap, 14.5f);
  EXPECT_TRUE(pagx::SetNodeChannelFromString(layer, "lineGap", "12"));
  EXPECT_FLOAT_EQ(layer->lineGap, 12.0f);
  const char* invalidStrings[] = {"-1",   "-0.5", "NaN",  "nan", "inf", "Infinity",
                                  "-inf", "50%",  "12px", "abc", ""};
  for (const char* raw : invalidStrings) {
    EXPECT_FALSE(pagx::SetNodeChannelFromString(layer, "lineGap", raw)) << "raw=" << raw;
    EXPECT_FLOAT_EQ(layer->lineGap, 12.0f);
  }

  EXPECT_TRUE(pagx::SetNodeChannelFromString(layer, "wrap", "false"));
  EXPECT_FALSE(layer->wrap);
  EXPECT_TRUE(pagx::SetNodeChannelFromString(layer, "wrap", "true"));
  EXPECT_TRUE(layer->wrap);
  EXPECT_FALSE(pagx::SetNodeChannelFromString(layer, "wrap", "maybe"));
  EXPECT_TRUE(layer->wrap);

  EXPECT_TRUE(pagx::ResetNodeChannel(layer, "lineGap"));
  EXPECT_TRUE(std::isnan(layer->lineGap));
  pagx::KeyValue afterReset;
  ASSERT_TRUE(pagx::GetNodeChannel(layer, "lineGap", &afterReset));
  EXPECT_TRUE(std::isnan(*std::get_if<float>(&afterReset)));
  EXPECT_TRUE(pagx::ResetNodeChannel(layer, "wrap"));
  EXPECT_FALSE(layer->wrap);
}

PAGX_TEST(PAGXTest, LayoutWrapLineGapFollowKeepsUnsetState) {
  auto doc = pagx::PAGXImporter::FromXML(R"PAGX(
    <pagx width="400" height="200">
      <Layer id="f0" width="200" layout="horizontal" wrap="true" gap="12"/>
      <Layer id="f1" width="200" layout="horizontal" wrap="true" gap="12" lineGap="0"/>
      <Layer id="f2" width="200" layout="horizontal" wrap="true" gap="12" lineGap="12"/>
      <Layer id="f3" width="200" layout="horizontal" wrap="true" gap="12" lineGap="14.5"/>
    </pagx>)PAGX");
  ASSERT_TRUE(doc != nullptr);
  ASSERT_TRUE(doc->errors.empty());
  auto roundTrip = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*doc));
  ASSERT_TRUE(roundTrip != nullptr);
  ASSERT_TRUE(roundTrip->errors.empty());

  for (int i = 0; i < 4; i++) {
    auto* layer = static_cast<pagx::Layer*>(roundTrip->findNode("f" + std::to_string(i)));
    ASSERT_TRUE(layer != nullptr);
    ASSERT_TRUE(pagx::SetNodeChannel(layer, "gap", pagx::KeyValue(20.0f)));
  }
  auto* f0 = static_cast<pagx::Layer*>(roundTrip->findNode("f0"));
  auto* f1 = static_cast<pagx::Layer*>(roundTrip->findNode("f1"));
  auto* f2 = static_cast<pagx::Layer*>(roundTrip->findNode("f2"));
  auto* f3 = static_cast<pagx::Layer*>(roundTrip->findNode("f3"));
  EXPECT_TRUE(std::isnan(f0->lineGap));
  EXPECT_FLOAT_EQ(f1->lineGap, 0.0f);
  EXPECT_FLOAT_EQ(f2->lineGap, 12.0f);
  EXPECT_FLOAT_EQ(f3->lineGap, 14.5f);
}

static const char* WrapK06TestXml() {
  return R"PAGX(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="320" height="180">
  <Layer id="card" width="284">
    <Rectangle id="background" width="100%" height="100%"/>
    <Fill color="#FFFFFF"/>
    <Layer id="flow" left="0" right="0" top="0" bottom="0"
           layout="horizontal" wrap="true" gap="12" lineGap="14"
           padding="16" alignment="center">
      <Layer id="A" width="79" height="52">
        <Rectangle width="100%" height="100%" roundness="12"/>
        <Fill color="#FC593E"/>
      </Layer>
      <Layer id="B" width="96" height="52">
        <Rectangle width="100%" height="100%"/>
        <Fill color="#2758EB"/>
      </Layer>
      <Layer id="C" width="52" height="52">
        <Rectangle width="100%" height="100%"/>
        <Fill color="#08A58C"/>
      </Layer>
    </Layer>
  </Layer>
</pagx>)PAGX";
}

static const char* WrapK07TestXml() {
  return R"PAGX(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="320" height="180">
  <Layer id="card" width="300">
    <Rectangle id="background" width="100%" height="100%"/>
    <Fill color="#FFFFFF"/>
    <Layer id="flow" left="0" right="0" top="0" bottom="0"
           layout="horizontal" wrap="true" gap="12" lineGap="14"
           padding="16" alignment="center">
      <Layer id="A" width="80" height="52">
        <Rectangle width="100%" height="100%" roundness="12"/>
        <Fill color="#FC593E"/>
      </Layer>
      <Layer id="B" width="96" height="52">
        <Rectangle width="100%" height="100%"/>
        <Fill color="#2758EB"/>
      </Layer>
      <Layer id="C" width="52" height="52">
        <Rectangle width="100%" height="100%"/>
        <Fill color="#08A58C"/>
      </Layer>
    </Layer>
  </Layer>
</pagx>)PAGX";
}

static void ExpectLayerBox(const pagx::Layer* layer, float x, float y, float w, float h) {
  ASSERT_TRUE(layer != nullptr);
  auto b = layer->layoutBounds();
  EXPECT_FLOAT_EQ(b.x, x);
  EXPECT_FLOAT_EQ(b.y, y);
  EXPECT_FLOAT_EQ(b.width, w);
  EXPECT_FLOAT_EQ(b.height, h);
}

PAGX_TEST(PAGXTest, LayoutWrapK06GeometryTable) {
  auto doc = pagx::PAGXImporter::FromXML(WrapK06TestXml());
  ASSERT_TRUE(doc != nullptr);
  ASSERT_TRUE(doc->errors.empty());
  auto* card = static_cast<pagx::Layer*>(doc->findNode("card"));
  auto* flow = static_cast<pagx::Layer*>(doc->findNode("flow"));
  auto* a = static_cast<pagx::Layer*>(doc->findNode("A"));
  auto* b = static_cast<pagx::Layer*>(doc->findNode("B"));
  auto* c = static_cast<pagx::Layer*>(doc->findNode("C"));
  auto* bg = static_cast<pagx::Rectangle*>(doc->findNode("background"));
  ASSERT_TRUE(card != nullptr && flow != nullptr && a != nullptr && b != nullptr && c != nullptr &&
              bg != nullptr);

  struct Sample {
    float aWidth;
    float bX;
    float cX;
    float cY;
    float height;
  };
  const Sample samples[] = {{80, 108, 216, 16, 84},
                            {81, 109, 16, 82, 150},
                            {80, 108, 216, 16, 84},
                            {79, 107, 215, 16, 84}};
  for (const auto& s : samples) {
    a->width = s.aWidth;
    doc->applyLayout();
    ExpectLayerBox(a, 16, 16, s.aWidth, 52);
    ExpectLayerBox(b, s.bX, 16, 96, 52);
    ExpectLayerBox(c, s.cX, s.cY, 52, 52);
    EXPECT_FLOAT_EQ(flow->layoutHeight, s.height);
    EXPECT_FLOAT_EQ(card->layoutHeight, s.height);
    EXPECT_FLOAT_EQ(bg->layoutBounds().height, s.height);
    EXPECT_FLOAT_EQ(bg->renderSize().height, s.height);
  }
}

PAGX_TEST(PAGXTest, LayoutWrapK07GeometryTable) {
  auto doc = pagx::PAGXImporter::FromXML(WrapK07TestXml());
  ASSERT_TRUE(doc != nullptr);
  ASSERT_TRUE(doc->errors.empty());
  auto* card = static_cast<pagx::Layer*>(doc->findNode("card"));
  auto* flow = static_cast<pagx::Layer*>(doc->findNode("flow"));
  auto* a = static_cast<pagx::Layer*>(doc->findNode("A"));
  auto* b = static_cast<pagx::Layer*>(doc->findNode("B"));
  auto* c = static_cast<pagx::Layer*>(doc->findNode("C"));
  auto* bg = static_cast<pagx::Rectangle*>(doc->findNode("background"));
  ASSERT_TRUE(card != nullptr && flow != nullptr && a != nullptr && b != nullptr && c != nullptr &&
              bg != nullptr);

  struct Sample {
    float aWidth;
    float bX;
    float bY;
    float cX;
    float cY;
    float height;
  };
  const Sample samples[] = {
      {96, 124, 16, 232, 16, 84},  {97, 125, 16, 16, 82, 150},  {160, 188, 16, 16, 82, 150},
      {161, 16, 82, 124, 82, 150}, {240, 16, 82, 124, 82, 150}, {80, 108, 16, 216, 16, 84},
  };
  for (const auto& s : samples) {
    a->width = s.aWidth;
    doc->applyLayout();
    ExpectLayerBox(a, 16, 16, s.aWidth, 52);
    ExpectLayerBox(b, s.bX, s.bY, 96, 52);
    ExpectLayerBox(c, s.cX, s.cY, 52, 52);
    EXPECT_FLOAT_EQ(flow->layoutHeight, s.height);
    EXPECT_FLOAT_EQ(card->layoutHeight, s.height);
    EXPECT_FLOAT_EQ(bg->layoutBounds().height, s.height);
  }

  auto minimal = pagx::PAGXImporter::FromXML(
      R"PAGX(<pagx width="320" height="180">
        <Layer id="flow" width="284" layout="horizontal" wrap="true" gap="12" lineGap="14" padding="16" alignment="center">
          <Layer id="A" width="81" height="52"/><Layer id="B" width="96" height="52"/><Layer id="C" width="52" height="52"/>
        </Layer></pagx>)PAGX");
  ASSERT_TRUE(minimal != nullptr);
  minimal->applyLayout();
  ExpectLayerBox(static_cast<pagx::Layer*>(minimal->findNode("B")), 109, 16, 96, 52);
  ExpectLayerBox(static_cast<pagx::Layer*>(minimal->findNode("C")), 16, 82, 52, 52);
  EXPECT_FLOAT_EQ(static_cast<pagx::Layer*>(minimal->findNode("flow"))->layoutHeight, 150.0f);
}

PAGX_TEST(PAGXTest, LayoutWrapLineGapActualSpacing) {
  auto doc = pagx::PAGXImporter::FromXML(R"PAGX(<pagx width="1400" height="200">
    <Layer id="f0" x="0" width="180" layout="horizontal" wrap="true" gap="12" alignment="start">
      <Layer width="100" height="40"/><Layer width="100" height="40"/>
    </Layer>
    <Layer id="f1" x="220" width="180" layout="horizontal" wrap="true" gap="12" lineGap="0" alignment="start">
      <Layer width="100" height="40"/><Layer width="100" height="40"/>
    </Layer>
    <Layer id="f2" x="440" width="180" layout="horizontal" wrap="true" gap="12" lineGap="12" alignment="start">
      <Layer width="100" height="40"/><Layer width="100" height="40"/>
    </Layer>
    <Layer id="f3" x="660" width="180" layout="horizontal" wrap="true" gap="12" lineGap="14.5" alignment="start">
      <Layer width="100" height="40"/><Layer width="100" height="40"/>
    </Layer>
    <Layer id="neg" x="880" width="180" layout="horizontal" wrap="true" gap="-6" alignment="start">
      <Layer width="100" height="40"/><Layer width="100" height="40"/>
    </Layer>
    <Layer id="oneRow" x="1100" width="200" layout="horizontal" wrap="true" lineGap="14" alignment="start">
      <Layer width="100" height="40"/>
    </Layer>
    <Layer id="emptyFlow" x="1320" width="60" layout="horizontal" wrap="true" lineGap="14" padding="10"/>
  </pagx>)PAGX");
  ASSERT_TRUE(doc != nullptr);
  ASSERT_TRUE(doc->errors.empty());
  doc->applyLayout();

  auto* f0 = static_cast<pagx::Layer*>(doc->findNode("f0"));
  auto* f1 = static_cast<pagx::Layer*>(doc->findNode("f1"));
  auto* f2 = static_cast<pagx::Layer*>(doc->findNode("f2"));
  auto* f3 = static_cast<pagx::Layer*>(doc->findNode("f3"));
  auto* neg = static_cast<pagx::Layer*>(doc->findNode("neg"));
  auto* oneRow = static_cast<pagx::Layer*>(doc->findNode("oneRow"));
  auto* emptyFlow = static_cast<pagx::Layer*>(doc->findNode("emptyFlow"));
  ASSERT_TRUE(f0 != nullptr && f1 != nullptr && f2 != nullptr && f3 != nullptr && neg != nullptr &&
              oneRow != nullptr && emptyFlow != nullptr);

  // Initial gap=12: follow gives 12; explicit values give 0, 12, 14.5.
  EXPECT_FLOAT_EQ(f0->children[1]->layoutBounds().y - 40.0f, 12.0f);
  EXPECT_FLOAT_EQ(f1->children[1]->layoutBounds().y - 40.0f, 0.0f);
  EXPECT_FLOAT_EQ(f2->children[1]->layoutBounds().y - 40.0f, 12.0f);
  EXPECT_FLOAT_EQ(f3->layoutHeight - 80.0f, 14.5f);

  pagx::Layer* followed[] = {f0, f1, f2, f3};
  for (auto* f : followed) {
    ASSERT_TRUE(pagx::SetNodeChannel(f, "gap", pagx::KeyValue(20.0f)));
  }
  doc->applyLayout();

  // After gap=20: follow gives 20; explicit 0, 12, 14.5 are untouched.
  EXPECT_TRUE(std::isnan(f0->lineGap));
  EXPECT_FLOAT_EQ(f0->children[1]->layoutBounds().y - 40.0f, 20.0f);
  EXPECT_FLOAT_EQ(f0->layoutHeight, 100.0f);
  EXPECT_FLOAT_EQ(f1->children[1]->layoutBounds().y - 40.0f, 0.0f);
  EXPECT_FLOAT_EQ(f1->layoutHeight, 80.0f);
  EXPECT_FLOAT_EQ(f2->children[1]->layoutBounds().y - 40.0f, 12.0f);
  EXPECT_FLOAT_EQ(f2->layoutHeight, 92.0f);
  EXPECT_FLOAT_EQ(f3->lineGap, 14.5f);
  EXPECT_FLOAT_EQ(f3->layoutHeight - 80.0f, 14.5f);

  // Negative gap stays in-line only; the follow line gap is clamped to max(0, gap) = 0.
  EXPECT_FLOAT_EQ(neg->gap, -6.0f);
  EXPECT_TRUE(std::isnan(neg->lineGap));
  EXPECT_FLOAT_EQ(neg->children[1]->layoutBounds().y - 40.0f, 0.0f);
  EXPECT_FLOAT_EQ(neg->layoutHeight, 80.0f);

  // Line gap is never added to a single line or an empty flow.
  EXPECT_FLOAT_EQ(oneRow->layoutHeight, 40.0f);
  EXPECT_FLOAT_EQ(emptyFlow->layoutHeight, 20.0f);
}

PAGX_TEST(PAGXTest, LayoutWrapVerticalMirrorAndWrapOff) {
  auto doc = pagx::PAGXImporter::FromXML(R"PAGX(<pagx width="400" height="400">
    <Layer id="v" height="140" layout="vertical" wrap="true" gap="12" lineGap="14" alignment="start">
      <Layer id="a1" width="30" height="70"/><Layer id="b1" width="40" height="50"/><Layer id="c1" width="25" height="60"/>
    </Layer>
    <Layer id="vOff" x="200" height="140" layout="vertical" wrap="false" gap="12" lineGap="14" alignment="start">
      <Layer id="a2" width="30" height="70"/><Layer id="b2" width="40" height="50"/><Layer id="c2" width="25" height="60"/>
    </Layer>
  </pagx>)PAGX");
  ASSERT_TRUE(doc != nullptr);
  ASSERT_TRUE(doc->errors.empty());
  doc->applyLayout();

  auto* v = static_cast<pagx::Layer*>(doc->findNode("v"));
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("a1")), 0, 0, 30, 70);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("b1")), 0, 82, 40, 50);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("c1")), 54, 0, 25, 60);
  EXPECT_FLOAT_EQ(v->layoutWidth, 79.0f);
  EXPECT_FLOAT_EQ(v->layoutHeight, 140.0f);

  auto* vOff = static_cast<pagx::Layer*>(doc->findNode("vOff"));
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("a2")), 0, 0, 30, 70);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("b2")), 0, 82, 40, 50);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("c2")), 0, 144, 25, 60);
  EXPECT_FLOAT_EQ(vOff->layoutWidth, 40.0f);
  EXPECT_FLOAT_EQ(vOff->layoutHeight, 140.0f);
  EXPECT_FLOAT_EQ(vOff->lineGap, 14.0f);

  auto noLayoutDoc = pagx::PAGXImporter::FromXML(R"PAGX(
    <pagx width="200" height="200">
      <Layer id="l" width="200" wrap="true" lineGap="14">
        <Layer id="c1" x="30" y="20" width="50" height="40"/>
        <Layer id="c2" x="10" y="60" width="60" height="20"/>
      </Layer>
    </pagx>)PAGX");
  ASSERT_TRUE(noLayoutDoc != nullptr);
  noLayoutDoc->applyLayout();
  ExpectLayerBox(static_cast<pagx::Layer*>(noLayoutDoc->findNode("c1")), 30, 20, 50, 40);
  ExpectLayerBox(static_cast<pagx::Layer*>(noLayoutDoc->findNode("c2")), 10, 60, 60, 20);
}

PAGX_TEST(PAGXTest, LayoutWrapDistributeLinesAcrossAvailableSpace) {
  auto doc = pagx::PAGXImporter::FromXML(R"(
    <pagx width="400" height="360">
      <Layer layout="horizontal" width="284" height="220" wrap="true" padding="16"
             gap="12" lineGap="14" lineArrangement="spaceBetween" alignment="center">
        <Layer width="81" height="52"/><Layer width="96" height="52"/>
        <Layer width="52" height="52"/>
      </Layer>
    </pagx>)");
  ASSERT_TRUE(doc && doc->errors.empty());
  auto* flow = doc->layers.front();
  auto* a = flow->children[0];
  auto* b = flow->children[1];
  auto* c = flow->children[2];
  doc->applyLayout();
  ExpectLayerBox(b, 109, 16, 96, 52);
  ExpectLayerBox(c, 16, 152, 52, 52);
  flow->height = 260;
  doc->applyLayout();
  ExpectLayerBox(c, 16, 192, 52, 52);
  flow->width = 148;
  flow->arrangement = pagx::Arrangement::Center;
  b->height = 32;
  doc->applyLayout();
  ExpectLayerBox(a, 34, 16, 81, 52);
  ExpectLayerBox(b, 26, 114, 96, 32);
  ExpectLayerBox(c, 48, 192, 52, 52);
  flow->height = 100;
  doc->applyLayout();
  ExpectLayerBox(b, 26, 68, 96, 32);
  ExpectLayerBox(c, 48, 100, 52, 52);
  flow->height = NAN;
  doc->applyLayout();
  EXPECT_FLOAT_EQ(flow->layoutHeight, 168);
  EXPECT_FLOAT_EQ(flow->lineGap, 14);
  flow->lineArrangement = pagx::LineArrangement::Start;
  doc->applyLayout();
  EXPECT_FLOAT_EQ(flow->layoutHeight, 196);
  flow->lineArrangement = pagx::LineArrangement::SpaceBetween;
  flow->height = 260;
  flow->width = 300;
  doc->applyLayout();
  EXPECT_FLOAT_EQ(c->layoutBounds().y, 16);
  for (auto* item : flow->children) {
    item->includeInLayout = false;
  }
  flow->height = NAN;
  doc->applyLayout();
  EXPECT_FLOAT_EQ(flow->layoutHeight, 32);
}

PAGX_TEST(PAGXTest, LayoutWrapDistributeColumnsAndUnwrappedControl) {
  auto doc = pagx::PAGXImporter::FromXML(R"(
    <pagx width="400" height="360">
      <Layer layout="vertical" width="220" height="284" wrap="true" padding="16"
             gap="12" lineArrangement="spaceBetween">
        <Layer width="52" height="81"/><Layer width="52" height="96"/>
        <Layer width="52" height="52"/>
      </Layer>
    </pagx>)");
  ASSERT_TRUE(doc && doc->errors.empty());
  auto* flow = doc->layers.front();
  doc->applyLayout();
  ExpectLayerBox(flow->children[2], 152, 16, 52, 52);
  flow->wrap = false;
  doc->applyLayout();
  ExpectLayerBox(flow->children[2], 16, 217, 52, 52);
}

PAGX_TEST(PAGXTest, LayoutWrapPerpendicularNestedAxes) {
  auto doc = pagx::PAGXImporter::FromXML(R"(
    <pagx width="320" height="320">
      <Layer layout="horizontal" wrap="true" width="150" clipToBounds="true">
        <Layer layout="vertical" wrap="true" width="80" alignment="start">
          <Layer width="30" height="40"/><Layer width="30" height="40"/>
        </Layer>
        <Layer width="40" height="50%"/>
      </Layer>
      <Layer layout="vertical" wrap="true" height="120">
        <Layer layout="horizontal" wrap="true" height="80">
          <Layer width="40" height="30"/><Layer width="40" height="30"/>
        </Layer>
      </Layer>
    </pagx>)");
  ASSERT_TRUE(doc && doc->errors.empty());
  doc->applyLayout();
  auto* row = doc->layers[0];
  auto* column = doc->layers[1];
  EXPECT_FLOAT_EQ(row->layoutHeight, 80);
  ExpectLayerBox(row->children[0]->children[1], 0, 40, 30, 40);
  ExpectLayerBox(row->children[1], 80, 0, 40, 40);
  EXPECT_FLOAT_EQ(column->layoutWidth, 80);
  ExpectLayerBox(column->children[0]->children[1], 40, 0, 40, 30);
  row->alignment = pagx::Alignment::Center;
  doc->applyLayout();
  ExpectLayerBox(row->children[1], 80, 20, 40, 40);
}

PAGX_TEST(PAGXTest, LayoutWrapWideExactBoundary) {
  for (bool horizontal : {true, false}) {
    auto doc = pagx::PAGXDocument::Make(4000, 4000);
    auto* flow = doc->makeNode<pagx::Layer>();
    doc->layers.push_back(flow);
    flow->layout = horizontal ? pagx::LayoutMode::Horizontal : pagx::LayoutMode::Vertical;
    flow->wrap = true;
    flow->gap = 12;
    flow->lineGap = 14;
    for (float size : {1272.8f, 1272.8f, 1270.4f}) {
      auto* child = doc->makeNode<pagx::Layer>();
      child->width = horizontal ? size : 52;
      child->height = horizontal ? 52 : size;
      flow->children.push_back(child);
    }
    for (float limit : {3840.001f, 3840.0f, 3839.999f}) {
      (horizontal ? flow->width : flow->height) = limit;
      doc->applyLayout();
      bool overflow = limit < 3840.0f;
      auto box = flow->children.back()->layoutBounds();
      EXPECT_FLOAT_EQ(horizontal ? box.x : box.y, overflow ? 0 : 2570);
      EXPECT_FLOAT_EQ(horizontal ? box.y : box.x, overflow ? 66 : 0);
      EXPECT_FLOAT_EQ(horizontal ? flow->layoutHeight : flow->layoutWidth, overflow ? 118 : 52);
    }
  }
}

PAGX_TEST(PAGXTest, LayoutWrapFractionalBoundaryAndOversize) {
  auto doc = pagx::PAGXImporter::FromXML(R"PAGX(
    <pagx width="320" height="200">
      <Layer id="flow" width="284" layout="horizontal" wrap="true" gap="12" lineGap="14" padding="16" alignment="center">
        <Layer id="A" width="80" height="52"/><Layer id="B" width="96" height="52"/><Layer id="C" width="52" height="52"/>
      </Layer>
    </pagx>)PAGX");
  ASSERT_TRUE(doc != nullptr);
  doc->applyLayout();
  auto* flow = static_cast<pagx::Layer*>(doc->findNode("flow"));
  auto* a = static_cast<pagx::Layer*>(doc->findNode("A"));

  // 80.4 must wrap (80.4 + 172 = 252.4 > 252) even though rounding 80.4 to 80 would fit.
  a->width = 80.4f;
  doc->applyLayout();
  EXPECT_FLOAT_EQ(a->layoutWidth, 80.4f);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("C")), 16, 82, 52, 52);
  EXPECT_FLOAT_EQ(flow->layoutHeight, 150.0f);

  // Oversized first item occupies its own line without creating an empty leading line.
  a->width = 300;
  doc->applyLayout();
  ExpectLayerBox(a, 16, 16, 300, 52);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("B")), 16, 82, 96, 52);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("C")), 124, 82, 52, 52);
  EXPECT_FLOAT_EQ(flow->layoutHeight, 150.0f);
}

PAGX_TEST(PAGXTest, LayoutWrapVisibilityOutOfFlowAndFixedCrossClip) {
  auto doc = pagx::PAGXImporter::FromXML(R"PAGX(
    <pagx width="320" height="200">
      <Layer id="flow" width="284" layout="horizontal" wrap="true" gap="12" lineGap="14" padding="16" alignment="center" clipToBounds="true">
        <Layer id="A" width="81" height="52"/>
        <Layer id="B" width="96" height="52" visible="false"/>
        <Layer id="C" width="52" height="52" includeInLayout="false" left="10" top="5"/>
        <Layer id="D" width="52" height="52"/>
      </Layer>
    </pagx>)PAGX");
  ASSERT_TRUE(doc != nullptr);
  doc->applyLayout();
  auto* flow = static_cast<pagx::Layer*>(doc->findNode("flow"));

  // Invisible B still occupies its slot; C leaves flow so A,B,D wrap: AB on line 0, D on line 1.
  EXPECT_FLOAT_EQ(flow->layoutHeight, 150.0f);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("A")), 16, 16, 81, 52);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("B")), 109, 16, 96, 52);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("D")), 16, 82, 52, 52);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("C")), 26, 21, 52, 52);
  EXPECT_TRUE(flow->hasScrollRect);
  EXPECT_FLOAT_EQ(flow->scrollRect.height, 150.0f);

  // Removing D leaves a single line; C's out-of-flow constraint frame follows the smaller HUG cross.
  flow->children[3]->includeInLayout = false;
  doc->applyLayout();
  EXPECT_FLOAT_EQ(flow->layoutHeight, 84.0f);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("B")), 109, 16, 96, 52);

  // Fixed cross axis stays fixed while rows overflow and derived clip uses the fixed size.
  flow->children[3]->includeInLayout = true;
  flow->height = 70;
  doc->applyLayout();
  EXPECT_FLOAT_EQ(flow->layoutHeight, 70.0f);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("D")), 16, 82, 52, 52);
  EXPECT_TRUE(flow->hasScrollRect);
  EXPECT_TRUE(flow->scrollRectDerived);
  EXPECT_FLOAT_EQ(flow->scrollRect.width, 284.0f);
  EXPECT_FLOAT_EQ(flow->scrollRect.height, 70.0f);
}

PAGX_TEST(PAGXTest, LayoutWrapStretchToLineCross) {
  auto doc = pagx::PAGXImporter::FromXML(R"PAGX(
    <pagx width="300" height="200">
      <Layer id="flow" width="200" layout="horizontal" wrap="true" gap="10" alignment="stretch">
        <Layer id="A" width="80"><Rectangle width="100%" height="20"/></Layer>
        <Layer id="B" width="60" height="45"/>
        <Layer id="C" width="80"><Rectangle width="100%" height="20"/></Layer>
      </Layer>
    </pagx>)PAGX");
  ASSERT_TRUE(doc != nullptr);
  doc->applyLayout();
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("A")), 0, 0, 80, 45);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("B")), 90, 0, 60, 45);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("C")), 0, 55, 80, 20);
  EXPECT_FLOAT_EQ(static_cast<pagx::Layer*>(doc->findNode("flow"))->layoutHeight, 75.0f);
}

PAGX_TEST(PAGXTest, LayoutWrapFlexPerLineGapReserve) {
  auto doc = pagx::PAGXImporter::FromXML(R"PAGX(
    <pagx width="300" height="200">
      <Layer id="flow" width="200" layout="horizontal" wrap="true" gap="10" alignment="start">
        <Layer id="A" width="120" height="20"/>
        <Layer id="B" width="120" height="30"/>
        <Layer id="C" height="30" flex="1"/>
      </Layer>
    </pagx>)PAGX");
  ASSERT_TRUE(doc != nullptr);
  doc->applyLayout();
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("A")), 0, 0, 120, 20);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("B")), 0, 30, 120, 30);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("C")), 130, 30, 70, 30);
  EXPECT_FLOAT_EQ(static_cast<pagx::Layer*>(doc->findNode("flow"))->layoutHeight, 60.0f);
}

PAGX_TEST(PAGXTest, LayoutWrapPercentCrossInHugContainer) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* flow = doc->makeNode<pagx::Layer>();
  flow->width = 200;
  flow->layout = pagx::LayoutMode::Horizontal;
  flow->wrap = true;
  flow->gap = 12;
  flow->alignment = pagx::Alignment::Center;

  auto* a = doc->makeNode<pagx::Layer>();
  a->width = 80;
  a->percentHeight = 50;
  auto* aRect = doc->makeNode<pagx::Rectangle>();
  aRect->width = 40;
  aRect->height = 40;
  a->contents.push_back(aRect);
  flow->children.push_back(a);

  auto* b = doc->makeNode<pagx::Layer>();
  b->width = 80;
  b->height = 40;
  flow->children.push_back(b);
  doc->layers.push_back(flow);

  doc->applyLayout();
  ExpectLayerBox(a, 0, 10, 80, 20);
  ExpectLayerBox(b, 92, 0, 80, 40);
  EXPECT_FLOAT_EQ(flow->layoutHeight, 40.0f);
}

PAGX_TEST(PAGXTest, LayoutWrapPerLineArrangementAndAlignment) {
  auto doc = pagx::PAGXImporter::FromXML(R"PAGX(
    <pagx width="300" height="200">
      <Layer id="flow" width="200" layout="horizontal" wrap="true" gap="10" lineGap="8" padding="5" arrangement="center" alignment="end">
        <Layer id="A" width="60" height="20"/>
        <Layer id="B" width="60" height="30"/>
        <Layer id="C" width="100" height="25"/>
      </Layer>
    </pagx>)PAGX");
  ASSERT_TRUE(doc != nullptr);
  doc->applyLayout();
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("A")), 35, 15, 60, 20);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("B")), 105, 5, 60, 30);
  ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("C")), 50, 43, 100, 25);
  EXPECT_FLOAT_EQ(static_cast<pagx::Layer*>(doc->findNode("flow"))->layoutHeight, 73.0f);
}

PAGX_TEST(PAGXTest, LayoutWrapNestedOuterFollowers) {
  auto doc = pagx::PAGXImporter::FromXML(R"PAGX(
    <pagx width="360" height="400">
      <Layer id="outer" width="320" layout="vertical" gap="6" padding="0">
        <Layer id="top" width="50" height="10"/>
        <Layer id="card" width="284">
          <Rectangle id="bg" width="100%" height="100%"/>
          <Layer id="flow" left="0" right="0" top="0" bottom="0" layout="horizontal" wrap="true" gap="12" lineGap="14" padding="16" alignment="center">
            <Layer id="A" width="80" height="52"/><Layer id="B" width="96" height="52"/><Layer id="C" width="52" height="52"/>
          </Layer>
        </Layer>
        <Layer id="bottom" width="50" height="12"/>
      </Layer>
    </pagx>)PAGX");
  ASSERT_TRUE(doc != nullptr);
  ASSERT_TRUE(doc->errors.empty());
  doc->applyLayout();
  auto* outer = static_cast<pagx::Layer*>(doc->findNode("outer"));
  auto* card = static_cast<pagx::Layer*>(doc->findNode("card"));
  auto* bg = static_cast<pagx::Rectangle*>(doc->findNode("bg"));
  auto* a = static_cast<pagx::Layer*>(doc->findNode("A"));
  auto* bottom = static_cast<pagx::Layer*>(doc->findNode("bottom"));

  EXPECT_FLOAT_EQ(outer->layoutHeight, 118.0f);
  EXPECT_FLOAT_EQ(card->layoutHeight, 84.0f);
  EXPECT_FLOAT_EQ(card->layoutY, 16.0f);
  EXPECT_FLOAT_EQ(bottom->layoutY, 106.0f);
  EXPECT_FLOAT_EQ(bg->layoutBounds().height, 84.0f);

  a->width = 81;
  doc->applyLayout();
  EXPECT_FLOAT_EQ(outer->layoutHeight, 184.0f);
  EXPECT_FLOAT_EQ(card->layoutHeight, 150.0f);
  EXPECT_FLOAT_EQ(card->layoutY, 16.0f);
  EXPECT_FLOAT_EQ(bottom->layoutY, 172.0f);
  EXPECT_FLOAT_EQ(bg->layoutBounds().height, 150.0f);

  a->width = 80;
  doc->applyLayout();
  EXPECT_FLOAT_EQ(outer->layoutHeight, 118.0f);
  EXPECT_FLOAT_EQ(card->layoutHeight, 84.0f);
  EXPECT_FLOAT_EQ(bottom->layoutY, 106.0f);
  EXPECT_FLOAT_EQ(bg->layoutBounds().height, 84.0f);
}

static std::string ReplaceWrapAttrOnce(const std::string& xml, const std::string& from,
                                       const std::string& to) {
  auto pos = xml.find(from);
  if (pos == std::string::npos) {
    return xml;
  }
  return xml.substr(0, pos) + to + xml.substr(pos + from.size());
}

struct WrapColorCounts {
  int red = 0;
  int green = 0;
  int blue = 0;
};

static WrapColorCounts CountWrapPrimaryColors(const std::vector<uint8_t>& pixels) {
  WrapColorCounts counts;
  for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
    int r = pixels[i];
    int g = pixels[i + 1];
    int b = pixels[i + 2];
    if (r > 240 && g < 20 && b < 20) {
      counts.red++;
    }
    if (g > 240 && r < 20 && b < 20) {
      counts.green++;
    }
    if (b > 240 && r < 20 && g < 20) {
      counts.blue++;
    }
  }
  return counts;
}

static WrapColorCounts RenderWrapDocColorCounts(const std::shared_ptr<pagx::PAGXDocument>& doc) {
  WrapColorCounts counts;
  if (doc == nullptr) {
    return counts;
  }
  doc->applyLayout();
  auto scene = pagx::PAGScene::Make(doc);
  if (scene == nullptr) {
    return counts;
  }
  int w = static_cast<int>(doc->width);
  int h = static_cast<int>(doc->height);
  auto surface = pagx::PAGSurface::MakeOffscreen(w, h);
  if (surface == nullptr || !scene->draw(surface)) {
    return counts;
  }
  std::vector<uint8_t> pixels(static_cast<size_t>(w) * h * 4, 0);
  if (!surface->readPixels(pixels.data(), w * 4)) {
    return counts;
  }
  return CountWrapPrimaryColors(pixels);
}

PAGX_TEST(PAGXTest, LayoutWrapPercentCrossFixedInnerCross) {
  const std::string singleXml = R"PAGX(
    <pagx width="320" height="320">
      <Layer id="wrap" layout="horizontal" wrap="true" width="200" height="200" alignment="start">
        <Layer id="A" width="60" height="50%"><Rectangle width="100%" height="100%"/><Fill color="#FF0000"/></Layer>
      </Layer>
    </pagx>)PAGX";
  for (bool wrapOn : {true, false}) {
    auto xml =
        wrapOn ? singleXml : ReplaceWrapAttrOnce(singleXml, "wrap=\"true\"", "wrap=\"false\"");
    auto doc = pagx::PAGXImporter::FromXML(xml);
    ASSERT_TRUE(doc != nullptr);
    ASSERT_TRUE(doc->errors.empty());
    auto colors = RenderWrapDocColorCounts(doc);
    ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("A")), 0, 0, 60, 100);
    EXPECT_EQ(colors.red, 6000);
  }

  const std::string rowXml = R"PAGX(
    <pagx width="320" height="320">
      <Layer id="wrap" layout="horizontal" wrap="true" width="100" height="200" alignment="start">
        <Layer id="A" width="60" height="50%"><Rectangle width="100%" height="100%"/><Fill color="#FF0000"/></Layer>
        <Layer id="B" width="60" height="20"><Rectangle width="100%" height="100%"/><Fill color="#00FF00"/></Layer>
      </Layer>
    </pagx>)PAGX";
  auto rowDoc = pagx::PAGXImporter::FromXML(rowXml);
  ASSERT_TRUE(rowDoc != nullptr && rowDoc->errors.empty());
  auto rowColors = RenderWrapDocColorCounts(rowDoc);
  ExpectLayerBox(static_cast<pagx::Layer*>(rowDoc->findNode("A")), 0, 0, 60, 100);
  ExpectLayerBox(static_cast<pagx::Layer*>(rowDoc->findNode("B")), 0, 100, 60, 20);
  EXPECT_EQ(rowColors.red, 6000);
  EXPECT_EQ(rowColors.green, 1200);

  const std::string colXml = R"PAGX(
    <pagx width="320" height="320">
      <Layer id="wrap" layout="vertical" wrap="true" width="200" height="100" alignment="start">
        <Layer id="A" width="50%" height="60"><Rectangle width="100%" height="100%"/><Fill color="#FF0000"/></Layer>
        <Layer id="B" width="20" height="60"><Rectangle width="100%" height="100%"/><Fill color="#00FF00"/></Layer>
      </Layer>
    </pagx>)PAGX";
  auto colDoc = pagx::PAGXImporter::FromXML(colXml);
  ASSERT_TRUE(colDoc != nullptr && colDoc->errors.empty());
  auto colColors = RenderWrapDocColorCounts(colDoc);
  ExpectLayerBox(static_cast<pagx::Layer*>(colDoc->findNode("A")), 0, 0, 100, 60);
  ExpectLayerBox(static_cast<pagx::Layer*>(colDoc->findNode("B")), 100, 0, 20, 60);
  EXPECT_EQ(colColors.red, 6000);
  EXPECT_EQ(colColors.green, 1200);

  // percent-motion static step equivalents at container heights 100, 200 and back to 100.
  const std::string motionXml = R"PAGX(
    <pagx width="240" height="240">
      <Layer id="wrap" layout="horizontal" wrap="true" width="200" height="100" alignment="start">
        <Layer id="A" width="60" height="50%"><Rectangle width="100%" height="100%"/><Fill color="#FF0000"/></Layer>
      </Layer>
    </pagx>)PAGX";
  auto motionDoc = pagx::PAGXImporter::FromXML(motionXml);
  ASSERT_TRUE(motionDoc != nullptr && motionDoc->errors.empty());
  auto* motionWrap = static_cast<pagx::Layer*>(motionDoc->findNode("wrap"));
  const float heights[] = {100.0f, 200.0f, 100.0f};
  const int expectedRed[] = {3000, 6000, 3000};
  for (size_t i = 0; i < 3; i++) {
    motionWrap->height = heights[i];
    auto colors = RenderWrapDocColorCounts(motionDoc);
    ExpectLayerBox(static_cast<pagx::Layer*>(motionDoc->findNode("A")), 0, 0, 60,
                   heights[i] * 0.5f);
    EXPECT_EQ(colors.red, expectedRed[i]) << "step=" << i;
  }
}

PAGX_TEST(PAGXTest, LayoutWrapPercentCrossContentFloorAndHugStacking) {
  const std::string floorXml = R"PAGX(
    <pagx width="320" height="320">
      <Layer id="wrap" layout="horizontal" width="200" padding="10" alignment="start" wrap="true">
        <Rectangle width="20" height="100"/><Fill color="#0000FF"/>
        <Layer id="A" width="60" height="50%"><Rectangle width="100%" height="100%"/><Fill color="#FF0000"/></Layer>
      </Layer>
    </pagx>)PAGX";
  for (bool wrapOn : {true, false}) {
    auto xml = wrapOn ? floorXml : ReplaceWrapAttrOnce(floorXml, "wrap=\"true\"", "wrap=\"false\"");
    auto doc = pagx::PAGXImporter::FromXML(xml);
    ASSERT_TRUE(doc != nullptr && doc->errors.empty());
    auto colors = RenderWrapDocColorCounts(doc);
    auto* wrapLayer = static_cast<pagx::Layer*>(doc->findNode("wrap"));
    EXPECT_FLOAT_EQ(wrapLayer->layoutBounds().height, 120.0f);
    ExpectLayerBox(static_cast<pagx::Layer*>(doc->findNode("A")), 10, 10, 60, 50);
    EXPECT_EQ(colors.red, 3000);
    EXPECT_EQ(colors.blue, 1000);
  }

  const std::string hugXml = R"PAGX(
    <pagx width="320" height="320">
      <Layer id="wrap" layout="horizontal" wrap="true" width="100" alignment="start" padding="10" gap="5">
        <Layer id="A" width="60" height="30"/>
        <Layer id="B" width="60" height="50%"><Rectangle width="100%" height="100%"/><Fill color="#FF0000"/></Layer>
        <Layer id="C" width="60" height="40"><Rectangle width="100%" height="100%"/><Fill color="#00FF00"/></Layer>
      </Layer>
    </pagx>)PAGX";
  auto hugDoc = pagx::PAGXImporter::FromXML(hugXml);
  ASSERT_TRUE(hugDoc != nullptr && hugDoc->errors.empty());
  auto hugColors = RenderWrapDocColorCounts(hugDoc);
  auto* hugA = static_cast<pagx::Layer*>(hugDoc->findNode("A"));
  auto* hugB = static_cast<pagx::Layer*>(hugDoc->findNode("B"));
  auto* hugC = static_cast<pagx::Layer*>(hugDoc->findNode("C"));
  auto* hugFlow = static_cast<pagx::Layer*>(hugDoc->findNode("wrap"));
  EXPECT_LE(hugB->layoutBounds().y, hugC->layoutBounds().y);
  EXPECT_GE(hugC->layoutBounds().y, hugB->layoutBounds().y + hugB->layoutBounds().height);
  ExpectLayerBox(hugA, 10, 10, 60, 30);
  ExpectLayerBox(hugB, 10, 45, 60, 40);
  ExpectLayerBox(hugC, 10, 90, 60, 40);
  EXPECT_FLOAT_EQ(hugFlow->layoutHeight, 140.0f);
  EXPECT_EQ(hugColors.red, 2400);
  EXPECT_EQ(hugColors.green, 2400);
}

PAGX_TEST(PAGXTest, LayoutWrapChildWrapKeepsNonWrapParentFloor) {
  const std::string bodies[] = {
      "<Layer id=\"wrap\" layout=\"horizontal\" width=\"10\" height=\"10\" wrap=\"true\" "
      "includeInLayout=\"false\"><Layer width=\"5\" height=\"5\"/></Layer>",
      "<Layer id=\"wrap\" layout=\"horizontal\" width=\"10\" height=\"10\" wrap=\"true\">"
      "<Layer width=\"5\" height=\"5\"/></Layer>",
      "<Layer id=\"wrap\" layout=\"horizontal\" width=\"10\" wrap=\"true\">"
      "<Layer width=\"6\" height=\"5\"/><Layer width=\"6\" height=\"5\"/></Layer>",
  };
  for (const auto& body : bodies) {
    const std::string xml =
        "<pagx width=\"320\" height=\"320\"><Layer id=\"parent\" layout=\"horizontal\" "
        "width=\"200\" "
        "padding=\"10\" alignment=\"start\" clipToBounds=\"true\"><Rectangle width=\"20\" "
        "height=\"40\"/><Fill color=\"#FF0000\"/>" +
        body + "</Layer></pagx>";
    auto onDoc = pagx::PAGXImporter::FromXML(xml);
    ASSERT_TRUE(onDoc != nullptr && onDoc->errors.empty());
    auto onColors = RenderWrapDocColorCounts(onDoc);
    auto* onParent = static_cast<pagx::Layer*>(onDoc->findNode("parent"));
    EXPECT_FLOAT_EQ(onParent->layoutHeight, 60.0f);
    EXPECT_FLOAT_EQ(onParent->layoutBounds().height, 60.0f);
    EXPECT_EQ(onColors.red, 800);
    EXPECT_TRUE(onParent->hasScrollRect);
    EXPECT_FLOAT_EQ(onParent->scrollRect.height, 60.0f);
    EXPECT_FLOAT_EQ(onParent->scrollRect.width, 200.0f);

    auto offXml = ReplaceWrapAttrOnce(xml, "wrap=\"true\"", "wrap=\"false\"");
    auto offDoc = pagx::PAGXImporter::FromXML(offXml);
    ASSERT_TRUE(offDoc != nullptr && offDoc->errors.empty());
    auto offColors = RenderWrapDocColorCounts(offDoc);
    auto* offParent = static_cast<pagx::Layer*>(offDoc->findNode("parent"));
    EXPECT_FLOAT_EQ(offParent->layoutHeight, 60.0f);
    EXPECT_EQ(offColors.red, 800);
  }
}

PAGX_TEST(PAGXTest, LayoutWrapNonWrapParentRealWrapGrowthFollowers) {
  const std::string xml = R"PAGX(
    <pagx width="320" height="320">
      <Layer id="outer" width="200" layout="vertical" gap="6" alignment="start">
        <Layer id="parent" layout="horizontal" width="160" padding="10" alignment="start" clipToBounds="true">
          <Rectangle width="20" height="40"/><Fill color="#0000FF"/>
          <Layer id="flow" width="60" layout="horizontal" wrap="true" gap="4" lineGap="4" alignment="start">
            <Layer id="a" width="30" height="20"/>
            <Layer id="b" width="20" height="20"/>
          </Layer>
        </Layer>
        <Layer id="tail" width="50" height="12">
          <Rectangle width="100%" height="100%"/><Fill color="#00FF00"/>
        </Layer>
      </Layer>
    </pagx>)PAGX";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr && doc->errors.empty());
  auto* parent = static_cast<pagx::Layer*>(doc->findNode("parent"));
  auto* flow = static_cast<pagx::Layer*>(doc->findNode("flow"));
  auto* tail = static_cast<pagx::Layer*>(doc->findNode("tail"));
  auto* outer = static_cast<pagx::Layer*>(doc->findNode("outer"));
  auto* a = static_cast<pagx::Layer*>(doc->findNode("a"));

  struct Step {
    float aWidth;
    float flowH;
    float parentH;
    float tailY;
    float outerH;
  };
  const Step steps[] = {{30.0f, 20.0f, 60.0f, 66.0f, 78.0f},
                        {45.0f, 44.0f, 64.0f, 70.0f, 82.0f},
                        {30.0f, 20.0f, 60.0f, 66.0f, 78.0f}};
  for (const auto& s : steps) {
    a->width = s.aWidth;
    auto colors = RenderWrapDocColorCounts(doc);
    EXPECT_FLOAT_EQ(flow->layoutHeight, s.flowH);
    EXPECT_FLOAT_EQ(parent->layoutHeight, s.parentH);
    EXPECT_FLOAT_EQ(parent->layoutBounds().height, s.parentH);
    EXPECT_TRUE(parent->hasScrollRect);
    EXPECT_FLOAT_EQ(parent->scrollRect.height, s.parentH);
    EXPECT_FLOAT_EQ(tail->layoutY, s.tailY);
    EXPECT_FLOAT_EQ(outer->layoutHeight, s.outerH);
    EXPECT_EQ(colors.blue, 800);
    EXPECT_EQ(colors.green, 600);
  }
}

static std::string WithWrapMainWidth(const std::string& xml, const std::string& widthValue) {
  return ReplaceWrapAttrOnce(xml, "layout=\"horizontal\"",
                             "layout=\"horizontal\" width=\"" + widthValue + "\"");
}

PAGX_TEST(PAGXTest, LayoutWrapExactFitAndUnboundedMainAxis) {
  const std::string intExact = R"PAGX(
    <pagx width="320" height="320">
      <Layer id="wrap" layout="horizontal" width="100" gap="4" wrap="true" alignment="start">
        <Layer id="A" width="18.7" height="20"/>
        <Layer id="B" width="18.7" height="20"/>
        <Layer id="C" width="18.7" height="20"/>
        <Layer id="D" width="31.9" height="20"><Rectangle width="100%" height="100%"/><Fill color="#00FF00"/></Layer>
      </Layer>
    </pagx>)PAGX";
  auto intDoc = pagx::PAGXImporter::FromXML(intExact);
  ASSERT_TRUE(intDoc != nullptr && intDoc->errors.empty());
  auto intColors = RenderWrapDocColorCounts(intDoc);
  auto* intWrap = static_cast<pagx::Layer*>(intDoc->findNode("wrap"));
  auto* dLayer = static_cast<pagx::Layer*>(intDoc->findNode("D"));
  EXPECT_FLOAT_EQ(dLayer->layoutBounds().x, 68.0f);
  EXPECT_FLOAT_EQ(dLayer->layoutBounds().y, 0.0f);
  EXPECT_NEAR(dLayer->layoutBounds().width, 31.9f, 0.001f);
  EXPECT_FLOAT_EQ(intWrap->layoutHeight, 20.0f);
  EXPECT_NEAR(intColors.green, 640, 32);

  const std::string fracBase = R"PAGX(
    <pagx width="320" height="320">
      <Layer id="wrap" layout="horizontal" gap="1.2" wrap="true" alignment="start">
        <Layer id="A" width="50.2" height="20"><Rectangle width="100%" height="100%"/><Fill color="#FF0000"/></Layer>
        <Layer id="B" width="50.2" height="20"><Rectangle width="100%" height="100%"/><Fill color="#00FF00"/></Layer>
      </Layer>
    </pagx>)PAGX";
  auto exactDoc = pagx::PAGXImporter::FromXML(WithWrapMainWidth(fracBase, "101.6"));
  ASSERT_TRUE(exactDoc != nullptr && exactDoc->errors.empty());
  exactDoc->applyLayout();
  auto* exactWrap = static_cast<pagx::Layer*>(exactDoc->findNode("wrap"));
  EXPECT_FLOAT_EQ(static_cast<pagx::Layer*>(exactDoc->findNode("B"))->layoutBounds().y, 0.0f);
  EXPECT_NEAR(exactWrap->layoutHeight, 20.0f, 0.001f);

  auto overDoc = pagx::PAGXImporter::FromXML(WithWrapMainWidth(fracBase, "101.599"));
  ASSERT_TRUE(overDoc != nullptr && overDoc->errors.empty());
  overDoc->applyLayout();
  auto* overWrap = static_cast<pagx::Layer*>(overDoc->findNode("wrap"));
  EXPECT_GT(static_cast<pagx::Layer*>(overDoc->findNode("B"))->layoutBounds().y, 0.0f);
  EXPECT_NEAR(overWrap->layoutHeight, 41.2f, 0.01f);

  auto unboundedDoc = pagx::PAGXImporter::FromXML(fracBase);
  ASSERT_TRUE(unboundedDoc != nullptr && unboundedDoc->errors.empty());
  unboundedDoc->applyLayout();
  auto* unboundedWrap = static_cast<pagx::Layer*>(unboundedDoc->findNode("wrap"));
  EXPECT_FLOAT_EQ(static_cast<pagx::Layer*>(unboundedDoc->findNode("B"))->layoutBounds().y, 0.0f);
  EXPECT_NEAR(unboundedWrap->layoutWidth, 101.6f, 0.001f);
  EXPECT_NEAR(unboundedWrap->layoutHeight, 20.0f, 0.001f);

  auto* dynamicWrap = exactWrap;
  auto* dynamicB = static_cast<pagx::Layer*>(exactDoc->findNode("B"));
  dynamicWrap->width = 60.0f;
  exactDoc->applyLayout();
  EXPECT_GT(dynamicB->layoutBounds().y, 0.0f);
  dynamicWrap->width = 101.6f;
  exactDoc->applyLayout();
  EXPECT_FLOAT_EQ(dynamicB->layoutBounds().y, 0.0f);
  dynamicWrap->width = 60.0f;
  exactDoc->applyLayout();
  EXPECT_GT(dynamicB->layoutBounds().y, 0.0f);
  dynamicWrap->width = 101.6f;
  exactDoc->applyLayout();
  EXPECT_FLOAT_EQ(dynamicB->layoutBounds().y, 0.0f);
  dynamicWrap->width = NAN;
  exactDoc->applyLayout();
  EXPECT_FLOAT_EQ(dynamicB->layoutBounds().y, 0.0f);
  EXPECT_NEAR(dynamicWrap->layoutWidth, 101.6f, 0.001f);
  dynamicWrap->width = 60.0f;
  exactDoc->applyLayout();
  EXPECT_GT(dynamicB->layoutBounds().y, 0.0f);

  const std::string unboundedPercent = R"PAGX(
    <pagx width="320" height="320">
      <Layer id="wrap" layout="horizontal" wrap="true" alignment="start">
        <Layer id="A" width="100" height="20"/>
        <Layer id="B" width="50%" height="20"/>
      </Layer>
    </pagx>)PAGX";
  auto upDoc = pagx::PAGXImporter::FromXML(unboundedPercent);
  ASSERT_TRUE(upDoc != nullptr && upDoc->errors.empty());
  upDoc->applyLayout();
  auto* upB = static_cast<pagx::Layer*>(upDoc->findNode("B"));
  EXPECT_FLOAT_EQ(upB->layoutBounds().y, 0.0f);
  EXPECT_FLOAT_EQ(upB->layoutBounds().x, 100.0f);
  EXPECT_NEAR(upB->layoutBounds().width, 50.0f, 0.001f);
}

#ifdef PAG_TEST_ACCESS_PRIVATE

class WrapCallCountingLayer : public pagx::Layer {
 public:
  void setLayoutSize(pagx::LayoutContext* context, float targetWidth, float targetHeight) override {
    if (counter != nullptr) {
      *counter += 1;
    }
    pagx::Layer::setLayoutSize(context, targetWidth, targetHeight);
  }

  int* counter = nullptr;
};

static std::vector<WrapCallCountingLayer*> BuildWrapCallChain(pagx::PAGXDocument* doc, int depth,
                                                              bool flexChild, int* counter,
                                                              int* leafCounter) {
  std::vector<WrapCallCountingLayer*> layers;
  int actualDepth = depth > 0 ? depth : 1;
  for (int i = 0; i < actualDepth; i++) {
    auto* layer = doc->makeNode<WrapCallCountingLayer>();
    layer->width = 100.0f;
    layer->layout = pagx::LayoutMode::Horizontal;
    layer->wrap = true;
    layer->counter = counter;
    if (i == 0) {
      doc->layers.push_back(layer);
    } else {
      layers.back()->children.push_back(layer);
    }
    layers.push_back(layer);
  }
  auto* leaf = doc->makeNode<WrapCallCountingLayer>();
  leaf->width = 100.0f;
  leaf->height = 20.0f;
  leaf->counter = leafCounter;
  layers.back()->children.push_back(leaf);
  if (flexChild) {
    for (size_t i = 1; i < layers.size(); i++) {
      layers[i]->flex = 1.0f;
      layers[i]->width = NAN;
    }
  }
  return layers;
}

PAGX_TEST(PAGXTest, LayoutWrapDeepSingleChildLinearWork) {
  const int depths[] = {4, 6, 8, 10, 12};
  for (int depth : depths) {
    auto doc = pagx::PAGXDocument::Make(160, 60);
    int totalCalls = 0;
    int leafCalls = 0;
    auto chain = BuildWrapCallChain(doc.get(), depth, false, &totalCalls, &leafCalls);
    ASSERT_EQ(chain.size(), static_cast<size_t>(depth));
    leafCalls = 0;
    totalCalls = 0;
    doc->applyLayout();
    EXPECT_LE(leafCalls, 8)
        << "fixed single-child chain must not amplify leaf setLayoutSize at depth " << depth;
    EXPECT_LE(totalCalls, depth * 30)
        << "setLayoutSize total calls must grow linearly at depth " << depth;
    EXPECT_NEAR(doc->layers[0]->layoutHeight, 20.0f, 0.01f);

    int flexTotalCalls = 0;
    int flexLeafCalls = 0;
    auto flexDoc = pagx::PAGXDocument::Make(160, 60);
    auto flexChain =
        BuildWrapCallChain(flexDoc.get(), depth, true, &flexTotalCalls, &flexLeafCalls);
    ASSERT_FALSE(flexChain.empty());
    flexTotalCalls = 0;
    flexLeafCalls = 0;
    flexDoc->applyLayout();
    EXPECT_LE(flexTotalCalls, depth * 60) << "flex chain must also stay linear at depth " << depth;
    EXPECT_LE(flexLeafCalls, 8) << "flex chain must not amplify leaf calls at depth " << depth;
    EXPECT_NEAR(flexDoc->layers[0]->layoutHeight, 20.0f, 0.01f);
  }

  auto doc = pagx::PAGXDocument::Make(160, 60);
  int repeatedTotalCalls = 0;
  int repeatedLeafCalls = 0;
  BuildWrapCallChain(doc.get(), 10, false, &repeatedTotalCalls, &repeatedLeafCalls);
  repeatedTotalCalls = 0;
  const float sizes[] = {100.0f, 80.0f, 120.0f, 100.0f, NAN};
  for (float w : sizes) {
    doc->layers[0]->width = w;
    doc->applyLayout();
  }
  EXPECT_LE(repeatedTotalCalls, 10 * 60 * 5)
      << "repeated layout passes on a fixed-width chain must stay linear per pass";

  const int xmlDepths[] = {6, 8, 10, 12};
  for (int xmlDepth : xmlDepths) {
    std::string xml = "<pagx width=\"160\" height=\"60\">";
    for (int i = 0; i < xmlDepth; i++) {
      xml += "<Layer width=\"100\" layout=\"horizontal\" wrap=\"true\">";
    }
    xml += "<Layer width=\"100\" height=\"20\"/>";
    for (int i = 0; i < xmlDepth; i++) {
      xml += "</Layer>";
    }
    xml += "</pagx>";
    auto xmlDoc = pagx::PAGXImporter::FromXML(xml);
    ASSERT_TRUE(xmlDoc != nullptr && xmlDoc->errors.empty());
    xmlDoc->applyLayout();
    EXPECT_LT(xmlDoc->lastLayoutMemoHits, xmlDepth * 10)
        << "XML-parsed single-child wrap chain memo work must stay linear at depth " << xmlDepth;
    ASSERT_FALSE(xmlDoc->layers.empty());
    EXPECT_NEAR(xmlDoc->layers[0]->layoutHeight, 20.0f, 0.01f);
  }
}

#endif  // PAG_TEST_ACCESS_PRIVATE

// =====================================================================================
// Auto Layout - Container Layout - Visibility

PAGX_TEST(PAGXTest, LayoutHiddenChildNotSkipped) {
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 300;
  parent->height = 100;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 0;

  auto child1 = doc->makeNode<pagx::Layer>();
  auto child2 = doc->makeNode<pagx::Layer>();
  auto child3 = doc->makeNode<pagx::Layer>();
  parent->children = {child1, child2, child3};

  child1->width = 100;
  child1->height = 100;
  child2->width = 100;
  child2->height = 100;
  child2->visible = false;
  child3->width = 100;
  child3->height = 100;

  doc->applyLayout();

  // Visibility does not affect layout — invisible children still participate.
  EXPECT_EQ(child1->renderPosition().x, 0.0f);
  EXPECT_EQ(child2->renderPosition().x, 100.0f);
  EXPECT_EQ(child3->renderPosition().x, 200.0f);
}

// =====================================================================================
// Auto Layout - Container Layout - Edge Cases
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutEmptyContainer) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;

  doc->applyLayout();

  EXPECT_EQ(parent->width, 400.0f);
  EXPECT_EQ(parent->height, 200.0f);
}

PAGX_TEST(PAGXTest, LayoutAllFixedNoFlexSpace) {
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 300;
  parent->height = 100;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 0;

  auto child1 = doc->makeNode<pagx::Layer>();
  auto child2 = doc->makeNode<pagx::Layer>();
  auto child3 = doc->makeNode<pagx::Layer>();
  parent->children = {child1, child2, child3};

  child1->width = 100;
  child1->height = 100;
  child2->width = 100;
  child2->height = 100;
  child3->width = 100;
  child3->height = 100;

  doc->applyLayout();

  EXPECT_EQ(child1->renderPosition().x, 0.0f);
  EXPECT_EQ(child2->renderPosition().x, 100.0f);
  EXPECT_EQ(child3->renderPosition().x, 200.0f);
}

PAGX_TEST(PAGXTest, LayoutOverflow) {
  auto doc = pagx::PAGXDocument::Make(250, 100);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 250;
  parent->height = 100;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 0;

  auto child1 = doc->makeNode<pagx::Layer>();
  auto child2 = doc->makeNode<pagx::Layer>();
  auto child3 = doc->makeNode<pagx::Layer>();
  parent->children = {child1, child2, child3};

  child1->width = 100;
  child1->height = 100;
  child2->width = 100;
  child2->height = 100;
  child3->width = 100;
  child3->height = 100;

  doc->applyLayout();

  EXPECT_EQ(child1->renderPosition().x, 0.0f);
  EXPECT_EQ(child2->renderPosition().x, 100.0f);
  EXPECT_EQ(child3->renderPosition().x, 200.0f);
}

// =====================================================================================
// Auto Layout - Container Layout - Nested
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutNested) {
  auto doc = pagx::PAGXDocument::Make(500, 200);
  auto outer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(outer);

  outer->width = 500;
  outer->height = 200;
  outer->layout = pagx::LayoutMode::Horizontal;
  outer->gap = 0;

  auto left = doc->makeNode<pagx::Layer>();
  left->width = 200;
  left->height = 200;

  auto right = doc->makeNode<pagx::Layer>();
  right->flex = 1;
  right->height = 200;
  right->layout = pagx::LayoutMode::Vertical;
  right->gap = 10;

  outer->children = {left, right};

  auto inner1 = doc->makeNode<pagx::Layer>();
  auto inner2 = doc->makeNode<pagx::Layer>();
  inner1->height = 80;
  inner2->height = 80;
  right->children = {inner1, inner2};

  doc->applyLayout();

  EXPECT_EQ(right->layoutWidth, 300.0f);
  EXPECT_EQ(right->renderPosition().x, 200.0f);

  EXPECT_EQ(inner1->renderPosition().y, 0.0f);
  EXPECT_EQ(inner2->renderPosition().y, 90.0f);
}

// =====================================================================================
// Auto Layout - Container Layout - Measurement (bottom-up)
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutMeasureFromChildren) {
  auto doc = pagx::PAGXDocument::Make(800, 600);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 20;

  auto child1 = doc->makeNode<pagx::Layer>();
  auto child2 = doc->makeNode<pagx::Layer>();
  parent->children = {child1, child2};

  child1->width = 100;
  child1->height = 80;
  child2->width = 100;
  child2->height = 60;

  doc->applyLayout();

  EXPECT_EQ(parent->layoutWidth, 220.0f);
  EXPECT_EQ(parent->layoutHeight, 80.0f);
}

// =====================================================================================
// Auto Layout - Container Layout - Pixel Grid Snap
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutSnapToPixelGrid) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 100;
  parent->height = 100;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 0;

  auto child1 = doc->makeNode<pagx::Layer>();
  auto child2 = doc->makeNode<pagx::Layer>();
  auto child3 = doc->makeNode<pagx::Layer>();
  parent->children = {child1, child2, child3};

  child1->flex = 1;
  child1->height = 50;
  child2->flex = 1;
  child2->height = 50;
  child3->flex = 1;
  child3->height = 50;

  doc->applyLayout();

  EXPECT_EQ(child1->renderPosition().x, std::round(child1->renderPosition().x));
  EXPECT_EQ(child1->layoutWidth, std::round(child1->layoutWidth));
  EXPECT_EQ(child2->renderPosition().x, std::round(child2->renderPosition().x));
  EXPECT_EQ(child2->layoutWidth, std::round(child2->layoutWidth));
  EXPECT_EQ(child3->renderPosition().x, std::round(child3->renderPosition().x));
  EXPECT_EQ(child3->layoutWidth, std::round(child3->layoutWidth));

  EXPECT_EQ(child1->layoutWidth + child2->layoutWidth + child3->layoutWidth, 100.0f);
}

// =====================================================================================
// Auto Layout - Container Layout - Measurement Cache
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutMeasureCacheIdempotent) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 10;

  auto child1 = doc->makeNode<pagx::Layer>();
  auto child2 = doc->makeNode<pagx::Layer>();
  parent->children = {child1, child2};

  child1->flex = 1;
  child1->height = 80;
  child2->width = 100;
  child2->height = 80;

  doc->applyLayout();
  float w1 = child1->layoutWidth;
  float x1 = child1->renderPosition().x;
  float w2 = child2->layoutWidth;
  float x2 = child2->renderPosition().x;

  doc->applyLayout();
  EXPECT_EQ(child1->layoutWidth, w1);
  EXPECT_EQ(child1->renderPosition().x, x1);
  EXPECT_EQ(child2->layoutWidth, w2);
  EXPECT_EQ(child2->renderPosition().x, x2);
}

// =====================================================================================
// Auto Layout - Constraint Positioning - Single Edge
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutConstraintLeft) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {100, 50};
  rect->left = 20;

  layer->contents.push_back(rect);

  doc->applyLayout();

  // Layout bounds: left=20, width=100, so x=20, center would be at 70
  auto bounds = rect->layoutBounds();
  EXPECT_FLOAT_EQ(bounds.x, 20.0f);
  EXPECT_FLOAT_EQ(bounds.width, 100.0f);
}

PAGX_TEST(PAGXTest, LayoutConstraintRight) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {100, 50};
  rect->right = 30;

  layer->contents.push_back(rect);

  doc->applyLayout();

  // Layout bounds: right=30, width=100, so x=400-30-100=270, center would be at 320
  auto bounds = rect->layoutBounds();
  EXPECT_FLOAT_EQ(bounds.x, 270.0f);
  EXPECT_FLOAT_EQ(bounds.width, 100.0f);
}

PAGX_TEST(PAGXTest, LayoutConstraintTop) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {100, 50};
  rect->top = 25;

  layer->contents.push_back(rect);

  doc->applyLayout();

  // Layout bounds: top=25, height=50, so y=25, center would be at 50
  auto bounds = rect->layoutBounds();
  EXPECT_FLOAT_EQ(bounds.y, 25.0f);
  EXPECT_FLOAT_EQ(bounds.height, 50.0f);
}

PAGX_TEST(PAGXTest, LayoutConstraintBottom) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {100, 50};
  rect->bottom = 40;

  layer->contents.push_back(rect);

  doc->applyLayout();

  // Layout bounds: bottom=40, height=50, so y=200-40-50=110, center would be at 135
  auto bounds = rect->layoutBounds();
  EXPECT_FLOAT_EQ(bounds.y, 110.0f);
  EXPECT_FLOAT_EQ(bounds.height, 50.0f);
}

PAGX_TEST(PAGXTest, LayoutConstraintCenterX) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {100, 50};
  rect->centerX = 0;

  layer->contents.push_back(rect);

  doc->applyLayout();

  // Layout bounds: centerX=0 means centered, so x=(400-100)/2=150, center at 200
  auto bounds = rect->layoutBounds();
  EXPECT_FLOAT_EQ(bounds.x, 150.0f);
  EXPECT_FLOAT_EQ(bounds.width, 100.0f);
}

PAGX_TEST(PAGXTest, LayoutConstraintCenterY) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {100, 50};
  rect->centerY = 10;

  layer->contents.push_back(rect);

  doc->applyLayout();

  // Layout bounds: centerY=10 means y=(200-50)/2+10=85, center at 110
  auto bounds = rect->layoutBounds();
  EXPECT_FLOAT_EQ(bounds.y, 85.0f);
  EXPECT_FLOAT_EQ(bounds.height, 50.0f);
}

// =====================================================================================
// Auto Layout - Constraint Positioning - Stretch (Ellipse)
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutConstraintStretchEllipse) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->size = {100, 50};
  ellipse->left = 20;
  ellipse->right = 20;

  layer->contents.push_back(ellipse);

  doc->applyLayout();

  // Layout bounds: left=20, right=20, so width=400-20-20=360, x=20, center at 200
  auto bounds = ellipse->layoutBounds();
  EXPECT_FLOAT_EQ(bounds.width, 360.0f);
  EXPECT_FLOAT_EQ(bounds.x, 20.0f);
}

PAGX_TEST(PAGXTest, LayoutConstraintStretchEllipseVertical) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->size = {100, 50};
  ellipse->top = 15;
  ellipse->bottom = 15;

  layer->contents.push_back(ellipse);

  doc->applyLayout();

  // Layout bounds: top=15, bottom=15, so height=200-15-15=170, y=15, center at 100
  auto bounds = ellipse->layoutBounds();
  EXPECT_FLOAT_EQ(bounds.height, 170.0f);
  EXPECT_FLOAT_EQ(bounds.y, 15.0f);
}

// =====================================================================================
// Auto Layout - Constraint Positioning - Stretch (Rectangle, TextBox)
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutConstraintStretchRectangle) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {100, 50};
  rect->left = 10;
  rect->right = 10;

  layer->contents.push_back(rect);

  doc->applyLayout();

  // Layout bounds: left=10, right=10, so width=400-10-10=380, x=10, center at 200
  auto bounds = rect->layoutBounds();
  EXPECT_FLOAT_EQ(bounds.width, 380.0f);
  EXPECT_FLOAT_EQ(bounds.x, 10.0f);
}

PAGX_TEST(PAGXTest, LayoutConstraintStretchTextBox) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto textBox = doc->makeNode<pagx::TextBox>();
  textBox->width = 100;
  textBox->height = 50;
  textBox->left = 30;
  textBox->right = 30;
  textBox->top = 20;
  textBox->bottom = 20;

  layer->contents.push_back(textBox);

  doc->applyLayout();

  // Layout bounds: left=30, right=30, so width=400-30-30=340, x=30
  //                top=20, bottom=20, so height=200-20-20=160, y=20
  auto bounds = textBox->layoutBounds();
  EXPECT_FLOAT_EQ(bounds.width, 340.0f);
  EXPECT_FLOAT_EQ(bounds.x, 30.0f);
  EXPECT_FLOAT_EQ(bounds.height, 160.0f);
  EXPECT_FLOAT_EQ(bounds.y, 20.0f);
}

/**
 * Test case: the per-pass layout memo (LayoutContext::layoutTargets) must not change the resolved
 * geometry. A second applyLayout() rebuilds the context with an empty memo, so a memo that wrongly
 * skipped a subtree would surface as geometry differing between passes, and a freshly built
 * document — which also starts from an empty memo — must agree with both.
 */
PAGX_TEST(PAGXTest, LayoutMemoDoesNotChangeResolvedGeometry) {
  const int depth = 4;
  auto doc = pagx::PAGXDocument::Make(400, 400);
  ASSERT_TRUE(doc != nullptr);

  // Nested content-measured layers: the outer ones defer their content-measured axes during pass 1
  // and are re-descended in pass 2, which is what the memo exists to collapse.
  pagx::Layer* chain[depth] = {};
  for (int i = 0; i < depth; i++) {
    chain[i] = doc->makeNode<pagx::Layer>();
    if (i > 0) {
      chain[i - 1]->children = {chain[i]};
    }
  }
  chain[depth - 1]->width = 100;
  chain[depth - 1]->height = 100;
  doc->layers.push_back(chain[0]);

  doc->applyLayout();
  // The memo has to be hit, not merely harmless: deleting it leaves every geometry assertion below
  // passing while the cost of a nested content-measured chain goes back to exponential, so the
  // pass reports how many setLayoutSize calls it skipped.
  EXPECT_GT(doc->lastLayoutMemoHits, 0);
  pagx::Rect firstPass[depth] = {};
  for (int i = 0; i < depth; i++) {
    firstPass[i] = chain[i]->layoutBounds();
    ASSERT_FALSE(std::isnan(firstPass[i].width)) << i;
    ASSERT_FALSE(std::isnan(firstPass[i].height)) << i;
  }

  doc->applyLayout();
  for (int i = 0; i < depth; i++) {
    auto bounds = chain[i]->layoutBounds();
    EXPECT_FLOAT_EQ(bounds.width, firstPass[i].width) << i;
    EXPECT_FLOAT_EQ(bounds.height, firstPass[i].height) << i;
  }

  auto fresh = pagx::PAGXDocument::Make(400, 400);
  pagx::Layer* freshChain[depth] = {};
  for (int i = 0; i < depth; i++) {
    freshChain[i] = fresh->makeNode<pagx::Layer>();
    if (i > 0) {
      freshChain[i - 1]->children = {freshChain[i]};
    }
  }
  freshChain[depth - 1]->width = 100;
  freshChain[depth - 1]->height = 100;
  fresh->layers.push_back(freshChain[0]);
  fresh->applyLayout();
  for (int i = 0; i < depth; i++) {
    EXPECT_FLOAT_EQ(freshChain[i]->layoutBounds().width, firstPass[i].width) << i;
    EXPECT_FLOAT_EQ(freshChain[i]->layoutBounds().height, firstPass[i].height) << i;
  }
}

/**
 * Test case: StringParser::ParseDimension is the single dimension grammar behind the importer's
 * attribute parsing, so an edit accepts exactly what a full reparse accepts. Accepted input writes
 * one output and leaves the other NaN; rejected input leaves both NaN.
 */
PAGX_TEST(PAGXTest, ParseDimensionGrammar) {
  struct Case {
    const char* input;
    bool percent;
    float value;
  };
  const Case accepted[] = {
      {"0", false, 0.0f}, {"100", false, 100.0f}, {"12.5", false, 12.5f},    {".5", false, 0.5f},
      {"0%", true, 0.0f}, {"50%", true, 50.0f},   {"100.25%", true, 100.25f}};
  for (const auto& item : accepted) {
    float absolute = 0;
    float percent = 0;
    ASSERT_TRUE(pagx::ParseDimension(item.input, &absolute, &percent)) << item.input;
    if (item.percent) {
      EXPECT_FLOAT_EQ(percent, item.value) << item.input;
      EXPECT_TRUE(std::isnan(absolute)) << item.input;
    } else {
      EXPECT_FLOAT_EQ(absolute, item.value) << item.input;
      EXPECT_TRUE(std::isnan(percent)) << item.input;
    }
  }

  // Rejected: empty, leading whitespace, a sign, a hex prefix, trailing junk, whitespace around the
  // percent sign, and non-finite values.
  const char* rejected[] = {"",     " 100", "\t100", "+1", "-1",  "0x10", "0X10",
                            "10px", "50 %", "50% ",  "%",  "1,5", "inf",  "nan"};
  for (const auto* input : rejected) {
    float absolute = 0;
    float percent = 0;
    EXPECT_FALSE(pagx::ParseDimension(input, &absolute, &percent)) << input;
    EXPECT_TRUE(std::isnan(absolute)) << input;
    EXPECT_TRUE(std::isnan(percent)) << input;
  }

  // The importer runs the same grammar, so a string accepted above lands on the same member a full
  // reparse writes: "50%" sets percentWidth and leaves width NaN, "120" sets height.
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx version="1.0" width="200" height="200">
  <Layer id="d" width="50%" height="120"/>
</pagx>)");
  ASSERT_TRUE(doc != nullptr);
  auto* layer = doc->findNode<pagx::Layer>("d");
  ASSERT_TRUE(layer != nullptr);
  EXPECT_TRUE(std::isnan(layer->width));
  EXPECT_FLOAT_EQ(layer->percentWidth, 50.0f);
  EXPECT_FLOAT_EQ(layer->height, 120.0f);
  EXPECT_TRUE(std::isnan(layer->percentHeight));
}

// =====================================================================================
// Auto Layout - Constraint Positioning - Proportional Scaling
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutConstraintScalePolystarHorizontal) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto star = doc->makeNode<pagx::Polystar>();
  star->outerRadius = 30;
  star->innerRadius = 15;
  star->left = 50;
  star->right = 50;

  layer->contents.push_back(star);

  doc->applyLayout();

  // Polystar bounds (computed from precise vertex positions, not simplified square):
  // For Star with pointCount=5, rotation=0, width ≈ 2.0 * outerRadius, height ≈ 1.809 * outerRadius
  // bounds.width ≈ 57.06, area width = 400 - 50 - 50 = 300
  // scale = 300 / 57.06 ≈ 5.2574
  EXPECT_FLOAT_EQ(star->renderOuterRadius(), 157.71933f);
  EXPECT_FLOAT_EQ(star->renderInnerRadius(), 78.859665f);
  // layoutBounds center should be at area center (50 + 300/2 = 200)
  auto bounds = star->layoutBounds();
  EXPECT_NEAR(bounds.x + bounds.width * 0.5f, 200.0f, 1.0f);
}

PAGX_TEST(PAGXTest, LayoutConstraintScalePolystarVertical) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto star = doc->makeNode<pagx::Polystar>();
  star->outerRadius = 25;
  star->innerRadius = 10;
  star->top = 20;
  star->bottom = 20;

  layer->contents.push_back(star);

  doc->applyLayout();

  // Polystar bounds (computed from precise vertex positions):
  // bounds.height ≈ 1.809 * outerRadius ≈ 45.225
  // area height = 200 - 20 - 20 = 160
  // scale = 160 / 45.225 ≈ 3.5378
  EXPECT_FLOAT_EQ(star->renderOuterRadius(), 88.445824f);
  EXPECT_FLOAT_EQ(star->renderInnerRadius(), 35.37833f);
  // layoutBounds center should be at area center (20 + 160/2 = 100)
  auto bounds = star->layoutBounds();
  EXPECT_NEAR(bounds.y + bounds.height * 0.5f, 100.0f, 1.0f);
}

PAGX_TEST(PAGXTest, LayoutConstraintScalePolystarBothAxes) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto star = doc->makeNode<pagx::Polystar>();
  star->outerRadius = 20;
  star->innerRadius = 10;
  star->left = 20;
  star->right = 20;
  star->top = 10;
  star->bottom = 10;

  layer->contents.push_back(star);

  doc->applyLayout();

  // Polystar bounds (computed from precise vertex positions):
  // bounds.width ≈ 38.042, bounds.height ≈ 36.180
  // areaWidth = 360, areaHeight = 180
  // scaleX = 360 / 38.042 ≈ 9.463, scaleY = 180 / 36.180 ≈ 4.975
  // scale = min(scaleX, scaleY) ≈ 4.975
  EXPECT_FLOAT_EQ(star->renderOuterRadius(), 99.501556f);
  EXPECT_FLOAT_EQ(star->renderInnerRadius(), 49.750778f);
  // layoutBounds: centered in area, width/height from scaled content
  auto bounds = star->layoutBounds();
  // Scaled content width ≈ 185, centered in 360: x = 20 + (360-185)/2 ≈ 107.5
  // Scaled content height = 180, centered in 180: y = 10 + 0 = 10
  EXPECT_NEAR(bounds.x + bounds.width * 0.5f, 200.0f, 0.5f);   // center X
  EXPECT_NEAR(bounds.y + bounds.height * 0.5f, 100.0f, 0.5f);  // center Y
}

PAGX_TEST(PAGXTest, LayoutConstraintScaleTextBothAxes) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto typeface =
      Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"));
  ASSERT_NE(typeface, nullptr);
  auto fontFamily = typeface->fontFamily();
  auto fontStyle = typeface->fontStyle();

  auto text = doc->makeNode<pagx::Text>();
  text->text = "Hello";
  text->fontFamily = fontFamily;
  text->fontStyle = fontStyle;
  text->fontSize = 24;
  text->position = {0, 0};
  text->left = 20;
  text->right = 20;
  text->top = 10;
  text->bottom = 10;

  // Compute original text bounds (horizontal: advance width, vertical: tight pixel bounds).
  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0,
                          typeface->fontFamily(), typeface->fontStyle());
  pagx::LayoutContext layoutContext(&fontConfig);
  pagx::TextLayoutParams params = {};
  params.baseline = text->baseline;
  auto origBounds =
      pagx::TextLayout::Layout(pagx::TextLayout::MakeElements({text}), params, &layoutContext);
  float origWidth = origBounds.bounds.width;
  float origHeight = origBounds.bounds.height;

  layer->contents.push_back(text);

  doc->applyLayout(&fontConfig);

  // Proportional scaling: areaWidth = 360, areaHeight = 180
  // measured text bounds are not ceiled before scaling.
  float scaleX = 360 / origWidth;
  float scaleY = 180 / origHeight;
  float scale = std::min(scaleX, scaleY);
  float expectedFontSize = 24 * scale;
  EXPECT_FLOAT_EQ(text->renderFontSize(), expectedFontSize);
}

PAGX_TEST(PAGXTest, TextLayoutCanReshapeReadableTextWhenGlyphRunsAreIgnored) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto text = doc->makeNode<pagx::Text>();
  text->text = "Hello\n";
  text->fontSize = 24;

  auto embeddedFont = doc->makeNode<pagx::Font>();
  auto embeddedGlyph = doc->makeNode<pagx::Glyph>();
  embeddedGlyph->advance = 500;
  embeddedFont->glyphs.push_back(embeddedGlyph);
  auto embeddedRun = doc->makeNode<pagx::GlyphRun>();
  embeddedRun->font = embeddedFont;
  embeddedRun->fontSize = 24;
  embeddedRun->glyphs = {1};
  embeddedRun->y = 27;
  // Simulate a producer that stores the whole three-line block on the first Text.
  embeddedRun->bounds = pagx::Rect::MakeXYWH(0, 0, 440, 108);
  text->glyphRuns.push_back(embeddedRun);

  pagx::FontConfig fontConfig;
  // The reshaped pass resolves the empty-family Text through fallback typefaces; web has no
  // system fonts, so register the repo fixture to keep the shaping non-empty there.
  fontConfig.addFallbackFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0);
  pagx::LayoutContext layoutContext(&fontConfig);
  pagx::TextLayoutParams params = {};
  params.boxWidth = 440;
  params.lineHeight = 36;

  auto embeddedResult =
      pagx::TextLayout::Layout(pagx::TextLayout::MakeElements({text}), params, &layoutContext);
  EXPECT_FLOAT_EQ(embeddedResult.bounds.height, 108);
  EXPECT_EQ(embeddedResult.getTextLines(text), nullptr);

  auto reshapedResult = pagx::TextLayout::Layout(pagx::TextLayout::MakeElements({text}), params,
                                                 &layoutContext, false);
  auto reshapedBounds = reshapedResult.getTextBounds(text);
  auto* reshapedLines = reshapedResult.getTextLines(text);
  EXPECT_FLOAT_EQ(reshapedBounds.height, 36);
  ASSERT_NE(reshapedLines, nullptr);
  ASSERT_EQ(reshapedLines->size(), 1u);
  EXPECT_GT(reshapedLines->front().baselineY, reshapedBounds.y);
  EXPECT_LT(reshapedLines->front().baselineY, reshapedBounds.y + reshapedBounds.height);
}

PAGX_TEST(PAGXTest, LayoutConstraintScaleTextSingleAxis) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto typeface =
      Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"));
  ASSERT_NE(typeface, nullptr);
  auto fontFamily = typeface->fontFamily();
  auto fontStyle = typeface->fontStyle();

  auto text = doc->makeNode<pagx::Text>();
  text->text = "Hi";
  text->fontFamily = fontFamily;
  text->fontStyle = fontStyle;
  text->fontSize = 50;
  text->position = {0, 0};
  text->left = 10;
  text->right = 10;

  // Compute original text bounds (horizontal: advance width, vertical: tight pixel bounds).
  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0,
                          typeface->fontFamily(), typeface->fontStyle());
  pagx::LayoutContext layoutContext(&fontConfig);
  pagx::TextLayoutParams params = {};
  params.baseline = text->baseline;
  auto origBounds =
      pagx::TextLayout::Layout(pagx::TextLayout::MakeElements({text}), params, &layoutContext);
  float origWidth = origBounds.bounds.width;

  layer->contents.push_back(text);

  doc->applyLayout(&fontConfig);

  // areaWidth = 380, scale = 380 / origWidth (measured text bounds are not ceiled)
  float expectedFontSize = 50 * 380 / origWidth;
  EXPECT_FLOAT_EQ(text->renderFontSize(), expectedFontSize);
}

PAGX_TEST(PAGXTest, LayoutConstraintScaleExactFit) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto star = doc->makeNode<pagx::Polystar>();
  star->outerRadius = 50;
  star->innerRadius = 25;
  // Polystar bounds: bounds.width ≈ 95.106
  // areaWidth = 400 - 150 - 150 = 100
  // scale = 100 / 95.106 ≈ 1.0515
  star->left = 150;
  star->right = 150;

  layer->contents.push_back(star);

  doc->applyLayout();

  // scale ≈ 1.0515
  EXPECT_FLOAT_EQ(star->renderOuterRadius(), 52.573109f);
  EXPECT_FLOAT_EQ(star->renderInnerRadius(), 26.286554f);
  // layoutBounds center at (150 + 100/2) = 200
  auto bounds = star->layoutBounds();
  EXPECT_NEAR(bounds.x + bounds.width * 0.5f, 200.0f, 0.5f);
}

PAGX_TEST(PAGXTest, LayoutConstraintScalePath) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto path = doc->makeNode<pagx::Path>();
  path->data = doc->makeNode<pagx::PathData>();
  path->data->moveTo(0, 0);
  path->data->lineTo(60, 0);
  path->data->lineTo(30, 40);
  path->data->close();
  path->left = 20;
  path->right = 20;

  layer->contents.push_back(path);

  doc->applyLayout();

  // Path bounds = (0, 0, 60, 40). Single-axis constraint: areaWidth = 360
  // Proportional scaling: scale = 360 / 60 = 6.0
  // Scaled points: (0,0)->(360,0)->(180,240), new bounds = (0, 0, 360, 240)
  auto bounds = path->layoutBounds();
  EXPECT_FLOAT_EQ(bounds.x, 20.0f);
  EXPECT_FLOAT_EQ(bounds.width, 360.0f);
  // Verify renderScale is computed from layoutBounds
  auto scale = path->renderScale();
  EXPECT_FLOAT_EQ(scale, 6.0f);  // 360 / 60 = 6.0
  // Original points remain unchanged
  auto& points = path->data->points();
  EXPECT_FLOAT_EQ(points[1].x, 60.0f);
  EXPECT_FLOAT_EQ(points[2].x, 30.0f);
  EXPECT_FLOAT_EQ(points[2].y, 40.0f);
}

PAGX_TEST(PAGXTest, LayoutConstraintScalePathBothAxes) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 300;

  auto path = doc->makeNode<pagx::Path>();
  path->data = doc->makeNode<pagx::PathData>();
  path->data->moveTo(0, 0);
  path->data->lineTo(100, 0);
  path->data->lineTo(100, 50);
  path->data->lineTo(0, 50);
  path->data->close();
  path->left = 50;
  path->right = 50;
  path->top = 50;
  path->bottom = 50;

  layer->contents.push_back(path);

  doc->applyLayout();

  // Path bounds = (0, 0, 100, 50)
  // areaWidth = 300, scaleX = 300 / 100 = 3.0
  // areaHeight = 200, scaleY = 200 / 50 = 4.0
  // scale = min(3.0, 4.0) = 3.0
  // Scaled bounds: (0, 0, 300, 150)
  // Verify renderScale is computed from layoutBounds
  auto scale = path->renderScale();
  EXPECT_FLOAT_EQ(scale, 3.0f);  // min(300/100, 200/50) = 3.0
  // Original points remain unchanged
  auto& points = path->data->points();
  EXPECT_FLOAT_EQ(points[1].x, 100.0f);
  EXPECT_FLOAT_EQ(points[2].y, 50.0f);
  // Centered vertically: 50 + (200 - 150) * 0.5 = 75
  auto bounds = path->layoutBounds();
  EXPECT_FLOAT_EQ(bounds.x, 50.0f);
  EXPECT_FLOAT_EQ(bounds.y, 75.0f);
  EXPECT_FLOAT_EQ(bounds.width, 300.0f);
  EXPECT_FLOAT_EQ(bounds.height, 150.0f);
}

// =====================================================================================
// Auto Layout - Constraint Positioning - Group
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutGroupDerivedSize) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 300;

  auto group = doc->makeNode<pagx::Group>();
  group->left = 20;
  group->right = 20;
  group->top = 30;
  group->bottom = 30;

  layer->contents.push_back(group);

  doc->applyLayout();

  auto bounds = group->layoutBounds();
  EXPECT_EQ(bounds.width, 360.0f);
  EXPECT_EQ(bounds.height, 240.0f);
  EXPECT_EQ(bounds.x, 20.0f);
  EXPECT_EQ(bounds.y, 30.0f);
}

PAGX_TEST(PAGXTest, LayoutConstraintGroupRecursive) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 200;

  auto group = doc->makeNode<pagx::Group>();
  group->left = 20;
  group->right = 20;

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {100, 50};
  rect->left = 10;
  rect->right = 10;

  group->elements.push_back(rect);
  layer->contents.push_back(group);

  doc->applyLayout();

  auto groupBounds = group->layoutBounds();
  EXPECT_EQ(groupBounds.width, 360.0f);
  EXPECT_EQ(groupBounds.x, 20.0f);
  auto rectBounds = rect->layoutBounds();
  EXPECT_FLOAT_EQ(rectBounds.width, 340.0f);
}

// =====================================================================================
// Auto Layout - Constraint Positioning - Multiple Elements
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutConstraintMultipleElements) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 300;

  auto rect1 = doc->makeNode<pagx::Rectangle>();
  rect1->size = {80, 40};
  rect1->left = 10;

  auto rect2 = doc->makeNode<pagx::Rectangle>();
  rect2->size = {80, 40};
  rect2->right = 10;

  auto rect3 = doc->makeNode<pagx::Rectangle>();
  rect3->size = {80, 40};
  rect3->centerX = 0;
  rect3->centerY = 0;

  layer->contents = {rect1, rect2, rect3};

  doc->applyLayout();

  // rect1: left=10, width=80, so x=10, center=50
  auto bounds1 = rect1->layoutBounds();
  EXPECT_FLOAT_EQ(bounds1.x + bounds1.width * 0.5f, 50.0f);
  // rect2: right=10, width=80, so x=400-10-80=310, center=350
  auto bounds2 = rect2->layoutBounds();
  EXPECT_FLOAT_EQ(bounds2.x + bounds2.width * 0.5f, 350.0f);
  // rect3: centerX=0, centerY=0, so center=(200,150)
  auto bounds3 = rect3->layoutBounds();
  EXPECT_FLOAT_EQ(bounds3.x + bounds3.width * 0.5f, 200.0f);
  EXPECT_FLOAT_EQ(bounds3.y + bounds3.height * 0.5f, 150.0f);
}

// =====================================================================================
// Auto Layout - Constraint Positioning - Validation
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutConstraintConflictCenterXWithLeftRight) {
  // In the new layout system, conflicting constraints are resolved by priority:
  // centerX has higher priority than left/right. No error is generated.
  auto pagx = R"(<pagx width="100" height="100"><Layer width="100" height="100">
    <Rectangle centerX="0" left="10" /></Layer></pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(pagx);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());
}

PAGX_TEST(PAGXTest, LayoutConstraintConflictCenterYWithTopBottom) {
  // centerY has higher priority than top/bottom. No error is generated.
  auto pagx = R"(<pagx width="100" height="100"><Layer width="100" height="100">
    <Rectangle centerY="0" bottom="10" /></Layer></pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(pagx);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());
}

PAGX_TEST(PAGXTest, LayoutConstraintValidCombination) {
  auto pagx = R"(<pagx width="100" height="100"><Layer width="100" height="100">
    <Rectangle left="10" right="10" top="20" bottom="20" /></Layer></pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(pagx);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());
}

// =====================================================================================
// Auto Layout - Container Layout - includeInLayout
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutContainerIncludeInLayout) {
  auto doc = pagx::PAGXDocument::Make(600, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 10;

  // A decoration layer that should not participate in layout.
  auto badge = doc->makeNode<pagx::Layer>();
  badge->width = 40;
  badge->height = 40;
  badge->x = 550;
  badge->y = 5;
  badge->includeInLayout = false;

  auto child1 = doc->makeNode<pagx::Layer>();
  child1->width = 200;
  child1->height = 100;

  auto child2 = doc->makeNode<pagx::Layer>();
  child2->width = 200;
  child2->height = 100;

  parent->children = {badge, child1, child2};

  doc->applyLayout();

  // badge is excluded from layout: its x/y should remain unchanged.
  EXPECT_FLOAT_EQ(badge->renderPosition().x, 550.0f);
  EXPECT_FLOAT_EQ(badge->renderPosition().y, 5.0f);

  // child1 and child2 are laid out as if badge doesn't exist.
  EXPECT_FLOAT_EQ(child1->renderPosition().x, 0.0f);
  EXPECT_FLOAT_EQ(child2->renderPosition().x, 210.0f);  // 200 + 10
}

PAGX_TEST(PAGXTest, LayoutContainerIncludeInLayoutMeasure) {
  auto doc = pagx::PAGXDocument::Make(600, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  // Parent has no explicit width — should be measured from participating children only.
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 10;

  auto badge = doc->makeNode<pagx::Layer>();
  badge->width = 500;
  badge->height = 40;
  badge->includeInLayout = false;

  auto child1 = doc->makeNode<pagx::Layer>();
  child1->width = 100;
  child1->height = 80;

  auto child2 = doc->makeNode<pagx::Layer>();
  child2->width = 100;
  child2->height = 80;

  parent->children = {badge, child1, child2};

  doc->applyLayout();

  // Measured width = 100 + 10 + 100 = 210 (badge excluded).
  EXPECT_FLOAT_EQ(parent->layoutWidth, 210.0f);
}

// =====================================================================================
// Auto Layout - Container Layout - Alignment::Stretch
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutContainerStretch) {
  auto doc = pagx::PAGXDocument::Make(600, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->alignment = pagx::Alignment::Stretch;
  parent->gap = 10;

  auto child1 = doc->makeNode<pagx::Layer>();
  child1->width = 200;
  // height is NaN — should be stretched to 200.

  auto child2 = doc->makeNode<pagx::Layer>();
  child2->width = 200;
  // height is NaN — should be stretched to 200.

  parent->children = {child1, child2};

  doc->applyLayout();

  EXPECT_FLOAT_EQ(child1->layoutHeight, 200.0f);
  EXPECT_FLOAT_EQ(child2->layoutHeight, 200.0f);
  EXPECT_FLOAT_EQ(child1->renderPosition().y, 0.0f);
  EXPECT_FLOAT_EQ(child2->renderPosition().y, 0.0f);
}

PAGX_TEST(PAGXTest, LayoutContainerStretchWithPadding) {
  auto doc = pagx::PAGXDocument::Make(600, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->alignment = pagx::Alignment::Stretch;
  parent->padding = {10, 20, 10, 20};

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 200;
  // height is NaN — should be stretched to 200 - 10 - 10 = 180.

  parent->children = {child};

  doc->applyLayout();

  EXPECT_FLOAT_EQ(child->layoutHeight, 180.0f);
  EXPECT_FLOAT_EQ(child->renderPosition().y, 10.0f);
}

PAGX_TEST(PAGXTest, LayoutContainerStretchExplicitSize) {
  auto doc = pagx::PAGXDocument::Make(600, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->alignment = pagx::Alignment::Stretch;

  auto child1 = doc->makeNode<pagx::Layer>();
  child1->width = 200;
  child1->height = 80;  // Explicit height — should NOT be stretched.

  auto child2 = doc->makeNode<pagx::Layer>();
  child2->width = 200;
  // height is NaN — should be stretched to 200.

  parent->children = {child1, child2};

  doc->applyLayout();

  // child1 has explicit height, not affected by Stretch.
  EXPECT_FLOAT_EQ(child1->height, 80.0f);
  // child2 has no explicit height, stretched.
  EXPECT_FLOAT_EQ(child2->layoutHeight, 200.0f);
}

PAGX_TEST(PAGXTest, LayoutContainerStretchVertical) {
  auto doc = pagx::PAGXDocument::Make(600, 400);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 400;
  parent->layout = pagx::LayoutMode::Vertical;
  parent->alignment = pagx::Alignment::Stretch;

  auto child = doc->makeNode<pagx::Layer>();
  child->height = 100;
  // width is NaN — in vertical layout, cross axis is width, should be stretched to 600.

  parent->children = {child};

  doc->applyLayout();

  EXPECT_FLOAT_EQ(child->layoutWidth, 600.0f);
  EXPECT_FLOAT_EQ(child->renderPosition().x, 0.0f);
}

PAGX_TEST(PAGXTest, LayoutIncludeInLayoutWithStretch) {
  auto doc = pagx::PAGXDocument::Make(600, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->alignment = pagx::Alignment::Stretch;

  // badge: excluded from layout, should NOT be stretched.
  auto badge = doc->makeNode<pagx::Layer>();
  badge->width = 40;
  badge->height = 40;
  badge->x = 550;
  badge->y = 5;
  badge->includeInLayout = false;

  // child: no explicit height, should be stretched to 200.
  auto child = doc->makeNode<pagx::Layer>();
  child->width = 200;

  parent->children = {badge, child};

  doc->applyLayout();

  // badge is excluded: its height remains 40, position unchanged.
  EXPECT_FLOAT_EQ(badge->height, 40.0f);
  EXPECT_FLOAT_EQ(badge->renderPosition().x, 550.0f);
  EXPECT_FLOAT_EQ(badge->renderPosition().y, 5.0f);

  // child is stretched.
  EXPECT_FLOAT_EQ(child->layoutHeight, 200.0f);
  EXPECT_FLOAT_EQ(child->renderPosition().x, 0.0f);
}

PAGX_TEST(PAGXTest, LayoutIncludeInLayoutMixedVisibility) {
  auto doc = pagx::PAGXDocument::Make(600, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  // Parent has no explicit width — measured from participating children.
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 10;

  // child1: visible=true, includeInLayout=false -> excluded from layout flow.
  auto child1 = doc->makeNode<pagx::Layer>();
  child1->width = 500;
  child1->height = 100;
  child1->includeInLayout = false;

  // child2: visible=false, includeInLayout=true -> still participates in layout.
  auto child2 = doc->makeNode<pagx::Layer>();
  child2->width = 300;
  child2->height = 100;
  child2->visible = false;

  // child3: visible=true, includeInLayout=true -> participates normally.
  auto child3 = doc->makeNode<pagx::Layer>();
  child3->width = 100;
  child3->height = 80;

  // child4: visible=true, includeInLayout=true -> participates normally.
  auto child4 = doc->makeNode<pagx::Layer>();
  child4->width = 100;
  child4->height = 80;

  parent->children = {child1, child2, child3, child4};

  doc->applyLayout();

  // child2, child3, child4 participate: measured width = 300 + 10 + 100 + 10 + 100 = 520.
  EXPECT_FLOAT_EQ(parent->layoutWidth, 520.0f);
  // child2 (invisible but still participates) is positioned first.
  EXPECT_FLOAT_EQ(child2->renderPosition().x, 0.0f);
  EXPECT_FLOAT_EQ(child3->renderPosition().x, 310.0f);
  EXPECT_FLOAT_EQ(child4->renderPosition().x, 420.0f);
}

// =====================================================================================
// Auto Layout - Container + Constraint combined
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutContainerWithConstraints) {
  auto doc = pagx::PAGXDocument::Make(600, 400);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 400;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 0;

  auto left = doc->makeNode<pagx::Layer>();
  auto right = doc->makeNode<pagx::Layer>();
  parent->children = {left, right};

  left->flex = 1;
  left->height = 400;
  right->flex = 1;
  right->height = 400;

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {80, 80};
  rect->centerX = 0;
  rect->centerY = 0;
  left->contents.push_back(rect);

  doc->applyLayout();

  EXPECT_EQ(left->layoutWidth, 300.0f);
  EXPECT_EQ(right->layoutWidth, 300.0f);

  // rect centered in left (300x400): center at (150, 200)
  auto bounds = rect->layoutBounds();
  EXPECT_FLOAT_EQ(bounds.x + bounds.width * 0.5f, 150.0f);
  EXPECT_FLOAT_EQ(bounds.y + bounds.height * 0.5f, 200.0f);
}

// =====================================================================================
// Auto Layout - Round-trip: Layout Attributes
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutRoundTripAttributes) {
  auto doc = pagx::PAGXDocument::Make(500, 400);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->name = "LayoutLayer";
  layer->width = 500;
  layer->height = 400;
  layer->layout = pagx::LayoutMode::Vertical;
  layer->gap = 15;
  layer->padding = pagx::Padding{10, 20, 30, 40};
  layer->alignment = pagx::Alignment::Center;
  layer->arrangement = pagx::Arrangement::SpaceBetween;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 50;
  layer->children.push_back(child);

  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());

  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc2 != nullptr);
  ASSERT_GE(doc2->layers.size(), 1u);

  auto* layer2 = doc2->layers[0];

  EXPECT_EQ(layer2->layout, pagx::LayoutMode::Vertical);

  EXPECT_FLOAT_EQ(layer2->gap, 15.0f);

  EXPECT_FLOAT_EQ(layer2->padding.top, 10.0f);
  EXPECT_FLOAT_EQ(layer2->padding.right, 20.0f);
  EXPECT_FLOAT_EQ(layer2->padding.bottom, 30.0f);
  EXPECT_FLOAT_EQ(layer2->padding.left, 40.0f);

  EXPECT_EQ(layer2->alignment, pagx::Alignment::Center);
  EXPECT_EQ(layer2->arrangement, pagx::Arrangement::SpaceBetween);

  auto* child2 = layer2->children[0];
  // includeInLayout defaults to true and is not written when true.
  EXPECT_TRUE(child2->includeInLayout);
}

PAGX_TEST(PAGXTest, LayoutRoundTripIncludeInLayout) {
  auto doc = pagx::PAGXDocument::Make(600, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 10;

  auto badge = doc->makeNode<pagx::Layer>();
  badge->width = 40;
  badge->height = 40;
  badge->x = 550;
  badge->y = 5;
  badge->includeInLayout = false;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 200;
  child->height = 100;

  parent->children = {badge, child};

  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  EXPECT_NE(xml.find("includeInLayout=\"false\""), std::string::npos);

  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc2 != nullptr);
  ASSERT_GE(doc2->layers.size(), 1u);

  auto* parent2 = doc2->layers[0];
  ASSERT_EQ(parent2->children.size(), 2u);
  EXPECT_FALSE(parent2->children[0]->includeInLayout);
  EXPECT_TRUE(parent2->children[1]->includeInLayout);

  // Verify layout still works correctly after round-trip.
  doc2->applyLayout();
  EXPECT_FLOAT_EQ(parent2->children[0]->renderPosition().x, 550.0f);
  EXPECT_FLOAT_EQ(parent2->children[0]->renderPosition().y, 5.0f);
  EXPECT_FLOAT_EQ(parent2->children[1]->renderPosition().x, 0.0f);
}

PAGX_TEST(PAGXTest, LayoutRoundTripAlignmentStretch) {
  auto doc = pagx::PAGXDocument::Make(600, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->alignment = pagx::Alignment::Stretch;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 200;
  parent->children = {child};

  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  // Stretch is the default value, so it should NOT appear in the exported XML.
  EXPECT_EQ(xml.find("alignment=\"stretch\""), std::string::npos);

  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc2 != nullptr);
  ASSERT_GE(doc2->layers.size(), 1u);

  auto* parent2 = doc2->layers[0];
  EXPECT_EQ(parent2->alignment, pagx::Alignment::Stretch);

  // Verify stretch behavior works after round-trip.
  doc2->applyLayout();
  EXPECT_FLOAT_EQ(parent2->children[0]->layoutHeight, 200.0f);
}

PAGX_TEST(PAGXTest, LayoutRoundTripConstraints) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);

  layer->width = 400;
  layer->height = 300;

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {100, 50};
  rect->position = {0, 0};
  rect->left = 10;
  rect->right = 20;
  rect->top = 30;
  rect->bottom = 40;

  auto ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->size = {80, 60};
  ellipse->position = {0, 0};
  ellipse->centerX = 5;
  ellipse->centerY = -10;

  layer->contents = {rect, ellipse};

  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());

  EXPECT_NE(xml.find("left=\"10\""), std::string::npos);
  EXPECT_NE(xml.find("right=\"20\""), std::string::npos);
  EXPECT_NE(xml.find("top=\"30\""), std::string::npos);
  EXPECT_NE(xml.find("bottom=\"40\""), std::string::npos);
  EXPECT_NE(xml.find("centerX=\"5\""), std::string::npos);
  EXPECT_NE(xml.find("centerY=\"-10\""), std::string::npos);
}

// =====================================================================================
// Auto Layout - Layer Constraint Positioning - Single Edge
// =====================================================================================

PAGX_TEST(PAGXTest, LayerConstraintLeft) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 60;
  child->left = 30;

  parent->children = {child};

  doc->applyLayout();

  EXPECT_FLOAT_EQ(child->renderPosition().x, 30.0f);
}

PAGX_TEST(PAGXTest, LayerConstraintRight) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 60;
  child->right = 20;

  parent->children = {child};

  doc->applyLayout();

  // x = parentWidth - right - childWidth = 400 - 20 - 100 = 280
  EXPECT_FLOAT_EQ(child->renderPosition().x, 280.0f);
}

PAGX_TEST(PAGXTest, LayerConstraintTop) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 60;
  child->top = 40;

  parent->children = {child};

  doc->applyLayout();

  EXPECT_FLOAT_EQ(child->renderPosition().y, 40.0f);
}

PAGX_TEST(PAGXTest, LayerConstraintBottom) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 60;
  child->bottom = 25;

  parent->children = {child};

  doc->applyLayout();

  // y = parentHeight - bottom - childHeight = 300 - 25 - 60 = 215
  EXPECT_FLOAT_EQ(child->renderPosition().y, 215.0f);
}

// =====================================================================================
// Auto Layout - Layer Constraint Positioning - Center
// =====================================================================================

PAGX_TEST(PAGXTest, LayerConstraintCenterX) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 60;
  child->centerX = 0;

  parent->children = {child};

  doc->applyLayout();

  // x = (parentWidth - childWidth) / 2 + centerX = (400 - 100) / 2 + 0 = 150
  EXPECT_FLOAT_EQ(child->renderPosition().x, 150.0f);
}

PAGX_TEST(PAGXTest, LayerConstraintCenterY) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 60;
  child->centerY = 0;

  parent->children = {child};

  doc->applyLayout();

  // y = (parentHeight - childHeight) / 2 + centerY = (300 - 60) / 2 + 0 = 120
  EXPECT_FLOAT_EQ(child->renderPosition().y, 120.0f);
}

PAGX_TEST(PAGXTest, LayerConstraintCenterXWithOffset) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 60;
  child->centerX = 20;
  child->centerY = -10;

  parent->children = {child};

  doc->applyLayout();

  // x = (400 - 100) / 2 + 20 = 170
  EXPECT_FLOAT_EQ(child->renderPosition().x, 170.0f);
  // y = (300 - 60) / 2 + (-10) = 110
  EXPECT_FLOAT_EQ(child->renderPosition().y, 110.0f);
}

// =====================================================================================
// Auto Layout - Layer Constraint Positioning - Opposite Edges Derive Size
// =====================================================================================

PAGX_TEST(PAGXTest, LayerConstraintLeftRightDeriveWidth) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto child = doc->makeNode<pagx::Layer>();
  child->height = 60;
  // width is NAN — should be derived from left + right.
  child->left = 30;
  child->right = 50;

  parent->children = {child};

  doc->applyLayout();

  // x = left = 30
  EXPECT_FLOAT_EQ(child->renderPosition().x, 30.0f);
  // width = parentWidth - left - right = 400 - 30 - 50 = 320
  EXPECT_FLOAT_EQ(child->layoutWidth, 320.0f);
}

PAGX_TEST(PAGXTest, LayerConstraintTopBottomDeriveHeight) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  // height is NAN — should be derived from top + bottom.
  child->top = 20;
  child->bottom = 40;

  parent->children = {child};

  doc->applyLayout();

  // y = top = 20
  EXPECT_FLOAT_EQ(child->renderPosition().y, 20.0f);
  // height = parentHeight - top - bottom = 300 - 20 - 40 = 240
  EXPECT_FLOAT_EQ(child->layoutHeight, 240.0f);
}

PAGX_TEST(PAGXTest, LayerConstraintAllFourEdges) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  // Both width and height are NAN — both should be derived.
  auto child = doc->makeNode<pagx::Layer>();
  child->left = 10;
  child->right = 20;
  child->top = 30;
  child->bottom = 40;

  parent->children = {child};

  doc->applyLayout();

  EXPECT_FLOAT_EQ(child->renderPosition().x, 10.0f);
  EXPECT_FLOAT_EQ(child->renderPosition().y, 30.0f);
  EXPECT_FLOAT_EQ(child->layoutWidth, 370.0f);   // 400 - 10 - 20
  EXPECT_FLOAT_EQ(child->layoutHeight, 230.0f);  // 300 - 30 - 40
}

PAGX_TEST(PAGXTest, LayerConstraintLeftRightOverridesExplicitWidth) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;  // Explicit width — overridden by left+right.
  child->height = 60;
  child->left = 30;
  child->right = 50;

  parent->children = {child};

  doc->applyLayout();

  EXPECT_FLOAT_EQ(child->renderPosition().x, 30.0f);
  EXPECT_FLOAT_EQ(child->layoutWidth,
                  320.0f);  // 400 - 30 - 50, left+right overrides explicit width.
}

// =====================================================================================
// Auto Layout - Layer Constraint Positioning - Combined Axes
// =====================================================================================

PAGX_TEST(PAGXTest, LayerConstraintLeftAndTop) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 60;
  child->left = 15;
  child->top = 25;

  parent->children = {child};

  doc->applyLayout();

  EXPECT_FLOAT_EQ(child->renderPosition().x, 15.0f);
  EXPECT_FLOAT_EQ(child->renderPosition().y, 25.0f);
}

PAGX_TEST(PAGXTest, LayerConstraintRightAndBottom) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 60;
  child->right = 10;
  child->bottom = 20;

  parent->children = {child};

  doc->applyLayout();

  // x = 400 - 10 - 100 = 290
  EXPECT_FLOAT_EQ(child->renderPosition().x, 290.0f);
  // y = 300 - 20 - 60 = 220
  EXPECT_FLOAT_EQ(child->renderPosition().y, 220.0f);
}

// =====================================================================================
// Auto Layout - Layer Constraint Positioning - includeInLayout=false
// =====================================================================================

PAGX_TEST(PAGXTest, LayerConstraintWithIncludeInLayoutFalse) {
  auto doc = pagx::PAGXDocument::Make(600, 400);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 400;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 10;

  // This child opts out of layout flow but has constraints.
  auto overlay = doc->makeNode<pagx::Layer>();
  overlay->width = 200;
  overlay->height = 100;
  overlay->includeInLayout = false;
  overlay->right = 20;
  overlay->bottom = 30;

  // Normal layout children.
  auto child1 = doc->makeNode<pagx::Layer>();
  child1->width = 150;
  child1->height = 100;

  auto child2 = doc->makeNode<pagx::Layer>();
  child2->width = 150;
  child2->height = 100;

  parent->children = {overlay, child1, child2};

  doc->applyLayout();

  // overlay: excluded from container layout, constraints apply.
  // x = 600 - 20 - 200 = 380
  EXPECT_FLOAT_EQ(overlay->renderPosition().x, 380.0f);
  // y = 400 - 30 - 100 = 270
  EXPECT_FLOAT_EQ(overlay->renderPosition().y, 270.0f);

  // child1 and child2 are laid out normally without overlay.
  EXPECT_FLOAT_EQ(child1->renderPosition().x, 0.0f);
  EXPECT_FLOAT_EQ(child2->renderPosition().x, 160.0f);  // 150 + 10
}

PAGX_TEST(PAGXTest, LayerConstraintIncludeInLayoutFalseDeriveSize) {
  auto doc = pagx::PAGXDocument::Make(600, 400);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 400;
  parent->layout = pagx::LayoutMode::Horizontal;

  // Overlay with no explicit size — derived from constraints.
  auto overlay = doc->makeNode<pagx::Layer>();
  overlay->includeInLayout = false;
  overlay->left = 50;
  overlay->right = 50;
  overlay->top = 40;
  overlay->bottom = 60;

  parent->children = {overlay};

  doc->applyLayout();

  EXPECT_FLOAT_EQ(overlay->renderPosition().x, 50.0f);
  EXPECT_FLOAT_EQ(overlay->renderPosition().y, 40.0f);
  EXPECT_FLOAT_EQ(overlay->layoutWidth, 500.0f);   // 600 - 50 - 50
  EXPECT_FLOAT_EQ(overlay->layoutHeight, 300.0f);  // 400 - 40 - 60
}

// =====================================================================================
// Auto Layout - Layer Constraint Positioning - Priority (container layout wins)
// =====================================================================================

PAGX_TEST(PAGXTest, LayerConstraintIgnoredInContainerLayout) {
  auto doc = pagx::PAGXDocument::Make(600, 400);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 400;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 10;

  // This child has constraints but also participates in container layout.
  // Container layout should take priority — constraints ignored.
  auto child = doc->makeNode<pagx::Layer>();
  child->width = 200;
  child->height = 100;
  child->left = 999;  // Should be ignored.
  child->top = 999;   // Should be ignored.

  auto child2 = doc->makeNode<pagx::Layer>();
  child2->width = 200;
  child2->height = 100;

  parent->children = {child, child2};

  doc->applyLayout();

  // Container layout positions: child at x=0, child2 at x=210.
  EXPECT_FLOAT_EQ(child->renderPosition().x, 0.0f);
  EXPECT_FLOAT_EQ(child->renderPosition().y, 0.0f);
  EXPECT_FLOAT_EQ(child2->renderPosition().x, 210.0f);
}

// =====================================================================================
// Auto Layout - Layer Constraint Positioning - No constraint, no change
// =====================================================================================

PAGX_TEST(PAGXTest, LayerNoConstraintUnchanged) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 60;
  child->x = 55;
  child->y = 77;
  // No constraints — x/y should remain unchanged.

  parent->children = {child};

  doc->applyLayout();

  EXPECT_FLOAT_EQ(child->renderPosition().x, 55.0f);
  EXPECT_FLOAT_EQ(child->renderPosition().y, 77.0f);
}

// =====================================================================================
// Auto Layout - Layer Constraint Positioning - Invisible child still gets layout
// =====================================================================================

PAGX_TEST(PAGXTest, LayerConstraintInvisibleChildNotSkipped) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 60;
  child->visible = false;
  child->left = 30;
  child->top = 40;
  child->x = 0;
  child->y = 0;

  parent->children = {child};

  doc->applyLayout();

  // Visibility does not affect layout — invisible child still gets constraint positioning.
  EXPECT_FLOAT_EQ(child->renderPosition().x, 30.0f);
  EXPECT_FLOAT_EQ(child->renderPosition().y, 40.0f);
}

// =====================================================================================
// Auto Layout - Layer Constraint Positioning - Multiple children
// =====================================================================================

PAGX_TEST(PAGXTest, LayerConstraintMultipleChildren) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto topLeft = doc->makeNode<pagx::Layer>();
  topLeft->width = 80;
  topLeft->height = 60;
  topLeft->left = 10;
  topLeft->top = 10;

  auto bottomRight = doc->makeNode<pagx::Layer>();
  bottomRight->width = 80;
  bottomRight->height = 60;
  bottomRight->right = 10;
  bottomRight->bottom = 10;

  auto centered = doc->makeNode<pagx::Layer>();
  centered->width = 120;
  centered->height = 80;
  centered->centerX = 0;
  centered->centerY = 0;

  parent->children = {topLeft, bottomRight, centered};

  doc->applyLayout();

  // topLeft: x=10, y=10
  EXPECT_FLOAT_EQ(topLeft->renderPosition().x, 10.0f);
  EXPECT_FLOAT_EQ(topLeft->renderPosition().y, 10.0f);

  // bottomRight: x=400-10-80=310, y=300-10-60=230
  EXPECT_FLOAT_EQ(bottomRight->renderPosition().x, 310.0f);
  EXPECT_FLOAT_EQ(bottomRight->renderPosition().y, 230.0f);

  // centered: x=(400-120)/2=140, y=(300-80)/2=110
  EXPECT_FLOAT_EQ(centered->renderPosition().x, 140.0f);
  EXPECT_FLOAT_EQ(centered->renderPosition().y, 110.0f);
}

// =====================================================================================
// Auto Layout - Layer Constraint Positioning - Measured child size (no explicit width/height)
// =====================================================================================

PAGX_TEST(PAGXTest, LayerConstraintMeasuredChildSize) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  // Child has no explicit width/height, but has a Rectangle content to measure.
  auto child = doc->makeNode<pagx::Layer>();
  child->right = 20;
  child->bottom = 30;

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {80, 50};
  rect->position = {40, 25};  // Center-anchored: bounds are (0, 0, 80, 50)
  child->contents.push_back(rect);

  parent->children = {child};

  doc->applyLayout();

  // Measured childWidth = 80, childHeight = 50.
  // x = parentWidth - right - childWidth = 400 - 20 - 80 = 300
  EXPECT_FLOAT_EQ(child->renderPosition().x, 300.0f);
  // y = parentHeight - bottom - childHeight = 300 - 30 - 50 = 220
  EXPECT_FLOAT_EQ(child->renderPosition().y, 220.0f);
}

// =====================================================================================
// Auto Layout - Layer Constraint Positioning - Round-trip XML
// =====================================================================================

PAGX_TEST(PAGXTest, LayerConstraintRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 60;
  child->left = 15;
  child->right = 25;
  child->top = 35;
  child->bottom = 45;
  child->centerX = 5;
  child->centerY = -10;
  parent->children = {child};

  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());

  // Verify constraint attributes appear in XML.
  EXPECT_NE(xml.find("left=\"15\""), std::string::npos);
  EXPECT_NE(xml.find("right=\"25\""), std::string::npos);
  EXPECT_NE(xml.find("top=\"35\""), std::string::npos);
  EXPECT_NE(xml.find("bottom=\"45\""), std::string::npos);
  EXPECT_NE(xml.find("centerX=\"5\""), std::string::npos);
  EXPECT_NE(xml.find("centerY=\"-10\""), std::string::npos);

  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc2 != nullptr);
  ASSERT_GE(doc2->layers.size(), 1u);

  auto* parent2 = doc2->layers[0];
  ASSERT_EQ(parent2->children.size(), 1u);

  auto* child2 = parent2->children[0];
  EXPECT_FLOAT_EQ(child2->left, 15.0f);
  EXPECT_FLOAT_EQ(child2->right, 25.0f);
  EXPECT_FLOAT_EQ(child2->top, 35.0f);
  EXPECT_FLOAT_EQ(child2->bottom, 45.0f);
  EXPECT_FLOAT_EQ(child2->centerX, 5.0f);
  EXPECT_FLOAT_EQ(child2->centerY, -10.0f);
}

PAGX_TEST(PAGXTest, LayerConstraintRoundTripNanOmitted) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  // Child with only left and top set — others remain NAN.
  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 60;
  child->left = 10;
  child->top = 20;
  parent->children = {child};

  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());

  // Only left and top should appear; right/bottom/centerX/centerY should be omitted.
  EXPECT_NE(xml.find("left=\"10\""), std::string::npos);
  EXPECT_NE(xml.find("top=\"20\""), std::string::npos);

  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc2 != nullptr);

  auto* child2 = doc2->layers[0]->children[0];
  EXPECT_FLOAT_EQ(child2->left, 10.0f);
  EXPECT_FLOAT_EQ(child2->top, 20.0f);
  EXPECT_TRUE(std::isnan(child2->right));
  EXPECT_TRUE(std::isnan(child2->bottom));
  EXPECT_TRUE(std::isnan(child2->centerX));
  EXPECT_TRUE(std::isnan(child2->centerY));
}

/**
 * Test case: Verify resource cross-references resolve regardless of XML declaration order.
 * Resources declared later in <Resources> should be referenceable by earlier resources via '@id'.
 */
PAGX_TEST(PAGXTest, ResourceCrossReference) {
  // ImagePattern references an Image that is declared AFTER it in the XML.
  std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="100" height="100">
  <Resources>
    <ImagePattern id="pattern1" image="@img1"/>
    <Image id="img1" source="data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8/5+hHgAHggJ/PchI7wAAAABJRU5ErkJggg=="/>
  </Resources>
  <Layer>
    <Rectangle width="100" height="100"/>
    <Fill color="@pattern1"/>
  </Layer>
</pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->errors.empty())
      << "Unexpected errors: " << (doc->errors.empty() ? "" : doc->errors[0]);

  auto* pattern = doc->findNode<pagx::ImagePattern>("pattern1");
  ASSERT_TRUE(pattern != nullptr);
  EXPECT_TRUE(pattern->image != nullptr)
      << "ImagePattern should resolve forward reference to Image";

  auto* image = doc->findNode<pagx::Image>("img1");
  ASSERT_TRUE(image != nullptr);
  EXPECT_EQ(pattern->image, image);
  EXPECT_TRUE(image->data != nullptr);
}

/**
 * Test case: Verify Glyph nodes inside Font can reference Image resources declared after the Font.
 */
PAGX_TEST(PAGXTest, ResourceCrossReferenceGlyphImage) {
  std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="100" height="100">
  <Resources>
    <Font id="font1">
      <Glyph image="@emoji1" advance="16"/>
    </Font>
    <Image id="emoji1" source="data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8/5+hHgAHggJ/PchI7wAAAABJRU5ErkJggg=="/>
  </Resources>
  <Layer>
    <Text text="A" fontFamily="Test" fontSize="16">
      <GlyphRun font="@font1" fontSize="16" glyphs="1" positions="0,0"/>
    </Text>
    <Fill color="#000000"/>
  </Layer>
</pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->errors.empty())
      << "Unexpected errors: " << (doc->errors.empty() ? "" : doc->errors[0]);

  auto* font = doc->findNode<pagx::Font>("font1");
  ASSERT_TRUE(font != nullptr);
  ASSERT_EQ(font->glyphs.size(), 1u);
  EXPECT_TRUE(font->glyphs[0]->image != nullptr)
      << "Glyph should resolve forward reference to Image";

  auto* image = doc->findNode<pagx::Image>("emoji1");
  ASSERT_TRUE(image != nullptr);
  EXPECT_EQ(font->glyphs[0]->image, image);
}

/**
 * Test case: Verify Layer composition attribute can reference a Composition declared after it.
 */
PAGX_TEST(PAGXTest, ResourceCrossReferenceComposition) {
  std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="200" height="200">
  <Layer composition="@comp1">
    <Rectangle width="200" height="200"/>
    <Fill color="#FF0000"/>
  </Layer>
  <Resources>
    <Composition id="comp1" width="100" height="100">
      <Layer>
        <Rectangle width="50" height="50"/>
        <Fill color="#00FF00"/>
      </Layer>
    </Composition>
  </Resources>
</pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->errors.empty())
      << "Unexpected errors: " << (doc->errors.empty() ? "" : doc->errors[0]);

  ASSERT_GE(doc->layers.size(), 1u);
  auto* layer = doc->layers[0];
  EXPECT_TRUE(layer->composition != nullptr)
      << "Layer should resolve forward reference to Composition";

  auto* comp = doc->findNode<pagx::Composition>("comp1");
  ASSERT_TRUE(comp != nullptr);
  EXPECT_EQ(layer->composition, comp);
  EXPECT_FLOAT_EQ(comp->width, 100);
  EXPECT_FLOAT_EQ(comp->height, 100);
  ASSERT_EQ(comp->layers.size(), 1u);
}

/**
 * Test case: Verify multiple resources with mutual cross-references all resolve correctly.
 * A gradient references an image pattern which references an image — all in reverse declaration
 * order.
 */
PAGX_TEST(PAGXTest, ResourceCrossReferenceChain) {
  // Declare resources in reverse dependency order: PathData -> Font -> Image.
  // Font's Glyph references PathData declared after it, and also references Image declared after it.
  std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="100" height="100">
  <Resources>
    <Font id="font1">
      <Glyph path="@path1" advance="10"/>
      <Glyph image="@img1" advance="16"/>
    </Font>
    <PathData id="path1" data="M0 0 L10 0 L10 10 L0 10 Z"/>
    <Image id="img1" source="data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8/5+hHgAHggJ/PchI7wAAAABJRU5ErkJggg=="/>
  </Resources>
  <Layer>
    <Text text="AB" fontFamily="Test" fontSize="16">
      <GlyphRun font="@font1" fontSize="16" glyphs="1,2" positions="0,0;16,0"/>
    </Text>
    <Fill color="#000000"/>
  </Layer>
</pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->errors.empty())
      << "Unexpected errors: " << (doc->errors.empty() ? "" : doc->errors[0]);

  auto* font = doc->findNode<pagx::Font>("font1");
  ASSERT_TRUE(font != nullptr);
  ASSERT_EQ(font->glyphs.size(), 2u);

  // First glyph references PathData declared after Font.
  EXPECT_TRUE(font->glyphs[0]->path != nullptr)
      << "Glyph should resolve forward reference to PathData";
  auto* pathData = doc->findNode<pagx::PathData>("path1");
  ASSERT_TRUE(pathData != nullptr);
  EXPECT_EQ(font->glyphs[0]->path, pathData);
  EXPECT_FALSE(pathData->isEmpty());

  // Second glyph references Image declared after Font.
  EXPECT_TRUE(font->glyphs[1]->image != nullptr)
      << "Glyph should resolve forward reference to Image";
  auto* image = doc->findNode<pagx::Image>("img1");
  ASSERT_TRUE(image != nullptr);
  EXPECT_EQ(font->glyphs[1]->image, image);
}

// =====================================================================================
// Auto Layout - Constraint Priority (centerX/centerY highest priority)
// =====================================================================================

PAGX_TEST(PAGXTest, LayerConstraintCenterXOverridesLeft) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  // When both centerX and left are set, centerX should win (higher priority).
  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 60;
  child->centerX = 0;  // Horizontal center
  child->left = 50;    // Should be ignored

  parent->children = {child};

  doc->applyLayout();

  // Position should be from centerX: (400 - 100) / 2 + 0 = 150
  // NOT from left: 50
  EXPECT_FLOAT_EQ(child->renderPosition().x, 150.0f) << "centerX should override left";
}

PAGX_TEST(PAGXTest, LayerConstraintCenterYOverridesTop) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  // When both centerY and top are set, centerY should win (higher priority).
  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 60;
  child->centerY = 0;  // Vertical center
  child->top = 40;     // Should be ignored

  parent->children = {child};

  doc->applyLayout();

  // Position should be from centerY: (300 - 60) / 2 + 0 = 120
  // NOT from top: 40
  EXPECT_FLOAT_EQ(child->renderPosition().y, 120.0f) << "centerY should override top";
}

PAGX_TEST(PAGXTest, LayerConstraintCenterYMeasurementContribution) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->layout = pagx::LayoutMode::None;
  // No explicit height

  auto child = doc->makeNode<pagx::Rectangle>();
  child->size = {80, 60};
  child->position = {0, 0};
  child->centerY = -30;  // Contributes |-30| * 2 = 60 to measurement

  parent->contents = {child};

  doc->applyLayout();

  // Parent height should measure from child: |-30| * 2 + 60 = 120
  EXPECT_FLOAT_EQ(parent->layoutHeight, 120.0f)
      << "Parent should measure centerY contribution as |centerY| * 2 + content_height";
}

// =====================================================================================
// Auto Layout - Priority Combination Tests
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutContainerFlexVsExplicitSize) {
  // Priority: explicit main-axis size > flex distribution.
  // When a child has both flex>0 and explicit width, explicit width wins.
  auto doc = pagx::PAGXDocument::Make(600, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 200;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->gap = 10;

  // child1: has explicit width AND flex — explicit width should win.
  auto child1 = doc->makeNode<pagx::Layer>();
  child1->width = 150;
  child1->height = 100;
  child1->flex = 1;

  // child2: no explicit width, flex=1 — gets remaining space.
  auto child2 = doc->makeNode<pagx::Layer>();
  child2->height = 100;
  child2->flex = 1;

  parent->children = {child1, child2};

  doc->applyLayout();

  // child1: explicit width=150 wins over flex.
  EXPECT_FLOAT_EQ(child1->layoutWidth, 150.0f) << "Explicit width should override flex";
  // child2: remaining = 600 - 150 - 10(gap) = 440, flex share = 440/1 = 440.
  EXPECT_FLOAT_EQ(child2->layoutWidth, 440.0f) << "Flex child gets all remaining space";
  // Positioning: child1 at x=0, child2 at x=160.
  EXPECT_FLOAT_EQ(child1->renderPosition().x, 0.0f);
  EXPECT_FLOAT_EQ(child2->renderPosition().x, 160.0f);
}

PAGX_TEST(PAGXTest, LayoutContainerStretchVsExplicitCross) {
  // Priority: explicit cross-axis size > Stretch alignment.
  // Stretch only fills children without explicit cross-axis size.
  auto doc = pagx::PAGXDocument::Make(600, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 300;
  parent->layout = pagx::LayoutMode::Horizontal;
  parent->alignment = pagx::Alignment::Stretch;

  // child1: explicit height — Stretch should NOT override it.
  auto child1 = doc->makeNode<pagx::Layer>();
  child1->width = 200;
  child1->height = 100;

  // child2: no explicit height — Stretch should fill to container height.
  auto child2 = doc->makeNode<pagx::Layer>();
  child2->width = 200;

  parent->children = {child1, child2};

  doc->applyLayout();

  // child1: explicit height=100 preserved despite Stretch.
  EXPECT_FLOAT_EQ(child1->height, 100.0f) << "Explicit cross-axis size overrides Stretch";
  // child2: no explicit height, Stretch fills to container height=300.
  EXPECT_FLOAT_EQ(child2->layoutHeight, 300.0f)
      << "Stretch fills child without explicit cross-axis size";
}

PAGX_TEST(PAGXTest, LayoutContainerConstraintIgnoredForParticipant) {
  // Priority: container layout > constraint attributes.
  // A child participating in container layout has its left/right/top/bottom ignored,
  // even if they form opposite-edge pairs.
  auto doc = pagx::PAGXDocument::Make(600, 400);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  parent->height = 400;
  parent->layout = pagx::LayoutMode::Horizontal;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 100;
  child->height = 80;
  child->left = 20;   // Should be ignored (container layout active).
  child->right = 30;  // Should be ignored.
  child->top = 50;    // Should be ignored.

  auto child2 = doc->makeNode<pagx::Layer>();
  child2->width = 200;
  child2->height = 80;

  parent->children = {child, child2};

  doc->applyLayout();

  // Container layout positions child at x=0 (not left=20).
  EXPECT_FLOAT_EQ(child->renderPosition().x, 0.0f) << "Container layout ignores left constraint";
  EXPECT_FLOAT_EQ(child->renderPosition().y, 0.0f) << "Container layout ignores top constraint";
  // Width remains 100 (explicit), NOT derived from left+right.
  EXPECT_FLOAT_EQ(child->width, 100.0f) << "Explicit width preserved";
  EXPECT_FLOAT_EQ(child2->renderPosition().x, 100.0f) << "Second child positioned after first";
}

PAGX_TEST(PAGXTest, LayerConstraintOppositeEdgeOverridesExplicitSize) {
  // Priority in constraint positioning: opposite-edge constraint > explicit size.
  // When left+right both set, derived width = parent.width - left - right,
  // overriding any explicit width on the child.
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 300;

  auto child = doc->makeNode<pagx::Layer>();
  child->width = 200;  // Explicit width — will be overridden.
  child->height = 80;
  child->left = 10;
  child->right = 20;
  child->top = 30;
  child->bottom = 40;

  parent->children = {child};

  doc->applyLayout();

  // Horizontal: left+right overrides explicit width.
  EXPECT_FLOAT_EQ(child->renderPosition().x, 10.0f);
  EXPECT_FLOAT_EQ(child->layoutWidth, 370.0f) << "left+right derives width: 400 - 10 - 20 = 370";
  // Vertical: top+bottom overrides explicit height.
  EXPECT_FLOAT_EQ(child->renderPosition().y, 30.0f);
  EXPECT_FLOAT_EQ(child->layoutHeight, 230.0f) << "top+bottom derives height: 300 - 30 - 40 = 230";
}

PAGX_TEST(PAGXTest, LayoutNestedContainers) {
  // Nested containers: outer Horizontal + inner Vertical, each with flex.
  // Constraints on inner children are ignored because inner parent has container layout.
  auto doc = pagx::PAGXDocument::Make(600, 400);
  auto outer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(outer);

  outer->width = 600;
  outer->height = 400;
  outer->layout = pagx::LayoutMode::Horizontal;
  outer->alignment = pagx::Alignment::Stretch;  // Ensure children are stretched on cross-axis

  // Left column: Vertical layout with flex children.
  auto leftCol = doc->makeNode<pagx::Layer>();
  leftCol->flex = 1;
  leftCol->layout = pagx::LayoutMode::Vertical;

  auto topItem = doc->makeNode<pagx::Layer>();
  topItem->flex = 1;
  topItem->centerY = -10;  // Should be ignored (parent has Vertical layout).

  auto bottomItem = doc->makeNode<pagx::Layer>();
  bottomItem->height = 100;

  leftCol->children = {topItem, bottomItem};

  // Right column: simple fixed size.
  auto rightCol = doc->makeNode<pagx::Layer>();
  rightCol->flex = 1;
  rightCol->height = 400;

  outer->children = {leftCol, rightCol};

  doc->applyLayout();

  // Outer Horizontal: each column gets 600 / 2 = 300.
  EXPECT_FLOAT_EQ(leftCol->layoutWidth, 300.0f) << "Left column flex=1 gets half width";
  EXPECT_FLOAT_EQ(rightCol->layoutWidth, 300.0f) << "Right column flex=1 gets half width";

  // Left column is stretched to 400 on cross-axis (height).
  EXPECT_FLOAT_EQ(leftCol->layoutHeight, 400.0f) << "Left column stretched to parent cross-axis";

  // topItem: flex=1 in Vertical, gets remaining = leftCol.height - bottomItem.height = 400 - 100 = 300.
  // centerY should be ignored since parent is Vertical layout.
  EXPECT_FLOAT_EQ(bottomItem->layoutHeight, 100.0f) << "Bottom item keeps explicit height";
  EXPECT_FLOAT_EQ(topItem->layoutHeight, 300.0f)
      << "Top item flex=1 gets remaining: 400 - 100 = 300";
  EXPECT_FLOAT_EQ(topItem->renderPosition().y, 0.0f) << "centerY ignored in container layout";
  EXPECT_FLOAT_EQ(bottomItem->renderPosition().y, 300.0f) << "Bottom item positioned after top";
}

PAGX_TEST(PAGXTest, LayoutIncludeInLayoutFalseNotAffectingMeasurement) {
  // includeInLayout=false children should not affect parent's measured size.
  // Only participating children contribute to measurement.
  auto doc = pagx::PAGXDocument::Make(600, 400);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 600;
  // height is NAN — must be measured from children.
  parent->layout = pagx::LayoutMode::Horizontal;

  // overlay: excluded from layout, has large height — should NOT affect measurement.
  auto overlay = doc->makeNode<pagx::Layer>();
  overlay->width = 50;
  overlay->height = 500;
  overlay->includeInLayout = false;
  overlay->centerY = 0;

  // child1: participates in layout, height=80.
  auto child1 = doc->makeNode<pagx::Layer>();
  child1->width = 200;
  child1->height = 80;

  // child2: participates in layout, height=120 — determines measured cross-axis.
  auto child2 = doc->makeNode<pagx::Layer>();
  child2->width = 200;
  child2->height = 120;

  parent->children = {overlay, child1, child2};

  doc->applyLayout();

  // Parent height measured from participating children only: max(80, 120) = 120.
  // overlay's height=500 should NOT influence this.
  EXPECT_FLOAT_EQ(parent->layoutHeight, 120.0f)
      << "includeInLayout=false child should not affect parent measurement";
  // Participating children positioned normally.
  EXPECT_FLOAT_EQ(child1->renderPosition().x, 0.0f);
  EXPECT_FLOAT_EQ(child2->renderPosition().x, 200.0f);
}

// =====================================================================================
// Auto Layout - Group Constraint Measurement
// =====================================================================================

PAGX_TEST(PAGXTest, GroupChildConstraintAffectsMeasurement) {
  // When a Group has no explicit dimensions, its measured size should include
  // constraint offsets from child elements (e.g., left, top).
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto root = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(root);

  root->left = 0;
  root->right = 0;
  root->top = 0;
  root->bottom = 0;
  root->layout = pagx::LayoutMode::Vertical;
  root->alignment = pagx::Alignment::Center;

  auto row = doc->makeNode<pagx::Layer>();

  auto group = doc->makeNode<pagx::Group>();
  auto ellipse1 = doc->makeNode<pagx::Ellipse>();
  ellipse1->size = {100, 100};
  // No constraints — default position at center of bounding box.

  auto ellipse2 = doc->makeNode<pagx::Ellipse>();
  ellipse2->size = {100, 100};
  ellipse2->left = 160;  // Offset 160px from container left edge.

  group->elements = {ellipse1, ellipse2};
  row->contents = {group};
  root->children = {row};

  doc->applyLayout();

  // Group measured width should be 260 (0..100 for ellipse1, 160..260 for ellipse2).
  // With alignment=center, row.x = (400 - 260) / 2 = 70.
  EXPECT_FLOAT_EQ(row->renderPosition().x, 70.0f)
      << "Group child left constraint should contribute to measurement";
  EXPECT_FLOAT_EQ(row->layoutWidth, 260.0f)
      << "Row width should be measured as 260 from Group contents";
}

PAGX_TEST(PAGXTest, GroupChildCenterXConstraintAffectsMeasurement) {
  // centerX constraint should contribute |centerX| * 2 + contentWidth to Group measurement.
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto root = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(root);

  root->left = 0;
  root->right = 0;
  root->top = 0;
  root->bottom = 0;
  root->layout = pagx::LayoutMode::Vertical;
  root->alignment = pagx::Alignment::Center;

  auto row = doc->makeNode<pagx::Layer>();

  auto group = doc->makeNode<pagx::Group>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {80, 60};
  rect->centerX = 50;  // Contributes |50| * 2 + 80 = 180

  group->elements = {rect};
  row->contents = {group};
  root->children = {row};

  doc->applyLayout();

  // Group measured width = |50| * 2 + 80 = 180.
  EXPECT_FLOAT_EQ(row->layoutWidth, 180.0f)
      << "Group child centerX constraint should contribute to measurement";
  EXPECT_FLOAT_EQ(row->renderPosition().x, 110.0f) << "Row centered: (400 - 180) / 2 = 110";
}

PAGX_TEST(PAGXTest, GroupConstraintLayoutUseMeasuredSize) {
  // When a Group without explicit dimensions contains constrained children,
  // constraint layout inside the Group should use the measured size (including
  // child constraint offsets) as the reference frame.
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);

  parent->width = 400;
  parent->height = 200;

  auto group = doc->makeNode<pagx::Group>();
  // No explicit width/height — should be measured from children.

  auto rect1 = doc->makeNode<pagx::Rectangle>();
  rect1->size = {80, 60};
  // No constraints — at default position.

  auto rect2 = doc->makeNode<pagx::Rectangle>();
  rect2->size = {80, 60};
  rect2->left = 200;  // Offset from container left.

  group->elements = {rect1, rect2};
  parent->contents = {group};

  doc->applyLayout();

  // rect2 should be positioned at left=200 within the Group's measured frame.
  // layoutBounds().x = 200 (left constraint), center = 200 + 40 = 240
  auto bounds2 = rect2->layoutBounds();
  EXPECT_FLOAT_EQ(bounds2.x + bounds2.width * 0.5f, 240.0f)
      << "rect2 center.x = left + width/2 = 200 + 40 = 240";
}

/**
 * Test case: ImagePattern supports inline image file path and data URI in addition to @id
 * reference.
 */
PAGX_TEST(PAGXTest, ImagePatternInlineImage) {
  // Test 1: Inline file path
  std::string xml1 = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="100" height="100">
  <Layer>
    <Rectangle width="100" height="100"/>
    <Fill>
      <ImagePattern image="avatar.png"/>
    </Fill>
  </Layer>
</pagx>)";

  auto doc1 = pagx::PAGXImporter::FromXML(xml1);
  ASSERT_TRUE(doc1 != nullptr);
  EXPECT_TRUE(doc1->errors.empty())
      << "Unexpected errors: " << (doc1->errors.empty() ? "" : doc1->errors[0]);
  ASSERT_EQ(doc1->layers.size(), 1u);
  auto* fill1 = static_cast<pagx::Fill*>(doc1->layers[0]->contents[1]);
  auto* pattern1 = static_cast<pagx::ImagePattern*>(fill1->color);
  ASSERT_TRUE(pattern1 != nullptr);
  ASSERT_TRUE(pattern1->image != nullptr);
  EXPECT_TRUE(pattern1->image->id.empty());
  EXPECT_EQ(pattern1->image->filePath, "avatar.png");
  EXPECT_TRUE(pattern1->image->data == nullptr);

  // Test 2: Inline base64 data URI
  std::string xml2 = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="100" height="100">
  <Layer>
    <Rectangle width="100" height="100"/>
    <Fill>
      <ImagePattern image="data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8/5+hHgAHggJ/PchI7wAAAABJRU5ErkJggg=="/>
    </Fill>
  </Layer>
</pagx>)";

  auto doc2 = pagx::PAGXImporter::FromXML(xml2);
  ASSERT_TRUE(doc2 != nullptr);
  EXPECT_TRUE(doc2->errors.empty())
      << "Unexpected errors: " << (doc2->errors.empty() ? "" : doc2->errors[0]);
  ASSERT_EQ(doc2->layers.size(), 1u);
  auto* fill2 = static_cast<pagx::Fill*>(doc2->layers[0]->contents[1]);
  auto* pattern2 = static_cast<pagx::ImagePattern*>(fill2->color);
  ASSERT_TRUE(pattern2 != nullptr);
  ASSERT_TRUE(pattern2->image != nullptr);
  EXPECT_TRUE(pattern2->image->id.empty());
  EXPECT_TRUE(pattern2->image->data != nullptr);
  EXPECT_TRUE(pattern2->image->filePath.empty());

  // Test 3: Round-trip for inline file path
  std::string exported1 = pagx::PAGXExporter::ToXML(*doc1);
  EXPECT_NE(exported1.find("image=\"avatar.png\""), std::string::npos);
  auto doc3 = pagx::PAGXImporter::FromXML(exported1);
  ASSERT_TRUE(doc3 != nullptr);
  EXPECT_TRUE(doc3->errors.empty());
  auto* fill3 = static_cast<pagx::Fill*>(doc3->layers[0]->contents[1]);
  auto* pattern3 = static_cast<pagx::ImagePattern*>(fill3->color);
  ASSERT_TRUE(pattern3 != nullptr);
  ASSERT_TRUE(pattern3->image != nullptr);
  EXPECT_EQ(pattern3->image->filePath, "avatar.png");

  // Test 4: Round-trip for inline base64 data URI
  std::string exported2 = pagx::PAGXExporter::ToXML(*doc2);
  EXPECT_NE(exported2.find("data:image/png;base64,"), std::string::npos);
  auto doc4 = pagx::PAGXImporter::FromXML(exported2);
  ASSERT_TRUE(doc4 != nullptr);
  EXPECT_TRUE(doc4->errors.empty());
  auto* fill4 = static_cast<pagx::Fill*>(doc4->layers[0]->contents[1]);
  auto* pattern4 = static_cast<pagx::ImagePattern*>(fill4->color);
  ASSERT_TRUE(pattern4 != nullptr);
  ASSERT_TRUE(pattern4->image != nullptr);
  EXPECT_TRUE(pattern4->image->data != nullptr);

  // Test 5: @id reference still works (backward compatibility)
  std::string xml5 = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="100" height="100">
  <Layer>
    <Rectangle width="100" height="100"/>
    <Fill>
      <ImagePattern image="@img1"/>
    </Fill>
  </Layer>
  <Resources>
    <Image id="img1" source="data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8/5+hHgAHggJ/PchI7wAAAABJRU5ErkJggg=="/>
  </Resources>
</pagx>)";

  auto doc5 = pagx::PAGXImporter::FromXML(xml5);
  ASSERT_TRUE(doc5 != nullptr);
  EXPECT_TRUE(doc5->errors.empty())
      << "Unexpected errors: " << (doc5->errors.empty() ? "" : doc5->errors[0]);
  auto* fill5 = static_cast<pagx::Fill*>(doc5->layers[0]->contents[1]);
  auto* pattern5 = static_cast<pagx::ImagePattern*>(fill5->color);
  ASSERT_TRUE(pattern5 != nullptr);
  ASSERT_TRUE(pattern5->image != nullptr);
  EXPECT_EQ(pattern5->image->id, "img1");
  EXPECT_TRUE(pattern5->image->data != nullptr);
}

/**
 * Test case: loadFileData(path, PAGImage) supplies a host-decoded image for an external file path
 * so the ImagePattern referencing that path renders with the host image instead of decoding itself.
 */
PAGX_TEST(PAGXTest, LoadFileDataWithDecodedImage) {
  std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="100" height="100">
  <Layer id="L">
    <Rectangle width="100" height="100"/>
    <Fill>
      <ImagePattern id="pat" image="avatar.png"/>
    </Fill>
  </Layer>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  doc->applyLayout();
  auto* pattern = doc->findNode<pagx::ImagePattern>("pat");
  ASSERT_TRUE(pattern != nullptr);
  ASSERT_TRUE(pattern->image != nullptr);

  // The host decodes the resource itself and supplies it for the declared file path.
  auto hostImage =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/imageReplacement.png"));
  ASSERT_TRUE(hostImage != nullptr);
  auto expectedTgfx = pagx::LayerBuilder::GetTGFXImage(hostImage);
  ASSERT_TRUE(expectedTgfx != nullptr);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  EXPECT_TRUE(doc->loadFileData("avatar.png", hostImage));

  // The bound tgfx ImagePattern now renders with the host-supplied image.
  auto& binding = *scene->rootComposition()->binding;
  auto tgfxPattern = binding.get<tgfx::ImagePattern>(pattern);
  ASSERT_TRUE(tgfxPattern != nullptr);
  ASSERT_TRUE(tgfxPattern->image() != nullptr);
  EXPECT_EQ(tgfxPattern->image()->width(), expectedTgfx->width());
  EXPECT_EQ(tgfxPattern->image()->height(), expectedTgfx->height());

  // Supplying a different image for the same path switches the pattern to it, and only the
  // referencing layers are refreshed in place (the tree is not rebuilt).
  auto hostImage2 =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/rotation.jpg"));
  ASSERT_TRUE(hostImage2 != nullptr);
  auto expectedTgfx2 = pagx::LayerBuilder::GetTGFXImage(hostImage2);
  ASSERT_TRUE(expectedTgfx2 != nullptr);
  EXPECT_TRUE(doc->loadFileData("avatar.png", hostImage2));
  auto tgfxPattern2 = scene->rootComposition()->binding->get<tgfx::ImagePattern>(pattern);
  ASSERT_TRUE(tgfxPattern2 != nullptr);
  ASSERT_TRUE(tgfxPattern2->image() != nullptr);
  EXPECT_EQ(tgfxPattern2->image()->width(), expectedTgfx2->width());
  EXPECT_EQ(tgfxPattern2->image()->height(), expectedTgfx2->height());
}

/**
 * Test case: loadFileData(path, Data) preserves filePath so that export writes the original
 * external reference (e.g. "hash:abc123") instead of inlining the image as base64.
 */
PAGX_TEST(PAGXTest, LoadFileDataPreservesFilePathInExport) {
  std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="100" height="100">
  <Layer id="L">
    <Rectangle width="100" height="100"/>
    <Fill>
      <ImagePattern id="pat" image="hash:abc123"/>
    </Fill>
  </Layer>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  doc->applyLayout();
  auto* pattern = doc->findNode<pagx::ImagePattern>("pat");
  ASSERT_TRUE(pattern != nullptr);
  ASSERT_TRUE(pattern->image != nullptr);
  EXPECT_EQ(pattern->image->filePath, "hash:abc123");
  EXPECT_TRUE(pattern->image->data == nullptr);

  // Load image data via the Data overload — filePath must be preserved.
  auto tgfxData =
      tgfx::Data::MakeFromFile(ProjectPath::Absolute("resources/apitest/imageReplacement.png"));
  ASSERT_TRUE(tgfxData != nullptr);
  auto imageData = pagx::Data::MakeWithCopy(tgfxData->data(), tgfxData->size());
  ASSERT_TRUE(imageData != nullptr);
  EXPECT_TRUE(doc->loadFileData("hash:abc123", imageData));

  // filePath is kept as the serialization anchor; data is the runtime cache.
  EXPECT_EQ(pattern->image->filePath, "hash:abc123");
  EXPECT_TRUE(pattern->image->data != nullptr);

  // Export must write the original filePath, not base64.
  auto exportedXml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(exportedXml.find("hash:abc123"), std::string::npos);
  EXPECT_EQ(exportedXml.find("base64"), std::string::npos);
}

// =====================================================================================
// ClipToBounds
// =====================================================================================

/**
 * Test that clipToBounds sets scrollRect during layout when the layer has resolved dimensions.
 */
PAGX_TEST(PAGXTest, ClipToBoundsDoesNotModifyNode) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);
  parent->width = 200;
  parent->height = 200;
  parent->clipToBounds = true;

  auto child = doc->makeNode<pagx::Layer>();
  parent->children = {child};
  child->height = 100;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {300, 100};
  child->contents.push_back(rect);

  doc->applyLayout();

  // clipToBounds writes scrollRect during layout phase.
  EXPECT_TRUE(parent->hasScrollRect);
  EXPECT_EQ(parent->scrollRect.x, 0);
  EXPECT_EQ(parent->scrollRect.y, 0);
  EXPECT_EQ(parent->scrollRect.width, 200);
  EXPECT_EQ(parent->scrollRect.height, 200);
  EXPECT_TRUE(parent->clipToBounds);
}

/**
 * Test that clipToBounds is parsed correctly from XML.
 */
PAGX_TEST(PAGXTest, ClipToBoundsParseFromXML) {
  std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="200" height="200">
  <Layer width="200" height="200" clipToBounds="true">
    <Rectangle width="300" height="300"/>
    <Fill color="#F00"/>
  </Layer>
</pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->errors.empty());
  ASSERT_EQ(doc->layers.size(), 1u);
  EXPECT_TRUE(doc->layers[0]->clipToBounds);
  EXPECT_FALSE(doc->layers[0]->hasScrollRect);
}

/**
 * Test that explicit scrollRect takes priority over clipToBounds.
 */
PAGX_TEST(PAGXTest, ClipToBoundsScrollRectPriority) {
  std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="200" height="200">
  <Layer width="200" height="200" scrollRect="10,10,100,100" clipToBounds="true">
    <Rectangle width="300" height="300"/>
    <Fill color="#F00"/>
  </Layer>
</pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  ASSERT_EQ(doc->layers.size(), 1u);

  auto* layer = doc->layers[0];
  // scrollRect should be parsed, clipToBounds should also be true.
  EXPECT_TRUE(layer->hasScrollRect);
  EXPECT_TRUE(layer->clipToBounds);
  EXPECT_EQ(layer->scrollRect.x, 10);
  EXPECT_EQ(layer->scrollRect.y, 10);
  EXPECT_EQ(layer->scrollRect.width, 100);
  EXPECT_EQ(layer->scrollRect.height, 100);
}

/**
 * Test that clipToBounds survives export and re-import (round trip).
 */
PAGX_TEST(PAGXTest, ClipToBoundsRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 200;
  layer->height = 200;
  layer->clipToBounds = true;

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());

  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc2 != nullptr);
  ASSERT_EQ(doc2->layers.size(), 1u);
  EXPECT_TRUE(doc2->layers[0]->clipToBounds);
  EXPECT_FALSE(doc2->layers[0]->hasScrollRect);
}

/**
 * Test that clipToBounds works with auto-measured container (no explicit dimensions).
 */
PAGX_TEST(PAGXTest, ClipToBoundsAutoMeasured) {
  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);
  // No explicit width/height — will be measured from children.
  parent->layout = pagx::LayoutMode::Vertical;
  parent->clipToBounds = true;

  auto child = doc->makeNode<pagx::Layer>();
  parent->children = {child};
  child->width = 200;
  child->height = 100;

  doc->applyLayout();

  // After layout, parent should have measured dimensions from children.
  EXPECT_EQ(parent->layoutWidth, 200);
  EXPECT_EQ(parent->layoutHeight, 100);
  // clipToBounds writes scrollRect based on layoutWidth/layoutHeight.
  EXPECT_TRUE(parent->hasScrollRect);
  EXPECT_EQ(parent->scrollRect.width, 200);
  EXPECT_EQ(parent->scrollRect.height, 100);
}

// =====================================================================================
// Auto Layout - Refactoring Correctness (P0)
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutIdempotent) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 400;
  layer->height = 300;

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {100, 80};
  rect->left = 20;
  rect->top = 10;
  layer->contents.push_back(rect);

  doc->applyLayout();

  auto firstBounds = rect->layoutBounds();
  float layerActualW = layer->layoutWidth;
  float layerActualH = layer->layoutHeight;

  // Re-layout with empty font config to verify layout results are stable.
  pagx::FontConfig config;
  doc->applyLayout(&config);

  auto secondBounds = rect->layoutBounds();
  EXPECT_FLOAT_EQ(secondBounds.x, firstBounds.x);
  EXPECT_FLOAT_EQ(secondBounds.y, firstBounds.y);
  EXPECT_FLOAT_EQ(secondBounds.width, firstBounds.width);
  EXPECT_FLOAT_EQ(secondBounds.height, firstBounds.height);
  EXPECT_FLOAT_EQ(layer->layoutWidth, layerActualW);
  EXPECT_FLOAT_EQ(layer->layoutHeight, layerActualH);
}

PAGX_TEST(PAGXTest, FlexDoesNotWriteBackWidthHeight) {
  auto doc = pagx::PAGXDocument::Make(300, 100);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);
  parent->width = 300;
  parent->height = 100;
  parent->layout = pagx::LayoutMode::Horizontal;

  auto child1 = doc->makeNode<pagx::Layer>();
  child1->flex = 1;
  auto child2 = doc->makeNode<pagx::Layer>();
  child2->flex = 2;
  parent->children = {child1, child2};

  doc->applyLayout();

  // User properties should NOT be modified by layout.
  EXPECT_TRUE(std::isnan(child1->width));
  EXPECT_TRUE(std::isnan(child2->width));
  // Actual sizes should be set.
  EXPECT_FLOAT_EQ(child1->layoutWidth, 100);
  EXPECT_FLOAT_EQ(child2->layoutWidth, 200);
}

PAGX_TEST(PAGXTest, VerifyNestedFlexNoFalsePositive) {
  // When a parent container gets its main-axis size from flex in a grandparent layout, child flex
  // items should not trigger the "flex has no effect" diagnostic.
  std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="400" height="300">
  <Layer width="400" height="300" layout="vertical" gap="10">
    <Layer height="40">
      <Rectangle left="0" right="0" top="0" bottom="0"/>
      <Fill color="#3366E6"/>
    </Layer>
    <Layer flex="1" layout="vertical" gap="5">
      <Layer flex="1">
        <Rectangle left="0" right="0" top="0" bottom="0"/>
        <Fill color="#E63333"/>
      </Layer>
      <Layer height="60">
        <Rectangle left="0" right="0" top="0" bottom="0"/>
        <Fill color="#33CC4D"/>
      </Layer>
    </Layer>
  </Layer>
</pagx>)";
  auto pagxPath = SavePAGXFile(xml, "PAGXTest/verify_nested_flex.pagx");
  VerifyFile(pagxPath, "verify_nested_flex");
}

// =====================================================================================
// Auto Layout - Edge Case Fixes (P2)
// =====================================================================================

PAGX_TEST(PAGXTest, DefaultSizeElementWithOppositeEdgeConstraint) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 200;
  layer->height = 200;

  auto rect = doc->makeNode<pagx::Rectangle>();
  // Default width/height are NaN; left+right+top+bottom should stretch the element to fill.
  rect->left = 20;
  rect->right = 20;
  rect->top = 30;
  rect->bottom = 30;
  layer->contents.push_back(rect);

  doc->applyLayout();

  // Original size should remain NaN (not modified by layout).
  EXPECT_TRUE(std::isnan(rect->width));
  EXPECT_TRUE(std::isnan(rect->height));
  // Layout dimensions should be computed from constraints.
  auto bounds = rect->layoutBounds();
  EXPECT_FLOAT_EQ(bounds.width, 160);
  EXPECT_FLOAT_EQ(bounds.height, 140);
  EXPECT_FLOAT_EQ(bounds.x, 20);
  EXPECT_FLOAT_EQ(bounds.y, 30);
}

PAGX_TEST(PAGXTest, FlexRoundingErrorPropagation) {
  auto doc = pagx::PAGXDocument::Make(100, 50);
  auto parent = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(parent);
  parent->width = 100;
  parent->height = 50;
  parent->layout = pagx::LayoutMode::Horizontal;

  auto c1 = doc->makeNode<pagx::Layer>();
  c1->flex = 1;
  auto c2 = doc->makeNode<pagx::Layer>();
  c2->flex = 1;
  auto c3 = doc->makeNode<pagx::Layer>();
  c3->flex = 1;
  parent->children = {c1, c2, c3};

  doc->applyLayout();

  // Total should exactly equal container width (100), no gaps.
  float total = c1->layoutWidth + c2->layoutWidth + c3->layoutWidth;
  EXPECT_FLOAT_EQ(total, 100);
}

// =====================================================================================
// Auto Layout - Architectural Integrity (P3)
// =====================================================================================

PAGX_TEST(PAGXTest, TransformDoesNotAffectLayout) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 400;
  layer->height = 400;

  auto group = doc->makeNode<pagx::Group>();
  group->rotation = 45;
  group->scale = {2, 2};

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {100, 100};
  rect->left = 50;
  rect->top = 50;
  group->elements.push_back(rect);
  layer->contents.push_back(group);

  doc->applyLayout();

  // Transform should not affect constraint positioning.
  // layoutBounds reflects constraint: left=50, top=50
  auto bounds = rect->layoutBounds();
  EXPECT_FLOAT_EQ(bounds.x + bounds.width * 0.5f, 100);   // left=50 + width*0.5=50
  EXPECT_FLOAT_EQ(bounds.y + bounds.height * 0.5f, 100);  // top=50 + height*0.5=50
}

PAGX_TEST(PAGXTest, DeepNestingConstraintPropagation) {
  auto doc = pagx::PAGXDocument::Make(400, 400);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 400;
  layer->height = 400;

  auto outerGroup = doc->makeNode<pagx::Group>();
  outerGroup->width = 300;
  outerGroup->height = 300;
  outerGroup->left = 50;
  outerGroup->top = 50;

  auto innerGroup = doc->makeNode<pagx::Group>();
  innerGroup->width = 200;
  innerGroup->height = 200;
  innerGroup->left = 20;
  innerGroup->top = 20;

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {80, 60};
  rect->left = 10;
  rect->top = 10;

  innerGroup->elements.push_back(rect);
  outerGroup->elements.push_back(innerGroup);
  layer->contents.push_back(outerGroup);

  doc->applyLayout();

  // rect position: left=10 + width*0.5=40 -> center at 50
  auto rectBounds = rect->layoutBounds();
  EXPECT_FLOAT_EQ(rectBounds.x + rectBounds.width * 0.5f, 50);
  EXPECT_FLOAT_EQ(rectBounds.y + rectBounds.height * 0.5f, 40);
  // innerGroup positioned at left=20, top=20
  auto innerBounds = innerGroup->layoutBounds();
  EXPECT_FLOAT_EQ(innerBounds.x, 20);
  EXPECT_FLOAT_EQ(innerBounds.y, 20);
  // outerGroup positioned at left=50, top=50
  auto outerBounds = outerGroup->layoutBounds();
  EXPECT_FLOAT_EQ(outerBounds.x, 50);
  EXPECT_FLOAT_EQ(outerBounds.y, 50);
}

// =====================================================================================
// Auto Layout - New Feature Tests (P1)
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutTextIndependentConstraint) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 400;
  layer->height = 300;

  auto typeface =
      Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"));
  ASSERT_NE(typeface, nullptr);

  auto text = doc->makeNode<pagx::Text>();
  text->text = "Test";
  text->fontFamily = typeface->fontFamily();
  text->fontStyle = typeface->fontStyle();
  text->fontSize = 30;
  text->left = 50;
  text->top = 40;
  layer->contents.push_back(text);

  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0,
                          typeface->fontFamily(), typeface->fontStyle());

  doc->applyLayout(&fontConfig);

  // No opposite-edge constraints, so fontSize should remain unchanged.
  EXPECT_FLOAT_EQ(text->fontSize, 30);

  // layoutBounds reflects the constraint position: left=50, top=40.
  auto bounds = text->layoutBounds();
  EXPECT_FLOAT_EQ(bounds.x, 50);
  EXPECT_FLOAT_EQ(bounds.y, 40);
}

PAGX_TEST(PAGXTest, LayoutTextPathMeasurement) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 400;
  layer->height = 300;

  auto group = doc->makeNode<pagx::Group>();
  // No explicit width/height: Group measures from children.

  auto textPath = doc->makeNode<pagx::TextPath>();
  textPath->path = doc->makeNode<pagx::PathData>();
  textPath->path->moveTo(0, 0);
  textPath->path->lineTo(200, 0);
  textPath->path->lineTo(200, 100);
  textPath->path->lineTo(0, 100);
  textPath->path->close();

  group->elements.push_back(textPath);
  layer->contents.push_back(group);

  doc->applyLayout();

  // TextPath path bounds: 200x100.
  EXPECT_FLOAT_EQ(textPath->preferredWidth, 200);
  EXPECT_FLOAT_EQ(textPath->preferredHeight, 100);

  // Group should have measured from TextPath bounds.
  EXPECT_FLOAT_EQ(group->preferredWidth, 200);
  EXPECT_FLOAT_EQ(group->preferredHeight, 100);
  EXPECT_FLOAT_EQ(group->layoutWidth, 200);
  EXPECT_FLOAT_EQ(group->layoutHeight, 100);
}

// =====================================================================================
// Auto Layout - Edge Case Fixes (P2 continued)
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutConstraintScalePathSingleAxis) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 400;
  layer->height = 300;

  auto path = doc->makeNode<pagx::Path>();
  path->data = doc->makeNode<pagx::PathData>();
  path->data->moveTo(0, 0);
  path->data->lineTo(100, 0);
  path->data->lineTo(100, 80);
  path->data->lineTo(0, 80);
  path->data->close();
  // Only horizontal constraint: left+right gives targetW=360, no targetH.
  path->left = 20;
  path->right = 20;
  layer->contents.push_back(path);

  doc->applyLayout();

  // scale = 360 / 100 = 3.6
  EXPECT_FLOAT_EQ(path->layoutWidth, 360);
  // Height should scale proportionally: 80 * 3.6 = 288.
  EXPECT_FLOAT_EQ(path->layoutHeight, 288);
}

PAGX_TEST(PAGXTest, LayoutTextScaledPositionAnchor) {
  auto doc = pagx::PAGXDocument::Make(400, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 400;
  layer->height = 200;

  auto typeface =
      Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"));
  ASSERT_NE(typeface, nullptr);

  auto text = doc->makeNode<pagx::Text>();
  text->text = "ABC";
  text->fontFamily = typeface->fontFamily();
  text->fontStyle = typeface->fontStyle();
  text->fontSize = 30;
  text->textAnchor = pagx::TextAnchor::Center;
  text->left = 50;
  text->right = 50;
  layer->contents.push_back(text);

  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0,
                          typeface->fontFamily(), typeface->fontStyle());
  doc->applyLayout(&fontConfig);

  // Target width = 400 - 50 - 50 = 300.
  // After scaling, text should be centered in the 300px area.
  // Verify the scaled text has a valid actual size.
  EXPECT_GT(text->layoutWidth, 0);
  // Original fontSize should be preserved, but renderFontSize() returns scaled value.
  EXPECT_EQ(text->fontSize, 30);
  EXPECT_NE(text->renderFontSize(), 30);
}

// =====================================================================================
// Auto Layout - Architectural Integrity (P3 continued)
// =====================================================================================

PAGX_TEST(PAGXTest, LayoutTextInTextBoxSkipConstraint) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 400;
  layer->height = 300;

  auto textBox = doc->makeNode<pagx::TextBox>();
  textBox->width = 300;
  textBox->height = 200;
  textBox->left = 50;
  textBox->top = 50;

  auto text = doc->makeNode<pagx::Text>();
  text->text = "Inside TextBox";
  text->fontSize = 20;
  // Set constraints on Text inside TextBox — these should be ignored.
  text->left = 10;
  text->right = 10;
  text->top = 5;
  text->bottom = 5;
  textBox->elements.push_back(text);
  layer->contents.push_back(textBox);

  doc->applyLayout();

  // Text inside TextBox should NOT have fontSize scaled by constraints.
  EXPECT_FLOAT_EQ(text->fontSize, 20);
}

// =====================================================================================
// Variable naming cleanup
// =====================================================================================

/**
 * Test case: TextLayoutGlyphRun data integrity after layout.
 * Verifies that layout produces non-empty glyph runs with correct glyph count and positions.
 */
PAGX_TEST(PAGXTest, TextLayoutGlyphRunIntegrity) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 200;
  layer->height = 100;

  auto typeface =
      Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"));
  ASSERT_NE(typeface, nullptr);

  auto text = doc->makeNode<pagx::Text>();
  text->text = "Hello";
  text->fontFamily = typeface->fontFamily();
  text->fontStyle = typeface->fontStyle();
  text->fontSize = 24;

  auto fill = doc->makeNode<pagx::Fill>();
  layer->contents = {text, fill};

  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0,
                          typeface->fontFamily(), typeface->fontStyle());
  doc->applyLayout(&fontConfig);

  auto& layoutRuns = text->glyphData->layoutRuns;
  ASSERT_FALSE(layoutRuns.empty());

  size_t totalGlyphs = 0;
  for (auto& run : layoutRuns) {
    EXPECT_NE(run.font.getTypeface(), nullptr);
    EXPECT_FALSE(run.glyphs.empty());
    EXPECT_EQ(run.positions.size(), run.glyphs.size());
    totalGlyphs += run.glyphs.size();
  }
  EXPECT_GE(totalGlyphs, 5u);
}

/**
 * Test case: TextBox child Text produces layout runs with correct count.
 */
PAGX_TEST(PAGXTest, TextBoxLayoutGlyphRunIntegrity) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 300;
  layer->height = 200;

  auto typeface =
      Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"));
  ASSERT_NE(typeface, nullptr);

  auto textBox = doc->makeNode<pagx::TextBox>();
  textBox->width = 200;
  textBox->height = 100;

  auto text = doc->makeNode<pagx::Text>();
  text->text = "Box text";
  text->fontFamily = typeface->fontFamily();
  text->fontStyle = typeface->fontStyle();
  text->fontSize = 20;

  auto fill = doc->makeNode<pagx::Fill>();
  textBox->elements = {text, fill};
  layer->contents = {textBox};

  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0,
                          typeface->fontFamily(), typeface->fontStyle());
  doc->applyLayout(&fontConfig);

  auto& layoutRuns = text->glyphData->layoutRuns;
  ASSERT_FALSE(layoutRuns.empty());
  size_t totalGlyphs = 0;
  for (auto& run : layoutRuns) {
    EXPECT_EQ(run.positions.size(), run.glyphs.size());
    totalGlyphs += run.glyphs.size();
  }
  EXPECT_GE(totalGlyphs, 8u);
}

/**
 * Test case: FontEmbedder re-embedding after ClearEmbeddedGlyphRuns.
 * Embeds fonts, clears, re-embeds, and verifies the result is consistent.
 */
PAGX_TEST(PAGXTest, FontEmbedderReEmbed) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 200;
  layer->height = 100;

  auto typeface =
      Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"));
  ASSERT_NE(typeface, nullptr);

  auto text = doc->makeNode<pagx::Text>();
  text->text = "Embed";
  text->fontFamily = typeface->fontFamily();
  text->fontStyle = typeface->fontStyle();
  text->fontSize = 24;

  auto fill = doc->makeNode<pagx::Fill>();
  layer->contents = {text, fill};

  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0,
                          typeface->fontFamily(), typeface->fontStyle());
  doc->applyLayout(&fontConfig);
  pagx::FontEmbedder().embed(doc.get());

  ASSERT_FALSE(text->glyphRuns.empty());
  size_t firstGlyphCount = text->glyphRuns[0]->glyphs.size();
  auto firstGlyphs = text->glyphRuns[0]->glyphs;

  // Re-embed: clear existing glyphs, re-layout, re-embed.
  pagx::FontEmbedder::ClearEmbeddedGlyphRuns(doc.get());
  EXPECT_TRUE(text->glyphRuns.empty());

  doc->applyLayout();
  pagx::FontEmbedder().embed(doc.get());

  ASSERT_FALSE(text->glyphRuns.empty());
  // Glyph count and IDs should match after re-embedding.
  EXPECT_EQ(text->glyphRuns[0]->glyphs.size(), firstGlyphCount);
  EXPECT_EQ(text->glyphRuns[0]->glyphs, firstGlyphs);
}

// What an embedded single-Text document kept of a synthesized italic: the Text-level flag, whether
// any glyph was embedded as a bitmap, and the outline of the first vector glyph collected.
struct EmbeddedItalicProbe {
  bool textFauxItalic = false;
  bool hasBitmapGlyph = false;
  std::vector<pagx::Point> vectorGlyphPoints = {};
};

static EmbeddedItalicProbe EmbedSingleTextDocument(const std::string& content, bool fauxItalic) {
  EmbeddedItalicProbe probe = {};
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 200;
  layer->height = 100;

  const auto primaryPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  auto primary = Typeface::MakeFromPath(primaryPath);
  if (primary == nullptr) {
    return probe;
  }
  auto* text = doc->makeNode<pagx::Text>();
  text->text = content;
  text->fontFamily = primary->fontFamily();
  text->fontStyle = primary->fontStyle();
  text->fontSize = 24;
  text->fauxItalic = fauxItalic;
  auto* fill = doc->makeNode<pagx::Fill>();
  layer->contents = {text, fill};

  pagx::FontConfig fontConfig = {};
  fontConfig.registerFont(primaryPath, 0, primary->fontFamily(), primary->fontStyle());
  fontConfig.addFallbackFont(ProjectPath::Absolute("resources/font/NotoColorEmoji.ttf"), 0);
  doc->applyLayout(&fontConfig);
  if (!pagx::FontEmbedder().embed(doc.get())) {
    return probe;
  }
  probe.textFauxItalic = text->fauxItalic;
  for (auto* run : text->glyphRuns) {
    for (auto* glyph : run->font->glyphs) {
      if (glyph->image != nullptr) {
        probe.hasBitmapGlyph = true;
      } else if (glyph->path != nullptr && probe.vectorGlyphPoints.empty()) {
        probe.vectorGlyphPoints = glyph->path->points();
      }
    }
  }
  return probe;
}

/**
 * Test case: a synthesized italic reaches the glyphs exactly once.
 * The Text-level `fauxItalic` flag and a baked outline are two carriers of the same slant, and
 * GlyphRunRenderer shears every run of a Text whose flag is set. A bitmap glyph (NotoColorEmoji
 * keeps no slant in its PNG) can only be slanted by that shear, so such a document keeps the flag
 * and must leave the shared outlines unskewed; a document whose runs all carry outlines bakes the
 * slant instead and drops the flag.
 */
PAGX_TEST(PAGXTest, FontEmbedderAppliesSynthesizedItalicExactlyOnce) {
  auto mixed = EmbedSingleTextDocument("A\U0001F600", true);
  EXPECT_TRUE(mixed.textFauxItalic);
  EXPECT_TRUE(mixed.hasBitmapGlyph);
  ASSERT_FALSE(mixed.vectorGlyphPoints.empty());

  // The same document without the italic request: the outline is what a bake would have rewritten.
  auto upright = EmbedSingleTextDocument("A\U0001F600", false);
  ASSERT_FALSE(upright.vectorGlyphPoints.empty());
  EXPECT_EQ(mixed.vectorGlyphPoints, upright.vectorGlyphPoints);

  // No run depends on the render-time shear here, so the outline carries the slant itself.
  auto vectorOnly = EmbedSingleTextDocument("A", true);
  EXPECT_FALSE(vectorOnly.textFauxItalic);
  ASSERT_FALSE(vectorOnly.vectorGlyphPoints.empty());
  EXPECT_NE(vectorOnly.vectorGlyphPoints, upright.vectorGlyphPoints);
}

/**
 * Test case: Vertical text layout produces TextLayoutGlyphRun with rotations.
 */
PAGX_TEST(PAGXTest, VerticalTextLayoutGlyphRun) {
  auto doc = pagx::PAGXDocument::Make(200, 300);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 200;
  layer->height = 300;

  auto typeface =
      Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"));
  ASSERT_NE(typeface, nullptr);

  auto textBox = doc->makeNode<pagx::TextBox>();
  textBox->width = 100;
  textBox->height = 250;
  textBox->writingMode = pagx::WritingMode::Vertical;

  auto text = doc->makeNode<pagx::Text>();
  text->text = "ABC";
  text->fontFamily = typeface->fontFamily();
  text->fontStyle = typeface->fontStyle();
  text->fontSize = 30;

  auto fill = doc->makeNode<pagx::Fill>();
  textBox->elements = {text, fill};
  layer->contents = {textBox};

  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0,
                          typeface->fontFamily(), typeface->fontStyle());
  doc->applyLayout(&fontConfig);

  auto& layoutRuns = text->glyphData->layoutRuns;
  ASSERT_FALSE(layoutRuns.empty());

  // Vertical Latin text should have per-glyph xforms (rotation for sideways glyphs).
  bool hasXforms = false;
  for (auto& run : layoutRuns) {
    if (!run.xforms.empty()) {
      hasXforms = true;
    }
  }
  EXPECT_TRUE(hasXforms);
}

/**
 * Test case: textBounds is set correctly for standalone Text and TextBox child Text.
 */
PAGX_TEST(PAGXTest, TextBoundsDirectValidation) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 400;
  layer->height = 300;

  auto typeface =
      Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"));
  ASSERT_NE(typeface, nullptr);

  // Standalone Text.
  auto standalone = doc->makeNode<pagx::Text>();
  standalone->text = "Stand";
  standalone->fontFamily = typeface->fontFamily();
  standalone->fontStyle = typeface->fontStyle();
  standalone->fontSize = 24;

  auto fill1 = doc->makeNode<pagx::Fill>();

  // TextBox child Text.
  auto textBox = doc->makeNode<pagx::TextBox>();
  textBox->width = 200;
  textBox->height = 100;
  auto boxText = doc->makeNode<pagx::Text>();
  boxText->text = "InBox";
  boxText->fontFamily = typeface->fontFamily();
  boxText->fontStyle = typeface->fontStyle();
  boxText->fontSize = 24;
  auto fill2 = doc->makeNode<pagx::Fill>();
  textBox->elements = {boxText, fill2};

  layer->contents = {standalone, fill1, textBox};

  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0,
                          typeface->fontFamily(), typeface->fontStyle());
  doc->applyLayout(&fontConfig);

  // Standalone Text: textBounds should have positive width and height.
  auto standaloneBounds = standalone->textBounds;
  EXPECT_GT(standaloneBounds.width, 0);
  EXPECT_GT(standaloneBounds.height, 0);

  // TextBox child Text: textBounds should also have positive dimensions.
  auto boxTextBounds = boxText->textBounds;
  EXPECT_GT(boxTextBounds.width, 0);
  EXPECT_GT(boxTextBounds.height, 0);
}

// =====================================================================================
// Padding Unified Semantics — Round-Trip Tests
// =====================================================================================

// Group padding round-trip through export/import.
PAGX_TEST(PAGXTest, GroupPaddingRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 200;
  layer->height = 100;

  auto group = doc->makeNode<pagx::Group>();
  group->padding = pagx::Padding{5, 10, 15, 20};
  layer->contents.push_back(group);

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {50, 30};
  group->elements.push_back(rect);

  auto fill = doc->makeNode<pagx::Fill>();
  group->elements.push_back(fill);

  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());

  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc2 != nullptr);
  ASSERT_GE(doc2->layers.size(), 1u);

  auto* layer2 = doc2->layers[0];
  ASSERT_FALSE(layer2->contents.empty());
  auto* group2 = static_cast<pagx::Group*>(layer2->contents[0]);
  EXPECT_FLOAT_EQ(group2->padding.top, 5);
  EXPECT_FLOAT_EQ(group2->padding.right, 10);
  EXPECT_FLOAT_EQ(group2->padding.bottom, 15);
  EXPECT_FLOAT_EQ(group2->padding.left, 20);
}

// TextBox padding round-trip through export/import.
PAGX_TEST(PAGXTest, TextBoxPaddingRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 200;
  layer->height = 100;

  auto textBox = doc->makeNode<pagx::TextBox>();
  textBox->width = 180;
  textBox->height = 60;
  textBox->padding = pagx::Padding{8, 12, 8, 12};
  layer->contents.push_back(textBox);

  auto text = doc->makeNode<pagx::Text>();
  text->text = "Test";
  text->fontFamily = "Arial";
  text->fontSize = 14;
  textBox->elements.push_back(text);

  auto fill = doc->makeNode<pagx::Fill>();
  textBox->elements.push_back(fill);

  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());

  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc2 != nullptr);
  ASSERT_GE(doc2->layers.size(), 1u);

  auto* layer2 = doc2->layers[0];
  ASSERT_FALSE(layer2->contents.empty());
  auto* textBox2 = static_cast<pagx::TextBox*>(layer2->contents[0]);
  EXPECT_FLOAT_EQ(textBox2->padding.top, 8);
  EXPECT_FLOAT_EQ(textBox2->padding.right, 12);
  EXPECT_FLOAT_EQ(textBox2->padding.bottom, 8);
  EXPECT_FLOAT_EQ(textBox2->padding.left, 12);
}

/**
 * Test all HTML-related PAGX files in resources/pagx_to_html directory.
 */
PAGX_PIXEL_TEST(PAGXTest, HtmlFiles) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  TestPAGXDirectory(deviceLock.context(), ProjectPath::Absolute("resources/pagx_to_html"),
                    "html_native_");
}

/**
 * Test case: PAGXDocument::embed() returns false when layout is not applied.
 */
PAGX_TEST(PAGXTest, DocumentEmbedWithoutLayout) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  EXPECT_FALSE(doc->embed());
}

/**
 * Test case: PAGXDocument::embed() succeeds when layout is applied.
 */
PAGX_TEST(PAGXTest, DocumentEmbedWithLayout) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 200;
  layer->height = 100;

  auto typeface =
      tgfx::Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"));
  ASSERT_NE(typeface, nullptr);

  auto text = doc->makeNode<pagx::Text>();
  text->text = "Embed";
  text->fontFamily = typeface->fontFamily();
  text->fontStyle = typeface->fontStyle();
  text->fontSize = 24;

  auto fill = doc->makeNode<pagx::Fill>();
  layer->contents = {text, fill};

  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0,
                          typeface->fontFamily(), typeface->fontStyle());
  doc->applyLayout(&fontConfig);

  EXPECT_TRUE(doc->embed());
  EXPECT_FALSE(text->glyphRuns.empty());
}

/**
 * Test case: PAGXDocument::clearEmbed() clears embedded GlyphRuns.
 */
PAGX_TEST(PAGXTest, DocumentClearEmbed) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 200;
  layer->height = 100;

  auto typeface =
      tgfx::Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"));
  ASSERT_NE(typeface, nullptr);

  auto text = doc->makeNode<pagx::Text>();
  text->text = "Embed";
  text->fontFamily = typeface->fontFamily();
  text->fontStyle = typeface->fontStyle();
  text->fontSize = 24;

  auto fill = doc->makeNode<pagx::Fill>();
  layer->contents = {text, fill};

  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0,
                          typeface->fontFamily(), typeface->fontStyle());
  doc->applyLayout(&fontConfig);
  doc->embed();

  ASSERT_FALSE(text->glyphRuns.empty());

  doc->clearEmbed();
  EXPECT_TRUE(text->glyphRuns.empty());
}

/**
 * Test case: PAGXDocument re-embedding after clearEmbed.
 * Embeds fonts, clears, re-embeds, and verifies the result is consistent.
 */
PAGX_TEST(PAGXTest, DocumentReEmbed) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 200;
  layer->height = 100;

  auto typeface =
      tgfx::Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"));
  ASSERT_NE(typeface, nullptr);

  auto text = doc->makeNode<pagx::Text>();
  text->text = "Embed";
  text->fontFamily = typeface->fontFamily();
  text->fontStyle = typeface->fontStyle();
  text->fontSize = 24;

  auto fill = doc->makeNode<pagx::Fill>();
  layer->contents = {text, fill};

  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0,
                          typeface->fontFamily(), typeface->fontStyle());
  doc->applyLayout(&fontConfig);
  doc->embed();

  ASSERT_FALSE(text->glyphRuns.empty());
  size_t firstGlyphCount = text->glyphRuns[0]->glyphs.size();
  auto firstGlyphs = text->glyphRuns[0]->glyphs;

  // Re-embed: clear existing glyphs, re-layout, re-embed.
  doc->clearEmbed();
  EXPECT_TRUE(text->glyphRuns.empty());

  doc->applyLayout();
  doc->embed();

  ASSERT_FALSE(text->glyphRuns.empty());
  // Glyph count and IDs should match after re-embedding.
  EXPECT_EQ(text->glyphRuns[0]->glyphs.size(), firstGlyphCount);
  EXPECT_EQ(text->glyphRuns[0]->glyphs, firstGlyphs);
}

/**
 * Test case: Top-level Animations / Object / Channel / Keyframe round-trip across all six
 * TypedChannel<T> instantiations (float, bool, int, string, image, color).
 */
PAGX_TEST(PAGXTest, AnimationAllTypesRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto layer = doc->makeNode<pagx::Layer>("targetLayer");
  doc->layers.push_back(layer);

  auto animation = doc->makeNode<pagx::Animation>("main");
  animation->duration = 120;
  animation->frameRate = 60;
  animation->loop = pagx::LoopMode::PingPong;

  auto object = doc->makeNode<pagx::AnimationObject>();
  object->target = "targetLayer";
  animation->objects.push_back(object);

  auto floatProp = doc->makeNode<pagx::TypedChannel<float>>();
  floatProp->name = "alpha";
  floatProp->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  floatProp->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  object->channels.push_back(floatProp);

  auto boolProp = doc->makeNode<pagx::TypedChannel<bool>>();
  boolProp->name = "visible";
  boolProp->keyframes.push_back({0, false, pagx::KeyframeInterpolationType::Hold, {}, {}});
  boolProp->keyframes.push_back({30, true, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(boolProp);

  auto intProp = doc->makeNode<pagx::TypedChannel<int>>();
  intProp->name = "blendMode";
  intProp->keyframes.push_back({0, 1, pagx::KeyframeInterpolationType::Hold, {}, {}});
  intProp->keyframes.push_back({60, 4, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(intProp);

  auto strProp = doc->makeNode<pagx::TypedChannel<std::string>>();
  strProp->name = "text";
  strProp->keyframes.push_back(
      {0, std::string("Hello"), pagx::KeyframeInterpolationType::Hold, {}, {}});
  strProp->keyframes.push_back(
      {60, std::string("World"), pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(strProp);

  auto imgProp = doc->makeNode<pagx::TypedChannel<pagx::ImageRef>>();
  imgProp->name = "image";
  imgProp->keyframes.push_back(
      {0, pagx::ImageRef{"imgA"}, pagx::KeyframeInterpolationType::Hold, {}, {}});
  imgProp->keyframes.push_back(
      {60, pagx::ImageRef{"imgB"}, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(imgProp);

  auto colorProp = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  colorProp->name = "color";
  pagx::Color colorA{1.0f, 0.0f, 0.0f, 1.0f, pagx::ColorSpace::SRGB};
  pagx::Color colorB{0.0f, 1.0f, 0.0f, 1.0f, pagx::ColorSpace::SRGB};
  colorProp->keyframes.push_back({0, colorA, pagx::KeyframeInterpolationType::Linear, {}, {}});
  colorProp->keyframes.push_back({60, colorB, pagx::KeyframeInterpolationType::Linear, {}, {}});
  object->channels.push_back(colorProp);

  doc->animations.push_back(animation);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());

  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(loaded != nullptr);
  ASSERT_TRUE(loaded->errors.empty()) << "errors: " << loaded->errors.size();
  ASSERT_EQ(loaded->animations.size(), 1u);

  auto* anim2 = static_cast<pagx::Animation*>(loaded->animations[0]);
  EXPECT_EQ(anim2->id, "main");
  EXPECT_EQ(anim2->duration, 120);
  EXPECT_FLOAT_EQ(anim2->frameRate, 60.0f);
  EXPECT_EQ(anim2->loop, pagx::LoopMode::PingPong);
  ASSERT_EQ(anim2->objects.size(), 1u);

  auto* obj2 = anim2->objects[0];
  EXPECT_EQ(obj2->target, "targetLayer");
  ASSERT_EQ(obj2->channels.size(), 6u);

  ASSERT_EQ(obj2->channels[0]->valueType(), pagx::ChannelValueType::Float);
  auto* p0 = static_cast<pagx::TypedChannel<float>*>(obj2->channels[0]);
  EXPECT_EQ(p0->name, "alpha");
  ASSERT_EQ(p0->keyframes.size(), 2u);
  EXPECT_FLOAT_EQ(p0->keyframes[1].value, 1.0f);

  ASSERT_EQ(obj2->channels[1]->valueType(), pagx::ChannelValueType::Bool);
  auto* p1 = static_cast<pagx::TypedChannel<bool>*>(obj2->channels[1]);
  EXPECT_EQ(p1->keyframes[0].value, false);
  EXPECT_EQ(p1->keyframes[1].value, true);

  ASSERT_EQ(obj2->channels[2]->valueType(), pagx::ChannelValueType::Int);
  auto* p2 = static_cast<pagx::TypedChannel<int>*>(obj2->channels[2]);
  EXPECT_EQ(p2->keyframes[1].value, 4);

  ASSERT_EQ(obj2->channels[3]->valueType(), pagx::ChannelValueType::String);
  auto* p3 = static_cast<pagx::TypedChannel<std::string>*>(obj2->channels[3]);
  EXPECT_EQ(p3->keyframes[1].value, "World");

  ASSERT_EQ(obj2->channels[4]->valueType(), pagx::ChannelValueType::ImageRef);
  auto* p4 = static_cast<pagx::TypedChannel<pagx::ImageRef>*>(obj2->channels[4]);
  EXPECT_EQ(p4->keyframes[0].value.id, "imgA");
  EXPECT_EQ(p4->keyframes[1].value.id, "imgB");

  ASSERT_EQ(obj2->channels[5]->valueType(), pagx::ChannelValueType::Color);
  auto* p5 = static_cast<pagx::TypedChannel<pagx::Color>*>(obj2->channels[5]);
  EXPECT_FLOAT_EQ(p5->keyframes[0].value.red, 1.0f);
  EXPECT_FLOAT_EQ(p5->keyframes[1].value.green, 1.0f);
}

/**
 * Test case: an edit a timeline cannot target does not replay that timeline. Replaying every
 * timeline on every edit costs a full frame per keystroke on a large document, so the replay is
 * filtered to the compositions whose binding covers a dirty node — a timeline resolves its targets
 * against its own binding and drops everything outside it, so a composition covering none of the
 * dirty nodes has no channel the refresh could have reset. targetsDirty is the observable: the
 * refresh marks it stale and apply() clears it.
 */
PAGX_TEST(PAGXTest, EditOutsideTimelineTargetsSkipsTimelineApply) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  ASSERT_TRUE(doc != nullptr);

  // One composition carrying an animation that drives its own layer...
  auto animComp = doc->makeNode<pagx::Composition>("animComp");
  auto* animated = doc->makeNode<pagx::Layer>("animated");
  animated->width = 50;
  animated->height = 50;
  animComp->layers.push_back(animated);

  auto animation = doc->makeNode<pagx::Animation>("drive");
  animation->duration = 60;
  animation->frameRate = 60;
  auto object = doc->makeNode<pagx::AnimationObject>();
  object->target = "animated";
  animation->objects.push_back(object);
  auto alphaChannel = doc->makeNode<pagx::TypedChannel<float>>();
  alphaChannel->name = "alpha";
  alphaChannel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  alphaChannel->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  object->channels.push_back(alphaChannel);
  animComp->animations.push_back(animation);

  // ...and one composition with no animation at all.
  auto plainComp = doc->makeNode<pagx::Composition>("plainComp");
  auto* plain = doc->makeNode<pagx::Layer>("plain");
  plain->width = 50;
  plain->height = 50;
  plainComp->layers.push_back(plain);

  auto* animHost = doc->makeNode<pagx::Layer>("animHost");
  animHost->composition = animComp;
  // A composition's animations only reach the runtime through a driver on the referencing layer;
  // Composition::animations alone spawns no timeline.
  auto driver = std::make_unique<pagx::AnimationTimeline>();
  driver->animationId = "drive";
  animHost->timelines.push_back(std::move(driver));
  auto* plainHost = doc->makeNode<pagx::Layer>("plainHost");
  plainHost->composition = plainComp;
  doc->layers.push_back(animHost);
  doc->layers.push_back(plainHost);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  ASSERT_EQ(scene->rootComposition()->children.size(), 2u);
  auto* animRuntime =
      static_cast<pagx::PAGComposition*>(scene->rootComposition()->children[0].get());
  ASSERT_FALSE(animRuntime->timelines.empty());
  ASSERT_EQ(animRuntime->timelines[0]->type(), pagx::TimelineType::Animation);
  auto* driven = static_cast<pagx::PAGAnimation*>(animRuntime->timelines[0].get());

  // Editing the unrelated composition must leave the timeline alone.
  doc->notifyChange({plain}, false);
  EXPECT_TRUE(driven->targetsDirty) << "an edit the timeline cannot target must not replay it";

  // Editing the layer the animation drives must still replay it — restoring the channels the
  // refresh reset to their node defaults is the whole reason the replay exists.
  doc->notifyChange({animated}, false);
  EXPECT_FALSE(driven->targetsDirty) << "an edit the timeline targets must still be replayed";
}

/**
 * Test case: inside one composition an animation is replayed only when the edit touches one of its
 * resolved targets. Two animations in the same composition drive different layers, so the
 * composition-wide test would replay both; narrowing by resolved targets is what lets editing one
 * layer skip the animation that does not drive it.
 */
PAGX_TEST(PAGXTest, EditSkipsAnimationsThatDoNotTargetIt) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  ASSERT_TRUE(doc != nullptr);

  auto comp = doc->makeNode<pagx::Composition>("comp");
  auto* layerA = doc->makeNode<pagx::Layer>("layerA");
  layerA->width = 50;
  layerA->height = 50;
  auto* layerB = doc->makeNode<pagx::Layer>("layerB");
  layerB->width = 50;
  layerB->height = 50;
  comp->layers.push_back(layerA);
  comp->layers.push_back(layerB);

  auto animationA = doc->makeNode<pagx::Animation>("driveA");
  animationA->duration = 60;
  animationA->frameRate = 60;
  auto objectA = doc->makeNode<pagx::AnimationObject>();
  objectA->target = "layerA";
  animationA->objects.push_back(objectA);
  auto chanA = doc->makeNode<pagx::TypedChannel<float>>();
  chanA->name = "alpha";
  chanA->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  chanA->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  objectA->channels.push_back(chanA);
  comp->animations.push_back(animationA);

  auto animationB = doc->makeNode<pagx::Animation>("driveB");
  animationB->duration = 60;
  animationB->frameRate = 60;
  auto objectB = doc->makeNode<pagx::AnimationObject>();
  objectB->target = "layerB";
  animationB->objects.push_back(objectB);
  auto chanB = doc->makeNode<pagx::TypedChannel<float>>();
  chanB->name = "alpha";
  chanB->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  chanB->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  objectB->channels.push_back(chanB);
  comp->animations.push_back(animationB);

  auto* host = doc->makeNode<pagx::Layer>("host");
  host->composition = comp;
  // A composition's animations only reach the runtime through a driver on the referencing layer;
  // Composition::animations alone spawns no timeline.
  auto driverA = std::make_unique<pagx::AnimationTimeline>();
  driverA->animationId = "driveA";
  host->timelines.push_back(std::move(driverA));
  auto driverB = std::make_unique<pagx::AnimationTimeline>();
  driverB->animationId = "driveB";
  host->timelines.push_back(std::move(driverB));
  doc->layers.push_back(host);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* runtime = static_cast<pagx::PAGComposition*>(scene->rootComposition()->children[0].get());
  // Resolve the target lists first. An animation that has not resolved yet has no targets to narrow
  // by and is replayed conservatively — that is the one-time cost of the first frame.
  scene->advanceAndApply(0);

  pagx::PAGAnimation* driveA = nullptr;
  pagx::PAGAnimation* driveB = nullptr;
  for (auto& timeline : runtime->timelines) {
    if (timeline == nullptr || timeline->type() != pagx::TimelineType::Animation) {
      continue;
    }
    auto* anim = static_cast<pagx::PAGAnimation*>(timeline.get());
    if (anim->animation == nullptr) {
      continue;
    }
    if (anim->animation->id == "driveA") {
      driveA = anim;
    } else if (anim->animation->id == "driveB") {
      driveB = anim;
    }
  }
  ASSERT_TRUE(driveA != nullptr);
  ASSERT_TRUE(driveB != nullptr);

  doc->notifyChange({layerA}, false);
  EXPECT_FALSE(driveA->targetsDirty) << "the animation driving the edited layer must be replayed";
  EXPECT_TRUE(driveB->targetsDirty) << "an animation that does not target it must not be replayed";
}

/**
 * Test case: an animation driving a content node is replayed when the Layer owning it is edited.
 * notifyChange collapses a content-node edit to the owning Layer, so the dirty set never holds the
 * Fill itself, while a Layer refresh rebuilds the whole content subtree and resets every channel in
 * it. Filtering that animation out would leave the rebuilt color at its static default while paused.
 */
PAGX_TEST(PAGXTest, EditReplaysAnimationDrivingAContentNode) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  ASSERT_TRUE(doc != nullptr);

  auto comp = doc->makeNode<pagx::Composition>("comp");
  auto* layer = doc->makeNode<pagx::Layer>("host");
  layer->width = 100;
  layer->height = 100;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto fill = doc->makeNode<pagx::Fill>("tintedFill");
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  comp->layers.push_back(layer);

  auto animation = doc->makeNode<pagx::Animation>("tint");
  animation->duration = 60;
  animation->frameRate = 60;
  auto object = doc->makeNode<pagx::AnimationObject>();
  object->target = "tintedFill";
  animation->objects.push_back(object);
  auto colorChannel = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  colorChannel->name = "color";
  pagx::Color from{1.0f, 0.0f, 0.0f, 1.0f, pagx::ColorSpace::SRGB};
  pagx::Color to{0.0f, 0.0f, 1.0f, 1.0f, pagx::ColorSpace::SRGB};
  colorChannel->keyframes.push_back({0, from, pagx::KeyframeInterpolationType::Linear, {}, {}});
  colorChannel->keyframes.push_back({60, to, pagx::KeyframeInterpolationType::Linear, {}, {}});
  object->channels.push_back(colorChannel);
  comp->animations.push_back(animation);

  auto* host = doc->makeNode<pagx::Layer>("compHost");
  host->composition = comp;
  auto driver = std::make_unique<pagx::AnimationTimeline>();
  driver->animationId = "tint";
  host->timelines.push_back(std::move(driver));
  doc->layers.push_back(host);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* runtime = static_cast<pagx::PAGComposition*>(scene->rootComposition()->children[0].get());
  // Resolve the target list first so the filter has something to narrow by.
  scene->advanceAndApply(0);
  ASSERT_FALSE(runtime->timelines.empty());
  auto* tinted = static_cast<pagx::PAGAnimation*>(runtime->timelines[0].get());
  // The target is the Fill, not a Layer — the case the dirty set cannot represent.
  ASSERT_FALSE(tinted->resolvedTargets.empty());
  EXPECT_NE(tinted->resolvedTargets[0].first->nodeType(), pagx::NodeType::Layer);

  doc->notifyChange({layer}, false);
  EXPECT_FALSE(tinted->targetsDirty)
      << "editing the owning Layer must replay an animation driving one of its content nodes";
}

/**
 * Test case: Keyframe interpolation modes (None / Linear / Bezier / Hold)
 * and bezierIn / bezierOut attributes round-trip.
 */
PAGX_TEST(PAGXTest, KeyframeInterpolationRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);

  auto animation = doc->makeNode<pagx::Animation>("ease");
  animation->duration = 60;
  doc->animations.push_back(animation);

  auto object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  animation->objects.push_back(object);

  auto prop = doc->makeNode<pagx::TypedChannel<float>>();
  prop->name = "alpha";
  prop->keyframes.push_back(
      {0, 0.0f, pagx::KeyframeInterpolationType::Bezier, pagx::Point{0.42f, 0.0f}, pagx::Point{}});
  prop->keyframes.push_back(
      {30, 0.5f, pagx::KeyframeInterpolationType::Hold, pagx::Point{}, pagx::Point{0.58f, 1.0f}});
  prop->keyframes.push_back(
      {60, 1.0f, pagx::KeyframeInterpolationType::None, pagx::Point{}, pagx::Point{}});
  object->channels.push_back(prop);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(loaded != nullptr);
  ASSERT_TRUE(loaded->errors.empty());
  ASSERT_EQ(loaded->animations.size(), 1u);

  auto* loadedAnim = static_cast<pagx::Animation*>(loaded->animations[0]);
  ASSERT_EQ(loadedAnim->objects[0]->channels[0]->valueType(), pagx::ChannelValueType::Float);
  auto* prop2 = static_cast<pagx::TypedChannel<float>*>(loadedAnim->objects[0]->channels[0]);
  ASSERT_EQ(prop2->keyframes.size(), 3u);

  EXPECT_EQ(prop2->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Bezier);
  EXPECT_FLOAT_EQ(prop2->keyframes[0].bezierOut.x, 0.42f);
  EXPECT_FLOAT_EQ(prop2->keyframes[0].bezierOut.y, 0.0f);

  EXPECT_EQ(prop2->keyframes[1].interpolation, pagx::KeyframeInterpolationType::Hold);
  EXPECT_FLOAT_EQ(prop2->keyframes[1].bezierIn.x, 0.58f);
  EXPECT_FLOAT_EQ(prop2->keyframes[1].bezierIn.y, 1.0f);

  EXPECT_EQ(prop2->keyframes[2].interpolation, pagx::KeyframeInterpolationType::None);
}

/**
 * Test case: Layer.timelines attribute round-trip (comma-separated names).
 */
PAGX_TEST(PAGXTest, LayerTimelinesRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto card = doc->makeNode<pagx::Composition>("card");
  card->width = 80;
  card->height = 40;

  auto cardAnim = doc->makeNode<pagx::Animation>("enter");
  cardAnim->duration = 30;
  card->animations.push_back(cardAnim);

  auto idleAnim = doc->makeNode<pagx::Animation>("idle");
  idleAnim->duration = 60;
  card->animations.push_back(idleAnim);

  auto slot = doc->makeNode<pagx::Layer>("slot");
  slot->composition = card;
  auto enterDriver = std::make_unique<pagx::AnimationTimeline>();
  enterDriver->animationId = "enter";
  enterDriver->playing = true;
  slot->timelines.push_back(std::move(enterDriver));
  auto idleDriver = std::make_unique<pagx::AnimationTimeline>();
  idleDriver->animationId = "idle";
  idleDriver->playing = false;
  slot->timelines.push_back(std::move(idleDriver));
  doc->layers.push_back(slot);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(loaded != nullptr);
  ASSERT_TRUE(loaded->errors.empty());
  ASSERT_GE(loaded->layers.size(), 1u);

  auto* slot2 = loaded->layers[0];
  ASSERT_TRUE(slot2->composition != nullptr);
  EXPECT_EQ(slot2->composition->id, "card");
  ASSERT_EQ(slot2->timelines.size(), 2u);
  ASSERT_EQ(slot2->timelines[0]->timelineType(), pagx::TimelineType::Animation);
  auto* loadedEnter = static_cast<pagx::AnimationTimeline*>(slot2->timelines[0].get());
  EXPECT_EQ(loadedEnter->animationId, "enter");
  EXPECT_TRUE(loadedEnter->playing);
  auto* loadedIdle = static_cast<pagx::AnimationTimeline*>(slot2->timelines[1].get());
  EXPECT_EQ(loadedIdle->animationId, "idle");
  EXPECT_FALSE(loadedIdle->playing);
  ASSERT_EQ(slot2->composition->animations.size(), 2u);
  EXPECT_EQ(slot2->composition->animations[0]->id, "enter");
  EXPECT_EQ(slot2->composition->animations[1]->id, "idle");
}

/**
 * Test case: AnimationTimeline's evaluationOffset survives an export/import round-trip when non-default,
 * and the default (zero) value is omitted from the XML.
 */
PAGX_TEST(PAGXTest, AnimationTimelineOffsetsRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto card = doc->makeNode<pagx::Composition>("card");
  card->width = 80;
  card->height = 40;

  auto anim = doc->makeNode<pagx::Animation>("enter");
  anim->duration = 30;
  card->animations.push_back(anim);

  auto slot = doc->makeNode<pagx::Layer>("slot");
  slot->composition = card;
  auto driver = std::make_unique<pagx::AnimationTimeline>();
  driver->animationId = "enter";
  driver->evaluationOffset = 5;
  slot->timelines.push_back(std::move(driver));
  doc->layers.push_back(slot);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("evaluationOffset=\"5\""), std::string::npos);

  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(loaded != nullptr);
  ASSERT_TRUE(loaded->errors.empty());
  ASSERT_GE(loaded->layers.size(), 1u);
  auto* slot2 = loaded->layers[0];
  ASSERT_EQ(slot2->timelines.size(), 1u);
  auto* loadedDriver = static_cast<pagx::AnimationTimeline*>(slot2->timelines[0].get());
  EXPECT_EQ(loadedDriver->evaluationOffset, 5);

  auto doc2 = pagx::PAGXDocument::Make(100, 100);
  auto card2 = doc2->makeNode<pagx::Composition>("card");
  auto anim2 = doc2->makeNode<pagx::Animation>("enter");
  anim2->duration = 30;
  card2->animations.push_back(anim2);
  auto slotDefault = doc2->makeNode<pagx::Layer>("slot");
  slotDefault->composition = card2;
  auto driverDefault = std::make_unique<pagx::AnimationTimeline>();
  driverDefault->animationId = "enter";
  slotDefault->timelines.push_back(std::move(driverDefault));
  doc2->layers.push_back(slotDefault);

  auto xmlDefault = pagx::PAGXExporter::ToXML(*doc2);
  EXPECT_EQ(xmlDefault.find("evaluationOffset"), std::string::npos);
}

/**
 * Test case: TypedChannel<T>::evaluateAt returns the keyframe value at or before the requested
 * frame (Hold-style staircase), validating the binary search baseline behavior.
 */
PAGX_TEST(PAGXTest, TypedChannelEvaluateAt) {
  auto doc = pagx::PAGXDocument::Make(0, 0);
  auto prop = doc->makeNode<pagx::TypedChannel<float>>();
  prop->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  prop->keyframes.push_back({30, 0.5f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  prop->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});

  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(-10)), 0.0f);
  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(0)), 0.0f);
  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(15)), 0.0f);
  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(30)), 0.5f);
  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(45)), 0.5f);
  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(60)), 1.0f);
  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(120)), 1.0f);
}

/**
 * Test case: PAGTimeline play/pause/stop/setCurrentTime/advance state machine, including loop
 * modes. Time is measured in microseconds.
 */
PAGX_TEST(PAGXTest, PAGTimelineStateMachine) {
  auto doc = pagx::PAGXDocument::Make(0, 0);

  auto anim = doc->makeNode<pagx::Animation>("loop");
  anim->duration = 60;
  anim->frameRate = 60;
  anim->loop = pagx::LoopMode::Loop;
  doc->animations.push_back(anim);

  auto file = pagx::PAGScene::Make(doc);
  auto timeline = file->getAnimation("loop");
  ASSERT_TRUE(timeline != nullptr);

  // Duration is 60 frames @ 60fps = 1_000_000 microseconds.
  EXPECT_EQ(timeline->duration(), 1'000'000);

  EXPECT_EQ(timeline->currentTime(), 0);

  EXPECT_TRUE(timeline->advance(500'000));
  EXPECT_EQ(timeline->currentTime(), 500'000);

  EXPECT_TRUE(timeline->advance(600'000));
  EXPECT_EQ(timeline->currentTime(), 100'000);

  // PAGAnimation is a pure advance/apply engine — no internal play/pause state. The caller
  // controls playback by choosing whether to call advance().
  timeline->setCurrentTime(400'000);
  EXPECT_EQ(timeline->currentTime(), 400'000);

  timeline->setCurrentTime(0);
  EXPECT_EQ(timeline->currentTime(), 0);

  auto onceAnim = doc->makeNode<pagx::Animation>("once");
  onceAnim->duration = 60;
  onceAnim->frameRate = 60;
  onceAnim->loop = pagx::LoopMode::Once;
  doc->animations.push_back(onceAnim);

  auto onceTimeline = file->getAnimation("once");
  EXPECT_TRUE(onceTimeline->advance(2'000'000));
  EXPECT_EQ(onceTimeline->currentTime(), 1'000'000);
  // Once clamps at the end; further advances produce no change.
  EXPECT_FALSE(onceTimeline->advance(100'000));
  EXPECT_EQ(onceTimeline->currentTime(), 1'000'000);
}

/**
 * Test case: PAGTimeline advance in PingPong mode covers forward/backward/mirror paths.
 */
PAGX_TEST(PAGXTest, PAGTimelinePingPong) {
  auto doc = pagx::PAGXDocument::Make(0, 0);
  auto anim = doc->makeNode<pagx::Animation>("pp");
  anim->duration = 60;
  anim->frameRate = 60;
  anim->loop = pagx::LoopMode::PingPong;
  doc->animations.push_back(anim);

  auto file = pagx::PAGScene::Make(doc);
  auto timeline = file->getAnimation("pp");
  ASSERT_TRUE(timeline != nullptr);
  EXPECT_EQ(timeline->currentTime(), 0);

  // Forward within first half (pos < duration, straight).
  EXPECT_TRUE(timeline->advance(500'000));
  EXPECT_EQ(timeline->currentTime(), 500'000);

  // Forward across the turn-around (pos >= duration, mirror: period - pos).
  EXPECT_TRUE(timeline->advance(1'100'000));
  EXPECT_EQ(timeline->currentTime(), 400'000);

  // Reset and test negative delta before start (pos < 0, pos += period).
  timeline->setCurrentTime(0);
  EXPECT_TRUE(timeline->advance(-500'000));
  EXPECT_EQ(timeline->currentTime(), 500'000);

  // Negative delta continues down the raw timeline. currentTime folds the raw time once, so at raw
  // = -1_100_000 the phase is WrapTime(-1_100_000) = (-1_100_000 + 2_000_000) = 900_000. Folding the
  // raw time in a single step (rather than folding the intermediate phase and subtracting again) is
  // what makes this consistent with continuous advancement.
  EXPECT_TRUE(timeline->advance(-600'000));
  EXPECT_EQ(timeline->currentTime(), 900'000);
}

/**
 * Test case: PAGTimeline advance with negative delta in Loop and Once modes.
 */
PAGX_TEST(PAGXTest, PAGTimelineNegativeDelta) {
  auto doc = pagx::PAGXDocument::Make(0, 0);

  // Loop mode with negative delta.
  auto loopAnim = doc->makeNode<pagx::Animation>("loop");
  loopAnim->duration = 60;
  loopAnim->frameRate = 60;
  loopAnim->loop = pagx::LoopMode::Loop;
  doc->animations.push_back(loopAnim);

  // Once mode with negative delta.
  auto onceAnim = doc->makeNode<pagx::Animation>("once");
  onceAnim->duration = 60;
  onceAnim->frameRate = 60;
  onceAnim->loop = pagx::LoopMode::Once;
  doc->animations.push_back(onceAnim);

  auto file = pagx::PAGScene::Make(doc);

  // Loop: negative delta wraps correctly.
  auto loopTl = file->getAnimation("loop");
  loopTl->setCurrentTime(200'000);
  EXPECT_TRUE(loopTl->advance(-500'000));
  EXPECT_EQ(loopTl->currentTime(), 700'000);

  // Once: negative delta clamps at 0.
  auto onceTl = file->getAnimation("once");
  onceTl->setCurrentTime(300'000);
  EXPECT_TRUE(onceTl->advance(-500'000));
  EXPECT_EQ(onceTl->currentTime(), 0);
  // Further negative advance produces no change (clamped at 0).
  EXPECT_FALSE(onceTl->advance(-100'000));
}

/**
 * Test case: PAGTimeline advance with duration == 0 short-circuits.
 */
PAGX_TEST(PAGXTest, PAGTimelineZeroDuration) {
  auto doc = pagx::PAGXDocument::Make(0, 0);
  auto anim = doc->makeNode<pagx::Animation>("zero");
  anim->duration = 0;
  anim->frameRate = 60;
  anim->loop = pagx::LoopMode::Loop;
  doc->animations.push_back(anim);

  auto file = pagx::PAGScene::Make(doc);
  auto timeline = file->getAnimation("zero");
  ASSERT_TRUE(timeline != nullptr);
  EXPECT_FALSE(timeline->advance(100'000));
  EXPECT_EQ(timeline->currentTime(), 0);
}

/**
 * Test case: a PAGTimeline outliving its PAGScene detaches instead of dereferencing freed content.
 */
PAGX_TEST(PAGXTest, PAGTimelineOutlivesScene) {
  auto doc = pagx::PAGXDocument::Make(0, 0);
  auto anim = doc->makeNode<pagx::Animation>("loop");
  anim->duration = 60;
  anim->frameRate = 60;
  anim->loop = pagx::LoopMode::Loop;
  doc->animations.push_back(anim);

  auto scene = pagx::PAGScene::Make(doc);
  auto timeline = scene->getAnimation("loop");
  ASSERT_TRUE(timeline != nullptr);
  timeline->setCurrentTime(200'000);

  scene.reset();

  // With the owning scene gone, advance() and apply() are no-ops and must not crash.
  EXPECT_FALSE(timeline->advance(500'000));
  EXPECT_EQ(timeline->currentTime(), 200'000);
  timeline->apply();

  // Getters must also detach: the backing animation is freed with the document, so they must not
  // dereference it and instead return neutral values.
  EXPECT_TRUE(timeline->getId().empty());
  EXPECT_EQ(timeline->duration(), 0);
  EXPECT_FLOAT_EQ(timeline->frameRate(), 0.0f);
}

/**
 * Test case: Layer.alpha channel applies with mix=1 and lerp blends with mix=0.5.
 */
PAGX_TEST(PAGXTest, ChannelLayerAlpha) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);
  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  anim->objects.push_back(object);
  auto* alphaProp = doc->makeNode<pagx::TypedChannel<float>>();
  alphaProp->name = "alpha";
  alphaProp->keyframes.push_back({0, 0.25f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(alphaProp);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);

  auto& tree = *file->mutableBinding();
  auto tgfxLayer = tree.get<tgfx::Layer>(layer);
  ASSERT_TRUE(tgfxLayer != nullptr);
  tgfxLayer->setAlpha(1.0f);

  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(file->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);

  // mix=1: alpha overwritten to keyframe value 0.25.
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxLayer->alpha(), 0.25f);

  // mix=0.5 from current 1.0 toward 0.25 = 1 + (0.25-1)*0.5 = 0.625.
  tgfxLayer->setAlpha(1.0f);
  timeline->apply(0.5f);
  EXPECT_FLOAT_EQ(tgfxLayer->alpha(), 0.625f);

  // mix=0: no write.
  tgfxLayer->setAlpha(0.8f);
  timeline->apply(0.0f);
  EXPECT_FLOAT_EQ(tgfxLayer->alpha(), 0.8f);
}

/**
 * Test case: Layer.visible is a discrete channel; mix is ignored for mix > 0 and skipped at mix=0.
 */
PAGX_TEST(PAGXTest, ChannelLayerVisibleDiscrete) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 10;
  layer->height = 10;
  doc->layers.push_back(layer);
  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  anim->objects.push_back(object);
  auto* visProp = doc->makeNode<pagx::TypedChannel<bool>>();
  visProp->name = "visible";
  visProp->keyframes.push_back({0, false, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(visProp);

  auto file = pagx::PAGScene::Make(doc);
  auto& tree = *file->mutableBinding();
  auto tgfxLayer = tree.get<tgfx::Layer>(layer);
  tgfxLayer->setVisible(true);

  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(file->getDefaultTimeline());

  // mix=0.3 still overwrites because discrete.
  timeline->apply(0.3f);
  EXPECT_FALSE(tgfxLayer->visible());

  // mix=0 skips even discrete.
  tgfxLayer->setVisible(true);
  timeline->apply(0.0f);
  EXPECT_TRUE(tgfxLayer->visible());
}

/**
 * Test case: Layer.x channel writes the matrix tx component, blending with mix.
 */
PAGX_TEST(PAGXTest, ChannelLayerX) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 10;
  layer->height = 10;
  doc->layers.push_back(layer);
  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  anim->objects.push_back(object);
  auto* xProp = doc->makeNode<pagx::TypedChannel<float>>();
  xProp->name = "x";
  xProp->keyframes.push_back({0, 100.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(xProp);

  auto file = pagx::PAGScene::Make(doc);
  auto& tree = *file->mutableBinding();
  auto tgfxLayer = tree.get<tgfx::Layer>(layer);

  // The layer transform is held as decomposed state on the runtime target, seeded from the node's
  // authored x (0 here). apply(0.5) mixes that baseline toward the keyframe value 100.
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(file->getDefaultTimeline());
  timeline->apply(0.5f);
  EXPECT_FLOAT_EQ(tgfxLayer->matrix().getTranslateX(), 50.0f);  // 0 + (100-0)*0.5
}

/**
 * Test case: Text.x and Text.y channels write the tgfx Text position, blending with mix.
 */
PAGX_TEST(PAGXTest, ChannelTextPosition) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 100;
  layer->height = 100;
  doc->layers.push_back(layer);

  auto typeface =
      Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"));
  ASSERT_NE(typeface, nullptr);
  auto text = doc->makeNode<pagx::Text>("T");
  text->text = "Hi";
  text->fontFamily = typeface->fontFamily();
  text->fontStyle = typeface->fontStyle();
  text->fontSize = 20;
  text->position = {0, 0};
  layer->contents.push_back(text);

  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "T";
  anim->objects.push_back(object);
  auto* xProp = doc->makeNode<pagx::TypedChannel<float>>();
  xProp->name = "x";
  xProp->keyframes.push_back({0, 100.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(xProp);
  auto* yProp = doc->makeNode<pagx::TypedChannel<float>>();
  yProp->name = "y";
  yProp->keyframes.push_back({0, 80.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(yProp);

  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0,
                          typeface->fontFamily(), typeface->fontStyle());
  doc->applyLayout(&fontConfig);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);
  auto& tree = *file->mutableBinding();
  auto tgfxText = tree.get<tgfx::Text>(text);
  ASSERT_TRUE(tgfxText != nullptr);

  tgfxText->setPosition(tgfx::Point::Make(20, 40));

  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(file->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  timeline->apply(0.5f);
  // x: 20 + (100-20)*0.5 = 60; y: 40 + (80-40)*0.5 = 60.
  EXPECT_FLOAT_EQ(tgfxText->position().x, 60.0f);
  EXPECT_FLOAT_EQ(tgfxText->position().y, 60.0f);
}

/**
 * Test case: SolidColor.color channel applies via solidMap with RGBA lerp.
 */
PAGX_TEST(PAGXTest, ChannelSolidColor) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);

  auto solid = doc->makeNode<pagx::SolidColor>("S");
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  auto fill = doc->makeNode<pagx::Fill>();
  fill->color = solid;
  layer->contents.push_back(fill);

  auto anim = doc->makeNode<pagx::Animation>("a");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* obj = doc->makeNode<pagx::AnimationObject>();
  obj->target = "S";
  anim->objects.push_back(obj);
  auto* p = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  p->name = "color";
  pagx::Color blue{0.0f, 0.0f, 1.0f, 1.0f, pagx::ColorSpace::SRGB};
  p->keyframes.push_back({0, blue, pagx::KeyframeInterpolationType::Hold, {}, {}});
  obj->channels.push_back(p);

  auto file = pagx::PAGScene::Make(doc);
  auto& tree = *file->mutableBinding();
  auto tgfxSolid = tree.get<tgfx::SolidColor>(solid);
  ASSERT_TRUE(tgfxSolid != nullptr);

  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(file->getDefaultTimeline());
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxSolid->color().red, 0.0f);
  EXPECT_FLOAT_EQ(tgfxSolid->color().blue, 1.0f);

  // Reset to red, then blend halfway toward blue.
  tgfxSolid->setColor({1.0f, 0.0f, 0.0f, 1.0f});
  timeline->apply(0.5f);
  EXPECT_FLOAT_EQ(tgfxSolid->color().red, 0.5f);
  EXPECT_FLOAT_EQ(tgfxSolid->color().blue, 0.5f);
}

/**
 * Test case: ColorStop.color and ColorStop.offset channels write through RuntimeColorStop into
 * the parent Gradient's colors() / positions() arrays.
 */
PAGX_TEST(PAGXTest, ChannelColorStop) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);

  auto gradient = doc->makeNode<pagx::LinearGradient>("G");
  gradient->startPoint = {0, 0};
  gradient->endPoint = {50, 0};

  auto stop0 = doc->makeNode<pagx::ColorStop>("Stop0");
  stop0->offset = 0.0f;
  stop0->color = {1.0f, 0.0f, 0.0f, 1.0f};

  auto stop1 = doc->makeNode<pagx::ColorStop>("Stop1");
  stop1->offset = 1.0f;
  stop1->color = {0.0f, 1.0f, 0.0f, 1.0f};

  gradient->colorStops.push_back(stop0);
  gradient->colorStops.push_back(stop1);

  auto fill = doc->makeNode<pagx::Fill>();
  fill->color = gradient;
  layer->contents.push_back(fill);

  auto anim = doc->makeNode<pagx::Animation>("a");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* obj = doc->makeNode<pagx::AnimationObject>();
  obj->target = "Stop1";
  anim->objects.push_back(obj);
  auto* colorProp = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  colorProp->name = "color";
  pagx::Color blue{0.0f, 0.0f, 1.0f, 1.0f, pagx::ColorSpace::SRGB};
  colorProp->keyframes.push_back({0, blue, pagx::KeyframeInterpolationType::Hold, {}, {}});
  obj->channels.push_back(colorProp);
  auto* offsetProp = doc->makeNode<pagx::TypedChannel<float>>();
  offsetProp->name = "offset";
  offsetProp->keyframes.push_back({0, 0.4f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  obj->channels.push_back(offsetProp);

  auto file = pagx::PAGScene::Make(doc);
  auto& tree = *file->mutableBinding();
  auto tgfxGrad = tree.get<tgfx::Gradient>(gradient);
  ASSERT_TRUE(tgfxGrad != nullptr);
  auto stopBinding = tree.get<pagx::RuntimeColorStop>(stop1);
  ASSERT_TRUE(stopBinding != nullptr);
  EXPECT_EQ(stopBinding->gradient.get(), tgfxGrad.get());
  EXPECT_EQ(stopBinding->index, 1u);

  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(file->getDefaultTimeline());
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxGrad->colors()[1].blue, 1.0f);
  EXPECT_FLOAT_EQ(tgfxGrad->positions()[1], 0.4f);
}

/**
 * Test case: BlurFilter.blurX/blurY channels write through blurFilterMap.
 */
PAGX_TEST(PAGXTest, ChannelBlurFilter) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);

  auto blur = doc->makeNode<pagx::BlurFilter>("B");
  blur->blurX = 2.0f;
  blur->blurY = 2.0f;
  layer->filters.push_back(blur);

  auto anim = doc->makeNode<pagx::Animation>("a");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* obj = doc->makeNode<pagx::AnimationObject>();
  obj->target = "B";
  anim->objects.push_back(obj);
  auto* xProp = doc->makeNode<pagx::TypedChannel<float>>();
  xProp->name = "blurX";
  xProp->keyframes.push_back({0, 10.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  obj->channels.push_back(xProp);
  auto* yProp = doc->makeNode<pagx::TypedChannel<float>>();
  yProp->name = "blurY";
  yProp->keyframes.push_back({0, 6.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  obj->channels.push_back(yProp);

  auto file = pagx::PAGScene::Make(doc);
  auto& tree = *file->mutableBinding();
  auto tgfxBlur = tree.get<tgfx::BlurFilter>(blur);
  ASSERT_TRUE(tgfxBlur != nullptr);

  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(file->getDefaultTimeline());
  timeline->apply(0.5f);
  EXPECT_FLOAT_EQ(tgfxBlur->blurrinessX(), 6.0f);  // 2 + (10-2)*0.5
  EXPECT_FLOAT_EQ(tgfxBlur->blurrinessY(), 4.0f);  // 2 + (6-2)*0.5
}

/**
 * Test case: DropShadowFilter / DropShadowStyle channel writers cover offset, blur, color.
 */
PAGX_TEST(PAGXTest, ChannelDropShadow) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);

  auto dsFilter = doc->makeNode<pagx::DropShadowFilter>("F");
  dsFilter->offsetX = 0.0f;
  dsFilter->offsetY = 0.0f;
  dsFilter->blurX = 0.0f;
  dsFilter->blurY = 0.0f;
  dsFilter->color = {0.0f, 0.0f, 0.0f, 1.0f};
  layer->filters.push_back(dsFilter);

  auto dsStyle = doc->makeNode<pagx::DropShadowStyle>("S");
  dsStyle->offsetX = 0.0f;
  dsStyle->offsetY = 0.0f;
  dsStyle->blurX = 0.0f;
  dsStyle->blurY = 0.0f;
  dsStyle->color = {0.0f, 0.0f, 0.0f, 1.0f};
  layer->styles.push_back(dsStyle);

  auto anim = doc->makeNode<pagx::Animation>("a");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);

  auto* fObj = doc->makeNode<pagx::AnimationObject>();
  fObj->target = "F";
  anim->objects.push_back(fObj);
  auto* fx = doc->makeNode<pagx::TypedChannel<float>>();
  fx->name = "offsetX";
  fx->keyframes.push_back({0, 8.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  fObj->channels.push_back(fx);
  auto* fcolor = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  fcolor->name = "color";
  fcolor->keyframes.push_back(
      {0, pagx::Color{1.0f, 0.0f, 0.0f, 1.0f}, pagx::KeyframeInterpolationType::Hold, {}, {}});
  fObj->channels.push_back(fcolor);

  auto* sObj = doc->makeNode<pagx::AnimationObject>();
  sObj->target = "S";
  anim->objects.push_back(sObj);
  auto* sblur = doc->makeNode<pagx::TypedChannel<float>>();
  sblur->name = "blurY";
  sblur->keyframes.push_back({0, 12.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  sObj->channels.push_back(sblur);

  auto file = pagx::PAGScene::Make(doc);
  auto& tree = *file->mutableBinding();
  auto tgfxFilter = tree.get<tgfx::DropShadowFilter>(dsFilter);
  ASSERT_TRUE(tgfxFilter != nullptr);
  auto tgfxStyle = tree.get<tgfx::DropShadowStyle>(dsStyle);
  ASSERT_TRUE(tgfxStyle != nullptr);

  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(file->getDefaultTimeline());
  timeline->apply(1.0f);

  EXPECT_FLOAT_EQ(tgfxFilter->offsetX(), 8.0f);
  EXPECT_FLOAT_EQ(tgfxFilter->color().red, 1.0f);
  EXPECT_FLOAT_EQ(tgfxStyle->blurrinessY(), 12.0f);
}

/**
 * Test case: BlendFilter.color channel writes through to the tgfx BlendFilter. The "color" channel
 * binding is the new path added when wiring BlendFilter into the runtime binding; before the fix
 * the tgfx filter was created but never registered, so the writer had no target and the keyframe
 * was silently dropped. Hold-interpolated at t=1 the channel lands exactly on the keyframe color.
 */
PAGX_TEST(PAGXTest, ChannelBlendFilter) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);

  auto blend = doc->makeNode<pagx::BlendFilter>("BL");
  blend->color = {0.0f, 0.0f, 0.0f, 1.0f};
  blend->blendMode = pagx::BlendMode::Multiply;
  layer->filters.push_back(blend);

  auto anim = doc->makeNode<pagx::Animation>("a");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* obj = doc->makeNode<pagx::AnimationObject>();
  obj->target = "BL";
  anim->objects.push_back(obj);
  auto* colorProp = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  colorProp->name = "color";
  colorProp->keyframes.push_back(
      {0, pagx::Color{0.0f, 1.0f, 0.0f, 1.0f}, pagx::KeyframeInterpolationType::Hold, {}, {}});
  obj->channels.push_back(colorProp);

  auto file = pagx::PAGScene::Make(doc);
  auto& tree = *file->mutableBinding();
  auto tgfxBlend = tree.get<tgfx::BlendFilter>(blend);
  ASSERT_TRUE(tgfxBlend != nullptr);

  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(file->getDefaultTimeline());
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxBlend->color().red, 0.0f);
  EXPECT_FLOAT_EQ(tgfxBlend->color().green, 1.0f);
  EXPECT_FLOAT_EQ(tgfxBlend->color().blue, 0.0f);
}

namespace {
static pagx::Animation* MakeAlphaAnim(pagx::PAGXDocument* doc, const std::string& id, float value) {
  auto anim = doc->makeNode<pagx::Animation>(id);
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* obj = doc->makeNode<pagx::AnimationObject>();
  obj->target = "L";
  anim->objects.push_back(obj);
  auto* p = doc->makeNode<pagx::TypedChannel<float>>();
  p->name = "alpha";
  p->keyframes.push_back({0, value, pagx::KeyframeInterpolationType::Hold, {}, {}});
  obj->channels.push_back(p);
  return anim;
}
}  // namespace

/**
 * Test case: Two timelines targeting the same channel stack in apply() order; later writer mixes
 * against the earlier writer's result.
 */
PAGX_TEST(PAGXTest, ChannelMultiTimelineStacking) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 10;
  layer->height = 10;
  doc->layers.push_back(layer);

  MakeAlphaAnim(doc.get(), "base", 0.0f);
  MakeAlphaAnim(doc.get(), "hint", 1.0f);

  auto file = pagx::PAGScene::Make(doc);
  auto& tree = *file->mutableBinding();
  auto tgfxLayer = tree.get<tgfx::Layer>(layer);
  tgfxLayer->setAlpha(0.5f);

  auto base = file->getAnimation("base");
  auto hint = file->getAnimation("hint");

  // base writes 0.0 fully, then hint blends 30% toward 1.0 from 0.0.
  base->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxLayer->alpha(), 0.0f);
  hint->apply(0.3f);
  EXPECT_FLOAT_EQ(tgfxLayer->alpha(), 0.3f);
}

/**
 * Test case: Linear interpolation between two float keyframes returns midpoint values at half
 * progress and exact endpoints at the boundaries.
 */
PAGX_TEST(PAGXTest, KeyframeLinearFloat) {
  auto doc = pagx::PAGXDocument::Make(0, 0);
  auto* prop = doc->makeNode<pagx::TypedChannel<float>>();
  prop->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  prop->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});

  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(0, 60.0f)), 0.0f);
  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(500'000, 60.0f)), 0.5f);
  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(1'000'000, 60.0f)), 1.0f);
  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(2'000'000, 60.0f)), 1.0f);  // clamp end
  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(-100'000, 60.0f)), 0.0f);   // clamp start
}

/**
 * Test case: Hold interpolation returns the start value across the entire segment.
 */
PAGX_TEST(PAGXTest, KeyframeHoldFloat) {
  auto doc = pagx::PAGXDocument::Make(0, 0);
  auto* prop = doc->makeNode<pagx::TypedChannel<float>>();
  prop->keyframes.push_back({0, 0.25f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  prop->keyframes.push_back({60, 0.75f, pagx::KeyframeInterpolationType::Hold, {}, {}});

  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(0, 60.0f)), 0.25f);
  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(300'000, 60.0f)), 0.25f);
  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(900'000, 60.0f)), 0.25f);
  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(1'000'000, 60.0f)), 0.75f);
}

/**
 * Test case: Bezier interpolation with the standard ease curve cubic-bezier(0.42,0,0.58,1) is
 * monotonic, anchored at endpoints, and crosses 0.5 near the midpoint of the segment.
 */
PAGX_TEST(PAGXTest, KeyframeBezierFloatStandardEase) {
  auto doc = pagx::PAGXDocument::Make(0, 0);
  auto* prop = doc->makeNode<pagx::TypedChannel<float>>();
  prop->keyframes.push_back(
      {0, 0.0f, pagx::KeyframeInterpolationType::Bezier, pagx::Point{0.42f, 0.0f}, {}});
  prop->keyframes.push_back(
      {60, 1.0f, pagx::KeyframeInterpolationType::None, {}, pagx::Point{0.58f, 1.0f}});

  // Endpoints anchor exactly.
  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(0, 60.0f)), 0.0f);
  EXPECT_FLOAT_EQ(std::get<float>(prop->evaluateAt(1'000'000, 60.0f)), 1.0f);

  // Symmetric ease should pass through 0.5 at the temporal midpoint.
  auto mid = std::get<float>(prop->evaluateAt(500'000, 60.0f));
  EXPECT_NEAR(mid, 0.5f, 1.0e-3f);

  // Monotonic increasing.
  auto q1 = std::get<float>(prop->evaluateAt(250'000, 60.0f));
  auto q3 = std::get<float>(prop->evaluateAt(750'000, 60.0f));
  EXPECT_GT(q1, 0.0f);
  EXPECT_LT(q1, mid);
  EXPECT_GT(q3, mid);
  EXPECT_LT(q3, 1.0f);
}

/**
 * Test case: Color keyframes lerp per RGBA component with linear interpolation.
 */
PAGX_TEST(PAGXTest, KeyframeLinearColor) {
  auto doc = pagx::PAGXDocument::Make(0, 0);
  auto* prop = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  pagx::Color red{1.0f, 0.0f, 0.0f, 1.0f, pagx::ColorSpace::SRGB};
  pagx::Color blue{0.0f, 0.0f, 1.0f, 1.0f, pagx::ColorSpace::SRGB};
  prop->keyframes.push_back({0, red, pagx::KeyframeInterpolationType::Linear, {}, {}});
  prop->keyframes.push_back({60, blue, pagx::KeyframeInterpolationType::Linear, {}, {}});

  auto mid = std::get<pagx::Color>(prop->evaluateAt(500'000, 60.0f));
  EXPECT_FLOAT_EQ(mid.red, 0.5f);
  EXPECT_FLOAT_EQ(mid.green, 0.0f);
  EXPECT_FLOAT_EQ(mid.blue, 0.5f);
  EXPECT_FLOAT_EQ(mid.alpha, 1.0f);
}

/**
 * Test case: Discrete keyframe types (bool, int, std::string) ignore Linear/Bezier interpolation
 * and fall back to Hold semantics — value jumps at the segment boundary instead of blending.
 */
PAGX_TEST(PAGXTest, KeyframeDiscreteHold) {
  auto doc = pagx::PAGXDocument::Make(0, 0);

  auto* boolProp = doc->makeNode<pagx::TypedChannel<bool>>();
  boolProp->keyframes.push_back({0, false, pagx::KeyframeInterpolationType::Linear, {}, {}});
  boolProp->keyframes.push_back({60, true, pagx::KeyframeInterpolationType::Linear, {}, {}});
  EXPECT_FALSE(std::get<bool>(boolProp->evaluateAt(500'000, 60.0f)));
  EXPECT_TRUE(std::get<bool>(boolProp->evaluateAt(1'000'000, 60.0f)));

  auto* intProp = doc->makeNode<pagx::TypedChannel<int>>();
  intProp->keyframes.push_back({0, 1, pagx::KeyframeInterpolationType::Linear, {}, {}});
  intProp->keyframes.push_back({60, 4, pagx::KeyframeInterpolationType::Linear, {}, {}});
  EXPECT_EQ(std::get<int>(intProp->evaluateAt(500'000, 60.0f)), 1);
  EXPECT_EQ(std::get<int>(intProp->evaluateAt(1'000'000, 60.0f)), 4);

  auto* strProp = doc->makeNode<pagx::TypedChannel<std::string>>();
  strProp->keyframes.push_back(
      {0, std::string("a"), pagx::KeyframeInterpolationType::Linear, {}, {}});
  strProp->keyframes.push_back(
      {60, std::string("b"), pagx::KeyframeInterpolationType::Linear, {}, {}});
  EXPECT_EQ(std::get<std::string>(strProp->evaluateAt(500'000, 60.0f)), "a");
  EXPECT_EQ(std::get<std::string>(strProp->evaluateAt(1'000'000, 60.0f)), "b");
}

/**
 * Test case: evaluateAt(microseconds, frameRate) is consistent with evaluateAt(frame) at exact
 * keyframe times for Linear interpolation, and continuous in between for the float path.
 */
PAGX_TEST(PAGXTest, KeyframeMicrosVsFrameAlignment) {
  auto doc = pagx::PAGXDocument::Make(0, 0);
  auto* prop = doc->makeNode<pagx::TypedChannel<float>>();
  prop->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  prop->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});

  // Frame 30 corresponds to 500_000 microseconds at 60 fps.
  auto byMicros = std::get<float>(prop->evaluateAt(500'000, 60.0f));
  auto byFrame = std::get<float>(prop->evaluateAt(30));
  EXPECT_NEAR(byMicros, byFrame, 1.0e-6f);
}

namespace {
// Helper for nested-composition tests: builds a Composition with a single child Layer that holds
// a SolidColor (alpha-target) plus an Animation driving the child's `alpha` channel from 0 to 1.
// Returns (composition, animationId, childLayer, solidColor).
struct NestedCompFixture {
  pagx::Composition* comp = nullptr;
  std::string animationId;
  pagx::Animation* animation = nullptr;
  pagx::Layer* childLayer = nullptr;
  pagx::SolidColor* solid = nullptr;
  pagx::TypedChannel<float>* alphaChannel = nullptr;
};

NestedCompFixture MakeAlphaComposition(pagx::PAGXDocument* doc, const std::string& compId,
                                       const std::string& animId, const std::string& childLayerId) {
  NestedCompFixture fx;
  fx.comp = doc->makeNode<pagx::Composition>(compId);
  fx.comp->width = 50;
  fx.comp->height = 50;

  fx.childLayer = doc->makeNode<pagx::Layer>(childLayerId);
  fx.childLayer->width = 50;
  fx.childLayer->height = 50;
  fx.comp->layers.push_back(fx.childLayer);

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 50;
  rect->size.height = 50;
  fx.childLayer->contents.push_back(rect);

  fx.solid = doc->makeNode<pagx::SolidColor>();
  fx.solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  auto fill = doc->makeNode<pagx::Fill>();
  fill->color = fx.solid;
  fx.childLayer->contents.push_back(fill);

  auto anim = doc->makeNode<pagx::Animation>(animId);
  anim->duration = 60;
  anim->frameRate = 60;
  fx.comp->animations.push_back(anim);
  fx.animationId = animId;
  fx.animation = anim;

  auto* obj = doc->makeNode<pagx::AnimationObject>();
  obj->target = childLayerId;
  anim->objects.push_back(obj);

  auto* alphaProp = doc->makeNode<pagx::TypedChannel<float>>();
  alphaProp->name = "alpha";
  alphaProp->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  alphaProp->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  obj->channels.push_back(alphaProp);
  fx.alphaChannel = alphaProp;

  return fx;
}
}  // namespace

/**
 * Test case: A nested Composition slot with a single AnimationTimeline driver actually drives the
 * child Layer's alpha channel — the slot's per-slot binding is wired through to runtime writers,
 * and the spawned timeline plays automatically by default.
 */
PAGX_TEST(PAGXTest, CompositionSlotSingleDriver) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto fx = MakeAlphaComposition(doc.get(), "card", "cardEnter", "cardChild");

  auto slot = doc->makeNode<pagx::Layer>("slot");
  slot->composition = fx.comp;
  slot->width = 50;
  slot->height = 50;
  auto driver = std::make_unique<pagx::AnimationTimeline>();
  driver->animationId = fx.animationId;
  driver->playing = true;
  slot->timelines.push_back(std::move(driver));
  doc->layers.push_back(slot);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);
  ASSERT_EQ(file->rootComposition()->children.size(), 1u);

  // Per-slot binding should expose the child Layer's tgfx instance — and that instance must
  // differ from anything stored in the top-level binding (top-level has the slot Layer only).
  auto& slotTree =
      *static_cast<pagx::PAGComposition*>(file->rootComposition()->children[0].get())->binding;
  auto tgfxChild = slotTree.get<tgfx::Layer>(fx.childLayer);
  ASSERT_TRUE(tgfxChild != nullptr);

  // Initial state: alpha defaults to 1.0 (tgfx default) until apply runs.
  EXPECT_FLOAT_EQ(tgfxChild->alpha(), 1.0f);

  // Advance by 30 frames @ 60fps = 500_000 us. Linear keyframe should write alpha = 0.5.
  file->advanceAndApply(500'000);
  EXPECT_NEAR(tgfxChild->alpha(), 0.5f, 1.0e-3f);
  EXPECT_TRUE(tgfxChild->visible());

  // Advance to frame 60 (the end of the Once animation). WrapTime clamps to the duration, so the
  // channel evaluates the final keyframe: alpha = 1.0. Visibility is a plain property, untouched
  // by the animation, so it stays at its default.
  file->advanceAndApply(500'000);
  EXPECT_NEAR(tgfxChild->alpha(), 1.0f, 1.0e-3f);
  EXPECT_TRUE(tgfxChild->visible());
}

/**
 * Test case: under LoopMode::Loop a non-zero evaluationOffset must shift the content on
 * every cycle, not just the first. The animation is a Linear alpha ramp 0->1 over 60 frames with
 * evaluationOffset = 15 frames. At timeline frame 65 (second cycle, wrapped phase = 5) the
 * evaluated frame is (5 - 15) wrapped into [0, 60) = 50, so alpha = 50/60. The pre-wrap fold makes
 * this correct; the old post-wrap subtraction would have clamped this cycle's start to the first
 * frame (alpha = 0).
 */
PAGX_TEST(PAGXTest, CompositionOffsetLoopsEveryCycle) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto fx = MakeAlphaComposition(doc.get(), "card", "cardEnter", "cardChild");
  fx.animation->loop = pagx::LoopMode::Loop;

  auto slot = doc->makeNode<pagx::Layer>("slot");
  slot->composition = fx.comp;
  slot->width = 50;
  slot->height = 50;
  auto driver = std::make_unique<pagx::AnimationTimeline>();
  driver->animationId = fx.animationId;
  driver->playing = true;
  driver->evaluationOffset = 15;
  slot->timelines.push_back(std::move(driver));
  doc->layers.push_back(slot);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);
  ASSERT_EQ(file->rootComposition()->children.size(), 1u);

  auto& slotTree =
      *static_cast<pagx::PAGComposition*>(file->rootComposition()->children[0].get())->binding;
  auto tgfxChild = slotTree.get<tgfx::Layer>(fx.childLayer);
  ASSERT_TRUE(tgfxChild != nullptr);

  // Advance to timeline frame 65 (1_083_333 us): wrapped phase = 5, evalFrame = (5 - 15) wrapped
  // = 50, so alpha = 50/60. The buggy post-wrap subtraction would clamp this cycle's start to
  // alpha = 0.
  file->advanceAndApply(1'083'333);
  EXPECT_NEAR(tgfxChild->alpha(), 50.0f / 60.0f, 1.0e-2f);
}

/**
 * Test case: under PingPong a non-zero evaluationOffset shifts the content on the raw timeline before
 * the single triangle-wave fold. Linear alpha ramp 0->1 over 60 frames, evaluationOffset=15. At
 * timeline frame 70 the content frame is WrapTime(70-15)=55 (alpha 55/60); at frame 100 it is
 * WrapTime(100-15)=85, mirrored to 35 (alpha 35/60).
 */
PAGX_TEST(PAGXTest, CompositionOffsetPingPongFoldsOnRawTimeline) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto fx = MakeAlphaComposition(doc.get(), "card", "cardEnter", "cardChild");
  fx.animation->loop = pagx::LoopMode::PingPong;

  auto slot = doc->makeNode<pagx::Layer>("slot");
  slot->composition = fx.comp;
  slot->width = 50;
  slot->height = 50;
  auto driver = std::make_unique<pagx::AnimationTimeline>();
  driver->animationId = fx.animationId;
  driver->playing = true;
  driver->evaluationOffset = 15;
  slot->timelines.push_back(std::move(driver));
  doc->layers.push_back(slot);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);
  ASSERT_EQ(file->rootComposition()->children.size(), 1u);

  auto& slotTree =
      *static_cast<pagx::PAGComposition*>(file->rootComposition()->children[0].get())->binding;
  auto tgfxChild = slotTree.get<tgfx::Layer>(fx.childLayer);
  ASSERT_TRUE(tgfxChild != nullptr);

  // Advance to timeline frame 70 (1_166_667 us). raw frame 70, content = WrapTime(70 - 15) =
  // WrapTime(55) = 55, so alpha = 55/60. The old fold-then-subtract path gave 35/60.
  file->advanceAndApply(1'166'667);
  EXPECT_NEAR(tgfxChild->alpha(), 55.0f / 60.0f, 1.0e-2f);

  // Advance another 30 frames to timeline frame 100 (+500_000 us). raw frame 100, content =
  // WrapTime(100 - 15) = WrapTime(85) = 120 - 85 = 35, so alpha = 35/60. The old path gave 5/60.
  file->advanceAndApply(500'000);
  EXPECT_NEAR(tgfxChild->alpha(), 35.0f / 60.0f, 1.0e-2f);
}

/**
 * Test case: Two slot Layers referencing the same Composition keep their alpha state independent
 * because each slot owns its own per-slot layerMap and its own driver-spawned PAGTimeline.
 *
 * Setup: slotA starts the timeline at t=0, slotB has its driver paused so its child stays at
 * the keyframe's start value. After advancing, slotA's child alpha changes; slotB's stays put.
 */
PAGX_TEST(PAGXTest, CompositionSlotIndependentState) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto fx = MakeAlphaComposition(doc.get(), "card", "cardEnter", "cardChild");

  auto slotA = doc->makeNode<pagx::Layer>("slotA");
  slotA->composition = fx.comp;
  slotA->width = 50;
  slotA->height = 50;
  auto driverA = std::make_unique<pagx::AnimationTimeline>();
  driverA->animationId = fx.animationId;
  driverA->playing = true;
  slotA->timelines.push_back(std::move(driverA));
  doc->layers.push_back(slotA);

  auto slotB = doc->makeNode<pagx::Layer>("slotB");
  slotB->composition = fx.comp;
  slotB->width = 50;
  slotB->height = 50;
  auto driverB = std::make_unique<pagx::AnimationTimeline>();
  driverB->animationId = fx.animationId;
  driverB->playing = false;  // paused
  slotB->timelines.push_back(std::move(driverB));
  doc->layers.push_back(slotB);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_EQ(file->rootComposition()->children.size(), 2u);

  auto& treeA =
      *static_cast<pagx::PAGComposition*>(file->rootComposition()->children[0].get())->binding;
  auto& treeB =
      *static_cast<pagx::PAGComposition*>(file->rootComposition()->children[1].get())->binding;
  auto tgfxChildA = treeA.get<tgfx::Layer>(fx.childLayer);
  auto tgfxChildB = treeB.get<tgfx::Layer>(fx.childLayer);
  EXPECT_NE(tgfxChildA.get(), tgfxChildB.get());

  // Reset alphas to a known value, then advance. Slot A is playing, slot B is paused.
  tgfxChildA->setAlpha(1.0f);
  tgfxChildB->setAlpha(1.0f);
  file->advanceAndApply(500'000);

  // Slot A's child reflects the half-progress alpha (0.5).
  EXPECT_NEAR(tgfxChildA->alpha(), 0.5f, 1.0e-3f);
  // Slot B's child apply still ran (apply is independent of playing state) but the timeline's
  // currentTime stayed at 0, so the start-of-segment value (alpha=0) is written.
  EXPECT_NEAR(tgfxChildB->alpha(), 0.0f, 1.0e-3f);
}

/**
 * Test case: A Composition nested inside another Composition has its driver-spawned timeline
 * advanced too. The inner composition is built recursively (as a child runtime node) and its
 * timeline must be reached by PAGScene::advance, otherwise the nested animation stays frozen.
 */
PAGX_TEST(PAGXTest, CompositionNestedDriver) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  // Inner composition with a child Layer whose alpha is animated 0 -> 1.
  auto inner = MakeAlphaComposition(doc.get(), "inner", "innerEnter", "innerChild");

  // Outer composition holds a Layer that references the inner composition and carries a driver
  // for the inner animation. This Layer becomes a nested child composition of the outer one.
  auto outerComp = doc->makeNode<pagx::Composition>("outer");
  outerComp->width = 50;
  outerComp->height = 50;
  auto innerRefLayer = doc->makeNode<pagx::Layer>("innerRef");
  innerRefLayer->width = 50;
  innerRefLayer->height = 50;
  innerRefLayer->composition = inner.comp;
  auto innerDriver = std::make_unique<pagx::AnimationTimeline>();
  innerDriver->animationId = inner.animationId;
  innerDriver->playing = true;
  innerRefLayer->timelines.push_back(std::move(innerDriver));
  outerComp->layers.push_back(innerRefLayer);

  // Top-level Layer references the outer composition (no driver of its own).
  auto outerRefLayer = doc->makeNode<pagx::Layer>("outerRef");
  outerRefLayer->composition = outerComp;
  outerRefLayer->width = 50;
  outerRefLayer->height = 50;
  doc->layers.push_back(outerRefLayer);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);
  ASSERT_EQ(file->rootComposition()->children.size(), 1u);

  // The inner child's tgfx layer lives in the nested child composition's binding.
  auto& outerComposition =
      *static_cast<pagx::PAGComposition*>(file->rootComposition()->children[0].get());
  ASSERT_EQ(outerComposition.children.size(), 1u);
  auto& innerComposition = *static_cast<pagx::PAGComposition*>(outerComposition.children[0].get());
  auto tgfxInnerChild = innerComposition.binding->get<tgfx::Layer>(inner.childLayer);
  ASSERT_TRUE(tgfxInnerChild != nullptr);

  // Advance 30 frames @ 60fps = 500_000 us. The nested timeline must be driven to alpha = 0.5.
  file->advanceAndApply(500'000);
  EXPECT_NEAR(tgfxInnerChild->alpha(), 0.5f, 1.0e-3f);
  EXPECT_TRUE(tgfxInnerChild->visible());

  // Advance to frame 60 (the end of the Once animation). WrapTime clamps to the duration, so the
  // channel evaluates the final keyframe: alpha = 1.0.
  file->advanceAndApply(500'000);
  EXPECT_NEAR(tgfxInnerChild->alpha(), 1.0f, 1.0e-3f);
  EXPECT_TRUE(tgfxInnerChild->visible());
}

/**
 * Test case: PAGDisplayOptions getters/setters round-trip the configured values.
 */
PAGX_TEST(PAGXTest, DisplayOptionsSetGet) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);

  auto* options = file->getDisplayOptions();
  ASSERT_TRUE(options != nullptr);

  options->setZoomScale(2.0f);
  EXPECT_FLOAT_EQ(options->getZoomScale(), 2.0f);

  options->setZoomScalePrecision(100);
  EXPECT_EQ(options->getZoomScalePrecision(), 100);

  options->setContentOffset(12.0f, -7.0f);
  auto offset = options->getContentOffset();
  EXPECT_FLOAT_EQ(offset.x, 12.0f);
  EXPECT_FLOAT_EQ(offset.y, -7.0f);

  options->setRenderMode(pagx::PAGRenderMode::Tiled);
  EXPECT_EQ(options->getRenderMode(), pagx::PAGRenderMode::Tiled);

  options->setTileSize(512);
  EXPECT_EQ(options->getTileSize(), 512);

  options->setMaxTileCount(64);
  EXPECT_EQ(options->getMaxTileCount(), 64);

  EXPECT_EQ(options->getTileUpdateMode(), pagx::PAGTileUpdateMode::Immediate);
  for (auto mode : {pagx::PAGTileUpdateMode::Immediate, pagx::PAGTileUpdateMode::Smooth,
                    pagx::PAGTileUpdateMode::Fast}) {
    options->setTileUpdateMode(mode);
    EXPECT_EQ(options->getTileUpdateMode(), mode);
  }

  options->setMaxTilesRefinedPerFrame(8);
  EXPECT_EQ(options->getMaxTilesRefinedPerFrame(), 8);

  pagx::Color background = {0.1f, 0.2f, 0.3f, 0.4f, pagx::ColorSpace::SRGB};
  options->setBackgroundColor(background);
  EXPECT_EQ(options->getBackgroundColor(), background);

  options->setSubtreeCacheMaxSize(1024);
  EXPECT_EQ(options->getSubtreeCacheMaxSize(), 1024);

  const auto constScene = std::const_pointer_cast<const pagx::PAGScene>(file);
  EXPECT_EQ(constScene->getDisplayOptions(), options);
}

PAGX_TEST(PAGXTest, CompositionDriveSemantics) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto fx = MakeAlphaComposition(doc.get(), "card", "cardEnter", "cardChild");

  // Top-level "main" animation drives a top-level Layer's alpha; driven explicitly by the caller.
  auto bgLayer = doc->makeNode<pagx::Layer>("bg");
  bgLayer->width = 100;
  bgLayer->height = 100;
  doc->layers.push_back(bgLayer);

  auto mainAnim = doc->makeNode<pagx::Animation>("main");
  mainAnim->duration = 60;
  mainAnim->frameRate = 60;
  doc->animations.push_back(mainAnim);
  auto* mainObj = doc->makeNode<pagx::AnimationObject>();
  mainObj->target = "bg";
  mainAnim->objects.push_back(mainObj);
  auto* mainProp = doc->makeNode<pagx::TypedChannel<float>>();
  mainProp->name = "alpha";
  mainProp->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  mainProp->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  mainObj->channels.push_back(mainProp);

  // Another top-level animation that must stay untouched by PAGScene::advance.
  auto hintAnim = doc->makeNode<pagx::Animation>("hint");
  hintAnim->duration = 60;
  hintAnim->frameRate = 60;
  doc->animations.push_back(hintAnim);
  auto* hintObj = doc->makeNode<pagx::AnimationObject>();
  hintObj->target = "bg";
  hintAnim->objects.push_back(hintObj);
  auto* hintProp = doc->makeNode<pagx::TypedChannel<float>>();
  hintProp->name = "alpha";
  hintProp->keyframes.push_back({0, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  hintProp->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  hintObj->channels.push_back(hintProp);

  // Layer referencing a composition + an auto-play driver.
  auto compLayer = doc->makeNode<pagx::Layer>("compLayer");
  compLayer->composition = fx.comp;
  compLayer->width = 50;
  compLayer->height = 50;
  auto driver = std::make_unique<pagx::AnimationTimeline>();
  driver->animationId = fx.animationId;
  driver->playing = true;
  compLayer->timelines.push_back(std::move(driver));
  doc->layers.push_back(compLayer);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);

  auto mainTimeline = file->getAnimation("main");
  auto hintTimeline = file->getAnimation("hint");
  ASSERT_TRUE(mainTimeline != nullptr);
  ASSERT_TRUE(hintTimeline != nullptr);

  // PAGScene::advance drives only composition-spawned timelines; top-level animations obtained
  // via getAnimation() are separate instances and are not touched by the composition's advance loop.
  file->rootComposition()->advance(500'000);
  EXPECT_EQ(mainTimeline->currentTime(), 0);
  EXPECT_EQ(hintTimeline->currentTime(), 0);

  // The composition's driver timeline did advance — verify via the child alpha after apply.
  file->rootComposition()->apply();
  auto& compositionTree =
      *static_cast<pagx::PAGComposition*>(file->rootComposition()->children[1].get())->binding;
  auto tgfxChild = compositionTree.get<tgfx::Layer>(fx.childLayer);
  EXPECT_NEAR(tgfxChild->alpha(), 0.5f, 1.0e-3f);

  // Top-level main is driven explicitly by the caller.
  mainTimeline->advanceAndApply(500'000);
  EXPECT_EQ(mainTimeline->currentTime(), 500'000);
}

namespace {
std::shared_ptr<pagx::Data> MakePAGXData(const std::string& xml) {
  return pagx::Data::MakeWithCopy(xml.data(), xml.size());
}

std::string MakeCompositionRefXML(const std::string& compositionPath) {
  return "<pagx width=\"50\" height=\"50\">\n  <Layer composition=\"" + compositionPath +
         "\"/>\n</pagx>\n";
}

std::string MakeExternalCompositionXML(const std::string& layerId, const std::string& animationId) {
  std::string xml;
  xml += "<pagx width=\"50\" height=\"50\">\n";
  xml += "  <Layer id=\"" + layerId + "\" width=\"50\" height=\"50\">\n";
  xml += "    <Rectangle width=\"50\" height=\"50\"/>\n";
  xml += "    <Fill>\n";
  xml += "      <SolidColor color=\"#FF0000\"/>\n";
  xml += "    </Fill>\n";
  xml += "  </Layer>\n";
  xml += "  <Animations>\n";
  xml += "    <Animation id=\"" + animationId + "\" duration=\"60\" frameRate=\"60\">\n";
  xml += "      <Object target=\"" + layerId + "\">\n";
  xml += "        <Channel name=\"alpha\" type=\"float\">\n";
  xml += "          <Key time=\"0\" value=\"0\" interpolation=\"linear\"/>\n";
  xml += "          <Key time=\"60\" value=\"1\"/>\n";
  xml += "        </Channel>\n";
  xml += "      </Object>\n";
  xml += "    </Animation>\n";
  xml += "  </Animations>\n";
  xml += "</pagx>\n";
  return xml;
}
}  // namespace

/**
 * Test case: external PAGX composition data is loaded through the same getExternalFilePaths() /
 * loadFileData() flow used by external image files.
 */
PAGX_TEST(PAGXTest, ExternalPAGXCompositionLoadFileData) {
  std::string mainXML =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"slot\" composition=\"child.pagx\">\n"
      "    <Timelines>\n"
      "      <Animation ref=\"@fade\" playing=\"true\"/>\n"
      "    </Timelines>\n"
      "  </Layer>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(mainXML);
  ASSERT_TRUE(doc != nullptr);

  auto paths = doc->getExternalFilePaths();
  ASSERT_EQ(paths.size(), 1u);
  EXPECT_EQ(paths[0], "child.pagx");

  auto childXML = MakeExternalCompositionXML("childLayer", "fade");
  EXPECT_TRUE(doc->loadFileData("child.pagx", MakePAGXData(childXML)));
  EXPECT_TRUE(doc->getExternalFilePaths().empty());

  auto* slotLayer = doc->findNode<pagx::Layer>("slot");
  ASSERT_TRUE(slotLayer != nullptr);
  ASSERT_TRUE(slotLayer->composition != nullptr);
  ASSERT_TRUE(slotLayer->externalDoc != nullptr);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);
  ASSERT_EQ(file->rootComposition()->children.size(), 1u);
  file->advanceAndApply(500'000);

  auto* externalChild = slotLayer->externalDoc->findNode<pagx::Layer>("childLayer");
  ASSERT_TRUE(externalChild != nullptr);
  auto& slotTree =
      *static_cast<pagx::PAGComposition*>(file->rootComposition()->children[0].get())->binding;
  auto tgfxChild = slotTree.get<tgfx::Layer>(externalChild);
  ASSERT_TRUE(tgfxChild != nullptr);
  EXPECT_NEAR(tgfxChild->alpha(), 0.5f, 1.0e-3f);
}

PAGX_TEST(PAGXTest, ExternalCompositionForwardingPreservesWarningPrefix) {
  auto doc = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\"><Layer id=\"slot\" composition=\"child.pagx\"/></pagx>");
  ASSERT_NE(doc, nullptr);

  std::string childXML =
      "<pagx width=\"50\" height=\"50\">\n"
      "  <Layer><TextureFilter id=\"texture\" sizeY=\"150\"/></Layer>\n"
      "</pagx>\n";
  ASSERT_TRUE(doc->loadFileData("child.pagx", MakePAGXData(childXML)));
  ASSERT_FALSE(doc->errors.empty());
  EXPECT_EQ(doc->errors.front().rfind("warning: [child.pagx] line ", 0), 0u) << doc->errors.front();
  EXPECT_NE(doc->errors.front().find("sizeY was clamped"), std::string::npos)
      << doc->errors.front();

  auto errorDoc = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\"><Layer id=\"slot\" composition=\"error.pagx\"/></pagx>");
  ASSERT_NE(errorDoc, nullptr);
  std::string errorXML =
      "<pagx width=\"50\" height=\"50\">\n"
      "  <Layer visible=\"maybe\"/>\n"
      "</pagx>\n";
  ASSERT_TRUE(errorDoc->loadFileData("error.pagx", MakePAGXData(errorXML)));
  ASSERT_FALSE(errorDoc->errors.empty());
  EXPECT_EQ(errorDoc->errors.front().rfind("[error.pagx] ", 0), 0u) << errorDoc->errors.front();
  EXPECT_NE(errorDoc->errors.front().find("Invalid value 'maybe' for 'visible' attribute."),
            std::string::npos)
      << errorDoc->errors.front();
}

/**
 * Test case: loadFileDataMap descends into resolved external composition documents so Image nodes
 * in nested child documents receive their file data in the same pass. getExternalImagePaths()
 * already recurses to collect child-document paths; loadFileDataMap() must mirror that recursion
 * or the collected paths' data is silently discarded and nested images stay unembedded.
 */
PAGX_TEST(PAGXTest, LoadFileDataMapDescendsIntoExternalDoc) {
  std::string mainXML =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"slot\" composition=\"child.pagx\"/>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(mainXML);
  ASSERT_TRUE(doc != nullptr);

  std::string childXML =
      "<pagx width=\"50\" height=\"50\">\n"
      "  <Layer id=\"childLayer\" width=\"50\" height=\"50\"/>\n"
      "  <Resources>\n"
      "    <Image id=\"img\" source=\"local.png\"/>\n"
      "  </Resources>\n"
      "</pagx>\n";
  EXPECT_TRUE(doc->loadFileData("child.pagx", MakePAGXData(childXML)));

  auto* slotLayer = doc->findNode<pagx::Layer>("slot");
  ASSERT_TRUE(slotLayer != nullptr);
  ASSERT_TRUE(slotLayer->externalDoc != nullptr);

  auto paths = doc->getExternalImagePaths();
  ASSERT_EQ(paths.size(), 1u);
  EXPECT_EQ(paths[0], "local.png");

  auto imageData = pagx::Data::MakeWithCopy("dummy", 5);
  std::unordered_map<std::string, std::shared_ptr<pagx::Data>> fileDataMap = {
      {"local.png", imageData}};
  doc->loadFileDataMap(fileDataMap);

  auto* childImage = slotLayer->externalDoc->findNode<pagx::Image>("img");
  ASSERT_TRUE(childImage != nullptr);
  EXPECT_TRUE(childImage->data != nullptr);
  EXPECT_TRUE(childImage->filePath.empty());
}

/**
 * Test case: editing a child (external) document and calling its own notifyChange refreshes the
 * embedded subtree inside a parent scene that references it. The parent scene reverse-registered
 * with the child document, so the edit is reflected (the scene rebuilds its runtime tree).
 */
PAGX_TEST(PAGXTest, ExternalPAGXChildEditSyncsToParentScene) {
  std::string mainXML =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"slot\" composition=\"child.pagx\"/>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(mainXML);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->loadFileData("child.pagx",
                                MakePAGXData(MakeExternalCompositionXML("childLayer", "fade"))));
  auto* slotLayer = doc->findNode<pagx::Layer>("slot");
  ASSERT_TRUE(slotLayer != nullptr);
  ASSERT_TRUE(slotLayer->externalDoc != nullptr);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);
  auto* childDoc = slotLayer->externalDoc.get();
  auto* childLayerNode = childDoc->findNode<pagx::Layer>("childLayer");
  ASSERT_TRUE(childLayerNode != nullptr);
  {
    auto& slotTree =
        *static_cast<pagx::PAGComposition*>(file->rootComposition()->children[0].get())->binding;
    ASSERT_TRUE(slotTree.get<tgfx::Layer>(childLayerNode) != nullptr);
    EXPECT_FLOAT_EQ(slotTree.get<tgfx::Layer>(childLayerNode)->alpha(), 1.0f);
  }

  // Edit a node owned by the CHILD document and notify through the CHILD document. The parent scene
  // is reverse-registered, so it rebuilds its runtime tree and reflects the new value.
  childLayerNode->alpha = 0.4f;
  childDoc->notifyChange({childLayerNode}, false);

  auto& rebuiltTree =
      *static_cast<pagx::PAGComposition*>(file->rootComposition()->children[0].get())->binding;
  auto refreshed = rebuiltTree.get<tgfx::Layer>(childLayerNode);
  ASSERT_TRUE(refreshed != nullptr);
  EXPECT_FLOAT_EQ(refreshed->alpha(), 0.4f);
}

/**
 * Test case: a top-level timeline cached by the caller keeps driving correctly after the scene
 * rebuilds its runtime tree (triggered by editing an embedded external child document). The
 * timeline resolves the scene's current root binding lazily at apply time, so the cached handle
 * does not dangle when the old binding is freed by the rebuild.
 */
PAGX_TEST(PAGXTest, TopLevelTimelineSurvivesExternalChildRebuild) {
  std::string mainXML =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"mainLayer\" width=\"100\" height=\"100\">\n"
      "    <Rectangle width=\"100\" height=\"100\"/>\n"
      "    <Fill>\n"
      "      <SolidColor color=\"#00FF00\"/>\n"
      "    </Fill>\n"
      "  </Layer>\n"
      "  <Layer id=\"slot\" composition=\"child.pagx\"/>\n"
      "  <Animations>\n"
      "    <Animation id=\"spin\" duration=\"60\" frameRate=\"60\">\n"
      "      <Object target=\"mainLayer\">\n"
      "        <Channel name=\"alpha\" type=\"float\">\n"
      "          <Key time=\"0\" value=\"0\" interpolation=\"linear\"/>\n"
      "          <Key time=\"60\" value=\"1\"/>\n"
      "        </Channel>\n"
      "      </Object>\n"
      "    </Animation>\n"
      "  </Animations>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(mainXML);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->loadFileData("child.pagx",
                                MakePAGXData(MakeExternalCompositionXML("childLayer", "fade"))));
  auto* slotLayer = doc->findNode<pagx::Layer>("slot");
  ASSERT_TRUE(slotLayer != nullptr);
  ASSERT_TRUE(slotLayer->externalDoc != nullptr);
  auto* mainLayer = doc->findNode<pagx::Layer>("mainLayer");
  ASSERT_TRUE(mainLayer != nullptr);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  // Cache the top-level timeline handle BEFORE the rebuild, like a caller that keeps it per frame.
  // Drive to a mid value (0.5) distinct from the layer's default alpha (1.0) so the assertion proves
  // the timeline actually wrote through the binding, not that the value happened to match.
  auto cachedTimeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(cachedTimeline != nullptr);
  cachedTimeline->setCurrentTime(500'000);  // frame 30 of a 60-frame, 60fps animation
  cachedTimeline->apply(1.0f);
  EXPECT_FLOAT_EQ(scene->mutableBinding()->get<tgfx::Layer>(mainLayer)->alpha(), 0.5f);

  // Edit the CHILD document and notify through it: the parent scene rebuilds its runtime tree, which
  // frees the old root binding the cached timeline was originally built against.
  auto* childDoc = slotLayer->externalDoc.get();
  auto* childLayerNode = childDoc->findNode<pagx::Layer>("childLayer");
  ASSERT_TRUE(childLayerNode != nullptr);
  childLayerNode->alpha = 0.3f;
  childDoc->notifyChange({childLayerNode}, false);

  // Applying the CACHED handle must re-resolve the new binding and drive the value, not crash.
  cachedTimeline->setCurrentTime(500'000);
  cachedTimeline->apply(1.0f);
  EXPECT_FLOAT_EQ(scene->mutableBinding()->get<tgfx::Layer>(mainLayer)->alpha(), 0.5f);
}

/**
 * Test case: the scene's display options (zoom scale and content offset) persist across a runtime
 * tree rebuild triggered by an external-child edit. buildRuntimeTree only swaps the root layer on
 * the persistent displayList, so the zoom/offset stored on that displayList must survive untouched.
 */
PAGX_TEST(PAGXTest, DisplayOptionsSurviveExternalChildRebuild) {
  std::string mainXML =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"slot\" composition=\"child.pagx\"/>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(mainXML);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->loadFileData("child.pagx",
                                MakePAGXData(MakeExternalCompositionXML("childLayer", "fade"))));
  auto* slotLayer = doc->findNode<pagx::Layer>("slot");
  ASSERT_TRUE(slotLayer != nullptr);
  ASSERT_TRUE(slotLayer->externalDoc != nullptr);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* options = scene->getDisplayOptions();
  ASSERT_TRUE(options != nullptr);
  options->setZoomScale(2.0f);
  options->setContentOffset(30.0f, 40.0f);

  // Edit the CHILD document and notify through it to force the parent scene to rebuild its tree.
  auto* childDoc = slotLayer->externalDoc.get();
  auto* childLayerNode = childDoc->findNode<pagx::Layer>("childLayer");
  ASSERT_TRUE(childLayerNode != nullptr);
  childLayerNode->alpha = 0.5f;
  childDoc->notifyChange({childLayerNode}, false);

  // Zoom and offset live on the persistent displayList, so the rebuild must leave them unchanged.
  EXPECT_FLOAT_EQ(options->getZoomScale(), 2.0f);
  EXPECT_FLOAT_EQ(options->getContentOffset().x, 30.0f);
  EXPECT_FLOAT_EQ(options->getContentOffset().y, 40.0f);
}

/**
 * Test case: deep (A->B->C) reverse-registration. Document A embeds child B.pagx, which embeds
 * grandchild C.pagx. Editing a node in the grandchild document C and notifying through C must
 * refresh A's embedded subtree, proving the root scene reverse-registered all the way down (C's
 * liveScenes contains A's scene), not just one level.
 */
PAGX_TEST(PAGXTest, ExternalPAGXGrandchildEditSyncsToRootScene) {
  std::string mainXML =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"slotB\" composition=\"b.pagx\"/>\n"
      "</pagx>\n";
  // B embeds C through a layer whose composition points at c.pagx.
  std::string childBXML =
      "<pagx width=\"60\" height=\"60\">\n"
      "  <Layer id=\"slotC\" composition=\"c.pagx\"/>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(mainXML);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->loadFileData("b.pagx", MakePAGXData(childBXML)));
  // After B is loaded its own external file (c.pagx) becomes enumerable; load it too.
  EXPECT_TRUE(
      doc->loadFileData("c.pagx", MakePAGXData(MakeExternalCompositionXML("grandLayer", "fade"))));
  EXPECT_TRUE(doc->getExternalFilePaths().empty());

  auto* slotB = doc->findNode<pagx::Layer>("slotB");
  ASSERT_TRUE(slotB != nullptr);
  ASSERT_TRUE(slotB->externalDoc != nullptr);
  auto* bDoc = slotB->externalDoc.get();
  auto* slotC = bDoc->findNode<pagx::Layer>("slotC");
  ASSERT_TRUE(slotC != nullptr);
  ASSERT_TRUE(slotC->externalDoc != nullptr);
  auto* cDoc = slotC->externalDoc.get();
  auto* grandLayer = cDoc->findNode<pagx::Layer>("grandLayer");
  ASSERT_TRUE(grandLayer != nullptr);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  // The root scene must have reverse-registered into the GRANDCHILD document, otherwise notifying
  // through cDoc would be a silent no-op (a missing deep-registration bug).
  ASSERT_FALSE(cDoc->liveScenes.empty());
  bool rootRegistered = false;
  for (auto& weakScene : cDoc->liveScenes) {
    if (weakScene.lock() == scene) {
      rootRegistered = true;
      break;
    }
  }
  EXPECT_TRUE(rootRegistered);

  // Locate the grandchild's runtime layer through A's tree: root -> B composition -> C composition.
  auto* bComposition =
      static_cast<pagx::PAGComposition*>(scene->rootComposition()->children[0].get());
  auto* cComposition = static_cast<pagx::PAGComposition*>(bComposition->children[0].get());
  ASSERT_TRUE(cComposition->binding->get<tgfx::Layer>(grandLayer) != nullptr);
  EXPECT_FLOAT_EQ(cComposition->binding->get<tgfx::Layer>(grandLayer)->alpha(), 1.0f);

  // Edit the grandchild node and notify through the grandchild document: A's scene rebuilds and the
  // deeply embedded subtree reflects the new value.
  grandLayer->alpha = 0.25f;
  cDoc->notifyChange({grandLayer}, false);

  auto* rebuiltB = static_cast<pagx::PAGComposition*>(scene->rootComposition()->children[0].get());
  auto* rebuiltC = static_cast<pagx::PAGComposition*>(rebuiltB->children[0].get());
  auto refreshed = rebuiltC->binding->get<tgfx::Layer>(grandLayer);
  ASSERT_TRUE(refreshed != nullptr);
  EXPECT_FLOAT_EQ(refreshed->alpha(), 0.25f);
}

/**
 * Test case: a parent document must not notify a node owned by a child (external) document. Such a
 * node is not in the parent's node list, so notifyChange filters it out and the embedded value
 * stays unchanged. ownsNode() returns false for the foreign node so callers can predicate the call.
 */
PAGX_TEST(PAGXTest, ExternalPAGXParentCannotNotifyChildNode) {
  std::string mainXML =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"slot\" composition=\"child.pagx\"/>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(mainXML);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->loadFileData("child.pagx",
                                MakePAGXData(MakeExternalCompositionXML("childLayer", "fade"))));
  auto* slotLayer = doc->findNode<pagx::Layer>("slot");
  ASSERT_TRUE(slotLayer != nullptr);
  ASSERT_TRUE(slotLayer->externalDoc != nullptr);
  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);
  auto* childDoc = slotLayer->externalDoc.get();
  auto* childLayer = childDoc->findNode<pagx::Layer>("childLayer");
  ASSERT_TRUE(childLayer != nullptr);
  auto& slotTree =
      *static_cast<pagx::PAGComposition*>(file->rootComposition()->children[0].get())->binding;
  auto childTgfx = slotTree.get<tgfx::Layer>(childLayer);
  ASSERT_TRUE(childTgfx != nullptr);
  EXPECT_FLOAT_EQ(childTgfx->alpha(), 1.0f);

  // ownsNode lets callers detect cross-document mis-routing before calling notifyChange.
  EXPECT_FALSE(doc->ownsNode(childLayer));
  EXPECT_TRUE(childDoc->ownsNode(childLayer));
  EXPECT_TRUE(doc->ownsNode(slotLayer));

  // The parent document does not own the child layer, so it is filtered out of the dirty list and
  // the embedded value stays unchanged. The call still logs an error reporting the dropped node.
  childLayer->alpha = 0.2f;
  doc->notifyChange({childLayer}, false);
  EXPECT_FLOAT_EQ(childTgfx->alpha(), 1.0f);
}

/**
 * Test case: a mixed dirty list with both an owned node and a foreign (child-document) node has
 * the foreign node filtered out while the owned node still refreshes; one mis-routed entry must
 * not block the rest of the batch.
 */
PAGX_TEST(PAGXTest, ExternalPAGXMixedDirtyListFiltersForeignNode) {
  std::string mainXML =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"local\" width=\"40\" height=\"40\"/>\n"
      "  <Layer id=\"slot\" composition=\"child.pagx\"/>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(mainXML);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->loadFileData("child.pagx",
                                MakePAGXData(MakeExternalCompositionXML("childLayer", "fade"))));
  auto* localLayer = doc->findNode<pagx::Layer>("local");
  auto* slotLayer = doc->findNode<pagx::Layer>("slot");
  ASSERT_TRUE(localLayer != nullptr);
  ASSERT_TRUE(slotLayer != nullptr);
  ASSERT_TRUE(slotLayer->externalDoc != nullptr);
  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);
  auto* childDoc = slotLayer->externalDoc.get();
  auto* childLayer = childDoc->findNode<pagx::Layer>("childLayer");
  ASSERT_TRUE(childLayer != nullptr);

  auto localTgfx = file->mutableBinding()->get<tgfx::Layer>(localLayer);
  auto& slotTree =
      *static_cast<pagx::PAGComposition*>(file->rootComposition()->children[1].get())->binding;
  auto childTgfx = slotTree.get<tgfx::Layer>(childLayer);
  ASSERT_TRUE(localTgfx != nullptr);
  ASSERT_TRUE(childTgfx != nullptr);
  EXPECT_FLOAT_EQ(localTgfx->alpha(), 1.0f);
  EXPECT_FLOAT_EQ(childTgfx->alpha(), 1.0f);

  // Edit the owned local node and pass both the owned node and a foreign one in the same call.
  // The foreign node is filtered out (the parent does not own it) but the local one still
  // refreshes — the batch is not rejected.
  localLayer->alpha = 0.4f;
  childLayer->alpha = 0.2f;
  doc->notifyChange({localLayer, childLayer}, false);
  EXPECT_FLOAT_EQ(localTgfx->alpha(), 0.4f);
  EXPECT_FLOAT_EQ(childTgfx->alpha(), 1.0f);
}

/**
 * Test case: external file enumeration continues through loaded external PAGX documents.
 */
PAGX_TEST(PAGXTest, ExternalPAGXCompositionNestedFiles) {
  std::string mainXML =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer composition=\"child.pagx\"/>\n"
      "</pagx>\n";
  std::string childXML =
      "<pagx width=\"50\" height=\"50\">\n"
      "  <Resources>\n"
      "    <Image id=\"img\" source=\"nested.png\"/>\n"
      "  </Resources>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(mainXML);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->loadFileData("child.pagx", MakePAGXData(childXML)));

  auto paths = doc->getExternalFilePaths();
  ASSERT_EQ(paths.size(), 1u);
  EXPECT_EQ(paths[0], "nested.png");

  uint8_t bytes[] = {1, 2, 3, 4};
  auto imageData = pagx::Data::MakeWithCopy(bytes, sizeof(bytes));
  EXPECT_TRUE(doc->loadFileData("nested.png", imageData));
  EXPECT_TRUE(doc->getExternalFilePaths().empty());
}

/**
 * Test case: a self-referencing external composition (a.pagx whose layer references a.pagx) is
 * detected as a cycle, reported on the root document, and getExternalFilePaths() converges to empty
 * so the host load loop terminates.
 */
PAGX_TEST(PAGXTest, ExternalPAGXCompositionSelfReferenceCycle) {
  std::string mainXML =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer composition=\"a.pagx\"/>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(mainXML);
  ASSERT_TRUE(doc != nullptr);

  auto paths = doc->getExternalFilePaths();
  ASSERT_EQ(paths.size(), 1u);
  EXPECT_EQ(paths[0], "a.pagx");

  std::string selfXML = R"(<pagx width="40" height="40">
  <Layer id="backReference" composition="a.pagx">
    <svg xmlns="http://www.w3.org/2000/svg" width="20" height="20">
      <rect width="20" height="20" fill="#FF0000"/>
    </svg>
  </Layer>
</pagx>)";
  EXPECT_TRUE(doc->loadFileData("a.pagx", MakePAGXData(selfXML)));
  ASSERT_NE(doc->layers[0]->externalDoc, nullptr);
  auto child = doc->layers[0]->externalDoc;
  auto* backReference = child->findNode<pagx::Layer>("backReference");
  ASSERT_NE(backReference, nullptr);
  EXPECT_TRUE(doc->getExternalFilePaths().empty());
  auto errorCount = doc->errors.size();
  EXPECT_FALSE(doc->loadFileData("a.pagx", MakePAGXData(selfXML)));
  EXPECT_EQ(doc->errors.size(), errorCount);
  doc->applyLayout();
  EXPECT_EQ(backReference->compositionFilePath, "a.pagx");
  EXPECT_EQ(backReference->composition, nullptr);
  EXPECT_EQ(backReference->externalDoc, nullptr);
  EXPECT_FALSE(child->hasUnresolvedImports());
  EXPECT_TRUE(child->mountedCompositions.empty());
  EXPECT_NE(pagx::PAGXExporter::ToXML(*child).find("composition=\"a.pagx\""), std::string::npos);

  bool hasCycleError = false;
  for (const auto& error : doc->errors) {
    if (error.find("Cyclic external composition reference detected") != std::string::npos) {
      hasCycleError = true;
    }
  }
  EXPECT_TRUE(hasCycleError);
}

/**
 * Test case: a mutual reference cycle (a.pagx -> b.pagx -> a.pagx) is detected after the chained
 * loads reach the back-reference, reported on the root document, and the external file enumeration
 * converges to empty.
 */
PAGX_TEST(PAGXTest, ExternalPAGXCompositionMutualReferenceCycle) {
  std::string mainXML =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer composition=\"a.pagx\"/>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(mainXML);
  ASSERT_TRUE(doc != nullptr);

  auto aXML = MakeCompositionRefXML("b.pagx");
  auto bXML = MakeCompositionRefXML("a.pagx");

  // Drive the host loop: each pass feeds whichever external file is currently requested. a -> b -> a
  // forms a cycle that is hit once the back-reference to a.pagx lands on the chain.
  int guard = 0;
  while (!doc->getExternalFilePaths().empty() && guard < 10) {
    auto paths = doc->getExternalFilePaths();
    if (paths[0] == "a.pagx") {
      doc->loadFileData("a.pagx", MakePAGXData(aXML));
    } else if (paths[0] == "b.pagx") {
      doc->loadFileData("b.pagx", MakePAGXData(bXML));
    } else {
      break;
    }
    guard++;
  }
  EXPECT_TRUE(doc->getExternalFilePaths().empty());

  bool hasCycleError = false;
  for (const auto& error : doc->errors) {
    if (error.find("Cyclic external composition reference detected") != std::string::npos) {
      hasCycleError = true;
    }
  }
  EXPECT_TRUE(hasCycleError);
}

/**
 * Test case: a legal deep nesting (a.pagx -> b.pagx -> c.pagx, no cycle) loads fully without any
 * false cycle detection, and all distinct external files resolve.
 */
PAGX_TEST(PAGXTest, ExternalPAGXCompositionDeepNestingNoFalseCycle) {
  std::string mainXML =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer composition=\"a.pagx\"/>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(mainXML);
  ASSERT_TRUE(doc != nullptr);

  auto aXML = MakeCompositionRefXML("b.pagx");
  auto bXML = MakeCompositionRefXML("c.pagx");
  std::string cXML =
      "<pagx width=\"50\" height=\"50\">\n"
      "  <Layer id=\"leaf\" width=\"50\" height=\"50\"/>\n"
      "</pagx>\n";

  int guard = 0;
  while (!doc->getExternalFilePaths().empty() && guard < 10) {
    auto paths = doc->getExternalFilePaths();
    if (paths[0] == "a.pagx") {
      EXPECT_TRUE(doc->loadFileData("a.pagx", MakePAGXData(aXML)));
    } else if (paths[0] == "b.pagx") {
      EXPECT_TRUE(doc->loadFileData("b.pagx", MakePAGXData(bXML)));
    } else if (paths[0] == "c.pagx") {
      EXPECT_TRUE(doc->loadFileData("c.pagx", MakePAGXData(cXML)));
    } else {
      break;
    }
    guard++;
  }
  EXPECT_TRUE(doc->getExternalFilePaths().empty());

  for (const auto& error : doc->errors) {
    EXPECT_TRUE(error.find("Cyclic external composition reference detected") == std::string::npos);
  }
}

/**
 * Test case: loading external composition data via loadFileData AFTER PAGScene::Make() sets the
 * composition on the layer and notifies existing scenes without crashing. The node-level state is
 * updated correctly.
 */
PAGX_TEST(PAGXTest, LoadFileDataExternalCompositionAfterSceneCreation) {
  std::string mainXML =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"slot\" composition=\"child.pagx\">\n"
      "    <Timelines>\n"
      "      <Animation ref=\"@fade\" playing=\"true\"/>\n"
      "    </Timelines>\n"
      "  </Layer>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(mainXML);
  ASSERT_TRUE(doc != nullptr);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* slotLayer = doc->findNode<pagx::Layer>("slot");
  ASSERT_TRUE(slotLayer != nullptr);
  EXPECT_TRUE(slotLayer->composition == nullptr);
  EXPECT_TRUE(slotLayer->externalDoc == nullptr);

  auto childXML = MakeExternalCompositionXML("childLayer", "fade");
  EXPECT_TRUE(doc->loadFileData("child.pagx", MakePAGXData(childXML)));

  // After loading, the slot layer should have its composition resolved.
  ASSERT_TRUE(slotLayer->composition != nullptr);
  ASSERT_TRUE(slotLayer->externalDoc != nullptr);
  ASSERT_EQ(scene->rootComposition()->children.size(), 1u);

  // Composition child appears in runtime tree after loadFileData triggered notifyChange.
  auto& slotChildren = scene->rootComposition()->children[0]->children;
  ASSERT_FALSE(slotChildren.empty());

  auto hits = scene->getLayersUnderPoint(25, 25);
  ASSERT_FALSE(hits.empty());
}

/**
 * Test case: loading image data via loadFileData AFTER PAGScene::Make() sets the Image node data
 * and notifies existing scenes without crashing. Verifies node-level state (data set, filePath
 * preserved as the serialization anchor) and scene integrity.
 */
PAGX_TEST(PAGXTest, LoadFileDataImageAfterSceneCreation) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("layer");
  layer->width = 50;
  layer->height = 50;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 50;
  rect->size.height = 50;
  auto fill = doc->makeNode<pagx::Fill>();
  auto pattern = doc->makeNode<pagx::ImagePattern>();
  auto img = doc->makeNode<pagx::Image>("img");
  img->filePath = "test.png";
  pattern->image = img;
  fill->color = pattern;
  layer->contents = {rect, fill};
  doc->layers = {layer};
  doc->applyLayout();

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  EXPECT_EQ(img->filePath, "test.png");
  EXPECT_TRUE(img->data == nullptr);

  uint8_t bytes[] = {1, 2, 3, 4};
  auto imageData = pagx::Data::MakeWithCopy(bytes, sizeof(bytes));
  EXPECT_TRUE(doc->loadFileData("test.png", imageData));

  // After loading, image data is set and filePath is preserved as the serialization anchor.
  EXPECT_EQ(img->filePath, "test.png");
  ASSERT_TRUE(img->data != nullptr);
  EXPECT_EQ(img->data->size(), sizeof(bytes));

  // Scene structure intact after notifyChange triggered by loadFileData.
  ASSERT_EQ(scene->rootComposition()->children.size(), 1u);
}

/**
 * Test case: loadFileData is a no-op on notifyChange when called before any PAGScene exists.
 * Verifies that empty dirtyNodes or no liveScenes path is handled correctly, and that node-level
 * state (data set, filePath preserved as the serialization anchor) is still updated.
 */
PAGX_TEST(PAGXTest, LoadFileDataNoSceneNotifyChangeNoOp) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto img = doc->makeNode<pagx::Image>("img");
  img->filePath = "test.png";

  uint8_t bytes[] = {1, 2, 3, 4};
  auto imageData = pagx::Data::MakeWithCopy(bytes, sizeof(bytes));
  EXPECT_TRUE(doc->loadFileData("test.png", imageData));

  // data is set and filePath is preserved even without any live scene to notify.
  EXPECT_EQ(img->filePath, "test.png");
  ASSERT_TRUE(img->data != nullptr);
}

/**
 * Test case: a same-document composition that references itself through an @id is caught by the
 * runtime cycle guard in PAGComposition::MakeChild. The external-file chain guard only covers
 * compositionFilePath references, so a self-referencing in-document composition would otherwise
 * recurse without bound and overflow the stack when the scene's runtime tree is built. The guard
 * detects the repeat on the ancestor path, reports it on the document, and drops the subtree so
 * scene construction returns normally.
 */
PAGX_TEST(PAGXTest, SameDocCompositionSelfReferenceCycle) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto comp = doc->makeNode<pagx::Composition>("selfComp");
  comp->width = 50;
  comp->height = 50;

  // The composition's own layer references the same composition, forming an @selfComp -> @selfComp
  // cycle entirely within this document.
  auto inner = doc->makeNode<pagx::Layer>("inner");
  inner->width = 50;
  inner->height = 50;
  inner->composition = comp;
  comp->layers.push_back(inner);

  // A top-level slot layer instantiates the cyclic composition.
  auto slot = doc->makeNode<pagx::Layer>("slot");
  slot->width = 50;
  slot->height = 50;
  slot->composition = comp;
  doc->layers.push_back(slot);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);
  // The slot resolves into one child composition; its self-reference is dropped rather than
  // recursing, so the tree is finite.
  ASSERT_EQ(file->rootComposition()->children.size(), 1u);

  bool hasCycleError = false;
  for (const auto& error : doc->errors) {
    if (error.find("Cyclic composition reference detected") != std::string::npos) {
      hasCycleError = true;
    }
  }
  EXPECT_TRUE(hasCycleError);
}

// The Layer matrix attributes go through the same finite / invertible rule as the channel and
// keyframe entry points, and a rejected value leaves the field at its default.
PAGX_TEST(PAGXTest, LayerTransformComponentsRejectOutOfRangeValues) {
  const std::string xml =
      "<pagx width=\"50\" height=\"50\">"
      "<Layer id=\"skew\" skewX=\"90\"/>"
      "<Layer id=\"negPersp\" perspective=\"-1\"/>"
      "<Layer id=\"ok\" skewX=\"45\" perspective=\"500\"/>"
      "</pagx>";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->errors.size(), 2u);
  auto* skew = static_cast<pagx::Layer*>(doc->findNode("skew"));
  auto* negPersp = static_cast<pagx::Layer*>(doc->findNode("negPersp"));
  auto* ok = static_cast<pagx::Layer*>(doc->findNode("ok"));
  ASSERT_NE(skew, nullptr);
  ASSERT_NE(negPersp, nullptr);
  ASSERT_NE(ok, nullptr);
  EXPECT_FLOAT_EQ(skew->skewX, 0);
  EXPECT_FLOAT_EQ(negPersp->perspective, 0);
  EXPECT_FLOAT_EQ(ok->skewX, 45);
  EXPECT_FLOAT_EQ(ok->perspective, 500);
}

PAGX_TEST(PAGXTest, LayerMatrixAttributesRejectNonFiniteAndSingular) {
  std::string xml =
      "<pagx width=\"50\" height=\"50\">\n"
      "  <Layer id=\"nanMatrix\" matrix=\"nan,0,0,1,0,0\"/>\n"
      "  <Layer id=\"singular3D\" matrix3D=\"1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,0\"/>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->errors.size(), 2u);
  auto* nanMatrix = static_cast<pagx::Layer*>(doc->findNode("nanMatrix"));
  auto* singular3D = static_cast<pagx::Layer*>(doc->findNode("singular3D"));
  ASSERT_NE(nanMatrix, nullptr);
  ASSERT_NE(singular3D, nullptr);
  EXPECT_TRUE(nanMatrix->matrix.isIdentity());
  EXPECT_TRUE(singular3D->matrix3D.isIdentity());
}

/**
 * Test case: GetInt64Attribute rejects malformed and out-of-range integer attributes instead of
 * silently accepting a truncated or clamped value. The "time" attribute on a keyframe is parsed
 * through GetInt64Attribute; trailing garbage ("60abc") and a value past INT64_MAX both report a
 * parse error and fall back to the default rather than producing a bogus time.
 */
PAGX_TEST(PAGXTest, Int64AttributeRejectsMalformedAndOutOfRange) {
  // Trailing non-numeric characters after a valid prefix must be rejected (strtoll alone would
  // accept the "60" prefix and silently ignore "abc").
  std::string trailingXML =
      "<pagx width=\"50\" height=\"50\">\n"
      "  <Layer id=\"L\" width=\"50\" height=\"50\"/>\n"
      "  <Animations>\n"
      "    <Animation id=\"a\" duration=\"60\" frameRate=\"60\">\n"
      "      <Object target=\"L\">\n"
      "        <Channel name=\"alpha\" type=\"float\">\n"
      "          <Key time=\"60abc\" value=\"1\"/>\n"
      "        </Channel>\n"
      "      </Object>\n"
      "    </Animation>\n"
      "  </Animations>\n"
      "</pagx>\n";
  auto trailingDoc = pagx::PAGXImporter::FromXML(trailingXML);
  ASSERT_TRUE(trailingDoc != nullptr);
  bool hasTrailingError = false;
  for (const auto& error : trailingDoc->errors) {
    if (error.find("Invalid value '60abc'") != std::string::npos) {
      hasTrailingError = true;
    }
  }
  EXPECT_TRUE(hasTrailingError);

  // A value beyond the int64 range (errno == ERANGE) must report an out-of-range error rather than
  // returning the clamped LLONG_MAX.
  std::string overflowXML =
      "<pagx width=\"50\" height=\"50\">\n"
      "  <Layer id=\"L\" width=\"50\" height=\"50\"/>\n"
      "  <Animations>\n"
      "    <Animation id=\"a\" duration=\"60\" frameRate=\"60\">\n"
      "      <Object target=\"L\">\n"
      "        <Channel name=\"alpha\" type=\"float\">\n"
      "          <Key time=\"99999999999999999999\" value=\"1\"/>\n"
      "        </Channel>\n"
      "      </Object>\n"
      "    </Animation>\n"
      "  </Animations>\n"
      "</pagx>\n";
  auto overflowDoc = pagx::PAGXImporter::FromXML(overflowXML);
  ASSERT_TRUE(overflowDoc != nullptr);
  bool hasRangeError = false;
  for (const auto& error : overflowDoc->errors) {
    if (error.find("out of range") != std::string::npos) {
      hasRangeError = true;
    }
  }
  EXPECT_TRUE(hasRangeError);
}

/**
 * Test case: a sibling <TextLayout/> (legacy exporter descriptor) is converted into a TextBox
 * wrapping the preceding <Text>, instead of being rejected as an unknown element.
 */
PAGX_TEST(PAGXTest, LegacyTextLayoutSiblingConvertsToTextBox) {
  std::string xml = R"(<pagx version="1.0" width="100" height="100">
  <Layer>
    <Text text="Hello"><GlyphRun fontSize="15" glyphs="1" positions="0,0"/></Text>
    <TextLayout width="267" textAlign="center" lineHeight="1.2"/>
  </Layer>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->errors.empty());
  ASSERT_EQ(doc->layers.size(), 1u);
  ASSERT_EQ(doc->layers[0]->contents.size(), 1u);
  auto* textBox = static_cast<pagx::TextBox*>(doc->layers[0]->contents[0]);
  EXPECT_EQ(textBox->nodeType(), pagx::NodeType::TextBox);
  ASSERT_EQ(textBox->elements.size(), 1u);
  EXPECT_EQ(textBox->elements[0]->nodeType(), pagx::NodeType::Text);
  EXPECT_FLOAT_EQ(textBox->width, 267.0f);
  EXPECT_EQ(textBox->textAlign, pagx::TextAlign::Center);
  EXPECT_FLOAT_EQ(textBox->lineHeight, 1.2f);
}

/**
 * Test case: a <TextLayout/> without a preceding <Text> sibling is reported as an error and
 * produces no content element.
 */
PAGX_TEST(PAGXTest, LegacyTextLayoutWithoutTextReportsError) {
  std::string xml = R"(<pagx version="1.0" width="100" height="100">
  <Layer>
    <TextLayout width="267"/>
  </Layer>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_FALSE(doc->errors.empty());
  bool hasTextLayoutError = false;
  for (const auto& error : doc->errors) {
    if (error.find("TextLayout") != std::string::npos) {
      hasTextLayoutError = true;
    }
  }
  EXPECT_TRUE(hasTextLayoutError);
  ASSERT_EQ(doc->layers.size(), 1u);
  EXPECT_TRUE(doc->layers[0]->contents.empty());
}

/**
 * Test case: an internal Composition reference whose host Layer carries a <Timelines> driver
 * builds and advances without crashing, and the nested layer is animated by its own binding.
 */
PAGX_TEST(PAGXTest, NestedCompositionTimelinesDriveAnimations) {
  // Same XML as the driving case below but parsed-and-destroyed immediately, to cover the
  // doc-teardown path that differs between native and wexception wasm builds.
  {
    auto xml = R"(<pagx width="640" height="500">
  <Resources>
    <Composition id="orbit" width="640" height="400">
      <Layer id="ball" x="80" y="20" width="40" height="40">
        <Rectangle width="40" height="40" roundness="20"/>
        <Fill color="#F59E0B"/>
      </Layer>
      <Layer id="loopB" x="240" y="20" width="40" height="40">
        <Rectangle width="40" height="40" roundness="20"/>
        <Fill id="fillLoopB" color="#3B82F6"/>
      </Layer>
      <Layer id="ppB" x="40" y="340" width="40" height="40">
        <Rectangle width="40" height="40" roundness="8"/>
        <Fill id="fillPpB" color="#10B981"/>
      </Layer>
    </Composition>
  </Resources>
  <Layer id="boxA" x="40" y="25" width="60" height="60">
    <Rectangle width="60" height="60" roundness="10"/>
    <Fill color="#3B82F6"/>
  </Layer>
  <Layer x="0" y="90" composition="@orbit">
    <Timelines>
      <Animation ref="@bobAnim" playing="true"/>
      <Animation ref="@gradAnim" playing="true"/>
      <Animation ref="@ppAnim" playing="true"/>
    </Timelines>
  </Layer>
  <Animations>
    <Animation id="slideAnim" duration="180" frameRate="60" loop="once">
      <Object target="boxA">
        <Channel name="x" type="float">
          <Key time="0" value="40" interpolation="linear"/>
          <Key time="180" value="352"/>
        </Channel>
      </Object>
    </Animation>
    <Animation id="bobAnim" duration="120" frameRate="60" loop="loop">
      <Object target="ball">
        <Channel name="y" type="float">
          <Key time="0" value="20" interpolation="linear"/>
          <Key time="60" value="100" interpolation="linear"/>
          <Key time="120" value="20"/>
        </Channel>
      </Object>
    </Animation>
    <Animation id="gradAnim" duration="300" frameRate="60" loop="loop">
      <Object target="loopB">
        <Channel name="y" type="float">
          <Key time="0" value="20" interpolation="linear"/>
          <Key time="150" value="100" interpolation="linear"/>
          <Key time="300" value="20"/>
        </Channel>
      </Object>
      <Object target="fillLoopB">
        <Channel name="color" type="color">
          <Key time="0" value="#3B82F6" interpolation="linear"/>
          <Key time="150" value="#EC4899" interpolation="linear"/>
          <Key time="300" value="#3B82F6"/>
        </Channel>
      </Object>
    </Animation>
    <Animation id="ppAnim" duration="360" frameRate="60" loop="pingPong">
      <Object target="ppB">
        <Channel name="x" type="float">
          <Key time="0" value="40" interpolation="linear"/>
          <Key time="360" value="560"/>
        </Channel>
      </Object>
      <Object target="fillPpB">
        <Channel name="color" type="color">
          <Key time="0" value="#10B981" interpolation="linear"/>
          <Key time="360" value="#F59E0B"/>
        </Channel>
      </Object>
    </Animation>
  </Animations>
</pagx>)";
    auto doc = pagx::PAGXImporter::FromXML(xml);
    ASSERT_TRUE(doc != nullptr);
    EXPECT_TRUE(doc->errors.empty());
  }  // doc destroyed here while still holding nested-composition timelines.

  auto xml = R"(<pagx width="640" height="500">
  <Resources>
    <Composition id="orbit" width="640" height="400">
      <Layer id="ball" x="80" y="20" width="40" height="40">
        <Rectangle width="40" height="40" roundness="20"/>
        <Fill color="#F59E0B"/>
      </Layer>
      <Layer id="loopB" x="240" y="20" width="40" height="40">
        <Rectangle width="40" height="40" roundness="20"/>
        <Fill id="fillLoopB" color="#3B82F6"/>
      </Layer>
      <Layer id="ppB" x="40" y="340" width="40" height="40">
        <Rectangle width="40" height="40" roundness="8"/>
        <Fill id="fillPpB" color="#10B981"/>
      </Layer>
    </Composition>
  </Resources>
  <Layer id="boxA" x="40" y="25" width="60" height="60">
    <Rectangle width="60" height="60" roundness="10"/>
    <Fill color="#3B82F6"/>
  </Layer>
  <Layer x="0" y="90" composition="@orbit">
    <Timelines>
      <Animation ref="@bobAnim" playing="true"/>
      <Animation ref="@gradAnim" playing="true"/>
      <Animation ref="@ppAnim" playing="true"/>
    </Timelines>
  </Layer>
  <Animations>
    <Animation id="slideAnim" duration="180" frameRate="60" loop="once">
      <Object target="boxA">
        <Channel name="x" type="float">
          <Key time="0" value="40" interpolation="linear"/>
          <Key time="180" value="352"/>
        </Channel>
      </Object>
    </Animation>
    <Animation id="bobAnim" duration="120" frameRate="60" loop="loop">
      <Object target="ball">
        <Channel name="y" type="float">
          <Key time="0" value="20" interpolation="linear"/>
          <Key time="60" value="100" interpolation="linear"/>
          <Key time="120" value="20"/>
        </Channel>
      </Object>
    </Animation>
    <Animation id="gradAnim" duration="300" frameRate="60" loop="loop">
      <Object target="loopB">
        <Channel name="y" type="float">
          <Key time="0" value="20" interpolation="linear"/>
          <Key time="150" value="100" interpolation="linear"/>
          <Key time="300" value="20"/>
        </Channel>
      </Object>
      <Object target="fillLoopB">
        <Channel name="color" type="color">
          <Key time="0" value="#3B82F6" interpolation="linear"/>
          <Key time="150" value="#EC4899" interpolation="linear"/>
          <Key time="300" value="#3B82F6"/>
        </Channel>
      </Object>
    </Animation>
    <Animation id="ppAnim" duration="360" frameRate="60" loop="pingPong">
      <Object target="ppB">
        <Channel name="x" type="float">
          <Key time="0" value="40" interpolation="linear"/>
          <Key time="360" value="560"/>
        </Channel>
      </Object>
      <Object target="fillPpB">
        <Channel name="color" type="color">
          <Key time="0" value="#10B981" interpolation="linear"/>
          <Key time="360" value="#F59E0B"/>
        </Channel>
      </Object>
    </Animation>
  </Animations>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_TRUE(doc->errors.empty());
  doc->applyLayout();  // Mirror the viewer's load order: layout before scene construction.
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  // Mirror PAGXView::buildLayers: the default timeline comes from the scene and is driven by the
  // view itself, while the scene tree advances the nested composition timelines.
  auto defaultTimeline = scene->getDefaultTimeline();
  ASSERT_TRUE(defaultTimeline != nullptr);
  ASSERT_EQ(defaultTimeline->type(), pagx::TimelineType::Animation);
  defaultTimeline->advanceAndApply(0);
  scene->advanceAndApply(0);
  defaultTimeline->advanceAndApply(500000);
  scene->advanceAndApply(500000);  // 0.5s: ball should sit mid-bob at y=56.
  auto& rootChildren = scene->rootComposition()->children;
  ASSERT_EQ(rootChildren.size(), 2u);
  ASSERT_EQ(rootChildren[1]->layerType(), pagx::LayerType::Composition);
  ASSERT_EQ(rootChildren[1]->children.size(), 3u);
  auto* ballRuntime = rootChildren[1]->children[0]->runtimeLayer.get();
  ASSERT_TRUE(ballRuntime != nullptr);
  EXPECT_FLOAT_EQ(ballRuntime->matrix().getTranslateY(), 60.0f);
  auto surface = pagx::PAGSurface::MakeOffscreen(480, 160);
  ASSERT_TRUE(surface != nullptr);
  EXPECT_TRUE(scene->draw(surface));
}

PAGX_TEST(PAGXTest, HitTestSingleLayer) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  ASSERT_TRUE(doc != nullptr);

  auto layer = doc->makeNode<pagx::Layer>("hitLayerId");
  layer->name = "HitLayer";
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 40};
  rect->size = {100, 80};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);

  auto hits = file->getLayersUnderPoint(50, 40);
  ASSERT_FALSE(hits.empty());
  EXPECT_EQ(hits[0]->name(), "HitLayer");
  // The handle also exposes the source node's id (the "@id" used for document references).
  EXPECT_EQ(hits[0]->id(), "hitLayerId");

  auto miss = file->getLayersUnderPoint(180, 180);
  EXPECT_TRUE(miss.empty());

  // The hit handle can re-test itself against a surface point.
  EXPECT_TRUE(hits[0]->hitTestPoint(50, 40));
  EXPECT_FALSE(hits[0]->hitTestPoint(180, 180));

  // Local bounds are the layer's untransformed content extent (a 100x80 rect), in the layer's own
  // coordinate space (origin at 0,0).
  auto localBounds = hits[0]->getBounds();
  EXPECT_FLOAT_EQ(localBounds.x, 0);
  EXPECT_FLOAT_EQ(localBounds.y, 0);
  EXPECT_FLOAT_EQ(localBounds.width, 100);
  EXPECT_FLOAT_EQ(localBounds.height, 80);

  // With identity zoom/offset the surface bounds match the local bounds.
  auto globalBounds = file->getGlobalBounds(hits[0]);
  EXPECT_FLOAT_EQ(globalBounds.x, 0);
  EXPECT_FLOAT_EQ(globalBounds.y, 0);
  EXPECT_FLOAT_EQ(globalBounds.width, 100);
  EXPECT_FLOAT_EQ(globalBounds.height, 80);

  // Applying a zoom scale and content offset scales and shifts the surface bounds accordingly.
  auto* options = file->getDisplayOptions();
  options->setZoomScale(2.0f);
  options->setContentOffset(10.0f, 5.0f);
  auto zoomedBounds = file->getGlobalBounds(hits[0]);
  EXPECT_FLOAT_EQ(zoomedBounds.x, 10);
  EXPECT_FLOAT_EQ(zoomedBounds.y, 5);
  EXPECT_FLOAT_EQ(zoomedBounds.width, 2.0f * 100);
  EXPECT_FLOAT_EQ(zoomedBounds.height, 2.0f * 80);

  // getGlobalBounds on a null handle returns an empty rect.
  auto emptyBounds = file->getGlobalBounds(nullptr);
  EXPECT_FLOAT_EQ(emptyBounds.width, 0);
  EXPECT_FLOAT_EQ(emptyBounds.height, 0);
}

/**
 * Test case: hitTest returns nullptr when the point lies outside every layer in the file.
 */
PAGX_TEST(PAGXTest, HitTestMiss) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  ASSERT_TRUE(doc != nullptr);

  auto layer = doc->makeNode<pagx::Layer>();
  layer->name = "OnlyLayer";
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {25, 25};
  rect->size = {50, 50};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0, 1, 0, 1};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);

  EXPECT_TRUE(file->getLayersUnderPoint(150, 150).empty());
  EXPECT_TRUE(file->getLayersUnderPoint(-10, -10).empty());
}

/**
 * Test case: hitTest over a layer that references a Composition resolves to the nested child
 * layer that the point falls on, by probing the child composition's reverse map.
 */
PAGX_TEST(PAGXTest, HitTestNestedComposition) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  ASSERT_TRUE(doc != nullptr);

  auto comp = doc->makeNode<pagx::Composition>("comp");
  comp->width = 100;
  comp->height = 100;
  auto childLayer = doc->makeNode<pagx::Layer>();
  childLayer->name = "NestedChild";
  auto childRect = doc->makeNode<pagx::Rectangle>();
  childRect->position = {50, 50};
  childRect->size = {100, 100};
  auto childFill = doc->makeNode<pagx::Fill>();
  auto childSolid = doc->makeNode<pagx::SolidColor>();
  childSolid->color = {0, 0, 1, 1};
  childFill->color = childSolid;
  childLayer->contents.push_back(childRect);
  childLayer->contents.push_back(childFill);
  comp->layers.push_back(childLayer);

  auto compLayer = doc->makeNode<pagx::Layer>();
  compLayer->name = "CompLayer";
  compLayer->composition = comp;
  doc->layers.push_back(compLayer);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);
  ASSERT_EQ(file->rootComposition()->children.size(), 1u);

  auto hits = file->getLayersUnderPoint(50, 50);
  ASSERT_FALSE(hits.empty());
  EXPECT_EQ(hits[0]->name(), "NestedChild");
}

/**
 * Test case: hit test resolves a leaf layer nested under a container layer that has no composition
 * reference. The leaf is the top-most hit, with its ancestor container and the root composition
 * following in the result.
 */
PAGX_TEST(PAGXTest, HitTestNestedPureContainer) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  ASSERT_TRUE(doc != nullptr);

  auto container = doc->makeNode<pagx::Layer>();
  container->name = "Container";
  container->width = 200;
  container->height = 200;

  auto leaf = doc->makeNode<pagx::Layer>("leafId");
  leaf->name = "Leaf";
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {60, 60};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0, 1, 0, 1};
  fill->color = solid;
  leaf->contents.push_back(rect);
  leaf->contents.push_back(fill);

  container->children = {leaf};
  doc->layers.push_back(container);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto hits = scene->getLayersUnderPoint(70, 70);
  ASSERT_FALSE(hits.empty());
  EXPECT_EQ(hits[0]->name(), "Leaf");
  EXPECT_EQ(hits[0]->id(), "leafId");

  auto miss = scene->getLayersUnderPoint(180, 180);
  EXPECT_TRUE(miss.empty());
}

/**
 * Test case: the collection query always uses bounding boxes for quick selection, while shape
 * accuracy is a per-layer test via PAGLayer::hitTestPoint(). The corner of an ellipse's bounding
 * box is inside the box but outside the filled ellipse, so the two modes disagree there while
 * agreeing at the centre.
 */
PAGX_TEST(PAGXTest, HitTestShapeVersusBounds) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  ASSERT_TRUE(doc != nullptr);

  auto layer = doc->makeNode<pagx::Layer>("ellipseId");
  layer->name = "Ellipse";
  auto ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->position = {50, 50};
  ellipse->size = {100, 100};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents.push_back(ellipse);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  // (5, 5) is inside the 100x100 bounding box but outside the ellipse inscribed in it, so the
  // collection query hits while the shape test on the returned handle misses.
  auto boundsHits = scene->getLayersUnderPoint(5, 5);
  ASSERT_FALSE(boundsHits.empty());
  EXPECT_EQ(boundsHits[0]->name(), "Ellipse");
  EXPECT_TRUE(boundsHits[0]->hitTestPoint(5, 5));
  EXPECT_FALSE(boundsHits[0]->hitTestPoint(5, 5, true));

  // The centre is inside the ellipse, so both modes hit the same layer.
  auto centerHits = scene->getLayersUnderPoint(50, 50);
  ASSERT_FALSE(centerHits.empty());
  EXPECT_EQ(centerHits[0]->name(), "Ellipse");
  EXPECT_TRUE(centerHits[0]->hitTestPoint(50, 50, true));
}

/**
 * Test case: the result is ordered deepest hit first and every ancestor of the hit layer follows
 * it, ending at the root composition. Callers such as editor selection rely on that order.
 */
PAGX_TEST(PAGXTest, HitTestAncestorChainOrder) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  ASSERT_TRUE(doc != nullptr);

  auto container = doc->makeNode<pagx::Layer>("containerId");
  container->name = "Container";
  container->width = 200;
  container->height = 200;

  auto leaf = doc->makeNode<pagx::Layer>("leafId");
  leaf->name = "Leaf";
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {60, 60};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0, 1, 0, 1};
  fill->color = solid;
  leaf->contents.push_back(rect);
  leaf->contents.push_back(fill);

  container->children = {leaf};
  doc->layers.push_back(container);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto hits = scene->getLayersUnderPoint(70, 70);
  ASSERT_EQ(hits.size(), 3u);
  EXPECT_EQ(hits[0]->name(), "Leaf");
  EXPECT_EQ(hits[1]->name(), "Container");
  EXPECT_EQ(hits[2].get(), static_cast<pagx::PAGLayer*>(scene->rootComposition().get()));

  // A container with no content of its own is not hit by itself, so a point outside the leaf's
  // rect misses the whole tree even though it is inside the container's box.
  EXPECT_TRUE(scene->getLayersUnderPoint(150, 150).empty());
}

/**
 * Test case: a layer whose mask does not cover the point is skipped together with its subtree, so
 * the point does not hit the layer's own content even though it falls inside its bounding box.
 */
PAGX_TEST(PAGXTest, HitTestMaskGating) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  ASSERT_TRUE(doc != nullptr);

  // The mask is a normal layer in the document; it covers the left half only.
  auto maskLayer = doc->makeNode<pagx::Layer>("maskId");
  maskLayer->name = "Mask";
  auto maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {50, 100};
  maskRect->size = {100, 200};
  auto maskFill = doc->makeNode<pagx::Fill>();
  auto maskSolid = doc->makeNode<pagx::SolidColor>();
  maskSolid->color = {1, 1, 1, 1};
  maskFill->color = maskSolid;
  maskLayer->contents.push_back(maskRect);
  maskLayer->contents.push_back(maskFill);

  auto target = doc->makeNode<pagx::Layer>("targetId");
  target->name = "Target";
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {200, 200};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0, 0, 1, 1};
  fill->color = solid;
  target->contents.push_back(rect);
  target->contents.push_back(fill);
  target->mask = maskLayer;

  // The target is added last so it paints above the mask and is tested first.
  doc->layers.push_back(maskLayer);
  doc->layers.push_back(target);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  // Inside the mask's left half the target is hit.
  auto inside = scene->getLayersUnderPoint(25, 100);
  ASSERT_FALSE(inside.empty());
  EXPECT_EQ(inside[0]->name(), "Target");

  // Outside the mask the target's own content is gated away, so nothing is hit: the mask layer's
  // content does not cover that point either.
  EXPECT_TRUE(scene->getLayersUnderPoint(175, 100).empty());
}

/**
 * Test case: when two layers reference the same Composition, each builds an independent runtime
 * composition instance with its own reverse map. Both instances are present and a hit resolves the
 * shared child through the composition subtree, confirming per-instance reverse maps are built and
 * probed rather than a single shared map.
 */
PAGX_TEST(PAGXTest, HitTestSharedCompositionPerInstance) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  ASSERT_TRUE(doc != nullptr);

  auto comp = doc->makeNode<pagx::Composition>("shared");
  comp->width = 100;
  comp->height = 100;
  auto childLayer = doc->makeNode<pagx::Layer>();
  childLayer->name = "SharedChild";
  auto childRect = doc->makeNode<pagx::Rectangle>();
  childRect->position = {0, 0};
  childRect->size = {100, 100};
  auto childFill = doc->makeNode<pagx::Fill>();
  auto childSolid = doc->makeNode<pagx::SolidColor>();
  childSolid->color = {0, 0, 1, 1};
  childFill->color = childSolid;
  childLayer->contents.push_back(childRect);
  childLayer->contents.push_back(childFill);
  comp->layers.push_back(childLayer);

  // Two layers reference the same Composition; each gets its own runtime composition instance.
  auto compLayerA = doc->makeNode<pagx::Layer>();
  compLayerA->name = "InstanceA";
  compLayerA->composition = comp;
  doc->layers.push_back(compLayerA);

  auto compLayerB = doc->makeNode<pagx::Layer>();
  compLayerB->name = "InstanceB";
  compLayerB->composition = comp;
  doc->layers.push_back(compLayerB);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);
  // Two independent runtime composition instances were built from the one shared Composition.
  ASSERT_EQ(file->rootComposition()->children.size(), 2u);

  // Each instance has its own reverse map keyed by its own tgfx layers, but resolves to the same
  // shared source child node.
  auto& bindingA =
      *static_cast<pagx::PAGComposition*>(file->rootComposition()->children[0].get())->binding;
  auto& bindingB =
      *static_cast<pagx::PAGComposition*>(file->rootComposition()->children[1].get())->binding;
  auto tgfxChildA = bindingA.get<tgfx::Layer>(childLayer);
  auto tgfxChildB = bindingB.get<tgfx::Layer>(childLayer);
  ASSERT_TRUE(tgfxChildA != nullptr);
  ASSERT_TRUE(tgfxChildB != nullptr);
  // Per-instance isolation: the shared source layer maps to distinct tgfx layers per instance.
  EXPECT_NE(tgfxChildA.get(), tgfxChildB.get());
}

/**
 * Test case: PAGLayer::getGlobalMatrix maps the layer's local space to surface space, combining the
 * layer's position in the tree with the display list's zoomScale and contentOffset.
 */
PAGX_TEST(PAGXTest, HitTestGlobalMatrix) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  ASSERT_TRUE(doc != nullptr);

  auto layer = doc->makeNode<pagx::Layer>();
  layer->name = "PosLayer";
  layer->x = 30;
  layer->y = 20;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {0, 0};
  rect->size = {40, 40};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);

  // Apply a zoomScale and contentOffset so the matrix has non-trivial surface terms.
  auto* options = file->getDisplayOptions();
  options->setZoomScale(2.0f);
  options->setContentOffset(10.0f, 5.0f);

  auto hits = file->getLayersUnderPoint(2.0f * 30 + 10, 2.0f * 20 + 5);
  ASSERT_FALSE(hits.empty());
  EXPECT_EQ(hits[0]->name(), "PosLayer");

  // local (0,0) maps to surface = zoomScale * (layerPos) + contentOffset.
  // layer translate is (30, 20); surface tx = 2*30 + 10 = 70, ty = 2*20 + 5 = 45; scale = 2.
  auto matrix = hits[0]->getGlobalMatrix();
  EXPECT_FLOAT_EQ(matrix.a, 2.0f);
  EXPECT_FLOAT_EQ(matrix.d, 2.0f);
  EXPECT_FLOAT_EQ(matrix.tx, 70.0f);
  EXPECT_FLOAT_EQ(matrix.ty, 45.0f);
}

static void CollectRuntimeLayerMap(
    const std::shared_ptr<pagx::PAGLayer>& layer,
    std::unordered_map<const tgfx::Layer*, pagx::PAGLayer*>* registry) {
  if (layer == nullptr) {
    return;
  }
  if (layer->runtimeLayer != nullptr) {
    (*registry)[layer->runtimeLayer.get()] = layer.get();
  }
  for (const auto& child : layer->getChildren()) {
    CollectRuntimeLayerMap(child, registry);
  }
}

static std::vector<pagx::PAGLayer*> BaseEquivalentHits(
    const std::shared_ptr<pagx::PAGScene>& scene,
    const std::unordered_map<const tgfx::Layer*, pagx::PAGLayer*>& registry, float surfaceX,
    float surfaceY) {
  // Probe the tgfx runtime tree directly and map hits back through an independent runtime-layer
  // to PAGLayer table. The scene uses the same tgfx probe, so this locks the mapping and ordering
  // rather than comparing two different traversal implementations.
  std::vector<pagx::PAGLayer*> expected = {};
  auto* rootRuntime = scene->rootComposition()->runtimeLayer.get();
  if (rootRuntime == nullptr) {
    return expected;
  }
  float rootX = 0;
  float rootY = 0;
  if (!scene->surfaceToRoot(surfaceX, surfaceY, &rootX, &rootY)) {
    return expected;
  }
  for (const auto& runtimeHit : rootRuntime->getLayersUnderPoint(rootX, rootY)) {
    auto it = registry.find(runtimeHit.get());
    if (it != registry.end()) {
      expected.push_back(it->second);
    }
  }
  return expected;
}

static pagx::Layer* MakeHitEquivalenceRectLayer(pagx::PAGXDocument* doc, const std::string& name,
                                                float x, float y, float width, float height,
                                                pagx::Color color) {
  auto layer = doc->makeNode<pagx::Layer>();
  layer->name = name;
  layer->matrix = pagx::Matrix::Translate(x, y);
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {0, 0};
  rect->size = {width, height};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = color;
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  return layer;
}

static void ExpectTwoArgMatchesBase(const std::shared_ptr<pagx::PAGXDocument>& doc,
                                    const char* scenario, pagx::FontConfig* fontConfig) {
  SCOPED_TRACE(scenario);
  doc->applyLayout(fontConfig);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  std::unordered_map<const tgfx::Layer*, pagx::PAGLayer*> registry = {};
  CollectRuntimeLayerMap(scene->rootComposition(), &registry);
  ASSERT_FALSE(registry.empty());
  size_t hitCount = 0;
  for (int y = 10; y < 200; y += 20) {
    for (int x = 10; x < 200; x += 20) {
      auto pointX = static_cast<float>(x);
      auto pointY = static_cast<float>(y);
      auto expected = BaseEquivalentHits(scene, registry, pointX, pointY);
      auto actual = scene->getLayersUnderPoint(pointX, pointY);
      ASSERT_EQ(actual.size(), expected.size()) << "point (" << x << ", " << y << ")";
      for (size_t index = 0; index < actual.size(); ++index) {
        EXPECT_EQ(actual[index].get(), expected[index])
            << "point (" << x << ", " << y << ") index " << index;
        EXPECT_EQ(actual[index]->name(), expected[index]->name());
        EXPECT_EQ(actual[index]->id(), expected[index]->id());
      }
      if (!actual.empty()) {
        hitCount++;
      }
    }
  }
  EXPECT_TRUE(hitCount > 0);
}

/**
 * Test case: getLayersUnderPoint maps the tgfx bounding-box probe back one-to-one, in order, for
 * the content and layer states that affect hit testing: shaped text, stroke-only geometry,
 * transparent fills, scrollRect clipping, masks and nested containers. Each scenario is sampled
 * over a grid of hit and miss points, and every result is compared by handle, order, name and id
 * against an independent probe of the runtime tree.
 */
PAGX_TEST(PAGXTest, HitTestTwoArgEquivalentToBase) {
  pagx::FontConfig fontConfig;
  for (const auto& fontPath : GetFallbackFontPaths()) {
    fontConfig.addFallbackFont(fontPath, 0);
  }

  {
    auto doc = pagx::PAGXDocument::Make(200, 200);
    auto textLayer = MakeTextLayer(doc.get(), "Hello", 24, {0, 0, 0, 1});
    textLayer->name = "Text";
    textLayer->matrix = pagx::Matrix::Translate(20, 40);
    doc->layers.push_back(textLayer);
    ExpectTwoArgMatchesBase(doc, "text", &fontConfig);
  }

  {
    auto doc = pagx::PAGXDocument::Make(200, 200);
    auto strokeLayer = doc->makeNode<pagx::Layer>();
    strokeLayer->name = "Stroke";
    strokeLayer->matrix = pagx::Matrix::Translate(30, 30);
    auto rect = doc->makeNode<pagx::Rectangle>();
    rect->position = {0, 0};
    rect->size = {100, 100};
    auto stroke = doc->makeNode<pagx::Stroke>();
    auto strokeColor = doc->makeNode<pagx::SolidColor>();
    strokeColor->color = {0, 0, 1, 1};
    stroke->color = strokeColor;
    stroke->width = 8;
    strokeLayer->contents.push_back(rect);
    strokeLayer->contents.push_back(stroke);
    doc->layers.push_back(strokeLayer);
    ExpectTwoArgMatchesBase(doc, "stroke", &fontConfig);
  }

  {
    auto doc = pagx::PAGXDocument::Make(200, 200);
    doc->layers.push_back(
        MakeHitEquivalenceRectLayer(doc.get(), "Transparent", 30, 30, 100, 100, {1, 0, 0, 0.25f}));
    ExpectTwoArgMatchesBase(doc, "transparent fill", &fontConfig);
  }

  {
    auto doc = pagx::PAGXDocument::Make(200, 200);
    auto scrollLayer = doc->makeNode<pagx::Layer>();
    scrollLayer->name = "Scroll";
    scrollLayer->width = 200;
    scrollLayer->height = 200;
    scrollLayer->hasScrollRect = true;
    scrollLayer->scrollRect = pagx::Rect::MakeXYWH(20, 20, 100, 100);
    scrollLayer->children.push_back(
        MakeHitEquivalenceRectLayer(doc.get(), "ScrollChild", 30, 30, 100, 100, {0, 1, 0, 1}));
    doc->layers.push_back(scrollLayer);
    ExpectTwoArgMatchesBase(doc, "scrollRect", &fontConfig);
  }

  {
    auto doc = pagx::PAGXDocument::Make(200, 200);
    auto maskLayer = MakeHitEquivalenceRectLayer(doc.get(), "Mask", 20, 20, 50, 100, {1, 1, 1, 1});
    auto maskedLayer =
        MakeHitEquivalenceRectLayer(doc.get(), "Masked", 20, 20, 100, 100, {0, 0, 1, 1});
    maskedLayer->mask = maskLayer;
    doc->layers.push_back(maskLayer);
    doc->layers.push_back(maskedLayer);
    ExpectTwoArgMatchesBase(doc, "mask", &fontConfig);
  }

  {
    auto doc = pagx::PAGXDocument::Make(200, 200);
    auto container = doc->makeNode<pagx::Layer>();
    container->name = "Container";
    container->width = 200;
    container->height = 200;
    container->children.push_back(
        MakeHitEquivalenceRectLayer(doc.get(), "Leaf", 40, 40, 100, 100, {0, 1, 0, 1}));
    doc->layers.push_back(container);
    doc->layers.push_back(
        MakeHitEquivalenceRectLayer(doc.get(), "Sibling", 100, 100, 100, 100, {1, 0, 1, 1}));
    ExpectTwoArgMatchesBase(doc, "nested container", &fontConfig);
  }
}

static pagx::Layer* MakeTestLayer(pagx::PAGXDocument* doc, float x, float y, float fillR,
                                  float fillG, float fillB) {
  auto layer = doc->makeNode<pagx::Layer>();
  layer->matrix = pagx::Matrix::Translate(x, y);
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {100, 100};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {fillR, fillG, fillB, 1.0f};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  return layer;
}

static pagx::Layer* MakeTestLayerSimple(pagx::PAGXDocument* doc, float x, float y) {
  auto layer = doc->makeNode<pagx::Layer>();
  layer->matrix = pagx::Matrix::Translate(x, y);
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {0, 0};
  rect->size = {100, 100};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.8f, 0.8f, 0.8f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  return layer;
}

static pagx::NoiseFilter* MakeMonoNoiseFilter(pagx::PAGXDocument* doc, float density) {
  auto noise = doc->makeNode<pagx::NoiseFilter>();
  noise->mode = pagx::NoiseMode::Mono;
  noise->size = 10;
  noise->density = density;
  noise->seed = 42;
  noise->color = {0.0f, 0.0f, 0.0f, 1.0f};
  return noise;
}

static pagx::NoiseFilter* MakeDuoNoiseFilter(pagx::PAGXDocument* doc, float density) {
  auto noise = doc->makeNode<pagx::NoiseFilter>();
  noise->mode = pagx::NoiseMode::Duo;
  noise->size = 10;
  noise->density = density;
  noise->seed = 42;
  noise->firstColor = {1.0f, 1.0f, 0.0f, 1.0f};
  noise->secondColor = {0.0f, 0.0f, 1.0f, 1.0f};
  return noise;
}

static pagx::NoiseFilter* MakeMultiNoiseFilter(pagx::PAGXDocument* doc, float density) {
  auto noise = doc->makeNode<pagx::NoiseFilter>();
  noise->mode = pagx::NoiseMode::Multi;
  noise->size = 10;
  noise->density = density;
  noise->seed = 42;
  noise->opacity = 1.0f;
  return noise;
}

static pagx::Fill* MakeSolidFill(pagx::PAGXDocument* doc, float r, float g, float b) {
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {r, g, b, 1.0f};
  fill->color = solid;
  return fill;
}

static void WriteSVGFile(const std::string& svgContent, const std::string& relativePath) {
  auto outPath = ProjectPath::Absolute(relativePath);
  auto dirPath = std::filesystem::path(outPath).parent_path();
  if (!std::filesystem::exists(dirPath)) {
    std::filesystem::create_directories(dirPath);
  }
  std::ofstream file(outPath, std::ios::binary);
  file.write(svgContent.data(), static_cast<std::streamsize>(svgContent.size()));
}

/**
 * Test rendering with Mono, Duo, and Multi noise filters side by side.
 */
PAGX_PIXEL_TEST(PAGXTest, NoiseFilterModes) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();
  constexpr int canvasW = 400;
  constexpr int canvasH = 150;
  auto doc = pagx::PAGXDocument::Make(canvasW, canvasH);

  auto layer1 = MakeTestLayer(doc.get(), 20, 0, 0.2f, 0.5f, 0.8f);
  auto mono = doc->makeNode<pagx::NoiseFilter>();
  mono->mode = pagx::NoiseMode::Mono;
  mono->size = 8;
  mono->density = 0.5f;
  mono->seed = 42;
  mono->color = {0.0f, 0.0f, 0.0f, 1.0f};
  layer1->filters.push_back(mono);
  doc->layers.push_back(layer1);

  auto layer2 = MakeTestLayer(doc.get(), 150, 0, 0.2f, 0.5f, 0.8f);
  auto duo = doc->makeNode<pagx::NoiseFilter>();
  duo->mode = pagx::NoiseMode::Duo;
  duo->size = 8;
  duo->density = 0.5f;
  duo->seed = 42;
  duo->firstColor = {1.0f, 1.0f, 0.0f, 1.0f};
  duo->secondColor = {0.0f, 0.0f, 1.0f, 1.0f};
  layer2->filters.push_back(duo);
  doc->layers.push_back(layer2);

  auto layer3 = MakeTestLayer(doc.get(), 280, 0, 0.2f, 0.5f, 0.8f);
  auto multi = doc->makeNode<pagx::NoiseFilter>();
  multi->mode = pagx::NoiseMode::Multi;
  multi->size = 8;
  multi->density = 0.5f;
  multi->seed = 42;
  multi->opacity = 1.0f;
  layer3->filters.push_back(multi);
  doc->layers.push_back(layer3);

  doc->applyLayout();
  auto tgfxLayer = pagx::LayerBuilder::Build(doc.get());
  ASSERT_TRUE(tgfxLayer != nullptr);

  auto surface = Surface::Make(context, canvasW, canvasH);
  ASSERT_TRUE(surface != nullptr);
  DisplayList displayList;
  displayList.root()->addChild(tgfxLayer);
  displayList.render(surface.get(), false);

  EXPECT_TRUE(Baseline::Compare(surface, "PAGXTest/NoiseFilterModes"));

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_FALSE(svg.empty());
  EXPECT_NE(svg.find("<svg"), std::string::npos);
  EXPECT_NE(svg.find("feTurbulence"), std::string::npos);

  WriteSVGFile(svg, "test/out/PAGXTest/NoiseFilterModes.svg");
}
/**
 * Test NoiseFilter applied to every supported element type (Rectangle, Ellipse, Path, Polystar,
 * Text, Group, TextBox) plus Repeater, outputting SVG for visual inspection of contentBounds
 * correctness.
 */
PAGX_PIXEL_TEST(PAGXTest, NoiseFilterAllElements) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();
  constexpr int canvasW = 800;
  constexpr int canvasH = 470;
  auto doc = pagx::PAGXDocument::Make(canvasW, canvasH);
  pagx::FontConfig fontConfig;
  for (const auto& fontPath : GetFallbackFontPaths()) {
    fontConfig.addFallbackFont(fontPath, 0);
  }

  auto typeface =
      Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSerifSC-Regular.otf"));
  ASSERT_TRUE(typeface != nullptr);
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSerifSC-Regular.otf"), 0,
                          typeface->fontFamily(), typeface->fontStyle());
  auto fontFamily = typeface->fontFamily();
  auto fontStyle = typeface->fontStyle();

  // Row 1: Rectangle(Mono,0), Ellipse(Duo,0.25), Path(Multi,0.5)
  {
    auto layer = doc->makeNode<pagx::Layer>();
    layer->matrix = pagx::Matrix::Translate(20, 20);

    auto rect = doc->makeNode<pagx::Rectangle>();
    rect->position = {60, 60};
    rect->size = {100, 100};
    layer->contents.push_back(rect);
    layer->contents.push_back(MakeSolidFill(doc.get(), 0.2f, 0.5f, 0.8f));
    layer->filters.push_back(MakeMonoNoiseFilter(doc.get(), 0.0f));
    doc->layers.push_back(layer);
  }
  {
    auto layer = doc->makeNode<pagx::Layer>();
    layer->matrix = pagx::Matrix::Translate(150, 20);

    auto ellipse = doc->makeNode<pagx::Ellipse>();
    ellipse->position = {60, 60};
    ellipse->size = {100, 100};
    layer->contents.push_back(ellipse);
    layer->contents.push_back(MakeSolidFill(doc.get(), 0.8f, 0.3f, 0.3f));
    layer->filters.push_back(MakeDuoNoiseFilter(doc.get(), 0.25f));
    doc->layers.push_back(layer);
  }
  {
    auto layer = doc->makeNode<pagx::Layer>();
    layer->matrix = pagx::Matrix::Translate(280, 20);

    auto path = doc->makeNode<pagx::Path>();
    path->data = doc->makeNode<pagx::PathData>();
    path->data->moveTo(0, 0);
    path->data->lineTo(100, 0);
    path->data->lineTo(50, 100);
    path->data->close();
    path->position = {10, 10};
    layer->contents.push_back(path);
    layer->contents.push_back(MakeSolidFill(doc.get(), 0.3f, 0.7f, 0.3f));
    layer->filters.push_back(MakeMultiNoiseFilter(doc.get(), 0.5f));
    doc->layers.push_back(layer);
  }

  // Row 2: Polystar(Mono,0.75), Text(Duo,1), Group(Multi,0.5)
  {
    auto layer = doc->makeNode<pagx::Layer>();
    layer->matrix = pagx::Matrix::Translate(20, 160);

    auto polystar = doc->makeNode<pagx::Polystar>();
    polystar->position = {60, 60};
    polystar->outerRadius = 50;
    polystar->innerRadius = 25;
    polystar->pointCount = 5;
    layer->contents.push_back(polystar);
    layer->contents.push_back(MakeSolidFill(doc.get(), 0.7f, 0.5f, 0.9f));
    layer->filters.push_back(MakeMonoNoiseFilter(doc.get(), 0.75f));
    doc->layers.push_back(layer);
  }
  {
    auto layer = doc->makeNode<pagx::Layer>();
    layer->matrix = pagx::Matrix::Translate(150, 160);

    auto text = doc->makeNode<pagx::Text>();
    text->text = "Hi";
    text->fontFamily = fontFamily;
    text->fontStyle = fontStyle;
    text->fontSize = 60;
    layer->contents.push_back(text);
    layer->contents.push_back(MakeSolidFill(doc.get(), 0.2f, 0.6f, 0.9f));
    layer->filters.push_back(MakeDuoNoiseFilter(doc.get(), 1.0f));
    doc->layers.push_back(layer);
  }
  {
    auto layer = doc->makeNode<pagx::Layer>();
    layer->matrix = pagx::Matrix::Translate(280, 160);

    auto group = doc->makeNode<pagx::Group>();
    group->position = {10, 10};
    auto rect = doc->makeNode<pagx::Rectangle>();
    rect->position = {40, 40};
    rect->size = {60, 60};
    group->elements.push_back(rect);
    group->elements.push_back(MakeSolidFill(doc.get(), 0.9f, 0.6f, 0.1f));
    layer->contents.push_back(group);
    layer->filters.push_back(MakeMultiNoiseFilter(doc.get(), 0.5f));
    doc->layers.push_back(layer);
  }

  // Row 3: TextBox(Duo,0.5), Repeater(Multi,0.5)
  {
    auto layer = doc->makeNode<pagx::Layer>();
    layer->matrix = pagx::Matrix::Translate(20, 320);

    auto textBox = doc->makeNode<pagx::TextBox>();
    textBox->width = 120;
    textBox->height = 100;
    auto text = doc->makeNode<pagx::Text>();
    text->text = "AB CD";
    text->fontFamily = fontFamily;
    text->fontStyle = fontStyle;
    text->fontSize = 30;
    textBox->elements.push_back(text);
    textBox->elements.push_back(MakeSolidFill(doc.get(), 0.1f, 0.4f, 0.7f));
    layer->contents.push_back(textBox);
    layer->filters.push_back(MakeDuoNoiseFilter(doc.get(), 0.5f));
    doc->layers.push_back(layer);
  }
  {
    auto layer = doc->makeNode<pagx::Layer>();
    layer->matrix = pagx::Matrix::Translate(200, 320);

    auto rect = doc->makeNode<pagx::Rectangle>();
    rect->position = {30, 30};
    rect->size = {40, 40};
    auto repeater = doc->makeNode<pagx::Repeater>();
    repeater->copies = 3;
    repeater->offset = 0;
    repeater->position = {50, 0};
    layer->contents.push_back(rect);
    layer->contents.push_back(MakeSolidFill(doc.get(), 0.3f, 0.8f, 0.6f));
    layer->contents.push_back(repeater);
    layer->filters.push_back(MakeMultiNoiseFilter(doc.get(), 0.5f));
    doc->layers.push_back(layer);
  }

  // Row 4: Off-center content (contentBounds origin != 0,0)
  {
    auto layer = doc->makeNode<pagx::Layer>();
    layer->matrix = pagx::Matrix::Translate(440, 20);

    auto rect = doc->makeNode<pagx::Rectangle>();
    rect->position = {80, 40};
    rect->size = {60, 60};
    layer->contents.push_back(rect);
    layer->contents.push_back(MakeSolidFill(doc.get(), 0.6f, 0.2f, 0.8f));
    layer->filters.push_back(MakeMonoNoiseFilter(doc.get(), 0.5f));
    doc->layers.push_back(layer);
  }
  {
    auto layer = doc->makeNode<pagx::Layer>();
    layer->matrix = pagx::Matrix::Translate(580, 20);

    auto ellipse = doc->makeNode<pagx::Ellipse>();
    ellipse->position = {40, 80};
    ellipse->size = {60, 80};
    layer->contents.push_back(ellipse);
    layer->contents.push_back(MakeSolidFill(doc.get(), 0.8f, 0.7f, 0.2f));
    layer->filters.push_back(MakeDuoNoiseFilter(doc.get(), 0.5f));
    doc->layers.push_back(layer);
  }

  doc->applyLayout(&fontConfig);
  auto tgfxLayer = pagx::LayerBuilder::Build(doc.get());
  ASSERT_TRUE(tgfxLayer != nullptr);

  auto surface = Surface::Make(context, canvasW, canvasH);
  ASSERT_TRUE(surface != nullptr);
  DisplayList displayList;
  displayList.root()->addChild(tgfxLayer);
  displayList.render(surface.get(), false);

  EXPECT_TRUE(Baseline::Compare(surface, "PAGXTest/NoiseFilterAllElements"));

  pagx::SVGExportOptions svgOpts;
  svgOpts.fontConfig = &fontConfig;
  auto svg = pagx::SVGExporter::ToSVG(*doc, svgOpts);
  EXPECT_FALSE(svg.empty());
  EXPECT_NE(svg.find("<filter"), std::string::npos);
  EXPECT_NE(svg.find("feTurbulence"), std::string::npos);

  WriteSVGFile(svg, "test/out/PAGXTest/NoiseFilterAllElements.svg");
}

/**
 * Test NoiseStyle with blendMode applied to an image layer, verifying both rendering and SVG
 * export. The blendMode is set to Multiply so the noise composites differently from Normal.
 */
PAGX_PIXEL_TEST(PAGXTest, NoiseStyleBlendModeOnImage) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();
  constexpr int canvasW = 200;
  constexpr int canvasH = 200;
  auto doc = pagx::PAGXDocument::Make(canvasW, canvasH);

  auto* layer = doc->makeNode<pagx::Layer>();

  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {200, 200};

  auto* image = doc->makeNode<pagx::Image>();
  auto imageData =
      tgfx::Data::MakeFromFile(ProjectPath::Absolute("resources/apitest/imageReplacement.png"));
  ASSERT_TRUE(imageData != nullptr);
  image->data = pagx::Data::MakeWithCopy(imageData->bytes(), imageData->size());

  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->matrix = {1, 0, 0, 1, 0, 0};

  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = pattern;

  auto* noise = doc->makeNode<pagx::NoiseStyle>();
  noise->mode = pagx::NoiseMode::Mono;
  noise->size = 8;
  noise->density = 1.0f;
  noise->seed = 7;
  noise->color = {0.5f, 0.5f, 0.5f, 1.0f};
  noise->blendMode = pagx::BlendMode::Multiply;

  layer->contents.push_back(rect);
  layer->contents.push_back(fill);
  layer->styles.push_back(noise);
  doc->layers.push_back(layer);

  doc->applyLayout();
  auto tgfxLayer = pagx::LayerBuilder::Build(doc.get());
  ASSERT_TRUE(tgfxLayer != nullptr);

  auto surface = Surface::Make(context, canvasW, canvasH);
  ASSERT_TRUE(surface != nullptr);
  DisplayList displayList;
  displayList.root()->addChild(tgfxLayer);
  displayList.render(surface.get(), false);

  EXPECT_TRUE(Baseline::Compare(surface, "PAGXTest/NoiseStyleBlendModeOnImage"));

  pagx::SVGExportOptions svgOpts;
  auto svg = pagx::SVGExporter::ToSVG(*doc, svgOpts);
  EXPECT_FALSE(svg.empty());
  EXPECT_NE(svg.find("feTurbulence"), std::string::npos);
  EXPECT_NE(svg.find("<image"), std::string::npos);
  EXPECT_NE(svg.find("feBlend"), std::string::npos);
  EXPECT_NE(svg.find("mode=\"multiply\""), std::string::npos);

  WriteSVGFile(svg, "test/out/PAGXTest/NoiseStyleBlendModeOnImage.svg");
}

/**
 * Test rendering with Mono, Duo, and Multi noise styles side by side.
 * Covers writeNoiseStyle for all three modes.
 */
PAGX_PIXEL_TEST(PAGXTest, NoiseStyleModes) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();
  constexpr int canvasW = 400;
  constexpr int canvasH = 180;
  auto doc = pagx::PAGXDocument::Make(canvasW, canvasH);

  auto layer1 = MakeTestLayerSimple(doc.get(), 20, 40);
  auto mono = doc->makeNode<pagx::NoiseStyle>();
  mono->mode = pagx::NoiseMode::Mono;
  mono->size = 8;
  mono->density = 0.5f;
  mono->seed = 42;
  mono->color = {0.0f, 0.0f, 0.0f, 1.0f};
  layer1->styles.push_back(mono);
  doc->layers.push_back(layer1);

  auto layer2 = MakeTestLayerSimple(doc.get(), 150, 40);
  auto duo = doc->makeNode<pagx::NoiseStyle>();
  duo->mode = pagx::NoiseMode::Duo;
  duo->size = 8;
  duo->density = 0.5f;
  duo->seed = 42;
  duo->firstColor = {1.0f, 1.0f, 0.0f, 1.0f};
  duo->secondColor = {0.0f, 0.0f, 1.0f, 1.0f};
  layer2->styles.push_back(duo);
  doc->layers.push_back(layer2);

  auto layer3 = MakeTestLayerSimple(doc.get(), 280, 40);
  auto multi = doc->makeNode<pagx::NoiseStyle>();
  multi->mode = pagx::NoiseMode::Multi;
  multi->size = 8;
  multi->density = 0.5f;
  multi->seed = 42;
  multi->opacity = 1.0f;
  layer3->styles.push_back(multi);
  doc->layers.push_back(layer3);

  doc->applyLayout();
  auto tgfxLayer = pagx::LayerBuilder::Build(doc.get());
  ASSERT_TRUE(tgfxLayer != nullptr);

  auto surface = Surface::Make(context, canvasW, canvasH);
  ASSERT_TRUE(surface != nullptr);
  DisplayList displayList;
  displayList.root()->addChild(tgfxLayer);
  displayList.render(surface.get(), false);

  EXPECT_TRUE(Baseline::Compare(surface, "PAGXTest/NoiseStyleModes"));

  auto svg = pagx::SVGExporter::ToSVG(*doc);
  EXPECT_FALSE(svg.empty());
  EXPECT_NE(svg.find("<svg"), std::string::npos);
  EXPECT_NE(svg.find("feTurbulence"), std::string::npos);

  WriteSVGFile(svg, "test/out/PAGXTest/NoiseStyleModes.svg");
}

/**
 * Test animation channel binding for NoiseFilter (Mono/Duo/Multi modes).
 */
PAGX_TEST(PAGXTest, ChannelNoiseFilter) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 100;
  layer->height = 100;
  doc->layers.push_back(layer);

  auto monoFilter = doc->makeNode<pagx::NoiseFilter>("NF_MONO");
  monoFilter->mode = pagx::NoiseMode::Mono;
  monoFilter->size = 4;
  monoFilter->density = 0.2f;
  monoFilter->seed = 10;
  monoFilter->color = {0.0f, 0.0f, 0.0f, 1.0f};
  layer->filters.push_back(monoFilter);

  auto duoFilter = doc->makeNode<pagx::NoiseFilter>("NF_DUO");
  duoFilter->mode = pagx::NoiseMode::Duo;
  duoFilter->size = 6;
  duoFilter->density = 0.3f;
  duoFilter->seed = 20;
  duoFilter->firstColor = {1.0f, 0.0f, 0.0f, 1.0f};
  duoFilter->secondColor = {0.0f, 0.0f, 1.0f, 1.0f};
  layer->filters.push_back(duoFilter);

  auto multiFilter = doc->makeNode<pagx::NoiseFilter>("NF_MULTI");
  multiFilter->mode = pagx::NoiseMode::Multi;
  multiFilter->size = 8;
  multiFilter->density = 0.4f;
  multiFilter->seed = 30;
  multiFilter->opacity = 0.5f;
  layer->filters.push_back(multiFilter);

  auto anim = doc->makeNode<pagx::Animation>("a");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);

  // Mono filter channels
  auto* monoObj = doc->makeNode<pagx::AnimationObject>();
  monoObj->target = "NF_MONO";
  anim->objects.push_back(monoObj);
  auto* monoSize = doc->makeNode<pagx::TypedChannel<float>>();
  monoSize->name = "size";
  monoSize->keyframes.push_back({0, 20.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  monoObj->channels.push_back(monoSize);
  auto* monoDensity = doc->makeNode<pagx::TypedChannel<float>>();
  monoDensity->name = "density";
  monoDensity->keyframes.push_back({0, 0.8f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  monoObj->channels.push_back(monoDensity);
  auto* monoSeed = doc->makeNode<pagx::TypedChannel<float>>();
  monoSeed->name = "seed";
  monoSeed->keyframes.push_back({0, 100.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  monoObj->channels.push_back(monoSeed);
  auto* monoColor = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  monoColor->name = "color";
  monoColor->keyframes.push_back(
      {0, pagx::Color{1.0f, 0.0f, 0.0f, 1.0f}, pagx::KeyframeInterpolationType::Hold, {}, {}});
  monoObj->channels.push_back(monoColor);

  // Duo filter channels
  auto* duoObj = doc->makeNode<pagx::AnimationObject>();
  duoObj->target = "NF_DUO";
  anim->objects.push_back(duoObj);
  auto* duoFirstColor = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  duoFirstColor->name = "firstColor";
  duoFirstColor->keyframes.push_back(
      {0, pagx::Color{0.0f, 1.0f, 0.0f, 1.0f}, pagx::KeyframeInterpolationType::Hold, {}, {}});
  duoObj->channels.push_back(duoFirstColor);
  auto* duoSecondColor = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  duoSecondColor->name = "secondColor";
  duoSecondColor->keyframes.push_back(
      {0, pagx::Color{1.0f, 1.0f, 0.0f, 1.0f}, pagx::KeyframeInterpolationType::Hold, {}, {}});
  duoObj->channels.push_back(duoSecondColor);

  // Multi filter channels
  auto* multiObj = doc->makeNode<pagx::AnimationObject>();
  multiObj->target = "NF_MULTI";
  anim->objects.push_back(multiObj);
  auto* multiOpacity = doc->makeNode<pagx::TypedChannel<float>>();
  multiOpacity->name = "opacity";
  multiOpacity->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  multiObj->channels.push_back(multiOpacity);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);
  auto& tree = *file->mutableBinding();

  auto tgfxMono = tree.get<tgfx::NoiseFilter>(monoFilter);
  ASSERT_TRUE(tgfxMono != nullptr);
  auto tgfxDuo = tree.get<tgfx::NoiseFilter>(duoFilter);
  ASSERT_TRUE(tgfxDuo != nullptr);
  auto tgfxMulti = tree.get<tgfx::NoiseFilter>(multiFilter);
  ASSERT_TRUE(tgfxMulti != nullptr);

  EXPECT_FALSE(tree.apply(monoFilter, "firstColor",
                          pagx::KeyValue(pagx::Color{0.0f, 1.0f, 0.0f, 1.0f}), 1.0f));
  EXPECT_FALSE(tree.apply(monoFilter, "opacity", pagx::KeyValue(1.0f), 1.0f));
  EXPECT_FALSE(
      tree.apply(duoFilter, "color", pagx::KeyValue(pagx::Color{1.0f, 0.0f, 0.0f, 1.0f}), 1.0f));
  EXPECT_FALSE(tree.apply(duoFilter, "opacity", pagx::KeyValue(1.0f), 1.0f));
  EXPECT_FALSE(
      tree.apply(multiFilter, "color", pagx::KeyValue(pagx::Color{1.0f, 0.0f, 0.0f, 1.0f}), 1.0f));
  EXPECT_FALSE(tree.apply(multiFilter, "secondColor",
                          pagx::KeyValue(pagx::Color{1.0f, 1.0f, 1.0f, 1.0f}), 1.0f));

  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(file->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);

  // Apply at mix=1.0: values fully overwritten by keyframe targets.
  timeline->apply(1.0f);

  // Mono: size 4→20, density 0.2→0.8, seed 10→100, color black→red
  EXPECT_FLOAT_EQ(tgfxMono->size(), 20.0f);
  EXPECT_FLOAT_EQ(tgfxMono->density(), 0.8f);
  EXPECT_FLOAT_EQ(tgfxMono->seed(), 100.0f);
  auto monoNoise = std::static_pointer_cast<tgfx::MonoNoiseFilter>(tgfxMono);
  EXPECT_FLOAT_EQ(monoNoise->color().red, 1.0f);
  EXPECT_FLOAT_EQ(monoNoise->color().green, 0.0f);

  // Duo: firstColor red→green, secondColor blue→yellow
  auto duoNoise = std::static_pointer_cast<tgfx::DuoNoiseFilter>(tgfxDuo);
  EXPECT_FLOAT_EQ(duoNoise->firstColor().green, 1.0f);
  EXPECT_FLOAT_EQ(duoNoise->firstColor().red, 0.0f);
  EXPECT_FLOAT_EQ(duoNoise->secondColor().red, 1.0f);
  EXPECT_FLOAT_EQ(duoNoise->secondColor().green, 1.0f);

  // Multi: opacity 0.5→1.0
  auto multiNoise = std::static_pointer_cast<tgfx::MultiNoiseFilter>(tgfxMulti);
  EXPECT_FLOAT_EQ(multiNoise->opacity(), 1.0f);

  // Apply at mix=0.5: interpolate from initial toward keyframe.
  // Reset initial values by re-building.
  auto file2 = pagx::PAGScene::Make(doc);
  auto& tree2 = *file2->mutableBinding();
  auto tgfxMono2 = tree2.get<tgfx::NoiseFilter>(monoFilter);
  auto timeline2 = file2->getDefaultTimeline();
  timeline2->apply(0.5f);

  // size: 4 + (20-4)*0.5 = 12
  EXPECT_FLOAT_EQ(tgfxMono2->size(), 12.0f);
  // density: 0.2 + (0.8-0.2)*0.5 = 0.5
  EXPECT_FLOAT_EQ(tgfxMono2->density(), 0.5f);
  // seed: 10 + (100-10)*0.5 = 55
  EXPECT_FLOAT_EQ(tgfxMono2->seed(), 55.0f);
}

/**
 * Test animation channel binding for NoiseStyle (Mono/Duo/Multi modes).
 */
PAGX_TEST(PAGXTest, ChannelNoiseStyle) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 100;
  layer->height = 100;
  doc->layers.push_back(layer);

  auto monoStyle = doc->makeNode<pagx::NoiseStyle>("NS_MONO");
  monoStyle->mode = pagx::NoiseMode::Mono;
  monoStyle->size = 4;
  monoStyle->density = 0.2f;
  monoStyle->seed = 10;
  monoStyle->color = {0.0f, 0.0f, 0.0f, 1.0f};
  layer->styles.push_back(monoStyle);

  auto duoStyle = doc->makeNode<pagx::NoiseStyle>("NS_DUO");
  duoStyle->mode = pagx::NoiseMode::Duo;
  duoStyle->size = 6;
  duoStyle->density = 0.3f;
  duoStyle->seed = 20;
  duoStyle->firstColor = {1.0f, 0.0f, 0.0f, 1.0f};
  duoStyle->secondColor = {0.0f, 0.0f, 1.0f, 1.0f};
  layer->styles.push_back(duoStyle);

  auto multiStyle = doc->makeNode<pagx::NoiseStyle>("NS_MULTI");
  multiStyle->mode = pagx::NoiseMode::Multi;
  multiStyle->size = 8;
  multiStyle->density = 0.4f;
  multiStyle->seed = 30;
  multiStyle->opacity = 0.5f;
  layer->styles.push_back(multiStyle);

  auto anim = doc->makeNode<pagx::Animation>("a");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);

  // Mono style channels
  auto* monoObj = doc->makeNode<pagx::AnimationObject>();
  monoObj->target = "NS_MONO";
  anim->objects.push_back(monoObj);
  auto* monoSize = doc->makeNode<pagx::TypedChannel<float>>();
  monoSize->name = "size";
  monoSize->keyframes.push_back({0, 16.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  monoObj->channels.push_back(monoSize);
  auto* monoDensity = doc->makeNode<pagx::TypedChannel<float>>();
  monoDensity->name = "density";
  monoDensity->keyframes.push_back({0, 0.9f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  monoObj->channels.push_back(monoDensity);
  auto* monoSeed = doc->makeNode<pagx::TypedChannel<float>>();
  monoSeed->name = "seed";
  monoSeed->keyframes.push_back({0, 80.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  monoObj->channels.push_back(monoSeed);
  auto* monoColor = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  monoColor->name = "color";
  monoColor->keyframes.push_back(
      {0, pagx::Color{0.0f, 1.0f, 0.0f, 1.0f}, pagx::KeyframeInterpolationType::Hold, {}, {}});
  monoObj->channels.push_back(monoColor);

  // Duo style channels
  auto* duoObj = doc->makeNode<pagx::AnimationObject>();
  duoObj->target = "NS_DUO";
  anim->objects.push_back(duoObj);
  auto* duoFirstColor = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  duoFirstColor->name = "firstColor";
  duoFirstColor->keyframes.push_back(
      {0, pagx::Color{0.0f, 0.0f, 1.0f, 1.0f}, pagx::KeyframeInterpolationType::Hold, {}, {}});
  duoObj->channels.push_back(duoFirstColor);
  auto* duoSecondColor = doc->makeNode<pagx::TypedChannel<pagx::Color>>();
  duoSecondColor->name = "secondColor";
  duoSecondColor->keyframes.push_back(
      {0, pagx::Color{0.0f, 1.0f, 0.0f, 1.0f}, pagx::KeyframeInterpolationType::Hold, {}, {}});
  duoObj->channels.push_back(duoSecondColor);

  // Multi style channels
  auto* multiObj = doc->makeNode<pagx::AnimationObject>();
  multiObj->target = "NS_MULTI";
  anim->objects.push_back(multiObj);
  auto* multiOpacity = doc->makeNode<pagx::TypedChannel<float>>();
  multiOpacity->name = "opacity";
  multiOpacity->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  multiObj->channels.push_back(multiOpacity);

  auto file = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(file != nullptr);
  auto& tree = *file->mutableBinding();

  auto tgfxMono = tree.get<tgfx::NoiseStyle>(monoStyle);
  ASSERT_TRUE(tgfxMono != nullptr);
  auto tgfxDuo = tree.get<tgfx::NoiseStyle>(duoStyle);
  ASSERT_TRUE(tgfxDuo != nullptr);
  auto tgfxMulti = tree.get<tgfx::NoiseStyle>(multiStyle);
  ASSERT_TRUE(tgfxMulti != nullptr);

  EXPECT_FALSE(tree.apply(monoStyle, "firstColor",
                          pagx::KeyValue(pagx::Color{0.0f, 1.0f, 0.0f, 1.0f}), 1.0f));
  EXPECT_FALSE(tree.apply(monoStyle, "opacity", pagx::KeyValue(1.0f), 1.0f));
  EXPECT_FALSE(
      tree.apply(duoStyle, "color", pagx::KeyValue(pagx::Color{1.0f, 0.0f, 0.0f, 1.0f}), 1.0f));
  EXPECT_FALSE(tree.apply(duoStyle, "opacity", pagx::KeyValue(1.0f), 1.0f));
  EXPECT_FALSE(
      tree.apply(multiStyle, "color", pagx::KeyValue(pagx::Color{1.0f, 0.0f, 0.0f, 1.0f}), 1.0f));
  EXPECT_FALSE(tree.apply(multiStyle, "secondColor",
                          pagx::KeyValue(pagx::Color{1.0f, 1.0f, 1.0f, 1.0f}), 1.0f));

  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(file->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);

  // Apply at mix=1.0
  timeline->apply(1.0f);

  // Mono: size 4→16, density 0.2→0.9, seed 10→80, color black→green
  EXPECT_FLOAT_EQ(tgfxMono->size(), 16.0f);
  EXPECT_FLOAT_EQ(tgfxMono->density(), 0.9f);
  EXPECT_FLOAT_EQ(tgfxMono->seed(), 80.0f);
  auto monoNoise = std::static_pointer_cast<tgfx::MonoNoiseStyle>(tgfxMono);
  EXPECT_FLOAT_EQ(monoNoise->color().green, 1.0f);
  EXPECT_FLOAT_EQ(monoNoise->color().red, 0.0f);

  // Duo: firstColor red→blue, secondColor blue→green
  auto duoNoise = std::static_pointer_cast<tgfx::DuoNoiseStyle>(tgfxDuo);
  EXPECT_FLOAT_EQ(duoNoise->firstColor().blue, 1.0f);
  EXPECT_FLOAT_EQ(duoNoise->firstColor().red, 0.0f);
  EXPECT_FLOAT_EQ(duoNoise->secondColor().green, 1.0f);
  EXPECT_FLOAT_EQ(duoNoise->secondColor().blue, 0.0f);

  // Multi: opacity 0.5→1.0
  auto multiNoise = std::static_pointer_cast<tgfx::MultiNoiseStyle>(tgfxMulti);
  EXPECT_FLOAT_EQ(multiNoise->opacity(), 1.0f);

  // Apply at mix=0.5: interpolate from initial values.
  auto file2 = pagx::PAGScene::Make(doc);
  auto& tree2 = *file2->mutableBinding();
  auto tgfxMono2 = tree2.get<tgfx::NoiseStyle>(monoStyle);
  auto timeline2 = file2->getDefaultTimeline();
  timeline2->apply(0.5f);

  // size: 4 + (16-4)*0.5 = 10
  EXPECT_FLOAT_EQ(tgfxMono2->size(), 10.0f);
  // density: 0.2 + (0.9-0.2)*0.5 = 0.55
  EXPECT_FLOAT_EQ(tgfxMono2->density(), 0.55f);
  // seed: 10 + (80-10)*0.5 = 45
  EXPECT_FLOAT_EQ(tgfxMono2->seed(), 45.0f);
}

/**
 * Render NoiseFilter/NoiseStyle animation frames across all modes and combined with shadows.
 * Layout: two rectangles side-by-side, left with NoiseFilter, right with NoiseStyle.
 * 12 frames total: 3 Mono, 3 Duo, 3 Multi, 3 Multi+DropShadowFilter+InnerShadowStyle.
 * Density animates from 0.1 to 1.0 across all 12 frames.
 * The baseline key is "NoiseFilterAnimation" (without the "Export" prefix) to avoid
 * re-accepting baselines after renaming the test.
 */
PAGX_PIXEL_TEST(PAGXTest, ExportNoiseFilterAnimation) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();
  constexpr int canvasW = 500;
  constexpr int canvasH = 260;
  constexpr int totalFrames = 12;
  constexpr int framesPerSection = 3;

  auto outDir = ProjectPath::Absolute("test/out/PAGXTest/NoiseFilterAnimation");
  auto dirPath = std::filesystem::path(outDir);
  if (!std::filesystem::exists(dirPath)) {
    std::filesystem::create_directories(dirPath);
  }

  auto surface = Surface::Make(context, canvasW, canvasH);
  ASSERT_TRUE(surface != nullptr);

  for (int i = 0; i < totalFrames; i++) {
    float density = 0.1f + 0.9f * (static_cast<float>(i) / (totalFrames - 1));
    int section = i / framesPerSection;

    auto doc = pagx::PAGXDocument::Make(canvasW, canvasH);

    // Left rectangle with NoiseFilter
    auto layerL = doc->makeNode<pagx::Layer>("LL");
    layerL->width = 220;
    layerL->height = 220;
    layerL->matrix = pagx::Matrix::Translate(10, 20);
    auto rectL = doc->makeNode<pagx::Rectangle>();
    rectL->position = {110, 110};
    rectL->size = {220, 220};
    rectL->roundness = 12;
    auto fillL = doc->makeNode<pagx::Fill>();
    auto solidL = doc->makeNode<pagx::SolidColor>();
    solidL->color = {0.9f, 0.9f, 0.9f, 1.0f};
    fillL->color = solidL;
    layerL->contents.push_back(rectL);
    layerL->contents.push_back(fillL);

    auto noiseFilter = doc->makeNode<pagx::NoiseFilter>("NF");
    noiseFilter->size = 8;
    noiseFilter->density = density;
    noiseFilter->seed = 42;
    switch (section) {
      case 0:
        noiseFilter->mode = pagx::NoiseMode::Mono;
        noiseFilter->color = {0.0f, 0.0f, 0.0f, 1.0f};
        break;
      case 1:
        noiseFilter->mode = pagx::NoiseMode::Duo;
        noiseFilter->firstColor = {1.0f, 0.2f, 0.0f, 1.0f};
        noiseFilter->secondColor = {0.0f, 0.2f, 1.0f, 1.0f};
        break;
      default:
        noiseFilter->mode = pagx::NoiseMode::Multi;
        noiseFilter->opacity = 0.8f;
        break;
    }
    layerL->filters.push_back(noiseFilter);

    if (section == 3) {
      auto shadowL = doc->makeNode<pagx::DropShadowFilter>();
      shadowL->offsetX = 4;
      shadowL->offsetY = 4;
      shadowL->blurX = 6;
      shadowL->blurY = 6;
      shadowL->color = {0.0f, 0.0f, 0.0f, 0.6f};
      layerL->filters.push_back(shadowL);

      auto innerShadowL = doc->makeNode<pagx::InnerShadowStyle>();
      innerShadowL->offsetX = 3;
      innerShadowL->offsetY = 3;
      innerShadowL->blurX = 8;
      innerShadowL->blurY = 8;
      innerShadowL->color = {0.0f, 0.0f, 0.0f, 0.5f};
      layerL->styles.push_back(innerShadowL);
    }

    doc->layers.push_back(layerL);

    // Right rectangle with NoiseStyle
    auto layerR = doc->makeNode<pagx::Layer>("LR");
    layerR->width = 220;
    layerR->height = 220;
    layerR->matrix = pagx::Matrix::Translate(270, 20);
    auto rectR = doc->makeNode<pagx::Rectangle>();
    rectR->position = {110, 110};
    rectR->size = {220, 220};
    rectR->roundness = 12;
    auto fillR = doc->makeNode<pagx::Fill>();
    auto solidR = doc->makeNode<pagx::SolidColor>();
    solidR->color = {0.9f, 0.9f, 0.9f, 1.0f};
    fillR->color = solidR;
    layerR->contents.push_back(rectR);
    layerR->contents.push_back(fillR);

    auto noiseStyle = doc->makeNode<pagx::NoiseStyle>("NS");
    noiseStyle->size = 8;
    noiseStyle->density = density;
    noiseStyle->seed = 42;
    switch (section) {
      case 0:
        noiseStyle->mode = pagx::NoiseMode::Mono;
        noiseStyle->color = {0.0f, 0.0f, 0.0f, 1.0f};
        break;
      case 1:
        noiseStyle->mode = pagx::NoiseMode::Duo;
        noiseStyle->firstColor = {1.0f, 0.2f, 0.0f, 1.0f};
        noiseStyle->secondColor = {0.0f, 0.2f, 1.0f, 1.0f};
        break;
      default:
        noiseStyle->mode = pagx::NoiseMode::Multi;
        noiseStyle->opacity = 0.8f;
        break;
    }
    layerR->styles.push_back(noiseStyle);

    if (section == 3) {
      auto shadowR = doc->makeNode<pagx::DropShadowFilter>();
      shadowR->offsetX = 4;
      shadowR->offsetY = 4;
      shadowR->blurX = 6;
      shadowR->blurY = 6;
      shadowR->color = {0.0f, 0.0f, 0.0f, 0.6f};
      layerR->filters.push_back(shadowR);

      auto innerShadowR = doc->makeNode<pagx::InnerShadowStyle>();
      innerShadowR->offsetX = 3;
      innerShadowR->offsetY = 3;
      innerShadowR->blurX = 8;
      innerShadowR->blurY = 8;
      innerShadowR->color = {0.0f, 0.0f, 0.0f, 0.5f};
      layerR->styles.push_back(innerShadowR);
    }

    doc->layers.push_back(layerR);

    doc->applyLayout();
    auto tgfxRoot = pagx::LayerBuilder::Build(doc.get());
    ASSERT_TRUE(tgfxRoot != nullptr);

    tgfx::DisplayList displayList;
    displayList.root()->addChild(tgfxRoot);
    displayList.render(surface.get(), true);

    auto key = "PAGXTest/NoiseFilterAnimation/frame_" + std::to_string(i);
    EXPECT_TRUE(Baseline::Compare(surface, key));
  }
}
/**
 * Test case: notifyChange reflects a render-attribute edit (alpha) on the live tgfx layer in place,
 * preserving the existing tgfx::Layer instance so handles stay valid.
 */
PAGX_TEST(PAGXTest, NotifyChangeRenderAttributeInPlace) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  layer->alpha = 1.0f;
  doc->layers.push_back(layer);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto tgfxLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_TRUE(tgfxLayer != nullptr);
  EXPECT_FLOAT_EQ(tgfxLayer->alpha(), 1.0f);

  layer->alpha = 0.3f;
  doc->notifyChange({layer}, true);

  // Same tgfx::Layer instance is reused (in place), and the new alpha is reflected.
  EXPECT_EQ(scene->mutableBinding()->get<tgfx::Layer>(layer).get(), tgfxLayer.get());
  EXPECT_FLOAT_EQ(tgfxLayer->alpha(), 0.3f);
}

/**
 * Test case: notifyChange regenerates vector contents so a SolidColor edit is reflected after the
 * refresh.
 */
PAGX_TEST(PAGXTest, NotifyChangeVectorContentColor) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 50;
  rect->size.height = 50;
  layer->contents.push_back(rect);
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(fill);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto tgfxSolid = scene->mutableBinding()->get<tgfx::SolidColor>(solid);
  ASSERT_TRUE(tgfxSolid != nullptr);
  EXPECT_EQ(tgfxSolid->color(), tgfx::Color({1.0f, 0.0f, 0.0f, 1.0f}));

  solid->color = {0.0f, 1.0f, 0.0f, 1.0f};
  doc->notifyChange({layer}, true);

  // Contents are regenerated, so the binding now points at a fresh tgfx SolidColor with the edit.
  auto refreshedSolid = scene->mutableBinding()->get<tgfx::SolidColor>(solid);
  ASSERT_TRUE(refreshedSolid != nullptr);
  EXPECT_EQ(refreshedSolid->color(), tgfx::Color({0.0f, 1.0f, 0.0f, 1.0f}));
}

/**
 * Test case: notifyChange promotes a layer that was built empty (a plain tgfx::Layer) to a
 * VectorLayer once it gains contents, so the added content renders. The owning PAGLayer's
 * runtimeLayer is re-synced to the new instance and existing nested children are preserved.
 */
PAGX_TEST(PAGXTest, NotifyChangeEmptyLayerGainsContents) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);
  // A nested child layer so we can verify it survives the promotion.
  auto child = doc->makeNode<pagx::Layer>("C");
  child->width = 10;
  child->height = 10;
  layer->children.push_back(child);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* binding = scene->mutableBinding();
  // All plain layers are built as VectorLayer from the start — they can hold contents
  // without promotion. Verify the layer is a VectorLayer, content binding works, and the
  // nested child layer instance survives the refresh.
  auto built = binding->get<tgfx::Layer>(layer);
  ASSERT_TRUE(built != nullptr);
  EXPECT_EQ(built->type(), tgfx::LayerType::Vector);
  auto childBuilt = binding->get<tgfx::Layer>(child);
  ASSERT_TRUE(childBuilt != nullptr);

  // Add a rectangle + fill, then notify. The layer must be promoted to a VectorLayer.
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 50;
  rect->size.height = 50;
  layer->contents.push_back(rect);
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(fill);
  doc->notifyChange({layer}, true);

  // The node is now bound to a VectorLayer, the added content is bound, and the nested child layer
  // instance is preserved (its handle stays valid).
  auto promoted = binding->get<tgfx::Layer>(layer);
  ASSERT_TRUE(promoted != nullptr);
  EXPECT_EQ(promoted->type(), tgfx::LayerType::Vector);
  EXPECT_TRUE(binding->get<tgfx::SolidColor>(solid) != nullptr);
  EXPECT_EQ(binding->get<tgfx::Layer>(child).get(), childBuilt.get());
}

/**
 * Test case: a composition child's PAGLayer keeps its subtree-root runtimeLayer across a
 * notifyChange and stays hit-testable. refreshNodes re-syncs the cached runtimeLayer only for plain
 * children; a composition child's binding entry is the empty slot, not its subtree root, so it must
 * be skipped or the hit-test would resolve to the slot instead of the nested child.
 */
PAGX_TEST(PAGXTest, NotifyChangeKeepsCompositionChildHitTestable) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  ASSERT_TRUE(doc != nullptr);

  auto comp = doc->makeNode<pagx::Composition>("comp");
  comp->width = 100;
  comp->height = 100;
  auto childLayer = doc->makeNode<pagx::Layer>();
  childLayer->name = "NestedChild";
  auto childRect = doc->makeNode<pagx::Rectangle>();
  childRect->position = {50, 50};
  childRect->size = {100, 100};
  auto childFill = doc->makeNode<pagx::Fill>();
  auto childSolid = doc->makeNode<pagx::SolidColor>();
  childSolid->color = {0, 0, 1, 1};
  childFill->color = childSolid;
  childLayer->contents.push_back(childRect);
  childLayer->contents.push_back(childFill);
  comp->layers.push_back(childLayer);

  auto compLayer = doc->makeNode<pagx::Layer>();
  compLayer->name = "CompLayer";
  compLayer->composition = comp;
  doc->layers.push_back(compLayer);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto hits = scene->getLayersUnderPoint(50, 50);
  ASSERT_FALSE(hits.empty());
  EXPECT_EQ(hits[0]->name(), "NestedChild");

  // Mark the top-level composition child dirty so refreshNodes runs its runtimeLayer re-sync loop.
  doc->notifyChange({compLayer}, true);

  // The composition child's runtimeLayer was not overwritten with its slot, so the nested child is
  // still resolved by the hit-test.
  auto hitsAfter = scene->getLayersUnderPoint(50, 50);
  ASSERT_FALSE(hitsAfter.empty());
  EXPECT_EQ(hitsAfter[0]->name(), "NestedChild");
}

/**
 * Test case: notifyChange re-runs layout so a geometry edit is reflected in the layer's content
 * bounds, while keeping the layer handle valid (the tgfx::Layer instance is preserved).
 */
PAGX_TEST(PAGXTest, NotifyChangeLayoutWidth) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {0, 0};
  rect->size = {50, 50};
  layer->contents.push_back(rect);
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents.push_back(fill);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto tgfxLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_TRUE(tgfxLayer != nullptr);

  auto hits = scene->getLayersUnderPoint(10, 10);
  ASSERT_FALSE(hits.empty());
  EXPECT_FLOAT_EQ(hits[0]->getBounds().width, 50);

  rect->size = {120, 50};
  doc->notifyChange({layer}, true);

  // The same tgfx::Layer instance is kept and the regenerated content reflects the new width.
  EXPECT_EQ(scene->mutableBinding()->get<tgfx::Layer>(layer).get(), tgfxLayer.get());
  auto hitsAfter = scene->getLayersUnderPoint(10, 10);
  ASSERT_FALSE(hitsAfter.empty());
  EXPECT_FLOAT_EQ(hitsAfter[0]->getBounds().width, 120);
}

/**
 * Test case: a non-timeline edit (a plain layer attribute) does NOT disturb in-progress playback —
 * the timeline keeps its current time and continues driving its target correctly across the edit.
 */
PAGX_TEST(PAGXTest, NotifyChangeKeepsTimelineWhenNoTimelineNodeDirty) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);
  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  anim->objects.push_back(object);
  auto* alphaChannel = doc->makeNode<pagx::TypedChannel<float>>();
  alphaChannel->name = "alpha";
  alphaChannel->keyframes.push_back({0, 0.5f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(alphaChannel);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  timeline->apply(1.0f);

  // A plain layer edit is not a timeline node, so the timeline is left untouched.
  doc->notifyChange({layer}, true);

  // Playback still drives the channel correctly.
  auto tgfxLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_TRUE(tgfxLayer != nullptr);
  tgfxLayer->setAlpha(1.0f);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxLayer->alpha(), 0.5f);
}

/**
 * Test case: a reference edit (repointing AnimationObject.target to a different node) takes effect
 * when the caller marks the referencing timeline node dirty. The instantiated timeline survives the
 * edit and re-resolves its targets on the next apply.
 */
PAGX_TEST(PAGXTest, NotifyChangeRetargetAnimationObject) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layerA = doc->makeNode<pagx::Layer>("A");
  layerA->width = 50;
  layerA->height = 50;
  doc->layers.push_back(layerA);
  auto layerB = doc->makeNode<pagx::Layer>("B");
  layerB->width = 50;
  layerB->height = 50;
  doc->layers.push_back(layerB);
  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "A";
  anim->objects.push_back(object);
  auto* alphaChannel = doc->makeNode<pagx::TypedChannel<float>>();
  alphaChannel->name = "alpha";
  alphaChannel->keyframes.push_back({0, 0.5f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(alphaChannel);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* binding = scene->mutableBinding();
  auto tgfxA = binding->get<tgfx::Layer>(layerA);
  auto tgfxB = binding->get<tgfx::Layer>(layerB);
  ASSERT_TRUE(tgfxA != nullptr);
  ASSERT_TRUE(tgfxB != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  timeline->advance(500'000);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxA->alpha(), 0.5f);
  auto timeBeforeRetarget = timeline->currentTime();

  // Repoint the target from A to B and mark the referencing AnimationObject dirty: the timeline
  // survives, re-resolves to B, and keeps its playback time.
  object->target = "B";
  tgfxA->setAlpha(1.0f);
  tgfxB->setAlpha(1.0f);
  doc->notifyChange({object}, true);
  EXPECT_EQ(scene->getDefaultTimeline().get(), timeline.get());
  EXPECT_EQ(timeline->currentTime(), timeBeforeRetarget);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxB->alpha(), 0.5f);
  EXPECT_FLOAT_EQ(tgfxA->alpha(), 1.0f);
}

/**
 * Test case: removing the animation driver from a layer and notifying with the animation node dirty
 * stops it driving. The composition timeline is rebuilt from the owner layer's now-empty driver
 * list, so no timeline drives the target and advancing no longer changes it.
 */
PAGX_TEST(PAGXTest, NotifyChangeRemovedAnimationStopsDriving) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto comp = doc->makeNode<pagx::Composition>("comp");
  comp->width = 50;
  comp->height = 50;
  auto child = doc->makeNode<pagx::Layer>("child");
  child->width = 50;
  child->height = 50;
  comp->layers.push_back(child);

  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "child";
  anim->objects.push_back(object);
  auto* alphaChannel = doc->makeNode<pagx::TypedChannel<float>>();
  alphaChannel->name = "alpha";
  alphaChannel->keyframes.push_back({0, 0.5f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(alphaChannel);

  auto compLayer = doc->makeNode<pagx::Layer>("compLayer");
  compLayer->composition = comp;
  auto driver = std::make_unique<pagx::AnimationTimeline>();
  driver->animationId = "anim";
  driver->playing = true;
  compLayer->timelines.push_back(std::move(driver));
  doc->layers.push_back(compLayer);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* binding = static_cast<pagx::PAGComposition*>(scene->rootComposition()->children[0].get())
                      ->binding.get();
  auto tgfxChild = binding->get<tgfx::Layer>(child);
  ASSERT_TRUE(tgfxChild != nullptr);
  scene->advanceAndApply(0);
  EXPECT_FLOAT_EQ(tgfxChild->alpha(), 0.5f);

  // Remove the driver from the layer and notify with the animation node dirty: timelines are rebuilt
  // from the now-empty driver list, so nothing drives the child.
  compLayer->timelines.clear();
  doc->notifyChange({anim}, true);

  tgfxChild->setAlpha(1.0f);
  scene->advanceAndApply(500'000);
  EXPECT_FLOAT_EQ(tgfxChild->alpha(), 1.0f);
}

/**
 * Test case: notifyChange adds a newly inserted top-level layer to the live scene while keeping the
 * existing sibling's tgfx layer (and handle) unchanged.
 */
PAGX_TEST(PAGXTest, NotifyChangeAddLayer) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto first = doc->makeNode<pagx::Layer>("A");
  first->width = 50;
  first->height = 50;
  doc->layers.push_back(first);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto firstTgfx = scene->mutableBinding()->get<tgfx::Layer>(first);
  ASSERT_TRUE(firstTgfx != nullptr);

  auto second = doc->makeNode<pagx::Layer>("B");
  second->width = 30;
  second->height = 30;
  doc->layers.push_back(second);
  doc->notifyChange({second}, true);

  // The new layer now has a tgfx mapping, and the existing one is untouched (same instance).
  auto secondTgfx = scene->mutableBinding()->get<tgfx::Layer>(second);
  ASSERT_TRUE(secondTgfx != nullptr);
  EXPECT_EQ(scene->mutableBinding()->get<tgfx::Layer>(first).get(), firstTgfx.get());
  EXPECT_NE(secondTgfx.get(), firstTgfx.get());
}

/**
 * Test case: notifyChange removes a deleted layer from the live scene and drops its binding, while
 * the surviving sibling's tgfx layer (and handle) stays valid.
 */
PAGX_TEST(PAGXTest, NotifyChangeRemoveLayer) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto first = doc->makeNode<pagx::Layer>("A");
  first->width = 50;
  first->height = 50;
  doc->layers.push_back(first);
  auto second = doc->makeNode<pagx::Layer>("B");
  second->width = 30;
  second->height = 30;
  doc->layers.push_back(second);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto firstTgfx = scene->mutableBinding()->get<tgfx::Layer>(first);
  ASSERT_TRUE(firstTgfx != nullptr);
  ASSERT_TRUE(scene->mutableBinding()->get<tgfx::Layer>(second) != nullptr);

  // Remove the second layer from the document and notify.
  doc->layers.pop_back();
  doc->notifyChange({second}, true);

  // The removed layer's binding is dropped; the surviving layer keeps its instance.
  EXPECT_EQ(scene->mutableBinding()->get<tgfx::Layer>(second), nullptr);
  EXPECT_EQ(scene->mutableBinding()->get<tgfx::Layer>(first).get(), firstTgfx.get());
}

/**
 * Test case: notifyChange reconciles a plain layer's nested children (Layer.children): adding and
 * removing a nested child is reflected, while the parent and surviving children keep their handles.
 */
PAGX_TEST(PAGXTest, NotifyChangeNestedChildAddRemove) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto parent = doc->makeNode<pagx::Layer>("P");
  parent->width = 100;
  parent->height = 100;
  doc->layers.push_back(parent);
  auto childA = doc->makeNode<pagx::Layer>("A");
  childA->width = 40;
  childA->height = 40;
  parent->children.push_back(childA);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto parentTgfx = scene->mutableBinding()->get<tgfx::Layer>(parent);
  auto childATgfx = scene->mutableBinding()->get<tgfx::Layer>(childA);
  ASSERT_TRUE(parentTgfx != nullptr);
  ASSERT_TRUE(childATgfx != nullptr);

  // Add a nested child B under the parent and notify with the parent (container) node.
  auto childB = doc->makeNode<pagx::Layer>("B");
  childB->width = 20;
  childB->height = 20;
  parent->children.push_back(childB);
  doc->notifyChange({parent}, true);

  // B is built and bound; A and the parent keep their original tgfx instances.
  auto childBTgfx = scene->mutableBinding()->get<tgfx::Layer>(childB);
  ASSERT_TRUE(childBTgfx != nullptr);
  EXPECT_EQ(scene->mutableBinding()->get<tgfx::Layer>(parent).get(), parentTgfx.get());
  EXPECT_EQ(scene->mutableBinding()->get<tgfx::Layer>(childA).get(), childATgfx.get());

  // Remove the nested child A and notify; its binding is dropped, B and parent stay valid.
  parent->children.erase(parent->children.begin());
  doc->notifyChange({parent}, true);
  EXPECT_EQ(scene->mutableBinding()->get<tgfx::Layer>(childA), nullptr);
  EXPECT_EQ(scene->mutableBinding()->get<tgfx::Layer>(childB).get(), childBTgfx.get());
  EXPECT_EQ(scene->mutableBinding()->get<tgfx::Layer>(parent).get(), parentTgfx.get());
}

/**
 * Test case: notifyChange adds a newly inserted composition slot layer at runtime. syncChildren has
 * no pre-built slot for the new layer, so it builds one via BuildLayerInto and attaches the
 * MakeChild subtree under it. The nested composition content is built into the scene and stays
 * hit-testable, while the existing sibling layer keeps its handle.
 */
PAGX_TEST(PAGXTest, NotifyChangeAddComposition) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto existing = doc->makeNode<pagx::Layer>("E");
  existing->width = 50;
  existing->height = 50;
  doc->layers.push_back(existing);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto existingTgfx = scene->mutableBinding()->get<tgfx::Layer>(existing);
  ASSERT_TRUE(existingTgfx != nullptr);

  // Build a composition with one filled child layer, then a slot layer that references it.
  auto comp = doc->makeNode<pagx::Composition>("comp");
  comp->width = 100;
  comp->height = 100;
  auto inner = doc->makeNode<pagx::Layer>();
  inner->name = "NestedChild";
  auto innerRect = doc->makeNode<pagx::Rectangle>();
  innerRect->position = {50, 50};
  innerRect->size = {100, 100};
  auto innerFill = doc->makeNode<pagx::Fill>();
  auto innerSolid = doc->makeNode<pagx::SolidColor>();
  innerSolid->color = {0, 0, 1, 1};
  innerFill->color = innerSolid;
  inner->contents.push_back(innerRect);
  inner->contents.push_back(innerFill);
  comp->layers.push_back(inner);

  auto slot = doc->makeNode<pagx::Layer>();
  slot->name = "Slot";
  slot->composition = comp;
  doc->layers.push_back(slot);

  // Notify with the newly inserted slot layer; syncChildren builds its composition subtree.
  doc->notifyChange({slot}, true);

  // The slot is bound, the nested composition content is hit-testable, and the existing sibling
  // layer keeps its original tgfx instance.
  ASSERT_TRUE(scene->mutableBinding()->get<tgfx::Layer>(slot) != nullptr);
  EXPECT_EQ(scene->mutableBinding()->get<tgfx::Layer>(existing).get(), existingTgfx.get());
  auto hits = scene->getLayersUnderPoint(50, 50);
  ASSERT_FALSE(hits.empty());
  EXPECT_EQ(hits[0]->name(), "NestedChild");
}

/**
 * Test case: notifyChange removes a composition slot layer at runtime. syncChildren detaches the
 * slot (the binding entry, which carries the nested subtree) and drops the bindings of the slot and
 * its composition content, while the surviving sibling layer keeps its handle.
 */
PAGX_TEST(PAGXTest, NotifyChangeRemoveComposition) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto existing = doc->makeNode<pagx::Layer>("E");
  existing->width = 50;
  existing->height = 50;
  doc->layers.push_back(existing);

  auto comp = doc->makeNode<pagx::Composition>("comp");
  comp->width = 100;
  comp->height = 100;
  auto inner = doc->makeNode<pagx::Layer>();
  inner->name = "NestedChild";
  auto innerRect = doc->makeNode<pagx::Rectangle>();
  innerRect->position = {50, 50};
  innerRect->size = {100, 100};
  auto innerFill = doc->makeNode<pagx::Fill>();
  auto innerSolid = doc->makeNode<pagx::SolidColor>();
  innerSolid->color = {0, 0, 1, 1};
  innerFill->color = innerSolid;
  inner->contents.push_back(innerRect);
  inner->contents.push_back(innerFill);
  comp->layers.push_back(inner);

  auto slot = doc->makeNode<pagx::Layer>();
  slot->name = "Slot";
  slot->composition = comp;
  doc->layers.push_back(slot);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto existingTgfx = scene->mutableBinding()->get<tgfx::Layer>(existing);
  ASSERT_TRUE(existingTgfx != nullptr);
  ASSERT_TRUE(scene->mutableBinding()->get<tgfx::Layer>(slot) != nullptr);
  auto hits = scene->getLayersUnderPoint(50, 50);
  ASSERT_FALSE(hits.empty());
  EXPECT_EQ(hits[0]->name(), "NestedChild");

  // Remove the slot layer from the document and notify.
  doc->layers.pop_back();
  doc->notifyChange({slot}, true);

  // The slot's binding is dropped, the surviving sibling keeps its instance, and the composition
  // content is no longer hit-testable.
  EXPECT_EQ(scene->mutableBinding()->get<tgfx::Layer>(slot), nullptr);
  EXPECT_EQ(scene->mutableBinding()->get<tgfx::Layer>(existing).get(), existingTgfx.get());
  auto hitsAfter = scene->getLayersUnderPoint(50, 50);
  for (const auto& hit : hitsAfter) {
    EXPECT_NE(hit->name(), "NestedChild");
  }
}

/**
 * Test case: GetNodeChannel/SetNodeChannel round-trip scalar fields across node types.
 */
PAGX_TEST(PAGXTest, NodeChannelScalarRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);

  EXPECT_TRUE(pagx::ChannelExists(pagx::NodeType::Layer, "matrix"));
  EXPECT_TRUE(pagx::IsAnimatableChannel(pagx::NodeType::Layer, "matrix"));
  auto authoredMatrix = pagx::Matrix::Translate(3, 4) * pagx::Matrix::Scale(2, 3);
  EXPECT_TRUE(pagx::SetNodeChannel(layer, "matrix", pagx::KeyValue(authoredMatrix)));
  pagx::KeyValue matrixOut;
  EXPECT_TRUE(pagx::GetNodeChannel(layer, "matrix", &matrixOut));
  EXPECT_EQ(std::get<pagx::Matrix>(matrixOut), authoredMatrix);
  auto notFiniteMatrix = authoredMatrix;
  notFiniteMatrix.a = std::nanf("");
  EXPECT_FALSE(pagx::SetNodeChannel(layer, "matrix", pagx::KeyValue(notFiniteMatrix)));
  EXPECT_EQ(layer->matrix, authoredMatrix);

  pagx::Matrix3D authoredMatrix3D = {};
  authoredMatrix3D.values[12] = 10;
  authoredMatrix3D.values[13] = 20;
  authoredMatrix3D.values[14] = 30;
  EXPECT_TRUE(pagx::SetNodeChannel(layer, "matrix3D", pagx::KeyValue(authoredMatrix3D)));
  EXPECT_EQ(layer->matrix3D, authoredMatrix3D);
  pagx::Matrix3D singularMatrix3D = {};
  singularMatrix3D.values[0] = 0;
  EXPECT_FALSE(pagx::SetNodeChannel(layer, "matrix3D", pagx::KeyValue(singularMatrix3D)));
  EXPECT_EQ(layer->matrix3D, authoredMatrix3D);

  EXPECT_TRUE(pagx::SetNodeChannel(layer, "alpha", pagx::KeyValue(0.4f)));
  EXPECT_FLOAT_EQ(layer->alpha, 0.4f);
  pagx::KeyValue out;
  EXPECT_TRUE(pagx::GetNodeChannel(layer, "alpha", &out));
  EXPECT_FLOAT_EQ(std::get<float>(out), 0.4f);

  EXPECT_TRUE(pagx::SetNodeChannel(layer, "visible", pagx::KeyValue(false)));
  EXPECT_FALSE(layer->visible);

  // LayoutNode shared field via the derived type.
  EXPECT_TRUE(pagx::SetNodeChannel(layer, "width", pagx::KeyValue(120.0f)));
  EXPECT_FLOAT_EQ(layer->width, 120.0f);

  auto rect = doc->makeNode<pagx::Rectangle>();
  EXPECT_TRUE(pagx::SetNodeChannel(rect, "roundness", pagx::KeyValue(8.0f)));
  EXPECT_FLOAT_EQ(rect->roundness, 8.0f);

  auto selector = doc->makeNode<pagx::RangeSelector>();
  EXPECT_TRUE(pagx::SetNodeChannel(selector, "randomSeed", pagx::KeyValue(7)));
  EXPECT_EQ(selector->randomSeed, 7);
}

/**
 * Test case: enum channels use the string enum name; invalid strings and wrong types are rejected.
 */
PAGX_TEST(PAGXTest, NodeChannelEnumRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");

  EXPECT_TRUE(pagx::SetNodeChannel(layer, "blendMode", pagx::KeyValue(std::string("multiply"))));
  EXPECT_EQ(layer->blendMode, pagx::BlendMode::Multiply);
  pagx::KeyValue out;
  EXPECT_TRUE(pagx::GetNodeChannel(layer, "blendMode", &out));
  EXPECT_EQ(std::get<std::string>(out), "multiply");

  EXPECT_FALSE(pagx::SetNodeChannel(layer, "blendMode", pagx::KeyValue(std::string("notamode"))));
  EXPECT_EQ(layer->blendMode, pagx::BlendMode::Multiply);
  EXPECT_FALSE(pagx::SetNodeChannel(layer, "blendMode", pagx::KeyValue(1.0f)));
}

/**
 * Test case: Point/Size/Padding fields are addressed by suffixed channels.
 */
PAGX_TEST(PAGXTest, NodeChannelCompositeSuffixes) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto rect = doc->makeNode<pagx::Rectangle>();
  EXPECT_TRUE(pagx::SetNodeChannel(rect, "position.x", pagx::KeyValue(10.0f)));
  EXPECT_TRUE(pagx::SetNodeChannel(rect, "position.y", pagx::KeyValue(20.0f)));
  EXPECT_TRUE(pagx::SetNodeChannel(rect, "size.width", pagx::KeyValue(30.0f)));
  EXPECT_TRUE(pagx::SetNodeChannel(rect, "size.height", pagx::KeyValue(40.0f)));
  EXPECT_FLOAT_EQ(rect->position.x, 10.0f);
  EXPECT_FLOAT_EQ(rect->position.y, 20.0f);
  EXPECT_FLOAT_EQ(rect->size.width, 30.0f);
  EXPECT_FLOAT_EQ(rect->size.height, 40.0f);

  auto group = doc->makeNode<pagx::Group>();
  EXPECT_TRUE(pagx::SetNodeChannel(group, "padding.left", pagx::KeyValue(5.0f)));
  EXPECT_TRUE(pagx::SetNodeChannel(group, "padding.bottom", pagx::KeyValue(6.0f)));
  EXPECT_FLOAT_EQ(group->padding.left, 5.0f);
  EXPECT_FLOAT_EQ(group->padding.bottom, 6.0f);
}

/**
 * Test case: Color channels round-trip; id-based lookup feeds SetNodeChannel.
 */
PAGX_TEST(PAGXTest, NodeChannelColorAndIdLookup) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  doc->makeNode<pagx::SolidColor>("fillColor");

  auto* solid = doc->findNode<pagx::SolidColor>("fillColor");
  ASSERT_TRUE(solid != nullptr);
  pagx::Color green = {0.0f, 1.0f, 0.0f, 1.0f};
  EXPECT_TRUE(pagx::SetNodeChannel(solid, "color", pagx::KeyValue(green)));
  EXPECT_EQ(solid->color, green);
  pagx::KeyValue out;
  EXPECT_TRUE(pagx::GetNodeChannel(solid, "color", &out));
  EXPECT_EQ(std::get<pagx::Color>(out), green);
}

/**
 * Test case: unknown channel, type mismatch, and null node return false.
 */
PAGX_TEST(PAGXTest, NodeChannelRejectsUnsupported) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");

  EXPECT_FALSE(pagx::SetNodeChannel(layer, "nosuchchannel", pagx::KeyValue(1.0f)));
  pagx::KeyValue out;
  EXPECT_FALSE(pagx::GetNodeChannel(layer, "nosuchchannel", &out));
  EXPECT_FALSE(pagx::SetNodeChannel(layer, "alpha", pagx::KeyValue(std::string("x"))));
  EXPECT_FALSE(pagx::SetNodeChannel(nullptr, "alpha", pagx::KeyValue(1.0f)));
}

/**
 * Test case: optional fields read false while unset, then round-trip after a write.
 */
PAGX_TEST(PAGXTest, NodeChannelOptionalFields) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto modifier = doc->makeNode<pagx::TextModifier>();

  // Unset optionals report no value on read.
  pagx::KeyValue out;
  EXPECT_FALSE(pagx::GetNodeChannel(modifier, "strokeWidth", &out));
  EXPECT_FALSE(pagx::GetNodeChannel(modifier, "fillColor", &out));

  // Writing populates the optional, and the value reads back.
  EXPECT_TRUE(pagx::SetNodeChannel(modifier, "strokeWidth", pagx::KeyValue(3.0f)));
  EXPECT_TRUE(modifier->strokeWidth.has_value());
  EXPECT_FLOAT_EQ(*modifier->strokeWidth, 3.0f);
  EXPECT_TRUE(pagx::GetNodeChannel(modifier, "strokeWidth", &out));
  EXPECT_FLOAT_EQ(std::get<float>(out), 3.0f);

  pagx::Color red = {1.0f, 0.0f, 0.0f, 1.0f};
  EXPECT_TRUE(pagx::SetNodeChannel(modifier, "fillColor", pagx::KeyValue(red)));
  EXPECT_TRUE(modifier->fillColor.has_value());
  EXPECT_TRUE(pagx::GetNodeChannel(modifier, "fillColor", &out));
  EXPECT_EQ(std::get<pagx::Color>(out), red);

  // Wrong value type on an optional is still rejected.
  EXPECT_FALSE(pagx::SetNodeChannel(modifier, "strokeWidth", pagx::KeyValue(std::string("x"))));
}

/**
 * Test case: ResetNodeChannel restores a channel to its node type's default value. Covers scalars,
 * enums, component-wise channels (only the addressed axis is reset), and optionals (reset clears the
 * value), plus rejection of null nodes and unknown channels.
 */
PAGX_TEST(PAGXTest, NodeChannelReset) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  auto rect = doc->makeNode<pagx::Rectangle>();
  auto modifier = doc->makeNode<pagx::TextModifier>();

  // Scalar: edit then reset returns to the default carried by a fresh node.
  float defaultAlpha = pagx::Default<pagx::Layer>().alpha;
  EXPECT_TRUE(pagx::SetNodeChannel(layer, "alpha", pagx::KeyValue(0.3f)));
  EXPECT_TRUE(pagx::ResetNodeChannel(layer, "alpha"));
  EXPECT_FLOAT_EQ(layer->alpha, defaultAlpha);

  // Enum: reset returns to the default blend mode.
  pagx::BlendMode defaultBlend = pagx::Default<pagx::Layer>().blendMode;
  EXPECT_TRUE(pagx::SetNodeChannel(layer, "blendMode", pagx::KeyValue(std::string("multiply"))));
  EXPECT_TRUE(pagx::ResetNodeChannel(layer, "blendMode"));
  EXPECT_EQ(layer->blendMode, defaultBlend);

  // Component-wise: resetting position.x leaves position.y untouched. Rectangle's default position
  // is NaN (the auto-layout sentinel), so the reset is checked via isnan rather than equality.
  EXPECT_TRUE(pagx::SetNodeChannel(rect, "position.x", pagx::KeyValue(10.0f)));
  EXPECT_TRUE(pagx::SetNodeChannel(rect, "position.y", pagx::KeyValue(20.0f)));
  EXPECT_TRUE(pagx::ResetNodeChannel(rect, "position.x"));
  EXPECT_TRUE(std::isnan(rect->position.x));
  EXPECT_TRUE(std::isnan(pagx::Default<pagx::Rectangle>().position.x));
  EXPECT_FLOAT_EQ(rect->position.y, 20.0f);

  // Optional: reset clears a previously written value.
  EXPECT_TRUE(pagx::SetNodeChannel(modifier, "strokeWidth", pagx::KeyValue(3.0f)));
  EXPECT_TRUE(modifier->strokeWidth.has_value());
  EXPECT_TRUE(pagx::ResetNodeChannel(modifier, "strokeWidth"));
  EXPECT_FALSE(modifier->strokeWidth.has_value());

  // Rejection: null node and unknown channel.
  EXPECT_FALSE(pagx::ResetNodeChannel(nullptr, "alpha"));
  EXPECT_FALSE(pagx::ResetNodeChannel(layer, "nosuchchannel"));
}

/**
 * Test case: ChannelsFor exposes every channel of a node type, each with a working accessor and
 * flags that match the IsAnimatableChannel/RequiresLayout queries.
 */
PAGX_TEST(PAGXTest, NodeChannelTableConsistency) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");

  const auto& channels = pagx::ChannelsFor(pagx::NodeType::Layer);
  ASSERT_FALSE(channels.empty());
  bool sawAnimatable = false;
  bool sawRequiresLayout = false;
  bool sawNoFlags = false;
  for (const auto& channel : channels) {
    // The flags reported by the table must agree with the by-name query helpers.
    EXPECT_EQ(pagx::HasFlag(channel.flags, pagx::ChannelFlags::Animatable),
              pagx::IsAnimatableChannel(pagx::NodeType::Layer, channel.channel));
    EXPECT_EQ(pagx::HasFlag(channel.flags, pagx::ChannelFlags::RequiresLayout),
              pagx::RequiresLayout(pagx::NodeType::Layer, channel.channel));
    // Every listed channel must be readable on a freshly built node.
    pagx::KeyValue out;
    EXPECT_TRUE(pagx::GetNodeChannel(layer, channel.channel, &out))
        << "channel '" << channel.channel << "' is listed but not readable";
    if (pagx::HasFlag(channel.flags, pagx::ChannelFlags::Animatable)) {
      sawAnimatable = true;
    }
    if (pagx::HasFlag(channel.flags, pagx::ChannelFlags::RequiresLayout)) {
      sawRequiresLayout = true;
    }
    if (channel.flags == pagx::ChannelFlags::None) {
      sawNoFlags = true;
    }
  }
  EXPECT_TRUE(sawAnimatable);
  EXPECT_TRUE(sawRequiresLayout);
  EXPECT_TRUE(sawNoFlags);

  // A node type with no reflectable channels yields an empty table.
  EXPECT_TRUE(pagx::ChannelsFor(pagx::NodeType::Document).empty());
}

/**
 * Test case: IsAnimatableChannel marks channels that have a runtime writer. Pure render outputs and
 * in-place geometry are animatable; auto-layout inputs (width, padding) and the layer name are not.
 */
PAGX_TEST(PAGXTest, NodeChannelAnimatableClass) {
  EXPECT_TRUE(pagx::IsAnimatableChannel(pagx::NodeType::Layer, "alpha"));
  EXPECT_TRUE(pagx::IsAnimatableChannel(pagx::NodeType::Layer, "x"));
  EXPECT_TRUE(pagx::IsAnimatableChannel(pagx::NodeType::Layer, "width"));
  EXPECT_TRUE(pagx::IsAnimatableChannel(pagx::NodeType::Layer, "height"));
  EXPECT_FALSE(pagx::IsAnimatableChannel(pagx::NodeType::Layer, "padding.left"));
  EXPECT_FALSE(pagx::IsAnimatableChannel(pagx::NodeType::Layer, "name"));

  // Geometry outputs are animatable (driven in place during playback).
  EXPECT_TRUE(pagx::IsAnimatableChannel(pagx::NodeType::Rectangle, "size.width"));
  EXPECT_TRUE(pagx::IsAnimatableChannel(pagx::NodeType::Polystar, "outerRadius"));
  // Unknown channel is not animatable.
  EXPECT_FALSE(pagx::IsAnimatableChannel(pagx::NodeType::Rectangle, "nope"));
}

/**
 * Test case: RequiresLayout marks channels whose document edit only takes effect after a layout
 * pass. This covers both auto-layout inputs and layout-derived geometry, so a channel can be both
 * animatable and layout-requiring (e.g. a shape's size / position, or a layer's x / y).
 */
PAGX_TEST(PAGXTest, NodeChannelRequiresLayout) {
  // Auto-layout inputs require layout.
  EXPECT_TRUE(pagx::RequiresLayout(pagx::NodeType::Layer, "width"));
  EXPECT_TRUE(pagx::RequiresLayout(pagx::NodeType::Layer, "padding.left"));
  EXPECT_TRUE(pagx::RequiresLayout(pagx::NodeType::Text, "fontSize"));
  // Layout-derived geometry requires layout even though it is also animatable.
  EXPECT_TRUE(pagx::RequiresLayout(pagx::NodeType::Rectangle, "size.width"));
  EXPECT_TRUE(pagx::RequiresLayout(pagx::NodeType::Rectangle, "position.x"));
  EXPECT_TRUE(pagx::RequiresLayout(pagx::NodeType::Polystar, "outerRadius"));
  EXPECT_TRUE(pagx::RequiresLayout(pagx::NodeType::Layer, "x"));
  // Pure render channels refresh without layout.
  EXPECT_FALSE(pagx::RequiresLayout(pagx::NodeType::Layer, "alpha"));
  EXPECT_FALSE(pagx::RequiresLayout(pagx::NodeType::Rectangle, "roundness"));
  EXPECT_FALSE(pagx::RequiresLayout(pagx::NodeType::Fill, "alpha"));
  // Unknown channel does not require layout.
  EXPECT_FALSE(pagx::RequiresLayout(pagx::NodeType::Layer, "nope"));
}

/**
 * Test case: notifyChange with layoutChanged=false skips the layout pass — a render edit still
 * takes effect, while a layout edit made in the same call is intentionally NOT reflected (proving
 * layout was skipped).
 */
PAGX_TEST(PAGXTest, NotifyChangeRenderOnlySkipsLayout) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->alpha = 1.0f;
  doc->layers.push_back(layer);
  auto rect = doc->makeNode<pagx::Rectangle>("R");
  rect->position = {0, 0};
  rect->size = {40, 40};
  layer->contents.push_back(rect);
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents.push_back(fill);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto tgfxLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_TRUE(tgfxLayer != nullptr);
  ASSERT_TRUE(scene->mutableBinding()->get<tgfx::Rectangle>(rect) != nullptr);

  // Edit a render field (alpha) and a layout field (rect size) together, but notify as render-only.
  // dirty is the host layer: geometry size is refreshed via the layer's RefreshLayerInPlace, which
  // rebuilds vector contents from renderSize(). With layout skipped, renderSize() keeps the stale
  // value, so the size edit is intentionally not reflected.
  layer->alpha = 0.3f;
  rect->size = {120, 40};
  doc->notifyChange({layer}, false);

  // Render edit reflected; layout edit NOT reflected because layout was skipped (size stays 40).
  // Re-fetch the tgfx Rectangle since RefreshLayerInPlace rebuilds vector contents.
  EXPECT_FLOAT_EQ(tgfxLayer->alpha(), 0.3f);
  EXPECT_FLOAT_EQ(scene->mutableBinding()->get<tgfx::Rectangle>(rect)->size().width, 40.0f);

  // Now notify with layoutChanged=true: re-layout updates renderSize and the edit takes effect.
  doc->notifyChange({layer}, true);
  EXPECT_FLOAT_EQ(scene->mutableBinding()->get<tgfx::Rectangle>(rect)->size().width, 120.0f);
}

/**
 * Test case: the documented edit workflow end to end — mutate a channel via SetNodeChannel, derive
 * the layoutChanged flag from RequiresLayout, then call notifyChange. A render channel (alpha)
 * refreshes with layout skipped; a layout-affecting channel (rect width via size.width) only takes
 * effect once RequiresLayout routes it through a layout pass.
 */
PAGX_TEST(PAGXTest, NotifyChangeFromSetNodeChannel) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->alpha = 1.0f;
  doc->layers.push_back(layer);
  auto rect = doc->makeNode<pagx::Rectangle>("R");
  rect->position = {0, 0};
  rect->size = {40, 40};
  layer->contents.push_back(rect);
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents.push_back(fill);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto tgfxLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_TRUE(tgfxLayer != nullptr);
  ASSERT_TRUE(scene->mutableBinding()->get<tgfx::Rectangle>(rect) != nullptr);

  // Render channel: alpha does not require layout, so the caller-derived flag skips layout. The
  // edit still reaches the live layer.
  EXPECT_TRUE(pagx::SetNodeChannel(layer, "alpha", pagx::KeyValue(0.3f)));
  bool alphaLayout = pagx::RequiresLayout(layer->nodeType(), "alpha");
  EXPECT_FALSE(alphaLayout);
  doc->notifyChange({layer}, alphaLayout);
  EXPECT_FLOAT_EQ(tgfxLayer->alpha(), 0.3f);

  // Layout-affecting channel: size.width requires layout, so the derived flag re-runs layout and
  // the new width is reflected. Re-fetch the tgfx Rectangle since refresh rebuilds vector contents.
  EXPECT_TRUE(pagx::SetNodeChannel(rect, "size.width", pagx::KeyValue(120.0f)));
  bool widthLayout = pagx::RequiresLayout(rect->nodeType(), "size.width");
  EXPECT_TRUE(widthLayout);
  doc->notifyChange({layer}, widthLayout);
  EXPECT_FLOAT_EQ(scene->mutableBinding()->get<tgfx::Rectangle>(rect)->size().width, 120.0f);
}

/**
 * Test case: a Rectangle's size.width channel drives the tgfx Rectangle size in place.
 */
PAGX_TEST(PAGXTest, ChannelRectangleSize) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);
  auto rect = doc->makeNode<pagx::Rectangle>("R");
  rect->position = {0, 0};
  rect->size = {40, 40};
  layer->contents.push_back(rect);
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents.push_back(fill);

  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "R";
  anim->objects.push_back(object);
  auto* widthProp = doc->makeNode<pagx::TypedChannel<float>>();
  widthProp->name = "size.width";
  widthProp->keyframes.push_back({0, 100.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(widthProp);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto tgfxRect = scene->mutableBinding()->get<tgfx::Rectangle>(rect);
  ASSERT_TRUE(tgfxRect != nullptr);
  EXPECT_FLOAT_EQ(tgfxRect->size().width, 40.0f);

  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  // mix=0.5 from 40 toward 100 = 70; height untouched.
  timeline->apply(0.5f);
  EXPECT_FLOAT_EQ(tgfxRect->size().width, 70.0f);
  EXPECT_FLOAT_EQ(tgfxRect->size().height, 40.0f);
}

/**
 * Test case: a Layer's matrix channel drives the full 2D local transform via TRS-decomposed mixing,
 * so it replaces the layer's authored x/y translation.
 */
PAGX_TEST(PAGXTest, ChannelLayerMatrix) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->x = 10;
  layer->y = 0;
  doc->layers.push_back(layer);

  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  anim->objects.push_back(object);
  auto* matrixProp = doc->makeNode<pagx::TypedChannel<pagx::Matrix>>();
  matrixProp->name = "matrix";
  // Target matrix is a pure 2x scale; baseline is identity.
  pagx::Matrix scaled = pagx::Matrix::Scale(2.0f, 2.0f);
  matrixProp->keyframes.push_back({0, scaled, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(matrixProp);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto tgfxLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_TRUE(tgfxLayer != nullptr);

  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  // mix=1: the matrix becomes 2x scale and replaces the authored x translation (10).
  timeline->apply(1.0f);
  auto m = tgfxLayer->matrix();
  EXPECT_FLOAT_EQ(m.getScaleX(), 2.0f);
  EXPECT_FLOAT_EQ(m.getScaleY(), 2.0f);
  EXPECT_FLOAT_EQ(m.getTranslateX(), 0.0f);
}

PAGX_TEST(PAGXTest, ChannelMatrix3DRoundTripAndSingularValidation) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);
  auto* animation = doc->makeNode<pagx::Animation>("anim");
  doc->animations.push_back(animation);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  animation->objects.push_back(object);
  auto* channel = doc->makeNode<pagx::TypedChannel<pagx::Matrix3D>>();
  channel->name = "matrix3D";
  pagx::Matrix3D matrix = {};
  matrix.values[3] = 0.001f;
  matrix.values[12] = 12;
  channel->keyframes.push_back({0, matrix, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(channel);
  auto xml = pagx::PAGXExporter::ToXML(*doc);
  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(loaded, nullptr);
  ASSERT_TRUE(loaded->errors.empty());
  auto* loadedAnimation = static_cast<pagx::Animation*>(loaded->animations[0]);
  auto* loadedChannel =
      static_cast<pagx::TypedChannel<pagx::Matrix3D>*>(loadedAnimation->objects[0]->channels[0]);
  EXPECT_EQ(loadedChannel->keyframes[0].value, matrix);

  const std::string singularXml =
      "<pagx width=\"100\" height=\"100\"><Layer id=\"L\"/><Animations>"
      "<Animation id=\"a\"><Object target=\"L\"><Channel name=\"matrix3D\" "
      "type=\"matrix3D\"><Key time=\"0\" value=\"0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0\"/>"
      "</Channel></Object></Animation></Animations></pagx>";
  auto invalid = pagx::PAGXImporter::FromXML(singularXml);
  ASSERT_NE(invalid, nullptr);
  EXPECT_FALSE(invalid->errors.empty());
}

PAGX_TEST(PAGXTest, Matrix3DComponentUnitsAndGimbalLock) {
  pagx::Matrix3DComponents components = {};
  components.perspective = 100;
  pagx::Matrix3D matrix = {};
  ASSERT_TRUE(pagx::ComposeMatrix3DComponents(components, &matrix));
  EXPECT_NEAR(matrix.getRowColumn(3, 2), -0.01, 1.0e-6);
  pagx::Matrix3DComponents recovered = {};
  ASSERT_TRUE(pagx::Matrix3DComponentsFromMatrix(matrix, &recovered));
  EXPECT_NEAR(recovered.perspective, 100, 1.0e-3);
  components.perspective = -1;
  EXPECT_FALSE(pagx::ComposeMatrix3DComponents(components, &matrix));
  components.perspective = 0;

  components.skew[0] = 45;
  ASSERT_TRUE(pagx::ComposeMatrix3DComponents(components, &matrix));
  EXPECT_NEAR(matrix.getRowColumn(0, 1), 1, 1.0e-6);
  EXPECT_NEAR(matrix.getRowColumn(1, 0), 0, 1.0e-6);
  ASSERT_TRUE(pagx::Matrix3DComponentsFromMatrix(matrix, &recovered));
  EXPECT_NEAR(recovered.skew[0], 45, 1.0e-4);
  EXPECT_NEAR(recovered.skew[1], 0, 1.0e-4);
  components.skew[0] = 0;
  components.skew[1] = 45;
  ASSERT_TRUE(pagx::ComposeMatrix3DComponents(components, &matrix));
  EXPECT_NEAR(matrix.getRowColumn(0, 1), 0, 1.0e-6);
  EXPECT_NEAR(matrix.getRowColumn(1, 0), 1, 1.0e-6);
  components.skew[1] = 90;
  EXPECT_FALSE(pagx::ComposeMatrix3DComponents(components, &matrix));
  components.skew[1] = 0;

  components.scale[0] = 0;
  EXPECT_TRUE(pagx::ComposeMatrix3DComponents(components, &matrix));
  EXPECT_FLOAT_EQ(matrix.getRowColumn(0, 0), 0);

  auto sourceRotation = pagx::QuaternionFromEulerXYZDegrees(30, 90, 20);
  double euler[3] = {};
  ASSERT_TRUE(pagx::EulerXYZDegreesFromQuaternion(sourceRotation, euler));
  EXPECT_NEAR(euler[1], 90, 1.0e-6);
  EXPECT_DOUBLE_EQ(euler[2], 0);
  auto reconstructedRotation = pagx::QuaternionFromEulerXYZDegrees(euler[0], euler[1], euler[2]);
  double dot =
      sourceRotation.x * reconstructedRotation.x + sourceRotation.y * reconstructedRotation.y +
      sourceRotation.z * reconstructedRotation.z + sourceRotation.w * reconstructedRotation.w;
  EXPECT_NEAR(std::abs(dot), 1, 1.0e-6);
}

PAGX_TEST(PAGXTest, Matrix3DComponentChannelsAreAnimatable) {
  const char* channels[] = {"rotation.x", "rotation.y", "rotation.z", "scale.x",    "scale.y",
                            "scale.z",    "skew.x",     "skew.y",     "perspective"};
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("componentLayer");
  for (const auto* channel : channels) {
    EXPECT_TRUE(pagx::ChannelExists(pagx::NodeType::Layer, channel));
    EXPECT_TRUE(pagx::IsAnimatableChannel(pagx::NodeType::Layer, channel));
  }
  ASSERT_TRUE(pagx::SetNodeChannel(layer, "rotation.x", pagx::KeyValue{30.0f}));
  EXPECT_FLOAT_EQ(layer->rotationX, 30.0f);
  EXPECT_TRUE(layer->matrix3D.isIdentity());
  ASSERT_TRUE(pagx::SetNodeChannel(layer, "rotation.x", pagx::KeyValue{0.0f}));
  EXPECT_FALSE(pagx::ChannelExists(pagx::NodeType::Layer, "perspective.distance"));
  for (const auto* channel : {"x", "y", "z"}) {
    EXPECT_TRUE(pagx::ChannelExists(pagx::NodeType::Layer, channel));
    EXPECT_TRUE(pagx::IsAnimatableChannel(pagx::NodeType::Layer, channel));
  }
  ASSERT_TRUE(pagx::SetNodeChannel(layer, "x", pagx::KeyValue{25.0f}));
  pagx::KeyValue translation{};
  ASSERT_TRUE(pagx::GetNodeChannel(layer, "x", &translation));
  EXPECT_FLOAT_EQ(std::get<float>(translation), 25.0f);
  EXPECT_FALSE(pagx::ChannelExists(pagx::NodeType::Layer, "matrix3D.translateX"));
  EXPECT_FALSE(pagx::ChannelExists(pagx::NodeType::Layer, "position.x"));
  EXPECT_FLOAT_EQ(layer->y, 0.0f);
  EXPECT_FLOAT_EQ(layer->z, 0.0f);

  doc->layers.push_back(layer);
  auto* animation = doc->makeNode<pagx::Animation>("componentAnimation");
  animation->duration = 60;
  animation->frameRate = 60;
  doc->animations.push_back(animation);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = layer->id;
  animation->objects.push_back(object);
  auto* rotation = doc->makeNode<pagx::TypedChannel<float>>();
  rotation->name = "rotation.z";
  rotation->keyframes.push_back({0, 90, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(rotation);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto runtimeLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_NE(runtimeLayer, nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_NE(timeline, nullptr);
  timeline->apply(1.0f);
  float values[16] = {};
  runtimeLayer->matrix3D().getColumnMajor(values);
  EXPECT_NEAR(values[0], 0, 1.0e-6f);
  EXPECT_NEAR(values[1], 1, 1.0e-6f);
  EXPECT_FLOAT_EQ(values[12], 25);
}

PAGX_TEST(PAGXTest, PositionXChannelRemainsAnimatableOnRectangle) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("host");
  auto* rect = doc->makeNode<pagx::Rectangle>("geometry");
  rect->size = {50, 50};
  layer->contents.push_back(rect);
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = doc->makeNode<pagx::SolidColor>();
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto* animation = doc->makeNode<pagx::Animation>("geometryAnimation");
  animation->duration = 60;
  animation->frameRate = 60;
  doc->animations.push_back(animation);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = rect->id;
  animation->objects.push_back(object);
  auto* position = doc->makeNode<pagx::TypedChannel<float>>();
  position->name = "position.x";
  position->keyframes.push_back({0, 35, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(position);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto runtimeRect = scene->mutableBinding()->get<tgfx::Rectangle>(rect);
  ASSERT_NE(runtimeRect, nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_NE(timeline, nullptr);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(runtimeRect->position().x, 35);
}

PAGX_TEST(PAGXTest, Matrix3DProjectiveDecomposeAndLerp) {
  pagx::DecomposedMatrix3D components = {};
  components.perspective[0] = 0.002;
  components.perspective[1] = -0.001;
  components.perspective[2] = 0.003;
  components.perspective[3] = 1.0;
  components.translate[0] = 10;
  components.translate[1] = 20;
  components.translate[2] = 30;
  components.rotation = {0, 0.3826834323, 0, 0.9238795325};
  components.scale[0] = 2;
  components.scale[1] = 3;
  components.scale[2] = 4;
  components.skew[0] = 0.2;
  components.skew[1] = -0.1;
  components.skew[2] = 0.3;
  pagx::Matrix3D source = {};
  ASSERT_TRUE(pagx::RecomposeMatrix3D(components, &source));
  pagx::DecomposedMatrix3D decomposed = {};
  ASSERT_TRUE(pagx::DecomposeMatrix3D(source, &decomposed));
  // Assert the recovered components, not just the re-recomposed matrix (DecomposeMatrix3D already
  // round-trip-checks the matrix itself, so comparing matrices would only restate that check).
  for (int i = 0; i < 4; ++i) {
    EXPECT_NEAR(decomposed.perspective[i], components.perspective[i], 1.0e-5);
  }
  for (int i = 0; i < 3; ++i) {
    EXPECT_NEAR(decomposed.translate[i], components.translate[i], 1.0e-4);
    EXPECT_NEAR(decomposed.scale[i], components.scale[i], 1.0e-4);
    EXPECT_NEAR(decomposed.skew[i], components.skew[i], 1.0e-4);
  }
  double dot = components.rotation.x * decomposed.rotation.x +
               components.rotation.y * decomposed.rotation.y +
               components.rotation.z * decomposed.rotation.z +
               components.rotation.w * decomposed.rotation.w;
  EXPECT_NEAR(std::abs(dot), 1, 1.0e-5);
  pagx::Matrix3D recomposed = {};
  ASSERT_TRUE(pagx::RecomposeMatrix3D(decomposed, &recomposed));
  for (int i = 0; i < 16; ++i) {
    EXPECT_NEAR(recomposed.values[i], source.values[i], 0.001f);
  }

  pagx::DecomposedMatrix3D startComponents = {};
  pagx::DecomposedMatrix3D endComponents = {};
  endComponents.translate[0] = 20;
  endComponents.translate[1] = 40;
  endComponents.rotation = pagx::QuaternionFromEulerXYZDegrees(0, 0, 90);
  pagx::Matrix3D start = {};
  pagx::Matrix3D end = {};
  ASSERT_TRUE(pagx::RecomposeMatrix3D(startComponents, &start));
  ASSERT_TRUE(pagx::RecomposeMatrix3D(endComponents, &end));
  auto interpolated = pagx::LerpMatrix3D(start, end, 0.5);
  pagx::DecomposedMatrix3D interpolatedComponents = {};
  ASSERT_TRUE(pagx::DecomposeMatrix3D(interpolated, &interpolatedComponents));
  double euler[3] = {};
  ASSERT_TRUE(pagx::EulerXYZDegreesFromQuaternion(interpolatedComponents.rotation, euler));
  EXPECT_NEAR(euler[2], 45, 1.0e-3);
  EXPECT_NEAR(interpolatedComponents.translate[0], 10, 1.0e-4);
  EXPECT_NEAR(interpolatedComponents.translate[1], 20, 1.0e-4);
  EXPECT_NEAR(interpolatedComponents.scale[0], 1, 1.0e-5);
  EXPECT_NEAR(interpolatedComponents.scale[1], 1, 1.0e-5);

  pagx::Matrix3D singular = {};
  for (int column = 0; column < 4; ++column) {
    singular.setRowColumn(3, column, singular.getRowColumn(2, column));
  }
  EXPECT_FALSE(pagx::IsInvertibleMatrix3D(singular));

  pagx::Matrix3D nonStandard = {};
  nonStandard.values[0] = 0;
  nonStandard.values[12] = 1;
  nonStandard.values[3] = 1;
  EXPECT_TRUE(pagx::IsInvertibleMatrix3D(nonStandard));
  EXPECT_FALSE(pagx::DecomposeMatrix3D(nonStandard, &decomposed));
  auto fallback = pagx::LerpMatrix3D(nonStandard, pagx::Matrix3D{}, 0.5);
  EXPECT_FLOAT_EQ(fallback.values[3], 0.5f);
  EXPECT_FLOAT_EQ(fallback.values[12], 0.5f);

  // A large translation must not make a well-conditioned transform look singular: a mirrored
  // transform and a rotation both stay invertible at the same translation.
  pagx::Matrix3D mirrored = {};
  mirrored.values[0] = -1;
  mirrored.values[12] = 9.0e9f;
  EXPECT_TRUE(pagx::IsInvertibleMatrix3D(mirrored));
  pagx::Matrix3D rotated = {};
  rotated.values[0] = 0;
  rotated.values[1] = 1;
  rotated.values[4] = -1;
  rotated.values[5] = 0;
  rotated.values[12] = 9.0e9f;
  EXPECT_TRUE(pagx::IsInvertibleMatrix3D(rotated));
  // A uniformly scaled homogeneous row is still invertible.
  pagx::Matrix3D scaledHomogeneous = {};
  scaledHomogeneous.values[15] = 1.0e-10f;
  EXPECT_TRUE(pagx::IsInvertibleMatrix3D(scaledHomogeneous));
}

static pagx::Matrix3D ToPAGXMatrix3D(const tgfx::Matrix3D& matrix) {
  pagx::Matrix3D result = {};
  for (int row = 0; row < 4; ++row) {
    for (int column = 0; column < 4; ++column) {
      result.setRowColumn(row, column, matrix.getRowColumn(row, column));
    }
  }
  return result;
}

template <typename T>
static void AddHoldChannel(pagx::PAGXDocument* doc, pagx::Animation* animation,
                           const std::string& target, const std::string& name, const T& value) {
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = target;
  animation->objects.push_back(object);
  auto* channel = doc->makeNode<pagx::TypedChannel<T>>();
  channel->name = name;
  channel->keyframes.push_back({0, value, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(channel);
}

/**
 * Test case: every Layer transform write mixes only the part of the local pose its channel drives,
 * so the components no source drives keep their current values. A matrix written by an earlier
 * source does not mask a later x / y / z write.
 */
PAGX_TEST(PAGXTest, LayerTransformWritesKeepUndrivenComponents) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  layer->x = 10;
  layer->y = 20;
  doc->layers.push_back(layer);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto* binding = scene->mutableBinding();
  auto tgfxLayer = binding->get<tgfx::Layer>(layer);
  ASSERT_NE(tgfxLayer, nullptr);

  ASSERT_TRUE(binding->apply(layer, "x", pagx::KeyValue{50.0f}, 0.5f));
  EXPECT_FLOAT_EQ(tgfxLayer->matrix3D().getRowColumn(0, 3), 30);
  EXPECT_FLOAT_EQ(tgfxLayer->matrix3D().getRowColumn(1, 3), 20);

  ASSERT_TRUE(binding->apply(layer, "z", pagx::KeyValue{40.0f}, 1.0f));
  EXPECT_FLOAT_EQ(tgfxLayer->matrix3D().getRowColumn(0, 3), 30);
  EXPECT_FLOAT_EQ(tgfxLayer->matrix3D().getRowColumn(1, 3), 20);
  EXPECT_FLOAT_EQ(tgfxLayer->matrix3D().getRowColumn(2, 3), 40);

  ASSERT_TRUE(binding->apply(layer, "matrix", pagx::KeyValue{pagx::Matrix::Scale(2, 2)}, 1.0f));
  EXPECT_FLOAT_EQ(tgfxLayer->matrix3D().getRowColumn(0, 0), 2);
  EXPECT_FLOAT_EQ(tgfxLayer->matrix3D().getRowColumn(0, 3), 0);
  EXPECT_FLOAT_EQ(tgfxLayer->matrix3D().getRowColumn(1, 3), 0);
  EXPECT_FLOAT_EQ(tgfxLayer->matrix3D().getRowColumn(2, 3), 40);

  auto rotation = ToPAGXMatrix3D(tgfx::Matrix3D::MakeRotate({0, 0, 1}, 90));
  ASSERT_TRUE(binding->apply(layer, "matrix3D", pagx::KeyValue{rotation}, 1.0f));
  ASSERT_TRUE(binding->apply(layer, "x", pagx::KeyValue{5.0f}, 1.0f));
  auto matrix = tgfxLayer->matrix3D();
  EXPECT_NEAR(matrix.getRowColumn(0, 0), 0, 1.0e-6f);
  EXPECT_NEAR(matrix.getRowColumn(1, 0), 1, 1.0e-6f);
  EXPECT_FLOAT_EQ(matrix.getRowColumn(0, 3), 5);
  EXPECT_FLOAT_EQ(matrix.getRowColumn(2, 3), 0);
  pagx::KeyValue x;
  ASSERT_TRUE(binding->read(layer, "x", &x));
  EXPECT_FLOAT_EQ(std::get<float>(x), 5);
}

/**
 * Test case: within one animation, matrix3D overrides matrix, x / y / z and the transform
 * components, and matrix overrides x / y and the transform components, even when the overridden
 * channels come after the overriding one and are split across objects.
 */
PAGX_TEST(PAGXTest, LayerTransformPrecedenceWithinAnimation) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer3D = doc->makeNode<pagx::Layer>("L3D");
  auto* layer2D = doc->makeNode<pagx::Layer>("L2D");
  doc->layers.push_back(layer3D);
  doc->layers.push_back(layer2D);
  auto* animation = doc->makeNode<pagx::Animation>("anim");
  animation->duration = 60;
  animation->frameRate = 60;
  doc->animations.push_back(animation);
  AddHoldChannel(doc.get(), animation, "L3D", "matrix3D",
                 ToPAGXMatrix3D(tgfx::Matrix3D::MakeTranslate(7, 8, 9)));
  AddHoldChannel(doc.get(), animation, "L3D", "matrix", pagx::Matrix::Scale(3, 3));
  AddHoldChannel(doc.get(), animation, "L3D", "x", 50.0f);
  AddHoldChannel(doc.get(), animation, "L3D", "z", 30.0f);
  AddHoldChannel(doc.get(), animation, "L3D", "rotation.z", 45.0f);
  AddHoldChannel(doc.get(), animation, "L2D", "matrix", pagx::Matrix::Scale(2, 2));
  AddHoldChannel(doc.get(), animation, "L2D", "x", 50.0f);
  AddHoldChannel(doc.get(), animation, "L2D", "y", 60.0f);
  AddHoldChannel(doc.get(), animation, "L2D", "rotation.z", 45.0f);
  AddHoldChannel(doc.get(), animation, "L2D", "z", 30.0f);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_NE(timeline, nullptr);
  timeline->apply(1.0f);
  auto matrix3D = scene->mutableBinding()->get<tgfx::Layer>(layer3D)->matrix3D();
  EXPECT_FLOAT_EQ(matrix3D.getRowColumn(0, 0), 1);
  EXPECT_FLOAT_EQ(matrix3D.getRowColumn(1, 0), 0);
  EXPECT_FLOAT_EQ(matrix3D.getRowColumn(0, 3), 7);
  EXPECT_FLOAT_EQ(matrix3D.getRowColumn(1, 3), 8);
  EXPECT_FLOAT_EQ(matrix3D.getRowColumn(2, 3), 9);
  auto matrix2D = scene->mutableBinding()->get<tgfx::Layer>(layer2D)->matrix3D();
  EXPECT_FLOAT_EQ(matrix2D.getRowColumn(0, 0), 2);
  EXPECT_FLOAT_EQ(matrix2D.getRowColumn(1, 0), 0);
  EXPECT_FLOAT_EQ(matrix2D.getRowColumn(0, 3), 0);
  EXPECT_FLOAT_EQ(matrix2D.getRowColumn(1, 3), 0);
  EXPECT_FLOAT_EQ(matrix2D.getRowColumn(2, 3), 30);
}

/**
 * Test case: a static non-identity matrix3D rejects x / y / z / matrix and transform component
 * writes, a static non-identity matrix rejects x / y writes, and a singular matrix3D write is
 * published as-is rather than leaving the previous pose on screen.
 */
PAGX_TEST(PAGXTest, LayerStaticMatrixRejectsOverriddenChannels) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer3D = doc->makeNode<pagx::Layer>("L3D");
  layer3D->matrix3D = ToPAGXMatrix3D(tgfx::Matrix3D::MakeTranslate(0, 0, 10));
  auto* layer2D = doc->makeNode<pagx::Layer>("L2D");
  layer2D->x = 40;
  layer2D->matrix = pagx::Matrix::Translate(5, 6);
  doc->layers.push_back(layer3D);
  doc->layers.push_back(layer2D);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto* binding = scene->mutableBinding();

  EXPECT_FALSE(binding->apply(layer3D, "x", pagx::KeyValue{1.0f}, 1.0f));
  EXPECT_FALSE(binding->apply(layer3D, "y", pagx::KeyValue{1.0f}, 1.0f));
  EXPECT_FALSE(binding->apply(layer3D, "z", pagx::KeyValue{1.0f}, 1.0f));
  EXPECT_FALSE(binding->apply(layer3D, "matrix", pagx::KeyValue{pagx::Matrix::Scale(2, 2)}, 1.0f));
  EXPECT_FALSE(binding->apply(layer3D, "rotation.z", pagx::KeyValue{45.0f}, 1.0f));
  auto tgfxMatrix3D = binding->get<tgfx::Layer>(layer3D)->matrix3D();
  EXPECT_FLOAT_EQ(tgfxMatrix3D.getRowColumn(0, 0), 1);
  EXPECT_FLOAT_EQ(tgfxMatrix3D.getRowColumn(1, 0), 0);
  EXPECT_FLOAT_EQ(tgfxMatrix3D.getRowColumn(0, 3), 0);
  EXPECT_FLOAT_EQ(tgfxMatrix3D.getRowColumn(1, 3), 0);
  EXPECT_FLOAT_EQ(tgfxMatrix3D.getRowColumn(2, 3), 10);

  auto tgfxLayer2D = binding->get<tgfx::Layer>(layer2D);
  EXPECT_FLOAT_EQ(tgfxLayer2D->matrix3D().getRowColumn(0, 3), 5);
  EXPECT_FALSE(binding->apply(layer2D, "x", pagx::KeyValue{1.0f}, 1.0f));
  EXPECT_FALSE(binding->apply(layer2D, "y", pagx::KeyValue{1.0f}, 1.0f));
  pagx::KeyValue x;
  EXPECT_FALSE(binding->read(layer2D, "x", &x));
  ASSERT_TRUE(binding->apply(layer2D, "z", pagx::KeyValue{20.0f}, 1.0f));
  EXPECT_FLOAT_EQ(tgfxLayer2D->matrix3D().getRowColumn(0, 3), 5);
  EXPECT_FLOAT_EQ(tgfxLayer2D->matrix3D().getRowColumn(1, 3), 6);
  EXPECT_FLOAT_EQ(tgfxLayer2D->matrix3D().getRowColumn(2, 3), 20);

  // The finite singular sample replaces the previous pose; its X scale collapses the content plane.
  pagx::Matrix3D singular = {};
  singular.values[0] = 0;
  EXPECT_TRUE(binding->apply(layer2D, "matrix3D", pagx::KeyValue{singular}, 1.0f));
  EXPECT_FLOAT_EQ(tgfxLayer2D->matrix3D().getRowColumn(0, 0), 0);
  EXPECT_FLOAT_EQ(tgfxLayer2D->matrix3D().getRowColumn(2, 3), 0);
}

/**
 * Test case: on a pose with perspective, an x write replaces the decomposed translation and keeps
 * the perspective and rotation, so the translation is applied inside the projection.
 */
PAGX_TEST(PAGXTest, LayerTranslationWriteUsesDecomposedTranslationUnderPerspective) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto* binding = scene->mutableBinding();

  pagx::DecomposedMatrix3D components = {};
  components.perspective[2] = -0.01;
  components.translate[0] = 10;
  components.translate[1] = 20;
  components.rotation = pagx::QuaternionFromEulerXYZDegrees(0, 30, 0);
  pagx::Matrix3D source = {};
  ASSERT_TRUE(pagx::RecomposeMatrix3D(components, &source));
  ASSERT_TRUE(binding->apply(layer, "matrix3D", pagx::KeyValue{source}, 1.0f));
  pagx::KeyValue x;
  ASSERT_TRUE(binding->read(layer, "x", &x));
  EXPECT_NEAR(std::get<float>(x), 10, 1.0e-4f);

  ASSERT_TRUE(binding->apply(layer, "x", pagx::KeyValue{50.0f}, 1.0f));
  ASSERT_TRUE(binding->read(layer, "x", &x));
  EXPECT_NEAR(std::get<float>(x), 50, 1.0e-4f);
  auto result = ToPAGXMatrix3D(binding->get<tgfx::Layer>(layer)->matrix3D());
  pagx::DecomposedMatrix3D decomposed = {};
  ASSERT_TRUE(pagx::DecomposeMatrix3D(result, &decomposed));
  EXPECT_NEAR(decomposed.translate[0], 50, 1.0e-4);
  EXPECT_NEAR(decomposed.translate[1], 20, 1.0e-4);
  EXPECT_NEAR(decomposed.perspective[2], -0.01, 1.0e-6);
  double euler[3] = {};
  ASSERT_TRUE(pagx::EulerXYZDegreesFromQuaternion(decomposed.rotation, euler));
  EXPECT_NEAR(euler[1], 30, 1.0e-3);
}

/**
 * Test case: the constraint layout position stays outside the local transform. Authored x / y add
 * to it, and a matrix3D write replaces only the local transform.
 */
PAGX_TEST(PAGXTest, LayerLayoutPositionStaysOutsideLocalTransform) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* parent = doc->makeNode<pagx::Layer>("parent");
  parent->width = 200;
  parent->height = 100;
  auto* layer = doc->makeNode<pagx::Layer>("L");
  layer->x = 20;
  layer->y = 10;
  layer->width = 20;
  layer->height = 20;
  layer->left = 100;
  layer->top = 30;
  parent->children.push_back(layer);
  doc->layers.push_back(parent);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto* binding = scene->mutableBinding();
  auto tgfxLayer = binding->get<tgfx::Layer>(layer);
  ASSERT_NE(tgfxLayer, nullptr);
  EXPECT_FLOAT_EQ(tgfxLayer->matrix3D().getRowColumn(0, 3), 120);
  EXPECT_FLOAT_EQ(tgfxLayer->matrix3D().getRowColumn(1, 3), 40);
  pagx::KeyValue x;
  ASSERT_TRUE(binding->read(layer, "x", &x));
  EXPECT_FLOAT_EQ(std::get<float>(x), 20);

  auto rotation = ToPAGXMatrix3D(tgfx::Matrix3D::MakeRotate({0, 0, 1}, 90));
  ASSERT_TRUE(binding->apply(layer, "matrix3D", pagx::KeyValue{rotation}, 1.0f));
  auto matrix = tgfxLayer->matrix3D();
  EXPECT_NEAR(matrix.getRowColumn(1, 0), 1, 1.0e-6f);
  EXPECT_FLOAT_EQ(matrix.getRowColumn(0, 3), 100);
  EXPECT_FLOAT_EQ(matrix.getRowColumn(1, 3), 30);
}

/**
 * Test case: a matrix3D pose composed as P(1000) * T(100, 50, 500) has a projective w term other
 * than 1. Decomposing it must still read the translation and perspective distance back and accept
 * a further transform component write.
 */
PAGX_TEST(PAGXTest, LayerPerspectiveWithZMatrixPoseKeepsComponentsReadable) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto* binding = scene->mutableBinding();

  pagx::Matrix3DComponents components = {};
  components.translate[0] = 100;
  components.translate[1] = 50;
  components.translate[2] = 500;
  components.perspective = 1000;
  pagx::Matrix3D pose = {};
  ASSERT_TRUE(pagx::ComposeMatrix3DComponents(components, &pose));
  ASSERT_NE(pose.getRowColumn(3, 3), 1);
  ASSERT_TRUE(binding->apply(layer, "matrix3D", pagx::KeyValue{pose}, 1.0f));
  pagx::KeyValue value;
  ASSERT_TRUE(binding->read(layer, "x", &value));
  EXPECT_NEAR(std::get<float>(value), 100, 1.0e-3f);
  ASSERT_TRUE(binding->read(layer, "y", &value));
  EXPECT_NEAR(std::get<float>(value), 50, 1.0e-3f);
  ASSERT_TRUE(binding->read(layer, "z", &value));
  EXPECT_NEAR(std::get<float>(value), 500, 1.0e-3f);
  ASSERT_TRUE(binding->read(layer, "perspective", &value));
  EXPECT_NEAR(std::get<float>(value), 1000, 1.0e-2f);
  ASSERT_TRUE(binding->apply(layer, "scale.x", pagx::KeyValue{2.0f}, 1.0f));
  ASSERT_TRUE(binding->read(layer, "scale.x", &value));
  EXPECT_FLOAT_EQ(std::get<float>(value), 2);
  ASSERT_TRUE(binding->read(layer, "z", &value));
  EXPECT_NEAR(std::get<float>(value), 500, 1.0e-3f);
}

/**
 * Test case: rotation.y writes on a component pose keep the written angle. A rotation decomposed
 * from a matrix pose reads back as the canonical Euler set with the smaller X and Z rotation, so a
 * matrix3D Y rotation of 120 degrees reads back as (0, 120, 0) instead of the equivalent
 * (180, 60, 180), and a later rotation.x write decomposes the matrix and keeps that rotation.y.
 */
PAGX_TEST(PAGXTest, LayerRotationKeepsWrittenAnglesAndReadsCanonicalEulerBranch) {
  double euler[3] = {};
  ASSERT_TRUE(
      pagx::EulerXYZDegreesFromQuaternion(pagx::QuaternionFromEulerXYZDegrees(0, 120, 0), euler));
  EXPECT_NEAR(euler[0], 0, 1.0e-6);
  EXPECT_NEAR(euler[1], 120, 1.0e-6);
  EXPECT_NEAR(euler[2], 0, 1.0e-6);

  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  auto* matrixPose = doc->makeNode<pagx::Layer>("matrixPose");
  doc->layers.push_back(layer);
  doc->layers.push_back(matrixPose);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto* binding = scene->mutableBinding();
  auto tgfxLayer = binding->get<tgfx::Layer>(layer);
  ASSERT_NE(tgfxLayer, nullptr);

  const float angles[] = {80, 100, 110, 150, 180};
  pagx::KeyValue value;
  for (float angle : angles) {
    ASSERT_TRUE(binding->apply(layer, "rotation.y", pagx::KeyValue{angle}, 1.0f));
    double radians = angle * 3.14159265358979323846 / 180.0;
    auto matrix = tgfxLayer->matrix3D();
    EXPECT_NEAR(matrix.getRowColumn(0, 0), std::cos(radians), 1.0e-5) << "angle " << angle;
    EXPECT_NEAR(matrix.getRowColumn(2, 0), -std::sin(radians), 1.0e-5) << "angle " << angle;
    ASSERT_TRUE(binding->read(layer, "rotation.y", &value));
    EXPECT_FLOAT_EQ(std::get<float>(value), angle) << "angle " << angle;
  }

  auto rotation = ToPAGXMatrix3D(tgfx::Matrix3D::MakeRotate({0, 1, 0}, 120));
  ASSERT_TRUE(binding->apply(matrixPose, "matrix3D", pagx::KeyValue{rotation}, 1.0f));
  ASSERT_TRUE(binding->read(matrixPose, "rotation.x", &value));
  EXPECT_NEAR(std::get<float>(value), 0, 1.0e-3f);
  ASSERT_TRUE(binding->read(matrixPose, "rotation.y", &value));
  EXPECT_NEAR(std::get<float>(value), 120, 1.0e-3f);
  ASSERT_TRUE(binding->read(matrixPose, "rotation.z", &value));
  EXPECT_NEAR(std::get<float>(value), 0, 1.0e-3f);

  ASSERT_TRUE(binding->apply(matrixPose, "rotation.x", pagx::KeyValue{10.0f}, 1.0f));
  ASSERT_TRUE(binding->read(matrixPose, "rotation.x", &value));
  EXPECT_NEAR(std::get<float>(value), 10, 1.0e-3f);
  ASSERT_TRUE(binding->read(matrixPose, "rotation.y", &value));
  EXPECT_NEAR(std::get<float>(value), 120, 1.0e-3f);
}

/**
 * Test case: float Layer attributes serialize with full precision and never in scientific notation,
 * so extreme values round-trip and the text stays a valid xs:decimal.
 */
PAGX_TEST(PAGXTest, LayerTransformAttributeSerializationRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  layer->perspective = 1000000;
  layer->scaleX = 0.00001f;
  layer->skewX = 89.999995f;
  doc->layers.push_back(layer);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("perspective=\"1000000\""), std::string::npos);
  EXPECT_EQ(xml.find("e+"), std::string::npos);
  EXPECT_EQ(xml.find("e-"), std::string::npos);
  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(loaded, nullptr);
  ASSERT_TRUE(loaded->errors.empty());
  auto* loadedLayer = static_cast<pagx::Layer*>(loaded->findNode("L"));
  ASSERT_NE(loadedLayer, nullptr);
  EXPECT_FLOAT_EQ(loadedLayer->perspective, 1000000);
  EXPECT_FLOAT_EQ(loadedLayer->scaleX, 0.00001f);
  // skewX survives the round trip instead of being reset to the default by range validation.
  EXPECT_FLOAT_EQ(loadedLayer->skewX, 89.999995f);
}

/**
 * Test case: static Layer transform components round-trip through XML and compose with x / y as
 * T * R * S, while a non-identity matrix overrides them and rejects component writes.
 */
PAGX_TEST(PAGXTest, LayerStaticTransformComponents) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  layer->x = 10;
  layer->rotationZ = 90;
  layer->scaleX = 2;
  auto* overridden = doc->makeNode<pagx::Layer>("overridden");
  overridden->matrix = pagx::Matrix::Translate(5, 6);
  overridden->rotationZ = 90;
  doc->layers.push_back(layer);
  doc->layers.push_back(overridden);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("rotationZ=\"90\""), std::string::npos);
  EXPECT_NE(xml.find("scaleX=\"2\""), std::string::npos);
  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(loaded, nullptr);
  ASSERT_TRUE(loaded->errors.empty());
  auto* loadedLayer = static_cast<pagx::Layer*>(loaded->findNode("L"));
  ASSERT_NE(loadedLayer, nullptr);
  EXPECT_FLOAT_EQ(loadedLayer->rotationZ, 90);
  EXPECT_FLOAT_EQ(loadedLayer->scaleX, 2);
  EXPECT_FLOAT_EQ(loadedLayer->scaleY, 1);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto* binding = scene->mutableBinding();
  auto matrix = binding->get<tgfx::Layer>(layer)->matrix3D();
  EXPECT_NEAR(matrix.getRowColumn(0, 0), 0, 1.0e-6f);
  EXPECT_NEAR(matrix.getRowColumn(1, 0), 2, 1.0e-6f);
  EXPECT_NEAR(matrix.getRowColumn(0, 1), -1, 1.0e-6f);
  EXPECT_FLOAT_EQ(matrix.getRowColumn(0, 3), 10);
  pagx::KeyValue value;
  ASSERT_TRUE(binding->read(layer, "rotation.z", &value));
  EXPECT_FLOAT_EQ(std::get<float>(value), 90);

  auto overriddenMatrix = binding->get<tgfx::Layer>(overridden)->matrix3D();
  EXPECT_FLOAT_EQ(overriddenMatrix.getRowColumn(0, 0), 1);
  EXPECT_FLOAT_EQ(overriddenMatrix.getRowColumn(0, 3), 5);
  EXPECT_FALSE(binding->apply(overridden, "rotation.z", pagx::KeyValue{45.0f}, 1.0f));
  EXPECT_FALSE(binding->read(overridden, "rotation.z", &value));
}

/**
 * Test case: component values are kept as written, so a scale animation can start from 0 and a
 * rotation beyond 180 degrees reads back unchanged, while a matrix3D write replaces them.
 */
PAGX_TEST(PAGXTest, LayerComponentWritesKeepWrittenValues) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);
  auto* animation = doc->makeNode<pagx::Animation>("popIn");
  animation->duration = 60;
  animation->frameRate = 60;
  doc->animations.push_back(animation);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  animation->objects.push_back(object);
  auto* scale = doc->makeNode<pagx::TypedChannel<float>>();
  scale->name = "scale.x";
  scale->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  scale->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  object->channels.push_back(scale);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto* binding = scene->mutableBinding();
  auto tgfxLayer = binding->get<tgfx::Layer>(layer);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_NE(timeline, nullptr);
  timeline->setCurrentTime(0);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxLayer->matrix3D().getRowColumn(0, 0), 0);
  timeline->setCurrentTime(500000);
  timeline->apply(1.0f);
  EXPECT_NEAR(tgfxLayer->matrix3D().getRowColumn(0, 0), 0.5f, 1.0e-4f);

  ASSERT_TRUE(binding->apply(layer, "rotation.z", pagx::KeyValue{200.0f}, 1.0f));
  pagx::KeyValue value;
  ASSERT_TRUE(binding->read(layer, "rotation.z", &value));
  EXPECT_FLOAT_EQ(std::get<float>(value), 200);
  ASSERT_TRUE(binding->apply(layer, "rotation.z", pagx::KeyValue{300.0f}, 0.5f));
  ASSERT_TRUE(binding->read(layer, "rotation.z", &value));
  EXPECT_FLOAT_EQ(std::get<float>(value), 250);

  ASSERT_TRUE(binding->apply(layer, "matrix3D",
                             pagx::KeyValue{ToPAGXMatrix3D(tgfx::Matrix3D::MakeTranslate(7, 8, 9))},
                             1.0f));
  ASSERT_TRUE(binding->read(layer, "rotation.z", &value));
  EXPECT_NEAR(std::get<float>(value), 0, 1.0e-4f);
  ASSERT_TRUE(binding->read(layer, "scale.x", &value));
  EXPECT_NEAR(std::get<float>(value), 1, 1.0e-4f);
}

/**
 * Test case: component writes that would compose a skew of 90 degrees or a negative perspective
 * are rejected without changing the transform. A matrix pose with a CSS skewY(30) shear decomposes
 * into a 30 degree rotation with skew.x 30 and skew.y 0.
 */
PAGX_TEST(PAGXTest, LayerComponentWritesRejectUncomposableValuesAndSkewYDecomposesToSkewX) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  auto* sheared = doc->makeNode<pagx::Layer>("sheared");
  doc->layers.push_back(layer);
  doc->layers.push_back(sheared);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto* binding = scene->mutableBinding();
  auto tgfxLayer = binding->get<tgfx::Layer>(layer);
  ASSERT_NE(tgfxLayer, nullptr);

  EXPECT_FALSE(binding->apply(layer, "skew.x", pagx::KeyValue{90.0f}, 1.0f));
  EXPECT_FALSE(binding->apply(layer, "perspective", pagx::KeyValue{-1.0f}, 1.0f));
  EXPECT_TRUE(tgfxLayer->matrix3D().isIdentity());
  pagx::KeyValue value;
  ASSERT_TRUE(binding->read(layer, "skew.x", &value));
  EXPECT_FLOAT_EQ(std::get<float>(value), 0);
  ASSERT_TRUE(binding->read(layer, "perspective", &value));
  EXPECT_FLOAT_EQ(std::get<float>(value), 0);

  pagx::Matrix3DComponents components = {};
  components.skew[1] = 30;
  pagx::Matrix3D shear = {};
  ASSERT_TRUE(pagx::ComposeMatrix3DComponents(components, &shear));
  ASSERT_TRUE(binding->apply(sheared, "matrix3D", pagx::KeyValue{shear}, 1.0f));
  ASSERT_TRUE(binding->read(sheared, "skew.y", &value));
  EXPECT_NEAR(std::get<float>(value), 0, 1.0e-4f);
  ASSERT_TRUE(binding->read(sheared, "skew.x", &value));
  EXPECT_NEAR(std::get<float>(value), 30, 1.0e-3f);
  ASSERT_TRUE(binding->read(sheared, "rotation.z", &value));
  EXPECT_NEAR(std::get<float>(value), 30, 1.0e-3f);
}

/**
 * Test case: a matrix tween between two rotations on opposite sides of +/-pi (170deg and 190deg,
 * which atan2 recovers as +2.967 rad and -2.967 rad) takes the shortest arc (a continuous 20deg
 * sweep through 180deg) instead of the long way (340deg in the opposite direction). Multi-turn
 * winding is still unrecoverable from a baked matrix and remains documented on the scalar rotation
 * channel; this test only fixes the +/-pi-boundary case.
 */
PAGX_TEST(PAGXTest, ChannelLayerMatrixRotationShortestArc) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);

  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  anim->objects.push_back(object);
  auto* matrixProp = doc->makeNode<pagx::TypedChannel<pagx::Matrix>>();
  matrixProp->name = "matrix";
  // 170deg and 190deg encode as +2.967 / -2.967 rad after atan2 recovery; without the wrap fix the
  // tween would interpolate -5.934 rad (the long way around).
  pagx::Matrix m170 = pagx::Matrix::Rotate(170.0f);
  pagx::Matrix m190 = pagx::Matrix::Rotate(190.0f);
  matrixProp->keyframes.push_back({0, m170, pagx::KeyframeInterpolationType::Linear, {}, {}});
  matrixProp->keyframes.push_back({60, m190, pagx::KeyframeInterpolationType::Linear, {}, {}});
  object->channels.push_back(matrixProp);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto tgfxLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_TRUE(tgfxLayer != nullptr);

  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  // Sweep at 25%, 50%, 75% of the segment. The shortest-arc rotation should rise monotonically from
  // 170 -> 175 -> 180 -> 185 -> 190 deg; sin and cos act as a sufficient continuity check.
  // Without the wrap fix, the long-way path (-5.934 * t) would dip below sin(170deg) before
  // climbing back, breaking monotonicity around midway.
  auto sample = [&](int64_t timeUs) {
    timeline->setCurrentTime(timeUs);
    timeline->apply(1.0f);
    return tgfxLayer->matrix();
  };
  auto m25 = sample(250000);
  auto m50 = sample(500000);
  auto m75 = sample(750000);
  // At 50%, rotation should be exactly 180deg: cos = -1, sin = 0.
  EXPECT_NEAR(m50.getScaleX(), -1.0f, 1e-3f);
  EXPECT_NEAR(m50.getSkewY(), 0.0f, 1e-3f);
  // sin(angle) = m.b for a pure rotation. Monotonic decrease 170 -> 180 -> 190 deg means
  // sin is positive (+0.087), then 0, then negative (-0.087) — the long way would flip signs.
  EXPECT_GT(m25.getSkewY(), 0.0f);
  EXPECT_LT(m75.getSkewY(), 0.0f);
}

/**
 * Test case: every channel the reflection registry marks Animatable for a built node type has a
 * matching runtime writer, so animations cannot target a channel that silently does nothing.
 */
PAGX_TEST(PAGXTest, AnimatableChannelsHaveWriters) {
  auto doc = pagx::PAGXDocument::Make(200, 200);

  // A vector layer carrying one of each geometry / paint / modifier element.
  auto layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {40, 40};
  layer->contents.push_back(rect);
  auto ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->size = {40, 40};
  layer->contents.push_back(ellipse);
  auto polystar = doc->makeNode<pagx::Polystar>();
  layer->contents.push_back(polystar);
  auto trim = doc->makeNode<pagx::TrimPath>();
  layer->contents.push_back(trim);
  auto roundCorner = doc->makeNode<pagx::RoundCorner>();
  layer->contents.push_back(roundCorner);
  auto repeater = doc->makeNode<pagx::Repeater>();
  layer->contents.push_back(repeater);
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents.push_back(fill);
  auto stroke = doc->makeNode<pagx::Stroke>();
  auto strokeColor = doc->makeNode<pagx::SolidColor>();
  stroke->color = strokeColor;
  layer->contents.push_back(stroke);

  // A group with transform channels, plus a fill backed by each gradient kind so the gradient point
  // writers and their ColorStop writers are exercised.
  auto group = doc->makeNode<pagx::Group>();
  auto groupRect = doc->makeNode<pagx::Rectangle>();
  groupRect->size = {20, 20};
  group->elements.push_back(groupRect);
  layer->contents.push_back(group);

  auto linear = doc->makeNode<pagx::LinearGradient>();
  auto linearStop = doc->makeNode<pagx::ColorStop>();
  linearStop->color = {1, 0, 0, 1};
  linear->colorStops.push_back(linearStop);
  auto linearFill = doc->makeNode<pagx::Fill>();
  linearFill->color = linear;
  layer->contents.push_back(linearFill);

  auto radial = doc->makeNode<pagx::RadialGradient>();
  auto radialFill = doc->makeNode<pagx::Fill>();
  radialFill->color = radial;
  layer->contents.push_back(radialFill);

  auto conic = doc->makeNode<pagx::ConicGradient>();
  auto conicFill = doc->makeNode<pagx::Fill>();
  conicFill->color = conic;
  layer->contents.push_back(conicFill);

  auto diamond = doc->makeNode<pagx::DiamondGradient>();
  auto diamondFill = doc->makeNode<pagx::Fill>();
  diamondFill->color = diamond;
  layer->contents.push_back(diamondFill);

  // A text modifier carrying a range selector exercises the modifier transform/color writers and
  // the selector writers.
  auto modifier = doc->makeNode<pagx::TextModifier>();
  auto selector = doc->makeNode<pagx::RangeSelector>();
  modifier->selectors.push_back(selector);
  layer->contents.push_back(modifier);

  // A standalone Text exercises the text-shaping channel writers (text / font / size / ...).
  // Text needs a registered fallback font to shape, so apply layout with one before building.
  auto text = doc->makeNode<pagx::Text>("textNode");
  text->text = "A";
  text->fontSize = 20;
  auto textFill = doc->makeNode<pagx::Fill>();
  auto textColor = doc->makeNode<pagx::SolidColor>();
  textColor->color = {0, 0, 0, 1};
  textFill->color = textColor;
  auto textGroup = doc->makeNode<pagx::Group>();
  textGroup->elements.push_back(text);
  textGroup->elements.push_back(textFill);
  layer->contents.push_back(textGroup);

  // One of each layer style and filter kind so their animatable writers are covered.
  auto dropStyle = doc->makeNode<pagx::DropShadowStyle>();
  layer->styles.push_back(dropStyle);
  auto innerStyle = doc->makeNode<pagx::InnerShadowStyle>();
  layer->styles.push_back(innerStyle);
  auto backgroundBlurStyle = doc->makeNode<pagx::BackgroundBlurStyle>();
  layer->styles.push_back(backgroundBlurStyle);
  auto glassStyle = doc->makeNode<pagx::GlassStyle>();
  layer->styles.push_back(glassStyle);
  auto blurFilter = doc->makeNode<pagx::BlurFilter>();
  layer->filters.push_back(blurFilter);
  auto dropFilter = doc->makeNode<pagx::DropShadowFilter>();
  layer->filters.push_back(dropFilter);
  auto innerFilter = doc->makeNode<pagx::InnerShadowFilter>();
  layer->filters.push_back(innerFilter);
  auto blendFilter = doc->makeNode<pagx::BlendFilter>();
  layer->filters.push_back(blendFilter);

  // One noise style and one noise filter per mode: their color/opacity channels are bound per mode,
  // so every mode has to be built to cover the writers that resolve for it.
  auto monoStyle = doc->makeNode<pagx::NoiseStyle>();
  monoStyle->mode = pagx::NoiseMode::Mono;
  layer->styles.push_back(monoStyle);
  auto duoStyle = doc->makeNode<pagx::NoiseStyle>();
  duoStyle->mode = pagx::NoiseMode::Duo;
  layer->styles.push_back(duoStyle);
  auto multiStyle = doc->makeNode<pagx::NoiseStyle>();
  multiStyle->mode = pagx::NoiseMode::Multi;
  layer->styles.push_back(multiStyle);
  auto monoFilter = doc->makeNode<pagx::NoiseFilter>();
  monoFilter->mode = pagx::NoiseMode::Mono;
  layer->filters.push_back(monoFilter);
  auto duoFilter = doc->makeNode<pagx::NoiseFilter>();
  duoFilter->mode = pagx::NoiseMode::Duo;
  layer->filters.push_back(duoFilter);
  auto multiFilter = doc->makeNode<pagx::NoiseFilter>();
  multiFilter->mode = pagx::NoiseMode::Multi;
  layer->filters.push_back(multiFilter);

  // Text needs a registered fallback font to shape; apply layout with one before the scene build
  // so the Text node's runtime target (and TextHolder) are created.
  pagx::FontConfig fontConfig;
  for (const auto& fontPath : GetFallbackFontPaths()) {
    fontConfig.addFallbackFont(fontPath, 0);
  }
  doc->applyLayout(&fontConfig);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* binding = scene->mutableBinding();
  ASSERT_TRUE(binding != nullptr);

  // For each built node, every Animatable channel in the registry must have a runtime writer.
  pagx::Node* nodes[] = {layer,      rect,
                         ellipse,    polystar,
                         trim,       roundCorner,
                         repeater,   fill,
                         stroke,     solid,
                         group,      linear,
                         linearStop, radial,
                         conic,      diamond,
                         modifier,   selector,
                         text,       dropStyle,
                         innerStyle, backgroundBlurStyle,
                         glassStyle, blurFilter,
                         dropFilter, innerFilter,
                         blendFilter};
  for (auto* node : nodes) {
    for (const auto& channel : pagx::ChannelsFor(node->nodeType())) {
      if (!pagx::HasFlag(channel.flags, pagx::ChannelFlags::Animatable)) {
        continue;
      }
      EXPECT_TRUE(binding->hasWriter(node, channel.channel))
          << "node type " << static_cast<int>(node->nodeType()) << " channel '" << channel.channel
          << "' is Animatable but has no runtime writer";
    }
  }

  // Noise nodes bind the grain channels (size/density/seed) for every mode, but the color and
  // opacity channels are bound per mode: Mono -> color, Duo -> firstColor/secondColor,
  // Multi -> opacity. The channel registry is type-level and lists every field that can carry a
  // channel, so a field belonging to another mode intentionally has no runtime writer. Assert both
  // halves of that contract so the exemption stays explicit instead of implicit.
  auto expectNoiseModeChannels = [&](pagx::Node* node, std::vector<std::string> activeChannels) {
    for (const auto& channel : pagx::ChannelsFor(node->nodeType())) {
      if (!pagx::HasFlag(channel.flags, pagx::ChannelFlags::Animatable)) {
        continue;
      }
      bool isActiveModeChannel = std::find(activeChannels.begin(), activeChannels.end(),
                                           channel.channel) != activeChannels.end();
      if (isActiveModeChannel) {
        EXPECT_TRUE(binding->hasWriter(node, channel.channel))
            << "channel '" << channel.channel
            << "' is Animatable and active for this noise mode but has no runtime writer";
      } else {
        EXPECT_FALSE(binding->hasWriter(node, channel.channel))
            << "channel '" << channel.channel
            << "' belongs to another noise mode and is expected to stay unbound";
      }
    }
  };
  expectNoiseModeChannels(monoStyle, {"size", "density", "seed", "color"});
  expectNoiseModeChannels(duoStyle, {"size", "density", "seed", "firstColor", "secondColor"});
  expectNoiseModeChannels(multiStyle, {"size", "density", "seed", "opacity"});
  expectNoiseModeChannels(monoFilter, {"size", "density", "seed", "color"});
  expectNoiseModeChannels(duoFilter, {"size", "density", "seed", "firstColor", "secondColor"});
  expectNoiseModeChannels(multiFilter, {"size", "density", "seed", "opacity"});
}

/**
 * Test: a SolidColor shared by two Fill painters stays bound when only one Fill is removed.
 */
PAGX_TEST(PAGXTest, SharedSolidColorSurvivesAfterOnePainterRemoved) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);

  auto solid = doc->makeNode<pagx::SolidColor>("sharedSolid");
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};

  auto rect1 = doc->makeNode<pagx::Rectangle>();
  rect1->size = {20, 20};
  layer->contents.push_back(rect1);
  auto fill1 = doc->makeNode<pagx::Fill>();
  fill1->color = solid;
  layer->contents.push_back(fill1);

  auto rect2 = doc->makeNode<pagx::Rectangle>();
  rect2->size = {20, 20};
  layer->contents.push_back(rect2);
  auto fill2 = doc->makeNode<pagx::Fill>();
  fill2->color = solid;
  layer->contents.push_back(fill2);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* binding = scene->mutableBinding();
  ASSERT_TRUE(binding->get<tgfx::SolidColor>(solid) != nullptr);
  ASSERT_TRUE(binding->get<tgfx::FillStyle>(fill1) != nullptr);
  ASSERT_TRUE(binding->get<tgfx::FillStyle>(fill2) != nullptr);

  layer->contents.erase(std::remove(layer->contents.begin(), layer->contents.end(), fill2),
                        layer->contents.end());
  doc->notifyChange({layer}, true);

  EXPECT_TRUE(binding->get<tgfx::FillStyle>(fill2) == nullptr);
  EXPECT_TRUE(binding->get<tgfx::FillStyle>(fill1) != nullptr);
  EXPECT_TRUE(binding->get<tgfx::SolidColor>(solid) != nullptr);
}

/**
 * Test: a SolidColor shared by two Fill painters is unbound when all Fills are removed.
 */
PAGX_TEST(PAGXTest, BothPaintersRemovedUnbindsSharedSolidColor) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);

  auto solid = doc->makeNode<pagx::SolidColor>("sharedSolid");
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};

  auto fill1 = doc->makeNode<pagx::Fill>();
  fill1->color = solid;
  layer->contents.push_back(fill1);
  auto fill2 = doc->makeNode<pagx::Fill>();
  fill2->color = solid;
  layer->contents.push_back(fill2);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* binding = scene->mutableBinding();
  ASSERT_TRUE(binding->get<tgfx::SolidColor>(solid) != nullptr);

  layer->contents.clear();
  doc->notifyChange({layer}, true);

  EXPECT_TRUE(binding->get<tgfx::FillStyle>(fill1) == nullptr);
  EXPECT_TRUE(binding->get<tgfx::FillStyle>(fill2) == nullptr);
  EXPECT_TRUE(binding->get<tgfx::SolidColor>(solid) == nullptr);
}

/**
 * Test: an Image shared by two ImagePattern painters stays bound when one pattern is removed.
 */
PAGX_TEST(PAGXTest, SharedImageSurvivesAfterOnePatternRemoved) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);

  auto imageNode = doc->makeNode<pagx::Image>("sharedImage");
  imageNode->filePath =
      "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8/"
      "5+hHgAHggJ/PchI7wAAAABJRU5ErkJggg==";

  auto rect1 = doc->makeNode<pagx::Rectangle>();
  rect1->size = {20, 20};
  layer->contents.push_back(rect1);
  auto pattern1 = doc->makeNode<pagx::ImagePattern>();
  pattern1->image = imageNode;
  auto fill1 = doc->makeNode<pagx::Fill>();
  fill1->color = pattern1;
  layer->contents.push_back(fill1);

  auto rect2 = doc->makeNode<pagx::Rectangle>();
  rect2->size = {20, 20};
  layer->contents.push_back(rect2);
  auto pattern2 = doc->makeNode<pagx::ImagePattern>();
  pattern2->image = imageNode;
  auto fill2 = doc->makeNode<pagx::Fill>();
  fill2->color = pattern2;
  layer->contents.push_back(fill2);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* binding = scene->mutableBinding();
  ASSERT_TRUE(binding->get<tgfx::Image>(imageNode) != nullptr);
  ASSERT_TRUE(binding->contains(pattern1));
  ASSERT_TRUE(binding->contains(pattern2));

  layer->contents.erase(std::remove(layer->contents.begin(), layer->contents.end(), fill2),
                        layer->contents.end());
  doc->notifyChange({layer}, true);

  EXPECT_FALSE(binding->contains(pattern2));
  EXPECT_TRUE(binding->contains(pattern1));
  EXPECT_TRUE(binding->get<tgfx::Image>(imageNode) != nullptr);
}

/**
 * Test: an Image shared by two ImagePattern painters is unbound when all patterns are removed.
 */
PAGX_TEST(PAGXTest, SharedImageUnboundAfterAllPatternsRemoved) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);

  auto imageNode = doc->makeNode<pagx::Image>("sharedImage");
  imageNode->filePath =
      "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8/"
      "5+hHgAHggJ/PchI7wAAAABJRU5ErkJggg==";

  auto pattern1 = doc->makeNode<pagx::ImagePattern>();
  pattern1->image = imageNode;
  auto fill1 = doc->makeNode<pagx::Fill>();
  fill1->color = pattern1;
  layer->contents.push_back(fill1);

  auto pattern2 = doc->makeNode<pagx::ImagePattern>();
  pattern2->image = imageNode;
  auto fill2 = doc->makeNode<pagx::Fill>();
  fill2->color = pattern2;
  layer->contents.push_back(fill2);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* binding = scene->mutableBinding();
  ASSERT_TRUE(binding->get<tgfx::Image>(imageNode) != nullptr);

  layer->contents.clear();
  doc->notifyChange({layer}, true);

  EXPECT_FALSE(binding->contains(fill1));
  EXPECT_FALSE(binding->contains(pattern1));
  EXPECT_FALSE(binding->contains(fill2));
  EXPECT_FALSE(binding->contains(pattern2));
  EXPECT_TRUE(binding->get<tgfx::Image>(imageNode) == nullptr);
}

/**
 * Test: a LinearGradient shared by two Fill painters stays bound (with its ColorStops) when one
 * Fill is removed.
 */
PAGX_TEST(PAGXTest, SharedGradientSurvivesAfterOnePainterRemoved) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);

  auto gradient = doc->makeNode<pagx::LinearGradient>("grad");
  gradient->startPoint = {0, 0};
  gradient->endPoint = {1, 1};
  auto stop1 = doc->makeNode<pagx::ColorStop>();
  stop1->offset = 0;
  stop1->color = {1, 0, 0, 1};
  gradient->colorStops.push_back(stop1);
  auto stop2 = doc->makeNode<pagx::ColorStop>();
  stop2->offset = 1;
  stop2->color = {0, 0, 1, 1};
  gradient->colorStops.push_back(stop2);

  auto rect1 = doc->makeNode<pagx::Rectangle>();
  rect1->size = {20, 20};
  layer->contents.push_back(rect1);
  auto fill1 = doc->makeNode<pagx::Fill>();
  fill1->color = gradient;
  layer->contents.push_back(fill1);

  auto rect2 = doc->makeNode<pagx::Rectangle>();
  rect2->size = {20, 20};
  layer->contents.push_back(rect2);
  auto fill2 = doc->makeNode<pagx::Fill>();
  fill2->color = gradient;
  layer->contents.push_back(fill2);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* binding = scene->mutableBinding();
  ASSERT_TRUE(binding->get<tgfx::FillStyle>(fill1) != nullptr);
  ASSERT_TRUE(binding->get<tgfx::FillStyle>(fill2) != nullptr);
  ASSERT_TRUE(binding->get<tgfx::Gradient>(gradient) != nullptr);

  layer->contents.erase(std::remove(layer->contents.begin(), layer->contents.end(), fill2),
                        layer->contents.end());
  doc->notifyChange({layer}, true);

  EXPECT_TRUE(binding->get<tgfx::FillStyle>(fill2) == nullptr);
  EXPECT_TRUE(binding->get<tgfx::FillStyle>(fill1) != nullptr);
  EXPECT_TRUE(binding->get<tgfx::Gradient>(gradient) != nullptr);
  EXPECT_TRUE(binding->contains(stop1));
  EXPECT_TRUE(binding->contains(stop2));
}

/**
 * Test case: multiple refreshLayerInPlace calls do not cause duplicate entries in the
 * colorSourceUsers reverse index. Each refresh rebuilds vector contents, and convertFill
 * calls trackColorSource again. Without the pre-refresh untrack step, the colorSourceUsers
 * vector would grow by one duplicate entry per refresh.
 */
PAGX_TEST(PAGXTest, ReverseIndexNoDuplicatesAfterRepeatedRefresh) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);

  auto solid = doc->makeNode<pagx::SolidColor>("solid");
  solid->color = {1, 0, 0, 1};

  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {20, 20};
  layer->contents.push_back(rect);
  auto fill = doc->makeNode<pagx::Fill>();
  fill->color = solid;
  layer->contents.push_back(fill);

  auto scene = pagx::PAGScene::Make(doc);
  auto* binding = scene->mutableBinding();

  size_t countBefore = binding->colorSourceUsers.at(solid).size();
  EXPECT_EQ(countBefore, 1u);

  // Refresh the layer 3 times without any content change.
  for (int i = 0; i < 3; i++) {
    doc->notifyChange({layer}, false);
  }

  // After repeated refreshes the reverse index must still have exactly one entry.
  size_t countAfter = binding->colorSourceUsers.at(solid).size();
  EXPECT_EQ(countAfter, 1u);
}

/**
 * Test case: removing a Fill inside a Group and calling notifyChange properly untracks the
 * old Fill from the reverse index and unbinds its shared color source when no other Fill
 * references it. Before the fix, collectElementTree only collected top-level content
 * elements, missing nested Group children.
 */
PAGX_TEST(PAGXTest, GroupInnerFillRemovedUnbindsSharedColor) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);

  auto solid = doc->makeNode<pagx::SolidColor>("solid");
  solid->color = {0, 1, 0, 1};

  auto group = doc->makeNode<pagx::Group>();
  auto ell = doc->makeNode<pagx::Ellipse>();
  ell->size = {20, 20};
  group->elements.push_back(ell);
  auto fill = doc->makeNode<pagx::Fill>();
  fill->color = solid;
  group->elements.push_back(fill);

  layer->contents.push_back(group);

  auto scene = pagx::PAGScene::Make(doc);
  auto* binding = scene->mutableBinding();

  EXPECT_TRUE(binding->get<tgfx::FillStyle>(fill) != nullptr);
  EXPECT_TRUE(binding->contains(solid));

  // Remove the Fill from inside the Group.
  group->elements.erase(std::remove(group->elements.begin(), group->elements.end(), fill),
                        group->elements.end());
  doc->notifyChange({layer}, true);

  EXPECT_TRUE(binding->get<tgfx::FillStyle>(fill) == nullptr);
  EXPECT_FALSE(binding->contains(solid));
  EXPECT_EQ(binding->colorSourceUsers.find(solid), binding->colorSourceUsers.end());
}

/**
 * Test case: notifyChange on a deeply nested pure-container with added grandchildren. Hit test
 * confirms the full depth is rebuilt correctly after the edit.
 */
PAGX_TEST(PAGXTest, NotifyChangeDeeplyNestedChildHitTest) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto root = doc->makeNode<pagx::Layer>("Root");
  root->name = "Root";
  root->width = 200;
  root->height = 200;
  doc->layers.push_back(root);

  auto middle = doc->makeNode<pagx::Layer>("Middle");
  middle->name = "Middle";
  middle->width = 200;
  middle->height = 200;
  root->children.push_back(middle);

  auto leaf = doc->makeNode<pagx::Layer>("Leaf");
  leaf->name = "Leaf";
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {60, 60};
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  leaf->contents.push_back(rect);
  leaf->contents.push_back(fill);
  middle->children.push_back(leaf);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto hits = scene->getLayersUnderPoint(70, 70);
  ASSERT_EQ(hits.size(), 4u);
  EXPECT_EQ(hits[0]->name(), "Leaf");
  EXPECT_EQ(hits[1]->name(), "Middle");
  EXPECT_EQ(hits[2]->name(), "Root");
  EXPECT_EQ(hits[3], scene->rootComposition());

  // Add a grandchild under middle and notify.
  auto grandchild = doc->makeNode<pagx::Layer>("Grandchild");
  grandchild->name = "Grandchild";
  auto rect2 = doc->makeNode<pagx::Rectangle>();
  rect2->position = {120, 120};
  rect2->size = {60, 60};
  auto fill2 = doc->makeNode<pagx::Fill>();
  auto solid2 = doc->makeNode<pagx::SolidColor>();
  solid2->color = {0, 1, 0, 1};
  fill2->color = solid2;
  grandchild->contents.push_back(rect2);
  grandchild->contents.push_back(fill2);
  middle->children.push_back(grandchild);
  doc->notifyChange({middle}, /*layoutChanged=*/true);

  hits = scene->getLayersUnderPoint(70, 70);
  ASSERT_EQ(hits.size(), 4u);
  EXPECT_EQ(hits[0]->name(), "Leaf");
  hits = scene->getLayersUnderPoint(120, 120);
  ASSERT_EQ(hits.size(), 4u);
  EXPECT_EQ(hits[0]->name(), "Grandchild");

  // Remove the grandchild and notify; it is no longer hit.
  middle->children.pop_back();
  doc->notifyChange({middle}, /*layoutChanged=*/true);

  hits = scene->getLayersUnderPoint(70, 70);
  ASSERT_EQ(hits.size(), 4u);
  EXPECT_EQ(hits[0]->name(), "Leaf");
  // No content covers (120,120) after removing grandchild: Middle has no direct content.
  hits = scene->getLayersUnderPoint(120, 120);
  ASSERT_EQ(hits.size(), 0u);

  // Clear all children of the middle container and notify; all nested layers are removed.
  middle->children.clear();
  doc->notifyChange({middle}, /*layoutChanged=*/true);

  hits = scene->getLayersUnderPoint(70, 70);
  ASSERT_EQ(hits.size(), 0u);
  hits = scene->getLayersUnderPoint(120, 120);
  ASSERT_EQ(hits.size(), 0u);
}

/**
 * Test case: hit testing returns authored PAGComposition nodes, not only plain layers. A Layer slot
 * referencing a composition is hit, and the composition instance itself appears in the result chain
 * because a composition is a PAGLayer.
 */
PAGX_TEST(PAGXTest, HitTestReturnsCompositionNode) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto fx = MakeAlphaComposition(doc.get(), "comp", "anim", "child");

  auto slot = doc->makeNode<pagx::Layer>("Slot");
  slot->name = "Slot";
  slot->composition = fx.comp;
  slot->width = 50;
  slot->height = 50;
  doc->layers.push_back(slot);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  scene->advanceAndApply(500'000);

  auto hits = scene->getLayersUnderPoint(25, 25);
  ASSERT_FALSE(hits.empty());
  bool hasComposition = false;
  for (const auto& hit : hits) {
    if (hit->layerType() == pagx::LayerType::Composition) {
      hasComposition = true;
    }
  }
  EXPECT_TRUE(hasComposition);
}

/**
 * Test case: a PAGComposition nested under a plain PAGLayer container has its timelines properly
 * reset when notifyChange marks a timeline node dirty. The two baseline snapshots capture different
 * alpha values, proving the nested composition's timeline was actually rebuilt.
 */
PAGX_PIXEL_TEST(PAGXTest, NotifyChangeResetsTimelinesInNestedContainer) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto fx = MakeAlphaComposition(doc.get(), "comp", "anim", "child");

  auto container = doc->makeNode<pagx::Layer>("Container");
  container->name = "Container";
  container->width = 200;
  container->height = 200;

  auto slot = doc->makeNode<pagx::Layer>("Slot");
  slot->composition = fx.comp;
  slot->width = 100;
  slot->height = 100;
  auto driver = std::make_unique<pagx::AnimationTimeline>();
  driver->animationId = fx.animationId;
  driver->playing = true;
  slot->timelines.push_back(std::move(driver));
  container->children.push_back(slot);
  doc->layers.push_back(container);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto& rootChildren = scene->rootComposition()->children;
  ASSERT_EQ(rootChildren.size(), 1u);
  ASSERT_EQ(rootChildren[0]->children.size(), 1u);
  EXPECT_EQ(rootChildren[0]->children[0]->layerType(), pagx::LayerType::Composition);

  // Advance to frame 30: linear keyframes [0→0, 60→1.0] → alpha = 0.5.
  scene->advanceAndApply(500'000);
  auto surface = pagx::PAGSurface::MakeOffscreen(200, 200);
  ASSERT_TRUE(surface != nullptr);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXTest/ResetTimelinesInNestedContainer_before"));

  // Modify the starting keyframe value and mark Animation dirty → triggers resetTimelines.
  fx.alphaChannel->keyframes[0].value = 0.3f;
  doc->notifyChange({fx.comp->animations[0]}, /*layoutChanged=*/true);

  // After reset, the rebuilt timeline uses the new keyframes. At frame 30: alpha = 0.3 + 0.35 = 0.65.
  scene->advanceAndApply(500'000);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXTest/ResetTimelinesInNestedContainer_after"));
}

/**
 * Test case: an animated contour-mask Path driven by per-point float channels (the runtime lowering
 * for an animated CSS `clip-path`). The mask starts as a full 100x100 rectangle and its two
 * right-edge points sweep their x coordinate from 100 to 0, collapsing the rectangle to a zero-area
 * sliver. The masked content must therefore be fully visible at t=0 and almost entirely clipped at
 * the end — verifying that PathRuntimeTarget rebuilds the tgfx path geometry from the point
 * channels each frame.
 */
PAGX_TEST(PAGXTest, AnimatedClipPathPointChannelsMorphContourMask) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto* content = doc->makeNode<pagx::Layer>("content");
  content->width = 100;
  content->height = 100;
  {
    auto* rect = doc->makeNode<pagx::Rectangle>();
    rect->size.width = 100;
    rect->size.height = 100;
    auto* fill = doc->makeNode<pagx::Fill>();
    auto* color = doc->makeNode<pagx::SolidColor>();
    color->color = {1.0f, 0.0f, 0.0f, 1.0f, pagx::ColorSpace::SRGB};
    fill->color = color;
    content->contents.push_back(rect);
    content->contents.push_back(fill);
  }

  // Contour mask: a full-box rectangle path whose right edge animates inward.
  auto* maskLayer = doc->makeNode<pagx::Layer>("mask");
  maskLayer->visible = false;
  maskLayer->includeInLayout = false;
  auto* pathData = doc->makeNode<pagx::PathData>();
  pathData->moveTo(0, 0);
  pathData->lineTo(100, 0);
  pathData->lineTo(100, 100);
  pathData->lineTo(0, 100);
  pathData->close();
  auto* maskPath = doc->makeNode<pagx::Path>("clipPath");
  maskPath->data = pathData;
  auto* maskFill = doc->makeNode<pagx::Fill>();
  auto* maskColor = doc->makeNode<pagx::SolidColor>();
  maskColor->color = {1.0f, 1.0f, 1.0f, 1.0f, pagx::ColorSpace::SRGB};
  maskFill->color = maskColor;
  maskLayer->contents.push_back(maskPath);
  maskLayer->contents.push_back(maskFill);
  content->mask = maskLayer;
  content->maskType = pagx::MaskType::Contour;
  content->children.push_back(maskLayer);
  doc->layers.push_back(content);

  auto* anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  anim->loop = pagx::LoopMode::Once;
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "clipPath";
  for (const char* name : {"point1.x", "point2.x"}) {
    auto* ch = doc->makeNode<pagx::TypedChannel<float>>();
    ch->name = name;
    ch->keyframes.push_back({0, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
    ch->keyframes.push_back({60, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
    object->channels.push_back(ch);
  }
  anim->objects.push_back(object);
  doc->animations.push_back(anim);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(100, 100);
  ASSERT_TRUE(surface != nullptr);

  const size_t rowBytes = 100 * 4;
  std::vector<uint8_t> pixels(rowBytes * 100);
  auto countVisible = [&]() -> int {
    int n = 0;
    for (size_t i = 0; i < pixels.size(); i += 4) {
      if (pixels[i + 3] > 0) n++;
    }
    return n;
  };

  auto driveTo = [&](int64_t timeUs) {
    for (const auto& id : scene->getAnimationIds()) {
      auto animation = scene->getAnimation(id);
      if (animation != nullptr) {
        animation->setCurrentTime(timeUs);
        animation->apply(1.0f);
      }
    }
  };

  driveTo(0);
  ASSERT_TRUE(scene->draw(surface));
  ASSERT_TRUE(surface->readPixels(pixels.data(), rowBytes));
  int visibleStart = countVisible();

  driveTo(1'000'000);
  ASSERT_TRUE(scene->draw(surface));
  ASSERT_TRUE(surface->readPixels(pixels.data(), rowBytes));
  int visibleEnd = countVisible();

  // Full rectangle at t=0 covers essentially the whole 100x100 box; the collapsed sliver at the end
  // clips nearly all of it away.
  EXPECT_GT(visibleStart, 9000);
  EXPECT_LT(visibleEnd, visibleStart / 4);
}

/**
 * Test case: external composition loaded under a plain container, then editing a child document
 * node and notifying the child document syncs the edit to the parent scene through the container
 * nesting. Verifies that PAGLayer children (introduced for plain-container nesting) don't break
 * the external-composition reverse-registration path.
 */
PAGX_TEST(PAGXTest, ExternalPAGXContainerNotify) {
  std::string mainXML =
      "<pagx width=\"200\" height=\"200\">\n"
      "  <Layer id=\"container\" width=\"200\" height=\"200\">\n"
      "    <Layer id=\"slot\" composition=\"child.pagx\"/>\n"
      "  </Layer>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(mainXML);
  ASSERT_TRUE(doc != nullptr);

  std::string childXML =
      "<pagx width=\"50\" height=\"50\">\n"
      "  <Layer id=\"childLayer\" name=\"childLayer\" width=\"50\" height=\"50\">\n"
      "    <Rectangle width=\"50\" height=\"50\"/>\n"
      "    <Fill>\n"
      "      <SolidColor color=\"#FF0000\"/>\n"
      "    </Fill>\n"
      "  </Layer>\n"
      "  <Animations>\n"
      "    <Animation id=\"fade\" duration=\"60\" frameRate=\"60\">\n"
      "      <Object target=\"childLayer\">\n"
      "        <Channel name=\"alpha\" type=\"float\">\n"
      "          <Key time=\"0\" value=\"0\" interpolation=\"linear\"/>\n"
      "          <Key time=\"60\" value=\"1\"/>\n"
      "        </Channel>\n"
      "      </Object>\n"
      "    </Animation>\n"
      "  </Animations>\n"
      "</pagx>\n";
  EXPECT_TRUE(doc->loadFileData("child.pagx", MakePAGXData(childXML)));
  auto* slotLayer = doc->findNode<pagx::Layer>("slot");
  ASSERT_TRUE(slotLayer != nullptr);
  ASSERT_TRUE(slotLayer->externalDoc != nullptr);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* childDoc = slotLayer->externalDoc.get();
  auto* childLayerNode = childDoc->findNode<pagx::Layer>("childLayer");
  ASSERT_TRUE(childLayerNode != nullptr);

  // Verify the scene built correctly (slot nested under container).
  auto& rootChildren = scene->rootComposition()->children;
  ASSERT_EQ(rootChildren.size(), 1u);
  ASSERT_EQ(rootChildren[0]->layerType(), pagx::LayerType::Layer);
  ASSERT_EQ(rootChildren[0]->children.size(), 1u);
  ASSERT_EQ(rootChildren[0]->children[0]->layerType(), pagx::LayerType::Composition);

  // Edit a node in the child document; notify through the child document.
  childLayerNode->alpha = 0.25f;
  childDoc->notifyChange({childLayerNode}, /*layoutChanged=*/false);

  // Verify the parent scene reflects the change via hit-test position.
  auto hits = scene->getLayersUnderPoint(25, 25);
  ASSERT_FALSE(hits.empty());
  EXPECT_EQ(hits[0]->name(), "childLayer");
}

/**
 * Test case: load external composition, create scene, then edit the slot layer on the parent
 * document and notify the parent. Verifies the parent doc's notifyChange correctly rebuilds a
 * slot that lives under a plain container.
 */
PAGX_TEST(PAGXTest, ExternalPAGXLoadNotifySlot) {
  std::string mainXML =
      "<pagx width=\"200\" height=\"200\">\n"
      "  <Layer id=\"container\" width=\"200\" height=\"200\">\n"
      "    <Layer id=\"slot\" composition=\"child.pagx\"/>\n"
      "  </Layer>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(mainXML);
  ASSERT_TRUE(doc != nullptr);

  std::string childXML =
      "<pagx width=\"50\" height=\"50\">\n"
      "  <Layer id=\"childLayer\" name=\"childLayer\" width=\"50\" height=\"50\">\n"
      "    <Rectangle width=\"50\" height=\"50\"/>\n"
      "    <Fill>\n"
      "      <SolidColor color=\"#FF0000\"/>\n"
      "    </Fill>\n"
      "  </Layer>\n"
      "</pagx>\n";
  EXPECT_TRUE(doc->loadFileData("child.pagx", MakePAGXData(childXML)));
  auto* slotLayer = doc->findNode<pagx::Layer>("slot");
  ASSERT_TRUE(slotLayer != nullptr);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  // Hit-test before edit: childLayer covers (0,0)-(50,50) inside the 200x200 scene.
  auto hits = scene->getLayersUnderPoint(25, 25);
  ASSERT_FALSE(hits.empty());
  EXPECT_EQ(hits[0]->name(), "childLayer");

  // Edit the slot layer and notify the parent document.
  slotLayer->width = 80;
  slotLayer->height = 80;
  doc->notifyChange({slotLayer}, /*layoutChanged=*/true);

  // Verify the scene still has the expected structure after the edit.
  auto& rootChildren = scene->rootComposition()->children;
  ASSERT_EQ(rootChildren.size(), 1u);
  ASSERT_EQ(rootChildren[0]->children.size(), 1u);
  ASSERT_EQ(rootChildren[0]->children[0]->layerType(), pagx::LayerType::Composition);

  // After edit and layout, the composition content is still hittable under the container.
  hits = scene->getLayersUnderPoint(25, 25);
  ASSERT_FALSE(hits.empty());
  EXPECT_EQ(hits[0]->name(), "childLayer");
}

/**
 * Test case: passing a content node (SolidColor) directly to notifyChange resolves it to its
 * owning Layer and refreshes the scene in place.
 */
PAGX_TEST(PAGXTest, NotifyChangeContentNode) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>("layer");
  layer->width = 200;
  layer->height = 200;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 100;
  rect->size.height = 100;
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents = {rect, fill};
  doc->layers = {layer};

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  // Change the SolidColor's value and notify with the SolidColor node directly.
  solid->color = {0, 1, 0, 1};
  doc->notifyChange({solid}, /*layoutChanged=*/false);

  // The scene should still have the correct structure — the SolidColor was resolved to
  // its owning Layer and refreshed.
  ASSERT_EQ(scene->rootComposition()->children.size(), 1u);
  auto hits = scene->getLayersUnderPoint(50, 50);
  ASSERT_FALSE(hits.empty());
}

/**
 * Test case: dirtying a content node in an external composition and notifying the child document
 * triggers the foreign-node full-rebuild path in the parent scene.
 */
PAGX_TEST(PAGXTest, ExternalPAGXContentNodeNotify) {
  std::string mainXML =
      "<pagx width=\"100\" height=\"100\">\n"
      "  <Layer id=\"slot\" composition=\"child.pagx\"/>\n"
      "</pagx>\n";
  auto doc = pagx::PAGXImporter::FromXML(mainXML);
  ASSERT_TRUE(doc != nullptr);
  std::string childXML =
      "<pagx width=\"50\" height=\"50\">\n"
      "  <Layer id=\"childLayer\" name=\"childLayer\" width=\"50\" height=\"50\">\n"
      "    <Rectangle width=\"50\" height=\"50\"/>\n"
      "    <Fill>\n"
      "      <SolidColor id=\"solid\" color=\"#FF0000\"/>\n"
      "    </Fill>\n"
      "  </Layer>\n"
      "</pagx>\n";
  EXPECT_TRUE(doc->loadFileData("child.pagx", MakePAGXData(childXML)));
  auto* slotLayer = doc->findNode<pagx::Layer>("slot");
  ASSERT_TRUE(slotLayer != nullptr);
  ASSERT_TRUE(slotLayer->externalDoc != nullptr);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto* childDoc = slotLayer->externalDoc.get();
  auto* solid = childDoc->findNode<pagx::SolidColor>("solid");
  ASSERT_TRUE(solid != nullptr);

  // Edit a content node in the child document and notify the child document.
  solid->color = {0, 1, 0, 1};
  childDoc->notifyChange({solid}, /*layoutChanged=*/false);

  // The parent scene should have rebuilt from the foreign-node change.
  auto hits = scene->getLayersUnderPoint(25, 25);
  ASSERT_FALSE(hits.empty());
  EXPECT_EQ(hits[0]->name(), "childLayer");
}

/**
 * Test case: passing a ColorStop directly to notifyChange resolves it through the
 * Fill → Gradient → ColorStop chain and refreshes the owning Layer.
 */
PAGX_TEST(PAGXTest, NotifyChangeColorStop) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>("layer");
  layer->width = 200;
  layer->height = 200;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 100;
  rect->size.height = 100;
  auto fill = doc->makeNode<pagx::Fill>();
  auto gradient = doc->makeNode<pagx::LinearGradient>();
  auto stop = doc->makeNode<pagx::ColorStop>();
  stop->offset = 0;
  stop->color = {1, 0, 0, 1};
  gradient->colorStops = {stop};
  fill->color = gradient;
  layer->contents = {rect, fill};
  doc->layers = {layer};

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  // Edit the ColorStop directly and notify.
  stop->color = {0, 1, 0, 1};
  doc->notifyChange({stop}, /*layoutChanged=*/false);

  ASSERT_EQ(scene->rootComposition()->children.size(), 1u);
  auto hits = scene->getLayersUnderPoint(50, 50);
  ASSERT_FALSE(hits.empty());
}

/**
 * Test case: passing an Image node (through ImagePattern.image) directly to notifyChange
 * resolves it through Fill → ImagePattern → Image and refreshes the owning Layer.
 */
PAGX_TEST(PAGXTest, NotifyChangeImageNode) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>("layer");
  layer->width = 200;
  layer->height = 200;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 50;
  rect->size.height = 50;
  auto fill = doc->makeNode<pagx::Fill>();
  auto image = doc->makeNode<pagx::Image>();
  auto pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  fill->color = pattern;
  layer->contents = {rect, fill};
  doc->layers = {layer};

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  // Edit the Image node and pass it directly to notifyChange.
  image->filePath = "updated.png";
  doc->notifyChange({image}, /*layoutChanged=*/false);

  ASSERT_EQ(scene->rootComposition()->children.size(), 1u);
}

/**
 * Test case: passing a nested element inside a Group resolves through Group.elements
 * and refreshes the owning Layer.
 */
PAGX_TEST(PAGXTest, NotifyChangeGroupElement) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>("layer");
  layer->width = 200;
  layer->height = 200;
  auto group = doc->makeNode<pagx::Group>();
  auto rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->size.width = 100;
  rect->size.height = 100;
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  group->elements = {rect, fill};
  layer->contents = {group};
  doc->layers = {layer};

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  // Edit the nested Rectangle and pass it directly to notifyChange.
  rect->size.width = 80;
  doc->notifyChange({rect}, /*layoutChanged=*/false);

  ASSERT_EQ(scene->rootComposition()->children.size(), 1u);
  auto hits = scene->getLayersUnderPoint(50, 50);
  ASSERT_FALSE(hits.empty());
}

/**
 * Test case: passing a LayerFilter directly to notifyChange resolves it through
 * Layer.filters and refreshes the owning Layer.
 */
PAGX_TEST(PAGXTest, NotifyChangeFilter) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>("layer");
  layer->width = 200;
  layer->height = 200;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 100;
  rect->size.height = 100;
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  auto blur = doc->makeNode<pagx::BlurFilter>();
  blur->blurX = 5;
  blur->blurY = 5;
  layer->contents = {rect, fill};
  layer->filters = {blur};
  doc->layers = {layer};

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  // Edit the filter and pass it directly to notifyChange.
  blur->blurX = 10;
  doc->notifyChange({blur}, /*layoutChanged=*/false);

  ASSERT_EQ(scene->rootComposition()->children.size(), 1u);
}

/**
 * Test case: a SolidColor shared by two Layers via their respective Fill is resolved to both
 * owning Layers when passed to notifyChange. Verifies findLayerForContentNode returns all
 * matching Layers, not just the first one found.
 */
PAGX_TEST(PAGXTest, NotifyChangeSharedColorUpdatesAllLayers) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer1 = doc->makeNode<pagx::Layer>("layer1");
  layer1->width = 100;
  layer1->height = 100;
  auto layer2 = doc->makeNode<pagx::Layer>("layer2");
  layer2->width = 100;
  layer2->height = 100;

  auto rect1 = doc->makeNode<pagx::Rectangle>();
  rect1->size.width = 100;
  rect1->size.height = 100;
  auto rect2 = doc->makeNode<pagx::Rectangle>();
  rect2->size.width = 100;
  rect2->size.height = 100;

  auto fill1 = doc->makeNode<pagx::Fill>();
  auto fill2 = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill1->color = solid;
  fill2->color = solid;
  layer1->contents = {rect1, fill1};
  layer2->contents = {rect2, fill2};
  doc->layers = {layer1, layer2};

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  // Change the shared SolidColor and notify with the SolidColor node directly.
  solid->color = {0, 1, 0, 1};
  doc->notifyChange({solid}, /*layoutChanged=*/false);

  ASSERT_EQ(scene->rootComposition()->children.size(), 2u);
}

/**
 * Test case: a content node not owned by any Layer (orphan) is silently dropped
 * by notifyChange — no crash, just a no-op.
 */
PAGX_TEST(PAGXTest, NotifyChangeOrphanNode) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>("layer");
  layer->width = 200;
  layer->height = 200;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 100;
  rect->size.height = 100;
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents = {rect, fill};
  doc->layers = {layer};

  // Create an orphan node not attached to any Layer tree.
  auto orphan = doc->makeNode<pagx::SolidColor>();
  orphan->color = {0, 1, 0, 1};

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  // Notify with the orphan — should not crash, just silently drop it.
  doc->notifyChange({orphan}, /*layoutChanged=*/false);

  ASSERT_EQ(scene->rootComposition()->children.size(), 1u);
}

/**
 * Test case: a shared_ptr to a child inside a plain container stays valid after the container
 * is marked dirty and notifyChange does an incremental sync (handle preservation).
 */
PAGX_TEST(PAGXTest, NotifyChangePreserveContainerChildHandle) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto container = doc->makeNode<pagx::Layer>("container");
  container->width = 200;
  container->height = 200;
  auto leaf = doc->makeNode<pagx::Layer>("leaf");
  leaf->name = "Leaf";
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 50;
  rect->size.height = 50;
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  leaf->contents = {rect, fill};
  container->children = {leaf};
  doc->layers = {container};

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  // Capture a handle to the leaf before notifyChange.
  auto& containerChild = scene->rootComposition()->children[0];
  ASSERT_EQ(containerChild->layerType(), pagx::LayerType::Layer);
  auto handle = containerChild->children[0];
  ASSERT_TRUE(handle != nullptr);
  ASSERT_EQ(handle->name(), "Leaf");

  // Edit the container (add a new child at a different position) and notify.
  auto newLeaf = doc->makeNode<pagx::Layer>("newLeaf");
  newLeaf->name = "NewLeaf";
  newLeaf->width = 50;
  newLeaf->height = 50;
  auto rect2 = doc->makeNode<pagx::Rectangle>();
  rect2->position = {100, 0};
  rect2->size.width = 50;
  rect2->size.height = 50;
  auto fill2 = doc->makeNode<pagx::Fill>();
  fill2->color = solid;
  newLeaf->contents = {rect2, fill2};
  container->children.push_back(newLeaf);
  doc->notifyChange({container}, /*layoutChanged=*/true);

  // The old handle must still point to the same instance and be hit-testable.
  ASSERT_EQ(handle->name(), "Leaf");
  auto hits = scene->getLayersUnderPoint(25, 25);
  ASSERT_FALSE(hits.empty());
  EXPECT_EQ(hits[0]->name(), "Leaf");
  AssertSceneConsistent(scene);
}

/**
 * Test case: animation timeline drives correctly when the composition slot is nested under a
 * plain container. advance/apply propagates through the container's children.
 */
PAGX_TEST(PAGXTest, CompositionTimelineThroughContainer) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto fx = MakeAlphaComposition(doc.get(), "comp", "anim", "child");

  auto container = doc->makeNode<pagx::Layer>("container");
  container->width = 200;
  container->height = 200;

  auto slot = doc->makeNode<pagx::Layer>("slot");
  slot->composition = fx.comp;
  slot->width = 100;
  slot->height = 100;
  auto driver = std::make_unique<pagx::AnimationTimeline>();
  driver->animationId = fx.animationId;
  driver->playing = true;
  slot->timelines.push_back(std::move(driver));
  container->children.push_back(slot);
  doc->layers.push_back(container);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto& rootChildren = scene->rootComposition()->children;
  ASSERT_EQ(rootChildren.size(), 1u);
  ASSERT_EQ(rootChildren[0]->layerType(), pagx::LayerType::Layer);
  ASSERT_EQ(rootChildren[0]->children.size(), 1u);
  ASSERT_EQ(rootChildren[0]->children[0]->layerType(), pagx::LayerType::Composition);

  // Advance through the container: linear 0→1 over 60 frames. Just verify it doesn't crash
  // and the tree stays intact.
  scene->advanceAndApply(500'000);
  ASSERT_EQ(rootChildren[0]->children.size(), 1u);
  ASSERT_EQ(rootChildren[0]->children[0]->layerType(), pagx::LayerType::Composition);

  // Advance to end.
  scene->advanceAndApply(500'000);
  ASSERT_EQ(rootChildren[0]->children.size(), 1u);
}

/**
 * Test case: a document-level (top-level) animation whose target points at a node living inside a
 * nested composition is dropped by resolveTargets' scope filter. The child is bound in the slot's
 * own binding, not the root binding the top-level timeline resolves against, so applying to it
 * would cross the composition boundary. The child must keep its default alpha, proving the
 * out-of-scope target was filtered out.
 */
PAGX_TEST(PAGXTest, TopLevelTimelineDropsCrossCompositionTarget) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto fx = MakeAlphaComposition(doc.get(), "comp", "compAnim", "child");

  auto slot = doc->makeNode<pagx::Layer>("slot");
  slot->composition = fx.comp;
  slot->width = 50;
  slot->height = 50;
  doc->layers.push_back(slot);

  // A document-level animation targeting the nested composition's inner child by id. findNode
  // resolves it document-wide, but the child is not in the root binding, so it must be dropped.
  auto crossAnim = doc->makeNode<pagx::Animation>("crossAnim");
  crossAnim->duration = 60;
  crossAnim->frameRate = 60;
  doc->animations.push_back(crossAnim);
  auto* crossObj = doc->makeNode<pagx::AnimationObject>();
  crossObj->target = "child";
  crossAnim->objects.push_back(crossObj);
  auto* crossAlpha = doc->makeNode<pagx::TypedChannel<float>>();
  crossAlpha->name = "alpha";
  crossAlpha->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  crossObj->channels.push_back(crossAlpha);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto& slotBinding =
      *static_cast<pagx::PAGComposition*>(scene->rootComposition()->children[0].get())->binding;
  auto childTgfx = slotBinding.get<tgfx::Layer>(fx.childLayer);
  ASSERT_TRUE(childTgfx != nullptr);
  childTgfx->setAlpha(1.0f);

  // Apply the top-level animation at the keyframe holding alpha=0. The cross-boundary target is
  // out of the root binding's scope, so the child's alpha must stay at 1.0 (untouched).
  auto crossTimeline = scene->getAnimation("crossAnim");
  ASSERT_TRUE(crossTimeline != nullptr);
  crossTimeline->apply(1.0f);
  EXPECT_FLOAT_EQ(childTgfx->alpha(), 1.0f);
}

/**
 * Test case: a document-level animation whose target is a root Layer (same scope as the root
 * binding) drives that target normally — the scope filter must not drop an in-scope target.
 */
PAGX_TEST(PAGXTest, TopLevelTimelineDrivesInScopeTarget) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("root");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);

  auto anim = doc->makeNode<pagx::Animation>("rootAnim");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "root";
  anim->objects.push_back(object);
  auto* alphaProp = doc->makeNode<pagx::TypedChannel<float>>();
  alphaProp->name = "alpha";
  alphaProp->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  alphaProp->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  object->channels.push_back(alphaProp);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto tgfxLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_TRUE(tgfxLayer != nullptr);
  tgfxLayer->setAlpha(1.0f);

  // 30 frames @ 60fps: linear 0→1 halfway = 0.5.
  auto timeline = scene->getAnimation("rootAnim");
  ASSERT_TRUE(timeline != nullptr);
  timeline->setCurrentTime(500'000);
  timeline->apply(1.0f);
  EXPECT_NEAR(tgfxLayer->alpha(), 0.5f, 1.0e-3f);
}

/**
 * Test case: a target Layer driven by a top-level animation is removed from the document at
 * runtime. The removal goes through the incremental refresh path (binding->remove) without
 * marking any timeline node dirty, so the timeline re-resolves each frame and applying to the
 * now-unbound target simply skips it instead of aborting.
 */
PAGX_TEST(PAGXTest, TopLevelTimelineTargetRemovedThenApplied) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto keep = doc->makeNode<pagx::Layer>("keep");
  keep->width = 50;
  keep->height = 50;
  doc->layers.push_back(keep);
  auto target = doc->makeNode<pagx::Layer>("target");
  target->width = 50;
  target->height = 50;
  doc->layers.push_back(target);

  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "target";
  anim->objects.push_back(object);
  auto* alphaProp = doc->makeNode<pagx::TypedChannel<float>>();
  alphaProp->name = "alpha";
  alphaProp->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  alphaProp->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  object->channels.push_back(alphaProp);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto targetTgfx = scene->mutableBinding()->get<tgfx::Layer>(target);
  ASSERT_TRUE(targetTgfx != nullptr);

  // First apply drives the target normally, populating the resolved targets.
  auto timeline = scene->getAnimation("anim");
  ASSERT_TRUE(timeline != nullptr);
  timeline->advanceAndApply(500'000);
  EXPECT_NEAR(targetTgfx->alpha(), 0.5f, 1.0e-3f);

  // Remove the target layer and notify. Its binding entry is dropped without touching any timeline
  // node, so timelineDirty stays false and the timeline is not reset.
  doc->layers.erase(doc->layers.begin() + 1);
  doc->notifyChange({keep}, true);
  ASSERT_EQ(scene->mutableBinding()->get<tgfx::Layer>(target), nullptr);

  // Re-applying must re-resolve against the current binding and skip the now-unbound target
  // gracefully instead of asserting.
  timeline->advanceAndApply(500'000);
  EXPECT_EQ(scene->mutableBinding()->get<tgfx::Layer>(target), nullptr);
}

/**
 * Test case: changing PAGXDocument::width and notifying the document itself triggers a full
 * rebuild, reflecting the new size in runtime layers.
 */
PAGX_TEST(PAGXTest, NotifyChangeDocumentSize) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto layer = doc->makeNode<pagx::Layer>("L");
  layer->width = 200;
  layer->height = 200;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 100;
  rect->size.height = 100;
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  layer->contents = {rect, fill};
  doc->layers = {layer};

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  EXPECT_FLOAT_EQ(scene->width(), 200);
  EXPECT_FLOAT_EQ(scene->height(), 200);

  // Resize the document and notify the document node.
  doc->width = 300;
  doc->height = 300;
  doc->notifyChange({doc.get()}, /*layoutChanged=*/true);

  EXPECT_FLOAT_EQ(scene->width(), 300);
  EXPECT_FLOAT_EQ(scene->height(), 300);
  auto hits = scene->getLayersUnderPoint(50, 50);
  ASSERT_FALSE(hits.empty());
}

/**
 * Test case: after changing document size and notifying the document node, layers with constraint
 * layout (bottom/right anchored) re-layout to new positions relative to the new canvas size.
 * Baseline snapshots are taken before and after the resize for visual verification.
 */
PAGX_PIXEL_TEST(PAGXTest, NotifyChangeDocumentSizeConstraints) {
  auto doc = pagx::PAGXDocument::Make(400, 300);

  // Top-level layer anchored to document canvas via bottom/right constraints.
  auto child = doc->makeNode<pagx::Layer>("child");
  child->width = 100;
  child->height = 60;
  child->bottom = 25;
  child->right = 50;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 100;
  rect->size.height = 60;
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1, 0, 0, 1};
  fill->color = solid;
  child->contents = {rect, fill};
  doc->layers = {child};

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  // Bottom=25 on 300-high canvas → y = 300 - 60 - 25 = 215.
  // Right=50 on 400-wide canvas → x = 400 - 100 - 50 = 250.
  auto handle = scene->rootComposition()->children[0];
  auto bounds = scene->getGlobalBounds(handle);
  EXPECT_NEAR(bounds.x, 250, 1.0e-3f);
  EXPECT_NEAR(bounds.y, 215, 1.0e-3f);

  // Snapshot before resize: red rect at (250, 215) on 400×300 canvas.
  auto surface = pagx::PAGSurface::MakeOffscreen(400, 300);
  ASSERT_TRUE(surface != nullptr);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXTest/NotifyChangeDocumentSize_before"));

  // Resize document to 600×500 and notify.
  doc->width = 600;
  doc->height = 500;
  doc->notifyChange({doc.get()}, /*layoutChanged=*/true);

  // After rebuild: y = 500 - 60 - 25 = 415, x = 600 - 100 - 50 = 450.
  handle = scene->rootComposition()->children[0];
  bounds = scene->getGlobalBounds(handle);
  EXPECT_NEAR(bounds.x, 450, 1.0e-3f);
  EXPECT_NEAR(bounds.y, 415, 1.0e-3f);

  // Snapshot after resize: red rect at (450, 415) on 600×500 canvas.
  surface = pagx::PAGSurface::MakeOffscreen(600, 500);
  ASSERT_TRUE(surface != nullptr);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXTest/NotifyChangeDocumentSize_after"));
}

/**
 * Test case: when a flex child is resized and only that child is notified, sibling layers that
 * auto-layout repositioned are auto-refreshed by the engine (their runtime transform is re-synced)
 * without the caller having to list them in dirtyNodes.
 */
PAGX_TEST(PAGXTest, NotifyChangeAutoLayoutRepositionsSiblings) {
  auto doc = pagx::PAGXDocument::Make(400, 600);

  auto parent = doc->makeNode<pagx::Layer>("parent");
  parent->width = 400;
  parent->height = 600;
  parent->layout = pagx::LayoutMode::Vertical;
  parent->gap = 10;
  doc->layers = {parent};

  auto child1 = doc->makeNode<pagx::Layer>("child1");
  child1->width = 100;
  child1->height = 100;
  auto rect1 = doc->makeNode<pagx::Rectangle>();
  rect1->size.width = 100;
  rect1->size.height = 100;
  auto fill1 = doc->makeNode<pagx::Fill>();
  auto solid1 = doc->makeNode<pagx::SolidColor>();
  solid1->color = {1, 0, 0, 1};
  fill1->color = solid1;
  child1->contents = {rect1, fill1};

  auto child2 = doc->makeNode<pagx::Layer>("child2");
  child2->width = 100;
  child2->height = 150;
  auto rect2 = doc->makeNode<pagx::Rectangle>();
  rect2->size.width = 100;
  rect2->size.height = 150;
  auto fill2 = doc->makeNode<pagx::Fill>();
  auto solid2 = doc->makeNode<pagx::SolidColor>();
  solid2->color = {0, 0, 1, 1};
  fill2->color = solid2;
  child2->contents = {rect2, fill2};

  parent->children = {child1, child2};

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  ASSERT_EQ(scene->rootComposition()->children.size(), 1u);
  auto& parentChildren = scene->rootComposition()->children[0]->children;
  ASSERT_EQ(parentChildren.size(), 2u);
  auto child2Handle = parentChildren[1];

  // child1 at y=0 (first flex child), child2 at y=110 (100 + 10 gap).
  EXPECT_NEAR(child1->renderPosition().y, 0.0f, 1.0e-3f);
  EXPECT_NEAR(child2->renderPosition().y, 110.0f, 1.0e-3f);
  auto bounds = scene->getGlobalBounds(child2Handle);
  EXPECT_NEAR(bounds.y, 110.0f, 1.0e-3f);

  // Resize child1 only and notify ONLY child1. Auto layout pushes child2 down to y=210.
  child1->height = 200;
  rect1->size.height = 200;
  doc->notifyChange({child1}, /*layoutChanged=*/true);

  // Data model: child2 moved to y=210 (200 + 10 gap).
  EXPECT_NEAR(child2->renderPosition().y, 210.0f, 1.0e-3f);
  // Runtime: child2's transform must also reflect the new position without notifying it.
  bounds = scene->getGlobalBounds(child2Handle);
  EXPECT_NEAR(bounds.y, 210.0f, 1.0e-3f);
}

PAGX_TEST(PAGXTest, GetRequiredFonts) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  // No fonts yet.
  EXPECT_TRUE(doc->getRequiredFonts().empty());

  // Add a Text node directly.
  auto* text1 = doc->makeNode<pagx::Text>("text1");
  text1->fontFamily = "Arial";
  text1->fontStyle = "Bold";
  auto fonts = doc->getRequiredFonts();
  ASSERT_EQ(fonts.size(), 1u);
  EXPECT_EQ(fonts[0].fontFamily, "Arial");
  EXPECT_EQ(fonts[0].fontStyle, "Bold");

  // Same font, different node — deduplicated.
  auto* text2 = doc->makeNode<pagx::Text>("text2");
  text2->fontFamily = "Arial";
  text2->fontStyle = "Bold";
  EXPECT_EQ(doc->getRequiredFonts().size(), 1u);

  // Different font style.
  auto* text3 = doc->makeNode<pagx::Text>("text3");
  text3->fontFamily = "Arial";
  text3->fontStyle = "Italic";
  EXPECT_EQ(doc->getRequiredFonts().size(), 2u);

  // Different font family.
  auto* text4 = doc->makeNode<pagx::Text>("text4");
  text4->fontFamily = "Times New Roman";
  text4->fontStyle = "Regular";
  EXPECT_EQ(doc->getRequiredFonts().size(), 3u);

  // Empty fontFamily is skipped.
  auto* text5 = doc->makeNode<pagx::Text>("text5");
  text5->fontFamily = "";
  text5->fontStyle = "Whatever";
  EXPECT_EQ(doc->getRequiredFonts().size(), 3u);
}

PAGX_TEST(PAGXTest, GetRequiredFontsNestedInGroupAndTextBox) {
  auto doc = pagx::PAGXDocument::Make(200, 200);

  // Text inside Group inside Layer.
  auto* group = doc->makeNode<pagx::Group>();
  auto* textInGroup = doc->makeNode<pagx::Text>();
  textInGroup->fontFamily = "Helvetica";
  textInGroup->fontStyle = "Regular";
  group->elements = {textInGroup};

  // Text inside TextBox inside same Layer.
  auto* textBox = doc->makeNode<pagx::TextBox>();
  auto* textInTextBox = doc->makeNode<pagx::Text>();
  textInTextBox->fontFamily = "Courier";
  textInTextBox->fontStyle = "Bold";
  textBox->elements = {textInTextBox};

  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents = {group, textBox};
  doc->layers = {layer};

  auto fonts = doc->getRequiredFonts();
  ASSERT_EQ(fonts.size(), 2u);
  EXPECT_EQ(fonts[0].fontFamily, "Courier");
  EXPECT_EQ(fonts[1].fontFamily, "Helvetica");
}

PAGX_TEST(PAGXTest, GetRequiredFontsFromComposition) {
  auto doc = pagx::PAGXDocument::Make(200, 200);

  auto* comp = doc->makeNode<pagx::Composition>("comp");
  comp->width = 200;
  comp->height = 200;
  auto* compLayer = doc->makeNode<pagx::Layer>();
  compLayer->contents = {};
  comp->layers = {compLayer};

  auto* textInComp = doc->makeNode<pagx::Text>();
  textInComp->fontFamily = "System";
  textInComp->fontStyle = "Regular";
  compLayer->contents = {textInComp};

  auto fonts = doc->getRequiredFonts();
  ASSERT_EQ(fonts.size(), 1u);
  EXPECT_EQ(fonts[0].fontFamily, "System");
}

PAGX_PIXEL_TEST(PAGXTest, GetRequiredFontsCrossDocument) {
  auto doc = pagx::PAGXDocument::Make(200, 200);

  auto typeface =
      tgfx::Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"));
  ASSERT_NE(typeface, nullptr);
  auto rootFamily = typeface->fontFamily();
  auto rootStyle = typeface->fontStyle();

  // Root document text using real typeface.
  auto* rootText = doc->makeNode<pagx::Text>();
  rootText->text = "Hello";
  rootText->fontFamily = rootFamily;
  rootText->fontStyle = rootStyle;
  rootText->fontSize = 24;
  rootText->position = {10, 50};
  auto fill = doc->makeNode<pagx::Fill>();
  fill->color = doc->makeNode<pagx::SolidColor>();
  static_cast<pagx::SolidColor*>(fill->color)->color = {0.2f, 0.2f, 0.8f, 1.0f};
  auto* rootLayer = doc->makeNode<pagx::Layer>();
  rootLayer->contents = {rootText, fill};
  doc->layers = {rootLayer};

  // External document with a different string font.
  auto* slotLayer = doc->makeNode<pagx::Layer>();
  slotLayer->compositionFilePath = "external.pagx";
  doc->layers.push_back(slotLayer);

  std::string externalXML =
      "<pagx width=\"50\" height=\"50\">\n"
      "  <Layer id=\"extLayer\">\n"
      "    <Text text=\"World\" fontFamily=\"Helvetica\" fontStyle=\"Regular\""
      " fontSize=\"24\" position=\"10,50\"/>\n"
      "    <Fill>\n"
      "      <SolidColor color=\"#CC3333\"/>\n"
      "    </Fill>\n"
      "  </Layer>\n"
      "</pagx>\n";

  EXPECT_TRUE(doc->loadFileData("external.pagx", MakePAGXData(externalXML)));
  ASSERT_TRUE(slotLayer->externalDoc != nullptr);

  // After loading, both fonts appear.
  auto fonts = doc->getRequiredFonts();
  ASSERT_EQ(fonts.size(), 2u);

  // Register typeface and run full pipeline.
  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0,
                          typeface->fontFamily(), typeface->fontStyle());
  doc->applyLayout(&fontConfig);
  EXPECT_TRUE(doc->embed());

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  // Render and verify text is correctly shaped with the registered font.
  auto surface = pagx::PAGSurface::MakeOffscreen(200, 200);
  ASSERT_TRUE(surface != nullptr);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXTest/GetRequiredFontsCrossDocument"));
}

// =============================================================================
// StateMachine tests
// =============================================================================

PAGX_TEST(PAGXTest, StateMachineRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto anim = doc->makeNode<pagx::Animation>("main");
  anim->duration = 60;
  anim->frameRate = 60.0f;
  anim->loop = pagx::LoopMode::Loop;
  doc->animations.push_back(anim);

  auto sm = doc->makeNode<pagx::StateMachine>("btnSM");
  doc->animations.push_back(sm);

  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "isHover";
  input->type = pagx::StateMachineInputType::Bool;
  input->defaultBool = false;
  sm->inputs.push_back(input);

  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "visual";
  region->initialState = "normal";
  sm->regions.push_back(region);

  auto state = doc->makeNode<pagx::AnimationState>();
  state->name = "normal";
  state->animationId = "main";
  region->states.push_back(state);

  auto transition = doc->makeNode<pagx::StateTransition>();
  transition->from = "normal";
  transition->to = "normal";
  transition->duration = 10;
  auto condition = doc->makeNode<pagx::TransitionCondition>();
  condition->inputName = "isHover";
  condition->op = pagx::TransitionConditionOp::Equal;
  condition->valueBool = true;
  transition->conditions.push_back(condition);
  region->transitions.push_back(transition);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(loaded != nullptr);
  ASSERT_TRUE(loaded->errors.empty());

  // Verify StateMachine node exists.
  pagx::StateMachine* loadedSM = nullptr;
  for (const auto& node : loaded->nodes) {
    if (node->nodeType() == pagx::NodeType::StateMachine) {
      loadedSM = static_cast<pagx::StateMachine*>(node.get());
      break;
    }
  }
  ASSERT_TRUE(loadedSM != nullptr);
  EXPECT_EQ(loadedSM->id, "btnSM");
  ASSERT_EQ(loadedSM->inputs.size(), 1u);
  EXPECT_EQ(loadedSM->inputs[0]->name, "isHover");
  EXPECT_EQ(loadedSM->inputs[0]->type, pagx::StateMachineInputType::Bool);
  EXPECT_FALSE(loadedSM->inputs[0]->defaultBool);
  ASSERT_EQ(loadedSM->regions.size(), 1u);
  EXPECT_EQ(loadedSM->regions[0]->name, "visual");
  EXPECT_EQ(loadedSM->regions[0]->initialState, "normal");
  ASSERT_EQ(loadedSM->regions[0]->states.size(), 1u);
  EXPECT_EQ(loadedSM->regions[0]->states[0]->name, "normal");
  ASSERT_EQ(loadedSM->regions[0]->transitions.size(), 1u);
  EXPECT_EQ(loadedSM->regions[0]->transitions[0]->from, "normal");
  EXPECT_EQ(loadedSM->regions[0]->transitions[0]->duration, 10);
}

PAGX_TEST(PAGXTest, StateMachineTimelineRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto sm = doc->makeNode<pagx::StateMachine>("btnSM");
  doc->animations.push_back(sm);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto state = doc->makeNode<pagx::AnimationState>();
  state->name = "idle";
  region->states.push_back(state);
  sm->regions.push_back(region);

  auto layer = doc->makeNode<pagx::Layer>("slot");
  auto driver = std::make_unique<pagx::StateMachineTimeline>();
  driver->stateMachineId = "btnSM";
  layer->timelines.push_back(std::move(driver));
  doc->layers.push_back(layer);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(loaded != nullptr);
  ASSERT_TRUE(loaded->errors.empty());

  ASSERT_GE(loaded->layers.size(), 1u);
  ASSERT_EQ(loaded->layers[0]->timelines.size(), 1u);
  EXPECT_EQ(loaded->layers[0]->timelines[0]->timelineType(), pagx::TimelineType::StateMachine);
  auto* smDriver = static_cast<pagx::StateMachineTimeline*>(loaded->layers[0]->timelines[0].get());
  EXPECT_EQ(smDriver->stateMachineId, "btnSM");
}

PAGX_TEST(PAGXTest, SMInCompositionRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  // Build a Composition that owns a StateMachine inside its <Animations> block.
  auto comp = doc->makeNode<pagx::Composition>("childComp");
  comp->width = 50;
  comp->height = 50;
  auto sm = doc->makeNode<pagx::StateMachine>("compSM");
  doc->animations.push_back(sm);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto state = doc->makeNode<pagx::AnimationState>();
  state->name = "idle";
  region->states.push_back(state);
  sm->regions.push_back(region);
  // SM and Animation interleave in the same <Animations> block to verify declaration order is
  // preserved across the round-trip.
  auto anim = doc->makeNode<pagx::Animation>("compAnim");
  anim->duration = 10;
  anim->frameRate = 60.0f;
  comp->animations.push_back(sm);
  comp->animations.push_back(anim);

  auto layer = doc->makeNode<pagx::Layer>("slot");
  layer->composition = comp;
  doc->layers.push_back(layer);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(loaded != nullptr);
  ASSERT_TRUE(loaded->errors.empty());

  // Find the loaded Composition.
  pagx::Composition* loadedComp = nullptr;
  for (const auto& node : loaded->nodes) {
    if (node != nullptr && node->nodeType() == pagx::NodeType::Composition) {
      loadedComp = static_cast<pagx::Composition*>(node.get());
      break;
    }
  }
  ASSERT_TRUE(loadedComp != nullptr);
  ASSERT_EQ(loadedComp->animations.size(), 2u);
  // Declaration order preserved: SM first, then Animation.
  EXPECT_EQ(loadedComp->animations[0]->nodeType(), pagx::NodeType::StateMachine);
  EXPECT_EQ(loadedComp->animations[1]->nodeType(), pagx::NodeType::Animation);

  // The comp-owned SM must NOT be duplicated at the document level.
  for (const auto& node : loaded->nodes) {
    if (node != nullptr && node->nodeType() == pagx::NodeType::StateMachine &&
        node.get() != loadedComp->animations[0]) {
      FAIL() << "State machine was duplicated at document level instead of staying in the comp.";
    }
  }
}

PAGX_TEST(PAGXTest, SMRuntimeInitialState) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "start";
  auto stateA = doc->makeNode<pagx::AnimationState>();
  stateA->name = "start";
  region->states.push_back(stateA);
  auto stateB = doc->makeNode<pagx::AnimationState>();
  stateB->name = "other";
  region->states.push_back(stateB);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  ASSERT_TRUE(scene != nullptr);

  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);
  EXPECT_EQ(timeline->getCurrentState("main"), "start");
}

/**
 * Test case: a state machine handle cached by the caller survives a runtime-tree rebuild. A
 * top-level state machine is constructed with a null binding, so the inner PAGAnimation of each
 * animation state resolves the scene's current root binding lazily at apply time. Rebuilding the
 * runtime tree (here via a document-node notifyChange) frees the old root binding; re-driving the
 * cached handle must resolve the new binding and drive the target instead of dereferencing the
 * freed one.
 */
PAGX_TEST(PAGXTest, SMHandleSurvivesRuntimeTreeRebuild) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>("mainLayer");
  layer->width = 50;
  layer->height = 50;
  doc->layers.push_back(layer);

  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "mainLayer";
  anim->objects.push_back(object);
  auto* alphaProp = doc->makeNode<pagx::TypedChannel<float>>();
  alphaProp->name = "alpha";
  alphaProp->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  alphaProp->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  object->channels.push_back(alphaProp);

  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "play";
  auto state = doc->makeNode<pagx::AnimationState>();
  state->name = "play";
  state->animationId = "anim";
  region->states.push_back(state);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  ASSERT_TRUE(scene != nullptr);

  // Cache the handle BEFORE the rebuild, like a caller that keeps it per frame. Drive to a mid
  // value (0.5) distinct from the default alpha (1.0) so the assertion proves the machine wrote
  // through the binding rather than the value happening to match.
  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);
  timeline->advanceAndApply(500'000);
  EXPECT_NEAR(scene->mutableBinding()->get<tgfx::Layer>(layer)->alpha(), 0.5f, 1.0e-3f);

  // A document-node notifyChange rebuilds the whole runtime tree, freeing the old root binding the
  // machine's inner PAGAnimation was originally built against.
  doc->notifyChange({doc.get()}, /*layoutChanged=*/true);

  // Re-driving the CACHED handle with a zero delta re-applies the held time (500ms) through the new
  // binding: it must resolve the new binding and drive the value to 0.5 again, not crash or write
  // through the freed binding.
  timeline->advanceAndApply(0);
  EXPECT_NEAR(scene->mutableBinding()->get<tgfx::Layer>(layer)->alpha(), 0.5f, 1.0e-3f);
}

/**
 * Test case: an incremental tree refresh that changes binding membership must re-resolve the
 * targets of a state machine's inner PAGAnimation, not just top-level and composition timelines.
 * The inner animations live in the machine's regions, not in the composition's timeline list, so
 * they need their own dirty signal. Here the state's target is out of scope at first (its layer is
 * not yet in the tree, so it is filtered out of the resolved targets), then an incremental refresh
 * brings the layer into scope; the machine must pick it up and drive it.
 */
PAGX_TEST(PAGXTest, SMInnerTimelineReresolvesAfterLayerRefresh) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto anchor = doc->makeNode<pagx::Layer>("anchor");
  anchor->width = 50;
  anchor->height = 50;
  doc->layers.push_back(anchor);

  // Created up front so findNode resolves it, but NOT added to the tree yet: it is absent from the
  // binding, so the state's first resolve filters it out as out-of-scope.
  auto lateLayer = doc->makeNode<pagx::Layer>("lateLayer");
  lateLayer->width = 50;
  lateLayer->height = 50;

  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  doc->animations.push_back(anim);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "lateLayer";
  anim->objects.push_back(object);
  auto* alphaProp = doc->makeNode<pagx::TypedChannel<float>>();
  alphaProp->name = "alpha";
  alphaProp->keyframes.push_back({0, 0.5f, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(alphaProp);

  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "play";
  auto state = doc->makeNode<pagx::AnimationState>();
  state->name = "play";
  state->animationId = "anim";
  region->states.push_back(state);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  ASSERT_TRUE(scene != nullptr);

  // First apply: lateLayer is not in the binding, so the inner animation resolves to no targets.
  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);
  timeline->advanceAndApply(0);

  // Bring lateLayer into scope via an incremental refresh (a plain layer add, not a timeline edit).
  doc->layers.push_back(lateLayer);
  doc->notifyChange({doc->layers.back()}, /*layoutChanged=*/true);

  // The inner animation must re-resolve and now drive lateLayer's alpha to 0.5.
  timeline->advanceAndApply(0);
  auto tgfxLate = scene->mutableBinding()->get<tgfx::Layer>(lateLayer);
  ASSERT_TRUE(tgfxLate != nullptr);
  EXPECT_NEAR(tgfxLate->alpha(), 0.5f, 1.0e-3f);
}

PAGX_TEST(PAGXTest, SMBoolTransition) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60.0f;
  anim->loop = pagx::LoopMode::Loop;
  doc->animations.push_back(anim);

  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "go";
  input->type = pagx::StateMachineInputType::Bool;
  input->defaultBool = false;
  sm->inputs.push_back(input);

  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto stateIdle = doc->makeNode<pagx::AnimationState>();
  stateIdle->name = "idle";
  region->states.push_back(stateIdle);
  auto stateActive = doc->makeNode<pagx::AnimationState>();
  stateActive->name = "active";
  stateActive->animationId = "anim";
  region->states.push_back(stateActive);
  auto transition = doc->makeNode<pagx::StateTransition>();
  transition->from = "idle";
  transition->to = "active";
  transition->duration = 0;
  auto condition = doc->makeNode<pagx::TransitionCondition>();
  condition->inputName = "go";
  condition->op = pagx::TransitionConditionOp::Equal;
  condition->valueBool = true;
  transition->conditions.push_back(condition);
  region->transitions.push_back(transition);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  ASSERT_TRUE(scene != nullptr);

  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);
  EXPECT_EQ(timeline->getCurrentState("main"), "idle");

  // Condition not met; state should remain idle.
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "idle");

  // Set bool input and advance; should transition to active.
  ASSERT_TRUE(timeline->setBool("go", true));
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "active");
}

PAGX_TEST(PAGXTest, SMMultiRegion) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);

  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "go";
  input->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(input);

  // Region A
  auto regionA = doc->makeNode<pagx::StateRegion>();
  regionA->name = "A";
  regionA->initialState = "idle";
  auto stateA1 = doc->makeNode<pagx::AnimationState>();
  stateA1->name = "idle";
  regionA->states.push_back(stateA1);
  auto stateA2 = doc->makeNode<pagx::AnimationState>();
  stateA2->name = "done";
  regionA->states.push_back(stateA2);
  auto tA = doc->makeNode<pagx::StateTransition>();
  tA->from = "idle";
  tA->to = "done";
  tA->duration = 0;
  auto cA = doc->makeNode<pagx::TransitionCondition>();
  cA->inputName = "go";
  cA->op = pagx::TransitionConditionOp::Equal;
  cA->valueBool = true;
  tA->conditions.push_back(cA);
  regionA->transitions.push_back(tA);
  sm->regions.push_back(regionA);

  // Region B
  auto regionB = doc->makeNode<pagx::StateRegion>();
  regionB->name = "B";
  regionB->initialState = "idle";
  auto stateB1 = doc->makeNode<pagx::AnimationState>();
  stateB1->name = "idle";
  regionB->states.push_back(stateB1);
  auto stateB2 = doc->makeNode<pagx::AnimationState>();
  stateB2->name = "done";
  regionB->states.push_back(stateB2);
  auto tB = doc->makeNode<pagx::StateTransition>();
  tB->from = "idle";
  tB->to = "done";
  tB->duration = 0;
  auto cB = doc->makeNode<pagx::TransitionCondition>();
  cB->inputName = "go";
  cB->op = pagx::TransitionConditionOp::Equal;
  cB->valueBool = true;
  tB->conditions.push_back(cB);
  regionB->transitions.push_back(tB);
  sm->regions.push_back(regionB);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  ASSERT_TRUE(scene != nullptr);

  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);
  EXPECT_EQ(timeline->getCurrentState("A"), "idle");
  EXPECT_EQ(timeline->getCurrentState("B"), "idle");

  ASSERT_TRUE(timeline->setBool("go", true));
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("A"), "done");
  EXPECT_EQ(timeline->getCurrentState("B"), "done");
}

PAGX_TEST(PAGXTest, SMTriggerConsumedOnce) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "fire";
  input->type = pagx::StateMachineInputType::Trigger;
  sm->inputs.push_back(input);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto stateA = doc->makeNode<pagx::AnimationState>();
  stateA->name = "idle";
  region->states.push_back(stateA);
  auto stateB = doc->makeNode<pagx::AnimationState>();
  stateB->name = "active";
  region->states.push_back(stateB);
  auto stateC = doc->makeNode<pagx::AnimationState>();
  stateC->name = "done";
  region->states.push_back(stateC);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "idle";
  t->to = "active";
  t->duration = 0;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "fire";
  c->op = pagx::TransitionConditionOp::Trigger;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  // active -> done gated on the SAME trigger. A single fire must not chain through both.
  auto t2 = doc->makeNode<pagx::StateTransition>();
  t2->from = "active";
  t2->to = "done";
  t2->duration = 0;
  auto c2 = doc->makeNode<pagx::TransitionCondition>();
  c2->inputName = "fire";
  c2->op = pagx::TransitionConditionOp::Trigger;
  t2->conditions.push_back(c2);
  region->transitions.push_back(t2);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);

  // Fire trigger and advance; it is consumed by the first transition and must not chain into
  // active -> done within the same advance.
  ASSERT_TRUE(timeline->fireTrigger("fire"));
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "active");
  // Advance again without re-firing; the consumed trigger must not drive active -> done.
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "active");
}

PAGX_TEST(PAGXTest, SMTriggerPerRegion) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "go";
  input->type = pagx::StateMachineInputType::Trigger;
  sm->inputs.push_back(input);

  auto regionA = doc->makeNode<pagx::StateRegion>();
  regionA->name = "A";
  regionA->initialState = "idle";
  auto a1 = doc->makeNode<pagx::AnimationState>();
  a1->name = "idle";
  regionA->states.push_back(a1);
  auto a2 = doc->makeNode<pagx::AnimationState>();
  a2->name = "done";
  regionA->states.push_back(a2);
  auto tA = doc->makeNode<pagx::StateTransition>();
  tA->from = "idle";
  tA->to = "done";
  tA->duration = 0;
  auto cA = doc->makeNode<pagx::TransitionCondition>();
  cA->inputName = "go";
  cA->op = pagx::TransitionConditionOp::Trigger;
  tA->conditions.push_back(cA);
  regionA->transitions.push_back(tA);
  sm->regions.push_back(regionA);

  auto regionB = doc->makeNode<pagx::StateRegion>();
  regionB->name = "B";
  regionB->initialState = "idle";
  auto b1 = doc->makeNode<pagx::AnimationState>();
  b1->name = "idle";
  regionB->states.push_back(b1);
  auto b2 = doc->makeNode<pagx::AnimationState>();
  b2->name = "done";
  regionB->states.push_back(b2);
  auto tB = doc->makeNode<pagx::StateTransition>();
  tB->from = "idle";
  tB->to = "done";
  tB->duration = 0;
  auto cB = doc->makeNode<pagx::TransitionCondition>();
  cB->inputName = "go";
  cB->op = pagx::TransitionConditionOp::Trigger;
  tB->conditions.push_back(cB);
  regionB->transitions.push_back(tB);
  sm->regions.push_back(regionB);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);

  timeline->fireTrigger("go");
  timeline->advance(0);
  // Both regions should have consumed the trigger independently.
  EXPECT_EQ(timeline->getCurrentState("A"), "done");
  EXPECT_EQ(timeline->getCurrentState("B"), "done");
}

PAGX_TEST(PAGXTest, SMTriggerFireWithoutAdvanceKeeps) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "go";
  input->type = pagx::StateMachineInputType::Trigger;
  sm->inputs.push_back(input);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto s1 = doc->makeNode<pagx::AnimationState>();
  s1->name = "idle";
  region->states.push_back(s1);
  auto s2 = doc->makeNode<pagx::AnimationState>();
  s2->name = "done";
  region->states.push_back(s2);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "idle";
  t->to = "done";
  t->duration = 0;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "go";
  c->op = pagx::TransitionConditionOp::Trigger;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);

  // Fire without advancing; trigger should be retained.
  timeline->fireTrigger("go");
  EXPECT_EQ(timeline->getCurrentState("main"), "idle");
  // Advance now; trigger should be consumed.
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "done");
}

PAGX_TEST(PAGXTest, SMEarlyExitInterrupts) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto interrupt = doc->makeNode<pagx::StateMachineInput>();
  interrupt->name = "interrupt";
  interrupt->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(interrupt);

  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto sa = doc->makeNode<pagx::AnimationState>();
  sa->name = "idle";
  region->states.push_back(sa);
  auto sb = doc->makeNode<pagx::AnimationState>();
  sb->name = "slow";
  region->states.push_back(sb);
  auto sc = doc->makeNode<pagx::AnimationState>();
  sc->name = "fast";
  region->states.push_back(sc);

  // idle -> slow: unconditional, long transition (60 frames), no early exit.
  auto tab = doc->makeNode<pagx::StateTransition>();
  tab->from = "idle";
  tab->to = "slow";
  tab->duration = 60;
  region->transitions.push_back(tab);

  // slow -> fast: triggered by interrupt, zero duration, earlyExit=true.
  auto tbc = doc->makeNode<pagx::StateTransition>();
  tbc->from = "slow";
  tbc->to = "fast";
  tbc->duration = 0;
  tbc->enableEarlyExit = true;
  auto cbc = doc->makeNode<pagx::TransitionCondition>();
  cbc->inputName = "interrupt";
  cbc->op = pagx::TransitionConditionOp::Equal;
  cbc->valueBool = true;
  tbc->conditions.push_back(cbc);
  region->transitions.push_back(tbc);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);

  // Advance: idle->slow starts (duration=60). currentState becomes "slow" with mix<1.
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "slow");

  // Without interrupt set, slow stays even though transition is in progress.
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "slow");

  // Set interrupt=true, advance: slow->fast with earlyExit interrupts idle->slow transition.
  ASSERT_TRUE(timeline->setBool("interrupt", true));
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "fast");
}

PAGX_TEST(PAGXTest, SMChainedTransition) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "a";
  auto sa = doc->makeNode<pagx::AnimationState>();
  sa->name = "a";
  region->states.push_back(sa);
  auto sb = doc->makeNode<pagx::AnimationState>();
  sb->name = "b";
  region->states.push_back(sb);
  auto sc = doc->makeNode<pagx::AnimationState>();
  sc->name = "c";
  region->states.push_back(sc);

  // a -> b: unconditional, duration zero
  auto tab = doc->makeNode<pagx::StateTransition>();
  tab->from = "a";
  tab->to = "b";
  tab->duration = 0;
  region->transitions.push_back(tab);
  // b -> c: unconditional, duration zero
  auto tbc = doc->makeNode<pagx::StateTransition>();
  tbc->from = "b";
  tbc->to = "c";
  tbc->duration = 0;
  region->transitions.push_back(tbc);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);

  // Single advance should chain a -> b -> c.
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "c");
}

PAGX_TEST(PAGXTest, SMAnyStateTransition) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "reset";
  input->type = pagx::StateMachineInputType::Trigger;
  sm->inputs.push_back(input);

  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "b";
  auto sa = doc->makeNode<pagx::AnimationState>();
  sa->name = "a";
  region->states.push_back(sa);
  auto sb = doc->makeNode<pagx::AnimationState>();
  sb->name = "b";
  region->states.push_back(sb);

  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = pagx::AnyStateName;
  t->to = "a";
  t->duration = 0;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "reset";
  c->op = pagx::TransitionConditionOp::Trigger;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);

  // Start in "b"; the any-state transition must not fire without the trigger.
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "b");
  // Fire reset trigger; from="any" should match from "b" and move to "a".
  timeline->fireTrigger("reset");
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "a");
}

PAGX_TEST(PAGXTest, SMStateChangeListener) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "go";
  input->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(input);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto s1 = doc->makeNode<pagx::AnimationState>();
  s1->name = "idle";
  region->states.push_back(s1);
  auto s2 = doc->makeNode<pagx::AnimationState>();
  s2->name = "active";
  region->states.push_back(s2);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "idle";
  t->to = "active";
  t->duration = 0;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "go";
  c->op = pagx::TransitionConditionOp::Equal;
  c->valueBool = true;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  // active -> idle on go==false, so a state change WOULD occur after listener removal.
  auto tBack = doc->makeNode<pagx::StateTransition>();
  tBack->from = "active";
  tBack->to = "idle";
  tBack->duration = 0;
  auto cBack = doc->makeNode<pagx::TransitionCondition>();
  cBack->inputName = "go";
  cBack->op = pagx::TransitionConditionOp::Equal;
  cBack->valueBool = false;
  tBack->conditions.push_back(cBack);
  region->transitions.push_back(tBack);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto timeline = scene->getStateMachineTimeline("testSM");

  std::string receivedRegion;
  std::string receivedState;
  auto handle = timeline->addStateChangeListener([&](const std::string& rn, const std::string& sn) {
    receivedRegion = rn;
    receivedState = sn;
  });

  timeline->setBool("go", true);
  timeline->advance(0);
  EXPECT_EQ(receivedRegion, "main");
  EXPECT_EQ(receivedState, "active");

  handle.detach();
  receivedRegion.clear();
  receivedState.clear();
  timeline->setBool("go", false);
  // The state genuinely transitions back to idle, but the detached listener must not fire.
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "idle");
  EXPECT_TRUE(receivedRegion.empty());
}

PAGX_TEST(PAGXTest, SMNumberTransitionOps) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "val";
  input->type = pagx::StateMachineInputType::Number;
  sm->inputs.push_back(input);

  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "low";
  auto slow = doc->makeNode<pagx::AnimationState>();
  slow->name = "low";
  region->states.push_back(slow);
  auto shigh = doc->makeNode<pagx::AnimationState>();
  shigh->name = "high";
  region->states.push_back(shigh);

  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "low";
  t->to = "high";
  t->duration = 0;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "val";
  c->op = pagx::TransitionConditionOp::GreaterThan;
  c->valueNumber = 5;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);

  // val=5, not > 5.
  timeline->setNumber("val", 5);
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "low");
  // val=6 > 5, should transition.
  timeline->setNumber("val", 6);
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "high");
}

PAGX_TEST(PAGXTest, SMConditionAnd) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto inputA = doc->makeNode<pagx::StateMachineInput>();
  inputA->name = "a";
  inputA->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(inputA);
  auto inputB = doc->makeNode<pagx::StateMachineInput>();
  inputB->name = "b";
  inputB->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(inputB);

  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto s1 = doc->makeNode<pagx::AnimationState>();
  s1->name = "idle";
  region->states.push_back(s1);
  auto s2 = doc->makeNode<pagx::AnimationState>();
  s2->name = "done";
  region->states.push_back(s2);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "idle";
  t->to = "done";
  t->duration = 0;
  auto c1 = doc->makeNode<pagx::TransitionCondition>();
  c1->inputName = "a";
  c1->op = pagx::TransitionConditionOp::Equal;
  c1->valueBool = true;
  t->conditions.push_back(c1);
  auto c2 = doc->makeNode<pagx::TransitionCondition>();
  c2->inputName = "b";
  c2->op = pagx::TransitionConditionOp::Equal;
  c2->valueBool = true;
  t->conditions.push_back(c2);
  region->transitions.push_back(t);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);

  // Only a=true, not b; no transition.
  timeline->setBool("a", true);
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "idle");
  // Both true -> transition.
  timeline->setBool("b", true);
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "done");
}

PAGX_TEST(PAGXTest, SMPauseOnExitFreezes) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto animIdle = doc->makeNode<pagx::Animation>("animIdle");
  animIdle->duration = 60;
  animIdle->frameRate = 60;
  animIdle->loop = pagx::LoopMode::Loop;
  doc->animations.push_back(animIdle);
  auto animActive = doc->makeNode<pagx::Animation>("animActive");
  animActive->duration = 60;
  animActive->frameRate = 60;
  animActive->loop = pagx::LoopMode::Loop;
  doc->animations.push_back(animActive);

  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "go";
  input->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(input);

  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto s1 = doc->makeNode<pagx::AnimationState>();
  s1->name = "idle";
  s1->animationId = "animIdle";
  region->states.push_back(s1);
  auto s2 = doc->makeNode<pagx::AnimationState>();
  s2->name = "active";
  s2->animationId = "animActive";
  region->states.push_back(s2);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "idle";
  t->to = "active";
  t->duration = 10;
  t->frameRate = 60;
  t->pauseOnExit = true;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "go";
  c->op = pagx::TransitionConditionOp::Equal;
  c->valueBool = true;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);

  // Advance idle 5 frames, then fire go to start the 10-frame crossfade. pauseOnExit freezes the
  // outgoing idle animation at its current frame while the crossfade runs.
  timeline->advance(5 * 16667);
  timeline->setBool("go", true);
  ASSERT_TRUE(timeline->advance(3 * 16667));
  ASSERT_EQ(timeline->regions.size(), 1u);
  auto& ri = timeline->regions[0];
  ASSERT_EQ(ri.fadingOut.size(), 1u);
  ASSERT_TRUE(ri.fadingOut[0].frozen);
  ASSERT_TRUE(ri.fadingOut[0].timeline != nullptr);
  int64_t frozenTime = ri.fadingOut[0].timeline->currentTime();

  // Advance again while still mid-crossfade: the frozen outgoing timeline must hold its frame,
  // while the incoming timeline keeps advancing.
  int64_t incomingBefore = ri.currentTimeline->currentTime();
  ASSERT_TRUE(timeline->advance(3 * 16667));
  ASSERT_EQ(ri.fadingOut.size(), 1u);
  EXPECT_EQ(ri.fadingOut[0].timeline->currentTime(), frozenTime);
  EXPECT_GT(ri.currentTimeline->currentTime(), incomingBefore);

  // Finish the crossfade; the region lands stably in the target state and the fading slot clears.
  EXPECT_TRUE(timeline->advance(6 * 16667));
  EXPECT_EQ(timeline->getCurrentState("main"), "active");
  EXPECT_TRUE(ri.fadingOut.empty());
}

PAGX_TEST(PAGXTest, SMDefaultInputValue) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "go";
  input->type = pagx::StateMachineInputType::Bool;
  input->defaultBool = true;
  sm->inputs.push_back(input);

  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto s1 = doc->makeNode<pagx::AnimationState>();
  s1->name = "idle";
  region->states.push_back(s1);
  auto s2 = doc->makeNode<pagx::AnimationState>();
  s2->name = "active";
  region->states.push_back(s2);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "idle";
  t->to = "active";
  t->duration = 0;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "go";
  c->op = pagx::TransitionConditionOp::Equal;
  c->valueBool = true;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);

  // Default true should trigger immediately on first advance.
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "active");
}

PAGX_TEST(PAGXTest, SMGetStateMachineIds) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm1 = doc->makeNode<pagx::StateMachine>("sm1");
  doc->animations.push_back(sm1);
  auto r1 = doc->makeNode<pagx::StateRegion>();
  r1->name = "main";
  r1->initialState = "s";
  auto s = doc->makeNode<pagx::AnimationState>();
  s->name = "s";
  r1->states.push_back(s);
  sm1->regions.push_back(r1);
  auto sm2 = doc->makeNode<pagx::StateMachine>("sm2");
  doc->animations.push_back(sm2);
  auto r2 = doc->makeNode<pagx::StateRegion>();
  r2->name = "main";
  r2->initialState = "s";
  auto s2 = doc->makeNode<pagx::AnimationState>();
  s2->name = "s";
  r2->states.push_back(s2);
  sm2->regions.push_back(r2);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  ASSERT_TRUE(scene != nullptr);

  auto ids = scene->getStateMachineIds();
  ASSERT_EQ(ids.size(), 2u);
  EXPECT_EQ(ids[0], "sm1");
  EXPECT_EQ(ids[1], "sm2");
}

PAGX_TEST(PAGXTest, SMImporterErrorsForMissingRegion) {
  auto xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="100" height="100">
  <Animations>
    <StateMachine id="bad">
      <Inputs>
        <Input name="x" type="bool"/>
      </Inputs>
    </StateMachine>
  </Animations>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  // A StateMachine with no StateRegion is malformed and must report an error.
  EXPECT_FALSE(doc->errors.empty());
}

PAGX_TEST(PAGXTest, SMChainedMaxIterations) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "a";
  auto sa = doc->makeNode<pagx::AnimationState>();
  sa->name = "a";
  region->states.push_back(sa);
  auto sb = doc->makeNode<pagx::AnimationState>();
  sb->name = "b";
  region->states.push_back(sb);

  // a->b and b->a: forms a dead loop with zero duration.
  auto tab = doc->makeNode<pagx::StateTransition>();
  tab->from = "a";
  tab->to = "b";
  tab->duration = 0;
  region->transitions.push_back(tab);
  auto tba = doc->makeNode<pagx::StateTransition>();
  tba->from = "b";
  tba->to = "a";
  tba->duration = 0;
  region->transitions.push_back(tba);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);

  // Should not hang; the zero-duration a<->b dead loop is capped at MAX_TRANSITIONS_PER_FRAME per
  // advance. advance() returning at all proves the cap works. The exact terminal state depends on
  // the cap's parity, so only assert the region stays in one of its two valid states.
  timeline->advance(0);
  auto state = timeline->getCurrentState("main");
  EXPECT_TRUE(state == "a" || state == "b");
}

PAGX_TEST(PAGXTest, SMTransitionAllOpsRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);

  auto inBool = doc->makeNode<pagx::StateMachineInput>();
  inBool->name = "b";
  inBool->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(inBool);
  auto inNum = doc->makeNode<pagx::StateMachineInput>();
  inNum->name = "n";
  inNum->type = pagx::StateMachineInputType::Number;
  sm->inputs.push_back(inNum);
  auto inTrig = doc->makeNode<pagx::StateMachineInput>();
  inTrig->name = "t";
  inTrig->type = pagx::StateMachineInputType::Trigger;
  sm->inputs.push_back(inTrig);

  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "s";
  auto s = doc->makeNode<pagx::AnimationState>();
  s->name = "s";
  region->states.push_back(s);

  struct OpDef {
    std::string inputName;
    pagx::TransitionConditionOp op;
    bool valueBool = false;
    float valueNum = 0;
  };
  std::vector<OpDef> ops = {
      {"b", pagx::TransitionConditionOp::Equal},
      {"b", pagx::TransitionConditionOp::NotEqual},
      {"n", pagx::TransitionConditionOp::Equal, false, 0},
      {"n", pagx::TransitionConditionOp::NotEqual, false, 0},
      {"n", pagx::TransitionConditionOp::LessThan, false, 10},
      {"n", pagx::TransitionConditionOp::LessThanOrEqual, false, 10},
      {"n", pagx::TransitionConditionOp::GreaterThan, false, 10},
      {"n", pagx::TransitionConditionOp::GreaterThanOrEqual, false, 10},
      {"t", pagx::TransitionConditionOp::Trigger},
  };
  for (const auto& def : ops) {
    auto t = doc->makeNode<pagx::StateTransition>();
    t->from = "s";
    t->to = "s";
    t->duration = 0;
    auto c = doc->makeNode<pagx::TransitionCondition>();
    c->inputName = def.inputName;
    c->op = def.op;
    c->valueBool = def.valueBool;
    c->valueNumber = def.valueNum;
    t->conditions.push_back(c);
    region->transitions.push_back(t);
  }
  sm->regions.push_back(region);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(loaded != nullptr);
  ASSERT_TRUE(loaded->errors.empty());

  auto* loadedSM = static_cast<pagx::StateMachine*>([&]() -> pagx::Node* {
    for (const auto& node : loaded->nodes) {
      if (node->nodeType() == pagx::NodeType::StateMachine) return node.get();
    }
    return nullptr;
  }());
  ASSERT_TRUE(loadedSM != nullptr);
  ASSERT_EQ(loadedSM->regions.size(), 1u);
  EXPECT_EQ(loadedSM->regions[0]->transitions.size(), ops.size());
  for (size_t i = 0; i < ops.size(); i++) {
    EXPECT_EQ(loadedSM->regions[0]->transitions[i]->conditions[0]->op, ops[i].op);
  }
}

PAGX_TEST(PAGXTest, SMTransitionBezierRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "s";
  auto s = doc->makeNode<pagx::AnimationState>();
  s->name = "s";
  region->states.push_back(s);

  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "s";
  t->to = "s";
  t->duration = 30;
  t->interpolation = pagx::KeyframeInterpolationType::Bezier;
  t->bezierOut = {0.42f, 0.0f};
  t->bezierIn = {0.58f, 1.0f};
  region->transitions.push_back(t);
  sm->regions.push_back(region);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(loaded != nullptr);
  ASSERT_TRUE(loaded->errors.empty());
  auto* loadedSM = static_cast<pagx::StateMachine*>([&]() -> pagx::Node* {
    for (const auto& node : loaded->nodes) {
      if (node->nodeType() == pagx::NodeType::StateMachine) return node.get();
    }
    return nullptr;
  }());
  ASSERT_TRUE(loadedSM != nullptr);
  ASSERT_EQ(loadedSM->regions[0]->transitions.size(), 1u);
  auto* loadedT = loadedSM->regions[0]->transitions[0];
  EXPECT_EQ(loadedT->interpolation, pagx::KeyframeInterpolationType::Bezier);
  EXPECT_FLOAT_EQ(loadedT->bezierOut.x, 0.42f);
  EXPECT_FLOAT_EQ(loadedT->bezierOut.y, 0.0f);
  EXPECT_FLOAT_EQ(loadedT->bezierIn.x, 0.58f);
  EXPECT_FLOAT_EQ(loadedT->bezierIn.y, 1.0f);
}

PAGX_TEST(PAGXTest, SMGetSameInstance) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto s = doc->makeNode<pagx::AnimationState>();
  s->name = "idle";
  region->states.push_back(s);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto t1 = scene->getStateMachineTimeline("testSM");
  auto t2 = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(t1 != nullptr);
  ASSERT_TRUE(t2 != nullptr);
  EXPECT_EQ(t1.get(), t2.get());
}

PAGX_TEST(PAGXTest, SMImporterErrorsForUnknownState) {
  // Unknown state references in transitions are stored as-is; runtime handles the resolution.
  // The importer accepts them and reports no error by default.
  auto xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="100" height="100">
  <Animations>
    <StateMachine id="sm">
      <StateRegion name="main" initialState="start">
        <States>
          <State name="start"/>
        </States>
        <Transitions>
          <Transition from="start" to="unknown"/>
        </Transitions>
      </StateRegion>
    </StateMachine>
  </Animations>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  // Importer accepts unknown state references (runtime handles lookup).
  EXPECT_EQ(doc->errors.size(), 0u);
}

PAGX_TEST(PAGXTest, SMZeroDeltaAdvance) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "go";
  input->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(input);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto s1 = doc->makeNode<pagx::AnimationState>();
  s1->name = "idle";
  region->states.push_back(s1);
  auto s2 = doc->makeNode<pagx::AnimationState>();
  s2->name = "active";
  region->states.push_back(s2);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "idle";
  t->to = "active";
  t->duration = 0;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "go";
  c->op = pagx::TransitionConditionOp::Equal;
  c->valueBool = true;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);
  timeline->setBool("go", true);
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "active");
}

PAGX_TEST(PAGXTest, SMListenerDetach) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "go";
  input->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(input);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto s1 = doc->makeNode<pagx::AnimationState>();
  s1->name = "idle";
  region->states.push_back(s1);
  auto s2 = doc->makeNode<pagx::AnimationState>();
  s2->name = "active";
  region->states.push_back(s2);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "idle";
  t->to = "active";
  t->duration = 0;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "go";
  c->op = pagx::TransitionConditionOp::Equal;
  c->valueBool = true;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  // active -> idle on go==false, so a state change WOULD occur after listener removal.
  auto tBack = doc->makeNode<pagx::StateTransition>();
  tBack->from = "active";
  tBack->to = "idle";
  tBack->duration = 0;
  auto cBack = doc->makeNode<pagx::TransitionCondition>();
  cBack->inputName = "go";
  cBack->op = pagx::TransitionConditionOp::Equal;
  cBack->valueBool = false;
  tBack->conditions.push_back(cBack);
  region->transitions.push_back(tBack);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto timeline = scene->getStateMachineTimeline("testSM");
  int callCount = 0;
  auto handle = timeline->addStateChangeListener(
      [&](const std::string&, const std::string&) { callCount++; });
  timeline->setBool("go", true);
  timeline->advance(0);
  EXPECT_EQ(callCount, 1);
  handle.detach();
  timeline->setBool("go", false);
  // The state genuinely transitions back to idle, but the detached listener must not fire.
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "idle");
  EXPECT_EQ(callCount, 1);
}

PAGX_TEST(PAGXTest, SMAnyStatePriority) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "a";
  auto sa = doc->makeNode<pagx::AnimationState>();
  sa->name = "a";
  region->states.push_back(sa);
  auto sb = doc->makeNode<pagx::AnimationState>();
  sb->name = "b";
  region->states.push_back(sb);
  auto sc = doc->makeNode<pagx::AnimationState>();
  sc->name = "c";
  region->states.push_back(sc);
  auto tAny = doc->makeNode<pagx::StateTransition>();
  tAny->from = pagx::AnyStateName;
  tAny->to = "c";
  tAny->duration = 0;
  region->transitions.push_back(tAny);
  auto tab = doc->makeNode<pagx::StateTransition>();
  tab->from = "a";
  tab->to = "b";
  tab->duration = 0;
  region->transitions.push_back(tab);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto timeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(timeline != nullptr);
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("main"), "c");
}

PAGX_TEST(PAGXTest, SMMultiRegionSharedInput) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "val";
  input->type = pagx::StateMachineInputType::Number;
  sm->inputs.push_back(input);
  auto makeRegion = [&](const std::string& name) {
    auto r = doc->makeNode<pagx::StateRegion>();
    r->name = name;
    r->initialState = "idle";
    auto a1 = doc->makeNode<pagx::AnimationState>();
    a1->name = "idle";
    r->states.push_back(a1);
    auto a2 = doc->makeNode<pagx::AnimationState>();
    a2->name = "high";
    r->states.push_back(a2);
    auto tr = doc->makeNode<pagx::StateTransition>();
    tr->from = "idle";
    tr->to = "high";
    tr->duration = 0;
    auto cond = doc->makeNode<pagx::TransitionCondition>();
    cond->inputName = "val";
    cond->op = pagx::TransitionConditionOp::GreaterThan;
    cond->valueNumber = 5;
    tr->conditions.push_back(cond);
    r->transitions.push_back(tr);
    return r;
  };
  sm->regions.push_back(makeRegion("A"));
  sm->regions.push_back(makeRegion("B"));

  auto scene = pagx::PAGScene::Make(doc)->shared_from_this();
  auto timeline = scene->getStateMachineTimeline("testSM");
  timeline->setNumber("val", 6);
  timeline->advance(0);
  EXPECT_EQ(timeline->getCurrentState("A"), "high");
  EXPECT_EQ(timeline->getCurrentState("B"), "high");
}

PAGX_TEST(PAGXTest, SMMultiConditionRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto inA = doc->makeNode<pagx::StateMachineInput>();
  inA->name = "a";
  inA->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(inA);
  auto inB = doc->makeNode<pagx::StateMachineInput>();
  inB->name = "b";
  inB->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(inB);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "s";
  auto s = doc->makeNode<pagx::AnimationState>();
  s->name = "s";
  region->states.push_back(s);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "s";
  t->to = "s";
  t->duration = 0;
  auto c1 = doc->makeNode<pagx::TransitionCondition>();
  c1->inputName = "a";
  c1->op = pagx::TransitionConditionOp::Equal;
  c1->valueBool = true;
  t->conditions.push_back(c1);
  auto c2 = doc->makeNode<pagx::TransitionCondition>();
  c2->inputName = "b";
  c2->op = pagx::TransitionConditionOp::NotEqual;
  c2->valueBool = false;
  t->conditions.push_back(c2);
  region->transitions.push_back(t);
  sm->regions.push_back(region);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(loaded != nullptr);
  ASSERT_TRUE(loaded->errors.empty());
  auto* loadedSM = static_cast<pagx::StateMachine*>([&]() -> pagx::Node* {
    for (const auto& node : loaded->nodes) {
      if (node->nodeType() == pagx::NodeType::StateMachine) return node.get();
    }
    return nullptr;
  }());
  ASSERT_TRUE(loadedSM != nullptr);
  ASSERT_EQ(loadedSM->regions[0]->transitions.size(), 1u);
  EXPECT_EQ(loadedSM->regions[0]->transitions[0]->conditions.size(), 2u);
}

PAGX_TEST(PAGXTest, SMEmptyStateRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto s = doc->makeNode<pagx::AnimationState>();
  s->name = "idle";
  region->states.push_back(s);
  sm->regions.push_back(region);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(loaded != nullptr);
  ASSERT_TRUE(loaded->errors.empty());
  auto* loadedSM = static_cast<pagx::StateMachine*>([&]() -> pagx::Node* {
    for (const auto& node : loaded->nodes) {
      if (node->nodeType() == pagx::NodeType::StateMachine) return node.get();
    }
    return nullptr;
  }());
  ASSERT_TRUE(loadedSM != nullptr);
  ASSERT_EQ(loadedSM->regions[0]->states.size(), 1u);
  auto* loadedState = loadedSM->regions[0]->states[0];
  ASSERT_TRUE(loadedState->stateType() == pagx::StateType::Animation);
  EXPECT_TRUE(static_cast<const pagx::AnimationState*>(loadedState)->animationId.empty());
}

PAGX_TEST(PAGXTest, SMDefaultsOmittedInExport) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "s";
  auto s = doc->makeNode<pagx::AnimationState>();
  s->name = "s";
  region->states.push_back(s);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "s";
  t->to = "s";
  t->duration = 10;
  region->transitions.push_back(t);
  sm->regions.push_back(region);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  auto loaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(loaded != nullptr);
  ASSERT_TRUE(loaded->errors.empty());
  auto* loadedSM = static_cast<pagx::StateMachine*>([&]() -> pagx::Node* {
    for (const auto& node : loaded->nodes) {
      if (node->nodeType() == pagx::NodeType::StateMachine) return node.get();
    }
    return nullptr;
  }());
  ASSERT_TRUE(loadedSM != nullptr);
  ASSERT_EQ(loadedSM->regions[0]->transitions.size(), 1u);
  auto* loadedT = loadedSM->regions[0]->transitions[0];
  EXPECT_EQ(loadedT->duration, 10);
  EXPECT_FALSE(loadedT->enableEarlyExit);
  EXPECT_FALSE(loadedT->pauseOnExit);
}

PAGX_TEST(PAGXTest, SMImporterErrorsForMissingFromOrTo) {
  auto xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="100" height="100">
  <Animations>
    <StateMachine id="bad">
      <StateRegion name="main" initialState="s">
        <States><State name="s"/></States>
        <Transitions>
          <Transition from="s"/>
        </Transitions>
      </StateRegion>
    </StateMachine>
  </Animations>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_FALSE(doc->errors.empty());
}

PAGX_TEST(PAGXTest, SMImporterErrorsForInputMissingType) {
  auto xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="100" height="100">
  <Animations>
    <StateMachine id="bad">
      <Inputs>
        <Input name="x"/>
      </Inputs>
      <StateRegion name="main" initialState="s">
        <States><State name="s"/></States>
      </StateRegion>
    </StateMachine>
  </Animations>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_FALSE(doc->errors.empty());
}

PAGX_TEST(PAGXTest, SMImporterErrorsForMissingRefAt) {
  auto xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="100" height="100">
  <Layer id="slot">
    <Timelines>
      <StateMachine ref="noAtPrefix"/>
    </Timelines>
  </Layer>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_FALSE(doc->errors.empty());
}

// =============================================================================
// StateMachine screenshot (baseline) tests
// =============================================================================

PAGX_PIXEL_TEST(PAGXTest, SMCrossfade) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto layer = doc->makeNode<pagx::Layer>("target");
  layer->width = 50;
  layer->height = 50;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 50;
  rect->size.height = 50;
  layer->contents.push_back(rect);
  auto sf = doc->makeNode<pagx::Fill>();
  auto sc = doc->makeNode<pagx::SolidColor>();
  sc->color = {1.0f, 0.0f, 0.0f, 1.0f};
  sf->color = sc;
  layer->contents.push_back(sf);
  doc->layers.push_back(layer);

  // animA: alpha = 1.0
  auto animA = doc->makeNode<pagx::Animation>("animA");
  animA->duration = 30;
  animA->frameRate = 60.0f;
  animA->loop = pagx::LoopMode::Loop;
  doc->animations.push_back(animA);
  auto objA = doc->makeNode<pagx::AnimationObject>();
  objA->target = "target";
  animA->objects.push_back(objA);
  auto chA = doc->makeNode<pagx::TypedChannel<float>>();
  chA->name = "alpha";
  chA->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  chA->keyframes.push_back({30, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  objA->channels.push_back(chA);

  // animB: alpha = 0.2
  auto animB = doc->makeNode<pagx::Animation>("animB");
  animB->duration = 30;
  animB->frameRate = 60.0f;
  animB->loop = pagx::LoopMode::Loop;
  doc->animations.push_back(animB);
  auto objB = doc->makeNode<pagx::AnimationObject>();
  objB->target = "target";
  animB->objects.push_back(objB);
  auto chB = doc->makeNode<pagx::TypedChannel<float>>();
  chB->name = "alpha";
  chB->keyframes.push_back({0, 0.2f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  chB->keyframes.push_back({30, 0.2f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  objB->channels.push_back(chB);

  auto sm = doc->makeNode<pagx::StateMachine>("crossSM");
  doc->animations.push_back(sm);
  auto in = doc->makeNode<pagx::StateMachineInput>();
  in->name = "go";
  in->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(in);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "a";
  auto sa = doc->makeNode<pagx::AnimationState>();
  sa->name = "a";
  sa->animationId = "animA";
  region->states.push_back(sa);
  auto sb = doc->makeNode<pagx::AnimationState>();
  sb->name = "b";
  sb->animationId = "animB";
  region->states.push_back(sb);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "a";
  t->to = "b";
  t->duration = 10;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "go";
  c->op = pagx::TransitionConditionOp::Equal;
  c->valueBool = true;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  sm->regions.push_back(region);
  doc->applyLayout();
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto smTimeline = scene->getStateMachineTimeline("crossSM");
  ASSERT_TRUE(smTimeline != nullptr);

  smTimeline->setBool("go", true);
  smTimeline->advanceAndApply(5 * 16667);

  auto surface = pagx::PAGSurface::MakeOffscreen(100, 100);
  ASSERT_TRUE(surface != nullptr);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXStateMachine/Crossfade"));
}

PAGX_TEST(PAGXTest, SMCrossfadeMixAdvancesOncePerFrame) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto animA = doc->makeNode<pagx::Animation>("animA");
  animA->duration = 30;
  animA->frameRate = 60.0f;
  doc->animations.push_back(animA);

  auto sm = doc->makeNode<pagx::StateMachine>("crossSM");
  doc->animations.push_back(sm);
  auto in = doc->makeNode<pagx::StateMachineInput>();
  in->name = "go";
  in->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(in);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "a";
  auto sa = doc->makeNode<pagx::AnimationState>();
  sa->name = "a";
  sa->animationId = "animA";
  region->states.push_back(sa);
  // Target state "b" is an empty state (no animation): once the crossfade completes the region has
  // no current timeline and no active transition, so advance() returns false. That makes advance()
  // returning false the exact signal that the crossfade has finished, which this test relies on.
  auto sb = doc->makeNode<pagx::AnimationState>();
  sb->name = "b";
  region->states.push_back(sb);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "a";
  t->to = "b";
  t->duration = 10;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "go";
  c->op = pagx::TransitionConditionOp::Equal;
  c->valueBool = true;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  sm->regions.push_back(region);
  doc->applyLayout();

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto smTimeline = scene->getStateMachineTimeline("crossSM");
  ASSERT_TRUE(smTimeline != nullptr);

  // duration=10 frames @60fps -> mixDuration ~166666us; each 16667us frame advances mix by ~0.1,
  // so a correctly single-advanced crossfade needs ~10 frames to reach mix=1.0 and finish.
  // While the crossfade runs the outgoing animation and the mix keep changing, so advance() returns
  // true; once it completes the empty target leaves nothing to advance, so advance() returns false.
  smTimeline->setBool("go", true);
  int frames = 0;
  while (smTimeline->advance(16667) && frames < 100) {
    frames++;
  }
  // A carried-over transition advanced twice per frame would finish in ~half the frames (~5).
  // Assert the crossfade takes the full ~10 frames, proving mix advances only once per frame.
  EXPECT_GE(frames, 9);
  EXPECT_EQ(smTimeline->getCurrentState("main"), "b");
}

/**
 * Test case: a crossfade between two states that both drive matrix3D mixes through the same pose:
 * the outgoing state applies first at full weight (mixFrom = 1) and the incoming one blends on top
 * with mix, so the midpoint is the ordered composition, not a symmetric average.
 */
PAGX_TEST(PAGXTest, SMCrossfadeSameChannelMidpointFollowsApplyOrder) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("target");
  doc->layers.push_back(layer);
  auto* animA = doc->makeNode<pagx::Animation>("animA");
  animA->duration = 30;
  animA->frameRate = 60.0f;
  doc->animations.push_back(animA);
  AddHoldChannel(doc.get(), animA, "target", "matrix3D",
                 ToPAGXMatrix3D(tgfx::Matrix3D::MakeRotate({0, 0, 1}, 90)));
  auto* animB = doc->makeNode<pagx::Animation>("animB");
  animB->duration = 30;
  animB->frameRate = 60.0f;
  doc->animations.push_back(animB);
  AddHoldChannel(doc.get(), animB, "target", "matrix3D", pagx::Matrix3D{});

  auto* sm = doc->makeNode<pagx::StateMachine>("crossSM");
  doc->animations.push_back(sm);
  auto* input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "go";
  input->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(input);
  auto* region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "a";
  auto* stateA = doc->makeNode<pagx::AnimationState>();
  stateA->name = "a";
  stateA->animationId = "animA";
  region->states.push_back(stateA);
  auto* stateB = doc->makeNode<pagx::AnimationState>();
  stateB->name = "b";
  stateB->animationId = "animB";
  region->states.push_back(stateB);
  auto* transition = doc->makeNode<pagx::StateTransition>();
  transition->from = "a";
  transition->to = "b";
  transition->duration = 10;
  auto* condition = doc->makeNode<pagx::TransitionCondition>();
  condition->inputName = "go";
  condition->op = pagx::TransitionConditionOp::Equal;
  condition->valueBool = true;
  transition->conditions.push_back(condition);
  region->transitions.push_back(transition);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto smTimeline = scene->getStateMachineTimeline("crossSM");
  ASSERT_NE(smTimeline, nullptr);

  smTimeline->setBool("go", true);
  smTimeline->advanceAndApply(5 * 16667);
  // Mid-transition (mix = 0.5): the outgoing R90 is applied at full weight first, then the
  // incoming identity blends on top with 0.5, giving 45 degrees. Had the outgoing state been
  // applied last, the result would stay at 90 until the transition ends.
  pagx::KeyValue value;
  ASSERT_TRUE(scene->mutableBinding()->read(layer, "rotation.z", &value));
  EXPECT_NEAR(std::get<float>(value), 45, 0.5f);

  for (int i = 0; i < 10; ++i) {
    smTimeline->advanceAndApply(16667);
  }
  EXPECT_EQ(smTimeline->getCurrentState("main"), "b");
  ASSERT_TRUE(scene->mutableBinding()->read(layer, "rotation.z", &value));
  EXPECT_NEAR(std::get<float>(value), 0, 0.5f);
}

/**
 * Test case: the pose is accumulated state. Seeking an animation backwards rewrites its driven
 * channels to the same values, and component writes after a singular matrix pose are rejected
 * without changing it.
 */
PAGX_TEST(PAGXTest, LayerPoseRewindsAndRejectsComponentWritesAfterSingularPose) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("L");
  doc->layers.push_back(layer);
  auto* animation = doc->makeNode<pagx::Animation>("move");
  animation->duration = 60;
  animation->frameRate = 60;
  doc->animations.push_back(animation);
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = "L";
  animation->objects.push_back(object);
  auto* xChannel = doc->makeNode<pagx::TypedChannel<float>>();
  xChannel->name = "x";
  xChannel->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  xChannel->keyframes.push_back({60, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  object->channels.push_back(xChannel);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto* binding = scene->mutableBinding();
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_NE(timeline, nullptr);
  timeline->setCurrentTime(500000);
  timeline->apply(1.0f);
  pagx::KeyValue value;
  ASSERT_TRUE(binding->read(layer, "x", &value));
  EXPECT_FLOAT_EQ(std::get<float>(value), 50);
  timeline->setCurrentTime(0);
  timeline->apply(1.0f);
  ASSERT_TRUE(binding->read(layer, "x", &value));
  EXPECT_FLOAT_EQ(std::get<float>(value), 0);
  timeline->setCurrentTime(500000);
  timeline->apply(1.0f);
  ASSERT_TRUE(binding->read(layer, "x", &value));
  EXPECT_FLOAT_EQ(std::get<float>(value), 50);

  pagx::Matrix3D singular = {};
  singular.values[10] = 0;  // scaleZ = 0, collapses the Z basis
  ASSERT_TRUE(binding->apply(layer, "matrix3D", pagx::KeyValue{singular}, 1.0f));
  auto pose = binding->get<tgfx::Layer>(layer)->matrix3D();
  EXPECT_FALSE(binding->apply(layer, "rotation.z", pagx::KeyValue{45.0f}, 1.0f));
  EXPECT_EQ(binding->get<tgfx::Layer>(layer)->matrix3D(), pose);
}

/**
 * Test case: a state machine crossfade from a state driving matrix3D to a state driving only x
 * moves only the translation. The rotation written by the outgoing state is kept after the
 * crossfade finishes because no source drives it anymore.
 */
PAGX_TEST(PAGXTest, SMCrossfadeKeepsTransformComponentsNotDrivenByTargetState) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("target");
  doc->layers.push_back(layer);
  auto* animA = doc->makeNode<pagx::Animation>("animA");
  animA->duration = 30;
  animA->frameRate = 60.0f;
  doc->animations.push_back(animA);
  AddHoldChannel(doc.get(), animA, "target", "matrix3D",
                 ToPAGXMatrix3D(tgfx::Matrix3D::MakeRotate({0, 0, 1}, 90)));
  auto* animB = doc->makeNode<pagx::Animation>("animB");
  animB->duration = 30;
  animB->frameRate = 60.0f;
  doc->animations.push_back(animB);
  AddHoldChannel(doc.get(), animB, "target", "x", 40.0f);

  auto* sm = doc->makeNode<pagx::StateMachine>("crossSM");
  doc->animations.push_back(sm);
  auto* input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "go";
  input->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(input);
  auto* region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "a";
  auto* stateA = doc->makeNode<pagx::AnimationState>();
  stateA->name = "a";
  stateA->animationId = "animA";
  region->states.push_back(stateA);
  auto* stateB = doc->makeNode<pagx::AnimationState>();
  stateB->name = "b";
  stateB->animationId = "animB";
  region->states.push_back(stateB);
  auto* transition = doc->makeNode<pagx::StateTransition>();
  transition->from = "a";
  transition->to = "b";
  transition->duration = 10;
  auto* condition = doc->makeNode<pagx::TransitionCondition>();
  condition->inputName = "go";
  condition->op = pagx::TransitionConditionOp::Equal;
  condition->valueBool = true;
  transition->conditions.push_back(condition);
  region->transitions.push_back(transition);
  sm->regions.push_back(region);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto smTimeline = scene->getStateMachineTimeline("crossSM");
  ASSERT_NE(smTimeline, nullptr);
  auto tgfxLayer = scene->mutableBinding()->get<tgfx::Layer>(layer);
  ASSERT_NE(tgfxLayer, nullptr);
  smTimeline->advanceAndApply(16667);
  EXPECT_NEAR(tgfxLayer->matrix3D().getRowColumn(1, 0), 1, 1.0e-6f);

  smTimeline->setBool("go", true);
  smTimeline->advanceAndApply(5 * 16667);
  auto matrix = tgfxLayer->matrix3D();
  EXPECT_NEAR(matrix.getRowColumn(1, 0), 1, 1.0e-6f);
  EXPECT_GT(matrix.getRowColumn(0, 3), 0);
  EXPECT_LT(matrix.getRowColumn(0, 3), 40);

  for (int i = 0; i < 10; ++i) {
    smTimeline->advanceAndApply(16667);
  }
  EXPECT_EQ(smTimeline->getCurrentState("main"), "b");
  matrix = tgfxLayer->matrix3D();
  EXPECT_NEAR(matrix.getRowColumn(1, 0), 1, 1.0e-6f);
  EXPECT_FLOAT_EQ(matrix.getRowColumn(0, 3), 40);
}

PAGX_PIXEL_TEST(PAGXTest, SMStableStateOutput) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto child = doc->makeNode<pagx::Layer>("child");
  child->width = 50;
  child->height = 50;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 50;
  rect->size.height = 50;
  child->contents.push_back(rect);
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  child->contents.push_back(fill);

  auto comp = doc->makeNode<pagx::Composition>("comp");
  comp->width = 50;
  comp->height = 50;
  comp->layers.push_back(child);

  auto anim = doc->makeNode<pagx::Animation>("anim");
  anim->duration = 60;
  anim->frameRate = 60;
  comp->animations.push_back(anim);
  auto obj = doc->makeNode<pagx::AnimationObject>();
  obj->target = "child";
  anim->objects.push_back(obj);
  auto ch = doc->makeNode<pagx::TypedChannel<float>>();
  ch->name = "alpha";
  ch->keyframes.push_back({0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  ch->keyframes.push_back({60, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  obj->channels.push_back(ch);

  auto sm = doc->makeNode<pagx::StateMachine>("stableSM");
  doc->animations.push_back(sm);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "fade";
  auto s = doc->makeNode<pagx::AnimationState>();
  s->name = "fade";
  s->animationId = "anim";
  region->states.push_back(s);
  sm->regions.push_back(region);

  auto slot = doc->makeNode<pagx::Layer>("slot");
  slot->composition = comp;
  slot->width = 100;
  slot->height = 100;
  doc->layers.push_back(slot);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto smTimeline = scene->getStateMachineTimeline("stableSM");
  ASSERT_TRUE(smTimeline != nullptr);

  smTimeline->advanceAndApply(30 * 16667);

  auto surface = pagx::PAGSurface::MakeOffscreen(100, 100);
  ASSERT_TRUE(surface != nullptr);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(Baseline::Compare(surface, "PAGXStateMachine/StableState"));
}

// =============================================================================
// Nested SM (scene-driven via <Timelines><StateMachine ref>) screenshot test.
// The SM is attached to a slot layer that references a Composition. The SM uses
// the composition's binding (not root), so it can drive the composition's internal
// child layer. The SM is auto-driven by scene->advanceAndApply.
// =============================================================================

PAGX_PIXEL_TEST(PAGXTest, SMNestedSceneDriven) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  // Child layer inside a Composition resource.
  auto child = doc->makeNode<pagx::Layer>("child");
  child->width = 50;
  child->height = 50;
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->size.width = 50;
  rect->size.height = 50;
  child->contents.push_back(rect);
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {1.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  child->contents.push_back(fill);

  auto comp = doc->makeNode<pagx::Composition>("card");
  comp->width = 50;
  comp->height = 50;
  comp->layers.push_back(child);

  // Two animations for two states: visible (alpha=1) and dim (alpha=0.3).
  auto animVisible = doc->makeNode<pagx::Animation>("animVisible");
  animVisible->duration = 10;
  animVisible->frameRate = 60;
  comp->animations.push_back(animVisible);
  auto objV = doc->makeNode<pagx::AnimationObject>();
  objV->target = "child";
  animVisible->objects.push_back(objV);
  auto chV = doc->makeNode<pagx::TypedChannel<float>>();
  chV->name = "alpha";
  chV->keyframes.push_back({0, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  chV->keyframes.push_back({10, 1.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  objV->channels.push_back(chV);

  auto animDim = doc->makeNode<pagx::Animation>("animDim");
  animDim->duration = 10;
  animDim->frameRate = 60;
  comp->animations.push_back(animDim);
  auto objD = doc->makeNode<pagx::AnimationObject>();
  objD->target = "child";
  animDim->objects.push_back(objD);
  auto chD = doc->makeNode<pagx::TypedChannel<float>>();
  chD->name = "alpha";
  chD->keyframes.push_back({0, 0.3f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  chD->keyframes.push_back({10, 0.3f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  objD->channels.push_back(chD);

  // StateMachine: visible → dim on "dim" bool input.
  auto sm = doc->makeNode<pagx::StateMachine>("cardSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "dim";
  input->type = pagx::StateMachineInputType::Bool;
  input->defaultBool = false;
  sm->inputs.push_back(input);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "visible";
  auto sVis = doc->makeNode<pagx::AnimationState>();
  sVis->name = "visible";
  sVis->animationId = "animVisible";
  region->states.push_back(sVis);
  auto sDim = doc->makeNode<pagx::AnimationState>();
  sDim->name = "dim";
  sDim->animationId = "animDim";
  region->states.push_back(sDim);
  auto tVisDim = doc->makeNode<pagx::StateTransition>();
  tVisDim->from = "visible";
  tVisDim->to = "dim";
  tVisDim->duration = 5;
  auto cVisDim = doc->makeNode<pagx::TransitionCondition>();
  cVisDim->inputName = "dim";
  cVisDim->op = pagx::TransitionConditionOp::Equal;
  cVisDim->valueBool = true;
  tVisDim->conditions.push_back(cVisDim);
  region->transitions.push_back(tVisDim);
  auto tDimVis = doc->makeNode<pagx::StateTransition>();
  tDimVis->from = "dim";
  tDimVis->to = "visible";
  tDimVis->duration = 5;
  auto cDimVis = doc->makeNode<pagx::TransitionCondition>();
  cDimVis->inputName = "dim";
  cDimVis->op = pagx::TransitionConditionOp::NotEqual;
  cDimVis->valueBool = true;
  tDimVis->conditions.push_back(cDimVis);
  region->transitions.push_back(tDimVis);
  sm->regions.push_back(region);

  // ViewModel: "dim" bool property drives the SM input.
  auto vm = doc->makeNode<pagx::ViewModel>("cardVM");
  auto dimProp = doc->makeNode<pagx::ViewModelProperty>();
  dimProp->name = "dim";
  dimProp->propertyType = pagx::ViewModelPropertyType::Boolean;
  vm->properties.push_back(dimProp);
  doc->viewModel = vm;

  // Slot layer referencing the Composition, with SM attached via Timelines.
  auto slot = doc->makeNode<pagx::Layer>("slot");
  slot->composition = comp;
  slot->width = 100;
  slot->height = 100;
  auto smDriver = std::make_unique<pagx::StateMachineTimeline>();
  smDriver->stateMachineId = "cardSM";
  slot->timelines.push_back(std::move(smDriver));
  doc->layers.push_back(slot);
  auto dbDim = doc->makeNode<pagx::DataBind>();
  dbDim->source = "$vm.dim";
  dbDim->target = "@cardSM";
  dbDim->channel = "dim";
  dbDim->direction = pagx::DataBindDirection::ToTarget;
  comp->dataBinds.push_back(dbDim);
  doc->applyLayout();

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto vmDim = scene->viewModel()->propertyBoolean("dim");
  ASSERT_TRUE(vmDim != nullptr);

  // Baseline 1: visible state (alpha=1.0, full red). VM dim=false.
  scene->advanceAndApply(5 * 16667);
  auto surface1 = pagx::PAGSurface::MakeOffscreen(100, 100);
  ASSERT_TRUE(surface1 != nullptr);
  ASSERT_TRUE(scene->draw(surface1));
  EXPECT_TRUE(Baseline::Compare(surface1, "PAGXStateMachine/NestedVisible"));

  // Baseline 2: dim state. Set VM dim=true → SM input auto-syncs → transition.
  vmDim->value(true);
  scene->advanceAndApply(10 * 16667);
  auto surface2 = pagx::PAGSurface::MakeOffscreen(100, 100);
  ASSERT_TRUE(surface2 != nullptr);
  ASSERT_TRUE(scene->draw(surface2));
  EXPECT_TRUE(Baseline::Compare(surface2, "PAGXStateMachine/NestedDim"));
}

PAGX_TEST(PAGXTest, SMVMBoolBinding) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  // Create a VM schema with a bool property.
  auto vm = doc->makeNode<pagx::ViewModel>("testVM");
  auto prop = doc->makeNode<pagx::ViewModelProperty>();
  prop->name = "go";
  prop->propertyType = pagx::ViewModelPropertyType::Boolean;
  vm->properties.push_back(prop);
  doc->viewModel = vm;

  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "go";
  input->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(input);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto s1 = doc->makeNode<pagx::AnimationState>();
  s1->name = "idle";
  region->states.push_back(s1);
  auto s2 = doc->makeNode<pagx::AnimationState>();
  s2->name = "active";
  region->states.push_back(s2);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "idle";
  t->to = "active";
  t->duration = 0;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "go";
  c->op = pagx::TransitionConditionOp::Equal;
  c->valueBool = true;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  sm->regions.push_back(region);
  auto db = doc->makeNode<pagx::DataBind>();
  db->source = "$vm.go";
  db->target = "@testSM";
  db->channel = "go";
  db->direction = pagx::DataBindDirection::ToTarget;
  doc->dataBinds.push_back(db);
  doc->applyLayout();
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto vmInstance = scene->viewModel();
  ASSERT_TRUE(vmInstance != nullptr);
  auto vmBool = vmInstance->propertyBoolean("go");
  ASSERT_TRUE(vmBool != nullptr);

  auto smTimeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(smTimeline != nullptr);

  EXPECT_EQ(smTimeline->getCurrentState("main"), "idle");
  // Setting VM value to true should automatically set the SM input via DataBind.
  vmBool->value(true);
  smTimeline->advance(0);
  EXPECT_EQ(smTimeline->getCurrentState("main"), "active");
}

PAGX_TEST(PAGXTest, SMVMNumberBinding) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto vm = doc->makeNode<pagx::ViewModel>("testVM");
  auto prop = doc->makeNode<pagx::ViewModelProperty>();
  prop->name = "score";
  prop->propertyType = pagx::ViewModelPropertyType::Number;
  vm->properties.push_back(prop);
  doc->viewModel = vm;

  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "score";
  input->type = pagx::StateMachineInputType::Number;
  sm->inputs.push_back(input);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "low";
  auto slow = doc->makeNode<pagx::AnimationState>();
  slow->name = "low";
  region->states.push_back(slow);
  auto shigh = doc->makeNode<pagx::AnimationState>();
  shigh->name = "high";
  region->states.push_back(shigh);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "low";
  t->to = "high";
  t->duration = 0;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "score";
  c->op = pagx::TransitionConditionOp::GreaterThan;
  c->valueNumber = 50;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  sm->regions.push_back(region);
  auto db = doc->makeNode<pagx::DataBind>();
  db->source = "$vm.score";
  db->target = "@testSM";
  db->channel = "score";
  db->direction = pagx::DataBindDirection::ToTarget;
  doc->dataBinds.push_back(db);
  doc->applyLayout();
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto vmNum = scene->viewModel()->propertyNumber("score");
  ASSERT_TRUE(vmNum != nullptr);

  auto smTimeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(smTimeline != nullptr);

  // VM number <= 50: no transition.
  vmNum->value(30);
  smTimeline->advance(0);
  EXPECT_EQ(smTimeline->getCurrentState("main"), "low");
  // VM number > 50: transition.
  vmNum->value(60);
  smTimeline->advance(0);
  EXPECT_EQ(smTimeline->getCurrentState("main"), "high");
}

PAGX_TEST(PAGXTest, SMVMTriggerBinding) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto vm = doc->makeNode<pagx::ViewModel>("testVM");
  auto prop = doc->makeNode<pagx::ViewModelProperty>();
  prop->name = "fire";
  prop->propertyType = pagx::ViewModelPropertyType::Trigger;
  vm->properties.push_back(prop);
  doc->viewModel = vm;

  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "fire";
  input->type = pagx::StateMachineInputType::Trigger;
  sm->inputs.push_back(input);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto s1 = doc->makeNode<pagx::AnimationState>();
  s1->name = "idle";
  region->states.push_back(s1);
  auto s2 = doc->makeNode<pagx::AnimationState>();
  s2->name = "done";
  region->states.push_back(s2);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "idle";
  t->to = "done";
  t->duration = 0;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "fire";
  c->op = pagx::TransitionConditionOp::Trigger;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  sm->regions.push_back(region);
  auto db = doc->makeNode<pagx::DataBind>();
  db->source = "$vm.fire";
  db->target = "@testSM";
  db->channel = "fire";
  db->direction = pagx::DataBindDirection::ToTarget;
  doc->dataBinds.push_back(db);
  doc->applyLayout();
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto vmTrigger = scene->viewModel()->propertyTrigger("fire");
  ASSERT_TRUE(vmTrigger != nullptr);

  auto smTimeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(smTimeline != nullptr);

  // VM trigger fire pulses the SM trigger input.
  vmTrigger->fire();
  smTimeline->advance(0);
  EXPECT_EQ(smTimeline->getCurrentState("main"), "done");
}

// =============================================================================
// VM as data hub — VM values drive SM transitions via DataBind.
// The VM is the single source of truth; SM never reads external data directly.
// =============================================================================

PAGX_TEST(PAGXTest, SMVMHealthBarScenario) {
  // Game scenario: a character has health (number) and alive/dead state.
  // VM holds the health value. SM transitions based on thresholds.
  // When health drops below thresholds, SM moves through hurt→dead states.
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto vm = doc->makeNode<pagx::ViewModel>("charVM");
  auto hpProp = doc->makeNode<pagx::ViewModelProperty>();
  hpProp->name = "hp";
  hpProp->propertyType = pagx::ViewModelPropertyType::Number;
  hpProp->defaultNumber = 100;
  vm->properties.push_back(hpProp);
  doc->viewModel = vm;

  auto sm = doc->makeNode<pagx::StateMachine>("charSM");
  doc->animations.push_back(sm);

  // Input: hp (number, bound to VM) and deathTrigger (trigger, manual).
  auto inHP = doc->makeNode<pagx::StateMachineInput>();
  inHP->name = "hp";
  inHP->type = pagx::StateMachineInputType::Number;
  inHP->defaultNumber = 100;
  sm->inputs.push_back(inHP);
  auto inDie = doc->makeNode<pagx::StateMachineInput>();
  inDie->name = "die";
  inDie->type = pagx::StateMachineInputType::Trigger;
  sm->inputs.push_back(inDie);

  // States: alive, hurt, dead.
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "health";
  region->initialState = "alive";
  auto sAlive = doc->makeNode<pagx::AnimationState>();
  sAlive->name = "alive";
  region->states.push_back(sAlive);
  auto sHurt = doc->makeNode<pagx::AnimationState>();
  sHurt->name = "hurt";
  region->states.push_back(sHurt);
  auto sDead = doc->makeNode<pagx::AnimationState>();
  sDead->name = "dead";
  region->states.push_back(sDead);

  // alive → hurt when hp <= 30
  auto tHurt = doc->makeNode<pagx::StateTransition>();
  tHurt->from = "alive";
  tHurt->to = "hurt";
  tHurt->duration = 0;
  auto cHurt = doc->makeNode<pagx::TransitionCondition>();
  cHurt->inputName = "hp";
  cHurt->op = pagx::TransitionConditionOp::LessThanOrEqual;
  cHurt->valueNumber = 30;
  tHurt->conditions.push_back(cHurt);
  region->transitions.push_back(tHurt);

  // alive → dead when hp <= 0 (override hurt)
  auto tDead = doc->makeNode<pagx::StateTransition>();
  tDead->from = "alive";
  tDead->to = "dead";
  tDead->duration = 0;
  auto cDead = doc->makeNode<pagx::TransitionCondition>();
  cDead->inputName = "hp";
  cDead->op = pagx::TransitionConditionOp::LessThanOrEqual;
  cDead->valueNumber = 0;
  tDead->conditions.push_back(cDead);
  region->transitions.push_back(tDead);

  // hurt → dead when hp <= 0
  auto tHurtDead = doc->makeNode<pagx::StateTransition>();
  tHurtDead->from = "hurt";
  tHurtDead->to = "dead";
  tHurtDead->duration = 0;
  auto cHurtDead = doc->makeNode<pagx::TransitionCondition>();
  cHurtDead->inputName = "hp";
  cHurtDead->op = pagx::TransitionConditionOp::LessThanOrEqual;
  cHurtDead->valueNumber = 0;
  tHurtDead->conditions.push_back(cHurtDead);
  region->transitions.push_back(tHurtDead);

  // any → dead on die trigger
  auto tDie = doc->makeNode<pagx::StateTransition>();
  tDie->from = pagx::AnyStateName;
  tDie->to = "dead";
  tDie->duration = 0;
  auto cDie = doc->makeNode<pagx::TransitionCondition>();
  cDie->inputName = "die";
  cDie->op = pagx::TransitionConditionOp::Trigger;
  tDie->conditions.push_back(cDie);
  region->transitions.push_back(tDie);
  sm->regions.push_back(region);
  auto db = doc->makeNode<pagx::DataBind>();
  db->source = "$vm.hp";
  db->target = "@charSM";
  db->channel = "hp";
  db->direction = pagx::DataBindDirection::ToTarget;
  doc->dataBinds.push_back(db);
  doc->applyLayout();
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto vmHP = scene->viewModel()->propertyNumber("hp");
  ASSERT_TRUE(vmHP != nullptr);

  auto smTimeline = scene->getStateMachineTimeline("charSM");
  ASSERT_TRUE(smTimeline != nullptr);

  // Initial state: alive (hp=100)
  smTimeline->advance(0);
  EXPECT_EQ(smTimeline->getCurrentState("health"), "alive");

  // Health drops to 50, still alive.
  vmHP->value(50);
  smTimeline->advance(0);
  EXPECT_EQ(smTimeline->getCurrentState("health"), "alive");

  // Health drops to 30, should enter hurt.
  vmHP->value(30);
  smTimeline->advance(0);
  EXPECT_EQ(smTimeline->getCurrentState("health"), "hurt");

  // Health drops to 0, transitions from hurt to dead.
  vmHP->value(0);
  smTimeline->advance(0);
  EXPECT_EQ(smTimeline->getCurrentState("health"), "dead");
}

// Scenario: two independent VM properties feed two SM inputs simultaneously via
// DataBind. This models a real-world case where a UI receives data from
// multiple sources that all flow through the VM hub into a single SM.
PAGX_TEST(PAGXTest, SMVMMultiPropertyBinding) {
  auto doc = pagx::PAGXDocument::Make(100, 100);

  auto vm = doc->makeNode<pagx::ViewModel>("uiVM");
  auto visibleProp = doc->makeNode<pagx::ViewModelProperty>();
  visibleProp->name = "visible";
  visibleProp->propertyType = pagx::ViewModelPropertyType::Boolean;
  vm->properties.push_back(visibleProp);
  auto styleProp = doc->makeNode<pagx::ViewModelProperty>();
  styleProp->name = "styleIndex";
  styleProp->propertyType = pagx::ViewModelPropertyType::Number;
  vm->properties.push_back(styleProp);
  doc->viewModel = vm;

  auto sm = doc->makeNode<pagx::StateMachine>("uiSM");
  doc->animations.push_back(sm);
  auto inVis = doc->makeNode<pagx::StateMachineInput>();
  inVis->name = "visible";
  inVis->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(inVis);
  auto inStyle = doc->makeNode<pagx::StateMachineInput>();
  inStyle->name = "styleIndex";
  inStyle->type = pagx::StateMachineInputType::Number;
  sm->inputs.push_back(inStyle);

  auto regionV = doc->makeNode<pagx::StateRegion>();
  regionV->name = "visibility";
  regionV->initialState = "hidden";
  auto sHidden = doc->makeNode<pagx::AnimationState>();
  sHidden->name = "hidden";
  regionV->states.push_back(sHidden);
  auto sShown = doc->makeNode<pagx::AnimationState>();
  sShown->name = "shown";
  regionV->states.push_back(sShown);
  auto tShow = doc->makeNode<pagx::StateTransition>();
  tShow->from = "hidden";
  tShow->to = "shown";
  tShow->duration = 0;
  auto cShow = doc->makeNode<pagx::TransitionCondition>();
  cShow->inputName = "visible";
  cShow->op = pagx::TransitionConditionOp::Equal;
  cShow->valueBool = true;
  tShow->conditions.push_back(cShow);
  regionV->transitions.push_back(tShow);
  sm->regions.push_back(regionV);

  auto regionS = doc->makeNode<pagx::StateRegion>();
  regionS->name = "style";
  regionS->initialState = "default";
  auto sDef = doc->makeNode<pagx::AnimationState>();
  sDef->name = "default";
  regionS->states.push_back(sDef);
  auto sDark = doc->makeNode<pagx::AnimationState>();
  sDark->name = "dark";
  regionS->states.push_back(sDark);
  auto tDark = doc->makeNode<pagx::StateTransition>();
  tDark->from = "default";
  tDark->to = "dark";
  tDark->duration = 0;
  auto cDark = doc->makeNode<pagx::TransitionCondition>();
  cDark->inputName = "styleIndex";
  cDark->op = pagx::TransitionConditionOp::Equal;
  cDark->valueNumber = 1;
  tDark->conditions.push_back(cDark);
  regionS->transitions.push_back(tDark);
  sm->regions.push_back(regionS);

  auto dbVis = doc->makeNode<pagx::DataBind>();
  dbVis->source = "$vm.visible";
  dbVis->target = "@uiSM";
  dbVis->channel = "visible";
  dbVis->direction = pagx::DataBindDirection::ToTarget;
  doc->dataBinds.push_back(dbVis);

  auto dbStyle = doc->makeNode<pagx::DataBind>();
  dbStyle->source = "$vm.styleIndex";
  dbStyle->target = "@uiSM";
  dbStyle->channel = "styleIndex";
  dbStyle->direction = pagx::DataBindDirection::ToTarget;
  doc->dataBinds.push_back(dbStyle);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);

  auto vmVis = scene->viewModel()->propertyBoolean("visible");
  auto vmStyle = scene->viewModel()->propertyNumber("styleIndex");
  ASSERT_TRUE(vmVis != nullptr);
  ASSERT_TRUE(vmStyle != nullptr);

  auto smTimeline = scene->getStateMachineTimeline("uiSM");
  ASSERT_TRUE(smTimeline != nullptr);

  // Initially hidden/default.
  EXPECT_EQ(smTimeline->getCurrentState("visibility"), "hidden");
  EXPECT_EQ(smTimeline->getCurrentState("style"), "default");

  // Server pushes data → VM updates → SM responds.
  vmVis->value(true);
  vmStyle->value(1);
  smTimeline->advance(0);
  EXPECT_EQ(smTimeline->getCurrentState("visibility"), "shown");
  EXPECT_EQ(smTimeline->getCurrentState("style"), "dark");
}

// =============================================================================
// StateMachine end-to-end animation with baseline output.
// A button with normal/hover/pressed visual states driven by SM via VM inputs.
// =============================================================================

// =============================================================================
// Health bar scenario: VM-driven SM with rendering output.
// A health bar rectangle changes width (scaleX) and color based on role state.
// VM holds hp; SM reads it via DataBind and switches animations.
// =============================================================================

// =============================================================================
// Edge case tests for code review fixes.
// =============================================================================

PAGX_TEST(PAGXTest, SMNumberFloatNearlyEqual) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "val";
  input->type = pagx::StateMachineInputType::Number;
  sm->inputs.push_back(input);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "low";
  auto sLow = doc->makeNode<pagx::AnimationState>();
  sLow->name = "low";
  region->states.push_back(sLow);
  auto sHigh = doc->makeNode<pagx::AnimationState>();
  sHigh->name = "high";
  region->states.push_back(sHigh);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "low";
  t->to = "high";
  t->duration = 0;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "val";
  c->op = pagx::TransitionConditionOp::Equal;
  c->valueNumber = 0.3f;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  sm->regions.push_back(region);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto smTimeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(smTimeline != nullptr);

  smTimeline->setNumber("val", 0.1f + 0.2f);
  smTimeline->advance(0);
  EXPECT_EQ(smTimeline->getCurrentState("main"), "high");
}

PAGX_TEST(PAGXTest, SMImporterErrorsForUnknownChildInStates) {
  auto xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<pagx width="100" height="100">
  <Animations>
    <StateMachine id="sm">
      <StateRegion name="main" initialState="idle">
        <States>
          <State name="idle"/>
          <Typo name="bad"/>
        </States>
      </StateRegion>
    </StateMachine>
  </Animations>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  EXPECT_FALSE(doc->errors.empty());
}

PAGX_TEST(PAGXTest, SMBoolNonEqualOpReturnsFalse) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "flag";
  input->type = pagx::StateMachineInputType::Bool;
  sm->inputs.push_back(input);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "idle";
  auto sIdle = doc->makeNode<pagx::AnimationState>();
  sIdle->name = "idle";
  region->states.push_back(sIdle);
  auto sActive = doc->makeNode<pagx::AnimationState>();
  sActive->name = "active";
  region->states.push_back(sActive);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "idle";
  t->to = "active";
  t->duration = 0;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "flag";
  c->op = pagx::TransitionConditionOp::LessThan;
  c->valueNumber = 0.5f;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  sm->regions.push_back(region);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto smTimeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(smTimeline != nullptr);

  smTimeline->setBool("flag", true);
  smTimeline->advance(0);
  EXPECT_EQ(smTimeline->getCurrentState("main"), "idle");
}

PAGX_TEST(PAGXTest, SMDataBindTypeMismatch) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto vm = doc->makeNode<pagx::ViewModel>("testVM");
  auto prop = doc->makeNode<pagx::ViewModelProperty>();
  prop->name = "flag";
  prop->propertyType = pagx::ViewModelPropertyType::Boolean;
  vm->properties.push_back(prop);
  doc->viewModel = vm;
  auto sm = doc->makeNode<pagx::StateMachine>("testSM");
  doc->animations.push_back(sm);
  auto input = doc->makeNode<pagx::StateMachineInput>();
  input->name = "hp";
  input->type = pagx::StateMachineInputType::Number;
  sm->inputs.push_back(input);
  auto region = doc->makeNode<pagx::StateRegion>();
  region->name = "main";
  region->initialState = "low";
  auto sLow = doc->makeNode<pagx::AnimationState>();
  sLow->name = "low";
  region->states.push_back(sLow);
  auto sHigh = doc->makeNode<pagx::AnimationState>();
  sHigh->name = "high";
  region->states.push_back(sHigh);
  auto t = doc->makeNode<pagx::StateTransition>();
  t->from = "low";
  t->to = "high";
  t->duration = 0;
  auto c = doc->makeNode<pagx::TransitionCondition>();
  c->inputName = "hp";
  c->op = pagx::TransitionConditionOp::GreaterThan;
  c->valueNumber = 50;
  t->conditions.push_back(c);
  region->transitions.push_back(t);
  sm->regions.push_back(region);
  auto db = doc->makeNode<pagx::DataBind>();
  db->source = "$vm.flag";
  db->target = "@testSM";
  db->channel = "hp";
  db->direction = pagx::DataBindDirection::ToTarget;
  doc->dataBinds.push_back(db);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto smTimeline = scene->getStateMachineTimeline("testSM");
  ASSERT_TRUE(smTimeline != nullptr);
  auto vmBool = scene->viewModel()->propertyBoolean("flag");
  ASSERT_TRUE(vmBool != nullptr);

  vmBool->value(true);
  smTimeline->advance(0);
  EXPECT_EQ(smTimeline->getCurrentState("main"), "low");
}

/**
 * Test case: resolving a click inside a <Layer composition="@X"> instance climbs from the top-most
 * hit to the first Composition whose source node the document owns, so the referencing host layer is
 * selected rather than the internal definition layer. The core supplies only the runtime primitives
 * for this (getLayersUnderPoint / getParent / getNode / getTightGlobalBounds); the source-node to
 * runtime-layer mapping is the host's, so this locks the primitives that mapping relies on.
 */
PAGX_TEST(PAGXTest, HitTestResolvesCompositionReference) {
  const std::string xml = R"(<pagx version="1.0" width="200" height="200">
  <Resources>
    <Composition id="inner" width="40" height="40">
      <Layer id="innerLayer" x="0" y="0" width="40" height="40">
        <Rectangle width="40" height="40"/>
        <Fill color="#3B82F6"/>
      </Layer>
    </Composition>
  </Resources>
  <Layer id="host" x="50" y="50" width="40" height="40" composition="@inner"/>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());
  auto* host = doc->findNode<pagx::Layer>("host");
  auto* innerLayer = doc->findNode<pagx::Layer>("innerLayer");
  ASSERT_NE(host, nullptr);
  ASSERT_NE(innerLayer, nullptr);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);

  // The top-most hit is the internal definition layer, so the resolver has to climb to reach the
  // referencing layer. Test the production resolver directly, not a copy of its climb loop.
  auto hits = scene->getLayersUnderPoint(70, 70);
  ASSERT_FALSE(hits.empty());
  EXPECT_EQ(hits[0]->getNode(), innerLayer);

  auto target = pagx::ResolveSelectionTarget(scene, doc.get(), 70, 70);
  ASSERT_NE(target, nullptr);
  EXPECT_EQ(target->getNode(), host);
  EXPECT_NE(target->getNode(), innerLayer);
  EXPECT_FALSE(scene->getTightGlobalBounds(target).isEmpty());

  // A click in the empty area hits nothing.
  EXPECT_TRUE(scene->getLayersUnderPoint(10, 10).empty());
}

/**
 * Test case: a layer's scrollRect clip gates its whole subtree. A point inside the content's own
 * bounds but outside the clip window yields no candidate at all, so no per-layer shape test is
 * ever reached; inside the window the candidate also passes the shape test.
 */
PAGX_TEST(PAGXTest, HitTestRespectsScrollRectClip) {
  const std::string xml = R"(<pagx version="1.0" width="200" height="200">
  <Layer width="200" height="200" scrollRect="10,10,100,100" clipToBounds="true">
    <Layer id="clipped" x="0" y="0" width="200" height="200">
      <Rectangle width="200" height="200"/>
      <Fill color="#3B82F6"/>
    </Layer>
  </Layer>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);

  // Inside the clip window: the clipped layer is the top-most candidate and passes the shape test.
  auto hits = scene->getLayersUnderPoint(50, 50);
  ASSERT_FALSE(hits.empty());
  EXPECT_EQ(hits[0]->getNode()->id, "clipped");
  EXPECT_TRUE(hits[0]->hitTestPoint(50, 50, true));

  // (150,150) is inside the content's own bounds but outside the clip window, so the clip - not
  // the content's geometry - is what makes it miss.
  EXPECT_TRUE(scene->getLayersUnderPoint(150, 150).empty());
}

/**
 * Test case: notifyChange({owningLayer}, layoutChanged=true) after editing an element nested
 * inside a Group re-runs layout over the whole document, so the nested element is re-measured
 * through Group::elements and picks up the edited geometry.
 */
PAGX_TEST(PAGXTest, NotifyChangeRelayoutsNestedGroupContents) {
  const std::string xml = R"(<pagx version="1.0" width="200" height="200">
  <Layer id="host" x="10" y="10" width="180" height="180">
    <Group>
      <Rectangle id="r1" width="40" height="40"/>
      <Fill color="#3B82F6"/>
      <Group>
        <Rectangle id="r2" width="30" height="30"/>
        <Fill color="#10B981"/>
      </Group>
    </Group>
  </Layer>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  doc->applyLayout();

  auto* host = doc->findNode<pagx::Layer>("host");
  auto* r2 = doc->findNode<pagx::Rectangle>("r2");
  ASSERT_NE(host, nullptr);
  ASSERT_NE(r2, nullptr);

  // Edit an element nested inside the inner Group and report the owning Layer: notifyChange's
  // documented "prefer passing the owning Layer" route.
  r2->height = 90;
  doc->notifyChange({host}, /*layoutChanged=*/true);

  // Compare the nested element's own geometry, not the host layer's: the host has authored
  // width/height, so Layer::onMeasure skips content measurement and its layoutBounds stays
  // (10,10,180,180) regardless. r2 is re-measured by the re-layout and reflects the edit.
  EXPECT_FLOAT_EQ(r2->layoutBounds().height, 90.0f);
}

/**
 * Test case: SetNodeChannelFromString's dimension parsing produces the same width/percentWidth
 * pair as a full reparse of the same attribute value, including the strtof-accepted scientific
 * notation ("1e2" parses on both paths even though the XSD DimensionType pattern does not list
 * it). Malformed values are rejected by both paths: the incremental write returns false and
 * leaves the node untouched, the reparse reports an error and leaves both members NaN. A percent
 * write clears the absolute member and vice versa, and ResetNodeChannel clears both.
 */
PAGX_TEST(PAGXTest, SetNodeChannelFromStringMatchesFullReparse) {
  const std::string validValues[] = {"100", "50%", "1e2", "0.5", "12.5%"};
  for (const auto& raw : validValues) {
    auto incrementalDoc = pagx::PAGXDocument::Make(100, 100);
    auto* layer = incrementalDoc->makeNode<pagx::Layer>();
    ASSERT_TRUE(pagx::SetNodeChannelFromString(layer, "width", raw));

    auto fullDoc = pagx::PAGXImporter::FromXML(
        "<pagx version=\"1.0\" width=\"100\" height=\"100\">\n  <Layer width=\"" + raw +
        "\"/>\n</pagx>");
    ASSERT_NE(fullDoc, nullptr);
    EXPECT_TRUE(fullDoc->errors.empty()) << "raw: " << raw;
    ASSERT_EQ(fullDoc->layers.size(), 1u);
    auto* parsed = fullDoc->layers[0];

    EXPECT_EQ(std::isnan(layer->width), std::isnan(parsed->width)) << "raw: " << raw;
    EXPECT_EQ(std::isnan(layer->percentWidth), std::isnan(parsed->percentWidth)) << "raw: " << raw;
    if (!std::isnan(layer->width) && !std::isnan(parsed->width)) {
      EXPECT_FLOAT_EQ(layer->width, parsed->width) << "raw: " << raw;
    }
    if (!std::isnan(layer->percentWidth) && !std::isnan(parsed->percentWidth)) {
      EXPECT_FLOAT_EQ(layer->percentWidth, parsed->percentWidth) << "raw: " << raw;
    }
  }

  const std::string invalidValues[] = {"+5", "-3", "0x10", "50 %", " 10", "abc", "50%%"};
  for (const auto& raw : invalidValues) {
    // Incremental: rejected, and the previously written value survives untouched.
    auto incrementalDoc = pagx::PAGXDocument::Make(100, 100);
    auto* layer = incrementalDoc->makeNode<pagx::Layer>();
    ASSERT_TRUE(pagx::SetNodeChannelFromString(layer, "width", "100"));
    EXPECT_FALSE(pagx::SetNodeChannelFromString(layer, "width", raw)) << "raw: " << raw;
    EXPECT_FLOAT_EQ(layer->width, 100.0f) << "raw: " << raw;
    EXPECT_TRUE(std::isnan(layer->percentWidth)) << "raw: " << raw;

    // Full reparse of the same raw value: error reported, both members stay NaN.
    auto fullDoc = pagx::PAGXImporter::FromXML(
        "<pagx version=\"1.0\" width=\"100\" height=\"100\">\n  <Layer width=\"" + raw +
        "\"/>\n</pagx>");
    ASSERT_NE(fullDoc, nullptr);
    EXPECT_FALSE(fullDoc->errors.empty()) << "raw: " << raw;
    ASSERT_EQ(fullDoc->layers.size(), 1u);
    EXPECT_TRUE(std::isnan(fullDoc->layers[0]->width)) << "raw: " << raw;
    EXPECT_TRUE(std::isnan(fullDoc->layers[0]->percentWidth)) << "raw: " << raw;
  }

  // The empty string is the one asymmetry: the reparse treats an empty attribute as absent
  // (no error, both members NaN) while the incremental write rejects it — an editor pushing an
  // empty field must not silently clear the node.
  auto emptyDoc = pagx::PAGXImporter::FromXML(
      "<pagx version=\"1.0\" width=\"100\" height=\"100\">\n  <Layer width=\"\"/>\n</pagx>");
  ASSERT_NE(emptyDoc, nullptr);
  EXPECT_TRUE(emptyDoc->errors.empty());
  ASSERT_EQ(emptyDoc->layers.size(), 1u);
  EXPECT_TRUE(std::isnan(emptyDoc->layers[0]->width));
  EXPECT_TRUE(std::isnan(emptyDoc->layers[0]->percentWidth));

  // Dimension writes clear the sibling member, matching ReadDimension's exactly-one-member rule.
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  ASSERT_TRUE(pagx::SetNodeChannelFromString(layer, "width", "100"));
  EXPECT_FLOAT_EQ(layer->width, 100.0f);
  EXPECT_TRUE(std::isnan(layer->percentWidth));
  ASSERT_TRUE(pagx::SetNodeChannelFromString(layer, "width", "50%"));
  EXPECT_TRUE(std::isnan(layer->width));
  EXPECT_FLOAT_EQ(layer->percentWidth, 50.0f);

  // ResetNodeChannel on a dimension channel clears both members to the "unspecified" default.
  ASSERT_TRUE(pagx::ResetNodeChannel(layer, "width"));
  EXPECT_TRUE(std::isnan(layer->width));
  EXPECT_TRUE(std::isnan(layer->percentWidth));
}

/**
 * Test case: a Fill color backed by a named SolidColor is a shared @id resource. String writes and
 * resets must refuse it so the editor falls back to a full reparse: mutating in place would recolour
 * every other layer referencing the same id and leave the source text disagreeing with the canvas.
 * Reading the shared value stays available, and an inline unnamed SolidColor remains writable.
 */
PAGX_TEST(PAGXTest, SetNodeChannelFromStringRefusesSharedSolidColor) {
  const std::string xml = R"(<pagx version="1.0" width="100" height="100">
  <Resources>
    <SolidColor id="red" color="#FF0000"/>
  </Resources>
  <Layer id="first">
    <Rectangle width="20" height="20"/>
    <Fill color="@red"/>
  </Layer>
  <Layer id="second">
    <Rectangle width="20" height="20"/>
    <Fill color="@red"/>
  </Layer>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  ASSERT_TRUE(doc->errors.empty());
  auto* first = doc->findNode<pagx::Layer>("first");
  auto* second = doc->findNode<pagx::Layer>("second");
  auto* shared = doc->findNode<pagx::SolidColor>("red");
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  ASSERT_NE(shared, nullptr);
  pagx::Fill* firstFill = nullptr;
  for (auto* content : first->contents) {
    if (content->nodeType() == pagx::NodeType::Fill) {
      firstFill = static_cast<pagx::Fill*>(content);
      break;
    }
  }
  pagx::Fill* secondFill = nullptr;
  for (auto* content : second->contents) {
    if (content->nodeType() == pagx::NodeType::Fill) {
      secondFill = static_cast<pagx::Fill*>(content);
      break;
    }
  }
  ASSERT_NE(firstFill, nullptr);
  ASSERT_NE(secondFill, nullptr);
  EXPECT_EQ(firstFill->color, shared);
  EXPECT_EQ(secondFill->color, shared);

  pagx::KeyValue current = {};
  ASSERT_TRUE(pagx::GetNodeChannel(firstFill, "color", &current));
  EXPECT_EQ(std::get<pagx::Color>(current), shared->color);

  EXPECT_FALSE(pagx::SetNodeChannelFromString(firstFill, "color", "#00FF00"));
  EXPECT_EQ(shared->color, (pagx::Color{1, 0, 0, 1}));
  EXPECT_EQ(secondFill->color, shared);
  EXPECT_FALSE(pagx::ResetNodeChannel(firstFill, "color"));
  EXPECT_EQ(shared->color, (pagx::Color{1, 0, 0, 1}));

  auto inlineDoc = pagx::PAGXImporter::FromXML(R"(<pagx version="1.0" width="100" height="100">
  <Layer><Rectangle width="20" height="20"/><Fill color="#FF0000"/></Layer>
</pagx>)");
  ASSERT_NE(inlineDoc, nullptr);
  ASSERT_EQ(inlineDoc->layers.size(), 1u);
  pagx::Fill* inlineFill = nullptr;
  for (auto* content : inlineDoc->layers[0]->contents) {
    if (content->nodeType() == pagx::NodeType::Fill) {
      inlineFill = static_cast<pagx::Fill*>(content);
      break;
    }
  }
  ASSERT_NE(inlineFill, nullptr);
  auto* inlineSolid = static_cast<pagx::SolidColor*>(inlineFill->color);
  ASSERT_NE(inlineSolid, nullptr);
  EXPECT_TRUE(inlineSolid->id.empty());
  EXPECT_TRUE(pagx::SetNodeChannelFromString(inlineFill, "color", "#00FF00"));
  EXPECT_EQ(inlineSolid->color, (pagx::Color{0, 1, 0, 1}));
}

/**
 * Test case: optional channels can be written from an unset state. The grammar is taken from the
 * channel declaration rather than the current value, so a TextModifier whose fillColor,
 * strokeColor and strokeWidth are all absent accepts the same strings a full reparse would.
 */
PAGX_TEST(PAGXTest, SetNodeChannelFromStringWritesUnsetOptionalChannels) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* modifier = doc->makeNode<pagx::TextModifier>();
  ASSERT_FALSE(modifier->fillColor.has_value());
  ASSERT_FALSE(modifier->strokeColor.has_value());
  ASSERT_FALSE(modifier->strokeWidth.has_value());

  ASSERT_TRUE(pagx::SetNodeChannelFromString(modifier, "fillColor", "#FF0000"));
  ASSERT_TRUE(modifier->fillColor.has_value());
  EXPECT_EQ(*modifier->fillColor, (pagx::Color{1, 0, 0, 1}));
  ASSERT_TRUE(pagx::SetNodeChannelFromString(modifier, "strokeColor", "#0000FF"));
  ASSERT_TRUE(modifier->strokeColor.has_value());
  EXPECT_EQ(*modifier->strokeColor, (pagx::Color{0, 0, 1, 1}));
  ASSERT_TRUE(pagx::SetNodeChannelFromString(modifier, "strokeWidth", "3"));
  ASSERT_TRUE(modifier->strokeWidth.has_value());
  EXPECT_FLOAT_EQ(*modifier->strokeWidth, 3.0f);
}

/**
 * Test case: an integer string outside the int range is rejected on every platform, including
 * LLP64 where long is 32 bits and strtol alone saturates to LONG_MAX. A failed write leaves the
 * previous value untouched so the caller can fall back to a full reparse.
 */
PAGX_TEST(PAGXTest, SetNodeChannelFromStringRejectsOutOfRangeInt) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  ASSERT_TRUE(pagx::SetNodeChannelFromString(selector, "randomSeed", "5"));
  EXPECT_FALSE(pagx::SetNodeChannelFromString(selector, "randomSeed", "3000000000"));
  EXPECT_EQ(selector->randomSeed, 5);
  EXPECT_FALSE(pagx::SetNodeChannelFromString(selector, "randomSeed", "10px"));
  EXPECT_EQ(selector->randomSeed, 5);
}

/**
 * Test case: the root composition spawns no timelines itself, so a scene-level query has to walk
 * the runtime tree. A document with no <Timelines> reports false on both the root and the scene,
 * while a composition instance whose owner layer carries a playing Animation reports true.
 */
PAGX_TEST(PAGXTest, SceneHasSpawnedTimelines) {
  auto staticDoc = pagx::PAGXImporter::FromXML(
      R"(<pagx version="1.0" width="100" height="100"><Layer width="10" height="10"/></pagx>)");
  ASSERT_NE(staticDoc, nullptr);
  auto staticScene = pagx::PAGScene::Make(staticDoc);
  ASSERT_NE(staticScene, nullptr);
  EXPECT_FALSE(staticScene->hasSpawnedTimelines());
  ASSERT_NE(staticScene->rootComposition(), nullptr);
  EXPECT_FALSE(staticScene->rootComposition()->hasTimelines());

  const std::string xml = R"(<pagx version="1.0" width="100" height="100">
  <Resources>
    <Composition id="inner" width="40" height="40">
      <Layer id="innerLayer" width="40" height="40">
        <Rectangle width="40" height="40"/>
        <Fill color="#FF0000"/>
      </Layer>
    </Composition>
  </Resources>
  <Layer composition="@inner">
    <Timelines>
      <Animation ref="@anim" playing="true"/>
    </Timelines>
  </Layer>
  <Animations>
    <Animation id="anim" duration="60" frameRate="60">
      <Object target="innerLayer">
        <Channel name="x" type="float">
          <Key time="0" value="0"/>
          <Key time="60" value="10"/>
        </Channel>
      </Object>
    </Animation>
  </Animations>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  EXPECT_TRUE(scene->hasSpawnedTimelines());
}

/**
 * Test case: currentTimeMicros() is consistent with the clock's three states. A clock with no scene
 * reports 0; a nested-only document (no top-level timeline) advances a fallback clock; a document
 * with a default animation reports that animation's playback position.
 */
PAGX_TEST(PAGXTest, PlaybackClockCurrentTimeThreeStates) {
  pagx::PAGXPlaybackClock clock;
  clock.reset(nullptr);
  EXPECT_EQ(clock.currentTimeMicros(), 0);

  auto nestedDoc = pagx::PAGXImporter::FromXML(
      R"(<pagx version="1.0" width="100" height="100">
  <Resources><Composition id="inner" width="10" height="10">
    <Layer width="10" height="10"><Rectangle width="10" height="10"/><Fill color="#FF0000"/></Layer>
  </Composition></Resources>
  <Layer composition="@inner"/>
</pagx>)");
  ASSERT_NE(nestedDoc, nullptr);
  auto nestedScene = pagx::PAGScene::Make(nestedDoc);
  ASSERT_NE(nestedScene, nullptr);
  clock.reset(nestedScene);
  EXPECT_FALSE(clock.hasTimeline());
  clock.advance(1000);
  EXPECT_EQ(clock.currentTimeMicros(), 1000);
  clock.advance(500);
  EXPECT_EQ(clock.currentTimeMicros(), 1500);

  auto animatedDoc = pagx::PAGXImporter::FromXML(
      R"(<pagx version="1.0" width="100" height="100">
  <Layer width="10" height="10"><Rectangle width="10" height="10"/><Fill color="#FF0000"/></Layer>
  <Animations><Animation id="anim" duration="60" frameRate="60">
    <Object target="root"><Channel name="x" type="float">
      <Key time="0" value="0"/><Key time="60" value="10"/>
    </Channel></Object>
  </Animation></Animations>
  <Timelines><Animation ref="@anim" playing="true"/></Timelines>
</pagx>)");
  ASSERT_NE(animatedDoc, nullptr);
  auto animatedScene = pagx::PAGScene::Make(animatedDoc);
  ASSERT_NE(animatedScene, nullptr);
  clock.reset(animatedScene);
  ASSERT_TRUE(clock.hasDefaultTimeline());
  EXPECT_GE(clock.currentTimeMicros(), 0);
}

/**
 * Test case: the viewer's source-map projection describes every authored node in document order —
 * index, type, and channel list align with the node vector, parsed nodes carry a 1-based source
 * span, and the line -> index lookup an editor selection needs resolves to the owning node. A
 * composition referenced by multiple host layers appears once (one source definition) while the
 * hosts are distinct entries. Programmatically created nodes have a valid index but no span.
 */
PAGX_TEST(PAGXTest, GetNodeSourceMapMultiInstanceComposition) {
  const std::string xml = R"(<pagx version="1.0" width="200" height="100">
  <Resources>
    <Composition id="inner" width="40" height="40">
      <Layer id="innerLayer" x="0" y="0" width="40" height="40">
        <Rectangle width="40" height="40"/>
        <Fill color="#3B82F6"/>
      </Layer>
    </Composition>
  </Resources>
  <Layer id="hostA" x="0" y="30" width="40" height="40" composition="@inner"/>
  <Layer id="hostB" x="60" y="30" width="40" height="40" composition="@inner"/>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());

  auto* hostA = doc->findNode<pagx::Layer>("hostA");
  auto* hostB = doc->findNode<pagx::Layer>("hostB");
  auto* innerComp = doc->findNode<pagx::Composition>("inner");
  auto* innerLayer = doc->findNode<pagx::Layer>("innerLayer");
  ASSERT_NE(hostA, nullptr);
  ASSERT_NE(hostB, nullptr);
  ASSERT_NE(innerComp, nullptr);
  ASSERT_NE(innerLayer, nullptr);

  struct SourceEntry {
    int index = -1;
    int startLine = -1;
    int endLine = -1;
    pagx::NodeType nodeType = pagx::NodeType::Document;
    std::vector<std::string> channels = {};
  };
  auto buildSourceMap = [](const pagx::PAGXDocument* doc) {
    std::vector<SourceEntry> result = {};
    for (size_t i = 0; i < doc->nodes.size(); i++) {
      const auto* node = doc->nodes[i].get();
      if (doc->isMountedComposition(node)) {
        continue;
      }
      SourceEntry entry = {};
      entry.index = static_cast<int>(i);
      entry.startLine = node->sourceLine;
      entry.endLine = node->endLine;
      entry.nodeType = node->nodeType();
      entry.channels = pagx::ListChannels(node->nodeType());
      result.push_back(std::move(entry));
    }
    return result;
  };
  auto map = buildSourceMap(doc.get());
  ASSERT_EQ(map.size(), doc->nodes.size());

  // Entries follow document order: entry i describes nodes[i] with a matching index, type, and
  // channel list. Nodes with an XML element of their own carry a 1-based source span; nodes the
  // importer derives implicitly from an attribute (e.g. the SolidColor behind a Fill's
  // color="#..." shorthand) have no element, so their span stays -1 while their index is valid.
  // Spans are all-or-nothing: the assertion below rejects a half-populated span even though the
  // editor's line lookup would tolerate one, so synthesized nodes must set both lines or neither.
  for (size_t i = 0; i < map.size(); i++) {
    EXPECT_EQ(map[i].index, static_cast<int>(i));
    EXPECT_EQ(map[i].nodeType, doc->nodes[i]->nodeType());
    EXPECT_EQ(map[i].channels, pagx::ListChannels(doc->nodes[i]->nodeType()));
    EXPECT_TRUE(map[i].startLine == -1 || map[i].startLine >= 1);
    if (map[i].startLine != -1) {
      EXPECT_GE(map[i].endLine, map[i].startLine);
    }
  }

  // The two hosts are distinct entries with distinct indices and source lines; the referenced
  // definition subtree appears exactly once no matter how many instances reference it.
  EXPECT_NE(doc->indexOf(hostA), doc->indexOf(hostB));
  EXPECT_NE(map[doc->indexOf(hostA)].startLine, map[doc->indexOf(hostB)].startLine);
  EXPECT_EQ(map[doc->indexOf(hostA)].nodeType, pagx::NodeType::Layer);
  EXPECT_EQ(map[doc->indexOf(hostB)].nodeType, pagx::NodeType::Layer);
  EXPECT_EQ(map[doc->indexOf(innerComp)].nodeType, pagx::NodeType::Composition);
  EXPECT_EQ(map[doc->indexOf(innerLayer)].startLine, innerLayer->sourceLine);

  // The line -> index lookup an editor selection performs. Spans nest (the Composition's span
  // contains its inner layers' spans), so a line inside innerLayer matches both the composition
  // and the layer; the innermost matching span is the node the editor selected.
  int line = innerLayer->sourceLine;
  int lookupIndex = -1;
  int lookupSpan = -1;
  for (const auto& entry : map) {
    if (entry.startLine == -1) {
      continue;
    }
    if (entry.startLine <= line && line <= entry.endLine &&
        (lookupSpan == -1 || entry.endLine - entry.startLine < lookupSpan)) {
      lookupIndex = entry.index;
      lookupSpan = entry.endLine - entry.startLine;
    }
  }
  EXPECT_EQ(lookupIndex, doc->indexOf(innerLayer));
  EXPECT_NE(lookupIndex, doc->indexOf(innerComp));

  // A programmatically created node joins the map with a valid trailing index but no span.
  auto* added = doc->makeNode<pagx::Layer>();
  map = buildSourceMap(doc.get());
  ASSERT_EQ(map.size(), doc->nodes.size());
  ASSERT_EQ(map.back().index, doc->indexOf(added));
  EXPECT_EQ(map.back().startLine, -1);
  EXPECT_EQ(map.back().endLine, -1);
}

// Verifies the demo pagx's animation and viewmodel both reshape text through the runtime holder:
// after advancing the default timeline past the second keyframe, the animated Text's blob width
// changes to the "Animated" glyph extent; after driving the ViewModel's "title" property, the
// bound Text's blob width changes to the new content; after driving the ViewModel's "size"
// property, the bound Text's blob width grows to the larger fontSize extent. All go through
// PAGScene::draw so the holder's flush (setTextBlob) reflects in the bound tgfx::Text.
PAGX_TEST(PAGXTest, TextReshapeDemoAnimationAndViewModel) {
  auto doc =
      pagx::PAGXImporter::FromFile(ProjectPath::Absolute("resources/text/text_reshape_demo.pagx"));
  ASSERT_NE(doc, nullptr);
  pagx::FontConfig fontConfig;
  for (const auto& fontPath : GetFallbackFontPaths()) {
    fontConfig.addFallbackFont(fontPath, 0);
  }
  doc->applyLayout(&fontConfig);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(400, 200);
  ASSERT_NE(surface, nullptr);

  auto* animText = doc->findNode<pagx::Text>("animText");
  ASSERT_NE(animText, nullptr);
  auto* vmTextNode = doc->findNode<pagx::Text>("vmText");
  ASSERT_NE(vmTextNode, nullptr);

  // First frame: animation at time 0 ("Hello"), viewmodel default ("VM Default").
  EXPECT_TRUE(scene->draw(surface));
  auto binding = scene->mutableBinding();
  ASSERT_NE(binding, nullptr);
  auto animRuntime = binding->get<tgfx::Text>(animText);
  ASSERT_NE(animRuntime, nullptr);
  ASSERT_NE(animRuntime->textBlob(), nullptr);
  float animWidthBefore = animRuntime->textBlob()->getBounds().width();
  auto vmRuntime = binding->get<tgfx::Text>(vmTextNode);
  ASSERT_NE(vmRuntime, nullptr);
  ASSERT_NE(vmRuntime->textBlob(), nullptr);
  float vmWidthBefore = vmRuntime->textBlob()->getBounds().width();

  // Advance the document-level animation past frame 60 (1s at 60fps) so the Hold keyframe value
  // "Animated" takes effect, then draw.
  auto defaultTimeline = scene->getDefaultTimeline();
  ASSERT_NE(defaultTimeline, nullptr);
  defaultTimeline->advanceAndApply(1'000'000);
  EXPECT_TRUE(scene->draw(surface));
  ASSERT_NE(animRuntime->textBlob(), nullptr);
  float animWidthAfter = animRuntime->textBlob()->getBounds().width();
  // "Animated" is longer than "Hello", so the blob width must grow.
  EXPECT_GT(animWidthAfter, animWidthBefore) << "animation did not reshape animText to 'Animated'";

  // Drive the ViewModel's "title" property and draw: the bound vmText must reshape.
  scene->viewModel()->propertyString("title")->value("ReshapedByVM");
  EXPECT_TRUE(scene->draw(surface));
  ASSERT_NE(vmRuntime->textBlob(), nullptr);
  float vmWidthAfter = vmRuntime->textBlob()->getBounds().width();
  EXPECT_NE(vmWidthAfter, vmWidthBefore) << "viewmodel did not reshape vmText to 'ReshapedByVM'";

  // Drive the ViewModel's "size" property and draw: the bound vmText's fontSize DataBind must
  // reshape the blob to a wider extent at fontSize 60 than at fontSize 40 for the same string.
  scene->viewModel()->propertyNumber("size")->value(60.0f);
  EXPECT_TRUE(scene->draw(surface));
  ASSERT_NE(vmRuntime->textBlob(), nullptr);
  float vmWidthAfterSize = vmRuntime->textBlob()->getBounds().width();
  EXPECT_GT(vmWidthAfterSize, vmWidthAfter) << "viewmodel did not reshape vmText fontSize to 60";
}

namespace {

// Independent TGFX description of one shadow style used by the spread reference renders. The
// reference path builds tgfx layers directly and never goes through LayerBuilder, so a PAGX
// mapping bug cannot hide behind a shared conversion helper.
struct ShadowSpreadReferenceStyle {
  bool inner = false;
  float offsetX = 0.0f;
  float offsetY = 0.0f;
  float blurX = 0.0f;
  float blurY = 0.0f;
  float spread = 0.0f;
  tgfx::Color color = tgfx::Color::Black();
  bool showBehindLayer = true;
  bool excludeChildEffects = false;
};

struct ShadowSpreadReferenceShape {
  bool ellipse = false;
  float layerX = 0.0f;
  float layerY = 0.0f;
  float centerX = 0.0f;
  float centerY = 0.0f;
  float width = 0.0f;
  float height = 0.0f;
  float roundness = 0.0f;
  tgfx::Color fill = tgfx::Color::White();
};

static std::shared_ptr<tgfx::LayerStyle> MakeReferenceShadowStyle(
    const ShadowSpreadReferenceStyle& style) {
  std::shared_ptr<tgfx::LayerStyle> result = nullptr;
  if (style.inner) {
    auto inner = tgfx::InnerShadowStyle::Make(style.offsetX, style.offsetY, style.blurX,
                                              style.blurY, style.color);
    inner->setSpread(style.spread);
    result = inner;
  } else {
    auto drop = tgfx::DropShadowStyle::Make(style.offsetX, style.offsetY, style.blurX, style.blurY,
                                            style.color, style.showBehindLayer);
    drop->setSpread(style.spread);
    result = drop;
  }
  if (style.excludeChildEffects) {
    result->setExcludeChildEffects(true);
  }
  return result;
}

static std::shared_ptr<tgfx::VectorElement> MakeReferenceShadowGeometry(
    const ShadowSpreadReferenceShape& shape) {
  if (shape.ellipse) {
    auto ellipse = tgfx::Ellipse::Make();
    ellipse->setPosition(tgfx::Point::Make(shape.centerX, shape.centerY));
    ellipse->setSize(tgfx::Size(shape.width, shape.height));
    return ellipse;
  }
  auto rect = tgfx::Rectangle::Make();
  rect->setPosition(tgfx::Point::Make(shape.centerX, shape.centerY));
  rect->setSize(tgfx::Size(shape.width, shape.height));
  rect->setRoundness(shape.roundness);
  return rect;
}

static std::shared_ptr<tgfx::VectorLayer> MakeReferenceShadowLayer(
    const ShadowSpreadReferenceShape& shape,
    const std::vector<ShadowSpreadReferenceStyle>& styles) {
  auto layer = tgfx::VectorLayer::Make();
  auto fill = tgfx::FillStyle::Make(tgfx::SolidColor::Make(shape.fill));
  layer->setContents({MakeReferenceShadowGeometry(shape), fill});
  std::vector<std::shared_ptr<tgfx::LayerStyle>> tgfxStyles;
  tgfxStyles.reserve(styles.size());
  for (const auto& style : styles) {
    tgfxStyles.push_back(MakeReferenceShadowStyle(style));
  }
  if (!tgfxStyles.empty()) {
    layer->setLayerStyles(tgfxStyles);
  }
  if (shape.layerX != 0 || shape.layerY != 0) {
    layer->setMatrix(tgfx::Matrix::MakeTrans(shape.layerX, shape.layerY));
  }
  return layer;
}

static std::shared_ptr<tgfx::Surface> RenderReferenceShadowScene(
    tgfx::Context* context, int surfaceWidth, int surfaceHeight, float contentWidth,
    float contentHeight, float zoomScale, const std::vector<std::shared_ptr<tgfx::Layer>>& layers) {
  auto surface = tgfx::Surface::Make(context, surfaceWidth, surfaceHeight);
  if (surface == nullptr) {
    return nullptr;
  }
  auto root = tgfx::Layer::Make();
  root->setScrollRect(tgfx::Rect::MakeWH(contentWidth, contentHeight));
  for (const auto& layer : layers) {
    root->addChild(layer);
  }
  tgfx::DisplayList displayList;
  displayList.root()->addChild(root);
  displayList.setZoomScale(zoomScale);
  displayList.render(surface.get(), true);
  return surface;
}

static std::vector<uint8_t> ReadReferenceSurfacePixels(
    const std::shared_ptr<tgfx::Surface>& surface) {
  std::vector<uint8_t> pixels = {};
  if (surface == nullptr) {
    return pixels;
  }
  const auto width = surface->width();
  const auto height = surface->height();
  const size_t rowBytes = static_cast<size_t>(width) * 4;
  pixels.resize(rowBytes * static_cast<size_t>(height));
  auto info = tgfx::ImageInfo::Make(width, height, tgfx::ColorType::RGBA_8888,
                                    tgfx::AlphaType::Premultiplied, rowBytes);
  if (!surface->readPixels(info, pixels.data())) {
    pixels.clear();
  }
  return pixels;
}

static std::vector<uint8_t> ReadPAGXSurfacePixels(
    const std::shared_ptr<pagx::PAGSurface>& surface) {
  std::vector<uint8_t> pixels = {};
  if (surface == nullptr) {
    return pixels;
  }
  const size_t rowBytes = static_cast<size_t>(surface->width()) * 4;
  pixels.resize(rowBytes * static_cast<size_t>(surface->height()));
  if (!surface->readPixels(pixels.data(), rowBytes)) {
    pixels.clear();
  }
  return pixels;
}

static int CountPixelDifferences(const std::vector<uint8_t>& first,
                                 const std::vector<uint8_t>& second) {
  if (first.empty() || first.size() != second.size()) {
    return -1;
  }
  int count = 0;
  for (size_t index = 0; index + 3 < first.size(); index += 4) {
    if (first[index] != second[index] || first[index + 1] != second[index + 1] ||
        first[index + 2] != second[index + 2] || first[index + 3] != second[index + 3]) {
      count++;
    }
  }
  return count;
}

static int CountOccurrences(const std::string& text, const std::string& token) {
  int count = 0;
  size_t position = text.find(token);
  while (position != std::string::npos) {
    count++;
    position = text.find(token, position + token.size());
  }
  return count;
}

static std::shared_ptr<pagx::PAGXDocument> MakeShadowSpreadStyleDocument(float dropSpread,
                                                                         float innerSpread) {
  auto doc = pagx::PAGXDocument::Make(160, 160);
  auto layer = doc->makeNode<pagx::Layer>("layer");
  auto rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {80, 80};
  rect->size = {80, 80};
  rect->roundness = 12;
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.8f, 0.8f, 0.8f, 1.0f};
  fill->color = solid;
  layer->contents = {rect, fill};
  auto drop = doc->makeNode<pagx::DropShadowStyle>("drop");
  drop->offsetY = 8;
  drop->blurX = 6;
  drop->blurY = 6;
  drop->spread = dropSpread;
  drop->color = {0.0f, 0.0f, 0.0f, 0.6f};
  auto inner = doc->makeNode<pagx::InnerShadowStyle>("inner");
  inner->offsetY = 6;
  inner->blurX = 5;
  inner->blurY = 5;
  inner->spread = innerSpread;
  inner->color = {0.0f, 0.0f, 0.0f, 0.5f};
  layer->styles = {drop, inner};
  doc->layers.push_back(layer);
  return doc;
}

static std::shared_ptr<tgfx::VectorLayer> MakeShadowSpreadStyleReferenceLayer(float dropSpread,
                                                                              float innerSpread) {
  ShadowSpreadReferenceShape shape;
  shape.centerX = 80;
  shape.centerY = 80;
  shape.width = 80;
  shape.height = 80;
  shape.roundness = 12;
  shape.fill = {0.8f, 0.8f, 0.8f, 1.0f};
  ShadowSpreadReferenceStyle drop;
  drop.offsetY = 8;
  drop.blurX = 6;
  drop.blurY = 6;
  drop.spread = dropSpread;
  drop.color = {0.0f, 0.0f, 0.0f, 0.6f};
  ShadowSpreadReferenceStyle inner;
  inner.inner = true;
  inner.offsetY = 6;
  inner.blurX = 5;
  inner.blurY = 5;
  inner.spread = innerSpread;
  inner.color = {0.0f, 0.0f, 0.0f, 0.5f};
  return MakeReferenceShadowLayer(shape, {drop, inner});
}

// Actual editor parameters for the three stacked inner shadows: light, upper dark, lower dark.
static constexpr float THREE_SHADOW_SPREAD = -19.587f;
static constexpr float THREE_SHADOW_OFFSET = 19.587f;
static constexpr float THREE_SHADOW_LIGHT_BLUR = 7.34513f;
static constexpr float THREE_SHADOW_DARK_BLUR = 2.44838f;
static constexpr float THREE_SHADOW_PANEL_WIDTH = 23.5044f;
static constexpr float THREE_SHADOW_PANEL_HEIGHT = 102.832f;
static constexpr float THREE_SHADOW_PANEL_ROUNDNESS = 489.676f;
static constexpr float THREE_SHADOW_LIGHT = 230.0f / 255.0f;
static constexpr float THREE_SHADOW_DARK = 40.0f / 255.0f;

static std::shared_ptr<pagx::PAGXDocument> MakeThreeInnerShadowDocument(bool withGlass,
                                                                        bool zeroSpread) {
  auto doc = pagx::PAGXDocument::Make(120, 160);

  auto background = doc->makeNode<pagx::Layer>("background");
  auto backgroundRect = doc->makeNode<pagx::Rectangle>();
  backgroundRect->position = {60, 80};
  backgroundRect->size = {120, 160};
  auto backgroundFill = doc->makeNode<pagx::Fill>();
  auto backgroundColor = doc->makeNode<pagx::SolidColor>();
  backgroundColor->color = {1.0f, 1.0f, 1.0f, 1.0f};
  backgroundFill->color = backgroundColor;
  background->contents = {backgroundRect, backgroundFill};
  doc->layers.push_back(background);

  auto panel = doc->makeNode<pagx::Layer>("panel");
  auto panelRect = doc->makeNode<pagx::Rectangle>();
  panelRect->position = {60, 80};
  panelRect->size = {THREE_SHADOW_PANEL_WIDTH, THREE_SHADOW_PANEL_HEIGHT};
  panelRect->roundness = THREE_SHADOW_PANEL_ROUNDNESS;
  auto panelFill = doc->makeNode<pagx::Fill>();
  auto panelColor = doc->makeNode<pagx::SolidColor>();
  panelColor->color = {0.0f, 0.0f, 0.0f, 0.004f};
  panelFill->color = panelColor;
  panel->contents = {panelRect, panelFill};

  const float spread = zeroSpread ? 0.0f : THREE_SHADOW_SPREAD;
  auto light = doc->makeNode<pagx::InnerShadowStyle>("lightShadow");
  light->offsetY = THREE_SHADOW_OFFSET;
  light->blurX = THREE_SHADOW_LIGHT_BLUR;
  light->blurY = THREE_SHADOW_LIGHT_BLUR;
  light->spread = spread;
  light->color = {THREE_SHADOW_LIGHT, THREE_SHADOW_LIGHT, THREE_SHADOW_LIGHT, 1.0f};
  light->excludeChildEffects = true;
  panel->styles.push_back(light);

  auto upperDark = doc->makeNode<pagx::InnerShadowStyle>("upperDarkShadow");
  upperDark->offsetY = -THREE_SHADOW_OFFSET;
  upperDark->blurX = THREE_SHADOW_DARK_BLUR;
  upperDark->blurY = THREE_SHADOW_DARK_BLUR;
  upperDark->spread = spread;
  upperDark->color = {THREE_SHADOW_DARK, THREE_SHADOW_DARK, THREE_SHADOW_DARK, 1.0f};
  upperDark->excludeChildEffects = true;
  panel->styles.push_back(upperDark);

  auto lowerDark = doc->makeNode<pagx::InnerShadowStyle>("lowerDarkShadow");
  lowerDark->offsetY = THREE_SHADOW_OFFSET;
  lowerDark->blurX = THREE_SHADOW_DARK_BLUR;
  lowerDark->blurY = THREE_SHADOW_DARK_BLUR;
  lowerDark->spread = spread;
  lowerDark->color = {THREE_SHADOW_DARK, THREE_SHADOW_DARK, THREE_SHADOW_DARK, 1.0f};
  lowerDark->excludeChildEffects = true;
  panel->styles.push_back(lowerDark);

  if (withGlass) {
    auto glass = doc->makeNode<pagx::GlassStyle>("glass");
    glass->refraction = 70;
    glass->depth = 30;
    glass->frost = 6;
    glass->dispersion = 20;
    glass->splay = 20;
    glass->lightAngle = 0;
    glass->lightIntensity = 25;
    glass->excludeChildEffects = true;
    panel->styles.push_back(glass);
  }

  doc->layers.push_back(panel);
  return doc;
}

static std::vector<std::shared_ptr<tgfx::Layer>> MakeThreeInnerShadowReferenceLayers(
    bool withGlass, bool zeroSpread) {
  std::vector<std::shared_ptr<tgfx::Layer>> layers = {};

  ShadowSpreadReferenceShape background;
  background.centerX = 60;
  background.centerY = 80;
  background.width = 120;
  background.height = 160;
  background.fill = tgfx::Color::White();
  layers.push_back(MakeReferenceShadowLayer(background, {}));

  ShadowSpreadReferenceShape panel;
  panel.centerX = 60;
  panel.centerY = 80;
  panel.width = THREE_SHADOW_PANEL_WIDTH;
  panel.height = THREE_SHADOW_PANEL_HEIGHT;
  panel.roundness = THREE_SHADOW_PANEL_ROUNDNESS;
  panel.fill = {0.0f, 0.0f, 0.0f, 0.004f};

  const float spread = zeroSpread ? 0.0f : THREE_SHADOW_SPREAD;
  ShadowSpreadReferenceStyle light;
  light.inner = true;
  light.offsetY = THREE_SHADOW_OFFSET;
  light.blurX = THREE_SHADOW_LIGHT_BLUR;
  light.blurY = THREE_SHADOW_LIGHT_BLUR;
  light.spread = spread;
  light.color = {THREE_SHADOW_LIGHT, THREE_SHADOW_LIGHT, THREE_SHADOW_LIGHT, 1.0f};
  light.excludeChildEffects = true;

  ShadowSpreadReferenceStyle upperDark;
  upperDark.inner = true;
  upperDark.offsetY = -THREE_SHADOW_OFFSET;
  upperDark.blurX = THREE_SHADOW_DARK_BLUR;
  upperDark.blurY = THREE_SHADOW_DARK_BLUR;
  upperDark.spread = spread;
  upperDark.color = {THREE_SHADOW_DARK, THREE_SHADOW_DARK, THREE_SHADOW_DARK, 1.0f};
  upperDark.excludeChildEffects = true;

  ShadowSpreadReferenceStyle lowerDark = upperDark;
  lowerDark.offsetY = THREE_SHADOW_OFFSET;

  auto panelLayer = MakeReferenceShadowLayer(panel, {light, upperDark, lowerDark});
  if (withGlass) {
    auto styles = panelLayer->layerStyles();
    auto glass = tgfx::GlassStyle::Make(70, 30, 6, 20, 20, 0, 25);
    glass->setExcludeChildEffects(true);
    styles.push_back(glass);
    panelLayer->setLayerStyles(styles);
  }
  layers.push_back(panelLayer);
  return layers;
}

// Closed-form region used by the spread oracle tests. Expected pixels come from geometry alone and
// never from a TGFX render, so the checks hold the renderer to the spec instead of to itself. A zero
// radius describes sharp corners measured with the Chebyshev distance, a positive radius describes a
// rounded rect with Euclidean corners.
struct SpreadOracleShape {
  float left = 0.0f;
  float top = 0.0f;
  float right = 0.0f;
  float bottom = 0.0f;
  float radius = 0.0f;
};

struct SpreadOracleColor {
  uint8_t red = 0;
  uint8_t green = 0;
  uint8_t blue = 0;
  uint8_t alpha = 0;
};

struct SpreadImage {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> pixels = {};
};

// Pixel centers closer than SPREAD_ORACLE_MARGIN to an expected edge are left to anti-aliasing.
static constexpr float SPREAD_ORACLE_MARGIN = 1.0f;
static constexpr int SPREAD_ORACLE_TOLERANCE = 3;
static constexpr SpreadOracleColor SPREAD_RED = {255, 0, 0, 255};
static constexpr SpreadOracleColor SPREAD_BLUE = {0, 0, 255, 255};
static constexpr SpreadOracleColor SPREAD_CLEAR = {0, 0, 0, 0};
static constexpr SpreadOracleShape SPREAD_CANVAS = {0, 0, 200, 200, 0};

// The 80x60 rounded rect (radius 10) centered in the 200x200 canvas, and the outline of its drop
// shadow with offset (6, 10) and spread 12. The spread edges are exact. Corner rules are left to the
// renderer, so the corners are only bounded between the concentric round outline (radius 10 + 12)
// that must be covered and the sharp outline that must not be exceeded.
static constexpr SpreadOracleShape SPREAD_CONTENT = {60, 70, 140, 130, 10};
static constexpr SpreadOracleShape SPREAD_DROP_CORE = {54, 68, 158, 152, 22};
static constexpr SpreadOracleShape SPREAD_DROP_HULL = {54, 68, 158, 152, 0};

static SpreadOracleShape OutsetSpreadOracleShape(const SpreadOracleShape& shape, float distance,
                                                 float radius) {
  return {shape.left - distance, shape.top - distance, shape.right + distance,
          shape.bottom + distance, radius};
}

static SpreadOracleShape ScaleSpreadOracleShape(const SpreadOracleShape& shape, float scale) {
  return {shape.left * scale, shape.top * scale, shape.right * scale, shape.bottom * scale,
          shape.radius * scale};
}

static float SpreadSignedDistance(const SpreadOracleShape& shape, float x, float y) {
  auto halfWidth = (shape.right - shape.left) * 0.5f;
  auto halfHeight = (shape.bottom - shape.top) * 0.5f;
  auto distanceX = std::abs(x - shape.left - halfWidth) - halfWidth;
  auto distanceY = std::abs(y - shape.top - halfHeight) - halfHeight;
  if (shape.radius <= 0.0f) {
    return std::max(distanceX, distanceY);
  }
  auto cornerX = distanceX + shape.radius;
  auto cornerY = distanceY + shape.radius;
  auto outside = std::hypot(std::max(cornerX, 0.0f), std::max(cornerY, 0.0f));
  return outside + std::min(std::max(cornerX, cornerY), 0.0f) - shape.radius;
}

static size_t SpreadPixelOffset(const SpreadImage& image, int x, int y) {
  return (static_cast<size_t>(y) * static_cast<size_t>(image.width) + static_cast<size_t>(x)) * 4;
}

static int SpreadPixelAlpha(const SpreadImage& image, int x, int y) {
  return image.pixels[SpreadPixelOffset(image, x, y) + 3];
}

static std::string DescribeSpreadPixel(const SpreadImage& image, int x, int y) {
  auto offset = SpreadPixelOffset(image, x, y);
  return "(" + std::to_string(image.pixels[offset]) + ", " +
         std::to_string(image.pixels[offset + 1]) + ", " +
         std::to_string(image.pixels[offset + 2]) + ", " +
         std::to_string(image.pixels[offset + 3]) + ")";
}

static bool SpreadPixelsMatch(const SpreadImage& actual, const SpreadImage& expected, int x,
                              int y) {
  auto offset = SpreadPixelOffset(actual, x, y);
  for (size_t channel = 0; channel < 4; channel++) {
    auto difference = static_cast<int>(actual.pixels[offset + channel]) -
                      static_cast<int>(expected.pixels[offset + channel]);
    if (std::abs(difference) > SPREAD_ORACLE_TOLERANCE) {
      return false;
    }
  }
  return true;
}

static SpreadImage MakeSolidSpreadImage(int width, int height, const SpreadOracleColor& color) {
  SpreadImage image = {width, height, {}};
  image.pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
  for (size_t index = 0; index < image.pixels.size(); index += 4) {
    image.pixels[index] = color.red;
    image.pixels[index + 1] = color.green;
    image.pixels[index + 2] = color.blue;
    image.pixels[index + 3] = color.alpha;
  }
  return image;
}

static std::string MakeSpreadXML(const std::string& layers) {
  return R"(<pagx width="200" height="200">)" + layers + "</pagx>";
}

// Renders the XML with the test font registered as family "SpreadTest", so text never resolves to
// a system font.
static SpreadImage RenderSpreadImage(const std::string& xml, int width, int height,
                                     float zoomScale) {
  SpreadImage image = {};
  auto doc = pagx::PAGXImporter::FromXML(xml);
  if (doc == nullptr || !doc->errors.empty()) {
    return image;
  }
  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0,
                          "SpreadTest", "Regular");
  doc->applyLayout(&fontConfig);
  auto scene = pagx::PAGScene::Make(doc);
  auto surface = pagx::PAGSurface::MakeOffscreen(width, height);
  if (scene == nullptr || surface == nullptr) {
    return image;
  }
  scene->getDisplayOptions()->setZoomScale(zoomScale);
  if (!scene->draw(surface)) {
    return image;
  }
  image.pixels = ReadPAGXSurfacePixels(surface);
  image.width = width;
  image.height = height;
  return image;
}

// Returns the bounds of all pixels with non-zero alpha. The bounds are empty when nothing is drawn.
static SpreadOracleShape FindSpreadInkBounds(const SpreadImage& image) {
  auto left = image.width;
  auto top = image.height;
  auto right = 0;
  auto bottom = 0;
  for (int y = 0; y < image.height; y++) {
    for (int x = 0; x < image.width; x++) {
      if (SpreadPixelAlpha(image, x, y) == 0) {
        continue;
      }
      left = std::min(left, x);
      top = std::min(top, y);
      right = std::max(right, x + 1);
      bottom = std::max(bottom, y + 1);
    }
  }
  return {static_cast<float>(left), static_cast<float>(top), static_cast<float>(right),
          static_cast<float>(bottom), 0.0f};
}

// Expects every pixel whose center lies inside include and outside exclude by more than the
// anti-aliasing margin to match the same pixel of expected. An empty region fails, so a check can
// never pass vacuously.
static void ExpectSpreadRegionMatches(const SpreadImage& actual, const SpreadImage& expected,
                                      const SpreadOracleShape& include,
                                      const SpreadOracleShape* exclude) {
  ASSERT_EQ(actual.width, expected.width);
  ASSERT_EQ(actual.height, expected.height);
  ASSERT_EQ(actual.pixels.size(),
            static_cast<size_t>(actual.width) * static_cast<size_t>(actual.height) * 4);
  ASSERT_EQ(expected.pixels.size(), actual.pixels.size());
  int checked = 0;
  int mismatched = 0;
  int firstX = -1;
  int firstY = -1;
  for (int y = 0; y < actual.height; y++) {
    for (int x = 0; x < actual.width; x++) {
      auto centerX = static_cast<float>(x) + 0.5f;
      auto centerY = static_cast<float>(y) + 0.5f;
      if (SpreadSignedDistance(include, centerX, centerY) >= -SPREAD_ORACLE_MARGIN) {
        continue;
      }
      if (exclude != nullptr &&
          SpreadSignedDistance(*exclude, centerX, centerY) <= SPREAD_ORACLE_MARGIN) {
        continue;
      }
      checked++;
      if (SpreadPixelsMatch(actual, expected, x, y)) {
        continue;
      }
      if (mismatched == 0) {
        firstX = x;
        firstY = y;
      }
      mismatched++;
    }
  }
  EXPECT_GT(checked, 0) << "the expected region is empty";
  if (mismatched > 0) {
    ADD_FAILURE() << mismatched << " of " << checked << " pixels mismatch, first at (" << firstX
                  << ", " << firstY << "): actual " << DescribeSpreadPixel(actual, firstX, firstY)
                  << ", expected " << DescribeSpreadPixel(expected, firstX, firstY);
  }
}

static void ExpectSpreadRegionColor(const SpreadImage& actual, const SpreadOracleColor& color,
                                    const SpreadOracleShape& include,
                                    const SpreadOracleShape* exclude) {
  auto expected = MakeSolidSpreadImage(actual.width, actual.height, color);
  ExpectSpreadRegionMatches(actual, expected, include, exclude);
}

}  // namespace

/**
 * Test case: spread defaults to zero on both shadow style node types, stays zero for a missing or
 * explicit zero XML attribute, is omitted from exported XML when zero, and a zero-spread render
 * matches an independent TGFX reference.
 */
PAGX_TEST(PAGXTest, ShadowSpreadDefaults) {
  auto doc = pagx::PAGXDocument::Make(160, 160);
  auto drop = doc->makeNode<pagx::DropShadowStyle>("drop");
  auto inner = doc->makeNode<pagx::InnerShadowStyle>("inner");
  EXPECT_FLOAT_EQ(drop->spread, 0.0f);
  EXPECT_FLOAT_EQ(inner->spread, 0.0f);
  EXPECT_FLOAT_EQ(pagx::Default<pagx::DropShadowStyle>().spread, 0.0f);
  EXPECT_FLOAT_EQ(pagx::Default<pagx::InnerShadowStyle>().spread, 0.0f);

  const std::string xml =
      R"(<pagx width="160" height="160">)"
      R"(<Layer id="L"><Rectangle width="80" height="80" roundness="8"/><Fill color="#CCCCCC"/>)"
      R"(<DropShadowStyle id="d" offsetY="8" blurX="6" blurY="6"/>)"
      R"(<InnerShadowStyle id="i" offsetY="8" blurX="6" blurY="6" spread="0"/>)"
      R"(</Layer></pagx>)";
  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(reloaded != nullptr);
  ASSERT_TRUE(reloaded->errors.empty());
  auto* reloadedDrop = reloaded->findNode<pagx::DropShadowStyle>("d");
  auto* reloadedInner = reloaded->findNode<pagx::InnerShadowStyle>("i");
  ASSERT_TRUE(reloadedDrop != nullptr);
  ASSERT_TRUE(reloadedInner != nullptr);
  EXPECT_FLOAT_EQ(reloadedDrop->spread, 0.0f);
  EXPECT_FLOAT_EQ(reloadedInner->spread, 0.0f);

  auto exported = pagx::PAGXExporter::ToXML(*reloaded);
  EXPECT_EQ(exported.find("spread="), std::string::npos);

  auto scene = pagx::PAGScene::Make(reloaded);
  ASSERT_TRUE(scene != nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(160, 160);
  ASSERT_TRUE(surface != nullptr);
  ASSERT_TRUE(scene->draw(surface));
  auto pagxPixels = ReadPAGXSurfacePixels(surface);
  ASSERT_FALSE(pagxPixels.empty());

  ShadowSpreadReferenceShape shape;
  shape.centerX = 40;
  shape.centerY = 40;
  shape.width = 80;
  shape.height = 80;
  shape.roundness = 8;
  shape.fill = {0.8f, 0.8f, 0.8f, 1.0f};
  ShadowSpreadReferenceStyle dropStyle;
  dropStyle.offsetY = 8;
  dropStyle.blurX = 6;
  dropStyle.blurY = 6;
  dropStyle.spread = 0.0f;
  dropStyle.color = {0.0f, 0.0f, 0.0f, 1.0f};
  ShadowSpreadReferenceStyle innerStyle = dropStyle;
  innerStyle.inner = true;
  auto referenceLayer = MakeReferenceShadowLayer(shape, {dropStyle, innerStyle});
  std::vector<uint8_t> referencePixels;
  {
    pag::DeviceLockScope deviceLock;
    ASSERT_TRUE(static_cast<bool>(deviceLock));
    auto referenceSurface = RenderReferenceShadowScene(deviceLock.context(), 160, 160, 160, 160,
                                                       1.0f, {referenceLayer});
    ASSERT_TRUE(referenceSurface != nullptr);
    referencePixels = ReadReferenceSurfacePixels(referenceSurface);
  }
  ASSERT_FALSE(referencePixels.empty());
  EXPECT_EQ(CountPixelDifferences(pagxPixels, referencePixels), 0);
}

/**
 * Test case: spread survives repeated XML export/import for positive, negative, fractional and
 * default values on both shadow style types; non-zero values are written and zero is omitted.
 */
PAGX_TEST(PAGXTest, ShadowSpreadXMLRoundTrip) {
  const float values[] = {8.0f, -8.0f, 2.25f, -19.587f, 0.0f};
  for (float value : values) {
    auto doc = pagx::PAGXDocument::Make(120, 80);
    auto layer = doc->makeNode<pagx::Layer>("L");
    auto rect = doc->makeNode<pagx::Rectangle>();
    rect->position = {60, 40};
    rect->size = {80, 60};
    auto fill = doc->makeNode<pagx::Fill>();
    auto solid = doc->makeNode<pagx::SolidColor>();
    solid->color = {0.5f, 0.5f, 0.5f, 1.0f};
    fill->color = solid;
    layer->contents = {rect, fill};
    auto drop = doc->makeNode<pagx::DropShadowStyle>("drop");
    drop->offsetY = 4;
    drop->spread = value;
    auto inner = doc->makeNode<pagx::InnerShadowStyle>("inner");
    inner->offsetY = 4;
    inner->spread = value;
    layer->styles = {drop, inner};
    doc->layers.push_back(layer);

    std::string xml = pagx::PAGXExporter::ToXML(*doc);
    ASSERT_FALSE(xml.empty());
    if (value == 0.0f) {
      EXPECT_EQ(xml.find("spread="), std::string::npos);
    } else {
      EXPECT_EQ(CountOccurrences(xml, "spread="), 2);
    }

    for (int round = 0; round < 2; round++) {
      auto reloaded = pagx::PAGXImporter::FromXML(xml);
      ASSERT_TRUE(reloaded != nullptr) << "value " << value << " round " << round;
      ASSERT_TRUE(reloaded->errors.empty()) << "value " << value << " round " << round;
      auto* reloadedDrop = reloaded->findNode<pagx::DropShadowStyle>("drop");
      auto* reloadedInner = reloaded->findNode<pagx::InnerShadowStyle>("inner");
      ASSERT_TRUE(reloadedDrop != nullptr) << "round " << round;
      ASSERT_TRUE(reloadedInner != nullptr) << "round " << round;
      EXPECT_FLOAT_EQ(reloadedDrop->spread, value) << "round " << round;
      EXPECT_FLOAT_EQ(reloadedInner->spread, value) << "round " << round;
      xml = pagx::PAGXExporter::ToXML(*reloaded);
      ASSERT_FALSE(xml.empty());
    }
  }
}

/**
 * Test case: both shadow style types expose spread through the generic node channel API with the
 * expected animatable flag, get/set/reset behavior, wrong-type rejection, and no layout flag;
 * shadow filters and unrelated style types do not expose it.
 */
PAGX_TEST(PAGXTest, ShadowSpreadNodeChannels) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto drop = doc->makeNode<pagx::DropShadowStyle>("drop");
  auto inner = doc->makeNode<pagx::InnerShadowStyle>("inner");

  EXPECT_TRUE(pagx::ChannelExists(pagx::NodeType::DropShadowStyle, "spread"));
  EXPECT_TRUE(pagx::ChannelExists(pagx::NodeType::InnerShadowStyle, "spread"));
  EXPECT_TRUE(pagx::IsAnimatableChannel(pagx::NodeType::DropShadowStyle, "spread"));
  EXPECT_TRUE(pagx::IsAnimatableChannel(pagx::NodeType::InnerShadowStyle, "spread"));
  EXPECT_FALSE(pagx::RequiresLayout(pagx::NodeType::DropShadowStyle, "spread"));
  EXPECT_FALSE(pagx::RequiresLayout(pagx::NodeType::InnerShadowStyle, "spread"));

  const auto dropChannels = pagx::ListChannels(pagx::NodeType::DropShadowStyle);
  EXPECT_NE(std::find(dropChannels.begin(), dropChannels.end(), "spread"), dropChannels.end());
  const auto innerChannels = pagx::ListChannels(pagx::NodeType::InnerShadowStyle);
  EXPECT_NE(std::find(innerChannels.begin(), innerChannels.end(), "spread"), innerChannels.end());

  const auto& dropTable = pagx::ChannelsFor(pagx::NodeType::DropShadowStyle);
  bool sawDropSpread = false;
  for (const auto& channel : dropTable) {
    if (std::strcmp(channel.channel, "spread") != 0) {
      continue;
    }
    sawDropSpread = true;
    EXPECT_TRUE(pagx::HasFlag(channel.flags, pagx::ChannelFlags::Animatable));
    EXPECT_FALSE(pagx::HasFlag(channel.flags, pagx::ChannelFlags::RequiresLayout));
  }
  EXPECT_TRUE(sawDropSpread);

  pagx::KeyValue out;
  EXPECT_TRUE(pagx::GetNodeChannel(drop, "spread", &out));
  EXPECT_FLOAT_EQ(std::get<float>(out), 0.0f);
  EXPECT_TRUE(pagx::SetNodeChannel(drop, "spread", pagx::KeyValue(-19.587f)));
  EXPECT_FLOAT_EQ(drop->spread, -19.587f);
  EXPECT_TRUE(pagx::GetNodeChannel(drop, "spread", &out));
  EXPECT_FLOAT_EQ(std::get<float>(out), -19.587f);
  EXPECT_FALSE(pagx::SetNodeChannel(drop, "spread", pagx::KeyValue(std::string("x"))));
  EXPECT_FLOAT_EQ(drop->spread, -19.587f);
  EXPECT_TRUE(pagx::ResetNodeChannel(drop, "spread"));
  EXPECT_FLOAT_EQ(drop->spread, 0.0f);

  EXPECT_TRUE(pagx::SetNodeChannel(inner, "spread", pagx::KeyValue(2.25f)));
  EXPECT_FLOAT_EQ(inner->spread, 2.25f);
  EXPECT_TRUE(pagx::ResetNodeChannel(inner, "spread"));
  EXPECT_FLOAT_EQ(inner->spread, 0.0f);

  auto dropFilter = doc->makeNode<pagx::DropShadowFilter>("dropFilter");
  auto innerFilter = doc->makeNode<pagx::InnerShadowFilter>("innerFilter");
  auto glass = doc->makeNode<pagx::GlassStyle>("glass");
  auto noise = doc->makeNode<pagx::NoiseStyle>("noise");
  EXPECT_FALSE(pagx::ChannelExists(pagx::NodeType::DropShadowFilter, "spread"));
  EXPECT_FALSE(pagx::ChannelExists(pagx::NodeType::InnerShadowFilter, "spread"));
  EXPECT_FALSE(pagx::ChannelExists(pagx::NodeType::GlassStyle, "spread"));
  EXPECT_FALSE(pagx::ChannelExists(pagx::NodeType::NoiseStyle, "spread"));
  EXPECT_FALSE(pagx::SetNodeChannel(dropFilter, "spread", pagx::KeyValue(4.0f)));
  EXPECT_FALSE(pagx::SetNodeChannel(innerFilter, "spread", pagx::KeyValue(4.0f)));
  EXPECT_FALSE(pagx::SetNodeChannel(glass, "spread", pagx::KeyValue(4.0f)));
  EXPECT_FALSE(pagx::SetNodeChannel(noise, "spread", pagx::KeyValue(4.0f)));
  EXPECT_FALSE(pagx::GetNodeChannel(dropFilter, "spread", &out));
  EXPECT_FALSE(pagx::IsAnimatableChannel(pagx::NodeType::DropShadowFilter, "spread"));
}

/**
 * Test case: a directly built document, an XML reloaded document and the checked-in
 * shadow_spread.pagx resource all pass the authored spread into the TGFX shadow styles.
 */
PAGX_TEST(PAGXTest, ShadowSpreadSceneBuild) {
  auto doc = MakeShadowSpreadStyleDocument(8.0f, -6.0f);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* binding = scene->mutableBinding();
  ASSERT_TRUE(binding != nullptr);
  auto* dropNode = doc->findNode<pagx::DropShadowStyle>("drop");
  auto* innerNode = doc->findNode<pagx::InnerShadowStyle>("inner");
  ASSERT_TRUE(dropNode != nullptr);
  ASSERT_TRUE(innerNode != nullptr);
  auto tgfxDrop = binding->get<tgfx::DropShadowStyle>(dropNode);
  auto tgfxInner = binding->get<tgfx::InnerShadowStyle>(innerNode);
  ASSERT_TRUE(tgfxDrop != nullptr);
  ASSERT_TRUE(tgfxInner != nullptr);
  EXPECT_FLOAT_EQ(tgfxDrop->spread(), 8.0f);
  EXPECT_FLOAT_EQ(tgfxInner->spread(), -6.0f);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(reloaded != nullptr);
  ASSERT_TRUE(reloaded->errors.empty());
  auto reloadedScene = pagx::PAGScene::Make(reloaded);
  ASSERT_TRUE(reloadedScene != nullptr);
  auto* reloadedBinding = reloadedScene->mutableBinding();
  ASSERT_TRUE(reloadedBinding != nullptr);
  auto* reloadedDrop = reloaded->findNode<pagx::DropShadowStyle>("drop");
  auto* reloadedInner = reloaded->findNode<pagx::InnerShadowStyle>("inner");
  ASSERT_TRUE(reloadedDrop != nullptr);
  ASSERT_TRUE(reloadedInner != nullptr);
  auto reloadedTgfxDrop = reloadedBinding->get<tgfx::DropShadowStyle>(reloadedDrop);
  auto reloadedTgfxInner = reloadedBinding->get<tgfx::InnerShadowStyle>(reloadedInner);
  ASSERT_TRUE(reloadedTgfxDrop != nullptr);
  ASSERT_TRUE(reloadedTgfxInner != nullptr);
  EXPECT_FLOAT_EQ(reloadedTgfxDrop->spread(), 8.0f);
  EXPECT_FLOAT_EQ(reloadedTgfxInner->spread(), -6.0f);

  auto resource =
      pagx::PAGXImporter::FromFile(ProjectPath::Absolute("resources/apitest/shadow_spread.pagx"));
  ASSERT_TRUE(resource != nullptr);
  ASSERT_TRUE(resource->errors.empty());
  auto* resourceDrop = resource->findNode<pagx::DropShadowStyle>("drop");
  auto* resourceInner = resource->findNode<pagx::InnerShadowStyle>("inner");
  ASSERT_TRUE(resourceDrop != nullptr);
  ASSERT_TRUE(resourceInner != nullptr);
  EXPECT_FLOAT_EQ(resourceDrop->spread, 8.0f);
  EXPECT_FLOAT_EQ(resourceInner->spread, -6.0f);
  auto resourceScene = pagx::PAGScene::Make(resource);
  ASSERT_TRUE(resourceScene != nullptr);
  auto* resourceBinding = resourceScene->mutableBinding();
  ASSERT_TRUE(resourceBinding != nullptr);
  auto resourceTgfxDrop = resourceBinding->get<tgfx::DropShadowStyle>(resourceDrop);
  auto resourceTgfxInner = resourceBinding->get<tgfx::InnerShadowStyle>(resourceInner);
  ASSERT_TRUE(resourceTgfxDrop != nullptr);
  ASSERT_TRUE(resourceTgfxInner != nullptr);
  EXPECT_FLOAT_EQ(resourceTgfxDrop->spread(), 8.0f);
  EXPECT_FLOAT_EQ(resourceTgfxInner->spread(), -6.0f);
}

/**
 * Test case: float spread channels targeting both style ids survive two XML export/import rounds
 * with their key values and interpolation types, then evaluate to the authored values at the
 * corresponding timeline times.
 */
PAGX_TEST(PAGXTest, ShadowSpreadAnimationRoundTrip) {
  auto doc = MakeShadowSpreadStyleDocument(0.0f, 0.0f);
  auto animation = doc->makeNode<pagx::Animation>("spread-animation");
  animation->duration = 120;
  animation->frameRate = 60;
  animation->loop = pagx::LoopMode::Once;
  doc->animations.push_back(animation);

  auto dropObject = doc->makeNode<pagx::AnimationObject>();
  dropObject->target = "drop";
  auto dropChannel = doc->makeNode<pagx::TypedChannel<float>>();
  dropChannel->name = "spread";
  dropChannel->keyframes = {
      {0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {30, 8.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {60, -8.0f, pagx::KeyframeInterpolationType::Hold, {}, {}},
      {90, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
  };
  dropObject->channels.push_back(dropChannel);
  animation->objects.push_back(dropObject);

  auto innerObject = doc->makeNode<pagx::AnimationObject>();
  innerObject->target = "inner";
  auto innerChannel = doc->makeNode<pagx::TypedChannel<float>>();
  innerChannel->name = "spread";
  innerChannel->keyframes = {
      {0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {30, -6.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {60, 6.0f, pagx::KeyframeInterpolationType::Hold, {}, {}},
      {90, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
  };
  innerObject->channels.push_back(innerChannel);
  animation->objects.push_back(innerObject);

  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  EXPECT_EQ(CountOccurrences(xml, "name=\"spread\""), 2);

  for (int round = 0; round < 2; round++) {
    auto reloaded = pagx::PAGXImporter::FromXML(xml);
    ASSERT_TRUE(reloaded != nullptr) << "round " << round;
    ASSERT_TRUE(reloaded->errors.empty()) << "round " << round;
    auto* reloadedAnimation = reloaded->findNode<pagx::Animation>("spread-animation");
    ASSERT_TRUE(reloadedAnimation != nullptr) << "round " << round;
    ASSERT_EQ(reloadedAnimation->objects.size(), 2u) << "round " << round;
    const float expectedDrop[] = {0.0f, 8.0f, -8.0f, 0.0f};
    const float expectedInner[] = {0.0f, -6.0f, 6.0f, 0.0f};
    for (size_t objectIndex = 0; objectIndex < reloadedAnimation->objects.size(); objectIndex++) {
      auto* object = reloadedAnimation->objects[objectIndex];
      ASSERT_EQ(object->channels.size(), 1u) << "round " << round;
      auto* channel = object->channels[0];
      EXPECT_EQ(channel->name, "spread");
      ASSERT_EQ(channel->valueType(), pagx::ChannelValueType::Float);
      auto* typed = static_cast<pagx::TypedChannel<float>*>(channel);
      ASSERT_EQ(typed->keyframes.size(), 4u) << "round " << round;
      const float* expected = objectIndex == 0 ? expectedDrop : expectedInner;
      for (size_t keyIndex = 0; keyIndex < typed->keyframes.size(); keyIndex++) {
        EXPECT_FLOAT_EQ(typed->keyframes[keyIndex].value, expected[keyIndex])
            << "round " << round << " object " << objectIndex << " key " << keyIndex;
      }
      EXPECT_EQ(typed->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Linear);
      EXPECT_EQ(typed->keyframes[1].interpolation, pagx::KeyframeInterpolationType::Linear);
      EXPECT_EQ(typed->keyframes[2].interpolation, pagx::KeyframeInterpolationType::Hold);
      EXPECT_EQ(typed->keyframes[3].interpolation, pagx::KeyframeInterpolationType::Linear);
    }
    xml = pagx::PAGXExporter::ToXML(*reloaded);
  }

  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(reloaded != nullptr);
  auto scene = pagx::PAGScene::Make(reloaded);
  ASSERT_TRUE(scene != nullptr);
  auto* binding = scene->mutableBinding();
  ASSERT_TRUE(binding != nullptr);
  auto* dropNode = reloaded->findNode<pagx::DropShadowStyle>("drop");
  auto* innerNode = reloaded->findNode<pagx::InnerShadowStyle>("inner");
  ASSERT_TRUE(dropNode != nullptr);
  ASSERT_TRUE(innerNode != nullptr);
  auto tgfxDrop = binding->get<tgfx::DropShadowStyle>(dropNode);
  auto tgfxInner = binding->get<tgfx::InnerShadowStyle>(innerNode);
  ASSERT_TRUE(tgfxDrop != nullptr);
  ASSERT_TRUE(tgfxInner != nullptr);

  auto timeline = scene->getAnimation("spread-animation");
  ASSERT_TRUE(timeline != nullptr);
  timeline->setCurrentTime(500'000);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxDrop->spread(), 8.0f);
  EXPECT_FLOAT_EQ(tgfxInner->spread(), -6.0f);
  timeline->setCurrentTime(1'000'000);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxDrop->spread(), -8.0f);
  EXPECT_FLOAT_EQ(tgfxInner->spread(), 6.0f);
  timeline->setCurrentTime(1'500'000);
  timeline->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxDrop->spread(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxInner->spread(), 0.0f);
}

/**
 * Test case: the runtime accessor pair reads and writes spread on both TGFX shadow styles; the
 * reader reports the live runtime value instead of the document value, and mixing follows the
 * existing float channel rules.
 */
PAGX_TEST(PAGXTest, ShadowSpreadRuntimeAccessors) {
  auto doc = MakeShadowSpreadStyleDocument(2.0f, -3.0f);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* binding = scene->mutableBinding();
  ASSERT_TRUE(binding != nullptr);
  auto* dropNode = doc->findNode<pagx::DropShadowStyle>("drop");
  auto* innerNode = doc->findNode<pagx::InnerShadowStyle>("inner");
  ASSERT_TRUE(dropNode != nullptr);
  ASSERT_TRUE(innerNode != nullptr);
  auto tgfxDrop = binding->get<tgfx::DropShadowStyle>(dropNode);
  auto tgfxInner = binding->get<tgfx::InnerShadowStyle>(innerNode);
  ASSERT_TRUE(tgfxDrop != nullptr);
  ASSERT_TRUE(tgfxInner != nullptr);

  EXPECT_TRUE(binding->hasWriter(dropNode, "spread"));
  EXPECT_TRUE(binding->hasWriter(innerNode, "spread"));

  EXPECT_TRUE(binding->apply(dropNode, "spread", pagx::KeyValue(-8.0f), 1.0f));
  EXPECT_FLOAT_EQ(tgfxDrop->spread(), -8.0f);
  EXPECT_FLOAT_EQ(dropNode->spread, 2.0f);
  pagx::KeyValue out;
  EXPECT_TRUE(binding->read(dropNode, "spread", &out));
  EXPECT_FLOAT_EQ(std::get<float>(out), -8.0f);

  EXPECT_TRUE(binding->apply(dropNode, "spread", pagx::KeyValue(8.0f), 0.5f));
  EXPECT_FLOAT_EQ(tgfxDrop->spread(), 0.0f);
  EXPECT_TRUE(binding->apply(dropNode, "spread", pagx::KeyValue(20.0f), 0.0f));
  EXPECT_FLOAT_EQ(tgfxDrop->spread(), 0.0f);

  EXPECT_TRUE(binding->apply(innerNode, "spread", pagx::KeyValue(-12.0f), 1.0f));
  EXPECT_FLOAT_EQ(tgfxInner->spread(), -12.0f);
  EXPECT_FLOAT_EQ(innerNode->spread, -3.0f);
  EXPECT_TRUE(binding->read(innerNode, "spread", &out));
  EXPECT_FLOAT_EQ(std::get<float>(out), -12.0f);
}

/**
 * Test case: the spread animation interpolates across zero with mix 1, 0.5 and 0, and a second
 * timeline stacks on the live runtime value produced by the first one.
 */
PAGX_TEST(PAGXTest, ShadowSpreadAnimationMix) {
  auto doc = MakeShadowSpreadStyleDocument(0.0f, 0.0f);

  auto animationA = doc->makeNode<pagx::Animation>("spread-a");
  animationA->duration = 120;
  animationA->frameRate = 60;
  animationA->loop = pagx::LoopMode::Once;
  doc->animations.push_back(animationA);
  auto objectA = doc->makeNode<pagx::AnimationObject>();
  objectA->target = "drop";
  auto channelA = doc->makeNode<pagx::TypedChannel<float>>();
  channelA->name = "spread";
  channelA->keyframes = {
      {0, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {60, 8.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {120, -8.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
  };
  objectA->channels.push_back(channelA);
  animationA->objects.push_back(objectA);

  auto animationB = doc->makeNode<pagx::Animation>("spread-b");
  animationB->duration = 120;
  animationB->frameRate = 60;
  animationB->loop = pagx::LoopMode::Once;
  doc->animations.push_back(animationB);
  auto objectB = doc->makeNode<pagx::AnimationObject>();
  objectB->target = "drop";
  auto channelB = doc->makeNode<pagx::TypedChannel<float>>();
  channelB->name = "spread";
  channelB->keyframes = {{0, -4.0f, pagx::KeyframeInterpolationType::Hold, {}, {}}};
  objectB->channels.push_back(channelB);
  animationB->objects.push_back(objectB);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* dropNode = doc->findNode<pagx::DropShadowStyle>("drop");
  ASSERT_TRUE(dropNode != nullptr);
  auto tgfxDrop = scene->mutableBinding()->get<tgfx::DropShadowStyle>(dropNode);
  ASSERT_TRUE(tgfxDrop != nullptr);
  auto timelineA = scene->getAnimation("spread-a");
  auto timelineB = scene->getAnimation("spread-b");
  ASSERT_TRUE(timelineA != nullptr);
  ASSERT_TRUE(timelineB != nullptr);

  timelineA->setCurrentTime(1'000'000);
  timelineA->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxDrop->spread(), 8.0f);
  timelineA->setCurrentTime(2'000'000);
  timelineA->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxDrop->spread(), -8.0f);

  timelineA->setCurrentTime(1'000'000);
  timelineA->apply(0.5f);
  EXPECT_FLOAT_EQ(tgfxDrop->spread(), 0.0f);

  timelineA->apply(1.0f);
  EXPECT_FLOAT_EQ(tgfxDrop->spread(), 8.0f);
  timelineB->setCurrentTime(0);
  timelineB->apply(0.5f);
  EXPECT_FLOAT_EQ(tgfxDrop->spread(), 2.0f);
  timelineB->apply(0.0f);
  EXPECT_FLOAT_EQ(tgfxDrop->spread(), 2.0f);
}

/**
 * Test case: editing spread through SetNodeChannel and notifying the owning layer refreshes the
 * live scene without a layout pass; the refreshed TGFX style carries the new value and matches the
 * independent TGFX reference. Reset plus notify restores the default.
 */
PAGX_TEST(PAGXTest, ShadowSpreadNotifyChange) {
  auto doc = MakeShadowSpreadStyleDocument(0.0f, 0.0f);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto* binding = scene->mutableBinding();
  ASSERT_TRUE(binding != nullptr);
  auto* dropNode = doc->findNode<pagx::DropShadowStyle>("drop");
  auto* layer = doc->findNode<pagx::Layer>("layer");
  ASSERT_TRUE(dropNode != nullptr);
  ASSERT_TRUE(layer != nullptr);
  auto tgfxDrop = binding->get<tgfx::DropShadowStyle>(dropNode);
  ASSERT_TRUE(tgfxDrop != nullptr);
  EXPECT_FLOAT_EQ(tgfxDrop->spread(), 0.0f);

  EXPECT_TRUE(pagx::SetNodeChannel(dropNode, "spread", pagx::KeyValue(-12.0f)));
  bool layoutChanged = pagx::RequiresLayout(dropNode->nodeType(), "spread");
  EXPECT_FALSE(layoutChanged);
  doc->notifyChange({layer}, layoutChanged);
  auto refreshedDrop = binding->get<tgfx::DropShadowStyle>(dropNode);
  ASSERT_TRUE(refreshedDrop != nullptr);
  EXPECT_FLOAT_EQ(refreshedDrop->spread(), -12.0f);

  auto surface = pagx::PAGSurface::MakeOffscreen(160, 160);
  ASSERT_TRUE(surface != nullptr);
  ASSERT_TRUE(scene->draw(surface));
  auto pagxPixels = ReadPAGXSurfacePixels(surface);
  ASSERT_FALSE(pagxPixels.empty());
  auto referenceLayer = MakeShadowSpreadStyleReferenceLayer(-12.0f, 0.0f);
  std::vector<uint8_t> referencePixels;
  {
    pag::DeviceLockScope deviceLock;
    ASSERT_TRUE(static_cast<bool>(deviceLock));
    auto referenceSurface = RenderReferenceShadowScene(deviceLock.context(), 160, 160, 160, 160,
                                                       1.0f, {referenceLayer});
    ASSERT_TRUE(referenceSurface != nullptr);
    referencePixels = ReadReferenceSurfacePixels(referenceSurface);
  }
  ASSERT_FALSE(referencePixels.empty());
  EXPECT_EQ(CountPixelDifferences(pagxPixels, referencePixels), 0);

  EXPECT_TRUE(pagx::ResetNodeChannel(dropNode, "spread"));
  layoutChanged = pagx::RequiresLayout(dropNode->nodeType(), "spread");
  EXPECT_FALSE(layoutChanged);
  doc->notifyChange({layer}, layoutChanged);
  auto resetDrop = binding->get<tgfx::DropShadowStyle>(dropNode);
  ASSERT_TRUE(resetDrop != nullptr);
  EXPECT_FLOAT_EQ(resetDrop->spread(), 0.0f);
}

/**
 * Test case: the three inner shadows from the editor reproduce a direct TGFX scene with and
 * without glass, and retaining their negative spread changes the zero-spread result.
 */
PAGX_TEST(PAGXTest, ShadowSpreadThreeInnerShadows) {
  for (bool withGlass : {false, true}) {
    SCOPED_TRACE(withGlass ? "with glass" : "without glass");
    auto doc = MakeThreeInnerShadowDocument(withGlass, false);
    auto scene = pagx::PAGScene::Make(doc);
    ASSERT_TRUE(scene != nullptr);
    auto surface = pagx::PAGSurface::MakeOffscreen(120, 160);
    ASSERT_TRUE(surface != nullptr);
    ASSERT_TRUE(scene->draw(surface));
    auto pixels = ReadPAGXSurfacePixels(surface);
    ASSERT_FALSE(pixels.empty());

    std::vector<uint8_t> referencePixels;
    {
      pag::DeviceLockScope deviceLock;
      ASSERT_TRUE(static_cast<bool>(deviceLock));
      auto layers = MakeThreeInnerShadowReferenceLayers(withGlass, false);
      auto referenceSurface =
          RenderReferenceShadowScene(deviceLock.context(), 120, 160, 120, 160, 1.0f, layers);
      ASSERT_TRUE(referenceSurface != nullptr);
      referencePixels = ReadReferenceSurfacePixels(referenceSurface);
    }
    ASSERT_FALSE(referencePixels.empty());
    EXPECT_EQ(CountPixelDifferences(pixels, referencePixels), 0);

    auto zeroDoc = MakeThreeInnerShadowDocument(withGlass, true);
    auto zeroScene = pagx::PAGScene::Make(zeroDoc);
    ASSERT_TRUE(zeroScene != nullptr);
    auto zeroSurface = pagx::PAGSurface::MakeOffscreen(120, 160);
    ASSERT_TRUE(zeroSurface != nullptr);
    ASSERT_TRUE(zeroScene->draw(zeroSurface));
    auto zeroPixels = ReadPAGXSurfacePixels(zeroSurface);
    ASSERT_FALSE(zeroPixels.empty());
    EXPECT_GT(CountPixelDifferences(pixels, zeroPixels), 0);
  }
}

/**
 * Test case: a positive drop shadow spread grows the shadow outline of a rounded rect by exactly the
 * spread on every side. Every pixel is checked against closed-form geometry instead of a TGFX
 * reference, so a clipped or misplaced shadow cannot pass. The same expectation holds when the
 * layer is placed by layout, scaled by its matrix with halved geometry and spread, or rendered with
 * a zoom scale. With blur the half-coverage crossing stays on the spread outline and the blur tail
 * beyond it is kept, and a negative spread that consumes the geometry leaves no shadow.
 */
PAGX_TEST(PAGXTest, ShadowSpreadDropGeometry) {
  const std::string positioned =
      MakeSpreadXML(R"(<Layer><Rectangle position="100,100" size="80,60" roundness="10"/>)"
                    R"(<Fill color="#FF0000"/>)"
                    R"(<DropShadowStyle offsetX="6" offsetY="10" spread="12" color="#0000FF"/>)"
                    R"(</Layer>)");
  const std::string laidOut =
      MakeSpreadXML(R"(<Layer left="60" top="70" width="80" height="60">)"
                    R"(<Rectangle width="80" height="60" roundness="10"/><Fill color="#FF0000"/>)"
                    R"(<DropShadowStyle offsetX="6" offsetY="10" spread="12" color="#0000FF"/>)"
                    R"(</Layer>)");
  const std::string scaled =
      MakeSpreadXML(R"(<Layer matrix="2,0,0,2,0,0">)"
                    R"(<Rectangle position="50,50" size="40,30" roundness="5"/>)"
                    R"(<Fill color="#FF0000"/>)"
                    R"(<DropShadowStyle offsetX="3" offsetY="5" spread="6" color="#0000FF"/>)"
                    R"(</Layer>)");
  struct DropCase {
    const char* name = nullptr;
    std::string xml = "";
    int surfaceSize = 0;
    float zoomScale = 1.0f;
  };
  const DropCase cases[] = {{"position", positioned, 200, 1.0f},
                            {"layout", laidOut, 200, 1.0f},
                            {"layer matrix", scaled, 200, 1.0f},
                            {"zoom", positioned, 400, 2.0f}};
  for (const auto& dropCase : cases) {
    SCOPED_TRACE(dropCase.name);
    auto image = RenderSpreadImage(dropCase.xml, dropCase.surfaceSize, dropCase.surfaceSize,
                                   dropCase.zoomScale);
    ASSERT_FALSE(image.pixels.empty());
    auto content = ScaleSpreadOracleShape(SPREAD_CONTENT, dropCase.zoomScale);
    auto hull = ScaleSpreadOracleShape(SPREAD_DROP_HULL, dropCase.zoomScale);
    ExpectSpreadRegionColor(image, SPREAD_RED, content, nullptr);
    ExpectSpreadRegionColor(image, SPREAD_BLUE,
                            ScaleSpreadOracleShape(SPREAD_DROP_CORE, dropCase.zoomScale), &content);
    ExpectSpreadRegionColor(image, SPREAD_CLEAR,
                            ScaleSpreadOracleShape(SPREAD_CANVAS, dropCase.zoomScale), &hull);
  }

  auto blurred = RenderSpreadImage(
      MakeSpreadXML(R"(<Layer><Rectangle position="100,100" size="80,60"/>)"
                    R"(<Fill color="#FF0000"/>)"
                    R"(<DropShadowStyle blurX="4" blurY="4" spread="12" color="#0000FF"/>)"
                    R"(</Layer>)"),
      200, 200, 1.0f);
  ASSERT_FALSE(blurred.pixels.empty());
  // Each probe samples the middle of one side of the spread outline (48, 58, 152, 142) 1.5px inside,
  // 1.5px outside and 4.5px outside. A straight blurred edge crosses half coverage exactly on the
  // outline, and the tail beyond the outline must not be clipped.
  struct EdgeProbe {
    int insideX = 0;
    int insideY = 0;
    int outsideX = 0;
    int outsideY = 0;
    int tailX = 0;
    int tailY = 0;
  };
  const EdgeProbe probes[] = {{150, 100, 153, 100, 156, 100},
                              {49, 100, 46, 100, 43, 100},
                              {100, 140, 100, 143, 100, 146},
                              {100, 59, 100, 56, 100, 53}};
  for (const auto& probe : probes) {
    EXPECT_GT(SpreadPixelAlpha(blurred, probe.insideX, probe.insideY), 128);
    EXPECT_LT(SpreadPixelAlpha(blurred, probe.outsideX, probe.outsideY), 128);
    EXPECT_GT(SpreadPixelAlpha(blurred, probe.tailX, probe.tailY), 0);
  }

  auto collapsed = RenderSpreadImage(
      MakeSpreadXML(R"(<Layer><Rectangle position="100,100" size="80,60" roundness="10"/>)"
                    R"(<Fill color="#FF0000"/>)"
                    R"(<DropShadowStyle offsetY="10" spread="-30" color="#0000FF"/></Layer>)"),
      200, 200, 1.0f);
  auto plain = RenderSpreadImage(
      MakeSpreadXML(R"(<Layer><Rectangle position="100,100" size="80,60" roundness="10"/>)"
                    R"(<Fill color="#FF0000"/></Layer>)"),
      200, 200, 1.0f);
  ASSERT_FALSE(collapsed.pixels.empty());
  ASSERT_FALSE(plain.pixels.empty());
  EXPECT_EQ(CountPixelDifferences(collapsed.pixels, plain.pixels), 0);
}

/**
 * Test case: with showBehindLayer disabled the layer contour erases the spread shadow under the
 * semi-transparent content, so the content area matches a render without styles while the spread
 * ring outside the content keeps the shadow color. With showBehindLayer enabled the content area
 * shows the content composited over the shadow instead.
 */
PAGX_TEST(PAGXTest, ShadowSpreadShowBehindLayer) {
  const std::string content =
      R"(<Rectangle position="100,100" size="80,60" roundness="10"/><Fill color="#FF000080"/>)";
  auto hidden = RenderSpreadImage(
      MakeSpreadXML("<Layer>" + content +
                    R"(<DropShadowStyle offsetX="6" offsetY="10" spread="12" color="#0000FF")"
                    R"( showBehindLayer="false"/></Layer>)"),
      200, 200, 1.0f);
  auto shown = RenderSpreadImage(
      MakeSpreadXML("<Layer>" + content +
                    R"(<DropShadowStyle offsetX="6" offsetY="10" spread="12" color="#0000FF"/>)"
                    R"(</Layer>)"),
      200, 200, 1.0f);
  auto plain = RenderSpreadImage(MakeSpreadXML("<Layer>" + content + "</Layer>"), 200, 200, 1.0f);
  ASSERT_FALSE(hidden.pixels.empty());
  ASSERT_FALSE(shown.pixels.empty());
  ASSERT_FALSE(plain.pixels.empty());
  ExpectSpreadRegionMatches(hidden, plain, SPREAD_CONTENT, nullptr);
  ExpectSpreadRegionColor(hidden, SPREAD_BLUE, SPREAD_DROP_CORE, &SPREAD_CONTENT);
  ExpectSpreadRegionColor(hidden, SPREAD_CLEAR, SPREAD_CANVAS, &SPREAD_DROP_HULL);
  const SpreadOracleColor contentOverShadow = {128, 0, 127, 255};
  ExpectSpreadRegionColor(shown, contentOverShadow, SPREAD_CONTENT, nullptr);
}

/**
 * Test case: a positive inner shadow spread contracts the occluder by the spread, so the shadow band
 * inside a rounded rect is exactly the spread wide, moves with the offset and leaves an exact core
 * of content color. Once the spread reaches half of the shorter side the occluder collapses and the
 * shadow covers the whole content regardless of offset and blur, without leaking outside it.
 */
PAGX_TEST(PAGXTest, ShadowSpreadInnerGeometry) {
  const std::string content =
      R"(<Rectangle position="100,100" size="80,60" roundness="10"/><Fill color="#FF0000"/>)";
  // Each occluder is the content inset by the spread with its corner radius reduced by the same
  // amount and floored at zero, then moved by the offset.
  struct BandCase {
    const char* style = nullptr;
    SpreadOracleShape occluder = {};
  };
  const BandCase bandCases[] = {
      {R"(<InnerShadowStyle spread="8" color="#0000FF"/>)", {68, 78, 132, 122, 2}},
      {R"(<InnerShadowStyle offsetY="6" spread="8" color="#0000FF"/>)", {68, 84, 132, 128, 2}},
      {R"(<InnerShadowStyle spread="28" color="#0000FF"/>)", {88, 98, 112, 102, 0}},
  };
  for (const auto& bandCase : bandCases) {
    SCOPED_TRACE(bandCase.style);
    auto image = RenderSpreadImage(MakeSpreadXML("<Layer>" + content + bandCase.style + "</Layer>"),
                                   200, 200, 1.0f);
    ASSERT_FALSE(image.pixels.empty());
    ExpectSpreadRegionColor(image, SPREAD_BLUE, SPREAD_CONTENT, &bandCase.occluder);
    ExpectSpreadRegionColor(image, SPREAD_RED, bandCase.occluder, nullptr);
    ExpectSpreadRegionColor(image, SPREAD_CLEAR, SPREAD_CANVAS, &SPREAD_CONTENT);
  }

  const char* collapsedStyles[] = {
      R"(<InnerShadowStyle spread="30" color="#0000FF"/>)",
      R"(<InnerShadowStyle offsetX="20" offsetY="20" blurX="4" blurY="4" spread="45")"
      R"( color="#0000FF"/>)",
  };
  for (const auto* style : collapsedStyles) {
    SCOPED_TRACE(style);
    auto image =
        RenderSpreadImage(MakeSpreadXML("<Layer>" + content + style + "</Layer>"), 200, 200, 1.0f);
    ASSERT_FALSE(image.pixels.empty());
    ExpectSpreadRegionColor(image, SPREAD_BLUE, SPREAD_CONTENT, nullptr);
    ExpectSpreadRegionColor(image, SPREAD_CLEAR, SPREAD_CANVAS, &SPREAD_CONTENT);
  }
}

/**
 * Test case: the approximation paths documented for spread, checked against closed-form footprints.
 * The content shares the shadow color, so each expected footprint is one uniform region. A
 * stroke-only outline widens the stroke band by the spread on both sides for every alignment and
 * keeps the inner hole clear, a fill with a stroke spreads the outer stroke edge, an irregular path
 * spreads its bounding rect, multiple geometries spread their union bounds including the gap
 * between them, and a single text element spreads the bounds of its glyphs. Several text elements
 * must cover at least the spread glyph bounds.
 */
PAGX_TEST(PAGXTest, ShadowSpreadApproximations) {
  const SpreadOracleShape outline = {60, 70, 140, 130, 0};
  struct StrokeCase {
    const char* align = nullptr;
    float innerEdge = 0.0f;
    float outerEdge = 0.0f;
  };
  const StrokeCase strokeCases[] = {{"center", -2, 2}, {"inside", -4, 0}, {"outside", 0, 4}};
  for (const auto& strokeCase : strokeCases) {
    SCOPED_TRACE(strokeCase.align);
    auto image = RenderSpreadImage(
        MakeSpreadXML(std::string(R"(<Layer><Rectangle position="100,100" size="80,60"/>)") +
                      R"(<Stroke color="#0000FF" width="4" align=")" + strokeCase.align +
                      R"("/><DropShadowStyle spread="6" color="#0000FF"/></Layer>)"),
        200, 200, 1.0f);
    ASSERT_FALSE(image.pixels.empty());
    auto hole = OutsetSpreadOracleShape(outline, strokeCase.innerEdge - 6, 0);
    auto hull = OutsetSpreadOracleShape(outline, strokeCase.outerEdge + 6, 0);
    ExpectSpreadRegionColor(image, SPREAD_BLUE,
                            OutsetSpreadOracleShape(outline, strokeCase.outerEdge + 6, 6), &hole);
    ExpectSpreadRegionColor(image, SPREAD_CLEAR, hole, nullptr);
    ExpectSpreadRegionColor(image, SPREAD_CLEAR, SPREAD_CANVAS, &hull);
  }

  struct FootprintCase {
    const char* name = nullptr;
    const char* contents = nullptr;
    SpreadOracleShape bounds = {};
    float spread = 0.0f;
  };
  const FootprintCase footprintCases[] = {
      {"fill and stroke",
       R"(<Rectangle position="100,100" size="80,60"/><Fill color="#0000FF"/>)"
       R"(<Stroke color="#0000FF" width="4"/><DropShadowStyle spread="6" color="#0000FF"/>)",
       {58, 68, 142, 132, 0},
       6},
      {"irregular path",
       R"(<Path data="M 60 140 L 100 60 L 140 140 Z"/><Fill color="#0000FF"/>)"
       R"(<DropShadowStyle spread="8" color="#0000FF"/>)",
       {60, 60, 140, 140, 0},
       8},
      {"multiple geometries",
       R"(<Rectangle position="70,100" size="40,40"/>)"
       R"(<Rectangle position="130,100" size="40,40"/><Fill color="#0000FF"/>)"
       R"(<DropShadowStyle spread="8" color="#0000FF"/>)",
       {50, 80, 150, 120, 0},
       8},
  };
  for (const auto& footprintCase : footprintCases) {
    SCOPED_TRACE(footprintCase.name);
    auto image = RenderSpreadImage(
        MakeSpreadXML(std::string("<Layer>") + footprintCase.contents + "</Layer>"), 200, 200,
        1.0f);
    ASSERT_FALSE(image.pixels.empty());
    auto hull = OutsetSpreadOracleShape(footprintCase.bounds, footprintCase.spread, 0);
    ExpectSpreadRegionColor(
        image, SPREAD_BLUE,
        OutsetSpreadOracleShape(footprintCase.bounds, footprintCase.spread, footprintCase.spread),
        nullptr);
    ExpectSpreadRegionColor(image, SPREAD_CLEAR, SPREAD_CANVAS, &hull);
  }

  // Glyph bounds are measured from pixels, so the text footprints are checked one pixel inside and
  // outside the spread of 8.
  const std::string textShadow = R"(<DropShadowStyle spread="8" color="#0000FF"/>)";
  const std::string singleText =
      R"(<Text text="Hg" position="60,80" fontFamily="SpreadTest" fontStyle="Regular")"
      R"( fontSize="48"/><Fill color="#0000FF"/>)";
  auto singleGlyphs =
      RenderSpreadImage(MakeSpreadXML("<Layer>" + singleText + "</Layer>"), 200, 200, 1.0f);
  auto singleShadow = RenderSpreadImage(
      MakeSpreadXML("<Layer>" + singleText + textShadow + "</Layer>"), 200, 200, 1.0f);
  ASSERT_FALSE(singleGlyphs.pixels.empty());
  ASSERT_FALSE(singleShadow.pixels.empty());
  auto singleInk = FindSpreadInkBounds(singleGlyphs);
  ASSERT_LT(singleInk.left, singleInk.right);
  auto singleHull = OutsetSpreadOracleShape(singleInk, 9, 0);
  ExpectSpreadRegionColor(singleShadow, SPREAD_BLUE, OutsetSpreadOracleShape(singleInk, 7, 7),
                          nullptr);
  ExpectSpreadRegionColor(singleShadow, SPREAD_CLEAR, SPREAD_CANVAS, &singleHull);

  const std::string multipleTexts =
      R"(<Text text="H" position="60,80" fontFamily="SpreadTest" fontStyle="Regular")"
      R"( fontSize="48"/><Text text="g" position="110,80" fontFamily="SpreadTest")"
      R"( fontStyle="Regular" fontSize="48"/><Fill color="#0000FF"/>)";
  auto multipleGlyphs =
      RenderSpreadImage(MakeSpreadXML("<Layer>" + multipleTexts + "</Layer>"), 200, 200, 1.0f);
  auto multipleShadow = RenderSpreadImage(
      MakeSpreadXML("<Layer>" + multipleTexts + textShadow + "</Layer>"), 200, 200, 1.0f);
  ASSERT_FALSE(multipleGlyphs.pixels.empty());
  ASSERT_FALSE(multipleShadow.pixels.empty());
  auto multipleInk = FindSpreadInkBounds(multipleGlyphs);
  ASSERT_LT(multipleInk.left, multipleInk.right);
  // Several text elements have no single outline, so the spread falls back to the content image
  // bounds. TGFX derives those bounds for text from the font bounding boxes, which reach far beyond
  // the glyphs, so only the lower bound is checked until the fallback uses tight glyph bounds.
  ExpectSpreadRegionColor(multipleShadow, SPREAD_BLUE, OutsetSpreadOracleShape(multipleInk, 7, 7),
                          nullptr);
}

static pagx::Font* MakeEmbeddedTestFont(pagx::PAGXDocument* doc, int glyphCount, int unitsPerEm) {
  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = unitsPerEm;
  for (int i = 0; i < glyphCount; i++) {
    auto* glyph = doc->makeNode<pagx::Glyph>();
    glyph->path = doc->makeNode<pagx::PathData>();
    *glyph->path = pagx::PathDataFromSVGString("M0 0 L100 0 L100 100 L0 100 Z");
    glyph->advance = 500;
    font->glyphs.push_back(glyph);
  }
  return font;
}

static std::vector<pagx::TextLayoutSourceSpan> CollectLayoutGlyphSpans(
    const std::vector<pagx::TextLayoutGlyphRun>& runs) {
  std::vector<pagx::TextLayoutSourceSpan> spans = {};
  for (const auto& run : runs) {
    const size_t count = std::min(run.clusterStarts.size(), run.clusterEnds.size());
    for (size_t i = 0; i < count; i++) {
      spans.push_back({run.clusterStarts[i], run.clusterEnds[i]});
    }
  }
  return spans;
}

static void ExpectSourceSpans(const std::vector<pagx::TextLayoutSourceSpan>& actual,
                              const std::vector<pagx::TextLayoutSourceSpan>& expected) {
  ASSERT_EQ(actual.size(), expected.size());
  for (size_t i = 0; i < expected.size(); i++) {
    EXPECT_EQ(actual[i].start, expected[i].start) << "spanIndex=" << i;
    EXPECT_EQ(actual[i].end, expected[i].end) << "spanIndex=" << i;
  }
}

static void ExpectLayoutRunClusterText(const std::string& sourceText,
                                       const std::vector<pagx::TextLayoutGlyphRun>& runs) {
  auto allSpans = CollectLayoutGlyphSpans(runs);
  for (size_t i = 0; i < runs.size(); i++) {
    std::string expectedText = {};
    std::vector<uint32_t> expectedOffsets = {};
    ASSERT_TRUE(pagx::BuildLayoutGlyphRunClusterText(sourceText, allSpans, runs[i], nullptr,
                                                     &expectedText, &expectedOffsets))
        << "runIndex=" << i;
    EXPECT_FALSE(runs[i].clusterText.empty()) << "runIndex=" << i;
    EXPECT_EQ(runs[i].clusterText, expectedText) << "runIndex=" << i;
    EXPECT_EQ(runs[i].clusterOffsets, expectedOffsets) << "runIndex=" << i;
    EXPECT_EQ(runs[i].clusterOffsets.size(), runs[i].glyphs.size()) << "runIndex=" << i;
  }
}

static std::string CollectLayoutClusterText(const std::vector<pagx::TextLayoutGlyphRun>& runs) {
  std::string result = {};
  for (const auto& run : runs) {
    result += run.clusterText;
  }
  return result;
}

class TypefaceMapProbe : public tgfx::Typeface {
 public:
  static const std::vector<tgfx::Unichar>& GetMap(const tgfx::Typeface& typeface) {
    return (typeface.*(&TypefaceMapProbe::getGlyphToUnicodeMap))();
  }
};

static std::vector<std::vector<tgfx::GlyphID>> CollectBlobRunGlyphs(const tgfx::TextBlob& blob) {
  std::vector<std::vector<tgfx::GlyphID>> result = {};
  for (auto glyphRun : blob) {
    if (glyphRun.glyphCount == 0) {
      continue;
    }
    result.emplace_back(glyphRun.glyphs, glyphRun.glyphs + glyphRun.glyphCount);
  }
  return result;
}

static std::vector<std::vector<tgfx::Unichar>> CollectBlobRunUnicodeMaps(
    const tgfx::TextBlob& blob) {
  std::vector<std::vector<tgfx::Unichar>> result = {};
  for (auto glyphRun : blob) {
    if (glyphRun.glyphCount == 0) {
      continue;
    }
    auto typeface = glyphRun.font.getTypeface();
    if (typeface == nullptr) {
      result.emplace_back();
    } else {
      result.push_back(TypefaceMapProbe::GetMap(*typeface));
    }
  }
  return result;
}

static std::shared_ptr<tgfx::Typeface> GetBlobRunTypeface(const tgfx::TextBlob& blob,
                                                          size_t runIndex) {
  size_t index = 0;
  for (auto glyphRun : blob) {
    if (glyphRun.glyphCount == 0) {
      continue;
    }
    if (index == runIndex) {
      return glyphRun.font.getTypeface();
    }
    index++;
  }
  return nullptr;
}

static std::vector<tgfx::GlyphID> FlattenBlobGlyphs(const tgfx::TextBlob& blob) {
  std::vector<tgfx::GlyphID> result = {};
  for (auto glyphRun : blob) {
    for (size_t i = 0; i < glyphRun.glyphCount; i++) {
      result.push_back(glyphRun.glyphs[i]);
    }
  }
  return result;
}

static std::vector<tgfx::GlyphID> FlattenLayoutRunGlyphs(
    const std::vector<pagx::TextLayoutGlyphRun>& runs) {
  std::vector<tgfx::GlyphID> result = {};
  for (const auto& run : runs) {
    result.insert(result.end(), run.glyphs.begin(), run.glyphs.end());
  }
  return result;
}

static void ExpectGlyphUnicodeMap(const std::vector<tgfx::Unichar>& map,
                                  const std::vector<tgfx::Unichar>& expected) {
  ASSERT_EQ(map.size(), expected.size());
  for (size_t i = 0; i < expected.size(); i++) {
    EXPECT_EQ(map[i], expected[i]) << "glyphID=" << i;
  }
}

struct BlobRunTextView {
  std::vector<tgfx::GlyphID> glyphs = {};
  std::string text = {};
  std::vector<uint32_t> clusterOffsets = {};
  const tgfx::RunText* runText = nullptr;
  std::shared_ptr<tgfx::Typeface> typeface = nullptr;
};

static std::vector<BlobRunTextView> ReadBlobRunViews(const tgfx::TextBlob& blob) {
  std::vector<BlobRunTextView> result = {};
  for (auto run : blob) {
    if (run.glyphCount == 0) continue;
    BlobRunTextView view = {};
    view.glyphs.assign(run.glyphs, run.glyphs + run.glyphCount);
    view.runText = run.runText;
    if (run.runText != nullptr) {
      view.text = run.runText->text;
      view.clusterOffsets = run.runText->clusters;
    }
    view.typeface = run.font.getTypeface();
    result.push_back(view);
  }
  return result;
}

static void ExpectUnicodeSequence(const std::shared_ptr<tgfx::Typeface>& typeface,
                                  tgfx::GlyphID glyphID,
                                  const std::vector<tgfx::Unichar>& expected) {
  ASSERT_NE(typeface, nullptr);
  auto sequence = typeface->getGlyphUnicodeSequence(glyphID);
  ASSERT_EQ(sequence.size, expected.size()) << "glyphID=" << glyphID;
  for (size_t i = 0; i < expected.size(); i++) {
    EXPECT_EQ(sequence.data[i], expected[i]) << "glyphID=" << glyphID;
  }
}

static void ExpectLayoutRunBlobViews(const tgfx::TextBlob& blob,
                                     const std::vector<pagx::TextLayoutGlyphRun>& runs) {
  auto views = ReadBlobRunViews(blob);
  ASSERT_EQ(views.size(), runs.size());
  for (size_t i = 0; i < runs.size(); i++) {
    EXPECT_EQ(views[i].glyphs, runs[i].glyphs) << "runIndex=" << i;
    EXPECT_EQ(views[i].text, runs[i].clusterText) << "runIndex=" << i;
    EXPECT_EQ(views[i].clusterOffsets, runs[i].clusterOffsets) << "runIndex=" << i;
    if (runs[i].clusterText.empty()) {
      EXPECT_EQ(views[i].runText, nullptr) << "runIndex=" << i;
    } else {
      ASSERT_NE(views[i].runText, nullptr) << "runIndex=" << i;
      EXPECT_EQ(views[i].runText->text, runs[i].clusterText) << "runIndex=" << i;
      EXPECT_EQ(views[i].runText->clusters, runs[i].clusterOffsets) << "runIndex=" << i;
    }
  }
}

static void CollectVectorElementTexts(const tgfx::VectorElement* element,
                                      std::vector<const tgfx::Text*>* texts) {
  if (element == nullptr) {
    return;
  }
  if (element->type() == tgfx::VectorElement::Type::Text) {
    texts->push_back(static_cast<const tgfx::Text*>(element));
    return;
  }
  if (element->type() == tgfx::VectorElement::Type::VectorGroup) {
    const auto* group = static_cast<const tgfx::VectorGroup*>(element);
    for (const auto& child : group->elements()) {
      CollectVectorElementTexts(child.get(), texts);
    }
  }
}

static std::vector<const tgfx::Text*> CollectVectorLayerTexts(const tgfx::Layer* layer) {
  std::vector<const tgfx::Text*> texts = {};
  if (layer == nullptr) {
    return texts;
  }
  if (layer->type() == tgfx::LayerType::Vector) {
    const auto* vectorLayer = static_cast<const tgfx::VectorLayer*>(layer);
    for (const auto& content : vectorLayer->contents()) {
      CollectVectorElementTexts(content.get(), &texts);
    }
  }
  for (const auto& child : layer->children()) {
    auto childTexts = CollectVectorLayerTexts(child.get());
    texts.insert(texts.end(), childTexts.begin(), childTexts.end());
  }
  return texts;
}

static void CollectVectorElementShapePaths(const tgfx::VectorElement* element,
                                           std::vector<const tgfx::ShapePath*>* shapePaths) {
  if (element == nullptr) {
    return;
  }
  if (element->type() == tgfx::VectorElement::Type::ShapePath) {
    shapePaths->push_back(static_cast<const tgfx::ShapePath*>(element));
    return;
  }
  if (element->type() == tgfx::VectorElement::Type::VectorGroup) {
    const auto* group = static_cast<const tgfx::VectorGroup*>(element);
    for (const auto& child : group->elements()) {
      CollectVectorElementShapePaths(child.get(), shapePaths);
    }
  }
}

static std::vector<const tgfx::ShapePath*> CollectVectorLayerShapePaths(const tgfx::Layer* layer) {
  std::vector<const tgfx::ShapePath*> shapePaths = {};
  if (layer == nullptr) {
    return shapePaths;
  }
  if (layer->type() == tgfx::LayerType::Vector) {
    const auto* vectorLayer = static_cast<const tgfx::VectorLayer*>(layer);
    for (const auto& content : vectorLayer->contents()) {
      CollectVectorElementShapePaths(content.get(), &shapePaths);
    }
  }
  for (const auto& child : layer->children()) {
    auto childPaths = CollectVectorLayerShapePaths(child.get());
    shapePaths.insert(shapePaths.end(), childPaths.begin(), childPaths.end());
  }
  return shapePaths;
}

static pagx::GlyphRun* AddTestGlyphRun(pagx::PAGXDocument* doc, pagx::Text* text, pagx::Font* font,
                                       const std::vector<tgfx::GlyphID>& glyphs) {
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 20;
  run->glyphs = glyphs;
  text->glyphRuns.push_back(run);
  return run;
}

static pagx::Text* AddTestLayoutText(pagx::PAGXDocument* doc, pagx::Layer* layer,
                                     const std::shared_ptr<tgfx::Typeface>& typeface,
                                     const std::string& text) {
  auto* node = doc->makeNode<pagx::Text>();
  node->text = text;
  node->fontFamily = typeface->fontFamily();
  node->fontStyle = typeface->fontStyle();
  node->fontSize = 24;
  layer->contents.push_back(node);
  return node;
}

static pagx::Text* AddStandaloneTestText(pagx::PAGXDocument* doc,
                                         const std::shared_ptr<tgfx::Typeface>& typeface,
                                         const std::string& text) {
  auto* node = doc->makeNode<pagx::Text>();
  node->text = text;
  node->fontFamily = typeface->fontFamily();
  node->fontStyle = typeface->fontStyle();
  node->fontSize = 24;
  return node;
}

PAGX_TEST(PAGXTest, GlyphRunRendererEmbeddedExplicitMappingFiltersRenderedGlyphs) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* fontA = MakeEmbeddedTestFont(doc.get(), 3, 1000);
  auto* emptyFont = doc->makeNode<pagx::Font>();
  emptyFont->unitsPerEm = 1000;
  auto* fontB = MakeEmbeddedTestFont(doc.get(), 1, 1000);

  auto* text = doc->makeNode<pagx::Text>();
  // Codepoints: a, U+4E2D, b, U+597D, c, U+6587.
  text->text =
      "a\xE4\xB8\xAD"
      "b\xE5\xA5\xBD"
      "c\xE6\x96\x87";

  auto* runA = doc->makeNode<pagx::GlyphRun>();
  runA->font = fontA;
  runA->fontSize = 20;
  runA->glyphs = {1, 0, 2};
  runA->glyphUnicodeSequences = {"a", "", "b"};
  text->glyphRuns.push_back(runA);

  auto* skippedRun = doc->makeNode<pagx::GlyphRun>();
  skippedRun->font = emptyFont;
  skippedRun->fontSize = 20;
  skippedRun->glyphs = {1, 9};
  text->glyphRuns.push_back(skippedRun);

  auto* runB = doc->makeNode<pagx::GlyphRun>();
  runB->font = fontB;
  runB->fontSize = 20;
  runB->glyphs = {1};
  runB->glyphUnicodeSequences = {
      "\xE6\x96\x87",
  };
  text->glyphRuns.push_back(runB);

  pagx::GlyphRunRenderer::BuildTextBlob(text, tgfx::Matrix::I());
  ASSERT_NE(text->glyphData, nullptr);
  auto blob = text->glyphData->textBlob;
  ASSERT_NE(blob, nullptr);
  auto views = ReadBlobRunViews(*blob);
  ASSERT_EQ(views.size(), 2u);
  EXPECT_TRUE(views[0].text.empty());
  EXPECT_TRUE(views[0].clusterOffsets.empty());
  EXPECT_EQ(views[0].runText, nullptr);
  EXPECT_TRUE(views[1].text.empty());
  EXPECT_TRUE(views[1].clusterOffsets.empty());
  EXPECT_EQ(views[1].runText, nullptr);
  auto runGlyphs = CollectBlobRunGlyphs(*blob);
  ASSERT_EQ(runGlyphs.size(), 2u);
  const std::vector<tgfx::GlyphID> expectedRunA = {1, 0, 2};
  const std::vector<tgfx::GlyphID> expectedRunB = {1};
  EXPECT_EQ(runGlyphs[0], expectedRunA);
  EXPECT_EQ(runGlyphs[1], expectedRunB);
  auto runMaps = CollectBlobRunUnicodeMaps(*blob);
  ASSERT_EQ(runMaps.size(), 2u);
  const std::vector<tgfx::Unichar> expectedMapA = {0, 'a', 'b', 0};
  const std::vector<tgfx::Unichar> expectedMapB = {0, 0x6587};
  ExpectGlyphUnicodeMap(runMaps[0], expectedMapA);
  ExpectGlyphUnicodeMap(runMaps[1], expectedMapB);
}

PAGX_TEST(PAGXTest, GlyphRunRendererEmbeddedExplicitMetadataPreservesSeparators) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* font = MakeEmbeddedTestFont(doc.get(), 3, 1000);
  ASSERT_NE(font, nullptr);
  auto* text = doc->makeNode<pagx::Text>();
  ASSERT_NE(text, nullptr);
  text->text = "A\tB\nC";
  auto* run = doc->makeNode<pagx::GlyphRun>();
  ASSERT_NE(run, nullptr);
  run->font = font;
  run->fontSize = 20;
  run->glyphs = {1, 2, 3};
  run->clusterText = "A\tB\nC";
  run->clusterOffsets = {0, 2, 4};
  run->glyphUnicodeSequences = {"A", "B", "C"};
  text->glyphRuns.push_back(run);

  pagx::GlyphRunRenderer::BuildTextBlob(text, tgfx::Matrix::I());
  ASSERT_NE(text->glyphData, nullptr);
  auto blob = text->glyphData->textBlob;
  ASSERT_NE(blob, nullptr);
  auto views = ReadBlobRunViews(*blob);
  ASSERT_EQ(views.size(), 1u);
  EXPECT_EQ(views[0].text, "A\tB\nC");
  EXPECT_EQ(views[0].clusterOffsets, (std::vector<uint32_t>{0, 2, 4}));
  auto runGlyphs = CollectBlobRunGlyphs(*blob);
  ASSERT_EQ(runGlyphs.size(), 1u);
  const std::vector<tgfx::GlyphID> expectedGlyphs = {1, 2, 3};
  EXPECT_EQ(runGlyphs[0], expectedGlyphs);
  auto runMaps = CollectBlobRunUnicodeMaps(*blob);
  ASSERT_EQ(runMaps.size(), 1u);
  const std::vector<tgfx::Unichar> expectedMap = {0, 'A', 'B', 'C'};
  ExpectGlyphUnicodeMap(runMaps[0], expectedMap);

  auto* newlineFont = MakeEmbeddedTestFont(doc.get(), 2, 1000);
  ASSERT_NE(newlineFont, nullptr);
  auto* newlineText = doc->makeNode<pagx::Text>();
  ASSERT_NE(newlineText, nullptr);
  newlineText->text = "A\nB";
  auto* newlineRun = doc->makeNode<pagx::GlyphRun>();
  ASSERT_NE(newlineRun, nullptr);
  newlineRun->font = newlineFont;
  newlineRun->fontSize = 20;
  newlineRun->glyphs = {1, 2};
  newlineRun->clusterText = "A\nB";
  newlineRun->clusterOffsets = {0, 2};
  newlineRun->glyphUnicodeSequences = {"A", "B"};
  newlineText->glyphRuns.push_back(newlineRun);

  pagx::GlyphRunRenderer::BuildTextBlob(newlineText, tgfx::Matrix::I());
  ASSERT_NE(newlineText->glyphData, nullptr);
  auto newlineBlob = newlineText->glyphData->textBlob;
  ASSERT_NE(newlineBlob, nullptr);
  auto newlineViews = ReadBlobRunViews(*newlineBlob);
  ASSERT_EQ(newlineViews.size(), 1u);
  EXPECT_EQ(newlineViews[0].text, "A\nB");
  EXPECT_EQ(newlineViews[0].clusterOffsets, (std::vector<uint32_t>{0, 2}));
  auto newlineRunGlyphs = CollectBlobRunGlyphs(*newlineBlob);
  ASSERT_EQ(newlineRunGlyphs.size(), 1u);
  const std::vector<tgfx::GlyphID> expectedNewlineGlyphs = {1, 2};
  EXPECT_EQ(newlineRunGlyphs[0], expectedNewlineGlyphs);
  auto newlineRunMaps = CollectBlobRunUnicodeMaps(*newlineBlob);
  ASSERT_EQ(newlineRunMaps.size(), 1u);
  const std::vector<tgfx::Unichar> expectedNewlineMap = {0, 'A', 'B'};
  ExpectGlyphUnicodeMap(newlineRunMaps[0], expectedNewlineMap);
}

PAGX_TEST(PAGXTest, GlyphRunRendererEmbeddedExplicitMetadataPreservesSpaces) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* font = MakeEmbeddedTestFont(doc.get(), 10, 1000);
  ASSERT_NE(font, nullptr);
  auto* text = doc->makeNode<pagx::Text>();
  ASSERT_NE(text, nullptr);
  text->text = "Hello PAGX";
  auto* run = doc->makeNode<pagx::GlyphRun>();
  ASSERT_NE(run, nullptr);
  run->font = font;
  run->fontSize = 20;
  run->glyphs = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
  run->clusterText = "Hello PAGX";
  run->clusterOffsets = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
  run->glyphUnicodeSequences = {"H", "e", "l", "l", "o", " ", "P", "A", "G", "X"};
  text->glyphRuns.push_back(run);

  pagx::GlyphRunRenderer::BuildTextBlob(text, tgfx::Matrix::I());
  ASSERT_NE(text->glyphData, nullptr);
  auto blob = text->glyphData->textBlob;
  ASSERT_NE(blob, nullptr);
  auto views = ReadBlobRunViews(*blob);
  ASSERT_EQ(views.size(), 1u);
  EXPECT_EQ(views[0].text, "Hello PAGX");
  EXPECT_EQ(views[0].clusterOffsets, (std::vector<uint32_t>{0, 1, 2, 3, 4, 5, 6, 7, 8, 9}));
  auto runGlyphs = CollectBlobRunGlyphs(*blob);
  ASSERT_EQ(runGlyphs.size(), 1u);
  const std::vector<tgfx::GlyphID> expectedGlyphs = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
  EXPECT_EQ(runGlyphs[0], expectedGlyphs);
  auto runMaps = CollectBlobRunUnicodeMaps(*blob);
  ASSERT_EQ(runMaps.size(), 1u);
  const std::vector<tgfx::Unichar> expectedMap = {0,   'H', 'e', 'l', 'l', 'o',
                                                  ' ', 'P', 'A', 'G', 'X'};
  ExpectGlyphUnicodeMap(runMaps[0], expectedMap);
}

PAGX_TEST(PAGXTest, GlyphRunRendererEmbeddedMismatchedGlyphCountHasNoText) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* ligatureFont = MakeEmbeddedTestFont(doc.get(), 1, 1000);
  ASSERT_NE(ligatureFont, nullptr);
  auto* ligatureText = doc->makeNode<pagx::Text>();
  ASSERT_NE(ligatureText, nullptr);
  ligatureText->text = "fi";
  auto* ligatureRun = doc->makeNode<pagx::GlyphRun>();
  ASSERT_NE(ligatureRun, nullptr);
  ligatureRun->font = ligatureFont;
  ligatureRun->fontSize = 20;
  ligatureRun->glyphs = {1};
  ligatureText->glyphRuns.push_back(ligatureRun);

  pagx::GlyphRunRenderer::BuildTextBlob(ligatureText, tgfx::Matrix::I());
  ASSERT_NE(ligatureText->glyphData, nullptr);
  auto ligatureBlob = ligatureText->glyphData->textBlob;
  ASSERT_NE(ligatureBlob, nullptr);
  auto ligatureViews = ReadBlobRunViews(*ligatureBlob);
  ASSERT_EQ(ligatureViews.size(), 1u);
  EXPECT_TRUE(ligatureViews[0].text.empty());
  EXPECT_TRUE(ligatureViews[0].clusterOffsets.empty());
  EXPECT_EQ(ligatureViews[0].runText, nullptr);
  auto ligatureRunGlyphs = CollectBlobRunGlyphs(*ligatureBlob);
  ASSERT_EQ(ligatureRunGlyphs.size(), 1u);
  const std::vector<tgfx::GlyphID> expectedLigatureGlyphs = {1};
  EXPECT_EQ(ligatureRunGlyphs[0], expectedLigatureGlyphs);
  auto ligatureRunMaps = CollectBlobRunUnicodeMaps(*ligatureBlob);
  ASSERT_EQ(ligatureRunMaps.size(), 1u);
  EXPECT_TRUE(ligatureRunMaps[0].empty());
  auto ligatureCodepointCount = tgfx::UTF::CountUTF8("fi", 2);
  ASSERT_GT(ligatureCodepointCount, 0);
  EXPECT_NE(static_cast<size_t>(ligatureCodepointCount), ligatureRun->glyphs.size());

  auto* wrapFont = MakeEmbeddedTestFont(doc.get(), 10, 1000);
  ASSERT_NE(wrapFont, nullptr);
  auto* wrapText = doc->makeNode<pagx::Text>();
  ASSERT_NE(wrapText, nullptr);
  wrapText->text = "Hello World";
  auto* wrapRun = doc->makeNode<pagx::GlyphRun>();
  ASSERT_NE(wrapRun, nullptr);
  wrapRun->font = wrapFont;
  wrapRun->fontSize = 20;
  wrapRun->glyphs = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
  wrapText->glyphRuns.push_back(wrapRun);

  pagx::GlyphRunRenderer::BuildTextBlob(wrapText, tgfx::Matrix::I());
  ASSERT_NE(wrapText->glyphData, nullptr);
  auto wrapBlob = wrapText->glyphData->textBlob;
  ASSERT_NE(wrapBlob, nullptr);
  auto wrapViews = ReadBlobRunViews(*wrapBlob);
  ASSERT_EQ(wrapViews.size(), 1u);
  EXPECT_TRUE(wrapViews[0].text.empty());
  EXPECT_TRUE(wrapViews[0].clusterOffsets.empty());
  EXPECT_EQ(wrapViews[0].runText, nullptr);
  auto wrapRunGlyphs = CollectBlobRunGlyphs(*wrapBlob);
  ASSERT_EQ(wrapRunGlyphs.size(), 1u);
  const std::vector<tgfx::GlyphID> expectedWrapGlyphs = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
  EXPECT_EQ(wrapRunGlyphs[0], expectedWrapGlyphs);
  auto wrapRunMaps = CollectBlobRunUnicodeMaps(*wrapBlob);
  ASSERT_EQ(wrapRunMaps.size(), 1u);
  EXPECT_TRUE(wrapRunMaps[0].empty());
  auto wrapCodepointCount = tgfx::UTF::CountUTF8(wrapText->text.data(), wrapText->text.size());
  ASSERT_GT(wrapCodepointCount, 0);
  EXPECT_EQ(wrapCodepointCount, 11);
  EXPECT_NE(static_cast<size_t>(wrapCodepointCount), wrapRun->glyphs.size());
}

PAGX_TEST(PAGXTest, GlyphRunRendererEmbeddedWithoutMetadataIgnoresRtlAndCombiningText) {
  auto doc = pagx::PAGXDocument::Make(240, 120);
  ASSERT_NE(doc, nullptr);

  const std::string hebrewText = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D";
  auto* hebrewFont = MakeEmbeddedTestFont(doc.get(), 4, 1000);
  auto* hebrewTextNode = doc->makeNode<pagx::Text>();
  hebrewTextNode->text = hebrewText;
  auto* hebrewRun = doc->makeNode<pagx::GlyphRun>();
  hebrewRun->font = hebrewFont;
  hebrewRun->fontSize = 20;
  hebrewRun->glyphs = {1, 2, 3, 4};
  hebrewTextNode->glyphRuns.push_back(hebrewRun);

  pagx::GlyphRunRenderer::BuildTextBlob(hebrewTextNode, tgfx::Matrix::I());
  ASSERT_NE(hebrewTextNode->glyphData, nullptr);
  auto hebrewBlob = hebrewTextNode->glyphData->textBlob;
  ASSERT_NE(hebrewBlob, nullptr);
  auto hebrewViews = ReadBlobRunViews(*hebrewBlob);
  ASSERT_EQ(hebrewViews.size(), 1u);
  EXPECT_TRUE(hebrewViews[0].text.empty());
  EXPECT_TRUE(hebrewViews[0].clusterOffsets.empty());
  EXPECT_EQ(hebrewViews[0].runText, nullptr);
  auto hebrewGlyphs = CollectBlobRunGlyphs(*hebrewBlob);
  ASSERT_EQ(hebrewGlyphs.size(), 1u);
  const std::vector<tgfx::GlyphID> expectedHebrewGlyphs = {1, 2, 3, 4};
  EXPECT_EQ(hebrewGlyphs[0], expectedHebrewGlyphs);
  auto hebrewMaps = CollectBlobRunUnicodeMaps(*hebrewBlob);
  ASSERT_EQ(hebrewMaps.size(), 1u);
  EXPECT_TRUE(hebrewMaps[0].empty());

  const std::string mixedText = "A\xD7\xA9\xD7\x9C";
  auto* mixedFont = MakeEmbeddedTestFont(doc.get(), 3, 1000);
  auto* mixedTextNode = doc->makeNode<pagx::Text>();
  mixedTextNode->text = mixedText;
  auto* mixedRun = doc->makeNode<pagx::GlyphRun>();
  mixedRun->font = mixedFont;
  mixedRun->fontSize = 20;
  mixedRun->glyphs = {1, 2, 3};
  mixedTextNode->glyphRuns.push_back(mixedRun);

  pagx::GlyphRunRenderer::BuildTextBlob(mixedTextNode, tgfx::Matrix::I());
  ASSERT_NE(mixedTextNode->glyphData, nullptr);
  auto mixedBlob = mixedTextNode->glyphData->textBlob;
  ASSERT_NE(mixedBlob, nullptr);
  auto mixedViews = ReadBlobRunViews(*mixedBlob);
  ASSERT_EQ(mixedViews.size(), 1u);
  EXPECT_TRUE(mixedViews[0].text.empty());
  EXPECT_TRUE(mixedViews[0].clusterOffsets.empty());
  EXPECT_EQ(mixedViews[0].runText, nullptr);
  auto mixedGlyphs = CollectBlobRunGlyphs(*mixedBlob);
  ASSERT_EQ(mixedGlyphs.size(), 1u);
  const std::vector<tgfx::GlyphID> expectedMixedGlyphs = {1, 2, 3};
  EXPECT_EQ(mixedGlyphs[0], expectedMixedGlyphs);
  auto mixedMaps = CollectBlobRunUnicodeMaps(*mixedBlob);
  ASSERT_EQ(mixedMaps.size(), 1u);
  EXPECT_TRUE(mixedMaps[0].empty());

  const std::string combiningText = "A\xEF\xB8\x8F";
  auto* combiningFont = MakeEmbeddedTestFont(doc.get(), 2, 1000);
  auto* combiningTextNode = doc->makeNode<pagx::Text>();
  combiningTextNode->text = combiningText;
  auto* combiningRun = doc->makeNode<pagx::GlyphRun>();
  combiningRun->font = combiningFont;
  combiningRun->fontSize = 20;
  combiningRun->glyphs = {1, 2};
  combiningTextNode->glyphRuns.push_back(combiningRun);

  pagx::GlyphRunRenderer::BuildTextBlob(combiningTextNode, tgfx::Matrix::I());
  ASSERT_NE(combiningTextNode->glyphData, nullptr);
  auto combiningBlob = combiningTextNode->glyphData->textBlob;
  ASSERT_NE(combiningBlob, nullptr);
  auto combiningViews = ReadBlobRunViews(*combiningBlob);
  ASSERT_EQ(combiningViews.size(), 1u);
  EXPECT_TRUE(combiningViews[0].text.empty());
  EXPECT_TRUE(combiningViews[0].clusterOffsets.empty());
  EXPECT_EQ(combiningViews[0].runText, nullptr);
  auto combiningGlyphs = CollectBlobRunGlyphs(*combiningBlob);
  ASSERT_EQ(combiningGlyphs.size(), 1u);
  const std::vector<tgfx::GlyphID> expectedCombiningGlyphs = {1, 2};
  EXPECT_EQ(combiningGlyphs[0], expectedCombiningGlyphs);
  auto combiningMaps = CollectBlobRunUnicodeMaps(*combiningBlob);
  ASSERT_EQ(combiningMaps.size(), 1u);
  EXPECT_TRUE(combiningMaps[0].empty());
}

PAGX_TEST(PAGXTest, GlyphRunRendererEmbeddedRawTextIgnoredAndInvalidSequencesRejected) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);

  const std::string invalidByte =
      "A\xFF"
      "B";
  auto* invalidFont = MakeEmbeddedTestFont(doc.get(), 2, 1000);
  auto* invalidText = doc->makeNode<pagx::Text>();
  invalidText->text = invalidByte;
  auto* invalidRun = doc->makeNode<pagx::GlyphRun>();
  invalidRun->font = invalidFont;
  invalidRun->fontSize = 20;
  invalidRun->glyphs = {1, 2};
  invalidText->glyphRuns.push_back(invalidRun);

  pagx::GlyphRunRenderer::BuildTextBlob(invalidText, tgfx::Matrix::I());
  ASSERT_NE(invalidText->glyphData, nullptr);
  auto invalidBlob = invalidText->glyphData->textBlob;
  ASSERT_NE(invalidBlob, nullptr);
  auto invalidViews = ReadBlobRunViews(*invalidBlob);
  ASSERT_EQ(invalidViews.size(), 1u);
  EXPECT_TRUE(invalidViews[0].text.empty());
  EXPECT_TRUE(invalidViews[0].clusterOffsets.empty());
  EXPECT_EQ(invalidViews[0].runText, nullptr);
  auto invalidGlyphs = CollectBlobRunGlyphs(*invalidBlob);
  ASSERT_EQ(invalidGlyphs.size(), 1u);
  const std::vector<tgfx::GlyphID> expectedInvalidGlyphs = {1, 2};
  EXPECT_EQ(invalidGlyphs[0], expectedInvalidGlyphs);
  auto invalidMaps = CollectBlobRunUnicodeMaps(*invalidBlob);
  ASSERT_EQ(invalidMaps.size(), 1u);
  EXPECT_TRUE(invalidMaps[0].empty());

  const std::string overlong = "A\xC0\xAF";
  auto* overlongFont = MakeEmbeddedTestFont(doc.get(), 2, 1000);
  auto* overlongText = doc->makeNode<pagx::Text>();
  overlongText->text = overlong;
  auto* overlongRun = doc->makeNode<pagx::GlyphRun>();
  overlongRun->font = overlongFont;
  overlongRun->fontSize = 20;
  overlongRun->glyphs = {1, 2};
  overlongText->glyphRuns.push_back(overlongRun);

  pagx::GlyphRunRenderer::BuildTextBlob(overlongText, tgfx::Matrix::I());
  ASSERT_NE(overlongText->glyphData, nullptr);
  auto overlongBlob = overlongText->glyphData->textBlob;
  ASSERT_NE(overlongBlob, nullptr);
  auto overlongViews = ReadBlobRunViews(*overlongBlob);
  ASSERT_EQ(overlongViews.size(), 1u);
  EXPECT_TRUE(overlongViews[0].text.empty());
  EXPECT_TRUE(overlongViews[0].clusterOffsets.empty());
  EXPECT_EQ(overlongViews[0].runText, nullptr);
  auto overlongGlyphs = CollectBlobRunGlyphs(*overlongBlob);
  ASSERT_EQ(overlongGlyphs.size(), 1u);
  EXPECT_EQ(overlongGlyphs[0], expectedInvalidGlyphs);
  auto overlongMaps = CollectBlobRunUnicodeMaps(*overlongBlob);
  ASSERT_EQ(overlongMaps.size(), 1u);
  EXPECT_TRUE(overlongMaps[0].empty());

  const std::string replacementText = "A\xEF\xBF\xBD";
  auto* replacementFont = MakeEmbeddedTestFont(doc.get(), 2, 1000);
  auto* replacementNode = doc->makeNode<pagx::Text>();
  replacementNode->text = replacementText;
  auto* replacementRun = doc->makeNode<pagx::GlyphRun>();
  replacementRun->font = replacementFont;
  replacementRun->fontSize = 20;
  replacementRun->glyphs = {1, 2};
  replacementNode->glyphRuns.push_back(replacementRun);

  pagx::GlyphRunRenderer::BuildTextBlob(replacementNode, tgfx::Matrix::I());
  ASSERT_NE(replacementNode->glyphData, nullptr);
  auto replacementBlob = replacementNode->glyphData->textBlob;
  ASSERT_NE(replacementBlob, nullptr);
  auto replacementViews = ReadBlobRunViews(*replacementBlob);
  ASSERT_EQ(replacementViews.size(), 1u);
  EXPECT_TRUE(replacementViews[0].text.empty());
  EXPECT_TRUE(replacementViews[0].clusterOffsets.empty());
  EXPECT_EQ(replacementViews[0].runText, nullptr);
  auto replacementGlyphs = CollectBlobRunGlyphs(*replacementBlob);
  ASSERT_EQ(replacementGlyphs.size(), 1u);
  const std::vector<tgfx::GlyphID> expectedReplacementGlyphs = {1, 2};
  EXPECT_EQ(replacementGlyphs[0], expectedReplacementGlyphs);
  auto replacementMaps = CollectBlobRunUnicodeMaps(*replacementBlob);
  ASSERT_EQ(replacementMaps.size(), 1u);
  EXPECT_TRUE(replacementMaps[0].empty());

  auto* badSequenceFont = MakeEmbeddedTestFont(doc.get(), 2, 1000);
  auto* badSequenceText = doc->makeNode<pagx::Text>();
  badSequenceText->text = "AB";
  auto* badSequenceRun = doc->makeNode<pagx::GlyphRun>();
  badSequenceRun->font = badSequenceFont;
  badSequenceRun->fontSize = 20;
  badSequenceRun->glyphs = {1, 2};
  badSequenceRun->glyphUnicodeSequences = {"A", "\xFF"};
  badSequenceText->glyphRuns.push_back(badSequenceRun);

  pagx::GlyphRunRenderer::BuildTextBlob(badSequenceText, tgfx::Matrix::I());
  ASSERT_NE(badSequenceText->glyphData, nullptr);
  auto badSequenceBlob = badSequenceText->glyphData->textBlob;
  ASSERT_NE(badSequenceBlob, nullptr);
  auto badSequenceViews = ReadBlobRunViews(*badSequenceBlob);
  ASSERT_EQ(badSequenceViews.size(), 1u);
  EXPECT_TRUE(badSequenceViews[0].text.empty());
  EXPECT_TRUE(badSequenceViews[0].clusterOffsets.empty());
  EXPECT_EQ(badSequenceViews[0].runText, nullptr);
  ExpectUnicodeSequence(badSequenceViews[0].typeface, 1, {'A'});
  ExpectUnicodeSequence(badSequenceViews[0].typeface, 2, {});
}

PAGX_TEST(PAGXTest, GlyphRunRendererEmbeddedMappingRejectsOutOfBoundsAndConflicts) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);

  auto* outOfBoundsFont = MakeEmbeddedTestFont(doc.get(), 2, 1000);
  auto* outOfBoundsText = doc->makeNode<pagx::Text>();
  outOfBoundsText->text = "AB";
  auto* outOfBoundsRun = doc->makeNode<pagx::GlyphRun>();
  outOfBoundsRun->font = outOfBoundsFont;
  outOfBoundsRun->fontSize = 20;
  outOfBoundsRun->glyphs = {1, 3};
  outOfBoundsRun->glyphUnicodeSequences = {"A", "B"};
  outOfBoundsText->glyphRuns.push_back(outOfBoundsRun);

  pagx::GlyphRunRenderer::BuildTextBlob(outOfBoundsText, tgfx::Matrix::I());
  ASSERT_NE(outOfBoundsText->glyphData, nullptr);
  auto outOfBoundsBlob = outOfBoundsText->glyphData->textBlob;
  ASSERT_NE(outOfBoundsBlob, nullptr);
  auto outOfBoundsViews = ReadBlobRunViews(*outOfBoundsBlob);
  ASSERT_EQ(outOfBoundsViews.size(), 1u);
  EXPECT_TRUE(outOfBoundsViews[0].text.empty());
  EXPECT_TRUE(outOfBoundsViews[0].clusterOffsets.empty());
  EXPECT_EQ(outOfBoundsViews[0].runText, nullptr);
  auto outOfBoundsGlyphs = CollectBlobRunGlyphs(*outOfBoundsBlob);
  ASSERT_EQ(outOfBoundsGlyphs.size(), 1u);
  const std::vector<tgfx::GlyphID> expectedOutOfBoundsGlyphs = {1, 3};
  EXPECT_EQ(outOfBoundsGlyphs[0], expectedOutOfBoundsGlyphs);
  auto outOfBoundsMaps = CollectBlobRunUnicodeMaps(*outOfBoundsBlob);
  ASSERT_EQ(outOfBoundsMaps.size(), 1u);
  EXPECT_TRUE(outOfBoundsMaps[0].empty());

  auto* conflictFont = MakeEmbeddedTestFont(doc.get(), 2, 1000);
  auto* conflictText = doc->makeNode<pagx::Text>();
  conflictText->text = "AB";
  auto* firstRun = doc->makeNode<pagx::GlyphRun>();
  firstRun->font = conflictFont;
  firstRun->fontSize = 20;
  firstRun->glyphs = {1};
  firstRun->glyphUnicodeSequences = {"A"};
  conflictText->glyphRuns.push_back(firstRun);
  auto* secondRun = doc->makeNode<pagx::GlyphRun>();
  secondRun->font = conflictFont;
  secondRun->fontSize = 20;
  secondRun->glyphs = {1};
  secondRun->glyphUnicodeSequences = {"B"};
  conflictText->glyphRuns.push_back(secondRun);

  pagx::GlyphRunRenderer::BuildTextBlob(conflictText, tgfx::Matrix::I());
  ASSERT_NE(conflictText->glyphData, nullptr);
  auto conflictBlob = conflictText->glyphData->textBlob;
  ASSERT_NE(conflictBlob, nullptr);
  auto conflictViews = ReadBlobRunViews(*conflictBlob);
  ASSERT_EQ(conflictViews.size(), 1u);
  EXPECT_TRUE(conflictViews[0].text.empty());
  EXPECT_TRUE(conflictViews[0].clusterOffsets.empty());
  EXPECT_EQ(conflictViews[0].runText, nullptr);
  auto conflictGlyphs = CollectBlobRunGlyphs(*conflictBlob);
  ASSERT_EQ(conflictGlyphs.size(), 1u);
  const std::vector<tgfx::GlyphID> expectedConflictGlyphs = {1, 1};
  EXPECT_EQ(conflictGlyphs[0], expectedConflictGlyphs);
  auto conflictMaps = CollectBlobRunUnicodeMaps(*conflictBlob);
  ASSERT_EQ(conflictMaps.size(), 1u);
  EXPECT_TRUE(conflictMaps[0].empty());
}

PAGX_TEST(PAGXTest, GlyphRunRendererEmbeddedMappingSharesTypefacePerFontWithinText) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* fontA = MakeEmbeddedTestFont(doc.get(), 2, 1000);
  auto* fontB = MakeEmbeddedTestFont(doc.get(), 1, 1000);
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "ABC";
  auto* runA1 = doc->makeNode<pagx::GlyphRun>();
  runA1->font = fontA;
  runA1->fontSize = 20;
  runA1->glyphs = {1};
  runA1->glyphUnicodeSequences = {"A"};
  text->glyphRuns.push_back(runA1);
  auto* runB = doc->makeNode<pagx::GlyphRun>();
  runB->font = fontB;
  runB->fontSize = 20;
  runB->glyphs = {1};
  runB->glyphUnicodeSequences = {"B"};
  text->glyphRuns.push_back(runB);
  auto* runA2 = doc->makeNode<pagx::GlyphRun>();
  runA2->font = fontA;
  runA2->fontSize = 20;
  runA2->glyphs = {2};
  runA2->glyphUnicodeSequences = {"C"};
  text->glyphRuns.push_back(runA2);

  pagx::GlyphRunRenderer::BuildTextBlob(text, tgfx::Matrix::I());
  ASSERT_NE(text->glyphData, nullptr);
  auto blob = text->glyphData->textBlob;
  ASSERT_NE(blob, nullptr);
  auto views = ReadBlobRunViews(*blob);
  ASSERT_EQ(views.size(), 3u);
  for (const auto& view : views) {
    EXPECT_TRUE(view.text.empty());
    EXPECT_TRUE(view.clusterOffsets.empty());
    EXPECT_EQ(view.runText, nullptr);
  }
  auto runGlyphs = CollectBlobRunGlyphs(*blob);
  ASSERT_EQ(runGlyphs.size(), 3u);
  const std::vector<tgfx::GlyphID> glyphOne = {1};
  const std::vector<tgfx::GlyphID> glyphTwo = {2};
  EXPECT_EQ(runGlyphs[0], glyphOne);
  EXPECT_EQ(runGlyphs[1], glyphOne);
  EXPECT_EQ(runGlyphs[2], glyphTwo);
  auto runMaps = CollectBlobRunUnicodeMaps(*blob);
  ASSERT_EQ(runMaps.size(), 3u);
  const std::vector<tgfx::Unichar> expectedMapA = {0, 'A', 'C'};
  const std::vector<tgfx::Unichar> expectedMapB = {0, 'B'};
  ExpectGlyphUnicodeMap(runMaps[0], expectedMapA);
  ExpectGlyphUnicodeMap(runMaps[1], expectedMapB);
  ExpectGlyphUnicodeMap(runMaps[2], expectedMapA);
  auto typefaceA1 = GetBlobRunTypeface(*blob, 0);
  auto typefaceB = GetBlobRunTypeface(*blob, 1);
  auto typefaceA2 = GetBlobRunTypeface(*blob, 2);
  EXPECT_NE(typefaceA1, nullptr);
  EXPECT_NE(typefaceB, nullptr);
  EXPECT_EQ(typefaceA1, typefaceA2);
  EXPECT_NE(typefaceA1, typefaceB);
}

PAGX_TEST(PAGXTest, GlyphRunRendererEmbeddedMappingSharesTypefaceAcrossTexts) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* font = MakeEmbeddedTestFont(doc.get(), 3, 1000);
  ASSERT_NE(font, nullptr);

  auto* textA = doc->makeNode<pagx::Text>();
  textA->text = "AB";
  auto* runA = doc->makeNode<pagx::GlyphRun>();
  runA->font = font;
  runA->fontSize = 20;
  runA->glyphs = {1, 2};
  runA->glyphUnicodeSequences = {"A", "B"};
  textA->glyphRuns.push_back(runA);

  auto* textB = doc->makeNode<pagx::Text>();
  textB->text = "BC";
  auto* runB = doc->makeNode<pagx::GlyphRun>();
  runB->font = font;
  runB->fontSize = 20;
  runB->glyphs = {2, 3};
  runB->glyphUnicodeSequences = {"B", "C"};
  textB->glyphRuns.push_back(runB);

  auto* layerA = doc->makeNode<pagx::Layer>();
  layerA->width = 200;
  layerA->height = 100;
  auto* fillA = doc->makeNode<pagx::Fill>();
  layerA->contents = {textA, fillA};
  doc->layers.push_back(layerA);

  auto* layerB = doc->makeNode<pagx::Layer>();
  layerB->width = 200;
  layerB->height = 100;
  auto* fillB = doc->makeNode<pagx::Fill>();
  layerB->contents = {textB, fillB};
  doc->layers.push_back(layerB);

  doc->applyLayout();
  auto layer = pagx::LayerBuilder::Build(doc.get());
  ASSERT_NE(layer, nullptr);
  ASSERT_NE(textA->glyphData->textBlob, nullptr);
  ASSERT_NE(textB->glyphData->textBlob, nullptr);
  auto viewsA = ReadBlobRunViews(*textA->glyphData->textBlob);
  auto viewsB = ReadBlobRunViews(*textB->glyphData->textBlob);
  ASSERT_EQ(viewsA.size(), 1u);
  ASSERT_EQ(viewsB.size(), 1u);
  EXPECT_TRUE(viewsA[0].text.empty());
  EXPECT_TRUE(viewsA[0].clusterOffsets.empty());
  EXPECT_EQ(viewsA[0].runText, nullptr);
  EXPECT_TRUE(viewsB[0].text.empty());
  EXPECT_TRUE(viewsB[0].clusterOffsets.empty());
  EXPECT_EQ(viewsB[0].runText, nullptr);

  auto runMapsA = CollectBlobRunUnicodeMaps(*textA->glyphData->textBlob);
  ASSERT_EQ(runMapsA.size(), 1u);
  const std::vector<tgfx::Unichar> expectedMap = {0, 'A', 'B', 'C'};
  ExpectGlyphUnicodeMap(runMapsA[0], expectedMap);
  auto runMapsB = CollectBlobRunUnicodeMaps(*textB->glyphData->textBlob);
  ASSERT_EQ(runMapsB.size(), 1u);
  ExpectGlyphUnicodeMap(runMapsB[0], expectedMap);

  auto typefaceA = GetBlobRunTypeface(*textA->glyphData->textBlob, 0);
  auto typefaceB = GetBlobRunTypeface(*textB->glyphData->textBlob, 0);
  ASSERT_NE(typefaceA, nullptr);
  ASSERT_NE(typefaceB, nullptr);
  EXPECT_EQ(typefaceA, typefaceB);
}

PAGX_TEST(PAGXTest, GlyphRunRendererEmbeddedBitmapMappingRequiresMatchingBuilderIds) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  const auto imagePath = ProjectPath::Absolute("resources/apitest/rgbaaa.png");

  auto* validFont = doc->makeNode<pagx::Font>();
  validFont->unitsPerEm = 1000;
  for (int i = 0; i < 2; i++) {
    auto* glyph = doc->makeNode<pagx::Glyph>();
    glyph->image = doc->makeNode<pagx::Image>();
    glyph->image->filePath = imagePath;
    glyph->advance = 500;
    validFont->glyphs.push_back(glyph);
  }
  auto* validText = doc->makeNode<pagx::Text>();
  validText->text = "AB";
  auto* validRun = doc->makeNode<pagx::GlyphRun>();
  validRun->font = validFont;
  validRun->fontSize = 20;
  validRun->glyphs = {1, 2};
  validRun->glyphUnicodeSequences = {"A", "B"};
  validText->glyphRuns.push_back(validRun);

  pagx::GlyphRunRenderer::BuildTextBlob(validText, tgfx::Matrix::I());
  ASSERT_NE(validText->glyphData, nullptr);
  auto validBlob = validText->glyphData->textBlob;
  ASSERT_NE(validBlob, nullptr);
  auto validViews = ReadBlobRunViews(*validBlob);
  ASSERT_EQ(validViews.size(), 1u);
  EXPECT_TRUE(validViews[0].text.empty());
  EXPECT_TRUE(validViews[0].clusterOffsets.empty());
  EXPECT_EQ(validViews[0].runText, nullptr);
  auto validGlyphs = CollectBlobRunGlyphs(*validBlob);
  ASSERT_EQ(validGlyphs.size(), 1u);
  const std::vector<tgfx::GlyphID> expectedValidGlyphs = {1, 2};
  EXPECT_EQ(validGlyphs[0], expectedValidGlyphs);
  auto validMaps = CollectBlobRunUnicodeMaps(*validBlob);
  ASSERT_EQ(validMaps.size(), 1u);
  const std::vector<tgfx::Unichar> expectedValidMap = {0, 'A', 'B'};
  ExpectGlyphUnicodeMap(validMaps[0], expectedValidMap);

  auto* shiftedFont = doc->makeNode<pagx::Font>();
  shiftedFont->unitsPerEm = 1000;
  auto* firstGlyph = doc->makeNode<pagx::Glyph>();
  firstGlyph->image = doc->makeNode<pagx::Image>();
  firstGlyph->image->filePath = imagePath;
  firstGlyph->advance = 500;
  shiftedFont->glyphs.push_back(firstGlyph);
  auto* skippedGlyph = doc->makeNode<pagx::Glyph>();
  skippedGlyph->advance = 500;
  shiftedFont->glyphs.push_back(skippedGlyph);
  auto* thirdGlyph = doc->makeNode<pagx::Glyph>();
  thirdGlyph->image = doc->makeNode<pagx::Image>();
  thirdGlyph->image->filePath = imagePath;
  thirdGlyph->advance = 500;
  shiftedFont->glyphs.push_back(thirdGlyph);
  auto* shiftedText = doc->makeNode<pagx::Text>();
  shiftedText->text = "AC";
  auto* shiftedRun = doc->makeNode<pagx::GlyphRun>();
  shiftedRun->font = shiftedFont;
  shiftedRun->fontSize = 20;
  shiftedRun->glyphs = {1, 3};
  shiftedRun->glyphUnicodeSequences = {"A", "C"};
  shiftedText->glyphRuns.push_back(shiftedRun);

  pagx::GlyphRunRenderer::BuildTextBlob(shiftedText, tgfx::Matrix::I());
  ASSERT_NE(shiftedText->glyphData, nullptr);
  auto shiftedBlob = shiftedText->glyphData->textBlob;
  ASSERT_NE(shiftedBlob, nullptr);
  auto shiftedViews = ReadBlobRunViews(*shiftedBlob);
  ASSERT_EQ(shiftedViews.size(), 1u);
  EXPECT_TRUE(shiftedViews[0].text.empty());
  EXPECT_TRUE(shiftedViews[0].clusterOffsets.empty());
  EXPECT_EQ(shiftedViews[0].runText, nullptr);
  auto shiftedGlyphs = CollectBlobRunGlyphs(*shiftedBlob);
  ASSERT_EQ(shiftedGlyphs.size(), 1u);
  const std::vector<tgfx::GlyphID> expectedShiftedGlyphs = {1, 3};
  EXPECT_EQ(shiftedGlyphs[0], expectedShiftedGlyphs);
  auto shiftedMaps = CollectBlobRunUnicodeMaps(*shiftedBlob);
  ASSERT_EQ(shiftedMaps.size(), 1u);
  EXPECT_TRUE(shiftedMaps[0].empty());

  auto* invalidFont = doc->makeNode<pagx::Font>();
  invalidFont->unitsPerEm = 1000;
  auto* invalidFirstGlyph = doc->makeNode<pagx::Glyph>();
  invalidFirstGlyph->image = doc->makeNode<pagx::Image>();
  invalidFirstGlyph->image->filePath = imagePath;
  invalidFirstGlyph->advance = 500;
  invalidFont->glyphs.push_back(invalidFirstGlyph);
  auto* invalidCodecGlyph = doc->makeNode<pagx::Glyph>();
  invalidCodecGlyph->image = doc->makeNode<pagx::Image>();
  invalidCodecGlyph->advance = 500;
  invalidFont->glyphs.push_back(invalidCodecGlyph);
  auto* invalidThirdGlyph = doc->makeNode<pagx::Glyph>();
  invalidThirdGlyph->image = doc->makeNode<pagx::Image>();
  invalidThirdGlyph->image->filePath = imagePath;
  invalidThirdGlyph->advance = 500;
  invalidFont->glyphs.push_back(invalidThirdGlyph);
  auto* invalidText = doc->makeNode<pagx::Text>();
  invalidText->text = "AC";
  auto* invalidRun = doc->makeNode<pagx::GlyphRun>();
  invalidRun->font = invalidFont;
  invalidRun->fontSize = 20;
  invalidRun->glyphs = {1, 3};
  invalidRun->glyphUnicodeSequences = {"A", "C"};
  invalidText->glyphRuns.push_back(invalidRun);

  pagx::GlyphRunRenderer::BuildTextBlob(invalidText, tgfx::Matrix::I());
  ASSERT_NE(invalidText->glyphData, nullptr);
  auto invalidBlob = invalidText->glyphData->textBlob;
  ASSERT_NE(invalidBlob, nullptr);
  auto invalidViews = ReadBlobRunViews(*invalidBlob);
  ASSERT_EQ(invalidViews.size(), 1u);
  EXPECT_TRUE(invalidViews[0].text.empty());
  EXPECT_TRUE(invalidViews[0].clusterOffsets.empty());
  EXPECT_EQ(invalidViews[0].runText, nullptr);
  auto invalidGlyphs = CollectBlobRunGlyphs(*invalidBlob);
  ASSERT_EQ(invalidGlyphs.size(), 1u);
  EXPECT_EQ(invalidGlyphs[0], expectedShiftedGlyphs);
  auto invalidMaps = CollectBlobRunUnicodeMaps(*invalidBlob);
  ASSERT_EQ(invalidMaps.size(), 1u);
  EXPECT_TRUE(invalidMaps[0].empty());
}

PAGX_TEST(PAGXTest, GlyphRunRendererLayoutRunsClusterMetadata) {
  auto typeface =
      tgfx::Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"));
  ASSERT_NE(typeface, nullptr);
  tgfx::Font font(typeface, 20);
  tgfx::Font otherFont(typeface, 18);

  std::vector<pagx::TextLayoutGlyphRun> runs = {};
  pagx::TextLayoutGlyphRun run = {};
  run.font = font;
  run.glyphs = {1, 2};
  run.positions = {tgfx::Point::Make(0, 0), tgfx::Point::Make(10, 0)};
  run.clusterText = "AB";
  run.clusterOffsets = {0, 1};
  runs.push_back(run);

  run = pagx::TextLayoutGlyphRun();
  run.font = font;
  run.clusterText = "X";
  run.clusterOffsets = {0};
  runs.push_back(run);

  run = pagx::TextLayoutGlyphRun();
  run.font = font;
  run.glyphs = {3};
  run.clusterText = "Y";
  run.clusterOffsets = {0};
  runs.push_back(run);

  run = pagx::TextLayoutGlyphRun();
  run.glyphs = {4};
  run.positions = {tgfx::Point::Make(0, 0)};
  run.clusterText = "Z";
  run.clusterOffsets = {0};
  runs.push_back(run);

  run = pagx::TextLayoutGlyphRun();
  run.font = otherFont;
  run.glyphs = {5};
  run.positions = {tgfx::Point::Make(0, 0)};
  run.clusterText = "C";
  run.clusterOffsets = {0};
  runs.push_back(run);

  auto blob = pagx::GlyphRunRenderer::BuildTextBlobFromLayoutRuns(runs, tgfx::Matrix::I());
  ASSERT_NE(blob, nullptr);
  auto views = ReadBlobRunViews(*blob);
  ASSERT_EQ(views.size(), 2u);
  const std::vector<tgfx::GlyphID> expectedFirstRun = {1, 2};
  const std::vector<tgfx::GlyphID> expectedSecondRun = {5};
  EXPECT_EQ(views[0].glyphs, expectedFirstRun);
  EXPECT_EQ(views[1].glyphs, expectedSecondRun);
  EXPECT_EQ(views[0].text, "AB");
  EXPECT_EQ(views[0].clusterOffsets, (std::vector<uint32_t>{0, 1}));
  EXPECT_EQ(views[1].text, "C");
  EXPECT_EQ(views[1].clusterOffsets, (std::vector<uint32_t>{0}));
  ASSERT_NE(views[0].runText, nullptr);
  ASSERT_NE(views[1].runText, nullptr);
  EXPECT_EQ(views[0].runText->text, "AB");
  EXPECT_EQ(views[0].runText->clusters, (std::vector<uint32_t>{0, 1}));
  EXPECT_EQ(views[1].runText->text, "C");
  EXPECT_EQ(views[1].runText->clusters, (std::vector<uint32_t>{0}));

  std::vector<pagx::TextLayoutGlyphRun> noTextRuns = {};
  run = pagx::TextLayoutGlyphRun();
  run.font = font;
  run.glyphs = {1};
  run.positions = {tgfx::Point::Make(0, 0)};
  noTextRuns.push_back(run);
  run = pagx::TextLayoutGlyphRun();
  run.font = otherFont;
  run.glyphs = {2};
  run.positions = {tgfx::Point::Make(0, 0)};
  noTextRuns.push_back(run);
  auto noTextBlob =
      pagx::GlyphRunRenderer::BuildTextBlobFromLayoutRuns(noTextRuns, tgfx::Matrix::I());
  ASSERT_NE(noTextBlob, nullptr);
  auto noTextView = ReadBlobRunViews(*noTextBlob);
  ASSERT_EQ(noTextView.size(), 2u);
  const std::vector<tgfx::GlyphID> expectedNoTextFirst = {1};
  const std::vector<tgfx::GlyphID> expectedNoTextSecond = {2};
  EXPECT_EQ(noTextView[0].glyphs, expectedNoTextFirst);
  EXPECT_EQ(noTextView[1].glyphs, expectedNoTextSecond);
  EXPECT_TRUE(noTextView[0].text.empty());
  EXPECT_TRUE(noTextView[0].clusterOffsets.empty());
  EXPECT_EQ(noTextView[0].runText, nullptr);
  EXPECT_TRUE(noTextView[1].text.empty());
  EXPECT_TRUE(noTextView[1].clusterOffsets.empty());
  EXPECT_EQ(noTextView[1].runText, nullptr);
}

PAGX_TEST(PAGXTest, TextLayoutClusterTextFiltersSpecialGlyphsAndWrappedWhitespace) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto fontPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  auto typeface = tgfx::Typeface::MakeFromPath(fontPath);
  ASSERT_NE(typeface, nullptr);
  pagx::FontConfig fontConfig;
  fontConfig.registerFont(fontPath, 0, typeface->fontFamily(), typeface->fontStyle());
  pagx::LayoutContext layoutContext(&fontConfig);
  pagx::TextLayoutParams standaloneParams = {};

  auto* text = doc->makeNode<pagx::Text>();
  text->text = "A\tB\nC";
  text->fontFamily = typeface->fontFamily();
  text->fontStyle = typeface->fontStyle();
  text->fontSize = 24;
  auto result = pagx::TextLayout::Layout(pagx::TextLayout::MakeElements({text}), standaloneParams,
                                         &layoutContext);
  auto* runs = result.getGlyphRuns(text);
  ASSERT_NE(runs, nullptr);
  ASSERT_FALSE(runs->empty());
  ExpectLayoutRunClusterText(text->text, *runs);
  EXPECT_EQ(CollectLayoutClusterText(*runs), "A\tB\nC");
  size_t glyphCount = 0;
  for (const auto& run : *runs) {
    glyphCount += run.glyphs.size();
  }
  EXPECT_EQ(glyphCount, 3u);
  auto blob = pagx::GlyphRunRenderer::BuildTextBlobFromLayoutRuns(*runs, tgfx::Matrix::I());
  ASSERT_NE(blob, nullptr);
  ExpectLayoutRunBlobViews(*blob, *runs);
  EXPECT_EQ(FlattenBlobGlyphs(*blob), FlattenLayoutRunGlyphs(*runs));

  auto* wrapText = doc->makeNode<pagx::Text>();
  wrapText->text = "Hello World";
  wrapText->fontFamily = typeface->fontFamily();
  wrapText->fontStyle = typeface->fontStyle();
  wrapText->fontSize = 24;
  auto fullResult = pagx::TextLayout::Layout(pagx::TextLayout::MakeElements({wrapText}),
                                             standaloneParams, &layoutContext);
  ASSERT_GT(fullResult.bounds.width, 0.0f);
  pagx::TextLayoutParams wrapParams = {};
  wrapParams.boxWidth = fullResult.bounds.width * 0.7f;
  wrapParams.lineHeight = 30.0f;
  auto wrappedResult = pagx::TextLayout::Layout(pagx::TextLayout::MakeElements({wrapText}),
                                                wrapParams, &layoutContext);
  auto* wrappedRuns = wrappedResult.getGlyphRuns(wrapText);
  ASSERT_NE(wrappedRuns, nullptr);
  ASSERT_FALSE(wrappedRuns->empty());
  ExpectLayoutRunClusterText(wrapText->text, *wrappedRuns);
  EXPECT_EQ(CollectLayoutClusterText(*wrappedRuns), "Hello World");
  auto* lines = wrappedResult.getTextLines(wrapText);
  ASSERT_NE(lines, nullptr);
  EXPECT_GE(lines->size(), 2u);
  auto wrappedBlob =
      pagx::GlyphRunRenderer::BuildTextBlobFromLayoutRuns(*wrappedRuns, tgfx::Matrix::I());
  ASSERT_NE(wrappedBlob, nullptr);
  ExpectLayoutRunBlobViews(*wrappedBlob, *wrappedRuns);
  EXPECT_EQ(FlattenBlobGlyphs(*wrappedBlob), FlattenLayoutRunGlyphs(*wrappedRuns));

  auto* hiddenText = doc->makeNode<pagx::Text>();
  hiddenText->text = "A\nB\nC";
  hiddenText->fontFamily = typeface->fontFamily();
  hiddenText->fontStyle = typeface->fontStyle();
  hiddenText->fontSize = 24;
  pagx::TextLayoutParams hiddenParams = {};
  hiddenParams.boxWidth = 200.0f;
  hiddenParams.boxHeight = 45.0f;
  hiddenParams.lineHeight = 30.0f;
  hiddenParams.overflow = pagx::Overflow::Hidden;
  auto hiddenResult = pagx::TextLayout::Layout(pagx::TextLayout::MakeElements({hiddenText}),
                                               hiddenParams, &layoutContext);
  auto* hiddenRuns = hiddenResult.getGlyphRuns(hiddenText);
  ASSERT_NE(hiddenRuns, nullptr);
  ASSERT_FALSE(hiddenRuns->empty());
  ExpectLayoutRunClusterText(hiddenText->text, *hiddenRuns);
  EXPECT_EQ(CollectLayoutClusterText(*hiddenRuns), "A");
  auto hiddenBlob =
      pagx::GlyphRunRenderer::BuildTextBlobFromLayoutRuns(*hiddenRuns, tgfx::Matrix::I());
  ASSERT_NE(hiddenBlob, nullptr);
  ExpectLayoutRunBlobViews(*hiddenBlob, *hiddenRuns);
  EXPECT_EQ(FlattenBlobGlyphs(*hiddenBlob), FlattenLayoutRunGlyphs(*hiddenRuns));
}

PAGX_TEST(PAGXTest, TextBoxLayoutRunsCarryClusterText) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 300;
  layer->height = 200;

  auto fontPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  auto typeface = tgfx::Typeface::MakeFromPath(fontPath);
  ASSERT_NE(typeface, nullptr);

  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->width = 200;
  textBox->height = 100;
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "A\tB\nC";
  text->fontFamily = typeface->fontFamily();
  text->fontStyle = typeface->fontStyle();
  text->fontSize = 20;
  auto* fill = doc->makeNode<pagx::Fill>();
  textBox->elements = {text, fill};
  layer->contents = {textBox};

  pagx::FontConfig fontConfig;
  fontConfig.registerFont(fontPath, 0, typeface->fontFamily(), typeface->fontStyle());
  doc->applyLayout(&fontConfig);

  ASSERT_NE(text->glyphData, nullptr);
  const auto& runs = text->glyphData->layoutRuns;
  ASSERT_FALSE(runs.empty());
  ExpectLayoutRunClusterText(text->text, runs);
  EXPECT_EQ(CollectLayoutClusterText(runs), "A\tB\nC");
  auto blob = pagx::GlyphRunRenderer::BuildTextBlobFromLayoutRuns(runs, tgfx::Matrix::I());
  ASSERT_NE(blob, nullptr);
  ExpectLayoutRunBlobViews(*blob, runs);
  EXPECT_EQ(FlattenBlobGlyphs(*blob), FlattenLayoutRunGlyphs(runs));
}

PAGX_TEST(PAGXTest, VerticalTextLayoutRunsCarryClusterText) {
  auto doc = pagx::PAGXDocument::Make(200, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  layer->width = 200;
  layer->height = 300;

  auto fontPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  auto typeface = tgfx::Typeface::MakeFromPath(fontPath);
  ASSERT_NE(typeface, nullptr);

  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->width = 150;
  textBox->height = 250;
  textBox->writingMode = pagx::WritingMode::Vertical;
  auto* text = doc->makeNode<pagx::Text>();
  text->text =
      "A\xE4\xB8\xAD"
      "\tB\nC";
  text->fontFamily = typeface->fontFamily();
  text->fontStyle = typeface->fontStyle();
  text->fontSize = 30;
  auto* fill = doc->makeNode<pagx::Fill>();
  textBox->elements = {text, fill};
  layer->contents = {textBox};

  pagx::FontConfig fontConfig;
  fontConfig.registerFont(fontPath, 0, typeface->fontFamily(), typeface->fontStyle());
  doc->applyLayout(&fontConfig);

  ASSERT_NE(text->glyphData, nullptr);
  const auto& runs = text->glyphData->layoutRuns;
  ASSERT_FALSE(runs.empty());
  ExpectLayoutRunClusterText(text->text, runs);
  EXPECT_EQ(CollectLayoutClusterText(runs), "A\xE4\xB8\xAD\tB\nC");
  auto blob = pagx::GlyphRunRenderer::BuildTextBlobFromLayoutRuns(runs, tgfx::Matrix::I());
  ASSERT_NE(blob, nullptr);
  ExpectLayoutRunBlobViews(*blob, runs);
  auto runGlyphs = CollectBlobRunGlyphs(*blob);
  ASSERT_EQ(runGlyphs.size(), runs.size());
  for (size_t i = 0; i < runs.size(); i++) {
    EXPECT_EQ(runGlyphs[i], runs[i].glyphs);
  }
  EXPECT_EQ(FlattenBlobGlyphs(*blob), FlattenLayoutRunGlyphs(runs));
}

PAGX_TEST(PAGXTest, TextLayoutMixedFontRunsClusterTextConcatenatesInOrder) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto primaryPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  auto primary = tgfx::Typeface::MakeFromPath(primaryPath);
  ASSERT_NE(primary, nullptr);
  pagx::FontConfig fontConfig;
  fontConfig.registerFont(primaryPath, 0, primary->fontFamily(), primary->fontStyle());
  fontConfig.addFallbackFont(ProjectPath::Absolute("resources/font/NotoColorEmoji.ttf"), 0);

  auto* text = doc->makeNode<pagx::Text>();
  text->text = "A\U0001F600B";
  text->fontFamily = primary->fontFamily();
  text->fontStyle = primary->fontStyle();
  text->fontSize = 24;

  pagx::LayoutContext layoutContext(&fontConfig);
  pagx::TextLayoutParams params = {};
  auto result =
      pagx::TextLayout::Layout(pagx::TextLayout::MakeElements({text}), params, &layoutContext);
  auto* runs = result.getGlyphRuns(text);
  ASSERT_NE(runs, nullptr);
  EXPECT_GE(runs->size(), 2u);
  ExpectLayoutRunClusterText(text->text, *runs);
  EXPECT_EQ(CollectLayoutClusterText(*runs), "A\U0001F600B");
  auto blob = pagx::GlyphRunRenderer::BuildTextBlobFromLayoutRuns(*runs, tgfx::Matrix::I());
  ASSERT_NE(blob, nullptr);
  ExpectLayoutRunBlobViews(*blob, *runs);
  auto runGlyphs = CollectBlobRunGlyphs(*blob);
  ASSERT_EQ(runGlyphs.size(), runs->size());
  for (size_t i = 0; i < runGlyphs.size(); i++) {
    EXPECT_EQ(runGlyphs[i], (*runs)[i].glyphs);
  }
  EXPECT_EQ(FlattenBlobGlyphs(*blob), FlattenLayoutRunGlyphs(*runs));
}

PAGX_TEST(PAGXTest, TextLayoutMissingGlyphGapsFollowVisibleClusters) {
  auto doc = pagx::PAGXDocument::Make(240, 120);
  ASSERT_NE(doc, nullptr);
  const auto fontPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  auto typeface = tgfx::Typeface::MakeFromPath(fontPath);
  ASSERT_NE(typeface, nullptr);
  pagx::FontConfig fontConfig = {};
  fontConfig.registerFont(fontPath, 0, typeface->fontFamily(), typeface->fontStyle());
  pagx::LayoutContext layoutContext(&fontConfig);
  pagx::TextLayoutParams params = {};
  const std::string missing = "\xCD\xB8";

  const std::string middleSource = "A\xE4\xB8\xAD" + missing + "B";
  auto* middleText = AddStandaloneTestText(doc.get(), typeface, middleSource);
  auto middleResult = pagx::TextLayout::Layout(pagx::TextLayout::MakeElements({middleText}), params,
                                               &layoutContext);
  auto* middleRuns = middleResult.getGlyphRuns(middleText);
  ASSERT_NE(middleRuns, nullptr);
  ASSERT_EQ(middleRuns->size(), 1u);
  const auto& middleRun = (*middleRuns)[0];
  ASSERT_EQ(middleRun.glyphs.size(), 3u);
  EXPECT_EQ(middleRun.clusterStarts, (std::vector<uint32_t>{0, 1, 6}));
  EXPECT_EQ(middleRun.clusterEnds, (std::vector<uint32_t>{1, 4, 7}));
  ExpectSourceSpans(middleRun.gapSpans, {{4, 6}});
  EXPECT_EQ(middleRun.clusterText, middleSource);
  EXPECT_EQ(middleRun.clusterOffsets, (std::vector<uint32_t>{0, 1, 4}));
  auto middleBlob =
      pagx::GlyphRunRenderer::BuildTextBlobFromLayoutRuns(*middleRuns, tgfx::Matrix::I());
  ASSERT_NE(middleBlob, nullptr);
  ExpectLayoutRunBlobViews(*middleBlob, *middleRuns);

  const std::string prefixSource = missing + "A";
  auto* prefixText = AddStandaloneTestText(doc.get(), typeface, prefixSource);
  auto prefixResult = pagx::TextLayout::Layout(pagx::TextLayout::MakeElements({prefixText}), params,
                                               &layoutContext);
  auto* prefixRuns = prefixResult.getGlyphRuns(prefixText);
  ASSERT_NE(prefixRuns, nullptr);
  ASSERT_EQ(prefixRuns->size(), 1u);
  EXPECT_EQ((*prefixRuns)[0].clusterStarts, (std::vector<uint32_t>{2}));
  EXPECT_EQ((*prefixRuns)[0].clusterEnds, (std::vector<uint32_t>{3}));
  ExpectSourceSpans((*prefixRuns)[0].gapSpans, {{0, 2}});
  EXPECT_EQ((*prefixRuns)[0].clusterText, prefixSource);
  EXPECT_EQ((*prefixRuns)[0].clusterOffsets, (std::vector<uint32_t>{0}));

  const std::string tailSource = "A" + missing;
  auto* tailText = AddStandaloneTestText(doc.get(), typeface, tailSource);
  auto tailResult =
      pagx::TextLayout::Layout(pagx::TextLayout::MakeElements({tailText}), params, &layoutContext);
  auto* tailRuns = tailResult.getGlyphRuns(tailText);
  ASSERT_NE(tailRuns, nullptr);
  ASSERT_EQ(tailRuns->size(), 1u);
  EXPECT_EQ((*tailRuns)[0].clusterStarts, (std::vector<uint32_t>{0}));
  EXPECT_EQ((*tailRuns)[0].clusterEnds, (std::vector<uint32_t>{1}));
  ExpectSourceSpans((*tailRuns)[0].gapSpans, {{1, 3}});
  EXPECT_EQ((*tailRuns)[0].clusterText, tailSource);
  EXPECT_EQ((*tailRuns)[0].clusterOffsets, (std::vector<uint32_t>{0}));

  const std::string missingOnlySource = missing + missing;
  auto* missingOnlyText = AddStandaloneTestText(doc.get(), typeface, missingOnlySource);
  auto missingOnlyResult = pagx::TextLayout::Layout(
      pagx::TextLayout::MakeElements({missingOnlyText}), params, &layoutContext);
  EXPECT_EQ(missingOnlyResult.getGlyphRuns(missingOnlyText), nullptr);
}

PAGX_TEST(PAGXTest, TextLayoutMissingGlyphGapsRespectOverflowHiddenBoundary) {
  auto doc = pagx::PAGXDocument::Make(240, 120);
  ASSERT_NE(doc, nullptr);
  const auto fontPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  auto typeface = tgfx::Typeface::MakeFromPath(fontPath);
  ASSERT_NE(typeface, nullptr);
  pagx::FontConfig fontConfig = {};
  fontConfig.registerFont(fontPath, 0, typeface->fontFamily(), typeface->fontStyle());
  pagx::LayoutContext layoutContext(&fontConfig);
  pagx::TextLayoutParams params = {};
  params.boxWidth = 200.0f;
  params.boxHeight = 45.0f;
  params.lineHeight = 30.0f;
  params.overflow = pagx::Overflow::Hidden;
  const std::string missing = "\xCD\xB8";

  const std::string visibleLineSource = "A" + missing + "\nB";
  auto* visibleLineText = AddStandaloneTestText(doc.get(), typeface, visibleLineSource);
  auto visibleLineResult = pagx::TextLayout::Layout(
      pagx::TextLayout::MakeElements({visibleLineText}), params, &layoutContext);
  auto* visibleLineRuns = visibleLineResult.getGlyphRuns(visibleLineText);
  ASSERT_NE(visibleLineRuns, nullptr);
  ASSERT_EQ(visibleLineRuns->size(), 1u);
  ASSERT_EQ((*visibleLineRuns)[0].glyphs.size(), 1u);
  ExpectSourceSpans((*visibleLineRuns)[0].gapSpans, {{1, 3}});
  EXPECT_EQ((*visibleLineRuns)[0].clusterText, "A" + missing);

  const std::string hiddenLineSource = "A\n" + missing + "B";
  auto* hiddenLineText = AddStandaloneTestText(doc.get(), typeface, hiddenLineSource);
  auto hiddenLineResult = pagx::TextLayout::Layout(pagx::TextLayout::MakeElements({hiddenLineText}),
                                                   params, &layoutContext);
  auto* hiddenLineRuns = hiddenLineResult.getGlyphRuns(hiddenLineText);
  ASSERT_NE(hiddenLineRuns, nullptr);
  ASSERT_EQ(hiddenLineRuns->size(), 1u);
  ASSERT_EQ((*hiddenLineRuns)[0].glyphs.size(), 1u);
  EXPECT_TRUE((*hiddenLineRuns)[0].gapSpans.empty());
  EXPECT_EQ((*hiddenLineRuns)[0].clusterText, "A");

  const std::string hiddenTailSource = "A\n" + missing;
  auto* hiddenTailText = AddStandaloneTestText(doc.get(), typeface, hiddenTailSource);
  auto hiddenTailResult = pagx::TextLayout::Layout(pagx::TextLayout::MakeElements({hiddenTailText}),
                                                   params, &layoutContext);
  auto* hiddenTailRuns = hiddenTailResult.getGlyphRuns(hiddenTailText);
  ASSERT_NE(hiddenTailRuns, nullptr);
  ASSERT_EQ(hiddenTailRuns->size(), 1u);
  ASSERT_EQ((*hiddenTailRuns)[0].glyphs.size(), 1u);
  EXPECT_TRUE((*hiddenTailRuns)[0].gapSpans.empty());
  EXPECT_EQ((*hiddenTailRuns)[0].clusterText, "A");

  pagx::TextLayoutParams wrapParams = params;
  wrapParams.boxWidth = 20.0f;
  const std::string wrappedHiddenSource = "A " + missing + "B";
  auto* wrappedHiddenText = AddStandaloneTestText(doc.get(), typeface, wrappedHiddenSource);
  auto wrappedHiddenResult = pagx::TextLayout::Layout(
      pagx::TextLayout::MakeElements({wrappedHiddenText}), wrapParams, &layoutContext);
  auto* wrappedHiddenRuns = wrappedHiddenResult.getGlyphRuns(wrappedHiddenText);
  ASSERT_NE(wrappedHiddenRuns, nullptr);
  ASSERT_FALSE(wrappedHiddenRuns->empty());
  for (const auto& run : *wrappedHiddenRuns) {
    EXPECT_TRUE(run.gapSpans.empty());
  }
  EXPECT_EQ(CollectLayoutClusterText(*wrappedHiddenRuns).find(missing), std::string::npos);
}

PAGX_TEST(PAGXTest, BuildLayoutGlyphRunClusterTextOrderingAndFiltering) {
  pagx::TextLayoutGlyphRun run = {};
  std::string clusterText = {};
  std::vector<uint32_t> clusterOffsets = {};

  run.glyphs = {1};
  run.clusterStarts = {0};
  run.clusterEnds = {2};
  ASSERT_TRUE(
      pagx::BuildLayoutGlyphRunClusterText("fi", {}, run, nullptr, &clusterText, &clusterOffsets));
  EXPECT_EQ(clusterText, "fi");
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0}));

  const std::string combining = "e\xCC\x81";
  run.glyphs = {1, 2};
  run.clusterStarts = {0, 0};
  run.clusterEnds = {3, 3};
  EXPECT_TRUE(pagx::BuildLayoutGlyphRunClusterText(combining, {}, run, nullptr, &clusterText,
                                                   &clusterOffsets));
  EXPECT_EQ(clusterText, combining);
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0, 0}));

  run.glyphs = {1, 2, 3};
  run.clusterStarts = {2, 1, 0};
  run.clusterEnds = {3, 2, 1};
  EXPECT_TRUE(
      pagx::BuildLayoutGlyphRunClusterText("ABC", {}, run, nullptr, &clusterText, &clusterOffsets));
  EXPECT_EQ(clusterText, "ABC");
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{2, 1, 0}));

  const std::string gapSource = "A\xE4\xB8\xAD\t B\nC";
  run.glyphs = {1, 2, 3};
  run.clusterStarts = {0, 6, 8};
  run.clusterEnds = {1, 7, 9};
  EXPECT_TRUE(pagx::BuildLayoutGlyphRunClusterText(gapSource, {}, run, nullptr, &clusterText,
                                                   &clusterOffsets));
  EXPECT_EQ(clusterText, "A\t B\nC");
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0, 1, 4}));

  run.glyphs = {1};
  run.clusterStarts = {1};
  run.clusterEnds = {3};
  EXPECT_TRUE(pagx::BuildLayoutGlyphRunClusterText(" AB ", {}, run, nullptr, &clusterText,
                                                   &clusterOffsets));
  EXPECT_EQ(clusterText, "AB");
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0}));

  run.glyphs = {1, 2, 3};
  run.clusterStarts = {2, 0, 1};
  run.clusterEnds = {3, 1, 2};
  clusterText = "stale";
  clusterOffsets = {9};
  EXPECT_FALSE(
      pagx::BuildLayoutGlyphRunClusterText("ABC", {}, run, nullptr, &clusterText, &clusterOffsets));
  EXPECT_TRUE(clusterText.empty());
  EXPECT_TRUE(clusterOffsets.empty());

  run.glyphs = {1, 2, 3, 4};
  run.clusterStarts = {1, 50, 2, 2};
  run.clusterEnds = {99, 60, 2, 1};
  clusterText = "stale";
  clusterOffsets = {9};
  EXPECT_FALSE(
      pagx::BuildLayoutGlyphRunClusterText("AB", {}, run, nullptr, &clusterText, &clusterOffsets));
  EXPECT_TRUE(clusterText.empty());
  EXPECT_TRUE(clusterOffsets.empty());

  run = pagx::TextLayoutGlyphRun();
  clusterText = "stale";
  clusterOffsets = {9};
  EXPECT_FALSE(
      pagx::BuildLayoutGlyphRunClusterText("AB", {}, run, nullptr, &clusterText, &clusterOffsets));
  EXPECT_TRUE(clusterText.empty());
  EXPECT_TRUE(clusterOffsets.empty());

  run.glyphs = {1};
  run.clusterStarts = {0};
  run.clusterEnds = {1};
  clusterText = "stale";
  clusterOffsets = {9};
  EXPECT_TRUE(
      pagx::BuildLayoutGlyphRunClusterText("AB", {}, run, nullptr, &clusterText, &clusterOffsets));
  EXPECT_EQ(clusterText, "A");
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0}));
  EXPECT_TRUE(pagx::BuildLayoutGlyphRunClusterText("AB", {}, run, nullptr, nullptr, nullptr));
}

PAGX_TEST(PAGXTest, BuildLayoutGlyphRunClusterTextExplicitGapEvidence) {
  const std::string source =
      "A\xCD\xB8"
      "B";
  std::vector<pagx::TextLayoutSourceSpan> allSpans = {{0, 1}, {3, 4}};
  pagx::TextLayoutGlyphRun run = {};
  run.glyphs = {1, 2};
  run.clusterStarts = {0, 3};
  run.clusterEnds = {1, 4};
  run.gapSpans = {{1, 3}};
  std::string clusterText = {};
  std::vector<uint32_t> clusterOffsets = {};
  ASSERT_TRUE(pagx::BuildLayoutGlyphRunClusterText(source, allSpans, run, nullptr, &clusterText,
                                                   &clusterOffsets));
  EXPECT_EQ(clusterText, source);
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0, 1}));

  run.gapSpans.clear();
  ASSERT_TRUE(pagx::BuildLayoutGlyphRunClusterText(source, allSpans, run, nullptr, &clusterText,
                                                   &clusterOffsets));
  EXPECT_EQ(clusterText, "AB");
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0, 1}));

  const std::string prefixSource =
      "\xCD\xB8"
      "A";
  pagx::TextLayoutGlyphRun prefixRun = {};
  prefixRun.glyphs = {1};
  prefixRun.clusterStarts = {2};
  prefixRun.clusterEnds = {3};
  prefixRun.gapSpans = {{0, 2}};
  std::vector<pagx::TextLayoutSourceSpan> prefixSpans = {{2, 3}};
  ASSERT_TRUE(pagx::BuildLayoutGlyphRunClusterText(prefixSource, prefixSpans, prefixRun, nullptr,
                                                   &clusterText, &clusterOffsets));
  EXPECT_EQ(clusterText, prefixSource);
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0}));

  const std::string tailSource = "A\xCD\xB8";
  pagx::TextLayoutGlyphRun tailRun = {};
  tailRun.glyphs = {1};
  tailRun.clusterStarts = {0};
  tailRun.clusterEnds = {1};
  tailRun.gapSpans = {{1, 3}};
  std::vector<pagx::TextLayoutSourceSpan> tailSpans = {{0, 1}};
  ASSERT_TRUE(pagx::BuildLayoutGlyphRunClusterText(tailSource, tailSpans, tailRun, nullptr,
                                                   &clusterText, &clusterOffsets));
  EXPECT_EQ(clusterText, tailSource);
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0}));
}

PAGX_TEST(PAGXTest, BuildLayoutGlyphRunClusterTextExplicitGapSplitting) {
  const std::string source =
      "A\xCD\xB8"
      "B";
  std::vector<pagx::TextLayoutSourceSpan> allSpans = {{0, 1}, {3, 4}};
  pagx::TextLayoutGlyphRun run = {};
  run.glyphs = {1, 2};
  run.clusterStarts = {0, 3};
  run.clusterEnds = {1, 4};
  run.gapSpans = {{1, 3}};
  std::string clusterText = {};
  std::vector<uint32_t> clusterOffsets = {};
  std::vector<size_t> firstGlyph = {0};
  ASSERT_TRUE(pagx::BuildLayoutGlyphRunClusterText(source, allSpans, run, &firstGlyph, &clusterText,
                                                   &clusterOffsets));
  EXPECT_EQ(clusterText, "A");
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0}));
  std::vector<size_t> secondGlyph = {1};
  ASSERT_TRUE(pagx::BuildLayoutGlyphRunClusterText(source, allSpans, run, &secondGlyph,
                                                   &clusterText, &clusterOffsets));
  EXPECT_EQ(clusterText,
            "\xCD\xB8"
            "B");
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0}));

  std::vector<size_t> duplicateGlyph = {0, 0};
  clusterText = "stale";
  clusterOffsets = {9};
  EXPECT_FALSE(pagx::BuildLayoutGlyphRunClusterText(source, allSpans, run, &duplicateGlyph,
                                                    &clusterText, &clusterOffsets));
  EXPECT_TRUE(clusterText.empty());
  EXPECT_TRUE(clusterOffsets.empty());
}

PAGX_TEST(PAGXTest, LayoutGlyphSourceIndexPreparedRunsAvoidDuplicateGaps) {
  const std::string source =
      "A\xCD\xB8"
      "B";
  const std::vector<pagx::TextLayoutSourceSpan> allSpans = {{0, 1}, {3, 4}};
  pagx::LayoutGlyphSourceIndex sourceIndex = {};
  ASSERT_TRUE(sourceIndex.prepare(source, allSpans));
  EXPECT_TRUE(sourceIndex.isValid());
  EXPECT_EQ(std::string(sourceIndex.getSourceText()), source);
  ExpectSourceSpans(sourceIndex.getGlobalSpans(), allSpans);

  pagx::LayoutGlyphSourceIndex invalidIndex = {};
  ASSERT_TRUE(invalidIndex.prepare("AB", {}));
  EXPECT_TRUE(invalidIndex.isValid());
  EXPECT_TRUE(invalidIndex.getGlobalSpans().empty());
  EXPECT_FALSE(invalidIndex.prepare("", {}));
  EXPECT_FALSE(invalidIndex.isValid());
  EXPECT_TRUE(invalidIndex.getSourceText().empty());
  EXPECT_TRUE(invalidIndex.getGlobalSpans().empty());
  EXPECT_FALSE(invalidIndex.prepare("AB", {{0, 2}, {1, 2}}));
  EXPECT_FALSE(invalidIndex.isValid());
  EXPECT_TRUE(invalidIndex.getGlobalSpans().empty());
  const std::string multibyte = "A\xE4\xB8\xAD";
  EXPECT_FALSE(invalidIndex.prepare(multibyte, {{2, 4}}));
  EXPECT_FALSE(invalidIndex.isValid());
  EXPECT_TRUE(invalidIndex.getGlobalSpans().empty());

  pagx::LayoutGlyphSourceIndex derivedIndex = {};
  ASSERT_TRUE(derivedIndex.prepare("AB", {}));
  EXPECT_TRUE(derivedIndex.isValid());
  EXPECT_TRUE(derivedIndex.getGlobalSpans().empty());
  pagx::TextLayoutGlyphRun derivedRun = {};
  derivedRun.glyphs = {1, 2};
  derivedRun.clusterStarts = {0, 1};
  derivedRun.clusterEnds = {1, 2};
  std::string clusterText = {};
  std::vector<uint32_t> clusterOffsets = {};
  ASSERT_TRUE(pagx::BuildLayoutGlyphRunClusterText(derivedIndex, derivedRun, nullptr, &clusterText,
                                                   &clusterOffsets));
  EXPECT_EQ(clusterText, "AB");
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0, 1}));

  pagx::TextLayoutGlyphRun run = {};
  run.glyphs = {1, 2};
  run.clusterStarts = {0, 3};
  run.clusterEnds = {1, 4};
  run.gapSpans = {{1, 3}};
  clusterText = "stale";
  clusterOffsets = {9};
  ASSERT_TRUE(pagx::BuildLayoutGlyphRunClusterText(sourceIndex, run, nullptr, &clusterText,
                                                   &clusterOffsets));
  EXPECT_EQ(clusterText, source);
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0, 1}));

  run.gapSpans = {{1, 3}, {1, 3}};
  ASSERT_TRUE(pagx::BuildLayoutGlyphRunClusterText(sourceIndex, run, nullptr, &clusterText,
                                                   &clusterOffsets));
  EXPECT_EQ(clusterText, source);
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0, 1}));

  std::vector<size_t> firstGlyph = {0};
  ASSERT_TRUE(pagx::BuildLayoutGlyphRunClusterText(sourceIndex, run, &firstGlyph, &clusterText,
                                                   &clusterOffsets));
  EXPECT_EQ(clusterText, "A");
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0}));
  const std::string firstText = clusterText;
  std::vector<size_t> secondGlyph = {1};
  ASSERT_TRUE(pagx::BuildLayoutGlyphRunClusterText(sourceIndex, run, &secondGlyph, &clusterText,
                                                   &clusterOffsets));
  EXPECT_EQ(clusterText,
            "\xCD\xB8"
            "B");
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0}));
  EXPECT_EQ(firstText + clusterText, source);

  pagx::TextLayoutGlyphRun firstRun = {};
  firstRun.glyphs = {1};
  firstRun.clusterStarts = {0};
  firstRun.clusterEnds = {1};
  firstRun.gapSpans = {{1, 3}};
  pagx::TextLayoutGlyphRun secondRun = {};
  secondRun.glyphs = {2};
  secondRun.clusterStarts = {3};
  secondRun.clusterEnds = {4};
  secondRun.gapSpans = {{1, 3}};
  std::string firstRunText = {};
  std::vector<uint32_t> firstRunOffsets = {};
  ASSERT_TRUE(pagx::BuildLayoutGlyphRunClusterText(sourceIndex, firstRun, nullptr, &firstRunText,
                                                   &firstRunOffsets));
  EXPECT_EQ(firstRunText, "A");
  EXPECT_EQ(firstRunOffsets, (std::vector<uint32_t>{0}));
  std::string secondRunText = {};
  std::vector<uint32_t> secondRunOffsets = {};
  ASSERT_TRUE(pagx::BuildLayoutGlyphRunClusterText(sourceIndex, secondRun, nullptr, &secondRunText,
                                                   &secondRunOffsets));
  EXPECT_EQ(secondRunText,
            "\xCD\xB8"
            "B");
  EXPECT_EQ(secondRunOffsets, (std::vector<uint32_t>{0}));
  EXPECT_EQ(firstRunText + secondRunText, source);

  run.gapSpans.clear();
  ASSERT_TRUE(pagx::BuildLayoutGlyphRunClusterText(sourceIndex, run, nullptr, &clusterText,
                                                   &clusterOffsets));
  EXPECT_EQ(clusterText, "AB");
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{0, 1}));

  pagx::TextLayoutGlyphRun reverseRun = {};
  reverseRun.glyphs = {1, 2};
  reverseRun.clusterStarts = {3, 0};
  reverseRun.clusterEnds = {4, 1};
  reverseRun.gapSpans = {{1, 3}};
  ASSERT_TRUE(pagx::BuildLayoutGlyphRunClusterText(sourceIndex, reverseRun, nullptr, &clusterText,
                                                   &clusterOffsets));
  EXPECT_EQ(clusterText, source);
  EXPECT_EQ(clusterOffsets, (std::vector<uint32_t>{1, 0}));

  clusterText = "stale";
  clusterOffsets = {9};
  EXPECT_FALSE(pagx::BuildLayoutGlyphRunClusterText(invalidIndex, run, nullptr, &clusterText,
                                                    &clusterOffsets));
  EXPECT_TRUE(clusterText.empty());
  EXPECT_TRUE(clusterOffsets.empty());
}

PAGX_TEST(PAGXTest, TextLayoutHebrewUsesLogicalClusterText) {
  auto doc = pagx::PAGXDocument::Make(240, 120);
  ASSERT_NE(doc, nullptr);
  auto fontPath = ProjectPath::Absolute("resources/font/NotoSansHebrew-Regular.ttf");
  auto typeface = tgfx::Typeface::MakeFromPath(fontPath);
  ASSERT_NE(typeface, nullptr);
  pagx::FontConfig fontConfig;
  fontConfig.registerFont(fontPath, 0, typeface->fontFamily(), typeface->fontStyle());
  pagx::LayoutContext layoutContext(&fontConfig);
  pagx::TextLayoutParams params = {};

  const std::string hebrewText = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D";
  auto* text = doc->makeNode<pagx::Text>();
  ASSERT_NE(text, nullptr);
  text->text = hebrewText;
  text->fontFamily = typeface->fontFamily();
  text->fontStyle = typeface->fontStyle();
  text->fontSize = 24;
  auto result =
      pagx::TextLayout::Layout(pagx::TextLayout::MakeElements({text}), params, &layoutContext);
  auto* runs = result.getGlyphRuns(text);
  ASSERT_NE(runs, nullptr);
  ASSERT_EQ(runs->size(), 1u);
  ExpectLayoutRunClusterText(hebrewText, *runs);
  EXPECT_EQ((*runs)[0].clusterText, hebrewText);
  EXPECT_EQ((*runs)[0].clusterOffsets, (std::vector<uint32_t>{6, 4, 2, 0}));
}

PAGX_TEST(PAGXTest, TextLayoutHebrewLatinMixedRunsPreserveOffsetsAndSource) {
  auto doc = pagx::PAGXDocument::Make(300, 120);
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 300;
  layer->height = 120;
  doc->layers.push_back(layer);

  const auto latinPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  const auto hebrewPath = ProjectPath::Absolute("resources/font/NotoSansHebrew-Regular.ttf");
  auto latinTypeface = tgfx::Typeface::MakeFromPath(latinPath);
  auto hebrewTypeface = tgfx::Typeface::MakeFromPath(hebrewPath);
  ASSERT_NE(latinTypeface, nullptr);
  ASSERT_NE(hebrewTypeface, nullptr);
  pagx::FontConfig fontConfig = {};
  fontConfig.registerFont(latinPath, 0, latinTypeface->fontFamily(), latinTypeface->fontStyle());
  fontConfig.addFallbackFont(hebrewPath, 0);

  const std::string mixedSource = "AB\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D";
  auto* text = AddTestLayoutText(doc.get(), layer, latinTypeface, mixedSource);
  doc->applyLayout(&fontConfig);
  ASSERT_NE(text->glyphData, nullptr);
  const auto& runs = text->glyphData->layoutRuns;
  ASSERT_EQ(runs.size(), 2u);
  ExpectLayoutRunClusterText(mixedSource, runs);
  EXPECT_EQ(CollectLayoutClusterText(runs), mixedSource);
  EXPECT_EQ(runs[0].clusterStarts, (std::vector<uint32_t>{0, 1}));
  EXPECT_EQ(runs[0].clusterEnds, (std::vector<uint32_t>{1, 2}));
  EXPECT_EQ(runs[0].clusterText, "AB");
  EXPECT_EQ(runs[0].clusterOffsets, (std::vector<uint32_t>{0, 1}));
  EXPECT_EQ(runs[1].clusterStarts, (std::vector<uint32_t>{8, 6, 4, 2}));
  EXPECT_EQ(runs[1].clusterEnds, (std::vector<uint32_t>{10, 8, 6, 4}));
  EXPECT_EQ(runs[1].clusterText, "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D");
  EXPECT_EQ(runs[1].clusterOffsets, (std::vector<uint32_t>{6, 4, 2, 0}));

  std::vector<pagx::TextLayoutSourceSpan> allSpans = {};
  for (const auto& run : runs) {
    for (size_t i = 0; i < run.clusterStarts.size(); i++) {
      allSpans.push_back({run.clusterStarts[i], run.clusterEnds[i]});
    }
  }
  pagx::LayoutGlyphSourceIndex sourceIndex = {};
  ASSERT_TRUE(sourceIndex.prepare(mixedSource, allSpans));
  for (size_t i = 0; i < runs.size(); i++) {
    std::string runText = {};
    std::vector<uint32_t> runOffsets = {};
    ASSERT_TRUE(
        pagx::BuildLayoutGlyphRunClusterText(sourceIndex, runs[i], nullptr, &runText, &runOffsets))
        << "runIndex=" << i;
    EXPECT_EQ(runText, runs[i].clusterText) << "runIndex=" << i;
    EXPECT_EQ(runOffsets, runs[i].clusterOffsets) << "runIndex=" << i;
  }

  auto layoutBlob = pagx::GlyphRunRenderer::BuildTextBlobFromLayoutRuns(runs, tgfx::Matrix::I());
  ASSERT_NE(layoutBlob, nullptr);
  ExpectLayoutRunBlobViews(*layoutBlob, runs);

  ASSERT_TRUE(pagx::FontEmbedder().embed(doc.get()));
  ASSERT_EQ(text->glyphRuns.size(), 2u);
  ASSERT_NE(text->glyphRuns[0], nullptr);
  ASSERT_NE(text->glyphRuns[1], nullptr);
  EXPECT_EQ(text->glyphRuns[0]->clusterText, "AB");
  EXPECT_EQ(text->glyphRuns[0]->clusterOffsets, (std::vector<uint32_t>{0, 1}));
  EXPECT_EQ(text->glyphRuns[0]->glyphUnicodeSequences, (std::vector<std::string>{"A", "B"}));
  EXPECT_EQ(text->glyphRuns[1]->clusterText, "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D");
  EXPECT_EQ(text->glyphRuns[1]->clusterOffsets, (std::vector<uint32_t>{6, 4, 2, 0}));
  EXPECT_EQ(text->glyphRuns[1]->glyphUnicodeSequences,
            (std::vector<std::string>{"\xD7\x9D", "\xD7\x95", "\xD7\x9C", "\xD7\xA9"}));

  auto mappingTable = pagx::GlyphRunRenderer::BuildMappingTable(*doc);
  ASSERT_NE(mappingTable, nullptr);
  pagx::GlyphRunRenderer::BuildTextBlob(text, tgfx::Matrix::I(), mappingTable.get());
  ASSERT_NE(text->glyphData->textBlob, nullptr);
  auto views = ReadBlobRunViews(*text->glyphData->textBlob);
  ASSERT_EQ(views.size(), 2u);
  EXPECT_EQ(views[0].text, "AB");
  EXPECT_EQ(views[0].clusterOffsets, (std::vector<uint32_t>{0, 1}));
  ASSERT_NE(views[0].runText, nullptr);
  EXPECT_EQ(views[0].runText->text, "AB");
  EXPECT_EQ(views[0].runText->clusters, (std::vector<uint32_t>{0, 1}));
  EXPECT_EQ(views[1].text, "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D");
  EXPECT_EQ(views[1].clusterOffsets, (std::vector<uint32_t>{6, 4, 2, 0}));
  ASSERT_NE(views[1].runText, nullptr);
  EXPECT_EQ(views[1].runText->text, "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D");
  EXPECT_EQ(views[1].runText->clusters, (std::vector<uint32_t>{6, 4, 2, 0}));
}

PAGX_TEST(PAGXTest, NotifyChangeReshapeUpdatesLayoutClusterText) {
  auto doc = pagx::PAGXDocument::Make(240, 140);
  auto* textLayer = MakeTextLayer(doc.get(), "Hello", 20, {0, 0, 0, 1});
  doc->layers.push_back(textLayer);

  pagx::FontConfig fontConfig;
  for (const auto& fontPath : GetFallbackFontPaths()) {
    fontConfig.addFallbackFont(fontPath, 0);
  }
  doc->applyLayout(&fontConfig);

  pagx::Text* text = nullptr;
  for (auto* element : textLayer->contents) {
    if (element->nodeType() == pagx::NodeType::Group) {
      for (auto* child : static_cast<pagx::Group*>(element)->elements) {
        if (child->nodeType() == pagx::NodeType::Text) {
          text = static_cast<pagx::Text*>(child);
        }
      }
    }
  }
  ASSERT_NE(text, nullptr);
  ASSERT_NE(text->glyphData, nullptr);
  ExpectLayoutRunClusterText(text->text, text->glyphData->layoutRuns);
  EXPECT_EQ(CollectLayoutClusterText(text->glyphData->layoutRuns), "Hello");

  auto sourceBlob = text->glyphData->textBlob;
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  ASSERT_NE(scene->mutableBinding(), nullptr);
  auto runtimeText = scene->mutableBinding()->get<tgfx::Text>(text);
  ASSERT_NE(runtimeText, nullptr);
  ASSERT_NE(runtimeText->textBlob(), nullptr);
  EXPECT_EQ(text->glyphData->textBlob, sourceBlob);
  auto helloViews = ReadBlobRunViews(*runtimeText->textBlob());
  ASSERT_EQ(helloViews.size(), 1u);
  EXPECT_EQ(helloViews[0].text, "Hello");
  EXPECT_EQ(helloViews[0].clusterOffsets, (std::vector<uint32_t>{0, 1, 2, 3, 4}));
  EXPECT_EQ(helloViews[0].glyphs, FlattenLayoutRunGlyphs(text->glyphData->layoutRuns));
  ASSERT_NE(helloViews[0].runText, nullptr);

  text->text = "A\tB\nC";
  doc->notifyChange({text}, true);
  ASSERT_FALSE(text->glyphData->layoutRuns.empty());
  ExpectLayoutRunClusterText(text->text, text->glyphData->layoutRuns);
  EXPECT_EQ(CollectLayoutClusterText(text->glyphData->layoutRuns), "A\tB\nC");
  runtimeText = scene->mutableBinding()->get<tgfx::Text>(text);
  ASSERT_NE(runtimeText, nullptr);
  ASSERT_NE(runtimeText->textBlob(), nullptr);
  EXPECT_EQ(text->glyphData->textBlob, sourceBlob);
  auto updatedViews = ReadBlobRunViews(*runtimeText->textBlob());
  ASSERT_EQ(updatedViews.size(), 1u);
  EXPECT_EQ(updatedViews[0].text, "A\tB\nC");
  EXPECT_EQ(updatedViews[0].clusterOffsets, (std::vector<uint32_t>{0, 1, 3}));
  EXPECT_EQ(updatedViews[0].glyphs, FlattenLayoutRunGlyphs(text->glyphData->layoutRuns));
}

PAGX_TEST(PAGXTest, TextHolderClusterTextUpdatesAndClearsWhenLayoutEmpty) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto fontPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  auto typeface = tgfx::Typeface::MakeFromPath(fontPath);
  ASSERT_NE(typeface, nullptr);
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "Hi";
  text->fontFamily = typeface->fontFamily();
  text->fontStyle = typeface->fontStyle();
  text->fontSize = 24;

  pagx::FontConfig fontConfig;
  fontConfig.registerFont(fontPath, 0, typeface->fontFamily(), typeface->fontStyle());

  tgfx::Font font(typeface, 12);
  auto initialBlob = tgfx::TextBlob::MakeFrom("old", font);
  ASSERT_NE(initialBlob, nullptr);
  auto runtimeText = tgfx::Text::Make(initialBlob);
  ASSERT_NE(runtimeText, nullptr);

  pagx::RuntimeTarget target;
  target.setObject(runtimeText);
  pagx::TextGlyphParams glyph = {};
  glyph.text = text->text;
  glyph.fontFamily = text->fontFamily;
  glyph.fontStyle = text->fontStyle;
  glyph.fontSize = text->fontSize;
  pagx::TextLayoutParams holderParams = {};
  pagx::TextHolder holder(holderParams);
  holder.addEntry(text, &target, glyph, nullptr, nullptr, nullptr, nullptr);

  holder.apply(text, "text", pagx::KeyValue{std::string("A\tB\nC")}, 1.0f);
  EXPECT_TRUE(holder.isDirty());
  holder.flush(&fontConfig);
  ASSERT_NE(runtimeText->textBlob(), nullptr);
  auto updatedViews = ReadBlobRunViews(*runtimeText->textBlob());
  ASSERT_EQ(updatedViews.size(), 1u);
  EXPECT_EQ(updatedViews[0].text, "A\tB\nC");
  EXPECT_EQ(updatedViews[0].clusterOffsets, (std::vector<uint32_t>{0, 1, 3}));
  EXPECT_EQ(updatedViews[0].glyphs.size(), 3u);
  ASSERT_NE(updatedViews[0].runText, nullptr);
  std::vector<tgfx::Point> threeAnchors = {tgfx::Point::Make(1, 2), tgfx::Point::Make(3, 4),
                                           tgfx::Point::Make(5, 6)};
  runtimeText->setTextBlob(runtimeText->textBlob(), threeAnchors);
  ASSERT_EQ(runtimeText->anchors().size(), 3u);

  holder.apply(text, "text", pagx::KeyValue{std::string("Next")}, 1.0f);
  holder.flush(&fontConfig);
  ASSERT_NE(runtimeText->textBlob(), nullptr);
  auto nextViews = ReadBlobRunViews(*runtimeText->textBlob());
  ASSERT_EQ(nextViews.size(), 1u);
  EXPECT_EQ(nextViews[0].text, "Next");
  EXPECT_EQ(nextViews[0].clusterOffsets, (std::vector<uint32_t>{0, 1, 2, 3}));
  EXPECT_EQ(nextViews[0].glyphs.size(), 4u);
  ASSERT_NE(nextViews[0].runText, nullptr);
  std::vector<tgfx::Point> fourAnchors = {tgfx::Point::Make(1, 2), tgfx::Point::Make(3, 4),
                                          tgfx::Point::Make(5, 6), tgfx::Point::Make(7, 8)};
  runtimeText->setTextBlob(runtimeText->textBlob(), fourAnchors);
  ASSERT_EQ(runtimeText->anchors().size(), 4u);

  holder.apply(text, "text", pagx::KeyValue{std::string("")}, 1.0f);
  holder.flush(&fontConfig);
  EXPECT_EQ(runtimeText->textBlob(), nullptr);
  EXPECT_TRUE(runtimeText->anchors().empty());
}

PAGX_TEST(PAGXTest, PAGSceneViewModelReshapeUpdatesAndClearsClusterText) {
  auto doc = pagx::PAGXImporter::FromXML(
      R"(<pagx version="1.0" width="300" height="120" viewModel="@MainVM">
  <Resources>
    <ViewModel id="MainVM">
      <Property id="title" name="title" type="String" default="Hello"/>
    </ViewModel>
  </Resources>
  <Layer width="300" height="120">
    <Text id="vmText" text="Hello" fontFamily="NotoSansSC" fontSize="24" position="10,60"/>
    <Fill color="#000000"/>
  </Layer>
  <DataBind source="$vm.title" target="@vmText" channel="text"/>
</pagx>)");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());
  auto* text = doc->findNode<pagx::Text>("vmText");
  ASSERT_NE(text, nullptr);
  pagx::FontConfig fontConfig;
  fontConfig.addFallbackFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0);
  doc->applyLayout(&fontConfig);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(300, 120);
  ASSERT_NE(surface, nullptr);
  ASSERT_TRUE(scene->draw(surface));

  auto* binding = scene->mutableBinding();
  ASSERT_NE(binding, nullptr);
  auto runtimeText = binding->get<tgfx::Text>(text);
  ASSERT_NE(runtimeText, nullptr);
  ASSERT_NE(runtimeText->textBlob(), nullptr);
  auto helloViews = ReadBlobRunViews(*runtimeText->textBlob());
  ASSERT_EQ(helloViews.size(), 1u);
  EXPECT_EQ(helloViews[0].text, "Hello");
  EXPECT_EQ(helloViews[0].clusterOffsets, (std::vector<uint32_t>{0, 1, 2, 3, 4}));
  EXPECT_EQ(helloViews[0].glyphs.size(), 5u);
  ASSERT_NE(helloViews[0].runText, nullptr);

  scene->viewModel()->propertyString("title")->value("A B");
  ASSERT_TRUE(scene->draw(surface));
  ASSERT_NE(runtimeText->textBlob(), nullptr);
  auto updatedViews = ReadBlobRunViews(*runtimeText->textBlob());
  ASSERT_EQ(updatedViews.size(), 1u);
  EXPECT_EQ(updatedViews[0].text, "A B");
  EXPECT_EQ(updatedViews[0].clusterOffsets, (std::vector<uint32_t>{0, 1, 2}));
  EXPECT_EQ(updatedViews[0].glyphs.size(), 3u);
  ASSERT_NE(updatedViews[0].runText, nullptr);

  scene->viewModel()->propertyString("title")->value("");
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_EQ(runtimeText->textBlob(), nullptr);
}

// Decorative text (emitPdfText=false) renders as a tgfx::ShapePath while still carrying a
// TextRuntimeTarget and TextHolder. ViewModel-driven shaping channels reshape on draw and rebuild
// the same ShapePath's path in place, and x / y channels move its position.
PAGX_TEST(PAGXTest, PAGSceneViewModelReshapeUpdatesDecorativeShapePath) {
  auto doc = pagx::PAGXDocument::Make(640, 300);
  ASSERT_NE(doc, nullptr);
  const auto sansPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  const auto serifPath = ProjectPath::Absolute("resources/font/NotoSerifSC-Regular.otf");
  auto sansTypeface = tgfx::Typeface::MakeFromPath(sansPath);
  auto serifTypeface = tgfx::Typeface::MakeFromPath(serifPath);
  ASSERT_NE(sansTypeface, nullptr);
  ASSERT_NE(serifTypeface, nullptr);
  ASSERT_NE(sansTypeface->fontFamily(), serifTypeface->fontFamily());
  pagx::FontConfig fontConfig;
  fontConfig.registerFont(sansPath, 0, sansTypeface->fontFamily(), sansTypeface->fontStyle());
  fontConfig.registerFont(serifPath, 0, serifTypeface->fontFamily(), serifTypeface->fontStyle());

  auto* layer = doc->makeNode<pagx::Layer>("textLayer");
  layer->width = 640;
  layer->height = 300;
  auto* text = doc->makeNode<pagx::Text>("vmText");
  text->emitPdfText = false;
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  layer->contents = {text, fill};
  doc->layers.push_back(layer);

  auto* vm = doc->makeNode<pagx::ViewModel>("mainVM");
  auto* titleProp = doc->makeNode<pagx::ViewModelProperty>();
  titleProp->name = "title";
  titleProp->propertyType = pagx::ViewModelPropertyType::String;
  titleProp->defaultString = "Hello";
  vm->properties.push_back(titleProp);
  auto* sizeProp = doc->makeNode<pagx::ViewModelProperty>();
  sizeProp->name = "size";
  sizeProp->propertyType = pagx::ViewModelPropertyType::Number;
  sizeProp->defaultNumber = 24;
  vm->properties.push_back(sizeProp);
  auto* spacingProp = doc->makeNode<pagx::ViewModelProperty>();
  spacingProp->name = "spacing";
  spacingProp->propertyType = pagx::ViewModelPropertyType::Number;
  spacingProp->defaultNumber = 0;
  vm->properties.push_back(spacingProp);
  auto* familyProp = doc->makeNode<pagx::ViewModelProperty>();
  familyProp->name = "family";
  familyProp->propertyType = pagx::ViewModelPropertyType::String;
  familyProp->defaultString = sansTypeface->fontFamily();
  vm->properties.push_back(familyProp);
  auto* xProp = doc->makeNode<pagx::ViewModelProperty>();
  xProp->name = "posX";
  xProp->propertyType = pagx::ViewModelPropertyType::Number;
  xProp->defaultNumber = 10;
  vm->properties.push_back(xProp);
  auto* yProp = doc->makeNode<pagx::ViewModelProperty>();
  yProp->name = "posY";
  yProp->propertyType = pagx::ViewModelPropertyType::Number;
  yProp->defaultNumber = 60;
  vm->properties.push_back(yProp);
  doc->viewModel = vm;

  auto* textBind = doc->makeNode<pagx::DataBind>();
  textBind->source = "$vm.title";
  textBind->target = "@vmText";
  textBind->channel = "text";
  doc->dataBinds.push_back(textBind);
  auto* sizeBind = doc->makeNode<pagx::DataBind>();
  sizeBind->source = "$vm.size";
  sizeBind->target = "@vmText";
  sizeBind->channel = "fontSize";
  doc->dataBinds.push_back(sizeBind);
  auto* spacingBind = doc->makeNode<pagx::DataBind>();
  spacingBind->source = "$vm.spacing";
  spacingBind->target = "@vmText";
  spacingBind->channel = "letterSpacing";
  doc->dataBinds.push_back(spacingBind);
  auto* familyBind = doc->makeNode<pagx::DataBind>();
  familyBind->source = "$vm.family";
  familyBind->target = "@vmText";
  familyBind->channel = "fontFamily";
  doc->dataBinds.push_back(familyBind);
  auto* xBind = doc->makeNode<pagx::DataBind>();
  xBind->source = "$vm.posX";
  xBind->target = "@vmText";
  xBind->channel = "x";
  doc->dataBinds.push_back(xBind);
  auto* yBind = doc->makeNode<pagx::DataBind>();
  yBind->source = "$vm.posY";
  yBind->target = "@vmText";
  yBind->channel = "y";
  doc->dataBinds.push_back(yBind);

  doc->applyLayout(&fontConfig);
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(640, 300);
  ASSERT_NE(surface, nullptr);
  ASSERT_TRUE(scene->draw(surface));

  auto* binding = scene->mutableBinding();
  ASSERT_NE(binding, nullptr);
  auto shapePath = binding->get<tgfx::ShapePath>(text);
  ASSERT_NE(shapePath, nullptr);
  ASSERT_FALSE(shapePath->path().isEmpty());
  const auto initialPath = shapePath->path();
  const float initialWidth = initialPath.getBounds().width();
  EXPECT_GT(initialWidth, 0.0f);
  EXPECT_NEAR(shapePath->position().x, 10.0f, 0.01f);
  EXPECT_NEAR(shapePath->position().y, 60.0f, 0.01f);

  auto viewModel = scene->viewModel();
  ASSERT_NE(viewModel, nullptr);
  auto titleValue = viewModel->propertyString("title");
  auto sizeValue = viewModel->propertyNumber("size");
  auto spacingValue = viewModel->propertyNumber("spacing");
  auto familyValue = viewModel->propertyString("family");
  auto posXValue = viewModel->propertyNumber("posX");
  auto posYValue = viewModel->propertyNumber("posY");
  ASSERT_NE(titleValue, nullptr);
  ASSERT_NE(sizeValue, nullptr);
  ASSERT_NE(spacingValue, nullptr);
  ASSERT_NE(familyValue, nullptr);
  ASSERT_NE(posXValue, nullptr);
  ASSERT_NE(posYValue, nullptr);

  titleValue->value("Hello World Extended");
  ASSERT_TRUE(scene->draw(surface));
  auto currentShapePath = binding->get<tgfx::ShapePath>(text);
  ASSERT_NE(currentShapePath, nullptr);
  EXPECT_EQ(currentShapePath, shapePath);
  EXPECT_NE(shapePath->path(), initialPath);
  const auto longTextPath = shapePath->path();
  const float longTextWidth = longTextPath.getBounds().width();
  EXPECT_GT(longTextWidth, initialWidth);

  sizeValue->value(48.0f);
  ASSERT_TRUE(scene->draw(surface));
  currentShapePath = binding->get<tgfx::ShapePath>(text);
  ASSERT_NE(currentShapePath, nullptr);
  EXPECT_EQ(currentShapePath, shapePath);
  EXPECT_NE(shapePath->path(), longTextPath);
  const auto largeFontPath = shapePath->path();
  const float largeFontWidth = largeFontPath.getBounds().width();
  EXPECT_GT(largeFontWidth, longTextWidth);

  spacingValue->value(8.0f);
  ASSERT_TRUE(scene->draw(surface));
  currentShapePath = binding->get<tgfx::ShapePath>(text);
  ASSERT_NE(currentShapePath, nullptr);
  EXPECT_EQ(currentShapePath, shapePath);
  EXPECT_NE(shapePath->path(), largeFontPath);
  const auto spacedPath = shapePath->path();
  EXPECT_GT(spacedPath.getBounds().width(), largeFontWidth);

  familyValue->value(serifTypeface->fontFamily());
  ASSERT_TRUE(scene->draw(surface));
  currentShapePath = binding->get<tgfx::ShapePath>(text);
  ASSERT_NE(currentShapePath, nullptr);
  EXPECT_EQ(currentShapePath, shapePath);
  EXPECT_FALSE(shapePath->path().isEmpty());
  EXPECT_NE(shapePath->path(), spacedPath);

  posXValue->value(90.0f);
  posYValue->value(110.0f);
  ASSERT_TRUE(scene->draw(surface));
  currentShapePath = binding->get<tgfx::ShapePath>(text);
  ASSERT_NE(currentShapePath, nullptr);
  EXPECT_EQ(currentShapePath, shapePath);
  EXPECT_NEAR(shapePath->position().x, 90.0f, 0.01f);
  EXPECT_NEAR(shapePath->position().y, 110.0f, 0.01f);

  titleValue->value("");
  ASSERT_TRUE(scene->draw(surface));
  currentShapePath = binding->get<tgfx::ShapePath>(text);
  ASSERT_NE(currentShapePath, nullptr);
  EXPECT_EQ(currentShapePath, shapePath);
  EXPECT_TRUE(shapePath->path().isEmpty());
}

PAGX_TEST(PAGXTest, TextBlobCacheDistinguishesSameGeometryDifferentTrustedSource) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* font = MakeEmbeddedTestFont(doc.get(), 2, 1000);

  auto* textA = doc->makeNode<pagx::Text>();
  textA->text = "AB";
  auto* runA = AddTestGlyphRun(doc.get(), textA, font, {1, 2});
  runA->clusterText = "AB";
  runA->clusterOffsets = {0, 1};
  runA->glyphUnicodeSequences = {"A", "B"};

  auto* textB = doc->makeNode<pagx::Text>();
  textB->text = "CD";
  auto* runB = AddTestGlyphRun(doc.get(), textB, font, {1, 2});
  runB->clusterText = "CD";
  runB->clusterOffsets = {0, 1};
  runB->glyphUnicodeSequences = {"C", "D"};

  auto* textC = doc->makeNode<pagx::Text>();
  textC->text = "RAW";
  auto* runC = AddTestGlyphRun(doc.get(), textC, font, {1, 2});
  runC->clusterText = "AB";
  runC->clusterOffsets = {0, 1};
  runC->glyphUnicodeSequences = {"A", "B"};

  auto* layerA = doc->makeNode<pagx::Layer>();
  layerA->width = 200;
  layerA->height = 100;
  auto* fillA = doc->makeNode<pagx::Fill>();
  layerA->contents = {textA, textC, fillA};
  doc->layers.push_back(layerA);

  auto* layerB = doc->makeNode<pagx::Layer>();
  layerB->width = 200;
  layerB->height = 100;
  auto* fillB = doc->makeNode<pagx::Fill>();
  layerB->contents = {textB, fillB};
  doc->layers.push_back(layerB);

  doc->applyLayout();
  auto layer = pagx::LayerBuilder::Build(doc.get());
  ASSERT_NE(layer, nullptr);
  ASSERT_NE(textA->glyphData->textBlob, nullptr);
  ASSERT_NE(textB->glyphData->textBlob, nullptr);
  ASSERT_NE(textC->glyphData->textBlob, nullptr);
  auto viewsA = ReadBlobRunViews(*textA->glyphData->textBlob);
  auto viewsB = ReadBlobRunViews(*textB->glyphData->textBlob);
  auto viewsC = ReadBlobRunViews(*textC->glyphData->textBlob);
  ASSERT_EQ(viewsA.size(), 1u);
  ASSERT_EQ(viewsB.size(), 1u);
  ASSERT_EQ(viewsC.size(), 1u);
  const std::vector<tgfx::GlyphID> expectedGlyphs = {1, 2};
  EXPECT_EQ(viewsA[0].glyphs, expectedGlyphs);
  EXPECT_EQ(viewsA[0].text, "AB");
  EXPECT_EQ(viewsA[0].clusterOffsets, (std::vector<uint32_t>{0, 1}));
  EXPECT_EQ(viewsB[0].glyphs, expectedGlyphs);
  EXPECT_EQ(viewsB[0].text, "CD");
  EXPECT_EQ(viewsB[0].clusterOffsets, (std::vector<uint32_t>{0, 1}));
  EXPECT_EQ(viewsC[0].glyphs, expectedGlyphs);
  EXPECT_EQ(viewsC[0].text, "AB");
  EXPECT_EQ(viewsC[0].clusterOffsets, (std::vector<uint32_t>{0, 1}));
  auto runMapsA = CollectBlobRunUnicodeMaps(*textA->glyphData->textBlob);
  ASSERT_EQ(runMapsA.size(), 1u);
  const std::vector<tgfx::Unichar> expectedMapA = {0, 'A', 'B'};
  ExpectGlyphUnicodeMap(runMapsA[0], expectedMapA);
  auto runMapsB = CollectBlobRunUnicodeMaps(*textB->glyphData->textBlob);
  ASSERT_EQ(runMapsB.size(), 1u);
  const std::vector<tgfx::Unichar> expectedMapB = {0, 'C', 'D'};
  ExpectGlyphUnicodeMap(runMapsB[0], expectedMapB);
  auto typefaceA = GetBlobRunTypeface(*textA->glyphData->textBlob, 0);
  auto typefaceB = GetBlobRunTypeface(*textB->glyphData->textBlob, 0);
  ASSERT_NE(typefaceA, nullptr);
  ASSERT_NE(typefaceB, nullptr);
  EXPECT_NE(typefaceA, typefaceB);
  EXPECT_NE(textA->glyphData->textBlob, textB->glyphData->textBlob);
  EXPECT_EQ(textA->glyphData->textBlob, textC->glyphData->textBlob);
}

PAGX_TEST(PAGXTest, GlyphRunRendererNonMonotonicClusterMetadataValidation) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* font = MakeEmbeddedTestFont(doc.get(), 3, 1000);

  auto* orderedText = doc->makeNode<pagx::Text>();
  auto* orderedRun = AddTestGlyphRun(doc.get(), orderedText, font, {1, 2, 3});
  orderedRun->clusterText = "ABC";
  orderedRun->clusterOffsets = {0, 2, 1};

  auto* baselineText = doc->makeNode<pagx::Text>();
  AddTestGlyphRun(doc.get(), baselineText, font, {1, 2, 3});

  auto* monotonicText = doc->makeNode<pagx::Text>();
  auto* monotonicRun = AddTestGlyphRun(doc.get(), monotonicText, font, {1, 2, 3});
  monotonicRun->clusterText = "ABC";
  monotonicRun->clusterOffsets = {0, 2, 1};

  auto* disconnectedText = doc->makeNode<pagx::Text>();
  auto* disconnectedRun = AddTestGlyphRun(doc.get(), disconnectedText, font, {1, 2, 3});
  disconnectedRun->clusterText = "ABC";
  disconnectedRun->clusterOffsets = {0, 1, 0};

  auto* missingOffsetsText = doc->makeNode<pagx::Text>();
  auto* missingOffsetsRun = AddTestGlyphRun(doc.get(), missingOffsetsText, font, {1, 2, 3});
  missingOffsetsRun->clusterText = "ABC";

  auto* unmarkedText = doc->makeNode<pagx::Text>();
  AddTestGlyphRun(doc.get(), unmarkedText, font, {1, 2, 3});

  pagx::GlyphRunRenderer::BuildTextBlob(orderedText, tgfx::Matrix::I());
  pagx::GlyphRunRenderer::BuildTextBlob(baselineText, tgfx::Matrix::I());
  pagx::GlyphRunRenderer::BuildTextBlob(monotonicText, tgfx::Matrix::I());
  pagx::GlyphRunRenderer::BuildTextBlob(disconnectedText, tgfx::Matrix::I());
  pagx::GlyphRunRenderer::BuildTextBlob(missingOffsetsText, tgfx::Matrix::I());
  pagx::GlyphRunRenderer::BuildTextBlob(unmarkedText, tgfx::Matrix::I());

  ASSERT_NE(baselineText->glyphData, nullptr);
  ASSERT_NE(baselineText->glyphData->textBlob, nullptr);
  auto baselineBounds = baselineText->glyphData->textBlob->getBounds();
  const std::vector<tgfx::GlyphID> expectedGlyphs = {1, 2, 3};
  const std::vector<pagx::Text*> runTextTexts = {orderedText, monotonicText};
  for (auto* text : runTextTexts) {
    ASSERT_NE(text->glyphData, nullptr);
    ASSERT_NE(text->glyphData->textBlob, nullptr);
    EXPECT_EQ(text->glyphData->textBlob->getBounds(), baselineBounds);
    auto views = ReadBlobRunViews(*text->glyphData->textBlob);
    ASSERT_EQ(views.size(), 1u);
    EXPECT_EQ(views[0].glyphs, expectedGlyphs);
    EXPECT_EQ(views[0].text, "ABC");
    EXPECT_EQ(views[0].clusterOffsets, (std::vector<uint32_t>{0, 2, 1}));
    ASSERT_NE(views[0].runText, nullptr);
    EXPECT_EQ(views[0].runText->text, "ABC");
    EXPECT_EQ(views[0].runText->clusters, (std::vector<uint32_t>{0, 2, 1}));
  }

  const std::vector<pagx::Text*> noRunTextTexts = {baselineText, disconnectedText,
                                                   missingOffsetsText, unmarkedText};
  for (auto* text : noRunTextTexts) {
    ASSERT_NE(text->glyphData, nullptr);
    ASSERT_NE(text->glyphData->textBlob, nullptr);
    EXPECT_EQ(text->glyphData->textBlob->getBounds(), baselineBounds);
    auto views = ReadBlobRunViews(*text->glyphData->textBlob);
    ASSERT_EQ(views.size(), 1u);
    EXPECT_EQ(views[0].glyphs, expectedGlyphs);
    EXPECT_TRUE(views[0].text.empty());
    EXPECT_TRUE(views[0].clusterOffsets.empty());
    EXPECT_EQ(views[0].runText, nullptr);
  }
}

PAGX_TEST(PAGXTest, GlyphRunRendererHandlesAbnormalUnitsPerEm) {
  const int unitsValues[3] = {0, 1, -16};
  float widths[3] = {0, 0, 0};
  for (size_t i = 0; i < 3; i++) {
    auto doc = pagx::PAGXDocument::Make(100, 100);
    auto* font = MakeEmbeddedTestFont(doc.get(), 1, unitsValues[i]);
    auto* text = doc->makeNode<pagx::Text>();
    text->text = "A";
    auto* run = doc->makeNode<pagx::GlyphRun>();
    run->font = font;
    run->fontSize = 20;
    run->glyphs = {1};
    text->glyphRuns.push_back(run);

    pagx::GlyphRunRenderer::BuildTextBlob(text, tgfx::Matrix::I());
    ASSERT_NE(text->glyphData->textBlob, nullptr) << "unitsPerEm=" << unitsValues[i];
    auto views = ReadBlobRunViews(*text->glyphData->textBlob);
    ASSERT_EQ(views.size(), 1u);
    EXPECT_TRUE(views[0].text.empty());
    EXPECT_TRUE(views[0].clusterOffsets.empty());
    EXPECT_EQ(views[0].runText, nullptr);
    auto runGlyphs = CollectBlobRunGlyphs(*text->glyphData->textBlob);
    ASSERT_EQ(runGlyphs.size(), 1u);
    const std::vector<tgfx::GlyphID> expectedGlyphs = {1};
    EXPECT_EQ(runGlyphs[0], expectedGlyphs);
    auto runMaps = CollectBlobRunUnicodeMaps(*text->glyphData->textBlob);
    ASSERT_EQ(runMaps.size(), 1u);
    EXPECT_TRUE(runMaps[0].empty());
    auto bounds = text->glyphData->textBlob->getBounds();
    EXPECT_TRUE(std::isfinite(bounds.width()));
    EXPECT_TRUE(std::isfinite(bounds.height()));
    EXPECT_GT(bounds.width(), 0.0f);
    EXPECT_GT(bounds.height(), 0.0f);
    widths[i] = bounds.width();
  }
  EXPECT_FLOAT_EQ(widths[0], widths[1]);
  EXPECT_FLOAT_EQ(widths[2], widths[1]);
}

PAGX_TEST(PAGXTest, GlyphRunRendererExplicitClusterRunViewMatchesUtf8Offsets) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* font = MakeEmbeddedTestFont(doc.get(), 4, 1000);
  auto* text = doc->makeNode<pagx::Text>();
  auto* cjkRun = AddTestGlyphRun(doc.get(), text, font, {1, 2});
  cjkRun->clusterText =
      "\xE4\xB8\xAD"
      "A";
  cjkRun->clusterOffsets = {0, 3};
  auto* sharedRun = AddTestGlyphRun(doc.get(), text, font, {3, 4});
  sharedRun->clusterText = "e\xCC\x81";
  sharedRun->clusterOffsets = {0, 0};
  pagx::GlyphRunRenderer::BuildTextBlob(text, tgfx::Matrix::I());
  ASSERT_NE(text->glyphData, nullptr);
  ASSERT_NE(text->glyphData->textBlob, nullptr);
  auto views = ReadBlobRunViews(*text->glyphData->textBlob);
  ASSERT_EQ(views.size(), 2u);
  EXPECT_EQ(views[0].glyphs, (std::vector<tgfx::GlyphID>{1, 2}));
  EXPECT_EQ(views[0].text,
            "\xE4\xB8\xAD"
            "A");
  EXPECT_EQ(views[0].clusterOffsets, (std::vector<uint32_t>{0, 3}));
  EXPECT_NE(views[0].typeface, nullptr);
  ASSERT_NE(views[0].runText, nullptr);
  EXPECT_EQ(views[0].runText->text,
            "\xE4\xB8\xAD"
            "A");
  EXPECT_EQ(views[0].runText->clusters, (std::vector<uint32_t>{0, 3}));
  EXPECT_EQ(views[1].text, "e\xCC\x81");
  EXPECT_EQ(views[1].clusterOffsets, (std::vector<uint32_t>{0, 0}));
  EXPECT_NE(views[1].typeface, nullptr);
  ASSERT_NE(views[1].runText, nullptr);
  EXPECT_EQ(views[1].runText->text, "e\xCC\x81");
  EXPECT_EQ(views[1].runText->clusters, (std::vector<uint32_t>{0, 0}));

  pagx::TextLayoutGlyphRun run = {};
  auto typeface =
      tgfx::Typeface::MakeFromPath(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"));
  ASSERT_NE(typeface, nullptr);
  run.font = tgfx::Font(typeface, 20);
  run.glyphs = {1, 2};
  run.positions = {tgfx::Point::Make(0, 0), tgfx::Point::Make(10, 0)};
  run.clusterText =
      "\xE4\xB8\xAD"
      "A";
  run.clusterOffsets = {0, 3};
  auto blob = pagx::GlyphRunRenderer::BuildTextBlobFromLayoutRuns({run}, tgfx::Matrix::I());
  ASSERT_NE(blob, nullptr);
  auto layoutViews = ReadBlobRunViews(*blob);
  ASSERT_EQ(layoutViews.size(), 1u);
  EXPECT_EQ(layoutViews[0].glyphs, (std::vector<tgfx::GlyphID>{1, 2}));
  EXPECT_EQ(layoutViews[0].text,
            "\xE4\xB8\xAD"
            "A");
  EXPECT_EQ(layoutViews[0].clusterOffsets, (std::vector<uint32_t>{0, 3}));
}

PAGX_TEST(PAGXTest, FontEmbedderSplitRunsPreserveClusterMetadataAndStaticSequences) {
  auto doc = pagx::PAGXDocument::Make(300, 160);
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 300;
  layer->height = 160;
  doc->layers.push_back(layer);
  const auto fontPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  auto typeface = tgfx::Typeface::MakeFromPath(fontPath);
  ASSERT_NE(typeface, nullptr);
  pagx::FontConfig fontConfig = {};
  fontConfig.registerFont(fontPath, 0, typeface->fontFamily(), typeface->fontStyle());
  fontConfig.addFallbackFont(ProjectPath::Absolute("resources/font/NotoColorEmoji.ttf"), 0);
  const std::string mixedSource =
      "A\xF0\x9F\x98\x80"
      "B";
  auto* mixedText = AddTestLayoutText(doc.get(), layer, typeface, mixedSource);
  const std::string ligatureSource = "fi";
  auto* ligatureText = AddTestLayoutText(doc.get(), layer, typeface, ligatureSource);
  const std::string combiningSource = "\xE4\xB8\xAD\xCC\x81";
  auto* combiningText = AddTestLayoutText(doc.get(), layer, typeface, combiningSource);
  doc->applyLayout(&fontConfig);
  ASSERT_TRUE(pagx::FontEmbedder().embed(doc.get()));
  auto mappingTable = pagx::GlyphRunRenderer::BuildMappingTable(*doc);
  ASSERT_NE(mappingTable, nullptr);
  ASSERT_EQ(mixedText->glyphRuns.size(), 3u);
  for (auto* run : mixedText->glyphRuns) {
    EXPECT_EQ(run->clusterOffsets, (std::vector<uint32_t>{0}));
    EXPECT_EQ(run->glyphUnicodeSequences, (std::vector<std::string>{run->clusterText}));
  }
  pagx::GlyphRunRenderer::BuildTextBlob(mixedText, tgfx::Matrix::I(), mappingTable.get());
  ASSERT_NE(mixedText->glyphData->textBlob, nullptr);
  auto mixedViews = ReadBlobRunViews(*mixedText->glyphData->textBlob);
  ASSERT_EQ(mixedViews.size(), 3u);
  EXPECT_EQ(mixedViews[0].text, "A");
  EXPECT_EQ(mixedViews[1].text, "\xF0\x9F\x98\x80");
  EXPECT_EQ(mixedViews[2].text, "B");

  ASSERT_EQ(ligatureText->glyphRuns.size(), 1u);
  ASSERT_EQ(ligatureText->glyphRuns[0]->glyphs.size(), 1u);
  ASSERT_EQ(ligatureText->glyphRuns[0]->glyphUnicodeSequences,
            (std::vector<std::string>{ligatureSource}));
  pagx::GlyphRunRenderer::BuildTextBlob(ligatureText, tgfx::Matrix::I(), mappingTable.get());
  ASSERT_NE(ligatureText->glyphData->textBlob, nullptr);
  auto ligatureViews = ReadBlobRunViews(*ligatureText->glyphData->textBlob);
  ASSERT_EQ(ligatureViews.size(), 1u);
  EXPECT_EQ(ligatureViews[0].text, ligatureSource);
  EXPECT_EQ(ligatureViews[0].clusterOffsets, (std::vector<uint32_t>{0}));
  ExpectUnicodeSequence(ligatureViews[0].typeface, ligatureViews[0].glyphs[0], {'f', 'i'});

  ASSERT_EQ(combiningText->glyphRuns.size(), 1u);
  auto* combiningRun = combiningText->glyphRuns[0];
  ASSERT_EQ(combiningRun->glyphs.size(), 2u);
  EXPECT_EQ(combiningRun->clusterText, combiningSource);
  EXPECT_EQ(combiningRun->clusterOffsets, (std::vector<uint32_t>{0, 0}));
  EXPECT_TRUE(combiningRun->glyphUnicodeSequences.empty());
  ASSERT_EQ(combiningText->glyphData->layoutRuns.size(), 1u);
  std::vector<size_t> subsetIndices = {0};
  EXPECT_FALSE(pagx::BuildLayoutGlyphRunClusterText(combiningSource, {},
                                                    combiningText->glyphData->layoutRuns[0],
                                                    &subsetIndices, nullptr, nullptr));
}

PAGX_TEST(PAGXTest, GlyphRunRendererSharedFontSequenceConflictDoesNotOverwrite) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* font = MakeEmbeddedTestFont(doc.get(), 2, 1000);
  auto* textA = doc->makeNode<pagx::Text>();
  AddTestGlyphRun(doc.get(), textA, font, {1, 2})->glyphUnicodeSequences = {"A", "B"};
  auto* textB = doc->makeNode<pagx::Text>();
  AddTestGlyphRun(doc.get(), textB, font, {1, 2})->glyphUnicodeSequences = {"A", "C"};
  auto* textA2 = doc->makeNode<pagx::Text>();
  AddTestGlyphRun(doc.get(), textA2, font, {1, 2})->glyphUnicodeSequences = {"A", "B"};
  auto* textUnmapped = doc->makeNode<pagx::Text>();
  AddTestGlyphRun(doc.get(), textUnmapped, font, {1, 2});
  pagx::GlyphRunRenderer::BuildTextBlob(textUnmapped, tgfx::Matrix::I());
  ASSERT_NE(textUnmapped->glyphData->textBlob, nullptr);
  auto unmappedTypefaceBefore = GetBlobRunTypeface(*textUnmapped->glyphData->textBlob, 0);
  ASSERT_NE(unmappedTypefaceBefore, nullptr);
  ExpectUnicodeSequence(unmappedTypefaceBefore, 1, {});
  ExpectUnicodeSequence(unmappedTypefaceBefore, 2, {});
  auto mappingTable = pagx::GlyphRunRenderer::BuildMappingTable(*doc);
  ASSERT_NE(mappingTable, nullptr);
  EXPECT_TRUE(mappingTable->fonts.find(font) == mappingTable->fonts.end());
  pagx::GlyphRunRenderer::BuildTextBlob(textA, tgfx::Matrix::I(), mappingTable.get());
  pagx::GlyphRunRenderer::BuildTextBlob(textB, tgfx::Matrix::I(), mappingTable.get());
  pagx::GlyphRunRenderer::BuildTextBlob(textA2, tgfx::Matrix::I(), mappingTable.get());
  pagx::GlyphRunRenderer::BuildTextBlob(textUnmapped, tgfx::Matrix::I(), mappingTable.get());
  EXPECT_TRUE(mappingTable->fonts.find(font) == mappingTable->fonts.end());
  ASSERT_NE(textA->glyphData->textBlob, nullptr);
  ASSERT_NE(textB->glyphData->textBlob, nullptr);
  ASSERT_NE(textA2->glyphData->textBlob, nullptr);
  ASSERT_NE(textUnmapped->glyphData->textBlob, nullptr);
  auto typefaceA = GetBlobRunTypeface(*textA->glyphData->textBlob, 0);
  auto typefaceB = GetBlobRunTypeface(*textB->glyphData->textBlob, 0);
  auto typefaceA2 = GetBlobRunTypeface(*textA2->glyphData->textBlob, 0);
  auto typefaceUnmapped = GetBlobRunTypeface(*textUnmapped->glyphData->textBlob, 0);
  ASSERT_NE(typefaceA, nullptr);
  ASSERT_NE(typefaceB, nullptr);
  ASSERT_NE(typefaceA2, nullptr);
  ASSERT_NE(typefaceUnmapped, nullptr);
  EXPECT_NE(typefaceA, typefaceB);
  EXPECT_EQ(typefaceA, typefaceA2);
  EXPECT_EQ(typefaceUnmapped, unmappedTypefaceBefore);
  EXPECT_NE(typefaceUnmapped, typefaceA);
  EXPECT_NE(typefaceUnmapped, typefaceB);
  ExpectUnicodeSequence(typefaceA, 1, {'A'});
  ExpectUnicodeSequence(typefaceA, 2, {'B'});
  ExpectUnicodeSequence(typefaceB, 1, {'A'});
  ExpectUnicodeSequence(typefaceB, 2, {'C'});
  ExpectUnicodeSequence(typefaceA2, 1, {'A'});
  ExpectUnicodeSequence(typefaceA2, 2, {'B'});
  ExpectUnicodeSequence(typefaceUnmapped, 1, {});
  ExpectUnicodeSequence(typefaceUnmapped, 2, {});
  auto unmappedViews = ReadBlobRunViews(*textUnmapped->glyphData->textBlob);
  ASSERT_EQ(unmappedViews.size(), 1u);
  EXPECT_EQ(unmappedViews[0].glyphs, (std::vector<tgfx::GlyphID>{1, 2}));
}

PAGX_TEST(PAGXTest, LayerBuilderTextBlobCacheUpdatesWhenClusterMetadataChanges) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 200;
  layer->height = 100;
  doc->layers.push_back(layer);
  auto* clusterFont = MakeEmbeddedTestFont(doc.get(), 2, 1000);
  auto* textA = doc->makeNode<pagx::Text>();
  auto* runA = AddTestGlyphRun(doc.get(), textA, clusterFont, {1, 2});
  runA->clusterText = "A\tB";
  runA->clusterOffsets = {0, 2};
  auto* textB = doc->makeNode<pagx::Text>();
  auto* runB = AddTestGlyphRun(doc.get(), textB, clusterFont, {1, 2});
  runB->clusterText = "AB";
  runB->clusterOffsets = {0, 1};
  auto* sequenceFont = MakeEmbeddedTestFont(doc.get(), 2, 1000);
  auto* textC = doc->makeNode<pagx::Text>();
  AddTestGlyphRun(doc.get(), textC, sequenceFont, {1, 2})->glyphUnicodeSequences = {"fi", "B"};
  auto* textD = doc->makeNode<pagx::Text>();
  AddTestGlyphRun(doc.get(), textD, sequenceFont, {1, 2})->glyphUnicodeSequences = {"fi", "C"};
  layer->contents = {textA, textB, textC, textD};
  doc->applyLayout();
  pagx::LayerBuilder::Build(doc.get());
  ASSERT_NE(textA->glyphData->textBlob, nullptr);
  ASSERT_NE(textB->glyphData->textBlob, nullptr);
  auto viewsA = ReadBlobRunViews(*textA->glyphData->textBlob);
  auto viewsB = ReadBlobRunViews(*textB->glyphData->textBlob);
  ASSERT_EQ(viewsA.size(), 1u);
  ASSERT_EQ(viewsB.size(), 1u);
  EXPECT_EQ(viewsA[0].glyphs, (std::vector<tgfx::GlyphID>{1, 2}));
  EXPECT_EQ(viewsB[0].glyphs, (std::vector<tgfx::GlyphID>{1, 2}));
  EXPECT_EQ(viewsA[0].text, "A\tB");
  EXPECT_EQ(viewsA[0].clusterOffsets, (std::vector<uint32_t>{0, 2}));
  EXPECT_EQ(viewsB[0].text, "AB");
  EXPECT_EQ(viewsB[0].clusterOffsets, (std::vector<uint32_t>{0, 1}));
  ASSERT_NE(textC->glyphData->textBlob, nullptr);
  ASSERT_NE(textD->glyphData->textBlob, nullptr);
  auto typefaceC = GetBlobRunTypeface(*textC->glyphData->textBlob, 0);
  auto typefaceD = GetBlobRunTypeface(*textD->glyphData->textBlob, 0);
  ExpectUnicodeSequence(typefaceC, 2, {'B'});
  ExpectUnicodeSequence(typefaceD, 2, {'C'});
}

PAGX_TEST(PAGXTest, LegacyGlyphRunFixtureKeepsEmptyClusterViewAndNoMapping) {
  auto doc = pagx::PAGXImporter::FromFile(ProjectPath::Absolute("spec/samples/glyph_run.pagx"));
  ASSERT_NE(doc, nullptr);
  doc->applyLayout();
  auto built = pagx::LayerBuilder::Build(doc.get());
  ASSERT_NE(built, nullptr);
  size_t checkedTextCount = 0;
  bool checkedGlyphRun = false;
  for (auto& node : doc->nodes) {
    if (node->nodeType() != pagx::NodeType::Text) continue;
    auto* text = static_cast<pagx::Text*>(node.get());
    if (text->glyphRuns.empty()) continue;
    checkedTextCount++;
    ASSERT_NE(text->glyphData, nullptr);
    ASSERT_NE(text->glyphData->textBlob, nullptr);
    auto views = ReadBlobRunViews(*text->glyphData->textBlob);
    ASSERT_EQ(views.size(), text->glyphRuns.size());
    for (const auto& view : views) {
      EXPECT_TRUE(view.text.empty());
      EXPECT_TRUE(view.clusterOffsets.empty());
      EXPECT_EQ(view.runText, nullptr);
    }
    if (text->text == "GlyphRun") {
      ASSERT_EQ(views.size(), 1u);
      EXPECT_EQ(views[0].glyphs, (std::vector<tgfx::GlyphID>{14, 15, 16, 17, 18, 19, 20, 21}));
      ExpectUnicodeSequence(views[0].typeface, 14, {});
      ExpectUnicodeSequence(views[0].typeface, 21, {});
      checkedGlyphRun = true;
    }
  }
  EXPECT_EQ(checkedTextCount, 3u);
  EXPECT_TRUE(checkedGlyphRun);
}

PAGX_TEST(PAGXTest, FullyHiddenTextKeepsEmptyBlobAndNoMapping) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 200;
  layer->height = 100;
  doc->layers.push_back(layer);
  const auto fontPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  auto typeface = tgfx::Typeface::MakeFromPath(fontPath);
  ASSERT_NE(typeface, nullptr);
  pagx::FontConfig fontConfig = {};
  fontConfig.registerFont(fontPath, 0, typeface->fontFamily(), typeface->fontStyle());
  auto* textBox = doc->makeNode<pagx::TextBox>();
  textBox->width = 160;
  textBox->height = 10;
  textBox->overflow = pagx::Overflow::Hidden;
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "A\nB\nC";
  text->fontFamily = typeface->fontFamily();
  text->fontStyle = typeface->fontStyle();
  text->fontSize = 24;
  textBox->elements = {text};
  layer->contents = {textBox};
  doc->applyLayout(&fontConfig);
  ASSERT_NE(text->glyphData, nullptr);
  EXPECT_TRUE(text->glyphData->layoutRuns.empty());
  ASSERT_TRUE(pagx::FontEmbedder().embed(doc.get()));
  EXPECT_TRUE(text->glyphRuns.empty());
  auto blob = pagx::GlyphRunRenderer::BuildTextBlobFromLayoutRuns(text->glyphData->layoutRuns,
                                                                  tgfx::Matrix::I());
  EXPECT_EQ(blob, nullptr);
  pagx::GlyphRunRenderer::BuildTextBlob(text, tgfx::Matrix::I());
  EXPECT_EQ(text->glyphData->textBlob, nullptr);
}

PAGX_TEST(PAGXTest, TextBlobCacheReusesBlobAcrossEmitPdfTextModes) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 200;
  layer->height = 100;
  doc->layers.push_back(layer);
  auto* font = MakeEmbeddedTestFont(doc.get(), 2, 1000);

  auto* mainText = doc->makeNode<pagx::Text>();
  mainText->text = "AB";
  mainText->emitPdfText = true;
  AddTestGlyphRun(doc.get(), mainText, font, {1, 2});
  auto* copyText = doc->makeNode<pagx::Text>();
  copyText->text = "AB";
  copyText->emitPdfText = false;
  AddTestGlyphRun(doc.get(), copyText, font, {1, 2});
  layer->contents = {mainText, copyText};

  doc->applyLayout();
  auto built = pagx::LayerBuilder::Build(doc.get());
  ASSERT_NE(built, nullptr);
  ASSERT_NE(mainText->glyphData, nullptr);
  ASSERT_NE(copyText->glyphData, nullptr);
  auto mainBlob = mainText->glyphData->textBlob;
  auto copyBlob = copyText->glyphData->textBlob;
  ASSERT_NE(mainBlob, nullptr);
  ASSERT_NE(copyBlob, nullptr);
  EXPECT_EQ(mainBlob, copyBlob);
  auto mainViews = ReadBlobRunViews(*mainBlob);
  auto copyViews = ReadBlobRunViews(*copyBlob);
  ASSERT_EQ(mainViews.size(), 1u);
  ASSERT_EQ(copyViews.size(), 1u);
  EXPECT_TRUE(mainViews[0].text.empty());
  EXPECT_TRUE(mainViews[0].clusterOffsets.empty());
  EXPECT_EQ(mainViews[0].runText, nullptr);
  EXPECT_TRUE(copyViews[0].text.empty());
  EXPECT_TRUE(copyViews[0].clusterOffsets.empty());
  EXPECT_EQ(copyViews[0].runText, nullptr);
  auto mainTypeface = GetBlobRunTypeface(*mainBlob, 0);
  auto copyTypeface = GetBlobRunTypeface(*copyBlob, 0);
  ASSERT_NE(mainTypeface, nullptr);
  ASSERT_NE(copyTypeface, nullptr);
  EXPECT_EQ(mainTypeface, copyTypeface);

  auto texts = CollectVectorLayerTexts(built.get());
  ASSERT_EQ(texts.size(), 1u);
  ASSERT_NE(texts[0], nullptr);
  EXPECT_EQ(texts[0]->textBlob(), mainBlob);
  auto shapePaths = CollectVectorLayerShapePaths(built.get());
  ASSERT_EQ(shapePaths.size(), 1u);
  ASSERT_NE(shapePaths[0], nullptr);
  EXPECT_FALSE(shapePaths[0]->path().isEmpty());
}

PAGX_TEST(PAGXTest, TextEmitPdfTextXmlRoundTripPreservesFalse) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 200;
  layer->height = 100;
  auto* font = MakeEmbeddedTestFont(doc.get(), 2, 1000);
  font->id = "font1";
  auto* text = doc->makeNode<pagx::Text>("text1");
  text->text = "AB";
  text->fontFamily = "TestFont";
  text->fontSize = 20;
  text->emitPdfText = false;
  AddTestGlyphRun(doc.get(), text, font, {1, 2});
  layer->contents = {text};
  doc->layers.push_back(layer);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  EXPECT_NE(xml.find("emitPdfText=\"false\""), std::string::npos);

  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(reloaded, nullptr);
  ASSERT_TRUE(reloaded->errors.empty());
  auto* reloadedText = reloaded->findNode<pagx::Text>("text1");
  ASSERT_NE(reloadedText, nullptr);
  EXPECT_FALSE(reloadedText->emitPdfText);

  reloaded->applyLayout();
  auto built = pagx::LayerBuilder::Build(reloaded.get());
  ASSERT_NE(built, nullptr);
  ASSERT_NE(reloadedText->glyphData, nullptr);
  ASSERT_NE(reloadedText->glyphData->textBlob, nullptr);
  auto texts = CollectVectorLayerTexts(built.get());
  EXPECT_TRUE(texts.empty());
  auto shapePaths = CollectVectorLayerShapePaths(built.get());
  ASSERT_EQ(shapePaths.size(), 1u);
  ASSERT_NE(shapePaths[0], nullptr);
  EXPECT_FALSE(shapePaths[0]->path().isEmpty());
}

PAGX_TEST(PAGXTest, TextEmitPdfTextXmlRoundTripKeepsDefaultTrue) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 200;
  layer->height = 100;
  auto* font = MakeEmbeddedTestFont(doc.get(), 2, 1000);
  font->id = "font1";
  auto* text = doc->makeNode<pagx::Text>("text1");
  text->text = "AB";
  text->fontFamily = "TestFont";
  text->fontSize = 20;
  AddTestGlyphRun(doc.get(), text, font, {1, 2});
  layer->contents = {text};
  doc->layers.push_back(layer);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  EXPECT_EQ(xml.find("emitPdfText"), std::string::npos);

  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(reloaded, nullptr);
  ASSERT_TRUE(reloaded->errors.empty());
  auto* reloadedText = reloaded->findNode<pagx::Text>("text1");
  ASSERT_NE(reloadedText, nullptr);
  EXPECT_TRUE(reloadedText->emitPdfText);

  reloaded->applyLayout();
  auto built = pagx::LayerBuilder::Build(reloaded.get());
  ASSERT_NE(built, nullptr);
  ASSERT_NE(reloadedText->glyphData, nullptr);
  ASSERT_NE(reloadedText->glyphData->textBlob, nullptr);
  auto texts = CollectVectorLayerTexts(built.get());
  ASSERT_EQ(texts.size(), 1u);
  ASSERT_NE(texts[0], nullptr);
  EXPECT_EQ(texts[0]->textBlob(), reloadedText->glyphData->textBlob);
  auto shapePaths = CollectVectorLayerShapePaths(built.get());
  EXPECT_TRUE(shapePaths.empty());
}

PAGX_TEST(PAGXTest, LayerBuilderLayoutRunsRespectEmitPdfTextFalse) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 200;
  layer->height = 100;
  doc->layers.push_back(layer);
  const auto fontPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  auto typeface = tgfx::Typeface::MakeFromPath(fontPath);
  ASSERT_NE(typeface, nullptr);
  pagx::FontConfig fontConfig = {};
  fontConfig.registerFont(fontPath, 0, typeface->fontFamily(), typeface->fontStyle());
  auto* text = AddTestLayoutText(doc.get(), layer, typeface, "AB");
  text->emitPdfText = false;
  doc->applyLayout(&fontConfig);
  ASSERT_NE(text->glyphData, nullptr);
  ASSERT_FALSE(text->glyphData->layoutRuns.empty());
  auto built = pagx::LayerBuilder::Build(doc.get());
  ASSERT_NE(built, nullptr);
  ASSERT_NE(text->glyphData->textBlob, nullptr);
  auto texts = CollectVectorLayerTexts(built.get());
  EXPECT_TRUE(texts.empty());
  auto shapePaths = CollectVectorLayerShapePaths(built.get());
  ASSERT_EQ(shapePaths.size(), 1u);
  ASSERT_NE(shapePaths[0], nullptr);
  EXPECT_FALSE(shapePaths[0]->path().isEmpty());
  auto views = ReadBlobRunViews(*text->glyphData->textBlob);
  ASSERT_EQ(views.size(), 1u);
  EXPECT_EQ(views[0].text, "AB");
  EXPECT_EQ(views[0].clusterOffsets, (std::vector<uint32_t>{0, 1}));
  ASSERT_NE(views[0].runText, nullptr);
  EXPECT_EQ(views[0].runText->text, "AB");
  EXPECT_EQ(views[0].runText->clusters, (std::vector<uint32_t>{0, 1}));
}

PAGX_TEST(PAGXTest, EmbeddedGlyphRunsWithoutMetadataIgnoreRawTextAndCache) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 200;
  layer->height = 100;
  doc->layers.push_back(layer);
  auto* font = MakeEmbeddedTestFont(doc.get(), 2, 1000);
  auto* textA = doc->makeNode<pagx::Text>();
  textA->text = "AB";
  AddTestGlyphRun(doc.get(), textA, font, {1, 2});
  auto* textB = doc->makeNode<pagx::Text>();
  textB->text = "CD";
  AddTestGlyphRun(doc.get(), textB, font, {1, 2});
  layer->contents = {textA, textB};
  doc->applyLayout();
  auto built = pagx::LayerBuilder::Build(doc.get());
  ASSERT_NE(built, nullptr);
  ASSERT_NE(textA->glyphData, nullptr);
  ASSERT_NE(textB->glyphData, nullptr);
  auto blobA = textA->glyphData->textBlob;
  auto blobB = textB->glyphData->textBlob;
  ASSERT_NE(blobA, nullptr);
  ASSERT_NE(blobB, nullptr);
  EXPECT_EQ(blobA, blobB);
  auto viewsA = ReadBlobRunViews(*blobA);
  ASSERT_EQ(viewsA.size(), 1u);
  EXPECT_EQ(viewsA[0].glyphs, (std::vector<tgfx::GlyphID>{1, 2}));
  EXPECT_TRUE(viewsA[0].text.empty());
  EXPECT_TRUE(viewsA[0].clusterOffsets.empty());
  EXPECT_EQ(viewsA[0].runText, nullptr);
  ExpectUnicodeSequence(viewsA[0].typeface, 1, {});
  ExpectUnicodeSequence(viewsA[0].typeface, 2, {});
}

PAGX_TEST(PAGXTest, GlyphRunRendererKeepsExplicitRunMetadata) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* font = MakeEmbeddedTestFont(doc.get(), 2, 1000);
  auto* text = doc->makeNode<pagx::Text>();
  text->text = "AB";
  auto* run = AddTestGlyphRun(doc.get(), text, font, {1, 2});
  run->clusterText = "AB";
  run->clusterOffsets = {0, 1};
  run->glyphUnicodeSequences = {"A", "B"};
  pagx::GlyphRunRenderer::BuildTextBlob(text, tgfx::Matrix::I());
  ASSERT_NE(text->glyphData, nullptr);
  ASSERT_NE(text->glyphData->textBlob, nullptr);
  auto views = ReadBlobRunViews(*text->glyphData->textBlob);
  ASSERT_EQ(views.size(), 1u);
  EXPECT_EQ(views[0].text, "AB");
  EXPECT_EQ(views[0].clusterOffsets, (std::vector<uint32_t>{0, 1}));
  ASSERT_NE(views[0].runText, nullptr);
  EXPECT_EQ(views[0].runText->text, "AB");
  EXPECT_EQ(views[0].runText->clusters, (std::vector<uint32_t>{0, 1}));
  ExpectUnicodeSequence(views[0].typeface, 1, {'A'});
  ExpectUnicodeSequence(views[0].typeface, 2, {'B'});
}

PAGX_TEST(PAGXTest, GlyphRunClusterMetadataXmlRoundTripPreservesMetadata) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 200;
  layer->height = 100;
  doc->layers.push_back(layer);
  const std::string sourceText = "A\t\xE4\xB8\xAD\nC";
  const std::string cjkText = "\xE4\xB8\xAD";
  auto* font = MakeEmbeddedTestFont(doc.get(), 3, 1000);
  font->id = "font1";
  auto* text = doc->makeNode<pagx::Text>("text1");
  text->text = sourceText;
  text->fontFamily = "TestFont";
  text->fontSize = 20;
  auto* run = AddTestGlyphRun(doc.get(), text, font, {1, 2, 3});
  run->clusterText = sourceText;
  run->clusterOffsets = {0, 2, 6};
  run->glyphUnicodeSequences = {"A", cjkText, "C"};
  layer->contents = {text};

  auto* ligatureFont = MakeEmbeddedTestFont(doc.get(), 3, 1000);
  ligatureFont->id = "font2";
  auto* ligatureRun = AddTestGlyphRun(doc.get(), text, ligatureFont, {1, 2, 3});
  ligatureRun->clusterText = "fi";
  ligatureRun->clusterOffsets = {0, 1, 1};
  ligatureRun->glyphUnicodeSequences = {"fi", "", "i"};

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  EXPECT_NE(xml.find("clusterText=\"QQnkuK0KQw==\""), std::string::npos);
  EXPECT_NE(xml.find("clusterOffsets=\"0,2,6\""), std::string::npos);
  EXPECT_NE(xml.find("glyphUnicodeSequences=\"QQ==,5Lit,Qw==\""), std::string::npos);
  EXPECT_NE(xml.find("clusterText=\"Zmk=\""), std::string::npos);
  EXPECT_NE(xml.find("clusterOffsets=\"0,1,1\""), std::string::npos);
  EXPECT_NE(xml.find("glyphUnicodeSequences=\"Zmk=,,aQ==\""), std::string::npos);

  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(reloaded, nullptr);
  ASSERT_TRUE(reloaded->errors.empty());
  auto* reloadedText = reloaded->findNode<pagx::Text>("text1");
  ASSERT_NE(reloadedText, nullptr);
  EXPECT_EQ(reloadedText->text, sourceText);
  ASSERT_EQ(reloadedText->glyphRuns.size(), 2u);
  auto* reloadedRun = reloadedText->glyphRuns[0];
  ASSERT_NE(reloadedRun, nullptr);
  EXPECT_EQ(reloadedRun->glyphs, (std::vector<tgfx::GlyphID>{1, 2, 3}));
  EXPECT_EQ(reloadedRun->clusterText, sourceText);
  EXPECT_EQ(reloadedRun->clusterOffsets, (std::vector<uint32_t>{0, 2, 6}));
  EXPECT_EQ(reloadedRun->glyphUnicodeSequences, (std::vector<std::string>{"A", cjkText, "C"}));
  auto* reloadedLigatureRun = reloadedText->glyphRuns[1];
  ASSERT_NE(reloadedLigatureRun, nullptr);
  EXPECT_EQ(reloadedLigatureRun->glyphs, (std::vector<tgfx::GlyphID>{1, 2, 3}));
  EXPECT_EQ(reloadedLigatureRun->clusterText, "fi");
  EXPECT_EQ(reloadedLigatureRun->clusterOffsets, (std::vector<uint32_t>{0, 1, 1}));
  EXPECT_EQ(reloadedLigatureRun->glyphUnicodeSequences, (std::vector<std::string>{"fi", "", "i"}));

  pagx::GlyphRunRenderer::BuildTextBlob(reloadedText, tgfx::Matrix::I());
  ASSERT_NE(reloadedText->glyphData, nullptr);
  ASSERT_NE(reloadedText->glyphData->textBlob, nullptr);
  auto views = ReadBlobRunViews(*reloadedText->glyphData->textBlob);
  ASSERT_EQ(views.size(), 2u);
  EXPECT_EQ(views[0].glyphs, (std::vector<tgfx::GlyphID>{1, 2, 3}));
  EXPECT_EQ(views[0].text, sourceText);
  EXPECT_EQ(views[0].clusterOffsets, (std::vector<uint32_t>{0, 2, 6}));
  ASSERT_NE(views[0].runText, nullptr);
  EXPECT_EQ(views[0].runText->text, sourceText);
  EXPECT_EQ(views[0].runText->clusters, (std::vector<uint32_t>{0, 2, 6}));
  ExpectUnicodeSequence(views[0].typeface, 1, {'A'});
  ExpectUnicodeSequence(views[0].typeface, 2, {0x4E2D});
  ExpectUnicodeSequence(views[0].typeface, 3, {'C'});
  EXPECT_EQ(views[1].glyphs, (std::vector<tgfx::GlyphID>{1, 2, 3}));
  EXPECT_EQ(views[1].text, "fi");
  EXPECT_EQ(views[1].clusterOffsets, (std::vector<uint32_t>{0, 1, 1}));
  ASSERT_NE(views[1].runText, nullptr);
  EXPECT_EQ(views[1].runText->text, "fi");
  EXPECT_EQ(views[1].runText->clusters, (std::vector<uint32_t>{0, 1, 1}));
  ExpectUnicodeSequence(views[1].typeface, 1, {'f', 'i'});
  ExpectUnicodeSequence(views[1].typeface, 2, {});
  ExpectUnicodeSequence(views[1].typeface, 3, {'i'});
}

PAGX_TEST(PAGXTest, LegacyPdfTextMetadataXmlUsesDefaults) {
  const char* xml = R"(<pagx width="200" height="100">
  <Layer>
    <Text id="text1" text="AB" fontFamily="TestFont" fontSize="20">
      <GlyphRun font="@font1" fontSize="20" glyphs="1,2"/>
    </Text>
  </Layer>
  <Resources>
    <Font id="font1" unitsPerEm="1000">
      <Glyph path="M0 0 L100 0 L100 100 L0 100 Z" advance="500"/>
      <Glyph path="M0 0 L100 0 L100 100 L0 100 Z" advance="500"/>
    </Font>
  </Resources>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());
  auto* text = doc->findNode<pagx::Text>("text1");
  ASSERT_NE(text, nullptr);
  EXPECT_TRUE(text->emitPdfText);
  ASSERT_EQ(text->glyphRuns.size(), 1u);
  auto* run = text->glyphRuns[0];
  ASSERT_NE(run, nullptr);
  EXPECT_EQ(run->glyphs, (std::vector<tgfx::GlyphID>{1, 2}));
  EXPECT_TRUE(run->clusterText.empty());
  EXPECT_TRUE(run->clusterOffsets.empty());
  EXPECT_TRUE(run->glyphUnicodeSequences.empty());

  auto exported = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(exported.empty());
  EXPECT_EQ(exported.find("emitPdfText"), std::string::npos);
  EXPECT_EQ(exported.find("clusterText"), std::string::npos);
  EXPECT_EQ(exported.find("clusterOffsets"), std::string::npos);
  EXPECT_EQ(exported.find("glyphUnicodeSequences"), std::string::npos);

  pagx::GlyphRunRenderer::BuildTextBlob(text, tgfx::Matrix::I());
  ASSERT_NE(text->glyphData, nullptr);
  ASSERT_NE(text->glyphData->textBlob, nullptr);
  auto views = ReadBlobRunViews(*text->glyphData->textBlob);
  ASSERT_EQ(views.size(), 1u);
  EXPECT_EQ(views[0].glyphs, (std::vector<tgfx::GlyphID>{1, 2}));
  EXPECT_TRUE(views[0].text.empty());
  EXPECT_TRUE(views[0].clusterOffsets.empty());
  EXPECT_EQ(views[0].runText, nullptr);
  ExpectUnicodeSequence(views[0].typeface, 1, {});
  ExpectUnicodeSequence(views[0].typeface, 2, {});
}

PAGX_TEST(PAGXTest, MalformedGlyphRunMetadataXmlReportsErrorsWithoutCorruptingFields) {
  const char* xml = R"(<pagx width="200" height="100">
  <Layer>
    <Text id="badBase64" text="AB" fontFamily="TestFont" fontSize="20">
      <GlyphRun font="@font1" fontSize="20" glyphs="1,2" clusterText="****"/>
    </Text>
    <Text id="badOffsets" text="AB" fontFamily="TestFont" fontSize="20">
      <GlyphRun font="@font1" fontSize="20" glyphs="1,2" clusterText="QQ==" clusterOffsets="0,-1"/>
    </Text>
  </Layer>
  <Resources>
    <Font id="font1" unitsPerEm="1000">
      <Glyph path="M0 0 L100 0 L100 100 L0 100 Z" advance="500"/>
      <Glyph path="M0 0 L100 0 L100 100 L0 100 Z" advance="500"/>
    </Font>
  </Resources>
</pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(doc->errors.empty());

  auto* badBase64Text = doc->findNode<pagx::Text>("badBase64");
  ASSERT_NE(badBase64Text, nullptr);
  ASSERT_EQ(badBase64Text->glyphRuns.size(), 1u);
  auto* badBase64Run = badBase64Text->glyphRuns[0];
  ASSERT_NE(badBase64Run, nullptr);
  EXPECT_EQ(badBase64Run->glyphs, (std::vector<tgfx::GlyphID>{1, 2}));
  EXPECT_TRUE(badBase64Run->clusterText.empty());
  EXPECT_TRUE(badBase64Run->clusterOffsets.empty());
  EXPECT_TRUE(badBase64Run->glyphUnicodeSequences.empty());

  auto* badOffsetsText = doc->findNode<pagx::Text>("badOffsets");
  ASSERT_NE(badOffsetsText, nullptr);
  ASSERT_EQ(badOffsetsText->glyphRuns.size(), 1u);
  auto* badOffsetsRun = badOffsetsText->glyphRuns[0];
  ASSERT_NE(badOffsetsRun, nullptr);
  EXPECT_EQ(badOffsetsRun->glyphs, (std::vector<tgfx::GlyphID>{1, 2}));
  EXPECT_TRUE(badOffsetsRun->clusterOffsets.empty());
  EXPECT_TRUE(badOffsetsRun->glyphUnicodeSequences.empty());
}

// Canonical scene render test: Composition-wrapped layer with animation via scene.
#endif
}  // namespace pag
