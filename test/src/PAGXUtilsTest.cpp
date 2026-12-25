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
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/SVGExporter.h"
#include "pagx/SVGImporter.h"
#include "pagx/nodes/ConicGradient.h"
#include "pagx/nodes/DiamondGradient.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/MergePath.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Polystar.h"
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
#include "pagx/runtime/Matrix3DDecompose.h"
#include "pagx/svg/SVGFeatureProbe.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ExporterUtils.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "pagx/utils/ImageMime.h"
#include "pagx/utils/ModifierResolver.h"
#include "pagx/utils/RasterUtils.h"
#include "pagx/utils/ResourcePath.h"
#include "pagx/utils/StringParser.h"
#include "pagx/utils/StrokeGeometryUtils.h"
#include "pagx/utils/TextPaintUtils.h"
#include "pagx/utils/TextPathUtils.h"
#include "pagx/utils/TextSelectorUtils.h"
#include "pagx/utils/TextUtils.h"
#include "renderer/GlyphRunRenderer.h"
#include "renderer/LayerBuilder.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/Canvas.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/PathEffect.h"
#include "tgfx/core/PathMeasure.h"
#include "tgfx/core/Pixmap.h"
#include "tgfx/core/Surface.h"
#include "tgfx/layers/DisplayList.h"
#include "tgfx/layers/VectorLayer.h"
#include "tgfx/layers/vectors/FillStyle.h"
#include "tgfx/layers/vectors/Rectangle.h"
#include "tgfx/layers/vectors/SolidColor.h"
#include "tgfx/layers/vectors/VectorGroup.h"
#include "utils/TestUtils.h"

namespace pag {

PAGX_TEST(PAGXUtilsTest, RasterLayerUsesParentCompositing) {
  auto doc = pagx::PAGXDocument::Make(240, 240);
  auto* ancestor = doc->makeNode<pagx::Layer>();
  ancestor->x = 10;
  ancestor->y = 10;
  doc->layers.push_back(ancestor);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->x = 20;
  layer->y = 30;
  layer->perspective = 500;
  layer->preserve3D = true;
  layer->alpha = 0.5f;
  ancestor->children.push_back(layer);
  auto* child = doc->makeNode<pagx::Layer>();
  child->z = 200;
  layer->children.push_back(child);
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {100, 100};
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {1, 0, 0, 1};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = color;
  child->contents = {rect, fill};
  doc->applyLayout();
  auto build = pagx::LayerBuilder::BuildWithMap(doc.get());
  ASSERT_NE(build.root, nullptr);
  auto target = build.getLayer(layer);
  ASSERT_NE(target, nullptr);
  auto* parent = target->parent();
  auto index = parent->getChildIndex(target);
  auto bounds = pagx::ComputeRasterizedLayerBounds(build.root, target);
  pagx::GPUContext gpu;
  auto data = pagx::RenderMaskedLayer(&gpu, build.root, target, 1);
  ASSERT_NE(data, nullptr);
  EXPECT_EQ(target->parent(), parent);
  EXPECT_EQ(parent->getChildIndex(target), index);
  auto codec = tgfx::ImageCodec::MakeFrom(data);
  ASSERT_NE(codec, nullptr);
  tgfx::Bitmap actual(codec->width(), codec->height(), false, false);
  tgfx::Pixmap pixmap(actual);
  ASSERT_TRUE(codec->readPixels(pixmap.info(), pixmap.writablePixels()));
  {
    // RenderMaskedLayer locks its own device; reference draws must not span rasterization calls.
    pag::DeviceLockScope deviceLock;
    ASSERT_TRUE(static_cast<bool>(deviceLock));
    auto expected = tgfx::Surface::Make(deviceLock.context(), codec->width(), codec->height());
    ASSERT_NE(expected, nullptr);
    expected->getCanvas()->translate(-bounds.left, -bounds.top);
    build.root->draw(expected->getCanvas());
    tgfx::Bitmap reference(codec->width(), codec->height(), false, false);
    tgfx::Pixmap referencePixels(reference);
    ASSERT_TRUE(expected->readPixels(referencePixels.info(), referencePixels.writablePixels()));
    EXPECT_EQ(referencePixels.info().byteSize(), pixmap.info().byteSize());
    EXPECT_EQ(std::memcmp(referencePixels.pixels(), pixmap.pixels(), pixmap.info().byteSize()), 0);
    EXPECT_NEAR(pixmap.getColor(80, 80).alpha, 0.5f, 0.01f);
  }

  auto localBounds = pagx::ComputeRasterizedLayerBoundsInSpace(target, parent);
  auto localData = pagx::RenderMaskedLayer(&gpu, build.root, target, parent, 1);
  ASSERT_NE(localData, nullptr);
  auto localCodec = tgfx::ImageCodec::MakeFrom(localData);
  ASSERT_NE(localCodec, nullptr);
  tgfx::Bitmap localBitmap(localCodec->width(), localCodec->height(), false, false);
  tgfx::Pixmap localPixels(localBitmap);
  ASSERT_TRUE(localCodec->readPixels(localPixels.info(), localPixels.writablePixels()));
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto localReference =
      tgfx::Surface::Make(deviceLock.context(), localCodec->width(), localCodec->height());
  ASSERT_NE(localReference, nullptr);
  localReference->getCanvas()->translate(-localBounds.left, -localBounds.top);
  parent->draw(localReference->getCanvas());
  tgfx::Bitmap localExpected(localCodec->width(), localCodec->height(), false, false);
  tgfx::Pixmap localExpectedPixels(localExpected);
  ASSERT_TRUE(
      localReference->readPixels(localExpectedPixels.info(), localExpectedPixels.writablePixels()));
  EXPECT_EQ(std::memcmp(localPixels.pixels(), localExpectedPixels.pixels(),
                        localPixels.info().byteSize()),
            0);
  EXPECT_EQ(target->parent(), parent);
  EXPECT_EQ(parent->getChildIndex(target), index);
}

PAGX_TEST(PAGXUtilsTest, BackdropCompositeClipStaysInsideExactBounds) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* background = doc->makeNode<pagx::Layer>("background");
  auto* backgroundRect = doc->makeNode<pagx::Rectangle>();
  backgroundRect->position = {50, 50};
  backgroundRect->size = {100, 100};
  auto* backgroundFill = doc->makeNode<pagx::Fill>();
  auto* backgroundColor = doc->makeNode<pagx::SolidColor>();
  backgroundColor->color = {1, 0, 0, 1};
  backgroundFill->color = backgroundColor;
  background->contents = {backgroundRect, backgroundFill};

  auto* target = doc->makeNode<pagx::Layer>("target");
  target->blendMode = pagx::BlendMode::Multiply;
  auto* targetRect = doc->makeNode<pagx::Rectangle>();
  targetRect->position = {50, 50};
  targetRect->size = {60, 60};
  auto* targetFill = doc->makeNode<pagx::Fill>();
  auto* targetColor = doc->makeNode<pagx::SolidColor>();
  targetColor->color = {0, 0, 1, 1};
  targetFill->color = targetColor;
  target->contents = {targetRect, targetFill};

  doc->layers = {background, target};
  doc->applyLayout();
  auto build = pagx::LayerBuilder::BuildWithMap(doc.get());
  ASSERT_NE(build.root, nullptr);
  auto runtimeTarget = build.getLayer(target);
  ASSERT_NE(runtimeTarget, nullptr);

  auto clipBounds = tgfx::Rect::MakeXYWH(30, 30, 40, 40);
  auto surfaceBounds = clipBounds;
  surfaceBounds.outset(2, 2);
  pagx::GPUContext gpu;
  auto data = pagx::RenderLayerCompositeWithBackdrop(&gpu, build.root, runtimeTarget, surfaceBounds,
                                                     clipBounds, 1.0f);
  ASSERT_NE(data, nullptr);
  auto codec = tgfx::ImageCodec::MakeFrom(data);
  ASSERT_NE(codec, nullptr);
  EXPECT_EQ(codec->width(), static_cast<int>(surfaceBounds.width()));
  EXPECT_EQ(codec->height(), static_cast<int>(surfaceBounds.height()));
  tgfx::Bitmap bitmap(codec->width(), codec->height(), false, false);
  tgfx::Pixmap pixmap(bitmap);
  ASSERT_TRUE(codec->readPixels(pixmap.info(), pixmap.writablePixels()));
  auto interior = pixmap.getColor(codec->width() / 2, codec->height() / 2);
  EXPECT_GT(interior.alpha, 0.99f);
  auto outside = pixmap.getColor(codec->width() - 1, codec->height() - 1);
  EXPECT_LE(outside.alpha, 0.01f);
}

PAGX_TEST(PAGXUtilsTest, SVGExportPreservesDepthWithoutPerspective) {
  const std::string xml =
      "<pagx width=\"100\" height=\"100\"><Layer preserve3D=\"true\">"
      "<Layer z=\"100\"><Rectangle position=\"50,50\" size=\"100,100\"/>"
      "<Fill color=\"#FF0000\"/></Layer>"
      "<Layer><Rectangle position=\"50,50\" size=\"100,100\"/>"
      "<Fill color=\"#0000FF\"/></Layer></Layer></pagx>";
  auto original = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(original, nullptr);
  auto features = pagx::ProbeLayerFeaturesForSVG(original->layers[0]);
  EXPECT_TRUE(features.hasPreserve3D);
  EXPECT_FALSE(features.hasPerspectiveTransform);
  EXPECT_TRUE(features.needsRasterization());
  auto svg = pagx::SVGExporter::ToSVG(*original);
  ASSERT_NE(svg.find("data:image/png;base64,"), std::string::npos);
  auto imported = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(imported, nullptr);
  imported->applyLayout();
  // The export owns its layout products, so the source document measures itself.
  original->applyLayout();
  auto originalRoot = pagx::LayerBuilder::Build(original.get());
  auto importedRoot = pagx::LayerBuilder::Build(imported.get());
  ASSERT_NE(originalRoot, nullptr);
  ASSERT_NE(importedRoot, nullptr);
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();
  auto reference = tgfx::Surface::Make(context, 100, 100);
  auto actual = tgfx::Surface::Make(context, 100, 100);
  ASSERT_NE(reference, nullptr);
  ASSERT_NE(actual, nullptr);
  originalRoot->draw(reference->getCanvas());
  importedRoot->draw(actual->getCanvas());
  EXPECT_FLOAT_EQ(reference->getColor(50, 50).red, 1);
  EXPECT_FLOAT_EQ(actual->getColor(50, 50).red, 1);
  EXPECT_FLOAT_EQ(actual->getColor(50, 50).blue, 0);
}

PAGX_TEST(PAGXUtilsTest, SVGExportPreservesShared3DProjection) {
  const std::string xml =
      "<pagx width=\"240\" height=\"240\">"
      "<Layer x=\"20\" y=\"30\" alpha=\"0.5\" perspective=\"500\" preserve3D=\"true\">"
      "<Layer z=\"200\"><Rectangle position=\"50,50\" size=\"100,100\"/>"
      "<Fill color=\"#FF0000\"/></Layer></Layer></pagx>";
  auto original = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(original, nullptr);
  auto svg = pagx::SVGExporter::ToSVG(*original);
  ASSERT_NE(svg.find("data:image/png;base64,"), std::string::npos);
  auto imported = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(imported, nullptr);
  imported->applyLayout();
  // The export owns its layout products, so the source document measures itself.
  original->applyLayout();
  auto originalRoot = pagx::LayerBuilder::Build(original.get());
  auto importedRoot = pagx::LayerBuilder::Build(imported.get());
  ASSERT_NE(originalRoot, nullptr);
  ASSERT_NE(importedRoot, nullptr);
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();
  auto reference = tgfx::Surface::Make(context, 240, 240);
  auto actual = tgfx::Surface::Make(context, 240, 240);
  ASSERT_NE(reference, nullptr);
  ASSERT_NE(actual, nullptr);
  originalRoot->draw(reference->getCanvas());
  importedRoot->draw(actual->getCanvas());
  EXPECT_NEAR(reference->getColor(190, 200).alpha, 0.5f, 0.01f);
  EXPECT_NEAR(actual->getColor(190, 200).alpha, reference->getColor(190, 200).alpha, 0.01f);
  EXPECT_FLOAT_EQ(reference->getColor(210, 230).alpha, 0);
  EXPECT_FLOAT_EQ(actual->getColor(210, 230).alpha, 0);
}

PAGX_TEST(PAGXUtilsTest, RasterLayerPreservesMaskScrollRectAndAlpha) {
  const std::string xml =
      "<pagx width=\"100\" height=\"100\">"
      "<Layer id=\"m\" visible=\"false\"><Rectangle position=\"25,25\" size=\"50,50\"/>"
      "<Fill color=\"#FFFFFF\"/></Layer>"
      "<Layer id=\"L\" x=\"20\" alpha=\"0.5\" mask=\"@m\" scrollRect=\"0,0,60,60\">"
      "<Rectangle position=\"50,50\" size=\"100,100\"/><Fill color=\"#FF0000\"/>"
      "</Layer></pagx>";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  doc->applyLayout();
  auto build = pagx::LayerBuilder::BuildWithMap(doc.get());
  ASSERT_NE(build.root, nullptr);
  auto* layer = static_cast<pagx::Layer*>(doc->findNode("L"));
  auto target = build.getLayer(layer);
  ASSERT_NE(target, nullptr);
  auto bounds = pagx::ComputeRasterizedLayerBounds(build.root, target);
  pagx::GPUContext gpu;
  auto data = pagx::RenderMaskedLayer(&gpu, build.root, target, 1);
  ASSERT_NE(data, nullptr);
  auto codec = tgfx::ImageCodec::MakeFrom(data);
  ASSERT_NE(codec, nullptr);
  tgfx::Bitmap actual(codec->width(), codec->height(), false, false);
  tgfx::Pixmap actualPixels(actual);
  ASSERT_TRUE(codec->readPixels(actualPixels.info(), actualPixels.writablePixels()));
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto expected = tgfx::Surface::Make(deviceLock.context(), codec->width(), codec->height());
  ASSERT_NE(expected, nullptr);
  expected->getCanvas()->translate(-bounds.left, -bounds.top);
  build.root->draw(expected->getCanvas());
  tgfx::Bitmap reference(codec->width(), codec->height(), false, false);
  tgfx::Pixmap referencePixels(reference);
  ASSERT_TRUE(expected->readPixels(referencePixels.info(), referencePixels.writablePixels()));
  EXPECT_EQ(
      std::memcmp(actualPixels.pixels(), referencePixels.pixels(), actualPixels.info().byteSize()),
      0);
}

PAGX_TEST(PAGXUtilsTest, Matrix3DReflectionMidpointRemainsContinuous) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();

  pagx::Matrix3DComponents firstComponents = {};
  firstComponents.rotation[2] = 20;
  firstComponents.scale[1] = 2;
  firstComponents.translate[0] = 150;
  firstComponents.translate[1] = 100;
  pagx::Matrix3DComponents secondComponents = firstComponents;
  secondComponents.rotation[2] = 110;
  secondComponents.scale[0] = -1;
  secondComponents.scale[1] = 3;
  pagx::Matrix3D first = {};
  pagx::Matrix3D second = {};
  ASSERT_TRUE(pagx::ComposeMatrix3DComponents(firstComponents, &first));
  ASSERT_TRUE(pagx::ComposeMatrix3DComponents(secondComponents, &second));
  auto before = pagx::LerpMatrix3D(first, second, 0.499999);
  auto midpoint = pagx::LerpMatrix3D(first, second, 0.5);
  auto after = pagx::LerpMatrix3D(first, second, 0.500001);
  EXPECT_FALSE(pagx::IsInvertibleMatrix3D(midpoint));
  EXPECT_TRUE(pagx::IsFiniteMatrix3D(midpoint));
  for (int i = 0; i < 16; ++i) {
    EXPECT_NEAR(midpoint.values[i], (before.values[i] + after.values[i]) * 0.5f, 0.0001f);
  }

  auto doc = pagx::PAGXDocument::Make(300, 300);
  auto* layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {25, 25};
  rect->size = {50, 50};
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {1, 0, 0, 1};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = color;
  layer->contents = {rect, fill};
  doc->applyLayout();
  auto build = pagx::LayerBuilder::BuildWithMap(doc.get());
  ASSERT_NE(build.root, nullptr);
  ASSERT_TRUE(build.binding.apply(layer, "matrix3D", midpoint, 1));
  // Whether a singular matrix draws anything is up to the backend (Metal draws nothing while
  // SwiftShader rasterizes the degenerate quad), so only check the draw does not crash.
  auto surface = tgfx::Surface::Make(context, 300, 300);
  ASSERT_NE(surface, nullptr);
  build.root->draw(surface->getCanvas());
  tgfx::Bitmap pixels(300, 300, false, false);
  tgfx::Pixmap pixmap(pixels);
  EXPECT_TRUE(surface->readPixels(pixmap.info(), pixmap.writablePixels()));
}

PAGX_TEST(PAGXUtilsTest, MatrixWriteKeepsNormalizedZ) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();

  const std::string xml =
      "<pagx width=\"160\" height=\"160\">"
      "<Layer perspective=\"500\" preserve3D=\"true\"><Layer id=\"L\">"
      "<Rectangle position=\"50,50\" size=\"100,100\"/><Fill color=\"#FF0000\"/>"
      "</Layer></Layer></pagx>";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  doc->applyLayout();
  auto* layer = static_cast<pagx::Layer*>(doc->findNode("L"));
  ASSERT_NE(layer, nullptr);
  auto build = pagx::LayerBuilder::BuildWithMap(doc.get());
  ASSERT_NE(build.root, nullptr);
  pagx::Matrix3D pose = {};
  for (int i = 0; i < 16; ++i) {
    pose.values[i] *= 2;
  }
  pose.values[14] = 60;
  ASSERT_TRUE(build.binding.apply(layer, "matrix3D", pose, 1));
  pagx::KeyValue z;
  ASSERT_TRUE(build.binding.read(layer, "z", &z));
  EXPECT_FLOAT_EQ(std::get<float>(z), 30);
  auto reference = tgfx::Surface::Make(context, 160, 160);
  ASSERT_NE(reference, nullptr);
  build.root->draw(reference->getCanvas());
  ASSERT_TRUE(build.binding.apply(layer, "matrix", pagx::Matrix::Identity(), 1));
  ASSERT_TRUE(build.binding.read(layer, "z", &z));
  EXPECT_FLOAT_EQ(std::get<float>(z), 30);
  auto actual = tgfx::Surface::Make(context, 160, 160);
  ASSERT_NE(actual, nullptr);
  build.root->draw(actual->getCanvas());
  tgfx::Bitmap referenceBitmap(160, 160, false, false);
  tgfx::Bitmap actualBitmap(160, 160, false, false);
  tgfx::Pixmap referencePixels(referenceBitmap);
  tgfx::Pixmap actualPixels(actualBitmap);
  ASSERT_TRUE(reference->readPixels(referencePixels.info(), referencePixels.writablePixels()));
  ASSERT_TRUE(actual->readPixels(actualPixels.info(), actualPixels.writablePixels()));
  EXPECT_EQ(std::memcmp(referencePixels.pixels(), actualPixels.pixels(),
                        referencePixels.info().byteSize()),
            0);
}

PAGX_TEST(PAGXUtilsTest, SingularZScaleKeepsPlanarPixels) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto* context = deviceLock.context();

  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  doc->layers.push_back(layer);
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {100, 100};
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {1, 0, 0, 1};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = color;
  layer->contents = {rect, fill};
  doc->applyLayout();
  auto build = pagx::LayerBuilder::BuildWithMap(doc.get());
  ASSERT_NE(build.root, nullptr);
  pagx::Matrix3D first = {};
  pagx::Matrix3D second = {};
  second.values[10] = -1;
  auto pose = pagx::LerpMatrix3D(first, second, 0.5);
  EXPECT_FALSE(pagx::IsInvertibleMatrix3D(pose));
  ASSERT_TRUE(build.binding.apply(layer, "matrix3D", pose, 1));
  auto surface = tgfx::Surface::Make(context, 100, 100);
  ASSERT_NE(surface, nullptr);
  build.root->draw(surface->getCanvas());
  EXPECT_FLOAT_EQ(surface->getColor(50, 50).alpha, 1);
  pose.values[0] = 0;
  ASSERT_TRUE(build.binding.apply(layer, "matrix3D", pose, 1));
  surface->getCanvas()->clear();
  build.root->draw(surface->getCanvas());
  EXPECT_FLOAT_EQ(surface->getColor(50, 50).alpha, 0);
}

// ---------------------------------------------------------------------------
// CollectFillStroke
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, CollectFillStroke_Empty) {
  std::vector<pagx::Element*> contents;
  auto info = pagx::CollectFillStroke(contents);
  EXPECT_EQ(info.fill, nullptr);
  EXPECT_EQ(info.stroke, nullptr);
  EXPECT_EQ(info.textBox, nullptr);
}

PAGX_TEST(PAGXUtilsTest, CollectFillStroke_FillOnly) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto fill = doc->makeNode<pagx::Fill>();
  std::vector<pagx::Element*> contents = {fill};
  auto info = pagx::CollectFillStroke(contents);
  EXPECT_EQ(info.fill, fill);
  EXPECT_EQ(info.stroke, nullptr);
  EXPECT_EQ(info.textBox, nullptr);
}

PAGX_TEST(PAGXUtilsTest, CollectFillStroke_StrokeOnly) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto stroke = doc->makeNode<pagx::Stroke>();
  std::vector<pagx::Element*> contents = {stroke};
  auto info = pagx::CollectFillStroke(contents);
  EXPECT_EQ(info.fill, nullptr);
  EXPECT_EQ(info.stroke, stroke);
  EXPECT_EQ(info.textBox, nullptr);
}

PAGX_TEST(PAGXUtilsTest, CollectFillStroke_AllTypes) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto fill = doc->makeNode<pagx::Fill>();
  auto stroke = doc->makeNode<pagx::Stroke>();
  auto textBox = doc->makeNode<pagx::TextBox>();
  std::vector<pagx::Element*> contents = {fill, stroke, textBox};
  auto info = pagx::CollectFillStroke(contents);
  EXPECT_EQ(info.fill, fill);
  EXPECT_EQ(info.stroke, stroke);
  EXPECT_EQ(info.textBox, textBox);
}

PAGX_TEST(PAGXUtilsTest, CollectFillStroke_FirstOfEachType) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto fill1 = doc->makeNode<pagx::Fill>();
  auto fill2 = doc->makeNode<pagx::Fill>();
  auto stroke1 = doc->makeNode<pagx::Stroke>();
  auto stroke2 = doc->makeNode<pagx::Stroke>();
  std::vector<pagx::Element*> contents = {fill1, stroke1, fill2, stroke2};
  auto info = pagx::CollectFillStroke(contents);
  EXPECT_EQ(info.fill, fill1);
  EXPECT_EQ(info.stroke, stroke1);
}

// ---------------------------------------------------------------------------
// BuildLayerMatrix
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, BuildLayerMatrix_Identity) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  auto m = pagx::BuildLayerMatrix(layer);
  EXPECT_TRUE(m.isIdentity());
}

PAGX_TEST_PRIVATE(PAGXUtilsTest, BuildLayerMatrix_WithPosition) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
    auto doc = pagx::PAGXDocument::Make(100, 100);
    auto layer = doc->makeNode<pagx::Layer>();
    layer->x = 10.0f;
    layer->y = 20.0f;
    // BuildLayerMatrix consumes the layout-resolved renderPosition(); run the layer's measure
    // pass so the authored x/y propagate into preferredX/Y (and therefore layoutBounds()).
    layer->updateSize(nullptr);
    auto m = pagx::BuildLayerMatrix(layer);
    EXPECT_FLOAT_EQ(m.tx, 10.0f);
    EXPECT_FLOAT_EQ(m.ty, 20.0f);
  )
  // clang-format on
}

PAGX_TEST(PAGXUtilsTest, BuildLayerMatrix_AddsAuthoredPositionToGeneratedLayout) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  layer->x = 20;
  layer->y = 10;
  layer->setLayoutPosition(nullptr, 100, 30);
  auto m = pagx::BuildLayerMatrix(layer);
  EXPECT_FLOAT_EQ(m.tx, 120);
  EXPECT_FLOAT_EQ(m.ty, 40);
}

PAGX_TEST(PAGXUtilsTest, BuildLayerMatrix_MatrixOverridesAuthoredPositionButKeepsLayoutPosition) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  layer->matrix = pagx::Matrix::Translate(3.0f, 4.0f) * pagx::Matrix::Scale(2.0f, 3.0f);
  layer->x = 5.0f;
  layer->y = 7.0f;
  auto authoredMatrix = pagx::BuildLayerMatrix(layer);
  EXPECT_FLOAT_EQ(authoredMatrix.a, 2.0f);
  EXPECT_FLOAT_EQ(authoredMatrix.d, 3.0f);
  EXPECT_FLOAT_EQ(authoredMatrix.tx, 3.0f);
  EXPECT_FLOAT_EQ(authoredMatrix.ty, 4.0f);

  layer->setLayoutPosition(nullptr, 11.0f, 13.0f);
  auto generatedPositionMatrix = pagx::BuildLayerMatrix(layer);
  EXPECT_FLOAT_EQ(generatedPositionMatrix.a, 2.0f);
  EXPECT_FLOAT_EQ(generatedPositionMatrix.d, 3.0f);
  EXPECT_FLOAT_EQ(generatedPositionMatrix.tx, 14.0f);
  EXPECT_FLOAT_EQ(generatedPositionMatrix.ty, 17.0f);
}

PAGX_TEST(PAGXUtilsTest, BuildLayerMatrix_TransformComponents) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  layer->x = 10;
  layer->y = 20;
  layer->rotationZ = 90;
  layer->scaleX = 2;
  layer->setLayoutPosition(nullptr, 30, 40);
  auto m = pagx::BuildLayerMatrix(layer);
  EXPECT_NEAR(m.a, 0, 1.0e-6f);
  EXPECT_NEAR(m.b, 2, 1.0e-6f);
  EXPECT_NEAR(m.c, -1, 1.0e-6f);
  EXPECT_NEAR(m.d, 0, 1.0e-6f);
  EXPECT_FLOAT_EQ(m.tx, 40);
  EXPECT_FLOAT_EQ(m.ty, 60);
  EXPECT_TRUE(pagx::HasLayerTransformComponents(layer));
  layer->matrix = pagx::Matrix::Translate(5, 6);
  m = pagx::BuildLayerMatrix(layer);
  EXPECT_FLOAT_EQ(m.a, 1);
  EXPECT_FLOAT_EQ(m.tx, 35);
}

// P(500) * T(50, 0, -500) has the w row [0, 0, -1/500, 2], so points on the z=0 plane are divided
// by the constant w = 2 before the layout position is added.
PAGX_TEST(PAGXUtilsTest, BuildLayerMatrix_PerspectiveWithZDividesByW) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  layer->x = 50;
  layer->z = -500;
  layer->perspective = 500;
  layer->setLayoutPosition(nullptr, 10, 20);
  auto m = pagx::BuildLayerMatrix(layer);
  EXPECT_FLOAT_EQ(m.a, 0.5f);
  EXPECT_FLOAT_EQ(m.b, 0);
  EXPECT_FLOAT_EQ(m.c, 0);
  EXPECT_FLOAT_EQ(m.d, 0.5f);
  EXPECT_FLOAT_EQ(m.tx, 35);
  EXPECT_FLOAT_EQ(m.ty, 20);
}

// The renderer ignores a non-finite matrix, so the exporters must too instead of turning it into
// a degenerate affine.
PAGX_TEST(PAGXUtilsTest, BuildLayerMatrix_IgnoresNonFiniteMatrix) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  layer->x = 10;
  layer->y = 20;
  layer->matrix.a = std::nanf("");
  auto m = pagx::BuildLayerMatrix(layer);
  EXPECT_FLOAT_EQ(m.a, 1);
  EXPECT_FLOAT_EQ(m.d, 1);
  EXPECT_FLOAT_EQ(m.tx, 10);
  EXPECT_FLOAT_EQ(m.ty, 20);
}

PAGX_TEST_PRIVATE(PAGXUtilsTest, BuildLayerMatrix_OnlyXNonZero) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
    auto doc = pagx::PAGXDocument::Make(100, 100);
    auto layer = doc->makeNode<pagx::Layer>();
    layer->x = 15.0f;
    layer->updateSize(nullptr);
    auto m = pagx::BuildLayerMatrix(layer);
    EXPECT_FLOAT_EQ(m.tx, 15.0f);
    EXPECT_FLOAT_EQ(m.ty, 0.0f);
  )
  // clang-format on
}

// ---------------------------------------------------------------------------
// BuildGroupMatrix
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, BuildGroupMatrix_Identity) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto group = doc->makeNode<pagx::Group>();
  auto m = pagx::BuildGroupMatrix(group);
  EXPECT_TRUE(m.isIdentity());
}

PAGX_TEST_PRIVATE(PAGXUtilsTest, BuildGroupMatrix_PositionOnly) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
    auto doc = pagx::PAGXDocument::Make(100, 100);
    auto group = doc->makeNode<pagx::Group>();
    group->position = {50.0f, 30.0f};
    // BuildGroupMatrix translates by renderPosition(); run the group's measure pass so the
    // authored position propagates into preferredX/Y (and therefore layoutBounds()).
    group->updateSize(nullptr);
    auto m = pagx::BuildGroupMatrix(group);
    EXPECT_FLOAT_EQ(m.tx, 50.0f);
    EXPECT_FLOAT_EQ(m.ty, 30.0f);
  )
  // clang-format on
}

PAGX_TEST(PAGXUtilsTest, BuildGroupMatrix_ScaleOnly) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto group = doc->makeNode<pagx::Group>();
  group->scale = {2.0f, 3.0f};
  auto m = pagx::BuildGroupMatrix(group);
  EXPECT_FLOAT_EQ(m.a, 2.0f);
  EXPECT_FLOAT_EQ(m.d, 3.0f);
}

PAGX_TEST(PAGXUtilsTest, BuildGroupMatrix_RotationOnly) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto group = doc->makeNode<pagx::Group>();
  group->rotation = 90.0f;
  auto m = pagx::BuildGroupMatrix(group);
  auto expected = pagx::Matrix::Rotate(90.0f);
  EXPECT_NEAR(m.a, expected.a, 1e-5f);
  EXPECT_NEAR(m.b, expected.b, 1e-5f);
  EXPECT_NEAR(m.c, expected.c, 1e-5f);
  EXPECT_NEAR(m.d, expected.d, 1e-5f);
}

PAGX_TEST(PAGXUtilsTest, BuildGroupMatrix_AnchorOnly) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto group = doc->makeNode<pagx::Group>();
  group->anchor = {25.0f, 25.0f};
  auto m = pagx::BuildGroupMatrix(group);
  EXPECT_FLOAT_EQ(m.tx, -25.0f);
  EXPECT_FLOAT_EQ(m.ty, -25.0f);
}

PAGX_TEST(PAGXUtilsTest, BuildGroupMatrix_SkewOnly) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto group = doc->makeNode<pagx::Group>();
  group->skew = 30.0f;
  auto m = pagx::BuildGroupMatrix(group);
  EXPECT_FALSE(m.isIdentity());
  // Lock the sign convention. The native renderer (ShapeRenderer::SkewFromAxis) feeds
  // `DegreesToRadians(-skew)` into the shear matrix; with skewAxis=0 and a positive `skew`,
  // the resulting m.c is tan(-skew) < 0. SVG/PPT/HTML all share the same convention. A
  // regression that flips back to `+skew` (the legacy convention) would make m.c positive and
  // produce shear in the opposite direction — visually obvious in renders but invisible to
  // !isIdentity() alone, so assert the sign explicitly.
  EXPECT_LT(m.c, 0.0f);
  constexpr float kRad = static_cast<float>(M_PI) / 180.0f;
  EXPECT_NEAR(m.c, std::tan(-group->skew * kRad), 1e-5f);
}

PAGX_TEST_PRIVATE(PAGXUtilsTest, BuildGroupMatrix_AnchorPositionScaleRotation) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
    auto doc = pagx::PAGXDocument::Make(100, 100);
    auto group = doc->makeNode<pagx::Group>();
    group->anchor = {10.0f, 10.0f};
    group->position = {100.0f, 100.0f};
    group->scale = {2.0f, 2.0f};
    group->rotation = 45.0f;
    group->updateSize(nullptr);
    auto m = pagx::BuildGroupMatrix(group);
    EXPECT_FLOAT_EQ(m.tx, 100.0f);
    EXPECT_FLOAT_EQ(m.ty, 100.0f - 20.0f * std::sqrt(2.0f));
    EXPECT_FALSE(m.isIdentity());
  )
  // clang-format on
}

// ---------------------------------------------------------------------------
// GetPNGDimensions
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, GetPNGDimensions_ValidPNG) {
  // Minimal 1x1 PNG header (24 bytes needed)
  uint8_t png[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A,  // PNG signature
                   0x00, 0x00, 0x00, 0x0D,                          // IHDR chunk length
                   0x49, 0x48, 0x44, 0x52,                          // "IHDR"
                   0x00, 0x00, 0x00, 0x01,                          // width = 1
                   0x00, 0x00, 0x00, 0x01};                         // height = 1
  int w = 0, h = 0;
  EXPECT_TRUE(pagx::GetPNGDimensions(png, sizeof(png), &w, &h));
  EXPECT_EQ(w, 1);
  EXPECT_EQ(h, 1);
}

PAGX_TEST(PAGXUtilsTest, GetPNGDimensions_LargerSize) {
  uint8_t png[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00,
                   0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x01, 0x00,  // width = 256
                   0x00, 0x00, 0x00, 0x80};                                     // height = 128
  int w = 0, h = 0;
  EXPECT_TRUE(pagx::GetPNGDimensions(png, sizeof(png), &w, &h));
  EXPECT_EQ(w, 256);
  EXPECT_EQ(h, 128);
}

PAGX_TEST(PAGXUtilsTest, GetPNGDimensions_TooSmall) {
  uint8_t data[] = {0x89, 0x50, 0x4E, 0x47};
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetPNGDimensions(data, sizeof(data), &w, &h));
}

PAGX_TEST(PAGXUtilsTest, GetPNGDimensions_InvalidSignature) {
  uint8_t data[24] = {};
  data[0] = 0xFF;
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetPNGDimensions(data, sizeof(data), &w, &h));
}

PAGX_TEST(PAGXUtilsTest, GetPNGDimensions_ZeroWidth) {
  uint8_t png[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00,
                   0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x00,  // width = 0
                   0x00, 0x00, 0x00, 0x01};                                     // height = 1
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetPNGDimensions(png, sizeof(png), &w, &h));
}

PAGX_TEST(PAGXUtilsTest, GetPNGDimensions_ZeroHeight) {
  uint8_t png[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00,
                   0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01,  // width = 1
                   0x00, 0x00, 0x00, 0x00};                                     // height = 0
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetPNGDimensions(png, sizeof(png), &w, &h));
}

// ---------------------------------------------------------------------------
// GetJPEGDimensions
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, GetJPEGDimensions_TooSmall) {
  uint8_t data[] = {0xFF};
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetJPEGDimensions(data, sizeof(data), &w, &h));
}

PAGX_TEST(PAGXUtilsTest, GetJPEGDimensions_InvalidHeader) {
  uint8_t data[] = {0x00, 0x00};
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetJPEGDimensions(data, sizeof(data), &w, &h));
}

PAGX_TEST(PAGXUtilsTest, GetJPEGDimensions_ValidSOF0) {
  // Construct minimal JPEG with SOF0 marker
  uint8_t data[] = {
      0xFF, 0xD8,        // SOI
      0xFF, 0xC0,        // SOF0 marker
      0x00, 0x11,        // segment length = 17
      0x08,              // precision = 8 bits
      0x00, 0x64,        // height = 100
      0x00, 0xC8,        // width = 200
      0x03,              // number of components
      0x01, 0x11, 0x00,  // component 1
      0x02, 0x11, 0x01,  // component 2
      0x03, 0x11, 0x01,  // component 3
  };
  int w = 0, h = 0;
  EXPECT_TRUE(pagx::GetJPEGDimensions(data, sizeof(data), &w, &h));
  EXPECT_EQ(w, 200);
  EXPECT_EQ(h, 100);
}

PAGX_TEST(PAGXUtilsTest, GetJPEGDimensions_SOF2Progressive) {
  uint8_t data[] = {
      0xFF, 0xD8,  // SOI
      0xFF, 0xC2,  // SOF2 (progressive)
      0x00, 0x11,  // segment length
      0x08,        // precision
      0x00, 0x50,  // height = 80
      0x00, 0x60,  // width = 96
      0x03, 0x01, 0x11, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11, 0x01,
  };
  int w = 0, h = 0;
  EXPECT_TRUE(pagx::GetJPEGDimensions(data, sizeof(data), &w, &h));
  EXPECT_EQ(w, 96);
  EXPECT_EQ(h, 80);
}

PAGX_TEST(PAGXUtilsTest, GetJPEGDimensions_SkipsNonSOFSegments) {
  // APP0 marker followed by SOF0
  uint8_t data[] = {
      0xFF, 0xD8,        // SOI
      0xFF, 0xE0,        // APP0
      0x00, 0x04,        // segment length = 4 (includes length bytes)
      0x00, 0x00,        // dummy data
      0xFF, 0xC0,        // SOF0
      0x00, 0x11, 0x08,  // length + precision
      0x00, 0x30,        // height = 48
      0x00, 0x40,        // width = 64
      0x03, 0x01, 0x11, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11, 0x01,
  };
  int w = 0, h = 0;
  EXPECT_TRUE(pagx::GetJPEGDimensions(data, sizeof(data), &w, &h));
  EXPECT_EQ(w, 64);
  EXPECT_EQ(h, 48);
}

PAGX_TEST(PAGXUtilsTest, GetJPEGDimensions_HitsSOS) {
  // SOS marker before any SOF => no dimensions
  uint8_t data[] = {
      0xFF, 0xD8,  // SOI
      0xFF, 0xDA,  // SOS
      0x00, 0x04, 0x00, 0x00,
  };
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetJPEGDimensions(data, sizeof(data), &w, &h));
}

PAGX_TEST(PAGXUtilsTest, GetJPEGDimensions_HitsEOI) {
  uint8_t data[] = {
      0xFF, 0xD8,  // SOI
      0xFF, 0xD9,  // EOI
  };
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetJPEGDimensions(data, sizeof(data), &w, &h));
}

PAGX_TEST(PAGXUtilsTest, GetJPEGDimensions_InvalidMarkerByte) {
  uint8_t data[] = {
      0xFF, 0xD8,  // SOI
      0x00, 0xC0,  // invalid: first byte should be 0xFF
  };
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetJPEGDimensions(data, sizeof(data), &w, &h));
}

// ---------------------------------------------------------------------------
// IsJPEG
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, IsJPEG_Valid) {
  uint8_t data[] = {0xFF, 0xD8, 0xFF, 0xE0};
  EXPECT_TRUE(pagx::IsJPEG(data, sizeof(data)));
}

PAGX_TEST(PAGXUtilsTest, IsJPEG_TooSmall) {
  uint8_t data[] = {0xFF};
  EXPECT_FALSE(pagx::IsJPEG(data, sizeof(data)));
}

PAGX_TEST(PAGXUtilsTest, IsJPEG_InvalidFirstByte) {
  uint8_t data[] = {0x00, 0xD8};
  EXPECT_FALSE(pagx::IsJPEG(data, sizeof(data)));
}

PAGX_TEST(PAGXUtilsTest, IsJPEG_InvalidSecondByte) {
  uint8_t data[] = {0xFF, 0x00};
  EXPECT_FALSE(pagx::IsJPEG(data, sizeof(data)));
}

PAGX_TEST(PAGXUtilsTest, IsJPEG_EmptyBuffer) {
  EXPECT_FALSE(pagx::IsJPEG(nullptr, 0));
}

// ---------------------------------------------------------------------------
// DecomposeScale
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, DecomposeScale_Identity) {
  pagx::Matrix m = {};
  m.a = 1.0f;
  m.d = 1.0f;
  float sx = -1.0f;
  float sy = -1.0f;
  pagx::DecomposeScale(m, &sx, &sy);
  EXPECT_NEAR(sx, 1.0f, 1e-5f);
  EXPECT_NEAR(sy, 1.0f, 1e-5f);
}

PAGX_TEST(PAGXUtilsTest, DecomposeScale_UniformScale) {
  pagx::Matrix m = {};
  m.a = 2.0f;
  m.d = 2.0f;
  float sx = 0.0f;
  float sy = 0.0f;
  pagx::DecomposeScale(m, &sx, &sy);
  EXPECT_NEAR(sx, 2.0f, 1e-5f);
  EXPECT_NEAR(sy, 2.0f, 1e-5f);
}

PAGX_TEST(PAGXUtilsTest, DecomposeScale_NonUniformScale) {
  pagx::Matrix m = {};
  m.a = 3.0f;
  m.d = 5.0f;
  float sx = 0.0f;
  float sy = 0.0f;
  pagx::DecomposeScale(m, &sx, &sy);
  EXPECT_NEAR(sx, 3.0f, 1e-5f);
  EXPECT_NEAR(sy, 5.0f, 1e-5f);
}

PAGX_TEST(PAGXUtilsTest, DecomposeScale_Rotation90) {
  // 90-degree rotation: a=0, b=1, c=-1, d=0
  pagx::Matrix m = {};
  m.a = 0.0f;
  m.b = 1.0f;
  m.c = -1.0f;
  m.d = 0.0f;
  float sx = 0.0f;
  float sy = 0.0f;
  pagx::DecomposeScale(m, &sx, &sy);
  EXPECT_NEAR(sx, 1.0f, 1e-5f);
  EXPECT_NEAR(sy, 1.0f, 1e-5f);
}

PAGX_TEST(PAGXUtilsTest, DecomposeScale_RotatedAndScaled) {
  // Rotate 45 degrees and scale by 2.
  float c = std::cos(static_cast<float>(M_PI) / 4.0f) * 2.0f;
  float s = std::sin(static_cast<float>(M_PI) / 4.0f) * 2.0f;
  pagx::Matrix m = {};
  m.a = c;
  m.b = s;
  m.c = -s;
  m.d = c;
  float sx = 0.0f;
  float sy = 0.0f;
  pagx::DecomposeScale(m, &sx, &sy);
  EXPECT_NEAR(sx, 2.0f, 1e-5f);
  EXPECT_NEAR(sy, 2.0f, 1e-5f);
}

PAGX_TEST(PAGXUtilsTest, DecomposeScale_MirroredHorizontally) {
  // Horizontal mirror: a=-1, d=1.  sx is the magnitude of (a,b), sy stays positive.
  pagx::Matrix m = {};
  m.a = -1.0f;
  m.d = 1.0f;
  float sx = 0.0f;
  float sy = 0.0f;
  pagx::DecomposeScale(m, &sx, &sy);
  EXPECT_NEAR(sx, 1.0f, 1e-5f);
  EXPECT_NEAR(sy, 1.0f, 1e-5f);
}

PAGX_TEST(PAGXUtilsTest, DecomposeScale_Degenerate) {
  // A fully zero matrix collapses both axes; sx and sy should report zero.
  pagx::Matrix m = {};
  m.a = 0.0f;
  m.b = 0.0f;
  m.c = 0.0f;
  m.d = 0.0f;
  float sx = 1.0f;
  float sy = 1.0f;
  pagx::DecomposeScale(m, &sx, &sy);
  EXPECT_EQ(sx, 0.0f);
  EXPECT_EQ(sy, 0.0f);
}

// ---------------------------------------------------------------------------
// HasNonASCII
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, HasNonASCII_Empty) {
  EXPECT_FALSE(pagx::HasNonASCII(""));
}

PAGX_TEST(PAGXUtilsTest, HasNonASCII_PureASCII) {
  EXPECT_FALSE(pagx::HasNonASCII("Hello World 123!@#"));
}

PAGX_TEST(PAGXUtilsTest, HasNonASCII_WithUTF8) {
  EXPECT_TRUE(pagx::HasNonASCII("\xc3\xa9"));  // é
}

PAGX_TEST(PAGXUtilsTest, HasNonASCII_WithChinese) {
  EXPECT_TRUE(pagx::HasNonASCII("\xe4\xb8\xad\xe6\x96\x87"));  // 中文
}

PAGX_TEST(PAGXUtilsTest, HasNonASCII_HighByte) {
  std::string s(1, static_cast<char>(0x80));
  EXPECT_TRUE(pagx::HasNonASCII(s));
}

PAGX_TEST(PAGXUtilsTest, HasNonASCII_MaxASCII) {
  std::string s(1, static_cast<char>(127));
  EXPECT_FALSE(pagx::HasNonASCII(s));
}

// ---------------------------------------------------------------------------
// UTF8ToUTF16BEHex
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, UTF8ToUTF16BEHex_Empty) {
  EXPECT_EQ(pagx::UTF8ToUTF16BEHex(""), "");
}

PAGX_TEST(PAGXUtilsTest, UTF8ToUTF16BEHex_ASCII) {
  EXPECT_EQ(pagx::UTF8ToUTF16BEHex("A"), "0041");
  EXPECT_EQ(pagx::UTF8ToUTF16BEHex("AB"), "00410042");
}

PAGX_TEST(PAGXUtilsTest, UTF8ToUTF16BEHex_TwoByte) {
  // é = U+00E9, UTF-8: C3 A9
  EXPECT_EQ(pagx::UTF8ToUTF16BEHex("\xc3\xa9"), "00E9");
}

PAGX_TEST(PAGXUtilsTest, UTF8ToUTF16BEHex_ThreeByte) {
  // 中 = U+4E2D, UTF-8: E4 B8 AD
  EXPECT_EQ(pagx::UTF8ToUTF16BEHex("\xe4\xb8\xad"), "4E2D");
}

PAGX_TEST(PAGXUtilsTest, UTF8ToUTF16BEHex_FourByteSurrogatePair) {
  // 𝄞 = U+1D11E (Musical Symbol G Clef), UTF-8: F0 9D 84 9E
  // UTF-16 surrogate pair: D834 DD1E
  EXPECT_EQ(pagx::UTF8ToUTF16BEHex("\xf0\x9d\x84\x9e"), "D834DD1E");
}

PAGX_TEST(PAGXUtilsTest, UTF8ToUTF16BEHex_Mixed) {
  // "A中" = U+0041 U+4E2D
  EXPECT_EQ(pagx::UTF8ToUTF16BEHex("A\xe4\xb8\xad"), "00414E2D");
}

// ---------------------------------------------------------------------------
// StripQuotes
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, StripQuotes_Quoted) {
  EXPECT_EQ(pagx::StripQuotes("\"hello\""), "hello");
}

PAGX_TEST(PAGXUtilsTest, StripQuotes_NotQuoted) {
  EXPECT_EQ(pagx::StripQuotes("hello"), "hello");
}

PAGX_TEST(PAGXUtilsTest, StripQuotes_Empty) {
  EXPECT_EQ(pagx::StripQuotes(""), "");
}

PAGX_TEST(PAGXUtilsTest, StripQuotes_SingleQuote) {
  EXPECT_EQ(pagx::StripQuotes("\""), "\"");
}

PAGX_TEST(PAGXUtilsTest, StripQuotes_EmptyQuoted) {
  EXPECT_EQ(pagx::StripQuotes("\"\""), "");
}

PAGX_TEST(PAGXUtilsTest, StripQuotes_OnlyFrontQuote) {
  EXPECT_EQ(pagx::StripQuotes("\"hello"), "\"hello");
}

PAGX_TEST(PAGXUtilsTest, StripQuotes_OnlyBackQuote) {
  EXPECT_EQ(pagx::StripQuotes("hello\""), "hello\"");
}

PAGX_TEST(PAGXUtilsTest, StripQuotes_NestedQuotes) {
  EXPECT_EQ(pagx::StripQuotes("\"say \"hi\"\""), "say \"hi\"");
}

// ---------------------------------------------------------------------------
// DetectMaskFillRule
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, DetectMaskFillRule_DefaultWinding) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  EXPECT_EQ(pagx::DetectMaskFillRule(layer), pagx::FillRule::Winding);
}

PAGX_TEST(PAGXUtilsTest, DetectMaskFillRule_EvenOddInContents) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  auto fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  layer->contents.push_back(fill);
  EXPECT_EQ(pagx::DetectMaskFillRule(layer), pagx::FillRule::EvenOdd);
}

PAGX_TEST(PAGXUtilsTest, DetectMaskFillRule_WindingInContents) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  auto fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::Winding;
  layer->contents.push_back(fill);
  EXPECT_EQ(pagx::DetectMaskFillRule(layer), pagx::FillRule::Winding);
}

PAGX_TEST(PAGXUtilsTest, DetectMaskFillRule_EvenOddInChild) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto parent = doc->makeNode<pagx::Layer>();
  auto child = doc->makeNode<pagx::Layer>();
  auto fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  child->contents.push_back(fill);
  parent->children.push_back(child);
  EXPECT_EQ(pagx::DetectMaskFillRule(parent), pagx::FillRule::EvenOdd);
}

PAGX_TEST(PAGXUtilsTest, DetectMaskFillRule_NestedChildEvenOdd) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto parent = doc->makeNode<pagx::Layer>();
  auto child = doc->makeNode<pagx::Layer>();
  auto grandchild = doc->makeNode<pagx::Layer>();
  auto fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::EvenOdd;
  grandchild->contents.push_back(fill);
  child->children.push_back(grandchild);
  parent->children.push_back(child);
  EXPECT_EQ(pagx::DetectMaskFillRule(parent), pagx::FillRule::EvenOdd);
}

// ---------------------------------------------------------------------------
// GetImageData
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, GetImageData_NullImage) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  auto data = pagx::GetImageData(image);
  EXPECT_EQ(data, nullptr);
}

PAGX_TEST(PAGXUtilsTest, GetImageData_WithData) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  uint8_t raw[] = {1, 2, 3, 4};
  image->data = pagx::Data::MakeWithCopy(raw, sizeof(raw));
  auto data = pagx::GetImageData(image);
  ASSERT_NE(data, nullptr);
  EXPECT_EQ(data->size(), 4u);
}

PAGX_TEST(PAGXUtilsTest, GetImageData_WithEmptyFilePath) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  image->filePath = "";
  auto data = pagx::GetImageData(image);
  EXPECT_EQ(data, nullptr);
}

// ---------------------------------------------------------------------------
// GetImagePNGDimensions
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, GetImagePNGDimensions_WithData) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  uint8_t png[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00,
                   0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x10,  // width = 16
                   0x00, 0x00, 0x00, 0x20};                                     // height = 32
  image->data = pagx::Data::MakeWithCopy(png, sizeof(png));
  int w = 0, h = 0;
  EXPECT_TRUE(pagx::GetImagePNGDimensions(image, &w, &h));
  EXPECT_EQ(w, 16);
  EXPECT_EQ(h, 32);
}

PAGX_TEST(PAGXUtilsTest, GetImagePNGDimensions_UppercaseDataUriScheme) {
  uint8_t png[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00,
                   0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x10,  // width = 16
                   0x00, 0x00, 0x00, 0x20};                                     // height = 32
  auto uri = pagx::ImageDataUri(png, sizeof(png));
  ASSERT_EQ(uri.compare(0, 5, "data:"), 0);
  uri.replace(0, 5, "DATA:");
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  image->filePath = uri;
  int w = 0, h = 0;
  EXPECT_TRUE(pagx::GetImagePNGDimensions(image, &w, &h));
  EXPECT_EQ(w, 16);
  EXPECT_EQ(h, 32);
}

PAGX_TEST(PAGXUtilsTest, GetImagePNGDimensions_NeitherDataNorFile) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetImagePNGDimensions(image, &w, &h));
}

PAGX_TEST(PAGXUtilsTest, GetImagePNGDimensions_InvalidData) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  uint8_t raw[] = {0xFF, 0xD8, 0xFF, 0xE0};
  image->data = pagx::Data::MakeWithCopy(raw, sizeof(raw));
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetImagePNGDimensions(image, &w, &h));
}

// ---------------------------------------------------------------------------
// GetImageDimensions
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, GetImageDimensions_PNG) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  uint8_t png[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00,
                   0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x08,  // width = 8
                   0x00, 0x00, 0x00, 0x04};                                     // height = 4
  image->data = pagx::Data::MakeWithCopy(png, sizeof(png));
  int w = 0, h = 0;
  EXPECT_TRUE(pagx::GetImageDimensions(image, &w, &h));
  EXPECT_EQ(w, 8);
  EXPECT_EQ(h, 4);
}

PAGX_TEST(PAGXUtilsTest, GetImageDimensions_JPEG) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  uint8_t jpeg[] = {
      0xFF, 0xD8, 0xFF, 0xC0, 0x00, 0x11, 0x08, 0x00, 0x20, 0x00, 0x40,
      0x03, 0x01, 0x11, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11, 0x01,
  };
  image->data = pagx::Data::MakeWithCopy(jpeg, sizeof(jpeg));
  int w = 0, h = 0;
  EXPECT_TRUE(pagx::GetImageDimensions(image, &w, &h));
  EXPECT_EQ(w, 64);
  EXPECT_EQ(h, 32);
}

PAGX_TEST(PAGXUtilsTest, GetImageDimensions_NoData) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetImageDimensions(image, &w, &h));
}

// ---------------------------------------------------------------------------
// ComputeGlyphPaths
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, ComputeGlyphPaths_EmptyText) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto result = pagx::ComputeGlyphPaths(*text, 0, 0);
  EXPECT_TRUE(result.empty());
}

PAGX_TEST(PAGXUtilsTest, ComputeGlyphPaths_EmptyGlyphRun) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  text->glyphRuns.push_back(run);
  auto result = pagx::ComputeGlyphPaths(*text, 0, 0);
  EXPECT_TRUE(result.empty());
}

PAGX_TEST(PAGXUtilsTest, ComputeGlyphPaths_NullFont) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto run = doc->makeNode<pagx::GlyphRun>();
  run->glyphs = {1};
  text->glyphRuns.push_back(run);
  auto result = pagx::ComputeGlyphPaths(*text, 0, 0);
  EXPECT_TRUE(result.empty());
}

PAGX_TEST(PAGXUtilsTest, ComputeGlyphPaths_GlyphIDZero) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L10 0 L10 10 Z");
  glyph->advance = 10.0f;
  font->glyphs.push_back(glyph);
  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 1000.0f;
  run->glyphs = {0};
  text->glyphRuns.push_back(run);
  auto result = pagx::ComputeGlyphPaths(*text, 0, 0);
  EXPECT_TRUE(result.empty());
}

PAGX_TEST(PAGXUtilsTest, ComputeGlyphPaths_GlyphIDOutOfRange) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L10 0 L10 10 Z");
  glyph->advance = 10.0f;
  font->glyphs.push_back(glyph);
  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 1000.0f;
  run->glyphs = {5};
  text->glyphRuns.push_back(run);
  auto result = pagx::ComputeGlyphPaths(*text, 0, 0);
  EXPECT_TRUE(result.empty());
}

PAGX_TEST(PAGXUtilsTest, ComputeGlyphPaths_NullGlyphPath) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  auto glyph = doc->makeNode<pagx::Glyph>();
  font->glyphs.push_back(glyph);
  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 1000.0f;
  run->glyphs = {1};
  text->glyphRuns.push_back(run);
  auto result = pagx::ComputeGlyphPaths(*text, 0, 0);
  EXPECT_TRUE(result.empty());
}

PAGX_TEST(PAGXUtilsTest, ComputeGlyphPaths_EmptyGlyphPath) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  glyph->advance = 10.0f;
  font->glyphs.push_back(glyph);
  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 1000.0f;
  run->glyphs = {1};
  text->glyphRuns.push_back(run);
  auto result = pagx::ComputeGlyphPaths(*text, 0, 0);
  EXPECT_TRUE(result.empty());
}

PAGX_TEST(PAGXUtilsTest, ComputeGlyphPaths_SingleGlyphWithPositions) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L500 0 L500 700 L0 700 Z");
  glyph->advance = 500.0f;
  font->glyphs.push_back(glyph);

  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 20.0f;
  run->glyphs = {1};
  run->positions = {{10.0f, 5.0f}};
  text->glyphRuns.push_back(run);

  auto result = pagx::ComputeGlyphPaths(*text, 100.0f, 200.0f);
  ASSERT_EQ(result.size(), 1u);
  EXPECT_NE(result[0].pathData, nullptr);
  EXPECT_FLOAT_EQ(result[0].transform.tx, 110.0f);
  EXPECT_FLOAT_EQ(result[0].transform.ty, 205.0f);
}

PAGX_TEST(PAGXUtilsTest, ComputeGlyphPaths_WithXOffsets) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L500 0 L500 700 L0 700 Z");
  glyph->advance = 500.0f;
  font->glyphs.push_back(glyph);

  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 10.0f;
  run->glyphs = {1};
  run->xOffsets = {15.0f};
  text->glyphRuns.push_back(run);

  auto result = pagx::ComputeGlyphPaths(*text, 0, 0);
  ASSERT_EQ(result.size(), 1u);
  EXPECT_FLOAT_EQ(result[0].transform.tx, 15.0f);
}

PAGX_TEST(PAGXUtilsTest, ComputeGlyphPaths_DefaultPositioning) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto glyph1 = doc->makeNode<pagx::Glyph>();
  glyph1->path = doc->makeNode<pagx::PathData>();
  *glyph1->path = pagx::PathDataFromSVGString("M0 0 L500 0 L500 700 L0 700 Z");
  glyph1->advance = 500.0f;
  auto glyph2 = doc->makeNode<pagx::Glyph>();
  glyph2->path = doc->makeNode<pagx::PathData>();
  *glyph2->path = pagx::PathDataFromSVGString("M0 0 L400 0 L400 700 L0 700 Z");
  glyph2->advance = 400.0f;
  font->glyphs.push_back(glyph1);
  font->glyphs.push_back(glyph2);

  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 10.0f;
  run->glyphs = {1, 2};
  text->glyphRuns.push_back(run);

  auto result = pagx::ComputeGlyphPaths(*text, 0, 0);
  ASSERT_EQ(result.size(), 2u);
  EXPECT_FLOAT_EQ(result[0].transform.tx, 0.0f);
  float expectedSecondX = glyph1->advance * (10.0f / 1000.0f);
  EXPECT_FLOAT_EQ(result[1].transform.tx, expectedSecondX);
}

PAGX_TEST(PAGXUtilsTest, ComputeGlyphPaths_WithRotation) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L500 0 L500 700 L0 700 Z");
  glyph->advance = 500.0f;
  font->glyphs.push_back(glyph);

  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 20.0f;
  run->glyphs = {1};
  run->positions = {{0, 0}};
  run->rotations = {45.0f};
  text->glyphRuns.push_back(run);

  auto result = pagx::ComputeGlyphPaths(*text, 0, 0);
  ASSERT_EQ(result.size(), 1u);
  EXPECT_FALSE(result[0].transform.isIdentity());
}

PAGX_TEST(PAGXUtilsTest, ComputeGlyphPaths_WithScale) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L500 0 L500 700 L0 700 Z");
  glyph->advance = 500.0f;
  font->glyphs.push_back(glyph);

  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 20.0f;
  run->glyphs = {1};
  run->positions = {{0, 0}};
  run->scales = {{2.0f, 2.0f}};
  text->glyphRuns.push_back(run);

  auto result = pagx::ComputeGlyphPaths(*text, 0, 0);
  ASSERT_EQ(result.size(), 1u);
  EXPECT_FALSE(result[0].transform.isIdentity());
}

PAGX_TEST(PAGXUtilsTest, ComputeGlyphPaths_WithSkew) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L500 0 L500 700 L0 700 Z");
  glyph->advance = 500.0f;
  font->glyphs.push_back(glyph);

  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 20.0f;
  run->glyphs = {1};
  run->positions = {{0, 0}};
  run->skews = {30.0f};
  text->glyphRuns.push_back(run);

  auto result = pagx::ComputeGlyphPaths(*text, 0, 0);
  ASSERT_EQ(result.size(), 1u);
  EXPECT_FALSE(result[0].transform.isIdentity());
}

PAGX_TEST(PAGXUtilsTest, ComputeGlyphPaths_WithAnchors) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L500 0 L500 700 L0 700 Z");
  glyph->advance = 500.0f;
  font->glyphs.push_back(glyph);

  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 20.0f;
  run->glyphs = {1};
  run->positions = {{0, 0}};
  run->rotations = {45.0f};
  run->anchors = {{10.0f, 20.0f}};
  text->glyphRuns.push_back(run);

  auto result = pagx::ComputeGlyphPaths(*text, 0, 0);
  ASSERT_EQ(result.size(), 1u);
  EXPECT_FALSE(result[0].transform.isIdentity());
}

PAGX_TEST(PAGXUtilsTest, ComputeGlyphPaths_PositionWithXOffset) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L500 0 L500 700 L0 700 Z");
  glyph->advance = 500.0f;
  font->glyphs.push_back(glyph);

  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 20.0f;
  run->x = 10.0f;
  run->y = 5.0f;
  run->glyphs = {1};
  run->positions = {{20.0f, 30.0f}};
  run->xOffsets = {3.0f};
  text->glyphRuns.push_back(run);

  auto result = pagx::ComputeGlyphPaths(*text, 100.0f, 200.0f);
  ASSERT_EQ(result.size(), 1u);
  // posX = textPosX + run->x + positions[i].x + xOffsets[i] = 100 + 10 + 20 + 3 = 133
  // posY = textPosY + run->y + positions[i].y = 200 + 5 + 30 = 235
  EXPECT_FLOAT_EQ(result[0].transform.tx, 133.0f);
  EXPECT_FLOAT_EQ(result[0].transform.ty, 235.0f);
}

// ---------------------------------------------------------------------------
// ComputeGlyphRunTextBounds
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, ComputeGlyphRunTextBounds_EmptyText) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto bounds = pagx::ComputeGlyphRunTextBounds(*text);
  EXPECT_FLOAT_EQ(bounds.width, 0.0f);
  EXPECT_FLOAT_EQ(bounds.height, 0.0f);
}

// The advance-width span must run from the first glyph's pen origin to the last
// glyph's advance edge, NOT the (much wider) authored container width that a
// tool like ardot bakes into GlyphRun::bounds for centering. This is the exact
// regression that produced too-narrow CJK text boxes in the PPT native path.
PAGX_TEST(PAGXUtilsTest, ComputeGlyphRunTextBounds_AdvanceWidthIgnoresContainerBounds) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L1000 0 L1000 800 L0 800 Z");
  glyph->advance = 1000.0f;
  font->glyphs.push_back(glyph);

  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 72.0f;
  run->glyphs = {1, 1, 1};
  run->x = 248.0f;
  run->positions = {{0.0f, 0.0f}, {72.0f, 0.0f}, {144.0f, 0.0f}};
  // Authored container bounds are far wider than the ink (1000 vs the real
  // advance span) and carry the linebox height on y/height.
  run->bounds = pagx::Rect::MakeXYWH(0.0f, 0.0f, 1000.0f, 87.0f);
  text->glyphRuns.push_back(run);

  auto bounds = pagx::ComputeGlyphRunTextBounds(*text);
  // scale = 72/1000, advance px = 72. minX = run->x + positions[0].x = 248.
  // maxX = run->x + positions[2].x + advance = 248 + 144 + 72 = 464. width = 216.
  EXPECT_FLOAT_EQ(bounds.x, 248.0f);
  EXPECT_FLOAT_EQ(bounds.width, 216.0f);
  // Height comes from the authored linebox bounds, not the container width.
  EXPECT_FLOAT_EQ(bounds.y, 0.0f);
  EXPECT_FLOAT_EQ(bounds.height, 87.0f);
}

// GlyphID 0 (missing glyph) is skipped and does not contribute an advance,
// mirroring WalkGlyphs (there is no glyph entry to read an advance from). In the
// no-positions fallback the pen therefore only advances for rendered glyphs, so
// the width reflects the two real glyphs and not the skipped slot.
PAGX_TEST(PAGXUtilsTest, ComputeGlyphRunTextBounds_MissingGlyphSkipped) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L1000 0 L1000 1000 L0 1000 Z");
  glyph->advance = 1000.0f;
  font->glyphs.push_back(glyph);

  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 10.0f;
  run->glyphs = {1, 0, 1};  // gap in the middle
  run->bounds = pagx::Rect::MakeXYWH(0.0f, 0.0f, 40.0f, 12.0f);
  text->glyphRuns.push_back(run);

  auto bounds = pagx::ComputeGlyphRunTextBounds(*text);
  // advance px = 10. Glyph 0 pen at 0..10; glyph id 0 is skipped without
  // advancing; glyph 2 pen at 10..20. Rendered span = [0, 20]. width = 20.
  EXPECT_FLOAT_EQ(bounds.x, 0.0f);
  EXPECT_FLOAT_EQ(bounds.width, 20.0f);
}

// With no authored bounds the height falls back to the union of glyph path ink
// extents (mapped through the per-glyph transform), so hand-authored documents
// that never went through the layout/embed pass still get a usable box.
PAGX_TEST(PAGXUtilsTest, ComputeGlyphRunTextBounds_FallsBackToInkHeight) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  // Ink spans y in [-800, 0] in design space (ascender-negative-Y).
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L500 0 L500 -800 L0 -800 Z");
  glyph->advance = 500.0f;
  font->glyphs.push_back(glyph);

  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 10.0f;  // scale = 10/1000 = 0.01
  run->glyphs = {1};
  // No run->bounds: force the ink-height fallback.
  text->glyphRuns.push_back(run);

  auto bounds = pagx::ComputeGlyphRunTextBounds(*text);
  // Ink y in [-800, 0] * 0.01 = [-8, 0]. height = 8, top = -8.
  EXPECT_FLOAT_EQ(bounds.y, -8.0f);
  EXPECT_FLOAT_EQ(bounds.height, 8.0f);
  // width = advance * scale = 500 * 0.01 = 5.
  EXPECT_FLOAT_EQ(bounds.width, 5.0f);
}

// The horizontal span must union across all runs of a Text, using the first
// run that carries authored bounds for the height.
PAGX_TEST(PAGXUtilsTest, ComputeGlyphRunTextBounds_UnionsMultipleRuns) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L1000 0 L1000 1000 L0 1000 Z");
  glyph->advance = 1000.0f;
  font->glyphs.push_back(glyph);

  auto run1 = doc->makeNode<pagx::GlyphRun>();
  run1->font = font;
  run1->fontSize = 10.0f;  // advance px = 10
  run1->glyphs = {1};
  run1->x = 0.0f;
  run1->bounds = pagx::Rect::MakeXYWH(0.0f, 2.0f, 100.0f, 12.0f);
  text->glyphRuns.push_back(run1);

  auto run2 = doc->makeNode<pagx::GlyphRun>();
  run2->font = font;
  run2->fontSize = 10.0f;
  run2->glyphs = {1};
  run2->x = 50.0f;  // second run starts far to the right
  text->glyphRuns.push_back(run2);

  auto bounds = pagx::ComputeGlyphRunTextBounds(*text);
  // run1 span [0, 10], run2 span [50, 60]. Union width = 60 - 0 = 60.
  EXPECT_FLOAT_EQ(bounds.x, 0.0f);
  EXPECT_FLOAT_EQ(bounds.width, 60.0f);
  // Height/top taken from the first run carrying authored bounds.
  EXPECT_FLOAT_EQ(bounds.y, 2.0f);
  EXPECT_FLOAT_EQ(bounds.height, 12.0f);
}

// Null GlyphRun entries can occur in hand-authored in-memory documents. They
// must be ignored by both the horizontal span and vertical extent passes.
PAGX_TEST(PAGXUtilsTest, ComputeGlyphRunTextBounds_SkipsNullRuns) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto text = doc->makeNode<pagx::Text>();
  auto font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->advance = 1000.0f;
  font->glyphs.push_back(glyph);

  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 10.0f;
  run->glyphs = {1};
  run->x = 5.0f;
  run->bounds = pagx::Rect::MakeXYWH(0.0f, 2.0f, 20.0f, 12.0f);
  text->glyphRuns = {nullptr, run, nullptr};

  auto bounds = pagx::ComputeGlyphRunTextBounds(*text);
  EXPECT_FLOAT_EQ(bounds.x, 5.0f);
  EXPECT_FLOAT_EQ(bounds.width, 10.0f);
  EXPECT_FLOAT_EQ(bounds.y, 2.0f);
  EXPECT_FLOAT_EQ(bounds.height, 12.0f);
}

// ---------------------------------------------------------------------------
// GetPNGDimensionsFromPath (data URI variant)
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, GetPNGDimensionsFromPath_InvalidDataURI) {
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetPNGDimensionsFromPath("data:invalid", &w, &h));
}

PAGX_TEST(PAGXUtilsTest, GetPNGDimensionsFromPath_NonexistentFile) {
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetPNGDimensionsFromPath("/nonexistent/path.png", &w, &h));
}

// ---------------------------------------------------------------------------
// GetImageDPI (null/empty image data)
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, GetImageDPI_NullData) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  float dpiX = 0, dpiY = 0;
  EXPECT_FALSE(pagx::GetImageDPI(image, &dpiX, &dpiY));
}

PAGX_TEST(PAGXUtilsTest, GetImageDPI_EmptyData) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  image->data = pagx::Data::MakeWithCopy(nullptr, 0);
  float dpiX = 0, dpiY = 0;
  EXPECT_FALSE(pagx::GetImageDPI(image, &dpiX, &dpiY));
}

PAGX_TEST(PAGXUtilsTest, GetImageDPI_ValidPNG_WithpHYs) {
  // Minimal PNG with pHYs chunk specifying 96 DPI (3780 pixels/meter)
  // pixels_per_unit = 3780, unit = 1 (meter) → DPI = 3780 * 0.0254 ≈ 96.012
  uint8_t png[] = {
      0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A,  // PNG signature
      // IHDR chunk
      0x00, 0x00, 0x00, 0x0D,  // length = 13
      0x49, 0x48, 0x44, 0x52,  // "IHDR"
      0x00, 0x00, 0x00, 0x01,  // width = 1
      0x00, 0x00, 0x00, 0x01,  // height = 1
      0x08, 0x02,              // 8-bit RGB
      0x00, 0x00, 0x00,        // compression, filter, interlace
      0x00, 0x00, 0x00, 0x00,  // CRC (dummy)
      // pHYs chunk
      0x00, 0x00, 0x00, 0x09,  // length = 9
      0x70, 0x48, 0x59, 0x73,  // "pHYs"
      0x00, 0x00, 0x0E, 0xC4,  // X: 3780 pixels/meter
      0x00, 0x00, 0x0E, 0xC4,  // Y: 3780 pixels/meter
      0x01,                    // unit: meter
      0x00, 0x00, 0x00, 0x00,  // CRC (dummy)
  };
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  image->data = pagx::Data::MakeWithCopy(png, sizeof(png));
  float dpiX = 0, dpiY = 0;
  EXPECT_TRUE(pagx::GetImageDPI(image, &dpiX, &dpiY));
  EXPECT_NEAR(dpiX, 96.012f, 0.1f);
  EXPECT_NEAR(dpiY, 96.012f, 0.1f);
}

PAGX_TEST(PAGXUtilsTest, GetImageDPI_PNG_NopHYs) {
  // Minimal PNG without pHYs chunk → DPI not available
  uint8_t png[] = {
      0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A,  // PNG signature
      // IHDR chunk
      0x00, 0x00, 0x00, 0x0D,  // length = 13
      0x49, 0x48, 0x44, 0x52,  // "IHDR"
      0x00, 0x00, 0x00, 0x01,  // width = 1
      0x00, 0x00, 0x00, 0x01,  // height = 1
      0x08, 0x02,              // 8-bit RGB
      0x00, 0x00, 0x00,        // compression, filter, interlace
      0x00, 0x00, 0x00, 0x00,  // CRC (dummy)
      // IDAT chunk (trigger early exit)
      0x00, 0x00, 0x00, 0x00,  // length = 0
      0x49, 0x44, 0x41, 0x54,  // "IDAT"
      0x00, 0x00, 0x00, 0x00,  // CRC (dummy)
  };
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  image->data = pagx::Data::MakeWithCopy(png, sizeof(png));
  float dpiX = 0, dpiY = 0;
  EXPECT_FALSE(pagx::GetImageDPI(image, &dpiX, &dpiY));
}

PAGX_TEST(PAGXUtilsTest, GetImageDPI_PNG_pHYs_UnitNotMeter) {
  // pHYs with unit = 0 (unknown) → DPI not available
  uint8_t png[] = {
      0x89,
      0x50,
      0x4E,
      0x47,
      0x0D,
      0x0A,
      0x1A,
      0x0A,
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
      0x01,
      0x00,
      0x00,
      0x00,
      0x01,
      0x08,
      0x02,
      0x00,
      0x00,
      0x00,
      0x00,
      0x00,
      0x00,
      0x00,
      // pHYs chunk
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
      0x0E,
      0xC4,  // X: 3780
      0x00,
      0x00,
      0x0E,
      0xC4,  // Y: 3780
      0x00,  // unit: unknown (not meter)
      0x00,
      0x00,
      0x00,
      0x00,
  };
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  image->data = pagx::Data::MakeWithCopy(png, sizeof(png));
  float dpiX = 0, dpiY = 0;
  EXPECT_FALSE(pagx::GetImageDPI(image, &dpiX, &dpiY));
}

PAGX_TEST(PAGXUtilsTest, GetImageDPI_ValidJPEG_JFIF_DPI) {
  // JPEG with JFIF APP0 marker, units=1 (DPI), xDensity=72, yDensity=72
  uint8_t jpeg[] = {
      0xFF, 0xD8,                    // SOI
      0xFF, 0xE0,                    // APP0
      0x00, 0x10,                    // segment length = 16
      0x4A, 0x46, 0x49, 0x46, 0x00,  // "JFIF\0"
      0x01, 0x01,                    // version 1.1
      0x01,                          // units = 1 (DPI)
      0x00, 0x48,                    // xDensity = 72
      0x00, 0x48,                    // yDensity = 72
      0x00, 0x00,                    // thumbnail dims
  };
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  image->data = pagx::Data::MakeWithCopy(jpeg, sizeof(jpeg));
  float dpiX = 0, dpiY = 0;
  EXPECT_TRUE(pagx::GetImageDPI(image, &dpiX, &dpiY));
  EXPECT_FLOAT_EQ(dpiX, 72.0f);
  EXPECT_FLOAT_EQ(dpiY, 72.0f);
}

PAGX_TEST(PAGXUtilsTest, GetImageDPI_ValidJPEG_JFIF_DotPerCm) {
  // JPEG with JFIF APP0, units=2 (dots/cm), xDensity=28, yDensity=28 → 71.12 DPI
  uint8_t jpeg[] = {
      0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 0x4A, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01,
      0x02,        // units = 2 (dots per cm)
      0x00, 0x1C,  // xDensity = 28
      0x00, 0x1C,  // yDensity = 28
      0x00, 0x00,
  };
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  image->data = pagx::Data::MakeWithCopy(jpeg, sizeof(jpeg));
  float dpiX = 0, dpiY = 0;
  EXPECT_TRUE(pagx::GetImageDPI(image, &dpiX, &dpiY));
  EXPECT_NEAR(dpiX, 71.12f, 0.01f);
  EXPECT_NEAR(dpiY, 71.12f, 0.01f);
}

PAGX_TEST(PAGXUtilsTest, GetImageDPI_JPEG_NoJFIF) {
  // JPEG without JFIF APP0 → no DPI
  uint8_t jpeg[] = {
      0xFF, 0xD8, 0xFF, 0xDA,  // SOS immediately
      0x00, 0x04, 0x00, 0x00,
  };
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  image->data = pagx::Data::MakeWithCopy(jpeg, sizeof(jpeg));
  float dpiX = 0, dpiY = 0;
  EXPECT_FALSE(pagx::GetImageDPI(image, &dpiX, &dpiY));
}

PAGX_TEST(PAGXUtilsTest, GetImageDPI_JPEG_InvalidHeader) {
  uint8_t data[] = {0x00, 0x00, 0x00};
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  image->data = pagx::Data::MakeWithCopy(data, sizeof(data));
  float dpiX = 0, dpiY = 0;
  EXPECT_FALSE(pagx::GetImageDPI(image, &dpiX, &dpiY));
}

PAGX_TEST(PAGXUtilsTest, GetImageDPI_PNG_InvalidSignature) {
  uint8_t data[] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  image->data = pagx::Data::MakeWithCopy(data, sizeof(data));
  float dpiX = 0, dpiY = 0;
  EXPECT_FALSE(pagx::GetImageDPI(image, &dpiX, &dpiY));
}

PAGX_TEST(PAGXUtilsTest, GetImageDPI_PNG_pHYs_WrongLength) {
  // pHYs chunk with wrong length (not 9) → skip
  uint8_t png[] = {
      0x89,
      0x50,
      0x4E,
      0x47,
      0x0D,
      0x0A,
      0x1A,
      0x0A,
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
      0x01,
      0x00,
      0x00,
      0x00,
      0x01,
      0x08,
      0x02,
      0x00,
      0x00,
      0x00,
      0x00,
      0x00,
      0x00,
      0x00,
      // pHYs chunk with wrong length (5 instead of 9)
      0x00,
      0x00,
      0x00,
      0x05,
      0x70,
      0x48,
      0x59,
      0x73,
      0x00,
      0x00,
      0x0E,
      0xC4,  // partial data
      0x00,
      0x00,
      0x00,
      0x00,
      0x00,
  };
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  image->data = pagx::Data::MakeWithCopy(png, sizeof(png));
  float dpiX = 0, dpiY = 0;
  EXPECT_FALSE(pagx::GetImageDPI(image, &dpiX, &dpiY));
}

PAGX_TEST(PAGXUtilsTest, GetImageDPI_JPEG_JFIF_UnitZero) {
  // JPEG JFIF with units=0 (no DPI, just aspect ratio) → should return false
  uint8_t jpeg[] = {
      0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 0x4A, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01,
      0x00,        // units = 0 (no unit, aspect ratio only)
      0x00, 0x48,  // xDensity = 72
      0x00, 0x48,  // yDensity = 72
      0x00, 0x00,
  };
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  image->data = pagx::Data::MakeWithCopy(jpeg, sizeof(jpeg));
  float dpiX = 0, dpiY = 0;
  EXPECT_FALSE(pagx::GetImageDPI(image, &dpiX, &dpiY));
}

// ---------------------------------------------------------------------------
// GetImageData with file path
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, GetImageData_WithNonexistentFilePath) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  image->filePath = "/nonexistent/file/path.png";
  auto data = pagx::GetImageData(image);
  EXPECT_EQ(data, nullptr);
}

PAGX_TEST(PAGXUtilsTest, GetImageData_DataTakesPrecedenceOverFilePath) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  uint8_t raw[] = {10, 20, 30};
  image->data = pagx::Data::MakeWithCopy(raw, sizeof(raw));
  image->filePath = "/some/file.png";
  auto data = pagx::GetImageData(image);
  ASSERT_NE(data, nullptr);
  EXPECT_EQ(data->size(), 3u);
}

// ---------------------------------------------------------------------------
// GetPNGDimensionsFromPath with actual file
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, GetPNGDimensionsFromPath_TruncatedFile) {
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetPNGDimensionsFromPath("data:image/png;base64,AAAA", &w, &h));
}

// ---------------------------------------------------------------------------
// GetImagePNGDimensions with file path
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, GetImagePNGDimensions_WithNonexistentPath) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto image = doc->makeNode<pagx::Image>();
  image->filePath = "/nonexistent/path.png";
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetImagePNGDimensions(image, &w, &h));
}

// ---------------------------------------------------------------------------
// IsWebP
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, IsWebP_ValidRIFFWEBP) {
  uint8_t data[] = {'R', 'I', 'F', 'F', 0x00, 0x00, 0x00, 0x00, 'W', 'E', 'B', 'P'};
  EXPECT_TRUE(pagx::IsWebP(data, sizeof(data)));
}

PAGX_TEST(PAGXUtilsTest, IsWebP_TooSmall) {
  uint8_t data[] = {'R', 'I', 'F', 'F'};
  EXPECT_FALSE(pagx::IsWebP(data, sizeof(data)));
}

PAGX_TEST(PAGXUtilsTest, IsWebP_BadRIFF) {
  uint8_t data[] = {'R', 'I', 'F', 'X', 0x00, 0x00, 0x00, 0x00, 'W', 'E', 'B', 'P'};
  EXPECT_FALSE(pagx::IsWebP(data, sizeof(data)));
}

PAGX_TEST(PAGXUtilsTest, IsWebP_BadWEBPMagic) {
  uint8_t data[] = {'R', 'I', 'F', 'F', 0x00, 0x00, 0x00, 0x00, 'W', 'A', 'V', 'E'};
  EXPECT_FALSE(pagx::IsWebP(data, sizeof(data)));
}

// ---------------------------------------------------------------------------
// GetWebPDimensions
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, GetWebPDimensions_TooSmall) {
  uint8_t data[] = {'R', 'I', 'F', 'F'};
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetWebPDimensions(data, sizeof(data), &w, &h));
}

PAGX_TEST(PAGXUtilsTest, GetWebPDimensions_NotRIFF) {
  uint8_t data[20] = {};
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetWebPDimensions(data, sizeof(data), &w, &h));
}

PAGX_TEST(PAGXUtilsTest, GetWebPDimensions_LossyVP8) {
  // Minimal "lossy" WebP file: RIFF + size + WEBP + VP8\x20 chunk with the 10-byte VP8 frame
  // header. Width = ((0xC8 | (0x00 << 8)) & 0x3FFF) + 0 = 200, Height = 100.
  uint8_t data[] = {
      'R',  'I',  'F',  'F', 0x1A, 0x00, 0x00, 0x00,                          // chunk size
      'W',  'E',  'B',  'P', 'V',  'P',  '8',  ' ',  0x0E, 0x00, 0x00, 0x00,  // chunk size
      0x00, 0x00, 0x00,                                                       // 3 bytes preamble
      0x9D, 0x01, 0x2A,                                                       // start code
      0xC8, 0x00,  // width = 200 (low 14 bits)
      0x64, 0x00,  // height = 100
      0x00, 0x00,  // padding
  };
  int w = 0, h = 0;
  EXPECT_TRUE(pagx::GetWebPDimensions(data, sizeof(data), &w, &h));
  EXPECT_EQ(w, 200);
  EXPECT_EQ(h, 100);
}

PAGX_TEST(PAGXUtilsTest, GetWebPDimensions_LosslessVP8L) {
  // Width = (bits & 0x3FFF) + 1, Height = ((bits >> 14) & 0x3FFF) + 1
  // bits[0] = 0x63 (LSB byte of width-1), bits[1] = 0x00 → width = 0x63 + 1 = 100
  // (bits >> 14) needs bits[2] low bits set: place 0x32 in upper word so we get height=51
  // Let's encode width=100 (w-1=99=0x63), height=80 (h-1=79=0x4F)
  // bits = w-1 | (h-1 << 14) = 0x63 | (0x4F << 14) = 0x13C063
  uint8_t data[] = {
      'R',  'I',  'F',  'F',  0x1A, 0x00, 0x00, 0x00,                          // chunk size
      'W',  'E',  'B',  'P',  'V',  'P',  '8',  'L',  0x05, 0x00, 0x00, 0x00,  // chunk size
      0x2F,                                                                    // signature
      0x63, 0xC0, 0x13, 0x00,                                                  // bits little-endian
  };
  int w = 0, h = 0;
  EXPECT_TRUE(pagx::GetWebPDimensions(data, sizeof(data), &w, &h));
  EXPECT_EQ(w, 100);
  EXPECT_EQ(h, 80);
}

PAGX_TEST(PAGXUtilsTest, GetWebPDimensions_ExtendedVP8X) {
  // VP8X carries width-1 / height-1 stored as 24-bit little-endian values.
  // width=512 → w-1 = 0x1FF, height=256 → h-1 = 0xFF
  uint8_t data[] = {
      'R',  'I',  'F',  'F',  0x1E, 0x00, 0x00, 0x00,                          // chunk size
      'W',  'E',  'B',  'P',  'V',  'P',  '8',  'X',  0x0A, 0x00, 0x00, 0x00,  // chunk size
      0x00, 0x00, 0x00, 0x00,  // 4 bytes flags + reserved
      0xFF, 0x01, 0x00,        // width-1 = 0x0001FF = 511
      0xFF, 0x00, 0x00,        // height-1 = 0x0000FF = 255
  };
  int w = 0, h = 0;
  EXPECT_TRUE(pagx::GetWebPDimensions(data, sizeof(data), &w, &h));
  EXPECT_EQ(w, 512);
  EXPECT_EQ(h, 256);
}

PAGX_TEST(PAGXUtilsTest, GetWebPDimensions_UnsupportedChunk) {
  // RIFF/WEBP container but with an unknown chunk magic — should fail gracefully.
  uint8_t data[] = {
      'R', 'I', 'F', 'F', 0x1A, 0x00, 0x00, 0x00,                          // chunk size
      'W', 'E', 'B', 'P', 'F',  'O',  'O',  ' ',  0x10, 0x00, 0x00, 0x00,  // chunk size
      0,   0,   0,   0,   0,    0,    0,    0,    0,    0,    0,    0,     // padding
  };
  int w = 0, h = 0;
  EXPECT_FALSE(pagx::GetWebPDimensions(data, sizeof(data), &w, &h));
}

// ---------------------------------------------------------------------------
// EffectiveTextBoxWidth / Height
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, EffectiveTextBoxWidth_Explicit) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto box = doc->makeNode<pagx::TextBox>();
  box->width = 50.0f;
  EXPECT_FLOAT_EQ(pagx::EffectiveTextBoxWidth(box), 50.0f);
}

PAGX_TEST(PAGXUtilsTest, EffectiveTextBoxHeight_Explicit) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto box = doc->makeNode<pagx::TextBox>();
  box->height = 80.0f;
  EXPECT_FLOAT_EQ(pagx::EffectiveTextBoxHeight(box), 80.0f);
}

PAGX_TEST(PAGXUtilsTest, EffectiveTextBoxWidth_NaNUnresolved) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto box = doc->makeNode<pagx::TextBox>();
  // No explicit width, no resolved width => NaN.
  EXPECT_TRUE(std::isnan(pagx::EffectiveTextBoxWidth(box)));
}

PAGX_TEST(PAGXUtilsTest, EffectiveTextBoxHeight_NaNUnresolved) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto box = doc->makeNode<pagx::TextBox>();
  EXPECT_TRUE(std::isnan(pagx::EffectiveTextBoxHeight(box)));
}

PAGX_TEST(PAGXUtilsTest, EffectiveTextBoxSize_UsesResolvedDualEdgeFrame) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 300;
  layer->height = 200;
  auto* box = doc->makeNode<pagx::TextBox>();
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
  box->elements.push_back(doc->makeNode<pagx::Rectangle>());
  layer->contents.push_back(box);
  doc->layers.push_back(layer);

  doc->applyLayout();

  auto resolved = box->resolvedLayoutSize();
  EXPECT_FLOAT_EQ(resolved.width, 250.0f);
  EXPECT_FLOAT_EQ(resolved.height, 170.0f);
  EXPECT_FLOAT_EQ(pagx::EffectiveTextBoxWidth(box), 250.0f);
  EXPECT_FLOAT_EQ(pagx::EffectiveTextBoxHeight(box), 170.0f);
  auto params = pagx::MakeTextBoxParams(box);
  EXPECT_FLOAT_EQ(params.boxWidth, 230.0f);
  EXPECT_FLOAT_EQ(params.boxHeight, 150.0f);

  doc->applyLayout();

  EXPECT_FLOAT_EQ(box->resolvedLayoutSize().width, 250.0f);
  EXPECT_FLOAT_EQ(box->resolvedLayoutSize().height, 170.0f);
  auto relaidOut = pagx::MakeTextBoxParams(box);
  EXPECT_FLOAT_EQ(relaidOut.boxWidth, 230.0f);
  EXPECT_FLOAT_EQ(relaidOut.boxHeight, 150.0f);
}

PAGX_TEST(PAGXUtilsTest, EffectiveTextBoxSize_UsesResolvedPercentFrame) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 300;
  layer->height = 200;
  auto* box = doc->makeNode<pagx::TextBox>();
  box->width = 100;
  box->height = 60;
  box->percentWidth = 80;
  box->percentHeight = 50;
  box->padding.top = 10;
  box->padding.right = 10;
  box->padding.bottom = 10;
  box->padding.left = 10;
  box->elements.push_back(doc->makeNode<pagx::Rectangle>());
  layer->contents.push_back(box);
  doc->layers.push_back(layer);

  doc->applyLayout();

  EXPECT_FLOAT_EQ(box->resolvedLayoutSize().width, 240.0f);
  EXPECT_FLOAT_EQ(box->resolvedLayoutSize().height, 100.0f);
  EXPECT_FLOAT_EQ(pagx::EffectiveTextBoxWidth(box), 240.0f);
  EXPECT_FLOAT_EQ(pagx::EffectiveTextBoxHeight(box), 100.0f);
  auto params = pagx::MakeTextBoxParams(box);
  EXPECT_FLOAT_EQ(params.boxWidth, 220.0f);
  EXPECT_FLOAT_EQ(params.boxHeight, 80.0f);
}

PAGX_TEST(PAGXUtilsTest, EffectiveTextBoxSize_UsesAuthoredFrameWhenUnconstrained) {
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
  box->elements.push_back(doc->makeNode<pagx::Rectangle>());
  layer->contents.push_back(box);
  doc->layers.push_back(layer);

  doc->applyLayout();

  EXPECT_FLOAT_EQ(box->resolvedLayoutSize().width, 100.0f);
  EXPECT_FLOAT_EQ(box->resolvedLayoutSize().height, 60.0f);
  auto params = pagx::MakeTextBoxParams(box);
  EXPECT_FLOAT_EQ(params.boxWidth, 80.0f);
  EXPECT_FLOAT_EQ(params.boxHeight, 40.0f);
}

PAGX_TEST(PAGXUtilsTest, EffectiveTextBoxSize_KeepsZeroAllocation) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 300;
  layer->height = 200;
  auto* box = doc->makeNode<pagx::TextBox>();
  box->left = 170;
  box->right = 130;
  layer->contents.push_back(box);
  doc->layers.push_back(layer);

  doc->applyLayout();

  EXPECT_FLOAT_EQ(box->resolvedLayoutSize().width, 0.0f);
  EXPECT_FLOAT_EQ(pagx::EffectiveTextBoxWidth(box), 0.0f);
  EXPECT_FLOAT_EQ(pagx::MakeTextBoxParams(box).boxWidth, 0.0f);
  EXPECT_TRUE(std::isnan(pagx::EffectiveTextBoxHeight(box)));
}

PAGX_TEST(PAGXUtilsTest, EffectiveTextBoxSize_ModifierOnlyPercentWinsOverAuthor) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 300;
  layer->height = 200;
  auto* box = doc->makeNode<pagx::TextBox>();
  box->width = 100;
  box->height = 60;
  box->percentWidth = 80;
  box->percentHeight = 50;
  layer->contents.push_back(box);
  doc->layers.push_back(layer);

  doc->applyLayout();

  EXPECT_FLOAT_EQ(box->resolvedLayoutSize().width, 240.0f);
  EXPECT_FLOAT_EQ(box->resolvedLayoutSize().height, 100.0f);
  EXPECT_FLOAT_EQ(pagx::EffectiveTextBoxWidth(box), 240.0f);
  EXPECT_FLOAT_EQ(pagx::EffectiveTextBoxHeight(box), 100.0f);
}

PAGX_TEST(PAGXUtilsTest, EffectiveTextBoxSize_ModifierOnlyWithoutSourceStaysNaN) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 300;
  layer->height = 200;
  auto* box = doc->makeNode<pagx::TextBox>();
  layer->contents.push_back(box);
  doc->layers.push_back(layer);

  doc->applyLayout();

  EXPECT_TRUE(std::isnan(pagx::EffectiveTextBoxWidth(box)));
  EXPECT_TRUE(std::isnan(pagx::EffectiveTextBoxHeight(box)));
}

PAGX_TEST(PAGXUtilsTest, EffectiveTextBoxSize_AssignsNestedModifierOnlyBox) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 300;
  layer->height = 200;
  auto* outer = doc->makeNode<pagx::TextBox>();
  outer->width = 300;
  outer->height = 200;
  auto* inner = doc->makeNode<pagx::TextBox>();
  inner->percentWidth = 80;
  inner->percentHeight = 50;
  outer->elements.push_back(inner);
  layer->contents.push_back(outer);
  doc->layers.push_back(layer);

  doc->applyLayout();

  EXPECT_FLOAT_EQ(inner->resolvedLayoutSize().width, 240.0f);
  EXPECT_FLOAT_EQ(inner->resolvedLayoutSize().height, 100.0f);
  EXPECT_FLOAT_EQ(pagx::EffectiveTextBoxWidth(inner), 240.0f);
  EXPECT_FLOAT_EQ(pagx::EffectiveTextBoxHeight(inner), 100.0f);
}

PAGX_TEST(PAGXUtilsTest, PathDataToSVGString_KeepsFloatPrecision) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* data = doc->makeNode<pagx::PathData>();
  *data = pagx::PathDataFromSVGString("M123456.5 0.125 L123457.25 -0.375");
  auto text = pagx::PathDataToSVGString(*data);
  EXPECT_NE(text.find("123456.5"), std::string::npos) << text;
  EXPECT_NE(text.find("123457.25"), std::string::npos);
  EXPECT_NE(text.find("0.125"), std::string::npos);
  EXPECT_NE(text.find("-0.375"), std::string::npos);
}

PAGX_TEST(PAGXUtilsTest, FloatToString_RoundTripsScientificMagnitudes) {
  const float values[] = {std::numeric_limits<float>::denorm_min(),
                          std::numeric_limits<float>::min(),
                          std::numeric_limits<float>::max(),
                          1.0e-30f,
                          -1.0e-30f,
                          1.0e30f,
                          -1.0e30f,
                          std::nextafter(1.0f, 2.0f),
                          std::nextafter(1.0f, 0.0f)};
  for (auto value : values) {
    auto text = pagx::FloatToString(value);
    char* end = nullptr;
    auto parsed = std::strtof(text.c_str(), &end);
    EXPECT_EQ(*end, '\0');
    EXPECT_EQ(parsed, value) << text;
    auto path = pagx::PathDataFromSVGString("M" + text + " " + text);
    ASSERT_EQ(path.points().size(), 1u);
    EXPECT_EQ(path.points()[0].x, value);
    EXPECT_EQ(path.points()[0].y, value);
  }
  EXPECT_EQ(pagx::FloatToString(-0.0f), "0");
  EXPECT_EQ(pagx::FloatToString(std::numeric_limits<float>::infinity()), "0");
  EXPECT_EQ(pagx::FloatToString(std::numeric_limits<float>::quiet_NaN()), "0");
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_RepeatedResolutionKeepsSourceAndPriorResults) {
  auto doc = pagx::PAGXImporter::FromXML(
      "<pagx width=\"200\" height=\"200\"><Layer><Group id=\"group\">"
      "<Polystar id=\"star\" position=\"60,60\" outerRadius=\"40\"/>"
      "<TrimPath end=\"0.5\"/><RoundCorner radius=\"5\"/>"
      "</Group><Fill id=\"fill\" color=\"#FF0000\"/></Layer></pagx>");
  ASSERT_NE(doc, nullptr);
  doc->applyLayout();
  auto before = pagx::PAGXExporter::ToXML(*doc);
  auto count = doc->nodes.size();
  auto* group = doc->findNode<pagx::Group>("group");
  auto* star = doc->findNode<pagx::Polystar>("star");
  pagx::Node* unrelated = nullptr;
  {
    pagx::ModifierResolver resolver(doc.get());
    auto first = resolver.resolve(doc->layers[0]->contents);
    ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
    ASSERT_EQ(first[0]->nodeType(), pagx::NodeType::Group);
    auto* firstGroup = static_cast<pagx::Group*>(first[0]);
    ASSERT_EQ(firstGroup->elements.size(), 1u);
    auto* firstPath = static_cast<pagx::Path*>(firstGroup->elements[0]);
    auto geometry = pagx::PathDataToSVGString(*firstPath->data);
    EXPECT_EQ(resolver.sourceOf(firstGroup), group);
    EXPECT_EQ(resolver.sourceOf(firstPath), star);
    EXPECT_FALSE(doc->ownsNode(firstPath));
    EXPECT_EQ(doc->nodes.size(), count);
    EXPECT_EQ(pagx::PAGXExporter::ToXML(*doc), before);
    auto second = resolver.resolve(doc->layers[0]->contents);
    ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
    auto* secondGroup = static_cast<pagx::Group*>(second[0]);
    auto* secondPath = static_cast<pagx::Path*>(secondGroup->elements[0]);
    EXPECT_EQ(pagx::PathDataToSVGString(*secondPath->data), geometry);
    EXPECT_EQ(pagx::PathDataToSVGString(*firstPath->data), geometry);
    EXPECT_EQ(resolver.sourceOf(firstPath), star);
    EXPECT_EQ(doc->findNode("star"), star);
    EXPECT_EQ(doc->nodes.size(), count);
    EXPECT_EQ(pagx::PAGXExporter::ToXML(*doc), before);
    unrelated = doc->makeNode<pagx::Fill>("unrelated");
  }
  EXPECT_EQ(doc->nodes.size(), count + 1);
  EXPECT_EQ(doc->findNode("unrelated"), unrelated);
  EXPECT_TRUE(doc->ownsNode(unrelated));
  {
    pagx::ModifierResolver resolver(doc.get());
    auto cold = resolver.resolve(doc->layers[0]->contents);
    ASSERT_FALSE(cold.empty());
    EXPECT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
    EXPECT_EQ(doc->nodes.size(), count + 1);
  }
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_OverridesDoNotMutateAuthorsOrPreviousGeometry) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* rect = doc->makeNode<pagx::Rectangle>("rect");
  rect->size = {40, 40};
  rect->position = {50, 50};
  rect->updateSize(nullptr);
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->end = 0.5f;
  std::vector<pagx::Element*> elements = {rect, trim};
  auto count = doc->nodes.size();
  pagx::ModifierResolver resolver(doc.get());
  auto initial = resolver.resolve(elements);
  ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
  ASSERT_EQ(initial.size(), 1u);
  auto* initialPath = static_cast<pagx::Path*>(initial[0]);
  auto original = pagx::PathDataToSVGString(*initialPath->data);
  pagx::ShapeGeometryOverride override;
  override.target = rect;
  override.hasPosition = true;
  override.position = {100, 100};
  override.hasSize = true;
  override.size = {80, 80};
  auto changed = resolver.resolveWithOverride(elements, override);
  ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
  ASSERT_EQ(changed.size(), 1u);
  EXPECT_NE(pagx::PathDataToSVGString(*static_cast<pagx::Path*>(changed[0])->data), original);
  EXPECT_EQ(pagx::PathDataToSVGString(*initialPath->data), original);
  EXPECT_FLOAT_EQ(rect->position.x, 50);
  EXPECT_FLOAT_EQ(rect->position.y, 50);
  EXPECT_FLOAT_EQ(rect->size.width, 40);
  EXPECT_FLOAT_EQ(rect->size.height, 40);
  EXPECT_EQ(doc->findNode("rect"), rect);
  EXPECT_EQ(doc->nodes.size(), count);
  auto restored = resolver.resolve(elements);
  ASSERT_EQ(restored.size(), 1u);
  EXPECT_EQ(pagx::PathDataToSVGString(*static_cast<pagx::Path*>(restored[0])->data), original);
  EXPECT_EQ(resolver.sourceOf(initialPath), rect);
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_RepeaterUsesCeilAndRejectsBudgetAtomically) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {20, 20};
  rect->updateSize(nullptr);
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* repeater = doc->makeNode<pagx::Repeater>();
  repeater->copies = 2.25f;
  repeater->order = pagx::RepeaterOrder::AboveOriginal;
  std::vector<pagx::Element*> elements = {rect, fill, repeater};
  auto nodeCount = doc->nodes.size();
  pagx::ModifierResolver limited(doc.get(), 8);
  EXPECT_TRUE(limited.resolve(elements).empty());
  EXPECT_EQ(limited.status(), pagx::ResolveStatus::Failed);
  EXPECT_EQ(doc->nodes.size(), nodeCount);
  pagx::ModifierResolver exact(doc.get(), 9);
  auto resolved = exact.resolve(elements);
  ASSERT_EQ(exact.status(), pagx::ResolveStatus::Valid);
  ASSERT_EQ(resolved.size(), 3u);
  EXPECT_FLOAT_EQ(static_cast<pagx::Group*>(resolved.back())->alpha, 0.25f);
  auto second = exact.resolve(elements);
  EXPECT_EQ(exact.status(), pagx::ResolveStatus::Valid);
  EXPECT_EQ(second.size(), 3u);
  repeater->copies = 0;
  EXPECT_TRUE(limited.resolve(elements).empty());
  EXPECT_EQ(limited.status(), pagx::ResolveStatus::ValidEmpty);
  repeater->copies = std::numeric_limits<float>::max();
  EXPECT_TRUE(limited.resolve(elements).empty());
  EXPECT_EQ(limited.status(), pagx::ResolveStatus::Failed);
  repeater->copies = std::numeric_limits<float>::infinity();
  EXPECT_TRUE(limited.resolve(elements).empty());
  EXPECT_EQ(limited.status(), pagx::ResolveStatus::Failed);
  EXPECT_EQ(doc->nodes.size(), nodeCount);
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_NestedRepeaterBudgetIncludesBodyGeometry) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* rect = doc->makeNode<pagx::Rectangle>();
  auto* inner = doc->makeNode<pagx::Repeater>();
  inner->copies = 3;
  auto* group = doc->makeNode<pagx::Group>();
  group->elements = {rect, inner};
  auto* outer = doc->makeNode<pagx::Repeater>();
  outer->copies = 3;
  pagx::ModifierResolver resolver(doc.get(), 20);
  EXPECT_TRUE(resolver.resolve({group, outer}).empty());
  EXPECT_EQ(resolver.status(), pagx::ResolveStatus::Failed);
  auto* box = doc->makeNode<pagx::TextBox>();
  box->elements = {rect, inner};
  EXPECT_TRUE(resolver.resolve({box, outer}).empty());
  EXPECT_EQ(resolver.status(), pagx::ResolveStatus::Failed);
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_PolystarRejectsBeforeUnboundedGeneration) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* star = doc->makeNode<pagx::Polystar>();
  star->updateSize(nullptr);
  star->pointCount = std::numeric_limits<float>::max();
  auto count = doc->nodes.size();
  pagx::ModifierResolver resolver(doc.get(), 20);
  EXPECT_TRUE(resolver.resolve({star}).empty());
  EXPECT_EQ(resolver.status(), pagx::ResolveStatus::Failed);
  EXPECT_EQ(doc->nodes.size(), count);
  star->pointCount = 1000;
  EXPECT_TRUE(resolver.resolve({star}).empty());
  EXPECT_EQ(resolver.status(), pagx::ResolveStatus::Failed);
  star->pointCount = std::numeric_limits<float>::quiet_NaN();
  EXPECT_TRUE(resolver.resolve({star}).empty());
  EXPECT_EQ(resolver.status(), pagx::ResolveStatus::Failed);
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_EmptyTrimIsValidEmptyNotFailure) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {40, 40};
  rect->updateSize(nullptr);
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->start = 0;
  trim->end = 0;
  pagx::ModifierResolver resolver(doc.get());
  auto empty = resolver.resolve({rect, trim, fill});
  EXPECT_EQ(resolver.status(), pagx::ResolveStatus::ValidEmpty);
  ASSERT_EQ(empty.size(), 2u);
  EXPECT_TRUE(static_cast<pagx::Path*>(empty[0])->data->isEmpty());
  trim->start = std::numeric_limits<float>::quiet_NaN();
  EXPECT_TRUE(resolver.resolve({rect, trim, fill}).empty());
  EXPECT_EQ(resolver.status(), pagx::ResolveStatus::Failed);
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_PostRepeaterModifiersKeepGeometryAndSources) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {40, 40};
  rect->position = {50, 50};
  rect->updateSize(nullptr);
  auto* repeater = doc->makeNode<pagx::Repeater>();
  repeater->copies = 2;
  repeater->position = {60, 0};
  repeater->order = pagx::RepeaterOrder::AboveOriginal;
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->end = 0.5f;
  auto* corner = doc->makeNode<pagx::RoundCorner>();
  corner->radius = 5;
  auto* fill = doc->makeNode<pagx::Fill>();
  pagx::ModifierResolver resolver(doc.get());
  auto resolved = resolver.resolve({rect, fill, repeater, trim, corner});
  ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
  ASSERT_EQ(resolved.size(), 2u);
  for (auto* element : resolved) {
    auto* group = static_cast<pagx::Group*>(element);
    ASSERT_EQ(group->elements.size(), 2u);
    ASSERT_EQ(group->elements[0]->nodeType(), pagx::NodeType::Path);
    auto* path = static_cast<pagx::Path*>(group->elements[0]);
    EXPECT_FALSE(path->data->isEmpty());
    EXPECT_EQ(resolver.sourceOf(path), rect);
    EXPECT_EQ(resolver.sourcesOf(group), std::vector<const pagx::Element*>{rect});
    EXPECT_EQ(group->elements[1], fill);
    auto rounded = pagx::PathDataToSVGString(*path->data);
    // The corner effect may emit quadratic or cubic arcs depending on the source path.
    EXPECT_TRUE(rounded.find('Q') != std::string::npos || rounded.find('C') != std::string::npos)
        << rounded;
  }
  EXPECT_FLOAT_EQ(static_cast<pagx::Group*>(resolved.front())->position.x, 0);
  EXPECT_FLOAT_EQ(static_cast<pagx::Group*>(resolved.back())->position.x, 60);
  EXPECT_FLOAT_EQ(rect->size.width, 40);
  trim->type = pagx::TrimType::Continuous;
  auto continuous = resolver.resolve({rect, repeater, trim});
  ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
  ASSERT_EQ(continuous.size(), 2u);
  auto* first = static_cast<pagx::Group*>(continuous[0]);
  auto* last = static_cast<pagx::Group*>(continuous[1]);
  EXPECT_FALSE(static_cast<pagx::Path*>(first->elements[0])->data->isEmpty());
  EXPECT_TRUE(static_cast<pagx::Path*>(last->elements[0])->data->isEmpty());
}

static pagx::Text* MakeGlyphText(pagx::PAGXDocument* doc, size_t glyphCount) {
  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->advance = 700;
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0L700 0L700 -800L0 -800Z");
  font->glyphs.push_back(glyph);
  auto* text = doc->makeNode<pagx::Text>();
  text->fontSize = 20;
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 20;
  run->glyphs.assign(glyphCount, 1);
  run->x = 0;
  run->y = 100;
  text->glyphRuns.push_back(run);
  return text;
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_MergeIncludesPreShapedTextGeometry) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {40, 40};
  rect->position = {20, 20};
  rect->updateSize(nullptr);
  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->advance = 700;
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0L700 0L700 -800L0 -800Z");
  font->glyphs.push_back(glyph);
  auto* text = doc->makeNode<pagx::Text>();
  text->fontSize = 20;
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 20;
  run->glyphs = {1};
  run->x = 80;
  run->y = 100;
  text->glyphRuns.push_back(run);
  auto* merge = doc->makeNode<pagx::MergePath>();
  auto* fill = doc->makeNode<pagx::Fill>();
  pagx::ModifierResolver resolver(doc.get());
  auto resolved = resolver.resolve({rect, text, merge, fill});
  ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
  ASSERT_EQ(resolved.size(), 2u);
  auto* merged = static_cast<pagx::Path*>(resolved[0]);
  auto data = pagx::PathDataToSVGString(*merged->data);
  EXPECT_GT(std::count(data.begin(), data.end(), 'M'), 1) << data;
  EXPECT_EQ(resolver.sourcesOf(merged), (std::vector<const pagx::Element*>{rect, text}));
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_TrimBakesPreShapedTextGeometry) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* text = MakeGlyphText(doc.get(), 2);
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->start = 0.0f;
  trim->end = 0.5f;
  auto* fill = doc->makeNode<pagx::Fill>();
  pagx::ModifierResolver resolver(doc.get());
  auto resolved = resolver.resolve({text, trim, fill});
  ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
  ASSERT_EQ(resolved.size(), 2u);
  auto* baked = static_cast<pagx::Path*>(resolved[0]);
  ASSERT_NE(baked->data, nullptr);
  EXPECT_EQ(resolver.sourceOf(baked), text);
  auto bounds = baked->data->getBounds();
  EXPECT_GT(bounds.width, 0.0f);
  EXPECT_LT(bounds.width, 28.0f);
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_RoundCornerBakesPreShapedTextGeometry) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* text = MakeGlyphText(doc.get(), 1);
  auto* corner = doc->makeNode<pagx::RoundCorner>();
  corner->radius = 2.0f;
  auto* fill = doc->makeNode<pagx::Fill>();
  pagx::ModifierResolver resolver(doc.get());
  auto resolved = resolver.resolve({text, corner, fill});
  ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
  ASSERT_EQ(resolved.size(), 2u);
  auto* baked = static_cast<pagx::Path*>(resolved[0]);
  EXPECT_EQ(resolver.sourceOf(baked), text);
  auto data = pagx::PathDataToSVGString(*baked->data);
  EXPECT_TRUE(data.find('Q') != std::string::npos || data.find('C') != std::string::npos) << data;
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_MergeIncludesTextNestedInGroup) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {20, 20};
  rect->position = {10, 10};
  rect->updateSize(nullptr);
  auto* text = MakeGlyphText(doc.get(), 1);
  auto* group = doc->makeNode<pagx::Group>();
  group->elements = {text};
  auto* merge = doc->makeNode<pagx::MergePath>();
  auto* fill = doc->makeNode<pagx::Fill>();
  pagx::ModifierResolver resolver(doc.get());
  auto resolved = resolver.resolve({rect, group, merge, fill});
  ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
  ASSERT_EQ(resolved.size(), 2u);
  auto* merged = static_cast<pagx::Path*>(resolved[0]);
  EXPECT_EQ(resolver.sourcesOf(merged), (std::vector<const pagx::Element*>{rect, text}));
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_AppendPreservesOverlappingContoursAndProvenance) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* first = doc->makeNode<pagx::Path>();
  first->data = doc->makeNode<pagx::PathData>();
  *first->data = pagx::PathDataFromSVGString("M0 0L40 0L40 40L0 40Z");
  first->updateSize(nullptr);
  auto* second = doc->makeNode<pagx::Path>();
  second->data = doc->makeNode<pagx::PathData>();
  *second->data = pagx::PathDataFromSVGString("M20 0L60 0L60 40L20 40Z");
  second->updateSize(nullptr);
  auto* merge = doc->makeNode<pagx::MergePath>();
  auto* fill = doc->makeNode<pagx::Fill>();
  pagx::ModifierResolver resolver(doc.get());
  auto resolved = resolver.resolve({first, second, merge, fill});
  ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
  ASSERT_EQ(resolved.size(), 2u);
  auto* merged = static_cast<pagx::Path*>(resolved[0]);
  auto mergedData = pagx::PathDataToSVGString(*merged->data);
  // Append keeps both closed contours; the merged path may spell out the closing line explicitly.
  EXPECT_NE(mergedData.find("M0 0"), std::string::npos) << mergedData;
  EXPECT_NE(mergedData.find("M20 0"), std::string::npos) << mergedData;
  EXPECT_EQ(std::count(mergedData.begin(), mergedData.end(), 'M'), 2) << mergedData;
  EXPECT_EQ(std::count(mergedData.begin(), mergedData.end(), 'Z'), 2) << mergedData;
  EXPECT_EQ(resolved[1], fill);
  EXPECT_EQ(fill->fillRule, pagx::FillRule::Winding);
  EXPECT_EQ(resolver.sourceOf(merged), nullptr);
  EXPECT_EQ(resolver.sourcesOf(merged), (std::vector<const pagx::Element*>{first, second}));
  auto* corner = doc->makeNode<pagx::RoundCorner>();
  corner->radius = 5;
  auto modified = resolver.resolve({first, second, merge, corner, fill});
  ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
  ASSERT_EQ(modified.size(), 2u);
  EXPECT_EQ(resolver.sourcesOf(modified[0]), (std::vector<const pagx::Element*>{first, second}));
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_MergedCopiesRetainNestedIdentityAfterModifiers) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {20, 20};
  rect->position = {20, 20};
  rect->updateSize(nullptr);
  auto* inner = doc->makeNode<pagx::Repeater>();
  inner->copies = 2;
  inner->position = {30, 0};
  inner->order = pagx::RepeaterOrder::AboveOriginal;
  auto* outer = doc->makeNode<pagx::Repeater>();
  outer->copies = 2;
  outer->position = {0, 40};
  outer->order = pagx::RepeaterOrder::AboveOriginal;
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->end = 0.5f;
  auto* merge = doc->makeNode<pagx::MergePath>();
  auto* corner = doc->makeNode<pagx::RoundCorner>();
  corner->radius = 2;
  pagx::ModifierResolver resolver(doc.get());
  auto resolved = resolver.resolve({rect, inner, outer, trim, merge, corner});
  ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
  ASSERT_EQ(resolved.size(), 1u);
  EXPECT_EQ(resolver.sourceOf(resolved[0]), nullptr);
  auto provenance = resolver.provenanceOf(resolved[0]);
  ASSERT_EQ(provenance.size(), 4u);
  for (size_t i = 0; i < provenance.size(); ++i) {
    EXPECT_EQ(provenance[i].source, rect);
    ASSERT_NE(provenance[i].geometry, nullptr);
    EXPECT_EQ(provenance[i].geometry->nodeType(), pagx::NodeType::Path);
    EXPECT_FALSE(doc->ownsNode(provenance[i].geometry));
    EXPECT_FALSE(static_cast<const pagx::Path*>(provenance[i].geometry)->data->isEmpty());
    ASSERT_EQ(provenance[i].copies.size(), 2u);
    EXPECT_EQ(provenance[i].copies[0].repeater, inner);
    EXPECT_EQ(provenance[i].copies[0].copyIndex, i % 2);
    EXPECT_EQ(provenance[i].copies[1].repeater, outer);
    EXPECT_EQ(provenance[i].copies[1].copyIndex, i / 2);
    EXPECT_FLOAT_EQ(provenance[i].transform.tx, 30 * (i % 2));
    EXPECT_FLOAT_EQ(provenance[i].transform.ty, 40 * (i / 2));
  }
  EXPECT_EQ(resolver.sourcesOf(resolved[0]), std::vector<const pagx::Element*>{rect});
  auto again = resolver.resolve({rect, inner, outer, trim, merge, corner});
  ASSERT_EQ(again.size(), 1u);
  EXPECT_EQ(resolver.provenanceOf(resolved[0]).size(), 4u);
  EXPECT_EQ(resolver.provenanceOf(again[0]).size(), 4u);
}

static void ExpectCircularPathError(const pagx::PathData& data, float radius,
                                    double tolerance = 0.25) {
  size_t index = 0;
  pagx::Point current = {};
  for (auto verb : data.verbs()) {
    auto* points = data.points().data() + index;
    if (verb == pagx::PathVerb::Move) {
      current = points[0];
    } else if (verb == pagx::PathVerb::Quad) {
      for (int sample = 0; sample <= 8; ++sample) {
        double t = static_cast<double>(sample) / 8;
        double oneMinusT = 1 - t;
        double x = oneMinusT * oneMinusT * current.x + 2 * oneMinusT * t * points[0].x +
                   t * t * points[1].x;
        double y = oneMinusT * oneMinusT * current.y + 2 * oneMinusT * t * points[0].y +
                   t * t * points[1].y;
        EXPECT_LE(std::abs(std::hypot(x, y) - radius), tolerance);
      }
      current = points[1];
    }
    index += pagx::PathData::PointsPerVerb(verb);
  }
}

PAGX_TEST(PAGXUtilsTest, TGFXPathToSVGString_ConicSubdivisionTracksScaleAndDirection) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* data = doc->makeNode<pagx::PathData>();
  const int radii[] = {4, 1024};
  for (auto radius : radii) {
    for (auto reversed : {false, true}) {
      tgfx::Path path;
      path.addOval(tgfx::Rect::MakeLTRB(-radius, -radius, radius, radius), reversed);
      std::string text;
      ASSERT_TRUE(pagx::TGFXPathToSVGString(path, &text, 200000, 0.25f));
      ASSERT_TRUE(pagx::TGFXPathToPathData(path, data, 200000, 0.25f));
      EXPECT_EQ(text, pagx::PathDataToSVGString(*data));
      ExpectCircularPathError(*data, radius);
      if (radius == 1024) {
        EXPECT_GT(std::count(data->verbs().begin(), data->verbs().end(), pagx::PathVerb::Quad), 8);
      }
      auto parsed = pagx::PathDataFromSVGString(text);
      EXPECT_EQ(parsed.points().size(), data->points().size());
      ExpectCircularPathError(parsed, radius);
    }
  }
}

PAGX_TEST(PAGXUtilsTest, TGFXPathConversion_ExplicitToleranceControlsCertifiedOutput) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* data = doc->makeNode<pagx::PathData>();
  tgfx::Path path;
  path.addOval(tgfx::Rect::MakeLTRB(-64, -64, 64, 64));
  ASSERT_TRUE(pagx::TGFXPathToPathData(path, data, 200000, 0.25f));
  auto coarse = data->verbs().size();
  ASSERT_TRUE(pagx::TGFXPathToPathData(path, data, 200000, 0.001f));
  EXPECT_GT(data->verbs().size(), coarse);
  ExpectCircularPathError(*data, 64, 0.001);
  std::string output = "unchanged";
  EXPECT_FALSE(pagx::TGFXPathToSVGString(path, &output, 200000, 0.000000001f));
  EXPECT_EQ(output, "unchanged");
  EXPECT_FALSE(pagx::TGFXPathToSVGString(path, &output, 200000, 0));
  EXPECT_EQ(output, "unchanged");
  EXPECT_FALSE(
      pagx::TGFXPathToSVGString(path, &output, 200000, std::numeric_limits<float>::infinity()));
  EXPECT_EQ(output, "unchanged");
  path.reset();
  path.moveTo(100000000, 100000000);
  path.conicTo(100000040, 100000080, 100000080, 100000000, 0.70710677f);
  EXPECT_FALSE(pagx::TGFXPathToSVGString(path, &output, 200000, 0.001f));
  EXPECT_EQ(output, "unchanged");
}

PAGX_TEST(PAGXUtilsTest, TGFXPathConversion_ReportsFailureWithoutPartialOrEmptySuccess) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* data = doc->makeNode<pagx::PathData>();
  *data = pagx::PathDataFromSVGString("M1 1L2 2");
  auto original = pagx::PathDataToSVGString(*data);
  tgfx::Path path;
  path.addOval(tgfx::Rect::MakeLTRB(-1024, -1024, 1024, 1024));
  std::string text = "unchanged";
  EXPECT_FALSE(pagx::TGFXPathToSVGString(path, &text, 4, 0.25f));
  EXPECT_EQ(text, "unchanged");
  EXPECT_FALSE(pagx::TGFXPathToPathData(path, data, 4, 0.25f));
  EXPECT_EQ(pagx::PathDataToSVGString(*data), original);
  path.reset();
  path.moveTo(0, 0);
  path.conicTo(1000000, 1000000, 2000000, 0, 2);
  EXPECT_FALSE(pagx::TGFXPathToSVGString(path, &text, 200000, 0.25f));
  EXPECT_EQ(text, "unchanged");
  path.reset();
  path.moveTo(0, 0);
  path.lineTo(std::numeric_limits<float>::quiet_NaN(), 1);
  EXPECT_FALSE(pagx::TGFXPathToSVGString(path, &text, 200000, 0.25f));
  EXPECT_EQ(text, "unchanged");
  path.reset();
  EXPECT_TRUE(pagx::TGFXPathToSVGString(path, &text, 0, 0.25f));
  EXPECT_TRUE(text.empty());
  EXPECT_TRUE(pagx::TGFXPathToPathData(path, data, 0, 0.25f));
  EXPECT_TRUE(data->isEmpty());
  path.moveTo(1.0e-30f, 1.0e30f);
  path.quadTo(2.0e-30f, 2.0e30f, 3.0e-30f, 3.0e30f);
  ASSERT_TRUE(pagx::TGFXPathToSVGString(path, &text, 2, 0.25f));
  auto parsed = pagx::PathDataFromSVGString(text);
  ASSERT_EQ(parsed.points().size(), 3u);
  EXPECT_EQ(parsed.points()[0].x, 1.0e-30f);
  EXPECT_EQ(parsed.points()[0].y, 1.0e30f);
  EXPECT_EQ(parsed.points()[2].x, 3.0e-30f);
  EXPECT_EQ(parsed.points()[2].y, 3.0e30f);
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_MergeDoesNotMutateAuthoredFill) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* first = doc->makeNode<pagx::Rectangle>();
  first->position = {40, 50};
  first->size = {40, 40};
  auto* second = doc->makeNode<pagx::Rectangle>();
  second->position = {60, 50};
  second->size = {40, 40};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->fillRule = pagx::FillRule::Winding;
  auto* merge = doc->makeNode<pagx::MergePath>();
  merge->mode = pagx::MergePathMode::Difference;

  std::vector<pagx::Element*> elements = {first, second, merge, fill};
  pagx::ModifierResolver resolver(doc.get());
  auto resolved = resolver.resolve(elements);
  EXPECT_EQ(fill->fillRule, pagx::FillRule::Winding);
  bool foundEvenOddFill = false;
  for (auto* element : resolved) {
    if (element->nodeType() == pagx::NodeType::Fill) {
      foundEvenOddFill = static_cast<pagx::Fill*>(element)->fillRule == pagx::FillRule::EvenOdd;
      EXPECT_NE(element, fill);
    }
  }
  EXPECT_TRUE(foundEvenOddFill);
}

PAGX_TEST_PRIVATE(PAGXUtilsTest, ModifierResolver_MergeIncludesGroupGeometry) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* group = doc->makeNode<pagx::Group>();
  auto* first = doc->makeNode<pagx::Rectangle>();
  first->position = {20, 20};
  first->size = {20, 20};
  group->elements = {first};
  auto* second = doc->makeNode<pagx::Rectangle>();
  second->position = {120, 120};
  second->size = {20, 20};
  auto* merge = doc->makeNode<pagx::MergePath>();
  merge->mode = pagx::MergePathMode::Union;
  group->updateSize(nullptr);
  second->updateSize(nullptr);

  std::vector<pagx::Element*> elements = {group, second, merge};
  pagx::ModifierResolver resolver(doc.get());
  auto resolved = resolver.resolve(elements);
  ASSERT_EQ(resolved.size(), 1u);
  ASSERT_EQ(resolved[0]->nodeType(), pagx::NodeType::Path);
  auto bounds = static_cast<pagx::Path*>(resolved[0])->data->getBounds();
  EXPECT_GT(bounds.width, 100.0f);
  EXPECT_GT(bounds.height, 100.0f);
      // clang-format on
  )
}

// PathData bounds are conservative: quadratic/cubic control points participate even when the
// curve itself stays close to the endpoints.
PAGX_TEST(PAGXUtilsTest, PathDataBoundsIncludeControlPoints) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* data = doc->makeNode<pagx::PathData>();
  *data = pagx::PathDataFromSVGString("M0 0 Q1000 1000 10 10 C-500 -500 20 20 30 30");
  auto bounds = data->getBounds();
  EXPECT_GE(bounds.width, 1000.0f);
  EXPECT_GE(bounds.height, 1000.0f);
  EXPECT_LE(bounds.x, -500.0f);
}

// ---------------------------------------------------------------------------
// TextModifier paint overrides
// ---------------------------------------------------------------------------

static pagx::RangeSelector* MakeWeightedSelector(pagx::PAGXDocument* doc, float weight) {
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->weight = weight;
  return selector;
}

PAGX_TEST(PAGXUtilsTest, TextPaintUtils_AccumulatesOverrideWeightAndColor) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  std::vector<pagx::GlyphPaintStyle> styles(1);
  auto* red = doc->makeNode<pagx::TextModifier>();
  red->fillColor = pagx::Color{1.0f, 0.0f, 0.0f, 1.0f};
  red->selectors = {MakeWeightedSelector(doc.get(), 0.5f)};
  pagx::ApplyTextModifierPaint(*red, 0, 1, &styles);
  EXPECT_FLOAT_EQ(styles[0].fillColor.alpha, 0.5f);
  EXPECT_FLOAT_EQ(styles[0].fillColor.red, 1.0f);

  auto* green = doc->makeNode<pagx::TextModifier>();
  green->fillColor = pagx::Color{0.0f, 1.0f, 0.0f, 1.0f};
  green->selectors = {MakeWeightedSelector(doc.get(), 0.5f)};
  pagx::ApplyTextModifierPaint(*green, 0, 1, &styles);
  EXPECT_NEAR(styles[0].fillColor.alpha, 0.75f, 1e-6f);
  EXPECT_NEAR(styles[0].fillColor.red, 1.0f / 3.0f, 1e-6f);
  EXPECT_NEAR(styles[0].fillColor.green, 2.0f / 3.0f, 1e-6f);
  EXPECT_FLOAT_EQ(styles[0].fillColor.blue, 0.0f);
}

PAGX_TEST(PAGXUtilsTest, TextPaintUtils_ZeroAlphaOverrideKeepsPreviousStyle) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  std::vector<pagx::GlyphPaintStyle> styles(1);
  auto* red = doc->makeNode<pagx::TextModifier>();
  red->fillColor = pagx::Color{1.0f, 0.0f, 0.0f, 1.0f};
  red->selectors = {MakeWeightedSelector(doc.get(), 0.5f)};
  pagx::ApplyTextModifierPaint(*red, 0, 1, &styles);

  auto* clear = doc->makeNode<pagx::TextModifier>();
  clear->fillColor = pagx::Color{0.0f, 0.0f, 1.0f, 0.0f};
  pagx::ApplyTextModifierPaint(*clear, 0, 1, &styles);
  EXPECT_FLOAT_EQ(styles[0].fillColor.alpha, 0.5f);
  EXPECT_FLOAT_EQ(styles[0].fillColor.red, 1.0f);
  EXPECT_FLOAT_EQ(styles[0].fillColor.blue, 0.0f);
}

PAGX_TEST(PAGXUtilsTest, TextPaintUtils_BlendsStrokeWidth) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  std::vector<pagx::GlyphPaintStyle> styles(1);
  auto* stroke = doc->makeNode<pagx::TextModifier>();
  stroke->strokeWidth = 10.0f;
  stroke->selectors = {MakeWeightedSelector(doc.get(), 0.5f)};
  pagx::ApplyTextModifierPaint(*stroke, 0, 1, &styles);
  EXPECT_FLOAT_EQ(styles[0].strokeWidthFactor, 0.5f);
  EXPECT_FLOAT_EQ(pagx::BlendGlyphStrokeWidth(2.0f, styles[0]), 6.0f);
}

PAGX_TEST(PAGXUtilsTest, TextPaintUtils_UsesScopeGlyphIndex) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  std::vector<pagx::GlyphPaintStyle> styles(2);
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->unit = pagx::SelectorUnit::Index;
  selector->start = 0.0f;
  selector->end = 1.0f;
  auto* red = doc->makeNode<pagx::TextModifier>();
  red->fillColor = pagx::Color{1.0f, 0.0f, 0.0f, 1.0f};
  red->selectors = {selector};
  pagx::ApplyTextModifierPaint(*red, 1, 2, &styles);
  EXPECT_FLOAT_EQ(styles[0].fillColor.alpha, 0.0f);
  EXPECT_FLOAT_EQ(styles[1].fillColor.alpha, 0.0f);

  pagx::ApplyTextModifierPaint(*red, 0, 2, &styles);
  EXPECT_FLOAT_EQ(styles[0].fillColor.alpha, 1.0f);
  EXPECT_FLOAT_EQ(styles[1].fillColor.alpha, 0.0f);
}

// ---------------------------------------------------------------------------
// TextPath TP01—TP16
// ---------------------------------------------------------------------------

static pagx::TextPath* MakeTextPathNode(pagx::PAGXDocument* doc, const char* pathData) {
  auto* textPath = doc->makeNode<pagx::TextPath>();
  textPath->path = doc->makeNode<pagx::PathData>();
  *textPath->path = pagx::PathDataFromSVGString(pathData);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->contents.push_back(textPath);
  doc->layers.push_back(layer);
  return textPath;
}

static std::vector<pagx::TextPathGlyphInput> MakeThreeGlyphs() {
  return {{pagx::Matrix::Translate(0, 10), {10, 0}, 20},
          {pagx::Matrix::Translate(20, 10), {10, 0}, 20},
          {pagx::Matrix::Translate(40, 10), {10, 0}, 20}};
}

static float MappedX(const pagx::Matrix& m, float x, float y) {
  return m.a * x + m.c * y + m.tx;
}

static float MappedY(const pagx::Matrix& m, float x, float y) {
  return m.b * x + m.d * y + m.ty;
}

PAGX_TEST(PAGXUtilsTest, TextPath_NormalStartMargin) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* textPath = MakeTextPathNode(doc.get(), "M0 0 L100 0");
  textPath->firstMargin = 10;
  doc->applyLayout();
  std::vector<pagx::Matrix> out;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, MakeThreeGlyphs(), &out));
  ASSERT_EQ(out.size(), 3u);
  EXPECT_NEAR(MappedX(out[0], 10, 0), 20, 1e-4);
  EXPECT_NEAR(MappedX(out[1], 10, 0), 40, 1e-4);
  EXPECT_NEAR(MappedX(out[2], 10, 0), 60, 1e-4);
  EXPECT_NEAR(MappedY(out[0], 10, 0), 10, 1e-4);
  textPath->firstMargin = -20;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, MakeThreeGlyphs(), &out));
  EXPECT_NEAR(MappedX(out[0], 10, 0), -10, 1e-4);
  EXPECT_NEAR(MappedX(out[2], 10, 0), 30, 1e-4);
}

PAGX_TEST(PAGXUtilsTest, TextPath_NormalIgnoresLastMargin) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* textPath = MakeTextPathNode(doc.get(), "M0 0 L100 0");
  textPath->firstMargin = 10;
  textPath->lastMargin = -10;
  doc->applyLayout();
  std::vector<pagx::Matrix> out;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, MakeThreeGlyphs(), &out));
  ASSERT_EQ(out.size(), 3u);
  EXPECT_NEAR(MappedX(out[0], 10, 0), 20, 1e-4);
  EXPECT_NEAR(MappedX(out[1], 10, 0), 40, 1e-4);
  EXPECT_NEAR(MappedX(out[2], 10, 0), 60, 1e-4);
}

PAGX_TEST(PAGXUtilsTest, TextPath_NormalVerticalAndPerpendicular) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* textPath = MakeTextPathNode(doc.get(), "M0 0 L0 100");
  textPath->perpendicular = true;
  doc->applyLayout();
  std::vector<pagx::Matrix> out;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, MakeThreeGlyphs(), &out));
  ASSERT_EQ(out.size(), 3u);
  EXPECT_NEAR(MappedX(out[0], 10, 0), -10, 1e-4);
  EXPECT_NEAR(MappedY(out[0], 10, 0), 10, 1e-4);
  EXPECT_NEAR(MappedY(out[2], 10, 0), 50, 1e-4);
  EXPECT_NEAR(out[0].a, 0, 1e-4);
  EXPECT_NEAR(out[0].b, 1, 1e-4);
  EXPECT_NEAR(out[0].c, -1, 1e-4);
  EXPECT_NEAR(out[0].d, 0, 1e-4);
  textPath->perpendicular = false;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, MakeThreeGlyphs(), &out));
  EXPECT_NEAR(MappedX(out[0], 10, 0), -10, 1e-4);
  EXPECT_NEAR(MappedY(out[0], 10, 0), 10, 1e-4);
  EXPECT_NEAR(out[0].a, 1, 1e-4);
  EXPECT_NEAR(out[0].d, 1, 1e-4);
}

PAGX_TEST(PAGXUtilsTest, TextPath_ReversedDistances) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* textPath = MakeTextPathNode(doc.get(), "M0 0 L100 0");
  textPath->reversed = true;
  doc->applyLayout();
  std::vector<pagx::Matrix> out;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, MakeThreeGlyphs(), &out));
  ASSERT_EQ(out.size(), 3u);
  EXPECT_NEAR(MappedX(out[0], 10, 0), 90, 1e-4);
  EXPECT_NEAR(MappedX(out[1], 10, 0), 70, 1e-4);
  EXPECT_NEAR(MappedX(out[2], 10, 0), 50, 1e-4);
}

PAGX_TEST(PAGXUtilsTest, TextPath_ReversedPathUsesPathDirection) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* textPath = MakeTextPathNode(doc.get(), "M100 0 L0 0");
  doc->applyLayout();
  std::vector<pagx::Matrix> out;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, MakeThreeGlyphs(), &out));
  ASSERT_EQ(out.size(), 3u);
  EXPECT_NEAR(MappedX(out[0], 10, 0), 90, 1e-4);
  EXPECT_NEAR(MappedY(out[0], 10, 0), -10, 1e-4);
  EXPECT_NEAR(MappedX(out[2], 10, 0), 50, 1e-4);
}

PAGX_TEST(PAGXUtilsTest, TextPath_UsesAnchorAndBaselineOrigin) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* textPath = MakeTextPathNode(doc.get(), "M0 0 L100 0");
  textPath->baselineOrigin = {5, 0};
  textPath->baselineAngle = 90;
  textPath->perpendicular = true;
  doc->applyLayout();
  std::vector<pagx::TextPathGlyphInput> glyphs = {{pagx::Matrix::Translate(0, 0), {15, 30}, 20}};
  std::vector<pagx::Matrix> out;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, glyphs, &out));
  ASSERT_EQ(out.size(), 1u);
  EXPECT_NEAR(MappedX(out[0], 15, 30), 30, 1e-4);
  EXPECT_NEAR(MappedY(out[0], 15, 30), -10, 1e-4);
  EXPECT_NEAR(out[0].a, 0, 1e-4);
  EXPECT_NEAR(out[0].b, -1, 1e-4);
}

PAGX_TEST(PAGXUtilsTest, TextPath_ForceAlignmentSpacing) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* textPath = MakeTextPathNode(doc.get(), "M0 0 L200 0");
  textPath->forceAlignment = true;
  doc->applyLayout();
  std::vector<pagx::Matrix> out;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, MakeThreeGlyphs(), &out));
  ASSERT_EQ(out.size(), 3u);
  EXPECT_NEAR(MappedX(out[0], 10, 0), 10, 1e-4);
  EXPECT_NEAR(MappedX(out[1], 10, 0), 100, 1e-4);
  EXPECT_NEAR(MappedX(out[2], 10, 0), 190, 1e-4);
  EXPECT_NEAR(MappedY(out[0], 10, 0), 0, 1e-4);
}

PAGX_TEST(PAGXUtilsTest, TextPath_ForceMarginSigns) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* textPath = MakeTextPathNode(doc.get(), "M0 0 L100 0");
  textPath->forceAlignment = true;
  textPath->firstMargin = 10;
  textPath->lastMargin = -10;
  doc->applyLayout();
  std::vector<pagx::Matrix> out;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, MakeThreeGlyphs(), &out));
  ASSERT_EQ(out.size(), 3u);
  EXPECT_NEAR(MappedX(out[0], 10, 0), 20, 1e-4);
  EXPECT_NEAR(MappedX(out[1], 10, 0), 50, 1e-4);
  EXPECT_NEAR(MappedX(out[2], 10, 0), 80, 1e-4);
}

PAGX_TEST(PAGXUtilsTest, TextPath_OpenPathExtendsAndKeepsNegativeSpacing) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* textPath = MakeTextPathNode(doc.get(), "M0 0 L100 0");
  textPath->forceAlignment = true;
  textPath->firstMargin = 80;
  textPath->lastMargin = -80;
  doc->applyLayout();
  std::vector<pagx::Matrix> out;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, MakeThreeGlyphs(), &out));
  ASSERT_EQ(out.size(), 3u);
  EXPECT_NEAR(MappedX(out[0], 10, 0), 90, 1e-4);
  EXPECT_NEAR(MappedX(out[1], 10, 0), 50, 1e-4);
  EXPECT_NEAR(MappedX(out[2], 10, 0), 10, 1e-4);
}

PAGX_TEST(PAGXUtilsTest, TextPath_ForceUsesPerGlyphAdvance) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* textPath = MakeTextPathNode(doc.get(), "M0 0 L200 0");
  textPath->forceAlignment = true;
  doc->applyLayout();
  std::vector<pagx::TextPathGlyphInput> glyphs = {{pagx::Matrix::Translate(0, 10), {10, 0}, 20},
                                                  {pagx::Matrix::Translate(20, 10), {20, 0}, 40},
                                                  {pagx::Matrix::Translate(40, 10), {30, 0}, 60}};
  std::vector<pagx::Matrix> out;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, glyphs, &out));
  ASSERT_EQ(out.size(), 3u);
  EXPECT_NEAR(MappedX(out[0], 10, 0), 10, 1e-4);
  EXPECT_NEAR(MappedX(out[1], 20, 0), 80, 1e-4);
  EXPECT_NEAR(MappedX(out[2], 30, 0), 170, 1e-4);
}

PAGX_TEST(PAGXUtilsTest, TextPath_SingleGlyphForce) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* textPath = MakeTextPathNode(doc.get(), "M0 0 L100 0");
  textPath->forceAlignment = true;
  textPath->firstMargin = 10;
  doc->applyLayout();
  std::vector<pagx::TextPathGlyphInput> glyphs = {{pagx::Matrix::Translate(0, 10), {10, 0}, 20}};
  std::vector<pagx::Matrix> out;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, glyphs, &out));
  ASSERT_EQ(out.size(), 1u);
  EXPECT_NEAR(MappedX(out[0], 10, 0), 20, 1e-4);
}

PAGX_TEST(PAGXUtilsTest, TextPath_ClosedPathWrapAndEndTangent) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* textPath = MakeTextPathNode(doc.get(), "M0 0 L50 0 L50 50 L0 50 Z");
  textPath->firstMargin = -20;
  doc->applyLayout();
  std::vector<pagx::TextPathGlyphInput> glyphs = {{pagx::Matrix::Translate(0, 0), {10, 0}, 20}};
  std::vector<pagx::Matrix> out;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, glyphs, &out));
  EXPECT_NEAR(MappedX(out[0], 10, 0), 0, 1e-4);
  EXPECT_NEAR(MappedY(out[0], 10, 0), 10, 1e-4);
  textPath->firstMargin = 200;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, glyphs, &out));
  EXPECT_NEAR(MappedX(out[0], 10, 0), 10, 1e-4);
  EXPECT_NEAR(MappedY(out[0], 10, 0), 0, 1e-4);
}

PAGX_TEST(PAGXUtilsTest, TextPath_ReversedClosedPathWrapsAgain) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* textPath = MakeTextPathNode(doc.get(), "M0 0 L50 0 L50 50 L0 50 Z");
  textPath->reversed = true;
  textPath->firstMargin = -20;
  doc->applyLayout();
  std::vector<pagx::TextPathGlyphInput> glyphs = {{pagx::Matrix::Translate(0, 0), {10, 0}, 20}};
  std::vector<pagx::Matrix> out;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, glyphs, &out));
  EXPECT_NEAR(MappedX(out[0], 10, 0), 10, 1e-4);
  textPath->firstMargin = 200;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, glyphs, &out));
  EXPECT_NEAR(MappedX(out[0], 10, 0), 0, 1e-4);
  EXPECT_NEAR(MappedY(out[0], 10, 0), 10, 1e-4);
}

PAGX_TEST(PAGXUtilsTest, TextPath_MeasuresFirstContourOnly) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* textPath = MakeTextPathNode(doc.get(), "M0 0 L100 0 M200 200 L200 400");
  textPath->firstMargin = 110;
  doc->applyLayout();
  std::vector<pagx::TextPathGlyphInput> glyphs = {{pagx::Matrix::Translate(0, 0), {0, 0}, 20}};
  std::vector<pagx::Matrix> out;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, glyphs, &out));
  EXPECT_NEAR(MappedX(out[0], 0, 0), 110, 1e-4);
  EXPECT_NEAR(MappedY(out[0], 0, 0), 0, 1e-4);
}

PAGX_TEST(PAGXUtilsTest, TextPath_LayoutScalesPathNotAdvance) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* textPath = MakeTextPathNode(doc.get(), "M0 0 L100 0");
  textPath->width = 200;
  textPath->left = 30;
  textPath->top = 40;
  textPath->forceAlignment = true;
  doc->applyLayout();
  std::vector<pagx::Matrix> out;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, MakeThreeGlyphs(), &out));
  ASSERT_EQ(out.size(), 3u);
  EXPECT_NEAR(MappedX(out[0], 10, 0), 40, 1e-4);
  EXPECT_NEAR(MappedX(out[1], 10, 0), 130, 1e-4);
  EXPECT_NEAR(MappedX(out[2], 10, 0), 220, 1e-4);
  EXPECT_NEAR(MappedY(out[0], 10, 0), 40, 1e-4);
}

PAGX_TEST(PAGXUtilsTest, TextPath_ForceIgnoresBaselineAndKeepsLinearPart) {
  auto doc = pagx::PAGXDocument::Make(300, 200);
  auto* textPath = MakeTextPathNode(doc.get(), "M0 0 L200 0");
  textPath->forceAlignment = true;
  textPath->baselineOrigin = {70, 80};
  textPath->baselineAngle = 45;
  doc->applyLayout();
  auto glyphs = MakeThreeGlyphs();
  glyphs[0].transform = pagx::Matrix::Rotate(90);
  std::vector<pagx::Matrix> out;
  ASSERT_TRUE(pagx::ApplyTextPathToGlyphs(*textPath, glyphs, &out));
  ASSERT_EQ(out.size(), 3u);
  EXPECT_NEAR(MappedX(out[0], 10, 0), 10, 1e-4);
  EXPECT_NEAR(out[0].a, 0, 1e-4);
  EXPECT_NEAR(out[0].b, 1, 1e-4);
  EXPECT_NEAR(out[0].c, -1, 1e-4);
  EXPECT_NEAR(out[0].d, 0, 1e-4);
}

// ---------------------------------------------------------------------------
// MakeTextBoxParams / MakeStandaloneParams
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, MakeTextBoxParams_ExplicitDimensions) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto box = doc->makeNode<pagx::TextBox>();
  box->width = 100.0f;
  box->height = 50.0f;
  box->textAlign = pagx::TextAlign::Center;
  box->paragraphAlign = pagx::ParagraphAlign::Far;
  box->lineHeight = 1.5f;
  box->wordWrap = false;
  auto params = pagx::MakeTextBoxParams(box);
  EXPECT_FLOAT_EQ(params.boxWidth, 100.0f);
  EXPECT_FLOAT_EQ(params.boxHeight, 50.0f);
  EXPECT_EQ(params.textAlign, pagx::TextAlign::Center);
  EXPECT_EQ(params.paragraphAlign, pagx::ParagraphAlign::Far);
  EXPECT_FLOAT_EQ(params.lineHeight, 1.5f);
  EXPECT_FALSE(params.wordWrap);
}

PAGX_TEST(PAGXUtilsTest, MakeTextBoxParams_WithPaddingShrinksInnerDimensions) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto box = doc->makeNode<pagx::TextBox>();
  box->width = 100.0f;
  box->height = 50.0f;
  box->padding = pagx::Padding{10.0f, 20.0f, 5.0f, 15.0f};
  auto params = pagx::MakeTextBoxParams(box);
  EXPECT_FLOAT_EQ(params.boxWidth, 100.0f - 20.0f - 15.0f);
  EXPECT_FLOAT_EQ(params.boxHeight, 50.0f - 10.0f - 5.0f);
}

PAGX_TEST(PAGXUtilsTest, MakeTextBoxParams_PaddingClampsAtZero) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto box = doc->makeNode<pagx::TextBox>();
  box->width = 10.0f;
  box->height = 10.0f;
  box->padding = pagx::Padding{20.0f, 20.0f, 20.0f, 20.0f};
  auto params = pagx::MakeTextBoxParams(box);
  EXPECT_FLOAT_EQ(params.boxWidth, 0.0f);
  EXPECT_FLOAT_EQ(params.boxHeight, 0.0f);
}

PAGX_TEST(PAGXUtilsTest, MakeStandaloneParams_AnchorMapping) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto text = doc->makeNode<pagx::Text>();
  text->textAnchor = pagx::TextAnchor::End;
  text->fontSize = 30.0f;
  auto params = pagx::MakeStandaloneParams(text);
  EXPECT_EQ(params.textAlign, pagx::TextAlign::End);
  EXPECT_FLOAT_EQ(params.textScale, 1.0f);
}

PAGX_TEST(PAGXUtilsTest, MakeStandaloneParams_AnchorCenter) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto text = doc->makeNode<pagx::Text>();
  text->textAnchor = pagx::TextAnchor::Center;
  text->fontSize = 20.0f;
  auto params = pagx::MakeStandaloneParams(text);
  EXPECT_EQ(params.textAlign, pagx::TextAlign::Center);
}

PAGX_TEST(PAGXUtilsTest, MakeStandaloneParams_AnchorStart) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto text = doc->makeNode<pagx::Text>();
  text->textAnchor = pagx::TextAnchor::Start;
  text->fontSize = 25.0f;
  auto params = pagx::MakeStandaloneParams(text);
  EXPECT_EQ(params.textAlign, pagx::TextAlign::Start);
}

PAGX_TEST(PAGXUtilsTest, MakeStandaloneParams_ZeroFontSize) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto text = doc->makeNode<pagx::Text>();
  text->fontSize = 0.0f;
  auto params = pagx::MakeStandaloneParams(text);
  EXPECT_FLOAT_EQ(params.textScale, 1.0f);
}

// ---------------------------------------------------------------------------
// StrokeAlignInset / ApplyStrokeBoxInset
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, StrokeAlignInset_NullStroke) {
  EXPECT_FLOAT_EQ(pagx::StrokeAlignInset(nullptr), 0.0f);
}

PAGX_TEST(PAGXUtilsTest, StrokeAlignInset_ZeroWidth) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 0.0f;
  EXPECT_FLOAT_EQ(pagx::StrokeAlignInset(stroke), 0.0f);
}

PAGX_TEST(PAGXUtilsTest, StrokeAlignInset_Inside) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 8.0f;
  stroke->align = pagx::StrokeAlign::Inside;
  EXPECT_FLOAT_EQ(pagx::StrokeAlignInset(stroke), 4.0f);
}

PAGX_TEST(PAGXUtilsTest, StrokeAlignInset_Outside) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 6.0f;
  stroke->align = pagx::StrokeAlign::Outside;
  EXPECT_FLOAT_EQ(pagx::StrokeAlignInset(stroke), -3.0f);
}

PAGX_TEST(PAGXUtilsTest, StrokeAlignInset_Center) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 4.0f;
  stroke->align = pagx::StrokeAlign::Center;
  EXPECT_FLOAT_EQ(pagx::StrokeAlignInset(stroke), 0.0f);
}

PAGX_TEST(PAGXUtilsTest, ApplyStrokeBoxInset_NoOpForCenter) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 10.0f;
  stroke->align = pagx::StrokeAlign::Center;
  float x = 0, y = 0, w = 50, h = 30;
  pagx::ApplyStrokeBoxInset(stroke, x, y, w, h);
  EXPECT_FLOAT_EQ(x, 0);
  EXPECT_FLOAT_EQ(y, 0);
  EXPECT_FLOAT_EQ(w, 50);
  EXPECT_FLOAT_EQ(h, 30);
}

PAGX_TEST(PAGXUtilsTest, ApplyStrokeBoxInset_Inside) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 8.0f;
  stroke->align = pagx::StrokeAlign::Inside;
  float x = 0, y = 0, w = 100, h = 60;
  float roundness = 12.0f;
  pagx::ApplyStrokeBoxInset(stroke, x, y, w, h, &roundness);
  EXPECT_FLOAT_EQ(x, 4.0f);
  EXPECT_FLOAT_EQ(y, 4.0f);
  EXPECT_FLOAT_EQ(w, 92.0f);
  EXPECT_FLOAT_EQ(h, 52.0f);
  EXPECT_FLOAT_EQ(roundness, 8.0f);
}

PAGX_TEST(PAGXUtilsTest, ApplyStrokeBoxInset_Outside) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 6.0f;
  stroke->align = pagx::StrokeAlign::Outside;
  float x = 10, y = 10, w = 40, h = 40;
  pagx::ApplyStrokeBoxInset(stroke, x, y, w, h);
  EXPECT_FLOAT_EQ(x, 7.0f);
  EXPECT_FLOAT_EQ(y, 7.0f);
  EXPECT_FLOAT_EQ(w, 46.0f);
  EXPECT_FLOAT_EQ(h, 46.0f);
}

PAGX_TEST(PAGXUtilsTest, ApplyStrokeBoxInset_ClampsToHalfBox) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto stroke = doc->makeNode<pagx::Stroke>();
  stroke->width = 200.0f;  // way larger than the box
  stroke->align = pagx::StrokeAlign::Inside;
  float x = 0, y = 0, w = 20, h = 30;
  float roundness = 5.0f;
  pagx::ApplyStrokeBoxInset(stroke, x, y, w, h, &roundness);
  // inset is clamped to min(w, h) / 2 = 10.
  EXPECT_FLOAT_EQ(x, 10.0f);
  EXPECT_FLOAT_EQ(y, 10.0f);
  EXPECT_FLOAT_EQ(w, 0.0f);
  EXPECT_FLOAT_EQ(h, 10.0f);
  EXPECT_FLOAT_EQ(roundness, 0.0f);
}

// ---------------------------------------------------------------------------
// FindModifierTextBox
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, FindModifierTextBox_EmptyList) {
  std::vector<pagx::Element*> contents;
  EXPECT_EQ(pagx::FindModifierTextBox(contents), nullptr);
}

PAGX_TEST(PAGXUtilsTest, FindModifierTextBox_ContainerSkipped) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto box = doc->makeNode<pagx::TextBox>();
  auto child = doc->makeNode<pagx::Text>();
  box->elements.push_back(child);
  std::vector<pagx::Element*> contents = {box};
  // Container TextBox (with elements) is not a modifier-only box; expect nullptr.
  EXPECT_EQ(pagx::FindModifierTextBox(contents), nullptr);
}

PAGX_TEST(PAGXUtilsTest, FindModifierTextBox_ModifierOnly) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto modifier = doc->makeNode<pagx::TextBox>();
  std::vector<pagx::Element*> contents = {modifier};
  EXPECT_EQ(pagx::FindModifierTextBox(contents), modifier);
}

PAGX_TEST(PAGXUtilsTest, FindModifierTextBox_PrefersFirst) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto first = doc->makeNode<pagx::TextBox>();
  auto second = doc->makeNode<pagx::TextBox>();
  std::vector<pagx::Element*> contents = {first, second};
  EXPECT_EQ(pagx::FindModifierTextBox(contents), first);
}

// ---------------------------------------------------------------------------
// DetectTextLang
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, DetectTextLang_EmptyDefault) {
  EXPECT_EQ(pagx::DetectTextLang(""), "en-US");
}

PAGX_TEST(PAGXUtilsTest, DetectTextLang_ASCII) {
  EXPECT_EQ(pagx::DetectTextLang("hello world"), "en-US");
}

PAGX_TEST(PAGXUtilsTest, DetectTextLang_CJKHan) {
  // 中文
  EXPECT_EQ(pagx::DetectTextLang("\xe4\xb8\xad\xe6\x96\x87"), "zh-CN");
}

PAGX_TEST(PAGXUtilsTest, DetectTextLang_Hiragana) {
  // あ (U+3042)
  EXPECT_EQ(pagx::DetectTextLang("\xe3\x81\x82"), "zh-CN");
}

PAGX_TEST(PAGXUtilsTest, DetectTextLang_Hebrew) {
  // א (U+05D0)
  EXPECT_EQ(pagx::DetectTextLang("\xd7\x90"), "he-IL");
}

PAGX_TEST(PAGXUtilsTest, DetectTextLang_Arabic) {
  // ا (U+0627)
  EXPECT_EQ(pagx::DetectTextLang("\xd8\xa7"), "ar-SA");
}

PAGX_TEST(PAGXUtilsTest, DetectTextLang_HangulSyllables) {
  // 가 (U+AC00)
  EXPECT_EQ(pagx::DetectTextLang("\xea\xb0\x80"), "zh-CN");
}

// ---------------------------------------------------------------------------
// HasRTLParagraphBase
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, HasRTLParagraphBase_Empty) {
  EXPECT_FALSE(pagx::HasRTLParagraphBase(""));
}

PAGX_TEST(PAGXUtilsTest, HasRTLParagraphBase_LatinIsLTR) {
  EXPECT_FALSE(pagx::HasRTLParagraphBase("Hello"));
}

PAGX_TEST(PAGXUtilsTest, HasRTLParagraphBase_Hebrew) {
  EXPECT_TRUE(pagx::HasRTLParagraphBase("\xd7\x90"));
}

PAGX_TEST(PAGXUtilsTest, HasRTLParagraphBase_Arabic) {
  EXPECT_TRUE(pagx::HasRTLParagraphBase("\xd8\xa7"));
}

PAGX_TEST(PAGXUtilsTest, HasRTLParagraphBase_DigitsAreNeutral) {
  // Pure digits / punctuation have no strong directional character → defaults to LTR.
  EXPECT_FALSE(pagx::HasRTLParagraphBase("123 - !"));
}

PAGX_TEST(PAGXUtilsTest, HasRTLParagraphBase_DigitsBeforeRTL) {
  // Leading neutral digits, RTL letter wins.
  EXPECT_TRUE(pagx::HasRTLParagraphBase("12 \xd7\x90"));
}

PAGX_TEST(PAGXUtilsTest, HasRTLParagraphBase_CyrillicIsLTR) {
  // А (U+0410)
  EXPECT_FALSE(pagx::HasRTLParagraphBase("\xd0\x90"));
}

// ---------------------------------------------------------------------------
// IterateUTF8Codepoints (template helper) — covered via DetectTextLang already,
// but verify it stops on visitor returning false and skips truncated bytes.
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, IterateUTF8Codepoints_VisitorEarlyExit) {
  struct StopAtThird {
    int count = 0;
    bool operator()(uint32_t) {
      ++count;
      return count < 3;
    }
  } visitor;
  pagx::IterateUTF8Codepoints("abcdef", visitor);
  EXPECT_EQ(visitor.count, 3);
}

PAGX_TEST(PAGXUtilsTest, IterateUTF8Codepoints_TruncatedTrailingByteSkipped) {
  struct CollectAll {
    std::vector<uint32_t> seen;
    bool operator()(uint32_t cp) {
      seen.push_back(cp);
      return true;
    }
  } visitor;
  // "A" followed by the lead byte of a 2-byte sequence with no continuation.
  std::string truncated = "A\xC3";
  pagx::IterateUTF8Codepoints(truncated, visitor);
  ASSERT_EQ(visitor.seen.size(), 1u);
  EXPECT_EQ(visitor.seen[0], 0x41u);
}

// ---------------------------------------------------------------------------
// BuildLayerMatrix — matrix3D path
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest,
          BuildLayerMatrix_Matrix3DOverridesAuthoredTransformAndKeepsLayoutPosition) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  layer->matrix = pagx::Matrix::Scale(10.0f, 10.0f);
  layer->x = 50.0f;
  layer->y = 60.0f;
  layer->setLayoutPosition(nullptr, 11.0f, 13.0f);
  // 2x scale on x, 3x scale on y, +5/+7 translation. Column-major layout:
  // values[0..3] = column 0, [4..7] = column 1, [12..15] = column 3.
  layer->matrix3D.values[0] = 2.0f;
  layer->matrix3D.values[5] = 3.0f;
  layer->matrix3D.values[12] = 5.0f;
  layer->matrix3D.values[13] = 7.0f;
  auto m = pagx::BuildLayerMatrix(layer);
  EXPECT_FLOAT_EQ(m.a, 2.0f);
  EXPECT_FLOAT_EQ(m.d, 3.0f);
  EXPECT_FLOAT_EQ(m.tx, 16.0f);
  EXPECT_FLOAT_EQ(m.ty, 20.0f);
}

// ---------------------------------------------------------------------------
// SVGFeatureProbe — element-level probe
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_EmptyElements) {
  std::vector<pagx::Element*> empty;
  auto flags = pagx::ProbeElementsFeaturesForSVG(empty);
  EXPECT_FALSE(flags.needsRasterization());
  EXPECT_FALSE(flags.hasTextPath);
  EXPECT_FALSE(flags.hasTextModifier);
  EXPECT_FALSE(flags.hasConicGradient);
  EXPECT_FALSE(flags.hasDiamondGradient);
}

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_SkipsNullElement) {
  std::vector<pagx::Element*> elements = {nullptr};
  auto flags = pagx::ProbeElementsFeaturesForSVG(elements);
  EXPECT_FALSE(flags.needsRasterization());
}

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_TextPath) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto tp = doc->makeNode<pagx::TextPath>();
  std::vector<pagx::Element*> elements = {tp};
  auto flags = pagx::ProbeElementsFeaturesForSVG(elements);
  EXPECT_TRUE(flags.hasTextPath);
  EXPECT_TRUE(flags.needsRasterization());
}

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_TextModifier) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto tm = doc->makeNode<pagx::TextModifier>();
  std::vector<pagx::Element*> elements = {tm};
  auto flags = pagx::ProbeElementsFeaturesForSVG(elements);
  EXPECT_TRUE(flags.hasTextModifier);
}

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_ConicGradientInFill) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto fill = doc->makeNode<pagx::Fill>();
  auto grad = doc->makeNode<pagx::ConicGradient>();
  fill->color = grad;
  std::vector<pagx::Element*> elements = {fill};
  auto flags = pagx::ProbeElementsFeaturesForSVG(elements);
  EXPECT_TRUE(flags.hasConicGradient);
}

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_DiamondGradientInStroke) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto stroke = doc->makeNode<pagx::Stroke>();
  auto grad = doc->makeNode<pagx::DiamondGradient>();
  stroke->color = grad;
  std::vector<pagx::Element*> elements = {stroke};
  auto flags = pagx::ProbeElementsFeaturesForSVG(elements);
  EXPECT_TRUE(flags.hasDiamondGradient);
}

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_FillWithSolidColor) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  fill->color = solid;
  std::vector<pagx::Element*> elements = {fill};
  auto flags = pagx::ProbeElementsFeaturesForSVG(elements);
  EXPECT_FALSE(flags.hasConicGradient);
  EXPECT_FALSE(flags.hasDiamondGradient);
  EXPECT_FALSE(flags.needsRasterization());
}

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_FillWithNullColor) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto fill = doc->makeNode<pagx::Fill>();
  std::vector<pagx::Element*> elements = {fill};
  auto flags = pagx::ProbeElementsFeaturesForSVG(elements);
  EXPECT_FALSE(flags.needsRasterization());
}

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_NestedGroup) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto outer = doc->makeNode<pagx::Group>();
  auto inner = doc->makeNode<pagx::Group>();
  auto tp = doc->makeNode<pagx::TextPath>();
  inner->elements.push_back(tp);
  outer->elements.push_back(inner);
  std::vector<pagx::Element*> elements = {outer};
  auto flags = pagx::ProbeElementsFeaturesForSVG(elements);
  EXPECT_TRUE(flags.hasTextPath);
}

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_TextBoxRecurses) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto box = doc->makeNode<pagx::TextBox>();
  auto tm = doc->makeNode<pagx::TextModifier>();
  box->elements.push_back(tm);
  std::vector<pagx::Element*> elements = {box};
  auto flags = pagx::ProbeElementsFeaturesForSVG(elements);
  EXPECT_TRUE(flags.hasTextModifier);
}

// ---------------------------------------------------------------------------
// SVGFeatureProbe — layer-level probe
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_NullLayer) {
  auto flags = pagx::ProbeLayerFeaturesForSVG(nullptr);
  EXPECT_FALSE(flags.needsRasterization());
}

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_InvisibleLayer) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  layer->visible = false;
  auto tp = doc->makeNode<pagx::TextPath>();
  layer->contents.push_back(tp);
  auto flags = pagx::ProbeLayerFeaturesForSVG(layer);
  EXPECT_FALSE(flags.needsRasterization());
}

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_VisibleLayerWithFeature) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  auto fill = doc->makeNode<pagx::Fill>();
  auto grad = doc->makeNode<pagx::ConicGradient>();
  fill->color = grad;
  layer->contents.push_back(fill);
  auto flags = pagx::ProbeLayerFeaturesForSVG(layer);
  EXPECT_TRUE(flags.hasConicGradient);
  EXPECT_TRUE(flags.needsRasterization());
}

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_StrokeWithSolidColor) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto stroke = doc->makeNode<pagx::Stroke>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  stroke->color = solid;
  std::vector<pagx::Element*> elements = {stroke};
  auto flags = pagx::ProbeElementsFeaturesForSVG(elements);
  EXPECT_FALSE(flags.needsRasterization());
}

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_GroupConicGradient) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto group = doc->makeNode<pagx::Group>();
  auto fill = doc->makeNode<pagx::Fill>();
  auto grad = doc->makeNode<pagx::ConicGradient>();
  fill->color = grad;
  group->elements.push_back(fill);
  std::vector<pagx::Element*> elements = {group};
  auto flags = pagx::ProbeElementsFeaturesForSVG(elements);
  EXPECT_TRUE(flags.hasConicGradient);
}

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_TextBoxWithDiamondGradient) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto box = doc->makeNode<pagx::TextBox>();
  auto stroke = doc->makeNode<pagx::Stroke>();
  auto grad = doc->makeNode<pagx::DiamondGradient>();
  stroke->color = grad;
  box->elements.push_back(stroke);
  std::vector<pagx::Element*> elements = {box};
  auto flags = pagx::ProbeElementsFeaturesForSVG(elements);
  EXPECT_TRUE(flags.hasDiamondGradient);
}

PAGX_TEST(PAGXUtilsTest, SVGFeatureProbe_VisibleLayerWithoutFeatures) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto layer = doc->makeNode<pagx::Layer>();
  auto fill = doc->makeNode<pagx::Fill>();
  auto solid = doc->makeNode<pagx::SolidColor>();
  fill->color = solid;
  layer->contents.push_back(fill);
  auto flags = pagx::ProbeLayerFeaturesForSVG(layer);
  EXPECT_FALSE(flags.needsRasterization());
}

// ---------------------------------------------------------------------------
// SVGPathParser — PathDataFromSVGString
// ---------------------------------------------------------------------------

PAGX_TEST(PAGXUtilsTest, SVGPathParser_EmptyString) {
  auto path = pagx::PathDataFromSVGString("");
  EXPECT_TRUE(path.isEmpty());
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_MoveLineClose) {
  auto path = pagx::PathDataFromSVGString("M10 20 L30 40 Z");
  ASSERT_EQ(path.verbs().size(), 3u);
  EXPECT_EQ(path.verbs()[0], pagx::PathVerb::Move);
  EXPECT_EQ(path.verbs()[1], pagx::PathVerb::Line);
  EXPECT_EQ(path.verbs()[2], pagx::PathVerb::Close);
  EXPECT_FLOAT_EQ(path.points()[0].x, 10.0f);
  EXPECT_FLOAT_EQ(path.points()[0].y, 20.0f);
  EXPECT_FLOAT_EQ(path.points()[1].x, 30.0f);
  EXPECT_FLOAT_EQ(path.points()[1].y, 40.0f);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_RelativeMoveAndLine) {
  // Lower-case commands are relative to the current point.
  auto path = pagx::PathDataFromSVGString("m5 5 l10 10");
  ASSERT_EQ(path.verbs().size(), 2u);
  EXPECT_EQ(path.verbs()[0], pagx::PathVerb::Move);
  EXPECT_EQ(path.verbs()[1], pagx::PathVerb::Line);
  EXPECT_FLOAT_EQ(path.points()[0].x, 5.0f);
  EXPECT_FLOAT_EQ(path.points()[0].y, 5.0f);
  EXPECT_FLOAT_EQ(path.points()[1].x, 15.0f);
  EXPECT_FLOAT_EQ(path.points()[1].y, 15.0f);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_HorizontalAndVerticalLines) {
  // H and V commands and their relative variants.
  auto path = pagx::PathDataFromSVGString("M0 0 H50 V20 h-10 v-5");
  ASSERT_EQ(path.verbs().size(), 5u);
  EXPECT_EQ(path.verbs()[1], pagx::PathVerb::Line);
  EXPECT_FLOAT_EQ(path.points()[1].x, 50.0f);
  EXPECT_FLOAT_EQ(path.points()[1].y, 0.0f);
  EXPECT_FLOAT_EQ(path.points()[2].x, 50.0f);
  EXPECT_FLOAT_EQ(path.points()[2].y, 20.0f);
  EXPECT_FLOAT_EQ(path.points()[3].x, 40.0f);
  EXPECT_FLOAT_EQ(path.points()[3].y, 20.0f);
  EXPECT_FLOAT_EQ(path.points()[4].x, 40.0f);
  EXPECT_FLOAT_EQ(path.points()[4].y, 15.0f);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_QuadAndCubicCurves) {
  auto path = pagx::PathDataFromSVGString("M0 0 Q10 20 30 40 C50 60 70 80 90 100");
  ASSERT_EQ(path.verbs().size(), 3u);
  EXPECT_EQ(path.verbs()[1], pagx::PathVerb::Quad);
  EXPECT_EQ(path.verbs()[2], pagx::PathVerb::Cubic);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_SmoothCubic) {
  // S after C uses the reflected control point. The reflected x/y of the
  // previous C ends at (40,40) reflected from control (10,30) -> (70,50).
  auto path = pagx::PathDataFromSVGString("M0 0 C10 10 20 30 40 40 S60 60 80 80");
  ASSERT_EQ(path.verbs().size(), 3u);
  EXPECT_EQ(path.verbs()[2], pagx::PathVerb::Cubic);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_SmoothQuad) {
  auto path = pagx::PathDataFromSVGString("M0 0 Q10 20 30 40 T60 80");
  ASSERT_EQ(path.verbs().size(), 3u);
  EXPECT_EQ(path.verbs()[2], pagx::PathVerb::Quad);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_SmoothCubicWithoutPriorCubic) {
  // S / T without a prior C / Q reuse the current point as control1.
  auto path = pagx::PathDataFromSVGString("M0 0 S10 10 20 20");
  ASSERT_EQ(path.verbs().size(), 2u);
  EXPECT_EQ(path.verbs()[1], pagx::PathVerb::Cubic);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_SmoothQuadWithoutPriorQuad) {
  auto path = pagx::PathDataFromSVGString("M0 0 T10 10");
  ASSERT_EQ(path.verbs().size(), 2u);
  EXPECT_EQ(path.verbs()[1], pagx::PathVerb::Quad);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_ImplicitContinuationAfterMove) {
  // Pairs after M continue as implicit L (uppercase) / l (lowercase).
  auto path = pagx::PathDataFromSVGString("M0 0 10 10 20 20");
  ASSERT_EQ(path.verbs().size(), 3u);
  EXPECT_EQ(path.verbs()[1], pagx::PathVerb::Line);
  EXPECT_EQ(path.verbs()[2], pagx::PathVerb::Line);
  EXPECT_FLOAT_EQ(path.points()[1].x, 10.0f);
  EXPECT_FLOAT_EQ(path.points()[1].y, 10.0f);
  EXPECT_FLOAT_EQ(path.points()[2].x, 20.0f);
  EXPECT_FLOAT_EQ(path.points()[2].y, 20.0f);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_ArcQuarterCircle) {
  // Arc command should generate cubic segments.
  auto path = pagx::PathDataFromSVGString("M0 0 A10 10 0 0 1 10 10");
  EXPECT_GT(path.verbs().size(), 1u);
  EXPECT_EQ(path.verbs()[0], pagx::PathVerb::Move);
  bool sawCubic = false;
  for (auto v : path.verbs()) {
    if (v == pagx::PathVerb::Cubic) {
      sawCubic = true;
      break;
    }
  }
  EXPECT_TRUE(sawCubic);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_ArcZeroRadiusFallsBackToLine) {
  // rx == 0 falls back to a straight line.
  auto path = pagx::PathDataFromSVGString("M0 0 A0 0 0 0 0 50 0");
  ASSERT_EQ(path.verbs().size(), 2u);
  EXPECT_EQ(path.verbs()[1], pagx::PathVerb::Line);
  EXPECT_FLOAT_EQ(path.points()[1].x, 50.0f);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_ArcLargeArcFullCircle) {
  // Endpoints coincide → near-full sweep; large-arc forces a full sweep.
  auto path = pagx::PathDataFromSVGString("M50 0 A50 50 0 1 1 49.99 0");
  EXPECT_GT(path.verbs().size(), 1u);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_NumberWithExponentAndSign) {
  auto path = pagx::PathDataFromSVGString("M+1.5e1 -2.5e1");
  ASSERT_EQ(path.verbs().size(), 1u);
  EXPECT_FLOAT_EQ(path.points()[0].x, 15.0f);
  EXPECT_FLOAT_EQ(path.points()[0].y, -25.0f);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_LeadingDot) {
  // ".5" should parse as 0.5.
  auto path = pagx::PathDataFromSVGString("M.5 .25");
  ASSERT_EQ(path.verbs().size(), 1u);
  EXPECT_FLOAT_EQ(path.points()[0].x, 0.5f);
  EXPECT_FLOAT_EQ(path.points()[0].y, 0.25f);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_CommasAsSeparators) {
  auto path = pagx::PathDataFromSVGString("M10,20,30,40");
  ASSERT_EQ(path.verbs().size(), 2u);
  EXPECT_EQ(path.verbs()[1], pagx::PathVerb::Line);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_InvalidNumberRecovers) {
  // Garbage between commands triggers the recovery path that skips to the
  // next letter without erroring.
  auto path = pagx::PathDataFromSVGString("M0 0 garbage L10 10");
  // Recovery must keep both commands intact: the Move at (0,0) and the LineTo at (10,10). Without
  // the count + endpoint assertions, a regression that drops the L command (or that consumes the
  // garbage as a malformed coordinate and corrupts the next number) would silently still satisfy
  // the original "verbs >= 2 and first is Move" check.
  ASSERT_EQ(path.verbs().size(), 2u);
  EXPECT_EQ(path.verbs()[0], pagx::PathVerb::Move);
  EXPECT_EQ(path.verbs()[1], pagx::PathVerb::Line);
  ASSERT_GE(path.points().size(), 2u);
  EXPECT_FLOAT_EQ(path.points()[0].x, 0.0f);
  EXPECT_FLOAT_EQ(path.points()[0].y, 0.0f);
  EXPECT_FLOAT_EQ(path.points()[1].x, 10.0f);
  EXPECT_FLOAT_EQ(path.points()[1].y, 10.0f);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_UnknownCommandSkipped) {
  // Unknown letter triggers the default branch and the parser advances past it.
  auto path = pagx::PathDataFromSVGString("X M5 5 L20 30");
  // The recovery skips X and then consumes both M and L. Asserting the second endpoint guards
  // against a regression that re-eats the unknown command's bytes and corrupts the L payload.
  ASSERT_EQ(path.verbs().size(), 2u);
  EXPECT_EQ(path.verbs()[0], pagx::PathVerb::Move);
  EXPECT_EQ(path.verbs()[1], pagx::PathVerb::Line);
  ASSERT_GE(path.points().size(), 2u);
  EXPECT_FLOAT_EQ(path.points()[0].x, 5.0f);
  EXPECT_FLOAT_EQ(path.points()[0].y, 5.0f);
  EXPECT_FLOAT_EQ(path.points()[1].x, 20.0f);
  EXPECT_FLOAT_EQ(path.points()[1].y, 30.0f);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_ZAfterLineKeepsCurrent) {
  // After Z, the current point should reset to the start of the contour.
  auto path = pagx::PathDataFromSVGString("M10 10 L20 20 Z L30 30");
  ASSERT_EQ(path.verbs().size(), 4u);
  EXPECT_EQ(path.verbs()[2], pagx::PathVerb::Close);
  EXPECT_EQ(path.verbs()[3], pagx::PathVerb::Line);
}

// ---------------------------------------------------------------------------
// SVGPathParser — PathDataToSVGString
// ---------------------------------------------------------------------------

PAGX_TEST_PRIVATE(PAGXUtilsTest, SVGPathParser_ToSVGStringEmpty) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
    pagx::PathData empty;
    EXPECT_EQ(pagx::PathDataToSVGString(empty), "");
  )
  // clang-format on
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_ToSVGStringAllVerbs) {
  // Round-trip through the parser to construct a PathData with every verb,
  // then ensure each command letter appears in the serialized output.
  auto path = pagx::PathDataFromSVGString("M0 0 L10 0 Q15 5 20 0 C25 -5 30 -5 35 0 Z");
  auto out = pagx::PathDataToSVGString(path);
  EXPECT_NE(out.find("M"), std::string::npos);
  EXPECT_NE(out.find("L"), std::string::npos);
  EXPECT_NE(out.find("Q"), std::string::npos);
  EXPECT_NE(out.find("C"), std::string::npos);
  EXPECT_NE(out.find("Z"), std::string::npos);
}

PAGX_TEST(PAGXUtilsTest, SVGPathParser_ToSVGStringRoundTripPreservesGeometry) {
  auto original = pagx::PathDataFromSVGString("M5 10 L20 30 L40 60 Z");
  auto serialized = pagx::PathDataToSVGString(original);
  auto restored = pagx::PathDataFromSVGString(serialized);
  ASSERT_EQ(original.verbs().size(), restored.verbs().size());
  ASSERT_EQ(original.points().size(), restored.points().size());
  for (size_t i = 0; i < original.points().size(); ++i) {
    EXPECT_FLOAT_EQ(original.points()[i].x, restored.points()[i].x);
    EXPECT_FLOAT_EQ(original.points()[i].y, restored.points()[i].y);
  }
}

// `<Image>` may only carry PNG/JPEG/WebP/GIF, so the detector has to name the formats that reach a
// document from the outside (AVIF/HEIC via a CDN, SVG via an inlined icon) rather than reporting
// them as unknown — a serializer that cannot name a format has to either mislabel it or drop it,
// and both hide the problem from `pagx verify`.
PAGX_TEST(PAGXUtilsTest, DetectImageMimeNamesFormatsOutsideTheSupportedSet) {
  const uint8_t png[] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  EXPECT_STREQ(pagx::DetectImageMime(png, sizeof(png)), "image/png");
  const uint8_t jpeg[] = {0xFF, 0xD8, 0xFF, 0xE0};
  EXPECT_STREQ(pagx::DetectImageMime(jpeg, sizeof(jpeg)), "image/jpeg");
  const uint8_t webp[] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P'};
  EXPECT_STREQ(pagx::DetectImageMime(webp, sizeof(webp)), "image/webp");
  const uint8_t gif[] = {'G', 'I', 'F', '8', '9', 'a'};
  EXPECT_STREQ(pagx::DetectImageMime(gif, sizeof(gif)), "image/gif");

  // ISO-BMFF containers are told apart by their brand: the major brand, or — for files that
  // declare the generic `mif1` major brand — a compatible brand listed later in the `ftyp` box.
  // The AVIF family is tested first so a payload that names both families (an AVIF written by a
  // tool that kept the source HEVC brand) is reported as AVIF.
  const uint8_t avif[] = {0, 0, 0, 0x18, 'f', 't', 'y', 'p', 'a', 'v', 'i', 'f',
                          0, 0, 0, 0,    'a', 'v', 'i', 'f', 'm', 'i', 'f', '1'};
  EXPECT_STREQ(pagx::DetectImageMime(avif, sizeof(avif)), "image/avif");
  const uint8_t heic[] = {0,   0,   0, 0x14, 'f', 't', 'y', 'p', 'h', 'e',
                          'i', 'c', 0, 0,    0,   0,   'm', 'i', 'f', '1'};
  EXPECT_STREQ(pagx::DetectImageMime(heic, sizeof(heic)), "image/heic");
  // The generic major brand with the real codec named only in the compatible-brand list.
  const uint8_t avifGenericBrand[] = {0,   0,   0, 0x14, 'f', 't', 'y', 'p', 'm', 'i',
                                      'f', '1', 0, 0,    0,   0,   'a', 'v', 'i', 'f'};
  EXPECT_STREQ(pagx::DetectImageMime(avifGenericBrand, sizeof(avifGenericBrand)), "image/avif");
  // A generic `mif1` container whose compatible list names no codec family (`miaf` is the generic
  // HEIF image brand) declares neither AV1 nor HEVC, so it stays unknown instead of being reported
  // as HEIC.
  const uint8_t heifGenericBrand[] = {0,   0,   0, 0x14, 'f', 't', 'y', 'p', 'm', 'i',
                                      'f', '1', 0, 0,    0,   0,   'm', 'i', 'a', 'f'};
  EXPECT_EQ(pagx::DetectImageMime(heifGenericBrand, sizeof(heifGenericBrand)), nullptr);

  const std::string svg = "<svg width=\"14\" height=\"5\"></svg>";
  EXPECT_STREQ(pagx::DetectImageMime(reinterpret_cast<const uint8_t*>(svg.data()), svg.size()),
               "image/svg+xml");
  const std::string xml = "<?xml version=\"1.0\"?>\n<svg viewBox=\"0 0 4 4\"/>";
  EXPECT_STREQ(pagx::DetectImageMime(reinterpret_cast<const uint8_t*>(xml.data()), xml.size()),
               "image/svg+xml");

  const uint8_t unknown[] = {0x01, 0x02, 0x03, 0x04};
  EXPECT_EQ(pagx::DetectImageMime(unknown, sizeof(unknown)), nullptr);
  EXPECT_EQ(pagx::DetectImageMime(nullptr, 0), nullptr);
}

// The supported set is the contract every renderer is bound by, so it is asserted here rather than
// left to each caller to re-derive from the spec.
PAGX_TEST(PAGXUtilsTest, IsSupportedImageMimePinsTheSpecSet) {
  EXPECT_TRUE(pagx::IsSupportedImageMime("image/png"));
  EXPECT_TRUE(pagx::IsSupportedImageMime("image/jpeg"));
  EXPECT_TRUE(pagx::IsSupportedImageMime("image/webp"));
  EXPECT_TRUE(pagx::IsSupportedImageMime("image/gif"));
  EXPECT_FALSE(pagx::IsSupportedImageMime("image/avif"));
  EXPECT_FALSE(pagx::IsSupportedImageMime("image/heic"));
  EXPECT_FALSE(pagx::IsSupportedImageMime("image/svg+xml"));
  EXPECT_FALSE(pagx::IsSupportedImageMime("application/octet-stream"));
  EXPECT_FALSE(pagx::IsSupportedImageMime(nullptr));
}

// ST31: vector and bitmap glyphs of one run must stay in glyph order so the writer can paint them
// back to back; the two-list API loses that interleaving.
PAGX_TEST(PAGXUtilsTest, ComputeGlyphDrawItems_PreservesGlyphOrder) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto* pathGlyph = doc->makeNode<pagx::Glyph>();
  pathGlyph->path = doc->makeNode<pagx::PathData>();
  *pathGlyph->path = pagx::PathDataFromSVGString("M0 0 L10 0 L10 10 Z");
  pathGlyph->advance = 10.0f;
  font->glyphs.push_back(pathGlyph);
  auto* imageGlyph = doc->makeNode<pagx::Glyph>();
  imageGlyph->image = doc->makeNode<pagx::Image>();
  imageGlyph->advance = 10.0f;
  font->glyphs.push_back(imageGlyph);

  auto* text = doc->makeNode<pagx::Text>();
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 1000.0f;
  run->glyphs = {1, 2, 1};
  text->glyphRuns.push_back(run);

  auto items = pagx::ComputeGlyphDrawItems(*text, 0, 0);
  ASSERT_EQ(items.size(), 3u);
  EXPECT_NE(items[0].pathData, nullptr);
  EXPECT_EQ(items[0].image, nullptr);
  EXPECT_NE(items[1].image, nullptr);
  EXPECT_EQ(items[1].pathData, nullptr);
  EXPECT_NE(items[2].pathData, nullptr);
}

// ---------------------------------------------------------------------------
// TextSelectorEvaluator
// ---------------------------------------------------------------------------

// Index units address characters directly: [1, 3) selects the middle two of four.
PAGX_TEST(PAGXUtilsTest, TextSelectorWeight_IndexRange) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->unit = pagx::SelectorUnit::Index;
  selector->start = 1.0f;
  selector->end = 3.0f;
  pagx::TextSelectorEvaluator evaluator({selector}, 4);
  EXPECT_FLOAT_EQ(evaluator.weight(0), 0.0f);
  EXPECT_FLOAT_EQ(evaluator.weight(1), 1.0f);
  EXPECT_FLOAT_EQ(evaluator.weight(2), 1.0f);
  EXPECT_FLOAT_EQ(evaluator.weight(3), 0.0f);
}

// The offset is applied after the range is normalized, so it stays a fraction of the text length
// even for Index ranges. [0, 2) of 4 characters is [0, 0.5]; +2 lands outside the text.
PAGX_TEST(PAGXUtilsTest, TextSelectorWeight_IndexRangeWithOffset) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->unit = pagx::SelectorUnit::Index;
  selector->start = 0.0f;
  selector->end = 2.0f;
  selector->offset = 2.0f;
  pagx::TextSelectorEvaluator evaluator({selector}, 4);
  for (size_t i = 0; i < 4; i++) {
    EXPECT_FLOAT_EQ(evaluator.weight(i), 0.0f);
  }
  selector->offset = 0.25f;
  pagx::TextSelectorEvaluator shifted({selector}, 4);
  EXPECT_FLOAT_EQ(shifted.weight(0), 0.0f);
  EXPECT_FLOAT_EQ(shifted.weight(1), 1.0f);
  EXPECT_FLOAT_EQ(shifted.weight(2), 1.0f);
  EXPECT_FLOAT_EQ(shifted.weight(3), 0.0f);
}

// Index and Percentage ranges select the same characters when their normalized spans match.
PAGX_TEST(PAGXUtilsTest, TextSelectorWeight_IndexMatchesPercentage) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* byIndex = doc->makeNode<pagx::RangeSelector>();
  byIndex->unit = pagx::SelectorUnit::Index;
  byIndex->start = 1.0f;
  byIndex->end = 3.0f;
  auto* byPercentage = doc->makeNode<pagx::RangeSelector>();
  byPercentage->unit = pagx::SelectorUnit::Percentage;
  byPercentage->start = 0.25f;
  byPercentage->end = 0.75f;
  pagx::TextSelectorEvaluator indexEvaluator({byIndex}, 4);
  pagx::TextSelectorEvaluator percentageEvaluator({byPercentage}, 4);
  for (size_t i = 0; i < 4; i++) {
    EXPECT_FLOAT_EQ(indexEvaluator.weight(i), percentageEvaluator.weight(i));
  }
}

// Later selectors merge with their own mode: Subtract multiplies the remainder, Intersect takes
// the product, Min/Max clamp toward the smaller/larger factor, Difference takes the absolute gap.
PAGX_TEST(PAGXUtilsTest, TextSelectorWeight_CombinationModes) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* first = doc->makeNode<pagx::RangeSelector>();
  first->unit = pagx::SelectorUnit::Percentage;
  first->start = 0.0f;
  first->end = 1.0f;
  auto* second = doc->makeNode<pagx::RangeSelector>();
  second->unit = pagx::SelectorUnit::Percentage;
  second->start = 0.5f;
  second->end = 1.0f;
  second->mode = pagx::SelectorMode::Subtract;
  pagx::TextSelectorEvaluator subtract({first, second}, 4);
  EXPECT_FLOAT_EQ(subtract.weight(0), 1.0f);
  EXPECT_FLOAT_EQ(subtract.weight(1), 1.0f);
  EXPECT_FLOAT_EQ(subtract.weight(2), 0.0f);
  EXPECT_FLOAT_EQ(subtract.weight(3), 0.0f);

  second->mode = pagx::SelectorMode::Intersect;
  pagx::TextSelectorEvaluator intersect({first, second}, 4);
  EXPECT_FLOAT_EQ(intersect.weight(0), 0.0f);
  EXPECT_FLOAT_EQ(intersect.weight(2), 1.0f);

  second->mode = pagx::SelectorMode::Difference;
  pagx::TextSelectorEvaluator difference({first, second}, 4);
  EXPECT_FLOAT_EQ(difference.weight(0), 1.0f);
  EXPECT_FLOAT_EQ(difference.weight(2), 0.0f);
}

// RampUp weights each character by its center's position inside the range.
PAGX_TEST(PAGXUtilsTest, TextSelectorWeight_RampUpUsesCharacterCenter) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->unit = pagx::SelectorUnit::Percentage;
  selector->start = 0.0f;
  selector->end = 1.0f;
  selector->shape = pagx::SelectorShape::RampUp;
  pagx::TextSelectorEvaluator evaluator({selector}, 4);
  EXPECT_NEAR(evaluator.weight(0), 0.125f, 1e-5f);
  EXPECT_NEAR(evaluator.weight(1), 0.375f, 1e-5f);
  EXPECT_NEAR(evaluator.weight(2), 0.625f, 1e-5f);
  EXPECT_NEAR(evaluator.weight(3), 0.875f, 1e-5f);
}

// The first selector seeds the result: Subtract starts from 1 instead of taking its factor as is.
PAGX_TEST(PAGXUtilsTest, TextSelectorWeight_FirstSubtractInverts) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->unit = pagx::SelectorUnit::Percentage;
  selector->mode = pagx::SelectorMode::Subtract;
  pagx::TextSelectorEvaluator evaluator({selector}, 2);
  EXPECT_FLOAT_EQ(evaluator.weight(0), 0.0f);
  EXPECT_FLOAT_EQ(evaluator.weight(1), 0.0f);
}

// A transform-only TextModifier is baked into the GlyphRun channels of a cloned Text and dropped
// from the scope, so later writers no longer need a rasterized fallback.
PAGX_TEST(PAGXUtilsTest, ModifierResolver_BakesTextModifier) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->advance = 700;
  font->glyphs.push_back(glyph);

  auto* text = doc->makeNode<pagx::Text>();
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 1000;
  run->glyphs = {1, 1};
  run->positions = {{0.0f, 0.0f}, {700.0f, 0.0f}};
  text->glyphRuns.push_back(run);

  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->unit = pagx::SelectorUnit::Index;
  selector->start = 0.0f;
  selector->end = 1.0f;
  auto* modifier = doc->makeNode<pagx::TextModifier>();
  modifier->position = {0.0f, -100.0f};
  modifier->selectors = {selector};

  std::vector<pagx::Element*> elements = {text, modifier};
  pagx::ModifierResolver resolver(doc.get());
  auto resolved = resolver.resolve(elements);
  ASSERT_EQ(resolved.size(), 1u);
  ASSERT_EQ(resolved[0]->nodeType(), pagx::NodeType::Text);
  auto* baked = static_cast<pagx::Text*>(resolved[0]);
  ASSERT_EQ(baked->glyphRuns.size(), 1u);
  EXPECT_FLOAT_EQ(baked->glyphRuns[0]->positions[0].y, -100.0f);
  EXPECT_FLOAT_EQ(baked->glyphRuns[0]->positions[1].y, 0.0f);
}

// A TextModifier after a Group cannot reach the glyphs nested inside it, so the resolver keeps the
// modifier for the bake path instead of dropping it and losing the effect.
PAGX_TEST(PAGXUtilsTest, ModifierResolver_KeepsTextModifierForNestedText) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->advance = 700;
  font->glyphs.push_back(glyph);

  auto* text = doc->makeNode<pagx::Text>();
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 1000;
  run->glyphs = {1};
  run->positions = {{0.0f, 0.0f}};
  text->glyphRuns.push_back(run);
  auto* group = doc->makeNode<pagx::Group>();
  group->elements = {text};

  auto* modifier = doc->makeNode<pagx::TextModifier>();
  modifier->position = {0.0f, -100.0f};

  std::vector<pagx::Element*> elements = {group, modifier};
  pagx::ModifierResolver resolver(doc.get());
  auto resolved = resolver.resolve(elements);
  ASSERT_EQ(resolved.size(), 2u);
  EXPECT_EQ(resolved[0]->nodeType(), pagx::NodeType::Group);
  EXPECT_EQ(resolved[1]->nodeType(), pagx::NodeType::TextModifier);
  EXPECT_FALSE(resolver.CanBakeTextModifiers(elements));
}

// MergePath follows tgfx: it discards every painter accumulated before it, so an earlier Fill
// must not paint the merged geometry.
PAGX_TEST(PAGXUtilsTest, ModifierResolver_MergeClearsPreviousPainters) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* first = doc->makeNode<pagx::Rectangle>();
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* second = doc->makeNode<pagx::Rectangle>();
  auto* merge = doc->makeNode<pagx::MergePath>();
  auto* stroke = doc->makeNode<pagx::Stroke>();
  first->updateSize(nullptr);
  second->updateSize(nullptr);

  std::vector<pagx::Element*> elements = {first, fill, second, merge, stroke};
  pagx::ModifierResolver resolver(doc.get());
  auto resolved = resolver.resolve(elements);
  ASSERT_EQ(resolved.size(), 2u);
  EXPECT_EQ(resolved[0]->nodeType(), pagx::NodeType::Path);
  EXPECT_EQ(resolved[1]->nodeType(), pagx::NodeType::Stroke);
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_RepeaterOrderAndNegativeScale) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* rect = doc->makeNode<pagx::Rectangle>();
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* repeater = doc->makeNode<pagx::Repeater>();
  repeater->copies = 3;
  repeater->position = {10, 0};
  std::vector<pagx::Element*> elements = {rect, fill, repeater};
  pagx::ModifierResolver resolver(doc.get());

  repeater->order = pagx::RepeaterOrder::BelowOriginal;
  auto resolved = resolver.resolve(elements);
  ASSERT_EQ(resolved.size(), 3u);
  EXPECT_FLOAT_EQ(static_cast<pagx::Group*>(resolved.front())->position.x, 20.0f);
  EXPECT_FLOAT_EQ(static_cast<pagx::Group*>(resolved.back())->position.x, 0.0f);

  repeater->order = pagx::RepeaterOrder::AboveOriginal;
  resolved = resolver.resolve(elements);
  ASSERT_EQ(resolved.size(), 3u);
  EXPECT_FLOAT_EQ(static_cast<pagx::Group*>(resolved.front())->position.x, 0.0f);
  EXPECT_FLOAT_EQ(static_cast<pagx::Group*>(resolved.back())->position.x, 20.0f);

  repeater->copies = 1;
  repeater->offset = 0.5f;
  repeater->scale = {-1.2f, 1.0f};
  resolved = resolver.resolve(elements);
  EXPECT_TRUE(resolved.empty());
  EXPECT_EQ(resolver.status(), pagx::ResolveStatus::ValidEmpty);

  repeater->copies = 2;
  repeater->offset = 0.0f;
  repeater->scale = {-2.0f, 1.0f};
  resolved = resolver.resolve(elements);
  EXPECT_EQ(resolved.size(), 2u);
}

// With seed 0 AE always makes the first slot pick the table index for the character count; for four
// characters that is index 2, so a range covering only index 2 weights slot 0.
PAGX_TEST(PAGXUtilsTest, TextSelectorWeight_RandomOrderKeepsFirstSlotStable) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* selector = doc->makeNode<pagx::RangeSelector>();
  selector->unit = pagx::SelectorUnit::Index;
  selector->start = 2.0f;
  selector->end = 3.0f;
  selector->randomOrder = true;
  selector->randomSeed = 0;
  pagx::TextSelectorEvaluator evaluator({selector}, 4);
  EXPECT_FLOAT_EQ(evaluator.weight(0), 1.0f);
}

struct BlobGlyphRecord {
  tgfx::Font font = {};
  tgfx::GlyphID glyph = 0;
  tgfx::Matrix matrix = {};
};

static std::vector<BlobGlyphRecord> CollectBlobGlyphRecords(const tgfx::TextBlob& blob) {
  std::vector<BlobGlyphRecord> records = {};
  for (const auto& run : blob) {
    for (size_t index = 0; index < run.glyphCount; ++index) {
      tgfx::Matrix matrix = {};
      switch (run.positioning) {
        case tgfx::GlyphPositioning::Default:
        case tgfx::GlyphPositioning::Horizontal:
          matrix.setTranslate(run.positions[index], run.offsetY);
          break;
        case tgfx::GlyphPositioning::Point:
          matrix.setTranslate(run.positions[index * 2], run.positions[index * 2 + 1]);
          break;
        case tgfx::GlyphPositioning::RSXform: {
          const auto* values = run.positions + index * 4;
          matrix.setAll(values[0], -values[1], values[2], values[1], values[0], values[3]);
          break;
        }
        case tgfx::GlyphPositioning::Matrix: {
          const auto* values = run.positions + index * 6;
          matrix.setAll(values[0], values[1], values[2], values[3], values[4], values[5]);
          break;
        }
      }
      records.push_back({run.font, run.glyphs[index], matrix});
    }
  }
  return records;
}

static void SetGlyphRunArrays(pagx::GlyphRun* run, size_t positions, size_t offsets, size_t anchors,
                              size_t scales, size_t rotations, size_t skews) {
  run->positions.clear();
  run->xOffsets.clear();
  run->anchors.clear();
  run->scales.clear();
  run->rotations.clear();
  run->skews.clear();
  for (size_t index = 0; index < positions; ++index) {
    float value = static_cast<float>(index);
    run->positions.push_back({20 + 11 * value, 30 + 7 * value});
  }
  for (size_t index = 0; index < offsets; ++index) {
    run->xOffsets.push_back(3 + 2 * static_cast<float>(index));
  }
  for (size_t index = 0; index < anchors; ++index) {
    float value = static_cast<float>(index);
    run->anchors.push_back({4 + value, 6 + 2 * value});
  }
  for (size_t index = 0; index < scales; ++index) {
    run->scales.push_back({index % 2 == 0 ? -1.0f : 2.0f, 3});
  }
  run->rotations.assign(rotations, 90);
  run->skews.assign(skews, 45);
}

// Evaluates the pivot formula directly, independently of both placement implementations.
static pagx::Point ReferenceGlyphPoint(const pagx::GlyphRun& run, const pagx::Glyph& glyph,
                                       size_t index, const pagx::Point& point) {
  float fontScale = run.fontSize / static_cast<float>(run.font->unitsPerEm);
  float advance = glyph.advance * fontScale;
  float x = run.x + static_cast<float>(index) * advance;
  float y = run.y;
  if (index < run.positions.size()) {
    x = run.x + run.positions[index].x;
    y += run.positions[index].y;
  } else if (index < run.xOffsets.size()) {
    x = run.x;
  }
  if (index < run.xOffsets.size()) {
    x += run.xOffsets[index];
  }
  float anchorX = advance * 0.5f;
  float anchorY = 0;
  if (index < run.anchors.size()) {
    anchorX += run.anchors[index].x;
    anchorY += run.anchors[index].y;
  }
  float localX = (point.x + glyph.offset.x) * fontScale - anchorX;
  float localY = (point.y + glyph.offset.y) * fontScale - anchorY;
  if (index < run.scales.size()) {
    localX *= run.scales[index].x;
    localY *= run.scales[index].y;
  }
  if (index < run.skews.size()) {
    localX -= std::tan(run.skews[index] * 3.14159265358979323846f / 180) * localY;
  }
  float rotation = index < run.rotations.size() ? run.rotations[index] : 0;
  float radians = rotation * 3.14159265358979323846f / 180;
  float rotatedX = std::cos(radians) * localX - std::sin(radians) * localY;
  float rotatedY = std::sin(radians) * localX + std::cos(radians) * localY;
  return {17 + x + anchorX + rotatedX, 19 + y + anchorY + rotatedY};
}

static void CheckGlyphRunArrayCase(pagx::Text* text, const pagx::Glyph* glyph,
                                   pagx::GlyphRunRenderer::TypefaceCache* cache) {
  auto built = pagx::GlyphRunRenderer::BuildTextBlob(text, tgfx::Matrix::I(), cache);
  ASSERT_EQ(built.status, pagx::TextLayoutStatus::Ready);
  ASSERT_NE(built.textBlob, nullptr);
  auto records = CollectBlobGlyphRecords(*built.textBlob);
  auto items = pagx::ComputeGlyphDrawItems(*text, 17, 19);
  ASSERT_EQ(records.size(), 5u);
  ASSERT_EQ(items.size(), 5u);
  bool hasAnchors = !text->glyphRuns[0]->anchors.empty() || !text->glyphRuns[1]->anchors.empty();
  EXPECT_EQ(built.anchors.size(), hasAnchors ? 5u : 0u);
  size_t glyphIndex = 0;
  for (const auto* run : text->glyphRuns) {
    for (size_t index = 0; index < run->glyphs.size(); ++index, ++glyphIndex) {
      tgfx::Path outline = {};
      ASSERT_TRUE(records[glyphIndex].font.getPath(records[glyphIndex].glyph, &outline));
      auto bounds = outline.getBounds();
      tgfx::Point blobPoints[] = {records[glyphIndex].matrix.mapXY(bounds.left, bounds.top),
                                  records[glyphIndex].matrix.mapXY(bounds.right, bounds.bottom)};
      const pagx::Point points[] = {{0, 0}, {6, 8}};
      for (size_t pointIndex = 0; pointIndex < 2; ++pointIndex) {
        auto expected = ReferenceGlyphPoint(*run, *glyph, index, points[pointIndex]);
        auto utilityPoint = items[glyphIndex].transform.mapPoint(points[pointIndex]);
        EXPECT_NEAR(blobPoints[pointIndex].x + 17, expected.x, 0.0001f);
        EXPECT_NEAR(blobPoints[pointIndex].y + 19, expected.y, 0.0001f);
        EXPECT_NEAR(utilityPoint.x, expected.x, 0.0001f);
        EXPECT_NEAR(utilityPoint.y, expected.y, 0.0001f);
      }
      if (hasAnchors && built.anchors.size() == 5) {
        auto expected =
            index < run->anchors.size() ? pagx::ToTGFX(run->anchors[index]) : tgfx::Point::Zero();
        EXPECT_EQ(built.anchors[glyphIndex], expected);
      }
    }
  }
}

PAGX_TEST_PRIVATE(PAGXUtilsTest, GlyphRunArraysShareCursorPivotAndOffsets) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* font = document->makeNode<pagx::Font>();
  font->unitsPerEm = 100;
  auto* glyph = document->makeNode<pagx::Glyph>();
  glyph->path = document->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L6 0 L6 8 L0 8 Z");
  glyph->advance = 10;
  glyph->offset = {3, 5};
  font->glyphs = {glyph};
  auto* text = document->makeNode<pagx::Text>();
  auto* first = document->makeNode<pagx::GlyphRun>();
  auto* second = document->makeNode<pagx::GlyphRun>();
  first->font = font;
  first->fontSize = 100;
  first->x = 5;
  first->y = 7;
  first->glyphs = {1, 1, 1};
  second->font = font;
  second->fontSize = 200;
  second->x = 11;
  second->y = 13;
  second->glyphs = {1, 1};
  text->glyphRuns = {first, second};
  pagx::GlyphRunRenderer::TypefaceCache cache = {};
  const size_t lengths[] = {0, 1, 3, 4};
  for (auto positions : lengths) {
    for (auto offsets : lengths) {
      for (auto anchors : lengths) {
        for (auto scales : lengths) {
          for (auto rotations : lengths) {
            for (auto skews : lengths) {
              SetGlyphRunArrays(first, positions, offsets, anchors, scales, rotations, skews);
              SetGlyphRunArrays(second, positions, offsets, anchors, scales, rotations, skews);
              CheckGlyphRunArrayCase(text, glyph, &cache);
            }
          }
        }
      }
    }
  }
  EXPECT_EQ(font->renderCache, nullptr);
  EXPECT_EQ(text->glyphData()->textBlob, nullptr);
      // clang-format on
  )
}

PAGX_TEST(PAGXUtilsTest, GlyphRunSparsePositionsKeepLaterAdvanceAndCrossRunAnchors) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* font = document->makeNode<pagx::Font>();
  font->unitsPerEm = 100;
  auto* glyph = document->makeNode<pagx::Glyph>();
  glyph->path = document->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L6 0 L6 8 Z");
  glyph->advance = 10;
  font->glyphs = {glyph};
  auto* text = document->makeNode<pagx::Text>();
  auto* first = document->makeNode<pagx::GlyphRun>();
  auto* second = document->makeNode<pagx::GlyphRun>();
  first->font = font;
  first->fontSize = 100;
  first->x = 5;
  first->y = 7;
  first->glyphs = {1, 1, 1};
  first->positions = {{20, 30}};
  first->xOffsets = {3, 17};
  second->font = font;
  second->fontSize = 200;
  second->x = 11;
  second->y = 13;
  second->glyphs = {1, 1};
  second->anchors = {{8, 10}, {12, 14}, {99, 99}};
  text->glyphRuns = {first, second};
  pagx::GlyphRunRenderer::TypefaceCache cache = {};
  auto built = pagx::GlyphRunRenderer::BuildTextBlob(text, tgfx::Matrix::I(), &cache);
  ASSERT_EQ(built.status, pagx::TextLayoutStatus::Ready);
  ASSERT_NE(built.textBlob, nullptr);
  auto records = CollectBlobGlyphRecords(*built.textBlob);
  auto placements = pagx::ComputeGlyphPlacements(*text, 0, 0);
  ASSERT_EQ(records.size(), 5u);
  ASSERT_EQ(placements.size(), 5u);
  const float expectedX[] = {28, 22, 25, 11, 31};
  const float expectedY[] = {37, 7, 7, 13, 13};
  for (size_t index = 0; index < records.size(); ++index) {
    EXPECT_FLOAT_EQ(records[index].matrix.getTranslateX(), expectedX[index]);
    EXPECT_FLOAT_EQ(records[index].matrix.getTranslateY(), expectedY[index]);
    EXPECT_FLOAT_EQ(placements[index].transform.tx, expectedX[index]);
    EXPECT_FLOAT_EQ(placements[index].transform.ty, expectedY[index]);
  }
  ASSERT_EQ(built.anchors.size(), 5u);
  EXPECT_EQ(built.anchors[0], tgfx::Point::Zero());
  EXPECT_EQ(built.anchors[1], tgfx::Point::Zero());
  EXPECT_EQ(built.anchors[2], tgfx::Point::Zero());
  EXPECT_EQ(built.anchors[3], (tgfx::Point{8, 10}));
  EXPECT_EQ(built.anchors[4], (tgfx::Point{12, 14}));
  EXPECT_EQ(placements[3].anchor, (pagx::Point{9, 5}));
  EXPECT_EQ(placements[4].anchor, (pagx::Point{11, 7}));
}

PAGX_TEST(PAGXUtilsTest, GlyphBlobFailureIsAtomicAndBlankSlotsStayAligned) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* font = document->makeNode<pagx::Font>();
  font->unitsPerEm = 100;
  auto* blank = document->makeNode<pagx::Glyph>();
  blank->advance = 10;
  font->glyphs = {blank};
  auto* text = document->makeNode<pagx::Text>();
  auto* run = document->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 100;
  run->glyphs = {1, 0, 65535, 1};
  run->anchors = {{2, 4}};
  text->glyphRuns = {run};
  pagx::GlyphRunRenderer::TypefaceCache cache = {};
  auto blankResult = pagx::GlyphRunRenderer::BuildTextBlob(text, tgfx::Matrix::I(), &cache);
  ASSERT_EQ(blankResult.status, pagx::TextLayoutStatus::Ready);
  ASSERT_NE(blankResult.textBlob, nullptr);
  EXPECT_EQ(CollectBlobGlyphRecords(*blankResult.textBlob).size(), 4u);
  EXPECT_EQ(blankResult.anchors.size(), 4u);
  auto placements = pagx::ComputeGlyphPlacements(*text, 0, 0);
  ASSERT_EQ(placements.size(), 2u);
  EXPECT_EQ(placements[0].glyphIndex, 0u);
  EXPECT_EQ(placements[1].glyphIndex, 3u);
  EXPECT_FLOAT_EQ(placements[1].transform.tx, 10);
  EXPECT_TRUE(pagx::ComputeGlyphDrawItems(*text, 0, 0).empty());
  auto* invalid = document->makeNode<pagx::GlyphRun>();
  invalid->glyphs = {1};
  text->glyphRuns.push_back(invalid);
  auto failed = pagx::GlyphRunRenderer::BuildTextBlob(text, tgfx::Matrix::I(), &cache);
  EXPECT_EQ(failed.status, pagx::TextLayoutStatus::Failed);
  EXPECT_EQ(failed.textBlob, nullptr);
  EXPECT_TRUE(failed.anchors.empty());
  pagx::TextLayoutGlyphRun goodLayout = {};
  goodLayout.font = CollectBlobGlyphRecords(*blankResult.textBlob)[0].font;
  goodLayout.glyphs = {1};
  goodLayout.positions = {{0, 0}};
  auto badLayout = goodLayout;
  badLayout.positions.clear();
  auto failedLayout = pagx::GlyphRunRenderer::BuildTextBlobFromLayoutRuns({goodLayout, badLayout},
                                                                          tgfx::Matrix::I());
  EXPECT_EQ(failedLayout.status, pagx::TextLayoutStatus::Failed);
  EXPECT_EQ(failedLayout.textBlob, nullptr);
  auto empty = pagx::GlyphRunRenderer::BuildTextBlobFromLayoutRuns({}, tgfx::Matrix::I());
  EXPECT_EQ(empty.status, pagx::TextLayoutStatus::ValidEmpty);
  EXPECT_EQ(empty.textBlob, nullptr);
}

PAGX_TEST(PAGXUtilsTest, DecodeBase64DataURIAsciiEncodingMetadata) {
  const std::string payload = "AbCdEf";
  auto encoded =
      pagx::Base64Encode(reinterpret_cast<const uint8_t*>(payload.data()), payload.size());
  const std::string metadata[] = {"data:image/svg+xml ;base64,", "DaTa:ImAgE/SvG+XmL;BaSe64,",
                                  "DATA:IMAGE/SVG+XML;CHARSET=UTF-8;BASE64,",
                                  "data:;base64;charset=utf-8,"};
  for (const auto& meta : metadata) {
    SCOPED_TRACE(meta);
    auto uri = meta + encoded;
    auto data = pagx::DecodeBase64DataURI(uri);
    ASSERT_NE(data, nullptr);
    ASSERT_EQ(data->size(), payload.size());
    EXPECT_EQ(std::memcmp(data->bytes(), payload.data(), payload.size()), 0);
    auto prefix = pagx::DecodeBase64DataURIPrefix(uri, 3);
    ASSERT_NE(prefix, nullptr);
    ASSERT_EQ(prefix->size(), 3u);
    EXPECT_EQ(std::memcmp(prefix->bytes(), payload.data(), prefix->size()), 0);
  }
}

PAGX_TEST(PAGXUtilsTest, DecodeBase64DataURIRejectsInvalidEncodingMetadata) {
  const std::string uris[] = {
      "data:image/svg+xml;base64junk,QUJD",      "data:image/svg+xml;BASE64JUNK,QUJD",
      "data:image/svg+xml;encoding=base64,QUJD", "data:image/svg+xml;base64=1,QUJD",
      "data:image/svg+xml;notbase64,QUJD",       "data:base64,QUJD",
      "data:image/svg+xml,QUJD;base64,",         "data:image/svg+xml;base64",
      "https://example.com/;base64,QUJD"};
  for (const auto& uri : uris) {
    SCOPED_TRACE(uri);
    EXPECT_EQ(pagx::DecodeBase64DataURI(uri), nullptr);
    EXPECT_EQ(pagx::DecodeBase64DataURIPrefix(uri, 3), nullptr);
  }
}

// Resource discovery, image embedding, import resolution and the HTML exporter all need the same
// answer for "scheme, drive path, absolute path or relative path"; pin that classification here.
PAGX_TEST(PAGXUtilsTest, ResourcePathClassification) {
  EXPECT_EQ(pagx::GetUriScheme("https://example.com/x.png"), "https");
  EXPECT_EQ(pagx::GetUriScheme("data:image/png;base64,AA=="), "data");
  EXPECT_EQ(pagx::GetUriScheme("file:///tmp/x.png"), "file");
  EXPECT_EQ(pagx::GetUriScheme("C:/images/x.png"), "");
  EXPECT_EQ(pagx::GetUriScheme("C:\\images\\x.png"), "");
  EXPECT_EQ(pagx::GetUriScheme("\\\\?\\C:\\images\\x.png"), "");
  EXPECT_EQ(pagx::GetUriScheme("\\\\server\\share\\x.png"), "");
  EXPECT_EQ(pagx::GetUriScheme("dir/a:b.png"), "");
  EXPECT_EQ(pagx::GetUriScheme(""), "");

  EXPECT_TRUE(pagx::HasUriScheme("mailto:user@example.com"));
  EXPECT_FALSE(pagx::HasUriScheme("C:/images/x.png"));
  EXPECT_FALSE(pagx::HasUriScheme("images/x.png"));
  EXPECT_FALSE(pagx::HasUriScheme(""));

  EXPECT_TRUE(pagx::IsDataUri("DATA:image/png;base64,AA=="));
  EXPECT_TRUE(pagx::IsDataUri("data:image/png;base64,AA=="));
  EXPECT_FALSE(pagx::IsDataUri("https://example.com/x.png"));

  EXPECT_TRUE(pagx::IsRelativeFilePath("images/x.png"));
  EXPECT_TRUE(pagx::IsRelativeFilePath("dir/a:b.png"));
  EXPECT_FALSE(pagx::IsRelativeFilePath("C:/images/x.png"));
  EXPECT_FALSE(pagx::IsRelativeFilePath("C:relative.png"));
  EXPECT_FALSE(pagx::IsRelativeFilePath("\\\\?\\C:\\images\\x.png"));
  EXPECT_FALSE(pagx::IsRelativeFilePath("/abs/x.png"));
  EXPECT_FALSE(pagx::IsRelativeFilePath("https://example.com/x.png"));
  EXPECT_FALSE(pagx::IsRelativeFilePath(""));

  EXPECT_TRUE(pagx::IsLocalFilePath("images/x.png"));
  EXPECT_TRUE(pagx::IsLocalFilePath("C:/images/x.png"));
  EXPECT_TRUE(pagx::IsLocalFilePath("\\\\?\\C:\\images\\x.png"));
  EXPECT_TRUE(pagx::IsLocalFilePath("\\\\server\\share\\x.png"));
  EXPECT_FALSE(pagx::IsLocalFilePath("https://example.com/x.png"));
  EXPECT_FALSE(pagx::IsLocalFilePath("data:image/png;base64,AA=="));
  EXPECT_FALSE(pagx::IsLocalFilePath(""));
}

PAGX_TEST_PRIVATE(PAGXUtilsTest, ModifierResolver_ScopeSelectionRespectsGroupBoundaryAndKinds) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
    auto doc = pagx::PAGXDocument::Make(200, 200);
    auto* outside = doc->makeNode<pagx::Rectangle>();
    outside->position = {30, 30};
    outside->size = {20, 20};
    outside->updateSize(nullptr);
    auto* inside = doc->makeNode<pagx::Rectangle>();
    inside->position = {80, 80};
    inside->size = {20, 20};
    inside->updateSize(nullptr);
    auto* innerTrim = doc->makeNode<pagx::TrimPath>();
    innerTrim->end = 0.5f;
    auto* group = doc->makeNode<pagx::Group>();
    group->alpha = 0.5f;
    group->elements = {inside, innerTrim};
    group->updateSize(nullptr);
    auto* fill = doc->makeNode<pagx::Fill>();

    pagx::ModifierResolver resolver(doc.get());
    auto resolved = resolver.resolve({outside, group, fill});
    ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
    ASSERT_EQ(resolved.size(), 3u);
    EXPECT_EQ(resolved[0], outside);
    EXPECT_EQ(resolved[0]->nodeType(), pagx::NodeType::Rectangle);
    EXPECT_EQ(resolved[2], fill);
    ASSERT_EQ(resolved[1]->nodeType(), pagx::NodeType::Group);
    auto* resolvedGroup = static_cast<pagx::Group*>(resolved[1]);
    EXPECT_FLOAT_EQ(resolvedGroup->alpha, 0.5f);
    ASSERT_EQ(resolvedGroup->elements.size(), 1u);
    ASSERT_EQ(resolvedGroup->elements[0]->nodeType(), pagx::NodeType::Path);
    EXPECT_EQ(resolver.sourceOf(resolvedGroup->elements[0]), inside);
    EXPECT_FALSE(static_cast<pagx::Path*>(resolvedGroup->elements[0])->data->isEmpty());

    auto* corner = doc->makeNode<pagx::RoundCorner>();
    corner->radius = 2.0f;
    auto rounded = resolver.resolve({outside, group, corner, fill});
    ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
    ASSERT_EQ(rounded.size(), 3u);
    EXPECT_EQ(rounded[0]->nodeType(), pagx::NodeType::Path);
    EXPECT_EQ(resolver.sourceOf(rounded[0]), outside);
    ASSERT_EQ(rounded[1]->nodeType(), pagx::NodeType::Group);
    auto* roundedGroup = static_cast<pagx::Group*>(rounded[1]);
    EXPECT_FLOAT_EQ(roundedGroup->alpha, 0.5f);
    ASSERT_EQ(roundedGroup->elements.size(), 1u);
    EXPECT_EQ(roundedGroup->elements[0]->nodeType(), pagx::NodeType::Path);
    EXPECT_EQ(resolver.sourceOf(roundedGroup->elements[0]), inside);
    EXPECT_EQ(rounded[2], fill);

    auto textDoc = pagx::PAGXDocument::Make(100, 100);
    auto* shape = textDoc->makeNode<pagx::Rectangle>();
    shape->size = {20, 20};
    shape->updateSize(nullptr);
    auto* font = textDoc->makeNode<pagx::Font>();
    font->unitsPerEm = 1000;
    auto* glyph = textDoc->makeNode<pagx::Glyph>();
    glyph->advance = 700;
    font->glyphs.push_back(glyph);
    auto* text = textDoc->makeNode<pagx::Text>();
    auto* run = textDoc->makeNode<pagx::GlyphRun>();
    run->font = font;
    run->fontSize = 1000;
    run->glyphs = {1};
    run->positions = {{0.0f, 0.0f}};
    text->glyphRuns.push_back(run);
    auto* modifier = textDoc->makeNode<pagx::TextModifier>();
    modifier->position = {0.0f, -100.0f};
    auto* textFill = textDoc->makeNode<pagx::Fill>();
    pagx::ModifierResolver textResolver(textDoc.get());
    auto baked = textResolver.resolve({shape, text, modifier, textFill});
    ASSERT_EQ(textResolver.status(), pagx::ResolveStatus::Valid);
    ASSERT_EQ(baked.size(), 3u);
    EXPECT_EQ(baked[0], shape);
    EXPECT_EQ(baked[0]->nodeType(), pagx::NodeType::Rectangle);
    ASSERT_EQ(baked[1]->nodeType(), pagx::NodeType::Text);
    EXPECT_NE(baked[1], text);
    EXPECT_EQ(textResolver.sourceOf(baked[1]), text);
    EXPECT_EQ(baked[2], textFill);
  )
  // clang-format on
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_MergeTreatsEmptiedTrimSlotAsLiveScope) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {40, 40};
  rect->updateSize(nullptr);
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->start = 0.0f;
  trim->end = 0.0f;
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* merge = doc->makeNode<pagx::MergePath>();
  auto* stroke = doc->makeNode<pagx::Stroke>();
  pagx::ModifierResolver resolver(doc.get());
  auto resolved = resolver.resolve({rect, trim, fill, merge, stroke});
  ASSERT_EQ(resolver.status(), pagx::ResolveStatus::ValidEmpty);
  ASSERT_EQ(resolved.size(), 2u);
  ASSERT_EQ(resolved[0]->nodeType(), pagx::NodeType::Path);
  EXPECT_TRUE(static_cast<pagx::Path*>(resolved[0])->data->isEmpty());
  EXPECT_EQ(resolved[1], stroke);

  auto paintOnly = resolver.resolve({fill, merge, rect});
  ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
  ASSERT_EQ(paintOnly.size(), 2u);
  EXPECT_EQ(paintOnly[0], fill);
  EXPECT_EQ(paintOnly[1], rect);
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_ModifierAfterFillUpdatesEarlierGeometryInPlace) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* first = doc->makeNode<pagx::Rectangle>();
  first->position = {40, 40};
  first->size = {40, 40};
  first->updateSize(nullptr);
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->end = 0.5f;
  auto* second = doc->makeNode<pagx::Rectangle>();
  second->position = {140, 140};
  second->size = {20, 20};
  second->updateSize(nullptr);
  auto* stroke = doc->makeNode<pagx::Stroke>();
  pagx::ModifierResolver resolver(doc.get());
  auto resolved = resolver.resolve({first, fill, trim, second, stroke});
  ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
  ASSERT_EQ(resolved.size(), 4u);
  ASSERT_EQ(resolved[0]->nodeType(), pagx::NodeType::Path);
  EXPECT_EQ(resolver.sourceOf(resolved[0]), first);
  EXPECT_FALSE(static_cast<pagx::Path*>(resolved[0])->data->isEmpty());
  EXPECT_EQ(resolved[1], fill);
  EXPECT_EQ(resolved[2], second);
  EXPECT_EQ(resolved[3], stroke);
}

PAGX_TEST(PAGXUtilsTest, ModifierResolver_ConsecutiveRepeaterScopesKeepBodyAndLaterFill) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->size = {10, 10};
  rect->updateSize(nullptr);
  auto* innerFill = doc->makeNode<pagx::Fill>();
  auto* innerRepeater = doc->makeNode<pagx::Repeater>();
  innerRepeater->copies = 2;
  innerRepeater->position = {20, 0};
  innerRepeater->order = pagx::RepeaterOrder::AboveOriginal;
  auto* laterFill = doc->makeNode<pagx::Fill>();
  auto* outerRepeater = doc->makeNode<pagx::Repeater>();
  outerRepeater->copies = 2;
  outerRepeater->position = {0, 30};
  outerRepeater->order = pagx::RepeaterOrder::AboveOriginal;
  pagx::ModifierResolver resolver(doc.get());
  auto resolved = resolver.resolve({rect, innerFill, innerRepeater, laterFill, outerRepeater});
  ASSERT_EQ(resolver.status(), pagx::ResolveStatus::Valid);
  ASSERT_EQ(resolved.size(), 2u);
  for (size_t outerIndex = 0; outerIndex < resolved.size(); ++outerIndex) {
    ASSERT_EQ(resolved[outerIndex]->nodeType(), pagx::NodeType::Group);
    auto* outer = static_cast<pagx::Group*>(resolved[outerIndex]);
    EXPECT_FLOAT_EQ(outer->alpha, 1.0f);
    ASSERT_EQ(outer->elements.size(), 3u);
    EXPECT_EQ(outer->elements[2], laterFill);
    EXPECT_EQ(outer->elements[2]->nodeType(), pagx::NodeType::Fill);
    for (size_t innerIndex = 0; innerIndex < 2; ++innerIndex) {
      ASSERT_EQ(outer->elements[innerIndex]->nodeType(), pagx::NodeType::Group);
      auto* inner = static_cast<pagx::Group*>(outer->elements[innerIndex]);
      ASSERT_EQ(inner->elements.size(), 2u);
      EXPECT_EQ(inner->elements[0], rect);
      EXPECT_EQ(inner->elements[1], innerFill);
    }
    auto provenance = resolver.provenanceOf(resolved[outerIndex]);
    ASSERT_EQ(provenance.size(), 2u);
    for (const auto& entry : provenance) {
      ASSERT_EQ(entry.copies.size(), 2u);
      EXPECT_EQ(entry.copies[0].repeater, innerRepeater);
      EXPECT_EQ(entry.copies[1].repeater, outerRepeater);
      EXPECT_EQ(entry.copies[1].copyIndex, outerIndex);
    }
    EXPECT_FLOAT_EQ(provenance[0].transform.tx, 0.0f);
    EXPECT_FLOAT_EQ(provenance[0].transform.ty, 30.0f * static_cast<float>(outerIndex));
    EXPECT_FLOAT_EQ(provenance[1].transform.tx, 20.0f);
    EXPECT_FLOAT_EQ(provenance[1].transform.ty, 30.0f * static_cast<float>(outerIndex));
  }
}

PAGX_TEST(PAGXUtilsTest, VectorGroupAppliesMatrixToCapturedGeometryAndAlphaToChildPainters) {
  pag::DeviceLockScope deviceLock;
  ASSERT_TRUE(static_cast<bool>(deviceLock));
  auto surface = tgfx::Surface::Make(deviceLock.context(), 120, 120);
  ASSERT_NE(surface, nullptr);
  auto outsideLayer = tgfx::VectorLayer::Make();
  auto outsideRect = tgfx::Rectangle::Make();
  outsideRect->setPosition(tgfx::Point{20.0f, 20.0f});
  outsideRect->setSize(tgfx::Size{20.0f, 20.0f});
  auto outsideFill = tgfx::FillStyle::Make(tgfx::SolidColor::Make(tgfx::Color::Blue()));
  outsideLayer->setContents({outsideRect, outsideFill});
  auto insideLayer = tgfx::VectorLayer::Make();
  auto group = tgfx::VectorGroup::Make();
  group->setPosition(tgfx::Point{80.0f, 80.0f});
  group->setAlpha(0.5f);
  auto groupRect = tgfx::Rectangle::Make();
  groupRect->setPosition(tgfx::Point{0.0f, 0.0f});
  groupRect->setSize(tgfx::Size{20.0f, 20.0f});
  auto groupFill = tgfx::FillStyle::Make(tgfx::SolidColor::Make(tgfx::Color::Red()));
  group->setElements({groupRect, groupFill});
  insideLayer->setContents({group});
  tgfx::DisplayList displayList;
  displayList.root()->addChild(outsideLayer);
  displayList.root()->addChild(insideLayer);
  displayList.render(surface.get(), true);

  auto outside = surface->getColor(20, 20);
  EXPECT_NEAR(outside.blue, 1.0f, 0.02f);
  EXPECT_NEAR(outside.alpha, 1.0f, 0.02f);
  auto inside = surface->getColor(80, 80);
  EXPECT_NEAR(inside.red, 0.5f, 0.02f);
  EXPECT_NEAR(inside.alpha, 0.5f, 0.02f);
  auto origin = surface->getColor(0, 0);
  EXPECT_NEAR(origin.alpha, 0.0f, 0.02f);
}

}  // namespace pag
