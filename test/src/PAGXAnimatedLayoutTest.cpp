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
#include <limits>
#include <memory>
#include "pagx/PAGAnimation.h"
#include "pagx/PAGComposition.h"
#include "pagx/PAGLayer.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGViewModel.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/DataBind.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextPath.h"
#include "pagx/nodes/ViewModel.h"
#include "pagx/runtime/LayoutRuntime.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/layers/Layer.h"
#include "tgfx/layers/VectorLayer.h"
#include "tgfx/layers/vectors/Ellipse.h"
#include "tgfx/layers/vectors/Polystar.h"
#include "tgfx/layers/vectors/Rectangle.h"
#include "tgfx/layers/vectors/ShapePath.h"
#include "tgfx/layers/vectors/Text.h"
#include "tgfx/layers/vectors/VectorGroup.h"
#include "utils/ProjectPath.h"
#include "utils/TestUtils.h"

namespace pag {

#ifdef PAG_TEST_ACCESS_PRIVATE

namespace {

struct AnimatedLayoutFixture {
  std::shared_ptr<pagx::PAGXDocument> doc;
  pagx::Layer* card = nullptr;
  pagx::Layer* row = nullptr;
  pagx::Layer* a = nullptr;
  pagx::Layer* b = nullptr;
  pagx::Rectangle* bg = nullptr;
};

pagx::TypedChannel<float>* MakeFloatChannel(pagx::PAGXDocument* doc, const std::string& name,
                                            float start, float end) {
  auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
  channel->name = name;
  channel->keyframes.push_back({0, start, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, end, pagx::KeyframeInterpolationType::Linear, {}, {}});
  return channel;
}

AnimatedLayoutFixture MakeAnimatedLayoutDocument(bool animated) {
  AnimatedLayoutFixture fx = {};
  fx.doc = pagx::PAGXDocument::Make(320, 120);
  auto* doc = fx.doc.get();
  fx.card = doc->makeNode<pagx::Layer>("card");
  fx.bg = doc->makeNode<pagx::Rectangle>("cardBg");
  fx.bg->percentWidth = 100.0f;
  fx.bg->percentHeight = 100.0f;
  fx.card->contents.push_back(fx.bg);
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.886f, 0.910f, 0.941f, 1.0f};
  fill->color = solid;
  fx.card->contents.push_back(fill);

  fx.row = doc->makeNode<pagx::Layer>("row");
  fx.row->left = 0;
  fx.row->right = 0;
  fx.row->top = 0;
  fx.row->bottom = 0;
  fx.row->layout = pagx::LayoutMode::Horizontal;
  fx.row->gap = 20;
  fx.row->alignment = pagx::Alignment::Center;
  fx.card->children.push_back(fx.row);

  fx.a = doc->makeNode<pagx::Layer>("a");
  fx.a->width = animated ? 100 : 150;
  fx.a->height = animated ? 40 : 60;
  auto* aRect = doc->makeNode<pagx::Rectangle>();
  aRect->percentWidth = 100.0f;
  aRect->percentHeight = 100.0f;
  fx.a->contents.push_back(aRect);
  auto* aFill = doc->makeNode<pagx::Fill>();
  auto* aSolid = doc->makeNode<pagx::SolidColor>();
  aSolid->color = {0.145f, 0.388f, 0.922f, 1.0f};
  aFill->color = aSolid;
  fx.a->contents.push_back(aFill);
  fx.row->children.push_back(fx.a);

  fx.b = doc->makeNode<pagx::Layer>("b");
  fx.b->width = 60;
  fx.b->height = 40;
  auto* bRect = doc->makeNode<pagx::Rectangle>();
  bRect->percentWidth = 100.0f;
  bRect->percentHeight = 100.0f;
  fx.b->contents.push_back(bRect);
  auto* bFill = doc->makeNode<pagx::Fill>();
  auto* bSolid = doc->makeNode<pagx::SolidColor>();
  bSolid->color = {0.059f, 0.463f, 0.431f, 1.0f};
  bFill->color = bSolid;
  fx.b->contents.push_back(bFill);
  fx.row->children.push_back(fx.b);

  doc->layers.push_back(fx.card);
  if (animated) {
    auto* anim = doc->makeNode<pagx::Animation>("resize");
    anim->duration = 60;
    anim->frameRate = 60;
    anim->loop = pagx::LoopMode::Once;
    auto* object = doc->makeNode<pagx::AnimationObject>();
    object->target = "a";
    object->channels.push_back(MakeFloatChannel(doc, "width", 100, 200));
    object->channels.push_back(MakeFloatChannel(doc, "height", 40, 80));
    anim->objects.push_back(object);
    doc->animations.push_back(anim);
  }
  return fx;
}

std::shared_ptr<pagx::PAGLayer> FindRuntimeLayer(const std::shared_ptr<pagx::PAGLayer>& root,
                                                 const pagx::Layer* node) {
  if (root == nullptr) {
    return nullptr;
  }
  if (root->getNode() == node) {
    return root;
  }
  for (const auto& child : root->getChildren()) {
    auto found = FindRuntimeLayer(child, node);
    if (found != nullptr) {
      return found;
    }
  }
  return nullptr;
}

struct TextLayoutFixture {
  std::shared_ptr<pagx::PAGXDocument> doc;
  pagx::Layer* host = nullptr;
  pagx::TextBox* box = nullptr;
  pagx::Text* text = nullptr;
};

TextLayoutFixture MakeTextLayoutDocument(float hostWidth, bool animated) {
  TextLayoutFixture fx = {};
  fx.doc = pagx::PAGXDocument::Make(300, 120);
  auto* doc = fx.doc.get();
  fx.host = doc->makeNode<pagx::Layer>("host");
  fx.host->width = hostWidth;
  fx.host->height = 120;
  fx.box = doc->makeNode<pagx::TextBox>();
  fx.box->percentWidth = 100.0f;
  fx.box->height = 120;
  fx.box->wordWrap = true;
  fx.text = doc->makeNode<pagx::Text>("copy");
  fx.text->text = "Hello PAGX animated layout reflow";
  fx.text->fontSize = 18.0f;
  fx.box->elements.push_back(fx.text);
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = solid;
  fx.box->elements.push_back(fill);
  fx.host->contents.push_back(fx.box);
  doc->layers.push_back(fx.host);
  if (animated) {
    auto* anim = doc->makeNode<pagx::Animation>("resize");
    anim->duration = 60;
    anim->frameRate = 60;
    anim->loop = pagx::LoopMode::Once;
    auto* object = doc->makeNode<pagx::AnimationObject>();
    object->target = "host";
    object->channels.push_back(MakeFloatChannel(doc, "width", 100, 200));
    anim->objects.push_back(object);
    doc->animations.push_back(anim);
  }
  return fx;
}

std::vector<uint8_t> RenderTextFixture(const std::shared_ptr<pagx::PAGXDocument>& doc) {
  auto scene = pagx::PAGScene::Make(doc);
  auto surface = pagx::PAGSurface::MakeOffscreen(300, 120);
  if (scene == nullptr || surface == nullptr || !scene->draw(surface)) {
    return {};
  }
  std::vector<uint8_t> pixels(300 * 120 * 4);
  if (!surface->readPixels(pixels.data(), 300 * 4)) {
    return {};
  }
  return pixels;
}

std::vector<uint8_t> RenderDocument(const std::shared_ptr<pagx::PAGXDocument>& doc, int width,
                                    int height) {
  auto scene = pagx::PAGScene::Make(doc);
  auto surface = pagx::PAGSurface::MakeOffscreen(width, height);
  if (scene == nullptr || surface == nullptr || !scene->draw(surface)) {
    return {};
  }
  std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4);
  if (!surface->readPixels(pixels.data(), width * 4)) {
    return {};
  }
  return pixels;
}

pagx::Fill* MakeBlackFill(pagx::PAGXDocument* doc) {
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.0f, 0.0f, 0.0f, 1.0f};
  fill->color = color;
  return fill;
}

pagx::PathData* MakeSquarePathData(pagx::PAGXDocument* doc) {
  auto* data = doc->makeNode<pagx::PathData>();
  data->moveTo(0, 0);
  data->lineTo(40, 0);
  data->lineTo(40, 20);
  data->lineTo(0, 20);
  data->close();
  return data;
}

struct GeometryFixture {
  std::shared_ptr<pagx::PAGXDocument> doc;
  pagx::Layer* host = nullptr;
  pagx::Rectangle* rect = nullptr;
  pagx::Ellipse* ellipse = nullptr;
  pagx::Polystar* polystar = nullptr;
  pagx::Path* path = nullptr;
  pagx::Group* group = nullptr;
  pagx::Rectangle* groupRect = nullptr;
  pagx::Text* text = nullptr;
};

GeometryFixture MakeGeometryFixture(float hostWidth, bool animated) {
  GeometryFixture fx = {};
  fx.doc = pagx::PAGXDocument::Make(320, 140);
  auto* doc = fx.doc.get();
  fx.host = doc->makeNode<pagx::Layer>("host");
  fx.host->width = hostWidth;
  fx.host->height = 140;

  fx.rect = doc->makeNode<pagx::Rectangle>();
  fx.rect->percentWidth = 100.0f;
  fx.rect->height = 10.0f;
  fx.rect->right = 0.0f;
  fx.rect->top = 0.0f;
  fx.host->contents.push_back(fx.rect);
  fx.host->contents.push_back(MakeBlackFill(doc));

  fx.ellipse = doc->makeNode<pagx::Ellipse>();
  fx.ellipse->percentWidth = 100.0f;
  fx.ellipse->height = 12.0f;
  fx.ellipse->right = 0.0f;
  fx.ellipse->top = 16.0f;
  fx.host->contents.push_back(fx.ellipse);
  fx.host->contents.push_back(MakeBlackFill(doc));

  fx.polystar = doc->makeNode<pagx::Polystar>();
  fx.polystar->percentWidth = 100.0f;
  fx.polystar->height = 16.0f;
  fx.polystar->right = 0.0f;
  fx.polystar->top = 32.0f;
  fx.host->contents.push_back(fx.polystar);
  fx.host->contents.push_back(MakeBlackFill(doc));

  fx.path = doc->makeNode<pagx::Path>();
  fx.path->data = MakeSquarePathData(doc);
  fx.path->percentWidth = 100.0f;
  fx.path->height = 12.0f;
  fx.path->right = 0.0f;
  fx.path->top = 52.0f;
  fx.host->contents.push_back(fx.path);
  fx.host->contents.push_back(MakeBlackFill(doc));

  fx.group = doc->makeNode<pagx::Group>();
  fx.group->percentWidth = 100.0f;
  fx.group->height = 12.0f;
  fx.group->right = 0.0f;
  fx.group->top = 68.0f;
  fx.groupRect = doc->makeNode<pagx::Rectangle>();
  fx.groupRect->percentWidth = 100.0f;
  fx.groupRect->percentHeight = 100.0f;
  fx.group->elements.push_back(fx.groupRect);
  fx.group->elements.push_back(MakeBlackFill(doc));
  fx.host->contents.push_back(fx.group);

  auto* textPathText = doc->makeNode<pagx::Text>("PAGX");
  textPathText->fontSize = 14.0f;
  textPathText->percentWidth = 100.0f;
  textPathText->height = 18.0f;
  textPathText->right = 0.0f;
  textPathText->top = 84.0f;
  auto* textPath = doc->makeNode<pagx::TextPath>();
  textPath->path = MakeSquarePathData(doc);
  fx.host->contents.push_back(textPathText);
  fx.host->contents.push_back(textPath);
  fx.host->contents.push_back(MakeBlackFill(doc));

  fx.text = doc->makeNode<pagx::Text>("Layout");
  fx.text->fontSize = 14.0f;
  fx.text->percentWidth = 100.0f;
  fx.text->height = 18.0f;
  fx.text->right = 0.0f;
  fx.text->top = 108.0f;
  fx.host->contents.push_back(fx.text);
  fx.host->contents.push_back(MakeBlackFill(doc));

  doc->layers.push_back(fx.host);
  if (animated) {
    auto* anim = doc->makeNode<pagx::Animation>("resize");
    anim->duration = 60;
    anim->frameRate = 60;
    anim->loop = pagx::LoopMode::Once;
    auto* object = doc->makeNode<pagx::AnimationObject>();
    object->target = "host";
    object->channels.push_back(MakeFloatChannel(doc, "width", 100, 200));
    anim->objects.push_back(object);
    doc->animations.push_back(anim);
  }
  return fx;
}

}  // namespace

PAGX_TEST(PAGXAnimatedLayoutTest, TextBoxReflowMatchesStatic) {
  auto staticNarrow = MakeTextLayoutDocument(100, false);
  auto staticWide = MakeTextLayoutDocument(200, false);
  auto animated = MakeTextLayoutDocument(100, true);
  auto pixelsNarrow = RenderTextFixture(staticNarrow.doc);
  auto pixelsWide = RenderTextFixture(staticWide.doc);
  ASSERT_EQ(pixelsNarrow.size(), 300u * 120u * 4u);
  ASSERT_EQ(pixelsWide.size(), 300u * 120u * 4u);
  EXPECT_NE(pixelsNarrow, pixelsWide);

  auto scene = pagx::PAGScene::Make(animated.doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(300, 120);
  ASSERT_TRUE(surface != nullptr);
  auto textBoundsBefore = animated.text->layoutBounds();

  timeline->setCurrentTime(0);
  timeline->apply();
  ASSERT_TRUE(scene->draw(surface));
  std::vector<uint8_t> animatedNarrow(300 * 120 * 4);
  ASSERT_TRUE(surface->readPixels(animatedNarrow.data(), 300 * 4));
  EXPECT_EQ(animatedNarrow, pixelsNarrow);

  timeline->setCurrentTime(1000000);
  timeline->apply();
  ASSERT_TRUE(scene->draw(surface));
  std::vector<uint8_t> animatedWide(300 * 120 * 4);
  ASSERT_TRUE(surface->readPixels(animatedWide.data(), 300 * 4));
  EXPECT_EQ(animatedWide, pixelsWide);

  // Source document text state stays identical to the static build at 100px.
  EXPECT_EQ(animated.text->layoutBounds().x, textBoundsBefore.x);
  EXPECT_EQ(animated.text->layoutBounds().y, textBoundsBefore.y);
  EXPECT_EQ(animated.text->layoutBounds().width, textBoundsBefore.width);
  EXPECT_EQ(animated.text->layoutBounds().height, textBoundsBefore.height);

  timeline->setCurrentTime(0);
  timeline->apply();
  ASSERT_TRUE(scene->draw(surface));
  std::vector<uint8_t> backToNarrow(300 * 120 * 4);
  ASSERT_TRUE(surface->readPixels(backToNarrow.data(), 300 * 4));
  EXPECT_EQ(backToNarrow, pixelsNarrow);
}

PAGX_TEST(PAGXAnimatedLayoutTest, TextChangeUnderSizeHoldMatchesStatic) {
  static const std::string kLongText = "Hello PAGX animated layout reflow";
  static const std::string kShortText = "Short";
  auto animated = MakeTextLayoutDocument(200, true);
  auto* doc = animated.doc.get();
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  auto* hostObject = anim->objects.front();
  hostObject->channels.clear();
  auto* widthChannel = MakeFloatChannel(doc, "width", 200, 200);
  widthChannel->keyframes[0].interpolation = pagx::KeyframeInterpolationType::Hold;
  widthChannel->keyframes[1].interpolation = pagx::KeyframeInterpolationType::Hold;
  hostObject->channels.push_back(widthChannel);
  auto* textObject = doc->makeNode<pagx::AnimationObject>();
  textObject->target = "copy";
  auto* textChannel = doc->makeNode<pagx::TypedChannel<std::string>>();
  textChannel->name = "text";
  textChannel->keyframes.push_back({0, kLongText, pagx::KeyframeInterpolationType::Hold, {}, {}});
  textChannel->keyframes.push_back({30, kShortText, pagx::KeyframeInterpolationType::Hold, {}, {}});
  textObject->channels.push_back(textChannel);
  anim->objects.push_back(textObject);

  auto staticLong = MakeTextLayoutDocument(200, false);
  auto staticShort = MakeTextLayoutDocument(200, false);
  staticShort.text->text = kShortText;
  auto pixelsLong = RenderTextFixture(staticLong.doc);
  auto pixelsShort = RenderTextFixture(staticShort.doc);
  ASSERT_EQ(pixelsLong.size(), 300u * 120u * 4u);
  EXPECT_NE(pixelsLong, pixelsShort);

  auto scene = pagx::PAGScene::Make(animated.doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  auto surface = pagx::PAGSurface::MakeOffscreen(300, 120);
  ASSERT_TRUE(surface != nullptr);

  timeline->setCurrentTime(0);
  timeline->apply();
  ASSERT_TRUE(scene->draw(surface));
  std::vector<uint8_t> frameLong(300 * 120 * 4);
  ASSERT_TRUE(surface->readPixels(frameLong.data(), 300 * 4));
  EXPECT_EQ(frameLong, pixelsLong);

  timeline->setCurrentTime(500000);
  timeline->apply();
  ASSERT_TRUE(scene->draw(surface));
  std::vector<uint8_t> frameShort(300 * 120 * 4);
  ASSERT_TRUE(surface->readPixels(frameShort.data(), 300 * 4));
  EXPECT_NE(frameShort, pixelsLong);
  EXPECT_EQ(frameShort, pixelsShort);
  EXPECT_EQ(animated.text->text, kLongText);
}

PAGX_TEST(PAGXAnimatedLayoutTest, InitiallyEmptyTextRestoresInOrder) {
  static const std::string kLongText = "Hello PAGX animated layout reflow";
  auto animated = MakeTextLayoutDocument(200, true);
  animated.text->text = "";
  auto* doc = animated.doc.get();
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  auto* hostObject = anim->objects.front();
  hostObject->channels.clear();
  auto* widthChannel = MakeFloatChannel(doc, "width", 200, 200);
  widthChannel->keyframes[0].interpolation = pagx::KeyframeInterpolationType::Hold;
  widthChannel->keyframes[1].interpolation = pagx::KeyframeInterpolationType::Hold;
  hostObject->channels.push_back(widthChannel);
  auto* textObject = doc->makeNode<pagx::AnimationObject>();
  textObject->target = "copy";
  auto* textChannel = doc->makeNode<pagx::TypedChannel<std::string>>();
  textChannel->name = "text";
  textChannel->keyframes.push_back(
      {0, std::string(""), pagx::KeyframeInterpolationType::Hold, {}, {}});
  textChannel->keyframes.push_back({30, kLongText, pagx::KeyframeInterpolationType::Hold, {}, {}});
  textObject->channels.push_back(textChannel);
  anim->objects.push_back(textObject);

  auto staticFull = MakeTextLayoutDocument(200, false);
  auto pixelsFull = RenderTextFixture(staticFull.doc);
  ASSERT_EQ(pixelsFull.size(), 300u * 120u * 4u);

  auto scene = pagx::PAGScene::Make(animated.doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  auto surface = pagx::PAGSurface::MakeOffscreen(300, 120);
  ASSERT_TRUE(surface != nullptr);

  timeline->setCurrentTime(0);
  timeline->apply();
  ASSERT_TRUE(scene->draw(surface));
  std::vector<uint8_t> emptyFrame(300 * 120 * 4, 0);
  std::vector<uint8_t> frameEmpty(300 * 120 * 4);
  ASSERT_TRUE(surface->readPixels(frameEmpty.data(), 300 * 4));
  EXPECT_EQ(frameEmpty, emptyFrame);

  timeline->setCurrentTime(500000);
  timeline->apply();
  ASSERT_TRUE(scene->draw(surface));
  std::vector<uint8_t> frameFull(300 * 120 * 4);
  ASSERT_TRUE(surface->readPixels(frameFull.data(), 300 * 4));
  EXPECT_EQ(frameFull, pixelsFull);
  EXPECT_EQ(animated.text->text, "");
}

PAGX_TEST(PAGXAnimatedLayoutTest, SpecSampleCheckpoints) {
  auto doc =
      pagx::PAGXImporter::FromFile(ProjectPath::Absolute("spec/samples/animated_layout.pagx"));
  ASSERT_TRUE(doc != nullptr);
  ASSERT_TRUE(doc->errors.empty());
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  auto* binding = scene->mutableBinding();
  const auto* a = doc->findNode("a");
  const auto* b = doc->findNode("b");
  const auto* card = doc->findNode("card");
  ASSERT_TRUE(a != nullptr && b != nullptr && card != nullptr);
  auto pagA = FindRuntimeLayer(scene->rootComposition(), static_cast<const pagx::Layer*>(a));
  ASSERT_TRUE(pagA != nullptr);
  auto tgfxA = binding->get<tgfx::Layer>(a);
  auto tgfxB = binding->get<tgfx::Layer>(b);
  auto tgfxCard = binding->get<tgfx::Layer>(card);
  ASSERT_TRUE(tgfxA != nullptr && tgfxB != nullptr && tgfxCard != nullptr);

  struct Checkpoint {
    int64_t microseconds;
    float aWidth;
    float aHeight;
    float bX;
    float bY;
    float cardWidth;
    float cardHeight;
  };
  const Checkpoint checkpoints[] = {
      {0, 100, 40, 120, 0, 180, 40},
      {500000, 150, 60, 170, 10, 230, 60},
      {1000000, 200, 80, 220, 20, 280, 80},
      {0, 100, 40, 120, 0, 180, 40},
  };
  for (const auto& check : checkpoints) {
    timeline->setCurrentTime(check.microseconds);
    timeline->apply();
    // A public bounds query commits pending layout before reporting geometry.
    pagA->getBounds();
    EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), check.aWidth);
    EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).height(), check.aHeight);
    EXPECT_FLOAT_EQ(tgfxB->getRelativeMatrix(tgfxCard.get()).getTranslateX(), check.bX);
    EXPECT_FLOAT_EQ(tgfxB->getRelativeMatrix(tgfxCard.get()).getTranslateY(), check.bY);
    EXPECT_FLOAT_EQ(tgfxCard->getBounds(nullptr).width(), check.cardWidth);
    EXPECT_FLOAT_EQ(tgfxCard->getBounds(nullptr).height(), check.cardHeight);
  }
}

PAGX_TEST(PAGXAnimatedLayoutTest, MultipleScenesAreIsolated) {
  auto fx = MakeAnimatedLayoutDocument(true);
  auto scene1 = pagx::PAGScene::Make(fx.doc);
  auto scene2 = pagx::PAGScene::Make(fx.doc);
  ASSERT_TRUE(scene1 != nullptr && scene2 != nullptr);
  auto timeline1 = std::static_pointer_cast<pagx::PAGAnimation>(scene1->getDefaultTimeline());
  auto timeline2 = std::static_pointer_cast<pagx::PAGAnimation>(scene2->getDefaultTimeline());
  ASSERT_TRUE(timeline1 != nullptr && timeline2 != nullptr);

  timeline1->setCurrentTime(0);
  timeline1->apply();
  timeline2->setCurrentTime(1000000);
  timeline2->apply();
  // Public queries commit each scene's pending layout independently.
  scene1->getLayersUnderPoint(130, 10);
  scene2->getLayersUnderPoint(130, 10);
  auto card1 = scene1->mutableBinding()->get<tgfx::Layer>(fx.card);
  auto card2 = scene2->mutableBinding()->get<tgfx::Layer>(fx.card);
  ASSERT_TRUE(card1 != nullptr && card2 != nullptr);
  EXPECT_FLOAT_EQ(card1->getBounds(nullptr).width(), 180.0f);
  EXPECT_FLOAT_EQ(card2->getBounds(nullptr).width(), 280.0f);
  EXPECT_FLOAT_EQ(fx.card->layoutBounds().width, 180.0f);
  EXPECT_FLOAT_EQ(fx.a->width, 100.0f);

  auto hits1 = scene1->getLayersUnderPoint(130, 10);
  auto hits2 = scene2->getLayersUnderPoint(130, 10);
  ASSERT_FALSE(hits1.empty());
  ASSERT_FALSE(hits2.empty());
  EXPECT_EQ(hits1.front()->getNode(), fx.b);
  EXPECT_EQ(hits2.front()->getNode(), fx.a);
  EXPECT_FLOAT_EQ(fx.card->layoutBounds().width, 180.0f);
  EXPECT_FLOAT_EQ(card1->getBounds(nullptr).width(), 180.0f);
  EXPECT_FLOAT_EQ(card2->getBounds(nullptr).width(), 280.0f);

  timeline1->setCurrentTime(1000000);
  timeline1->apply();
  timeline2->setCurrentTime(0);
  timeline2->apply();
  auto surface = pagx::PAGSurface::MakeOffscreen(320, 120);
  ASSERT_TRUE(surface != nullptr);
  ASSERT_TRUE(scene1->draw(surface));
  ASSERT_TRUE(scene2->draw(surface));
  EXPECT_FLOAT_EQ(card1->getBounds(nullptr).width(), 280.0f);
  EXPECT_FLOAT_EQ(card2->getBounds(nullptr).width(), 180.0f);
}

PAGX_TEST(PAGXAnimatedLayoutTest, ZeroSizeDerivedClipAndRecovery) {
  auto fx = MakeAnimatedLayoutDocument(true);
  auto* anim = static_cast<pagx::Animation*>(fx.doc->animations.front());
  anim->duration = 120;
  auto& channels = anim->objects.front()->channels;
  auto* widthChannel = static_cast<pagx::TypedChannel<float>*>(channels[0]);
  auto* heightChannel = static_cast<pagx::TypedChannel<float>*>(channels[1]);
  widthChannel->keyframes = {
      {0, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {30, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {120, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
  };
  heightChannel->keyframes = {
      {0, 40.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {30, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {120, 40.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
  };

  auto scene = pagx::PAGScene::Make(fx.doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  auto* binding = scene->mutableBinding();
  auto tgfxA = binding->get<tgfx::Layer>(fx.a);
  auto tgfxCard = binding->get<tgfx::Layer>(fx.card);
  ASSERT_TRUE(tgfxA != nullptr && tgfxCard != nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(320, 120);
  ASSERT_TRUE(surface != nullptr);

  timeline->setCurrentTime(500000);
  timeline->apply();
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).height(), 0.0f);
  EXPECT_FLOAT_EQ(tgfxCard->getBounds(nullptr).width(), 80.0f);
  EXPECT_FLOAT_EQ(tgfxCard->getBounds(nullptr).height(), 40.0f);
  auto hitsAtZero = scene->getLayersUnderPoint(10, 10);
  for (const auto& hit : hitsAtZero) {
    EXPECT_NE(hit->getNode(), fx.a);
  }

  timeline->setCurrentTime(2000000);
  timeline->apply();
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), 100.0f);
  EXPECT_FLOAT_EQ(tgfxCard->getBounds(nullptr).width(), 180.0f);
  EXPECT_FLOAT_EQ(tgfxCard->getBounds(nullptr).height(), 40.0f);
  auto hitsRecovered = scene->getLayersUnderPoint(10, 10);
  ASSERT_FALSE(hitsRecovered.empty());
  EXPECT_EQ(hitsRecovered.front()->getNode(), fx.a);
}

PAGX_TEST(PAGXAnimatedLayoutTest, IncrementalRefreshPreservesLayout) {
  auto fx = MakeAnimatedLayoutDocument(true);
  auto scene = pagx::PAGScene::Make(fx.doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  auto* binding = scene->mutableBinding();
  auto tgfxB = binding->get<tgfx::Layer>(fx.b);
  auto tgfxCard = binding->get<tgfx::Layer>(fx.card);
  ASSERT_TRUE(tgfxB != nullptr && tgfxCard != nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(320, 120);
  ASSERT_TRUE(surface != nullptr);

  timeline->setCurrentTime(500000);
  timeline->apply();
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FLOAT_EQ(tgfxB->getRelativeMatrix(tgfxCard.get()).getTranslateX(), 170.0f);

  // An unrelated alpha edit on B must not reset B's layout position or the active size input.
  auto* alphaChannel = fx.doc->makeNode<pagx::TypedChannel<float>>();
  alphaChannel->name = "alpha";
  alphaChannel->keyframes.push_back({0, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  alphaChannel->keyframes.push_back({60, 0.5f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  auto* bObject = fx.doc->makeNode<pagx::AnimationObject>();
  bObject->target = "b";
  bObject->channels.push_back(alphaChannel);
  static_cast<pagx::Animation*>(fx.doc->animations.front())->objects.push_back(bObject);
  fx.doc->notifyChange({alphaChannel}, true);

  EXPECT_EQ(timeline->currentTime(), 500000);
  timeline->apply();
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FLOAT_EQ(tgfxB->getRelativeMatrix(tgfxCard.get()).getTranslateX(), 170.0f);
  EXPECT_NEAR(tgfxB->alpha(), 0.5f, 1.0e-3f);

  timeline->setCurrentTime(0);
  timeline->apply();
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FLOAT_EQ(tgfxCard->getBounds(nullptr).width(), 180.0f);
  EXPECT_FLOAT_EQ(tgfxB->getRelativeMatrix(tgfxCard.get()).getTranslateX(), 120.0f);
}

PAGX_TEST(PAGXAnimatedLayoutTest, BasicCheckpoints) {
  auto fx = MakeAnimatedLayoutDocument(true);
  auto scene = pagx::PAGScene::Make(fx.doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  auto* binding = scene->mutableBinding();
  auto pagA = FindRuntimeLayer(scene->rootComposition(), fx.a);
  ASSERT_TRUE(pagA != nullptr);
  auto tgfxCard = binding->get<tgfx::Layer>(fx.card);
  auto tgfxA = binding->get<tgfx::Layer>(fx.a);
  auto tgfxB = binding->get<tgfx::Layer>(fx.b);
  ASSERT_TRUE(tgfxCard != nullptr && tgfxA != nullptr && tgfxB != nullptr);

  struct Checkpoint {
    int64_t microseconds;
    float aWidth;
    float aHeight;
    float bX;
    float bY;
    float cardWidth;
    float cardHeight;
  };
  const Checkpoint checkpoints[] = {
      {0, 100, 40, 120, 0, 180, 40},
      {500000, 150, 60, 170, 10, 230, 60},
      {1000000, 200, 80, 220, 20, 280, 80},
      {0, 100, 40, 120, 0, 180, 40},
  };
  for (const auto& check : checkpoints) {
    timeline->setCurrentTime(check.microseconds);
    timeline->apply();
    // A public bounds query commits pending layout before reporting geometry.
    pagA->getBounds();
    // Source author fields and static layout results never change during playback.
    EXPECT_FLOAT_EQ(fx.a->width, 100.0f);
    EXPECT_FLOAT_EQ(fx.a->height, 40.0f);
    EXPECT_FLOAT_EQ(fx.a->layoutBounds().width, 100.0f);
    EXPECT_FLOAT_EQ(fx.a->layoutBounds().height, 40.0f);
    EXPECT_FLOAT_EQ(fx.card->layoutBounds().width, 180.0f);
    EXPECT_FLOAT_EQ(fx.card->layoutBounds().height, 40.0f);
    EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), check.aWidth);
    EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).height(), check.aHeight);
    EXPECT_FLOAT_EQ(tgfxB->getRelativeMatrix(tgfxCard.get()).getTranslateX(), check.bX);
    EXPECT_FLOAT_EQ(tgfxB->getRelativeMatrix(tgfxCard.get()).getTranslateY(), check.bY);
    EXPECT_FLOAT_EQ(tgfxCard->getBounds(nullptr).width(), check.cardWidth);
    EXPECT_FLOAT_EQ(tgfxCard->getBounds(nullptr).height(), check.cardHeight);
  }
}

PAGX_TEST(PAGXAnimatedLayoutTest, DerivedGeometryAndClipMatchStatic) {
  auto animated = MakeGeometryFixture(100, true);
  auto staticMid = MakeGeometryFixture(150, false);
  const auto staticPixels = RenderDocument(staticMid.doc, 320, 140);
  ASSERT_EQ(staticPixels.size(), 320u * 140u * 4u);
  auto staticScene = pagx::PAGScene::Make(staticMid.doc);
  ASSERT_TRUE(staticScene != nullptr);
  float staticStarRadius =
      staticScene->mutableBinding()->get<tgfx::Polystar>(staticMid.polystar)->outerRadius();

  auto scene = pagx::PAGScene::Make(animated.doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(320, 140);
  ASSERT_TRUE(surface != nullptr);
  auto binding = scene->mutableBinding();

  timeline->setCurrentTime(0);
  timeline->apply();
  ASSERT_TRUE(scene->draw(surface));
  std::vector<uint8_t> startPixels(320 * 140 * 4);
  ASSERT_TRUE(surface->readPixels(startPixels.data(), 320 * 4));
  EXPECT_NE(startPixels, staticPixels);
  EXPECT_FLOAT_EQ(binding->get<tgfx::Rectangle>(animated.rect)->size().width, 100.0f);
  EXPECT_FLOAT_EQ(binding->get<tgfx::Ellipse>(animated.ellipse)->size().width, 100.0f);
  EXPECT_GT(binding->get<tgfx::Polystar>(animated.polystar)->outerRadius(), 0.0f);
  EXPECT_FLOAT_EQ(binding->get<tgfx::VectorGroup>(animated.group)->position().x, 0.0f);

  timeline->setCurrentTime(500000);
  timeline->apply();
  ASSERT_TRUE(scene->draw(surface));
  std::vector<uint8_t> midPixels(320 * 140 * 4);
  ASSERT_TRUE(surface->readPixels(midPixels.data(), 320 * 4));
  EXPECT_EQ(midPixels, staticPixels);
  EXPECT_FLOAT_EQ(binding->get<tgfx::Rectangle>(animated.rect)->size().width, 150.0f);
  EXPECT_FLOAT_EQ(binding->get<tgfx::Ellipse>(animated.ellipse)->size().width, 150.0f);
  EXPECT_FLOAT_EQ(binding->get<tgfx::Polystar>(animated.polystar)->outerRadius(), staticStarRadius);
  EXPECT_FLOAT_EQ(binding->get<tgfx::VectorGroup>(animated.group)->position().x, 0.0f);

  EXPECT_FLOAT_EQ(animated.host->width, 100.0f);
  EXPECT_FLOAT_EQ(animated.host->layoutBounds().width, 100.0f);
  EXPECT_FLOAT_EQ(animated.rect->layoutBounds().width, 100.0f);
  EXPECT_FLOAT_EQ(animated.ellipse->layoutBounds().width, 100.0f);
  EXPECT_FLOAT_EQ(animated.polystar->layoutBounds().width, 100.0f);
  EXPECT_FLOAT_EQ(animated.path->layoutBounds().width, 100.0f);
  EXPECT_FLOAT_EQ(animated.group->layoutBounds().width, 100.0f);
}

PAGX_TEST(PAGXAnimatedLayoutTest, TimingModesAndChannelOverrides) {
  auto fx = MakeAnimatedLayoutDocument(true);
  auto* anim = static_cast<pagx::Animation*>(fx.doc->animations.front());
  auto* widthChannel = static_cast<pagx::TypedChannel<float>*>(anim->objects.front()->channels[0]);
  anim->objects.front()->channels.pop_back();

  auto scene = pagx::PAGScene::Make(fx.doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  auto* binding = scene->mutableBinding();
  auto tgfxA = binding->get<tgfx::Layer>(fx.a);
  auto tgfxCard = binding->get<tgfx::Layer>(fx.card);
  auto tgfxBg = binding->get<tgfx::Rectangle>(fx.bg);
  ASSERT_TRUE(tgfxA != nullptr && tgfxCard != nullptr && tgfxBg != nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(320, 120);
  ASSERT_TRUE(surface != nullptr);
  auto commit = [&]() { EXPECT_TRUE(scene->draw(surface)); };

  // Hold holds the starting value until the next keyframe, and Once stays on its final frame.
  widthChannel->keyframes[0].interpolation = pagx::KeyframeInterpolationType::Hold;
  timeline->setCurrentTime(250000);
  timeline->apply();
  commit();
  EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), 100.0f);
  EXPECT_FLOAT_EQ(tgfxCard->getBounds(nullptr).width(), 180.0f);
  timeline->setCurrentTime(1000000);
  timeline->apply();
  commit();
  EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), 200.0f);
  timeline->setCurrentTime(5000000);
  timeline->apply();
  commit();
  EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), 200.0f);
  timeline->setCurrentTime(0);
  timeline->apply();
  commit();
  EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), 100.0f);

  // Bezier easing produces a non-linear midpoint distinct from linear 150.
  widthChannel->keyframes[0].interpolation = pagx::KeyframeInterpolationType::Bezier;
  widthChannel->keyframes[0].bezierOut = {0.9f, 0.0f};
  widthChannel->keyframes[1].bezierIn = {1.0f, 0.1f};
  fx.doc->notifyChange({widthChannel}, false);
  timeline->setCurrentTime(500000);
  timeline->apply();
  commit();
  float bezierMid = tgfxA->getBounds(nullptr).width();
  EXPECT_GT(bezierMid, 100.0f);
  EXPECT_LT(bezierMid, 150.0f);

  // Loop and PingPong fold the same elapsed time onto different phases.
  widthChannel->keyframes[0].interpolation = pagx::KeyframeInterpolationType::Linear;
  anim->loop = pagx::LoopMode::Loop;
  fx.doc->notifyChange({anim}, false);
  timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  timeline->setCurrentTime(1250000);
  timeline->apply();
  commit();
  EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), 125.0f);
  anim->loop = pagx::LoopMode::PingPong;
  fx.doc->notifyChange({anim}, false);
  timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  timeline->setCurrentTime(1250000);
  timeline->apply();
  commit();
  EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), 175.0f);

  // Non-full mix blends into the existing effective input without changing authored fields.
  anim->loop = pagx::LoopMode::Once;
  fx.doc->notifyChange({anim}, false);
  timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  timeline->setCurrentTime(0);
  timeline->apply();
  commit();
  timeline->setCurrentTime(1000000);
  timeline->apply(0.5f);
  commit();
  EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), 150.0f);
  EXPECT_FLOAT_EQ(fx.a->width, 100.0f);

  // A visual override on the content rectangle wins over layout geometry on the same axis.
  auto* rectWidth = fx.doc->makeNode<pagx::TypedChannel<float>>();
  rectWidth->name = "size.width";
  rectWidth->keyframes.push_back({0, 30.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  rectWidth->keyframes.push_back({60, 30.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  auto* rectObject = fx.doc->makeNode<pagx::AnimationObject>();
  rectObject->target = "cardBg";
  rectObject->channels.push_back(rectWidth);
  anim->objects.push_back(rectObject);
  fx.doc->notifyChange({rectWidth}, true);
  timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  timeline->setCurrentTime(500000);
  timeline->apply();
  commit();
  EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), 150.0f);
  EXPECT_FLOAT_EQ(tgfxBg->size().width, 30.0f);
  EXPECT_FLOAT_EQ(fx.bg->layoutBounds().width, 180.0f);
}

PAGX_TEST(PAGXAnimatedLayoutTest, IncrementalChannelEdits) {
  auto fx = MakeAnimatedLayoutDocument(true);
  auto scene = pagx::PAGScene::Make(fx.doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  auto* binding = scene->mutableBinding();
  auto tgfxA = binding->get<tgfx::Layer>(fx.a);
  auto tgfxCard = binding->get<tgfx::Layer>(fx.card);
  ASSERT_TRUE(tgfxA != nullptr && tgfxCard != nullptr);
  auto* anim = static_cast<pagx::Animation*>(fx.doc->animations.front());
  auto* object = anim->objects.front();
  auto* widthChannel = static_cast<pagx::TypedChannel<float>*>(object->channels[0]);
  auto surface = pagx::PAGSurface::MakeOffscreen(320, 120);
  ASSERT_TRUE(surface != nullptr);
  auto commit = [&]() { EXPECT_TRUE(scene->draw(surface)); };

  timeline->setCurrentTime(500000);
  timeline->apply();
  commit();
  EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), 150.0f);

  // Editing the curve is picked up at the current time without advancing or resetting the clock.
  widthChannel->keyframes[1].value = 300.0f;
  fx.doc->notifyChange({widthChannel}, false);
  EXPECT_EQ(timeline->currentTime(), 500000);
  timeline->apply();
  commit();
  EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), 200.0f);

  // Removing the last width driver restores the authored static size and layout.
  object->channels.erase(object->channels.begin());
  fx.doc->notifyChange({object}, true);
  EXPECT_EQ(timeline->currentTime(), 500000);
  timeline->apply();
  commit();
  EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), 100.0f);
  EXPECT_FLOAT_EQ(tgfxCard->getBounds(nullptr).width(), 180.0f);

  // Switching the animation target moves the effective input to the new layer.
  object->target = "b";
  object->channels.push_back(MakeFloatChannel(fx.doc.get(), "width", 60, 160));
  fx.doc->notifyChange({object}, true);
  timeline->apply();
  commit();
  EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), 100.0f);
  EXPECT_FLOAT_EQ(binding->get<tgfx::Layer>(fx.b)->getBounds(nullptr).width(), 110.0f);
}

PAGX_TEST(PAGXAnimatedLayoutTest, HostQueriesRecordAndOutputView) {
  auto fx = MakeAnimatedLayoutDocument(true);
  auto scene = pagx::PAGScene::Make(fx.doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  auto pagA = FindRuntimeLayer(scene->rootComposition(), fx.a);
  ASSERT_TRUE(pagA != nullptr);
  auto pagCard = FindRuntimeLayer(scene->rootComposition(), fx.card);
  ASSERT_TRUE(pagCard != nullptr);
  auto* binding = scene->mutableBinding();
  auto tgfxA = binding->get<tgfx::Layer>(fx.a);
  ASSERT_TRUE(tgfxA != nullptr);

  timeline->setCurrentTime(1000000);
  timeline->apply();
  EXPECT_TRUE(scene->hasContentChanged());
  // Bounds and matrix queries commit pending layout without drawing.
  EXPECT_FLOAT_EQ(pagA->getBounds().width, 200.0f);
  EXPECT_FLOAT_EQ(pagCard->getBounds().width, 280.0f);
  EXPECT_FLOAT_EQ(pagA->getGlobalMatrix().a, 1.0f);
  auto tight = scene->boundsInSurface(pagCard, true);
  EXPECT_FLOAT_EQ(tight.width, 280.0f);
  EXPECT_FLOAT_EQ(tgfxA->getBounds(nullptr).width(), 200.0f);
  ASSERT_TRUE(scene->draw(pagx::PAGSurface::MakeOffscreen(320, 120)));

  // Animated documents still cannot declare a dynamic output view.
  fx.doc->setOutputView("card", {0, 0, 180, 40});
  EXPECT_EQ(pagx::PAGScene::Make(fx.doc), nullptr);
}

PAGX_TEST(PAGXAnimatedLayoutTest, StructuralLayoutInvariants) {
  auto staticFx = MakeAnimatedLayoutDocument(false);
  auto staticScene = pagx::PAGScene::Make(staticFx.doc);
  ASSERT_TRUE(staticScene != nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(320, 120);
  ASSERT_TRUE(surface != nullptr);
  ASSERT_TRUE(staticScene->draw(surface));
  EXPECT_FALSE(staticScene->rootComposition()->hasPendingLayout());
  EXPECT_FALSE(staticScene->rootComposition()->hasPublishedLayout());

  auto fx = MakeAnimatedLayoutDocument(true);
  auto scene1 = pagx::PAGScene::Make(fx.doc);
  auto scene2 = pagx::PAGScene::Make(fx.doc);
  ASSERT_TRUE(scene1 != nullptr && scene2 != nullptr);
  auto timeline1 = std::static_pointer_cast<pagx::PAGAnimation>(scene1->getDefaultTimeline());
  ASSERT_TRUE(timeline1 != nullptr);

  timeline1->setCurrentTime(500000);
  timeline1->apply();
  EXPECT_TRUE(scene1->rootComposition()->hasPendingLayout());
  EXPECT_FALSE(scene2->rootComposition()->hasPendingLayout());
  EXPECT_FALSE(scene2->rootComposition()->hasPublishedLayout());

  ASSERT_TRUE(scene1->draw(surface));
  EXPECT_FALSE(scene1->rootComposition()->hasPendingLayout());
  EXPECT_TRUE(scene1->rootComposition()->hasPublishedLayout());
  EXPECT_FALSE(scene2->rootComposition()->hasPendingLayout());
  EXPECT_FALSE(scene2->rootComposition()->hasPublishedLayout());

  // Re-applying the same effective input does not re-solve.
  scene1->rootComposition()->clearPublishedLayout();
  timeline1->apply();
  EXPECT_FALSE(scene1->rootComposition()->hasPendingLayout());
  EXPECT_FALSE(scene1->rootComposition()->hasPublishedLayout());

  // Multiple writes on one instance merge into a single pending solve before the first read.
  timeline1->setCurrentTime(250000);
  timeline1->apply();
  timeline1->setCurrentTime(750000);
  timeline1->apply();
  EXPECT_TRUE(scene1->rootComposition()->hasPendingLayout());
  ASSERT_TRUE(scene1->draw(surface));
  EXPECT_FALSE(scene1->rootComposition()->hasPendingLayout());
  EXPECT_FLOAT_EQ(scene1->mutableBinding()->get<tgfx::Layer>(fx.a)->getBounds(nullptr).width(),
                  175.0f);
}

PAGX_TEST(PAGXAnimatedLayoutTest, IllegalAxesAndDataBindRejected) {
  auto fx = MakeAnimatedLayoutDocument(true);
  auto* doc = fx.doc.get();
  auto addFill = [&](pagx::Layer* layer) {
    auto* fill = doc->makeNode<pagx::Fill>();
    auto* color = doc->makeNode<pagx::SolidColor>();
    color->color = {0.2f, 0.4f, 0.8f, 1.0f};
    fill->color = color;
    layer->contents.push_back(fill);
  };
  auto addFillRect = [&](pagx::Layer* layer) {
    auto* rect = doc->makeNode<pagx::Rectangle>();
    rect->percentWidth = 100.0f;
    rect->percentHeight = 100.0f;
    layer->contents.push_back(rect);
    addFill(layer);
  };
  auto* percent = doc->makeNode<pagx::Layer>("percent");
  percent->percentWidth = 100.0f;
  percent->height = 20;
  addFillRect(percent);
  doc->layers.push_back(percent);
  auto* opposite = doc->makeNode<pagx::Layer>("opposite");
  opposite->left = 10;
  opposite->right = 10;
  opposite->width = 60;
  opposite->height = 20;
  addFillRect(opposite);
  doc->layers.push_back(opposite);
  auto* hug = doc->makeNode<pagx::Layer>("hug");
  auto* hugRect = doc->makeNode<pagx::Rectangle>();
  hugRect->width = 50;
  hugRect->height = 20;
  hug->contents.push_back(hugRect);
  addFill(hug);
  doc->layers.push_back(hug);
  auto* dbLayer = doc->makeNode<pagx::Layer>("dbLayer");
  dbLayer->width = 80;
  dbLayer->height = 20;
  addFillRect(dbLayer);
  doc->layers.push_back(dbLayer);

  auto* viewModel = doc->makeNode<pagx::ViewModel>("model");
  auto* sizeProperty = doc->makeNode<pagx::ViewModelProperty>();
  sizeProperty->name = "size";
  sizeProperty->propertyType = pagx::ViewModelPropertyType::Number;
  viewModel->properties.push_back(sizeProperty);
  doc->viewModel = viewModel;
  auto* db = doc->makeNode<pagx::DataBind>();
  db->source = "$vm.size";
  db->target = "@dbLayer";
  db->channel = "width";
  db->direction = pagx::DataBindDirection::ToTarget;
  doc->dataBinds.push_back(db);

  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  auto addWidthChannel = [&](const char* target, float start, float end) {
    auto* channel = MakeFloatChannel(doc, "width", start, end);
    auto* object = doc->makeNode<pagx::AnimationObject>();
    object->target = target;
    object->channels.push_back(channel);
    anim->objects.push_back(object);
  };
  addWidthChannel("percent", 40, 200);
  addWidthChannel("opposite", 40, 200);
  auto* hugChannel = MakeFloatChannel(doc, "height", 20, 120);
  auto* hugObject = doc->makeNode<pagx::AnimationObject>();
  hugObject->target = "hug";
  hugObject->channels.push_back(hugChannel);
  anim->objects.push_back(hugObject);
  auto* nanChannel = MakeFloatChannel(doc, "width", 40, 200);
  nanChannel->keyframes[0].value = std::numeric_limits<float>::quiet_NaN();
  nanChannel->keyframes[1].value = std::numeric_limits<float>::quiet_NaN();
  auto* nanObject = doc->makeNode<pagx::AnimationObject>();
  nanObject->target = "a";
  nanObject->channels.push_back(nanChannel);
  anim->objects.push_back(nanObject);

  doc->applyLayout();
  auto scene = pagx::PAGScene::Make(fx.doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  auto* binding = scene->mutableBinding();
  auto surface = pagx::PAGSurface::MakeOffscreen(320, 120);
  ASSERT_TRUE(surface != nullptr);
  auto vmSize = scene->viewModel()->propertyNumber("size");
  ASSERT_TRUE(vmSize != nullptr);

  timeline->setCurrentTime(500000);
  timeline->apply();
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FLOAT_EQ(binding->get<tgfx::Layer>(percent)->getBounds(nullptr).width(), 320.0f);
  EXPECT_FLOAT_EQ(binding->get<tgfx::Layer>(opposite)->getBounds(nullptr).width(), 300.0f);
  EXPECT_FLOAT_EQ(binding->get<tgfx::Layer>(hug)->getBounds(nullptr).height(), 20.0f);
  EXPECT_FLOAT_EQ(binding->get<tgfx::Layer>(fx.a)->getBounds(nullptr).width(), 150.0f);

  vmSize->value(250.0f);
  scene->advanceAndApply(16667);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FLOAT_EQ(binding->get<tgfx::Layer>(dbLayer)->getBounds(nullptr).width(), 80.0f);
}

PAGX_TEST(PAGXLayoutReview, RemoveOnlyWidth) {
  auto fx = MakeAnimatedLayoutDocument(true);
  auto* obj = static_cast<pagx::Animation*>(fx.doc->animations.front())->objects.front();
  obj->channels.resize(1);
  auto scene = pagx::PAGScene::Make(fx.doc);
  auto t = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  auto a = FindRuntimeLayer(scene->rootComposition(), fx.a);
  t->setCurrentTime(500000);
  t->apply();
  EXPECT_FLOAT_EQ(a->getBounds().width, 150);
  obj->channels.clear();
  fx.doc->notifyChange({obj}, true);
  t->apply();
  EXPECT_FLOAT_EQ(a->getBounds().width, 100);
}

PAGX_TEST(PAGXLayoutReview, HoldWidth) {
  auto fx = MakeTextLayoutDocument(100, true);
  auto scene = pagx::PAGScene::Make(fx.doc);
  auto t = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  t->setCurrentTime(500000);
  t->apply();
  FindRuntimeLayer(scene->rootComposition(), fx.host)->getBounds();
  t->apply();
  EXPECT_FALSE(scene->rootComposition()->hasPendingLayout());
}

PAGX_TEST(PAGXLayoutReview, RefreshPath) {
  auto fx = MakeGeometryFixture(100, true);
  auto scene = pagx::PAGScene::Make(fx.doc);
  auto* b = scene->mutableBinding();
  auto n = b->layoutTargets.size();
  fx.host->alpha = 0.5;
  fx.doc->notifyChange({fx.host}, false);
  EXPECT_EQ(b->layoutTargets.size(), n);
  // Compare addresses only. A stale pointer must never reach commitLayout().
  for (auto* p : b->layoutTargets) {
    bool live = false;
    for (auto& kv : b->targets)
      if (kv.second.get() == p) live = true;
    EXPECT_TRUE(live);
  }
}

PAGX_TEST(PAGXLayoutReview, EmptyStandalone) {
  auto fx = MakeTextLayoutDocument(100, true);
  fx.host->contents = std::move(fx.box->elements);
  fx.text->text = "";
  auto scene = pagx::PAGScene::Make(fx.doc);
  auto* b = scene->mutableBinding();
  ASSERT_TRUE(b->apply(fx.text, "text", std::string("Hello"), 1));
  ASSERT_TRUE(b->apply(fx.host, "width", 150.0f, 1));
  auto host = FindRuntimeLayer(scene->rootComposition(), fx.host);
  EXPECT_GT(host->getBounds().width, 0);
}

PAGX_TEST(PAGXLayoutReview, EmptyOrder) {
  auto fx = MakeTextLayoutDocument(100, true);
  auto* first = fx.doc->makeNode<pagx::Text>();
  first->text = "Hello";
  fx.box->elements.insert(fx.box->elements.begin(), first);
  fx.text->text = "";
  auto scene = pagx::PAGScene::Make(fx.doc);
  auto* b = scene->mutableBinding();
  ASSERT_TRUE(b->apply(fx.text, "text", std::string("World"), 1));
  ASSERT_TRUE(b->apply(fx.host, "width", 150.0f, 1));
  FindRuntimeLayer(scene->rootComposition(), fx.host)->getBounds();
  auto group = b->get<tgfx::VectorGroup>(fx.box);
  ASSERT_TRUE(group != nullptr);
  EXPECT_EQ(group->elements().front().get(), b->get<tgfx::Text>(first).get());
}

PAGX_TEST(PAGXLayoutReview, DerivedClip) {
  auto fx = MakeAnimatedLayoutDocument(true);
  fx.a->clipToBounds = true;
  auto scene = pagx::PAGScene::Make(fx.doc);
  auto t = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  auto a = FindRuntimeLayer(scene->rootComposition(), fx.a);
  t->setCurrentTime(500000);
  t->apply();
  a->getBounds();
  EXPECT_FLOAT_EQ(scene->mutableBinding()->get<tgfx::Layer>(fx.a)->scrollRect().width(), 150);
}

PAGX_TEST(PAGXLayoutReview, HiddenMask) {
  auto fx = MakeAnimatedLayoutDocument(true);
  fx.a->mask = fx.b;
  fx.b->visible = false;
  auto scene = pagx::PAGScene::Make(fx.doc);
  auto t = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  auto a = FindRuntimeLayer(scene->rootComposition(), fx.a);
  auto target = scene->mutableBinding()->get<tgfx::Layer>(fx.a);
  ASSERT_TRUE(target->hasValidMask());
  t->setCurrentTime(500000);
  t->apply();
  a->getBounds();
  EXPECT_TRUE(target->hasValidMask());
}

PAGX_TEST(PAGXLayoutReview, PausedSibling) {
  auto fx = MakeAnimatedLayoutDocument(true);
  auto scene = pagx::PAGScene::Make(fx.doc);
  auto t = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  auto a = FindRuntimeLayer(scene->rootComposition(), fx.a);
  auto card = FindRuntimeLayer(scene->rootComposition(), fx.card);
  t->setCurrentTime(500000);
  t->apply();
  EXPECT_FLOAT_EQ(a->getBounds().width, 150);
  // No tick between the edit and the bounds query. A stays at 150, gap is 20, B becomes 70.
  fx.b->width = 70;
  fx.doc->notifyChange({fx.b}, true);
  EXPECT_FLOAT_EQ(card->getBounds().width, 240);
}

PAGX_TEST(PAGXLayoutReview, OtherRootEmbedded) {
  auto fx = MakeTextLayoutDocument(100, true);
  auto doc = fx.doc;
  auto driver = doc->makeNode<pagx::Layer>("another");
  driver->width = 100;
  driver->height = 20;
  doc->layers.push_back(driver);
  static_cast<pagx::Animation*>(doc->animations.front())->objects.front()->target = "another";
  auto font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 40;
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = MakeSquarePathData(doc.get());
  glyph->advance = 40;
  font->glyphs.push_back(glyph);
  auto run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 20;
  run->glyphs = {1};
  run->xOffsets = {0};
  run->y = 40;
  run->bounds = {0, 20, 20, 20};
  fx.text->text = "A";
  fx.text->glyphRuns.push_back(run);
  auto s = pagx::PAGScene::Make(doc);
  auto t = std::static_pointer_cast<pagx::PAGAnimation>(s->getDefaultTimeline());
  auto text = s->mutableBinding()->get<tgfx::Text>(fx.text);
  ASSERT_TRUE(text && text->textBlob() != nullptr);
  auto surf = pagx::PAGSurface::MakeOffscreen(300, 120);
  ASSERT_TRUE(surf && s->draw(surf));
  std::vector<uint8_t> pix(300 * 120 * 4);
  ASSERT_TRUE(surf->readPixels(pix.data(), 300 * 4));
  auto count = [](auto& buf) {
    return std::count_if(buf.begin(), buf.end(), [](auto x) { return x != 0; });
  };
  auto before = count(pix);
  EXPECT_GT(before, 0);
  t->setCurrentTime(500000);
  t->apply();
  ASSERT_TRUE(s->draw(surf));
  ASSERT_TRUE(surf->readPixels(pix.data(), 300 * 4));
  EXPECT_TRUE(text->textBlob() != nullptr);
  EXPECT_EQ(count(pix), before);
}

PAGX_TEST(PAGXLayoutReview, RemoveVisual) {
  auto fx = MakeAnimatedLayoutDocument(true);
  auto anim = static_cast<pagx::Animation*>(fx.doc->animations.front());
  auto o = fx.doc->makeNode<pagx::AnimationObject>();
  o->target = "cardBg";
  o->channels.push_back(MakeFloatChannel(fx.doc.get(), "size.width", 30, 30));
  anim->objects.push_back(o);
  auto s = pagx::PAGScene::Make(fx.doc);
  auto t = std::static_pointer_cast<pagx::PAGAnimation>(s->getDefaultTimeline());
  auto bg = s->mutableBinding()->get<tgfx::Rectangle>(fx.bg);
  t->setCurrentTime(500000);
  t->apply();
  s->rootComposition()->flushPendingLayout();
  EXPECT_FLOAT_EQ(bg->size().width, 30);
  o->channels.clear();
  fx.doc->notifyChange({o}, true);
  t->setCurrentTime(1000000);
  t->apply();
  s->rootComposition()->flushPendingLayout();
  EXPECT_FLOAT_EQ(bg->size().width, 280);
}

PAGX_TEST(PAGXLayoutReview, ClipPixels) {
  auto fx = MakeAnimatedLayoutDocument(true);
  fx.a->clipToBounds = true;
  auto s = pagx::PAGScene::Make(fx.doc);
  auto t = std::static_pointer_cast<pagx::PAGAnimation>(s->getDefaultTimeline());
  auto surface = pagx::PAGSurface::MakeOffscreen(320, 120);
  t->setCurrentTime(500000);
  t->apply();
  ASSERT_TRUE(s->draw(surface));
  auto ref = MakeAnimatedLayoutDocument(false);
  ref.a->clipToBounds = true;
  auto staticPix = RenderDocument(ref.doc, 320, 120);
  std::vector<uint8_t> pix(320 * 120 * 4);
  ASSERT_TRUE(surface->readPixels(pix.data(), 320 * 4));
  ASSERT_EQ(staticPix.size(), pix.size());
  int count = 0;
  for (size_t i = 0; i < pix.size(); i += 4)
    if (!std::equal(pix.begin() + i, pix.begin() + i + 4, staticPix.begin() + i)) count++;
  EXPECT_EQ(count, 0);
  auto hits = s->getLayersUnderPoint(130, 20);
  ASSERT_FALSE(hits.empty());
  EXPECT_EQ(hits.front()->getNode(), fx.a);
}

namespace {

size_t CountNonZero(const std::vector<uint8_t>& pixels) {
  return static_cast<size_t>(
      std::count_if(pixels.begin(), pixels.end(), [](uint8_t value) { return value != 0; }));
}

int PixelDiffCount(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
  if (a.size() != b.size()) {
    return -1;
  }
  int count = 0;
  for (size_t i = 0; i < a.size(); i += 4) {
    if (!std::equal(a.begin() + static_cast<ptrdiff_t>(i),
                    a.begin() + static_cast<ptrdiff_t>(i + 4),
                    b.begin() + static_cast<ptrdiff_t>(i))) {
      count++;
    }
  }
  return count;
}

std::vector<uint8_t> RenderFrame(const std::shared_ptr<pagx::PAGScene>& scene,
                                 const std::shared_ptr<pagx::PAGAnimation>& timeline, int64_t time,
                                 const std::shared_ptr<pagx::PAGSurface>& surface, int width,
                                 int height) {
  timeline->setCurrentTime(time);
  timeline->apply();
  if (scene == nullptr || surface == nullptr || !scene->draw(surface)) {
    return {};
  }
  std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4);
  if (!surface->readPixels(pixels.data(), width * 4)) {
    return {};
  }
  return pixels;
}

void AddEmbeddedGlyph(pagx::PAGXDocument* doc, pagx::Text* textNode, const std::string& content) {
  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 40;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = MakeSquarePathData(doc);
  glyph->advance = 40;
  font->glyphs.push_back(glyph);
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 20;
  run->glyphs = {1};
  run->xOffsets = {0};
  run->y = 40;
  run->bounds = {0, 20, 20, 20};
  textNode->text = content;
  textNode->glyphRuns.push_back(run);
}

struct OverflowClipFixture {
  std::shared_ptr<pagx::PAGXDocument> doc;
  pagx::Layer* a = nullptr;
  pagx::Layer* b = nullptr;
  pagx::Layer* card = nullptr;
};

OverflowClipFixture MakeOverflowClipDocument(bool animated, float width, float height) {
  auto fx = MakeAnimatedLayoutDocument(animated);
  OverflowClipFixture result = {};
  result.doc = fx.doc;
  result.a = fx.a;
  result.b = fx.b;
  result.card = fx.card;
  result.a->contents.clear();
  auto* rect = fx.doc->makeNode<pagx::Rectangle>();
  rect->width = 400;
  rect->height = 100;
  result.a->contents.push_back(rect);
  result.a->contents.push_back(MakeBlackFill(fx.doc.get()));
  if (!animated) {
    result.a->width = width;
    result.a->height = height;
  }
  return result;
}

struct MaskClipFixture {
  std::shared_ptr<pagx::PAGXDocument> doc;
  pagx::Layer* masked = nullptr;
  pagx::Layer* mask = nullptr;
};

MaskClipFixture MakeMaskClipDocument(bool animated, bool hideMask) {
  MaskClipFixture fx = {};
  fx.doc = pagx::PAGXDocument::Make(200, 100);
  auto* doc = fx.doc.get();
  fx.masked = doc->makeNode<pagx::Layer>("masked");
  fx.masked->width = 100;
  fx.masked->height = 100;
  auto* aRect = doc->makeNode<pagx::Rectangle>();
  aRect->width = 100;
  aRect->height = 100;
  fx.masked->contents.push_back(aRect);
  auto* aFill = doc->makeNode<pagx::Fill>();
  auto* aColor = doc->makeNode<pagx::SolidColor>();
  aColor->color = {1.0f, 0.0f, 0.0f, 1.0f};
  aFill->color = aColor;
  fx.masked->contents.push_back(aFill);

  fx.mask = doc->makeNode<pagx::Layer>("mask");
  fx.mask->x = 20;
  fx.mask->y = 10;
  fx.mask->width = 60;
  fx.mask->height = 60;
  fx.mask->clipToBounds = true;
  fx.mask->visible = !hideMask;
  auto* bRect = doc->makeNode<pagx::Rectangle>();
  bRect->percentWidth = 100.0f;
  bRect->percentHeight = 100.0f;
  fx.mask->contents.push_back(bRect);
  auto* bFill = doc->makeNode<pagx::Fill>();
  auto* bColor = doc->makeNode<pagx::SolidColor>();
  bColor->color = {0.0f, 1.0f, 0.0f, 1.0f};
  bFill->color = bColor;
  fx.mask->contents.push_back(bFill);

  fx.masked->mask = fx.mask;
  fx.masked->maskType = pagx::MaskType::Alpha;
  doc->layers.push_back(fx.masked);
  doc->layers.push_back(fx.mask);
  if (animated) {
    auto* anim = doc->makeNode<pagx::Animation>("shrinkMask");
    anim->duration = 60;
    anim->frameRate = 60;
    anim->loop = pagx::LoopMode::Once;
    auto* object = doc->makeNode<pagx::AnimationObject>();
    object->target = "mask";
    auto* widthChannel = doc->makeNode<pagx::TypedChannel<float>>();
    widthChannel->name = "width";
    widthChannel->keyframes = {
        {0, 60.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
        {30, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
        {60, 60.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
    };
    auto* heightChannel = doc->makeNode<pagx::TypedChannel<float>>();
    heightChannel->name = "height";
    heightChannel->keyframes = {
        {0, 60.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
        {30, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
        {60, 60.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
    };
    object->channels.push_back(widthChannel);
    object->channels.push_back(heightChannel);
    anim->objects.push_back(object);
    doc->animations.push_back(anim);
  }
  return fx;
}

}  // namespace

PAGX_TEST(PAGXLayoutReview, DerivedClipLifecycleAndIsolation) {
  auto animated = MakeOverflowClipDocument(true, 0, 0);
  animated.a->clipToBounds = true;
  auto* anim = static_cast<pagx::Animation*>(animated.doc->animations.front());
  auto& channels = anim->objects.front()->channels;
  auto* widthChannel = static_cast<pagx::TypedChannel<float>*>(channels[0]);
  auto* heightChannel = static_cast<pagx::TypedChannel<float>*>(channels[1]);
  widthChannel->keyframes = {
      {0, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {30, 150.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {45, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {60, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
  };
  heightChannel->keyframes = {
      {0, 40.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {30, 60.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {45, 0.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {60, 40.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
  };
  auto scene = pagx::PAGScene::Make(animated.doc);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  auto scene2 = pagx::PAGScene::Make(animated.doc);
  auto timeline2 = std::static_pointer_cast<pagx::PAGAnimation>(scene2->getDefaultTimeline());
  auto* binding = scene->mutableBinding();
  auto surface = pagx::PAGSurface::MakeOffscreen(320, 120);
  auto surface2 = pagx::PAGSurface::MakeOffscreen(320, 120);
  ASSERT_TRUE(surface != nullptr && surface2 != nullptr);
  struct Checkpoint {
    int64_t time;
    float width;
    float height;
    int hitX;
    int hitY;
    bool shouldHit;
  };
  const Checkpoint checkpoints[] = {
      {0, 100, 40, 50, 10, true},
      {500000, 150, 60, 130, 20, true},
      {750000, 0, 0, 10, 10, false},
      {1000000, 100, 40, 50, 10, true},
  };
  for (const auto& check : checkpoints) {
    auto pixels = RenderFrame(scene, timeline, check.time, surface, 320, 120);
    ASSERT_EQ(pixels.size(), 320u * 120u * 4u);
    auto ref = MakeOverflowClipDocument(false, check.width, check.height);
    ref.a->clipToBounds = true;
    auto staticPixels = RenderDocument(ref.doc, 320, 120);
    ASSERT_EQ(staticPixels.size(), pixels.size());
    EXPECT_EQ(PixelDiffCount(pixels, staticPixels), 0) << "time=" << check.time;
    auto tgfxA = binding->get<tgfx::Layer>(animated.a);
    ASSERT_TRUE(tgfxA != nullptr);
    EXPECT_FLOAT_EQ(tgfxA->scrollRect().width(), check.width);
    EXPECT_FLOAT_EQ(tgfxA->scrollRect().height(), check.height);
    auto hits = scene->getLayersUnderPoint(check.hitX, check.hitY);
    bool hitA = false;
    for (const auto& hit : hits) {
      hitA = hitA || hit->getNode() == animated.a;
    }
    EXPECT_EQ(hitA, check.shouldHit) << "time=" << check.time;
  }
  auto outsideHits = scene->getLayersUnderPoint(160, 20);
  for (const auto& hit : outsideHits) {
    EXPECT_NE(hit->getNode(), animated.a);
  }

  auto pixels1 = RenderFrame(scene, timeline, 500000, surface, 320, 120);
  auto pixels2 = RenderFrame(scene2, timeline2, 0, surface2, 320, 120);
  EXPECT_FLOAT_EQ(binding->get<tgfx::Layer>(animated.a)->scrollRect().width(), 150);
  EXPECT_FLOAT_EQ(scene2->mutableBinding()->get<tgfx::Layer>(animated.a)->scrollRect().width(),
                  100);
  auto ref1 = MakeOverflowClipDocument(false, 150, 60);
  ref1.a->clipToBounds = true;
  auto ref2 = MakeOverflowClipDocument(false, 100, 40);
  ref2.a->clipToBounds = true;
  EXPECT_EQ(PixelDiffCount(pixels1, RenderDocument(ref1.doc, 320, 120)), 0);
  EXPECT_EQ(PixelDiffCount(pixels2, RenderDocument(ref2.doc, 320, 120)), 0);
}

PAGX_TEST(PAGXLayoutReview, ExplicitScrollRectWithClipToBounds) {
  auto fx = MakeAnimatedLayoutDocument(true);
  fx.a->clipToBounds = true;
  fx.a->scrollRect = {5, 7, 30, 20};
  fx.a->hasScrollRect = true;
  fx.a->scrollRectDerived = false;
  auto scene = pagx::PAGScene::Make(fx.doc);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  auto surface = pagx::PAGSurface::MakeOffscreen(320, 120);
  ASSERT_TRUE(surface != nullptr);
  auto pixels = RenderFrame(scene, timeline, 500000, surface, 320, 120);
  auto tgfxA = scene->mutableBinding()->get<tgfx::Layer>(fx.a);
  ASSERT_TRUE(tgfxA != nullptr);
  EXPECT_FLOAT_EQ(tgfxA->scrollRect().x(), 5);
  EXPECT_FLOAT_EQ(tgfxA->scrollRect().y(), 7);
  EXPECT_FLOAT_EQ(tgfxA->scrollRect().width(), 30);
  EXPECT_FLOAT_EQ(tgfxA->scrollRect().height(), 20);
  auto ref = MakeAnimatedLayoutDocument(false);
  ref.a->clipToBounds = true;
  ref.a->scrollRect = {5, 7, 30, 20};
  ref.a->hasScrollRect = true;
  ref.a->scrollRectDerived = false;
  EXPECT_EQ(PixelDiffCount(pixels, RenderDocument(ref.doc, 320, 120)), 0);

  fx.a->clipToBounds = false;
  fx.doc->notifyChange({fx.a}, true);
  pixels = RenderFrame(scene, timeline, 500000, surface, 320, 120);
  auto refDisabled = MakeAnimatedLayoutDocument(false);
  refDisabled.a->clipToBounds = false;
  refDisabled.a->scrollRect = {5, 7, 30, 20};
  refDisabled.a->hasScrollRect = true;
  refDisabled.a->scrollRectDerived = false;
  EXPECT_EQ(PixelDiffCount(pixels, RenderDocument(refDisabled.doc, 320, 120)), 0);
  EXPECT_FLOAT_EQ(tgfxA->scrollRect().width(), 30);
}

PAGX_TEST(PAGXLayoutReview, DerivedScrollRectExporterRoundTrip) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("frame");
  layer->width = 200;
  layer->height = 200;
  layer->clipToBounds = true;
  layer->scrollRect = {10, 10, 100, 80};
  layer->hasScrollRect = true;
  doc->layers.push_back(layer);
  doc->applyLayout();
  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("scrollRect=\"10,10,100,80\""), std::string::npos);
  EXPECT_NE(xml.find("clipToBounds=\"true\""), std::string::npos);
  auto imported = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(imported != nullptr);
  ASSERT_EQ(imported->layers.size(), 1u);
  auto* round = imported->layers.front();
  EXPECT_TRUE(round->hasScrollRect);
  EXPECT_FALSE(round->scrollRectDerived);
  EXPECT_TRUE(round->clipToBounds);
  EXPECT_FLOAT_EQ(round->scrollRect.x, 10);
  EXPECT_FLOAT_EQ(round->scrollRect.y, 10);
  EXPECT_FLOAT_EQ(round->scrollRect.width, 100);
  EXPECT_FLOAT_EQ(round->scrollRect.height, 80);

  auto derivedDoc = pagx::PAGXDocument::Make(200, 200);
  auto* clipped = derivedDoc->makeNode<pagx::Layer>("clipped");
  clipped->width = 120;
  clipped->height = 90;
  clipped->clipToBounds = true;
  derivedDoc->layers.push_back(clipped);
  derivedDoc->applyLayout();
  EXPECT_TRUE(clipped->scrollRectDerived);
  auto derivedXml = pagx::PAGXExporter::ToXML(*derivedDoc);
  EXPECT_EQ(derivedXml.find("scrollRect="), std::string::npos);
  EXPECT_NE(derivedXml.find("clipToBounds=\"true\""), std::string::npos);
}

PAGX_TEST(PAGXLayoutReview, HiddenMaskPixelSemantics) {
  for (int hideMask = 0; hideMask < 2; ++hideMask) {
    auto fx = MakeMaskClipDocument(true, hideMask != 0);
    auto scene = pagx::PAGScene::Make(fx.doc);
    ASSERT_TRUE(scene != nullptr);
    auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
    auto* binding = scene->mutableBinding();
    auto maskLayer = binding->get<tgfx::Layer>(fx.mask);
    auto maskedLayer = binding->get<tgfx::Layer>(fx.masked);
    ASSERT_TRUE(maskLayer != nullptr && maskedLayer != nullptr);
    EXPECT_TRUE(maskedLayer->hasValidMask());
    auto surface = pagx::PAGSurface::MakeOffscreen(200, 100);
    ASSERT_TRUE(surface != nullptr);

    for (int64_t time : {int64_t(0), int64_t(500000), int64_t(1000000)}) {
      auto pixels = RenderFrame(scene, timeline, time, surface, 200, 100);
      auto ref = MakeMaskClipDocument(false, hideMask != 0);
      if (time == 500000) {
        ref.mask->width = 0;
        ref.mask->height = 0;
      }
      auto refPixels = RenderDocument(ref.doc, 200, 100);
      ASSERT_EQ(refPixels.size(), pixels.size());
      int diffs = PixelDiffCount(pixels, refPixels);
      EXPECT_EQ(diffs, 0) << "hideMask=" << hideMask << " time=" << time;
      if (time == 500000) {
        EXPECT_EQ(maskedLayer->mask(), nullptr);
        EXPECT_EQ(maskLayer->visible(), false);
        EXPECT_FALSE(maskedLayer->visible());
      } else {
        EXPECT_TRUE(maskedLayer->hasValidMask());
        EXPECT_EQ(maskedLayer->mask(), maskLayer);
        EXPECT_EQ(maskLayer->visible(), true);
        EXPECT_TRUE(maskedLayer->visible());
      }
    }
  }
}

PAGX_TEST(PAGXLayoutReview, RemoveMaskRestoresLayer) {
  auto fx = MakeMaskClipDocument(true, false);
  auto scene = pagx::PAGScene::Make(fx.doc);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  auto surface = pagx::PAGSurface::MakeOffscreen(200, 100);
  ASSERT_TRUE(surface != nullptr);
  auto pixels = RenderFrame(scene, timeline, 0, surface, 200, 100);
  ASSERT_EQ(pixels.size(), 200u * 100u * 4u);
  auto maskedLayer = scene->mutableBinding()->get<tgfx::Layer>(fx.masked);
  ASSERT_TRUE(maskedLayer != nullptr);
  EXPECT_TRUE(maskedLayer->hasValidMask());
  fx.masked->mask = nullptr;
  fx.doc->notifyChange({fx.masked}, true);
  EXPECT_EQ(maskedLayer->mask(), nullptr);
  pixels = RenderFrame(scene, timeline, 0, surface, 200, 100);
  auto ref = MakeMaskClipDocument(false, false);
  ref.masked->mask = nullptr;
  auto refPixels = RenderDocument(ref.doc, 200, 100);
  ASSERT_EQ(refPixels.size(), pixels.size());
  EXPECT_EQ(PixelDiffCount(pixels, refPixels), 0);
}

PAGX_TEST(PAGXLayoutReview, VisibleChannelSurvivesLayoutCommit) {
  auto fx = MakeAnimatedLayoutDocument(true);
  auto scene = pagx::PAGScene::Make(fx.doc);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  auto* binding = scene->mutableBinding();
  auto surface = pagx::PAGSurface::MakeOffscreen(320, 120);
  ASSERT_TRUE(surface != nullptr);
  EXPECT_TRUE(binding->apply(fx.b, "visible", pagx::KeyValue{false}, 1.0f));
  auto hiddenPixels = RenderFrame(scene, timeline, 500000, surface, 320, 120);
  auto tgfxB = binding->get<tgfx::Layer>(fx.b);
  ASSERT_TRUE(tgfxB != nullptr);
  EXPECT_FALSE(tgfxB->visible());
  auto hiddenRef = MakeAnimatedLayoutDocument(false);
  hiddenRef.b->visible = false;
  EXPECT_EQ(PixelDiffCount(hiddenPixels, RenderDocument(hiddenRef.doc, 320, 120)), 0);

  EXPECT_TRUE(binding->apply(fx.b, "visible", pagx::KeyValue{true}, 1.0f));
  auto visiblePixels = RenderFrame(scene, timeline, 500000, surface, 320, 120);
  EXPECT_TRUE(tgfxB->visible());
  auto visibleRef = MakeAnimatedLayoutDocument(false);
  EXPECT_EQ(PixelDiffCount(visiblePixels, RenderDocument(visibleRef.doc, 320, 120)), 0);
}

PAGX_TEST(PAGXLayoutReview, RefreshRepeatedKeepsTargetsValid) {
  auto fx = MakeGeometryFixture(100, true);
  auto* doc = fx.doc.get();
  auto* emptyText = doc->makeNode<pagx::Text>();
  emptyText->percentWidth = 100.0f;
  emptyText->height = 18.0f;
  emptyText->right = 0.0f;
  emptyText->top = 130.0f;
  fx.host->contents.push_back(emptyText);
  fx.host->contents.push_back(MakeBlackFill(doc));
  auto scene = pagx::PAGScene::Make(fx.doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  auto* binding = scene->mutableBinding();
  auto initialTargets = binding->layoutTargets.size();
  EXPECT_GT(initialTargets, 0u);
  auto surface = pagx::PAGSurface::MakeOffscreen(320, 140);
  ASSERT_TRUE(surface != nullptr);
  for (int i = 0; i < 5; ++i) {
    fx.host->alpha = 0.5f + 0.05f * static_cast<float>(i);
    fx.doc->notifyChange({fx.host}, false);
    EXPECT_EQ(binding->layoutTargets.size(), initialTargets);
    for (auto* target : binding->layoutTargets) {
      bool alive = false;
      for (const auto& entry : binding->targets) {
        alive = alive || entry.second.get() == target;
      }
      EXPECT_TRUE(alive);
    }
    timeline->setCurrentTime(500000);
    timeline->apply();
    auto host = FindRuntimeLayer(scene->rootComposition(), fx.host);
    ASSERT_TRUE(host != nullptr);
    EXPECT_GT(host->getBounds().width, 0);
    EXPECT_TRUE(scene->draw(surface));
  }
}

PAGX_TEST(PAGXLayoutReview, DriverRemovalAndPausedParentEdit) {
  // Removing only width keeps the height driver active and restores the authored width.
  {
    auto fx = MakeAnimatedLayoutDocument(true);
    auto* object = static_cast<pagx::Animation*>(fx.doc->animations.front())->objects.front();
    auto scene = pagx::PAGScene::Make(fx.doc);
    auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
    auto a = FindRuntimeLayer(scene->rootComposition(), fx.a);
    auto card = FindRuntimeLayer(scene->rootComposition(), fx.card);
    timeline->setCurrentTime(500000);
    timeline->apply();
    EXPECT_FLOAT_EQ(a->getBounds().width, 150);
    EXPECT_FLOAT_EQ(a->getBounds().height, 60);
    object->channels.erase(object->channels.begin());
    fx.doc->notifyChange({object}, true);
    timeline->apply();
    EXPECT_FLOAT_EQ(a->getBounds().width, 100);
    EXPECT_FLOAT_EQ(a->getBounds().height, 60);
    EXPECT_FLOAT_EQ(card->getBounds().width, 180);
    timeline->setCurrentTime(0);
    timeline->apply();
    EXPECT_FLOAT_EQ(a->getBounds().width, 100);
    EXPECT_FLOAT_EQ(a->getBounds().height, 40);
    EXPECT_FLOAT_EQ(card->getBounds().width, 180);
  }
  // Two animations share one axis; removing one keeps the override until the last one is gone.
  {
    auto fx = MakeAnimatedLayoutDocument(true);
    auto* doc = fx.doc.get();
    auto* second = doc->makeNode<pagx::Animation>("second");
    second->duration = 60;
    second->frameRate = 60;
    second->loop = pagx::LoopMode::Once;
    auto* secondObject = doc->makeNode<pagx::AnimationObject>();
    secondObject->target = "a";
    secondObject->channels.push_back(MakeFloatChannel(doc, "width", 80, 120));
    second->objects.push_back(secondObject);
    doc->animations.push_back(second);
    auto scene = pagx::PAGScene::Make(fx.doc);
    auto first = std::static_pointer_cast<pagx::PAGAnimation>(scene->getAnimation("resize"));
    auto secondTimeline =
        std::static_pointer_cast<pagx::PAGAnimation>(scene->getAnimation("second"));
    auto a = FindRuntimeLayer(scene->rootComposition(), fx.a);
    first->setCurrentTime(500000);
    first->apply();
    secondTimeline->setCurrentTime(500000);
    secondTimeline->apply();
    EXPECT_FLOAT_EQ(a->getBounds().width, 100);
    secondObject->channels.clear();
    doc->notifyChange({secondObject}, true);
    secondTimeline->apply();
    EXPECT_FLOAT_EQ(a->getBounds().width, 100);
    first->apply();
    EXPECT_FLOAT_EQ(a->getBounds().width, 150);
    static_cast<pagx::Animation*>(doc->animations.front())->objects.front()->channels.clear();
    doc->notifyChange({static_cast<pagx::Animation*>(doc->animations.front())->objects.front()},
                      true);
    first->apply();
    EXPECT_FLOAT_EQ(a->getBounds().width, 100);
  }
  // Editing a paused parent container updates the layout while keeping the sibling's held input.
  {
    auto fx = MakeAnimatedLayoutDocument(true);
    auto scene = pagx::PAGScene::Make(fx.doc);
    auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
    auto a = FindRuntimeLayer(scene->rootComposition(), fx.a);
    auto card = FindRuntimeLayer(scene->rootComposition(), fx.card);
    timeline->setCurrentTime(500000);
    timeline->apply();
    EXPECT_FLOAT_EQ(a->getBounds().width, 150);
    EXPECT_FLOAT_EQ(card->getBounds().width, 230);
    fx.row->gap = 30;
    fx.doc->notifyChange({fx.row}, true);
    EXPECT_FLOAT_EQ(card->getBounds().width, 240);
    EXPECT_FLOAT_EQ(a->getBounds().width, 150);
  }
}

PAGX_TEST(PAGXLayoutReview, ChannelRenameReleasesOldAxis) {
  auto fx = MakeAnimatedLayoutDocument(true);
  auto* object = static_cast<pagx::Animation*>(fx.doc->animations.front())->objects.front();
  auto* widthChannel = static_cast<pagx::TypedChannel<float>*>(object->channels[0]);
  auto scene = pagx::PAGScene::Make(fx.doc);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  auto a = FindRuntimeLayer(scene->rootComposition(), fx.a);
  auto card = FindRuntimeLayer(scene->rootComposition(), fx.card);
  timeline->setCurrentTime(500000);
  timeline->apply();
  EXPECT_FLOAT_EQ(a->getBounds().width, 150);
  EXPECT_FLOAT_EQ(a->getBounds().height, 60);
  widthChannel->name = "height";
  fx.doc->notifyChange({widthChannel}, true);
  timeline->apply();
  EXPECT_FLOAT_EQ(a->getBounds().width, 100);
  EXPECT_FLOAT_EQ(a->getBounds().height, 60);
  EXPECT_FLOAT_EQ(card->getBounds().width, 180);
}

PAGX_TEST(PAGXLayoutReview, LayoutSolveDeduplicationAndTextSync) {
  auto fx = MakeTextLayoutDocument(100, true);
  auto* doc = fx.doc.get();
  auto* hostObject = static_cast<pagx::Animation*>(doc->animations.front())->objects.front();
  auto* widthChannel = static_cast<pagx::TypedChannel<float>*>(hostObject->channels.front());
  widthChannel->keyframes = {
      {0, 100.0f, pagx::KeyframeInterpolationType::Hold, {}, {}},
      {60, 100.0f, pagx::KeyframeInterpolationType::Hold, {}, {}},
  };
  auto scene = pagx::PAGScene::Make(fx.doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  auto* runtime = scene->rootComposition()->layoutRuntime.get();
  ASSERT_TRUE(runtime != nullptr);
  timeline->setCurrentTime(500000);
  timeline->apply();
  FindRuntimeLayer(scene->rootComposition(), fx.host)->getBounds();
  EXPECT_EQ(runtime->solveCount, 0);
  EXPECT_TRUE(runtime->hasActiveLayoutDrivers());
  ASSERT_TRUE(
      scene->mutableBinding()->apply(fx.text, "text", pagx::KeyValue{std::string("Short")}, 1.0f));
  FindRuntimeLayer(scene->rootComposition(), fx.host)->getBounds();
  EXPECT_EQ(runtime->solveCount, 1);
  EXPECT_GT(runtime->textLayoutCount, 0);
  int shaped = runtime->textLayoutCount;
  timeline->apply();
  FindRuntimeLayer(scene->rootComposition(), fx.host)->getBounds();
  EXPECT_EQ(runtime->solveCount, 1);
  EXPECT_EQ(runtime->textLayoutCount, shaped);

  widthChannel->keyframes = {
      {0, 100.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
      {60, 200.0f, pagx::KeyframeInterpolationType::Linear, {}, {}},
  };
  doc->notifyChange({widthChannel}, false);
  timeline->setCurrentTime(500000);
  timeline->apply();
  FindRuntimeLayer(scene->rootComposition(), fx.host)->getBounds();
  EXPECT_EQ(runtime->solveCount, 2);
  timeline->apply();
  FindRuntimeLayer(scene->rootComposition(), fx.host)->getBounds();
  EXPECT_EQ(runtime->solveCount, 2);
  // Reverting a pending input to the last solved value cancels the pending solve.
  ASSERT_TRUE(scene->mutableBinding()->apply(fx.host, "width", pagx::KeyValue{200.0f}, 1.0f));
  ASSERT_TRUE(scene->mutableBinding()->apply(fx.host, "width", pagx::KeyValue{150.0f}, 1.0f));
  FindRuntimeLayer(scene->rootComposition(), fx.host)->getBounds();
  EXPECT_EQ(runtime->solveCount, 2);
  // Rebuilding targets force-publishes once even when the effective input is unchanged.
  fx.host->alpha = 0.5f;
  doc->notifyChange({fx.host}, false);
  FindRuntimeLayer(scene->rootComposition(), fx.host)->getBounds();
  EXPECT_EQ(runtime->solveCount, 3);
  FindRuntimeLayer(scene->rootComposition(), fx.host)->getBounds();
  EXPECT_EQ(runtime->solveCount, 3);
}

PAGX_TEST(PAGXLayoutReview, EmptyTextPlaceholdersInLayerGroupAndTextBox) {
  auto doc = pagx::PAGXDocument::Make(300, 160);
  auto* root = doc->makeNode<pagx::Layer>("root");
  root->width = 300;
  root->height = 160;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->width = 40;
  rect->height = 20;
  auto* text1 = doc->makeNode<pagx::Text>("t1");
  text1->text = "";
  text1->fontSize = 14.0f;
  auto* rect2 = doc->makeNode<pagx::Rectangle>();
  rect2->width = 30;
  rect2->height = 20;
  auto* text2 = doc->makeNode<pagx::Text>("t2");
  text2->text = "";
  text2->fontSize = 14.0f;
  root->contents = {rect, text1, rect2, text2, MakeBlackFill(doc.get())};
  doc->layers.push_back(root);

  auto* boxHost = doc->makeNode<pagx::Layer>("boxHost");
  boxHost->width = 120;
  boxHost->height = 80;
  auto* box = doc->makeNode<pagx::TextBox>();
  box->width = 120;
  box->height = 80;
  auto* boxFirst = doc->makeNode<pagx::Text>("boxFirst");
  boxFirst->text = "Hi";
  boxFirst->fontSize = 14.0f;
  auto* boxEmpty = doc->makeNode<pagx::Text>("boxEmpty");
  boxEmpty->text = "";
  boxEmpty->fontSize = 14.0f;
  auto* group = doc->makeNode<pagx::Group>();
  auto* groupEmpty = doc->makeNode<pagx::Text>("groupEmpty");
  groupEmpty->text = "";
  groupEmpty->fontSize = 14.0f;
  group->elements.push_back(groupEmpty);
  box->elements = {boxFirst, boxEmpty, group, MakeBlackFill(doc.get())};
  boxHost->contents.push_back(box);
  doc->layers.push_back(boxHost);

  auto* anim = doc->makeNode<pagx::Animation>("showText");
  anim->duration = 60;
  anim->frameRate = 60;
  anim->loop = pagx::LoopMode::Once;
  auto makeTextChannel = [&](const std::string& value) {
    auto* channel = doc->makeNode<pagx::TypedChannel<std::string>>();
    channel->name = "text";
    channel->keyframes = {
        {0, value, pagx::KeyframeInterpolationType::Hold, {}, {}},
        {60, value, pagx::KeyframeInterpolationType::Hold, {}, {}},
    };
    return channel;
  };
  auto makeScalarChannel = [&](const char* name, float value) {
    auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
    channel->name = name;
    channel->keyframes = {
        {0, value, pagx::KeyframeInterpolationType::Hold, {}, {}},
        {60, value, pagx::KeyframeInterpolationType::Hold, {}, {}},
    };
    return channel;
  };
  auto* firstObject = doc->makeNode<pagx::AnimationObject>();
  firstObject->target = "t1";
  firstObject->channels.push_back(makeTextChannel("One"));
  firstObject->channels.push_back(makeScalarChannel("x", 25.0f));
  firstObject->channels.push_back(makeScalarChannel("y", 30.0f));
  auto* secondObject = doc->makeNode<pagx::AnimationObject>();
  secondObject->target = "t2";
  secondObject->channels.push_back(makeTextChannel("Two"));
  auto* boxObject = doc->makeNode<pagx::AnimationObject>();
  boxObject->target = "boxEmpty";
  boxObject->channels.push_back(makeTextChannel("Box"));
  auto* groupObject = doc->makeNode<pagx::AnimationObject>();
  groupObject->target = "groupEmpty";
  groupObject->channels.push_back(makeTextChannel("Nested"));
  anim->objects = {firstObject, secondObject, boxObject, groupObject};
  doc->animations.push_back(anim);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  timeline->setCurrentTime(0);
  timeline->apply();
  FindRuntimeLayer(scene->rootComposition(), root)->getBounds();
  auto* binding = scene->mutableBinding();
  auto vectorLayer = binding->get<tgfx::VectorLayer>(root);
  ASSERT_TRUE(vectorLayer != nullptr);
  ASSERT_EQ(vectorLayer->contents().size(), 5u);
  EXPECT_EQ(vectorLayer->contents()[0].get(), binding->get<tgfx::Rectangle>(rect).get());
  EXPECT_EQ(vectorLayer->contents()[1].get(), binding->get<tgfx::Text>(text1).get());
  EXPECT_EQ(vectorLayer->contents()[2].get(), binding->get<tgfx::Rectangle>(rect2).get());
  EXPECT_EQ(vectorLayer->contents()[3].get(), binding->get<tgfx::Text>(text2).get());
  auto tgfxText1 = binding->get<tgfx::Text>(text1);
  ASSERT_TRUE(tgfxText1 != nullptr);
  EXPECT_FLOAT_EQ(tgfxText1->position().x, 25.0f);
  EXPECT_FLOAT_EQ(tgfxText1->position().y, 30.0f);

  auto boxGroup = binding->get<tgfx::VectorGroup>(box);
  ASSERT_TRUE(boxGroup != nullptr);
  const auto& boxElements = boxGroup->elements();
  ASSERT_EQ(boxElements.size(), 4u);
  EXPECT_EQ(boxElements[0].get(), binding->get<tgfx::Text>(boxFirst).get());
  EXPECT_EQ(boxElements[1].get(), binding->get<tgfx::Text>(boxEmpty).get());
  auto innerGroup = std::static_pointer_cast<tgfx::VectorGroup>(boxElements[2]);
  ASSERT_EQ(innerGroup->elements().size(), 1u);
  EXPECT_EQ(innerGroup->elements()[0].get(), binding->get<tgfx::Text>(groupEmpty).get());

  // Repeated refresh rebuilds placeholders without duplicating elements or losing overrides.
  for (int i = 0; i < 2; ++i) {
    root->alpha = 1.0f - 0.1f * static_cast<float>(i);
    doc->notifyChange({root}, false);
    FindRuntimeLayer(scene->rootComposition(), root)->getBounds();
    vectorLayer = scene->mutableBinding()->get<tgfx::VectorLayer>(root);
    ASSERT_TRUE(vectorLayer != nullptr);
    ASSERT_EQ(vectorLayer->contents().size(), 5u);
    EXPECT_EQ(vectorLayer->contents()[1].get(),
              scene->mutableBinding()->get<tgfx::Text>(text1).get());
    EXPECT_EQ(vectorLayer->contents()[3].get(),
              scene->mutableBinding()->get<tgfx::Text>(text2).get());
    auto refreshedText1 = scene->mutableBinding()->get<tgfx::Text>(text1);
    ASSERT_TRUE(refreshedText1 != nullptr);
    EXPECT_FLOAT_EQ(refreshedText1->position().x, 25.0f);
    EXPECT_FLOAT_EQ(refreshedText1->position().y, 30.0f);
    auto refreshedBox = scene->mutableBinding()->get<tgfx::VectorGroup>(box);
    ASSERT_TRUE(refreshedBox != nullptr);
    ASSERT_EQ(refreshedBox->elements().size(), 4u);
    auto refreshedInner = std::static_pointer_cast<tgfx::VectorGroup>(refreshedBox->elements()[2]);
    ASSERT_EQ(refreshedInner->elements().size(), 1u);
    EXPECT_EQ(refreshedInner->elements()[0].get(),
              scene->mutableBinding()->get<tgfx::Text>(groupEmpty).get());
  }
  // Clearing an existing text removes its blob and restoring it reuses the same object.
  auto tgfxText2 = scene->mutableBinding()->get<tgfx::Text>(text2);
  ASSERT_TRUE(tgfxText2 != nullptr);
  ASSERT_TRUE(scene->mutableBinding()->apply(text2, "text", pagx::KeyValue{std::string("")}, 1.0f));
  FindRuntimeLayer(scene->rootComposition(), root)->getBounds();
  EXPECT_EQ(tgfxText2->textBlob(), nullptr);
  ASSERT_TRUE(
      scene->mutableBinding()->apply(text2, "text", pagx::KeyValue{std::string("Two")}, 1.0f));
  FindRuntimeLayer(scene->rootComposition(), root)->getBounds();
  EXPECT_NE(tgfxText2->textBlob(), nullptr);
  EXPECT_EQ(scene->mutableBinding()->get<tgfx::Text>(text2).get(), tgfxText2.get());
}

PAGX_TEST(PAGXLayoutReview, EmbeddedGlyphReflowClearAndRestore) {
  auto animated = MakeTextLayoutDocument(100, true);
  AddEmbeddedGlyph(animated.doc.get(), animated.text, "A");
  auto* doc = animated.doc.get();
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  auto* textObject = doc->makeNode<pagx::AnimationObject>();
  textObject->target = "copy";
  auto* textChannel = doc->makeNode<pagx::TypedChannel<std::string>>();
  textChannel->name = "text";
  textChannel->keyframes = {
      {0, std::string("A"), pagx::KeyframeInterpolationType::Hold, {}, {}},
      {15, std::string(""), pagx::KeyframeInterpolationType::Hold, {}, {}},
      {30, std::string("A"), pagx::KeyframeInterpolationType::Hold, {}, {}},
  };
  textObject->channels.push_back(textChannel);
  anim->objects.push_back(textObject);
  auto* glyphData = animated.text->glyphData;
  auto sourceRuns = glyphData->layoutRuns.size();
  auto sourceBlob = glyphData->textBlob;
  auto scene = pagx::PAGScene::Make(animated.doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  auto tgfxText = scene->mutableBinding()->get<tgfx::Text>(animated.text);
  ASSERT_TRUE(tgfxText != nullptr);
  ASSERT_NE(tgfxText->textBlob(), nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(300, 120);
  ASSERT_TRUE(surface != nullptr);

  auto clearedPixels = RenderFrame(scene, timeline, 250000, surface, 300, 120);
  EXPECT_EQ(tgfxText->textBlob(), nullptr);
  ASSERT_EQ(clearedPixels.size(), 300u * 120u * 4u);
  EXPECT_EQ(CountNonZero(clearedPixels), size_t(0));

  auto restoredPixels = RenderFrame(scene, timeline, 500000, surface, 300, 120);
  EXPECT_NE(tgfxText->textBlob(), nullptr);
  auto staticRef = MakeTextLayoutDocument(150, false);
  AddEmbeddedGlyph(staticRef.doc.get(), staticRef.text, "A");
  auto staticPixels = RenderDocument(staticRef.doc, 300, 120);
  ASSERT_EQ(staticPixels.size(), restoredPixels.size());
  EXPECT_EQ(PixelDiffCount(restoredPixels, staticPixels), 0);
  EXPECT_EQ(animated.text->text, "A");
  EXPECT_EQ(glyphData->layoutRuns.size(), sourceRuns);
  EXPECT_EQ(glyphData->textBlob, sourceBlob);
}

PAGX_TEST(PAGXLayoutReview, DecorativeTextReflowsAndRestoresAsShapePath) {
  auto animated = MakeTextLayoutDocument(100, true);
  animated.text->emitPdfText = false;
  auto* anim = static_cast<pagx::Animation*>(animated.doc->animations.front());
  auto* object = animated.doc->makeNode<pagx::AnimationObject>();
  object->target = "copy";
  auto* channel = animated.doc->makeNode<pagx::TypedChannel<std::string>>();
  channel->name = "text";
  channel->keyframes = {
      {0, animated.text->text, pagx::KeyframeInterpolationType::Hold, {}, {}},
      {15, std::string(""), pagx::KeyframeInterpolationType::Hold, {}, {}},
      {30, animated.text->text, pagx::KeyframeInterpolationType::Hold, {}, {}},
      {45, std::string("\n"), pagx::KeyframeInterpolationType::Hold, {}, {}},
      {60, animated.text->text, pagx::KeyframeInterpolationType::Hold, {}, {}},
  };
  object->channels.push_back(channel);
  anim->objects.push_back(object);

  auto sourceBlob = animated.text->glyphData->textBlob;
  auto scene = pagx::PAGScene::Make(animated.doc);
  ASSERT_NE(scene, nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_NE(timeline, nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(300, 120);
  ASSERT_NE(surface, nullptr);
  auto narrow = RenderFrame(scene, timeline, 0, surface, 300, 120);
  ASSERT_GT(CountNonZero(narrow), 0u);
  auto path = scene->mutableBinding()->get<tgfx::ShapePath>(animated.text);
  ASSERT_NE(path, nullptr);
  ASSERT_FALSE(path->path().isEmpty());

  auto cleared = RenderFrame(scene, timeline, 250000, surface, 300, 120);
  ASSERT_EQ(cleared.size(), narrow.size());
  EXPECT_EQ(CountNonZero(cleared), 0u);
  EXPECT_TRUE(path->path().isEmpty());

  auto restored = RenderFrame(scene, timeline, 500000, surface, 300, 120);
  EXPECT_GT(CountNonZero(restored), 0u);
  EXPECT_FALSE(path->path().isEmpty());
  EXPECT_EQ(RenderFrame(scene, timeline, 750000, surface, 300, 120), cleared);
  EXPECT_TRUE(path->path().isEmpty());
  auto wide = RenderFrame(scene, timeline, 1000000, surface, 300, 120);
  ASSERT_GT(CountNonZero(wide), 0u);
  auto reference = MakeTextLayoutDocument(200, false);
  reference.text->emitPdfText = false;
  EXPECT_EQ(wide, RenderTextFixture(reference.doc));
  EXPECT_NE(wide, narrow);
  EXPECT_EQ(RenderFrame(scene, timeline, 0, surface, 300, 120), narrow);
  EXPECT_EQ(scene->mutableBinding()->get<tgfx::ShapePath>(animated.text), path);
  EXPECT_EQ(animated.text->glyphData->textBlob, sourceBlob);
}

namespace {

struct WrapKeyPoint {
  double time;
  double value;
};

double WrapLinearEval(const std::vector<WrapKeyPoint>& keys, double framePos) {
  if (framePos <= keys.front().time) {
    return keys.front().value;
  }
  for (size_t i = 0; i + 1 < keys.size(); i++) {
    const auto& k0 = keys[i];
    const auto& k1 = keys[i + 1];
    if (framePos <= k1.time) {
      double fraction = (framePos - k0.time) / (k1.time - k0.time);
      return k0.value + (k1.value - k0.value) * fraction;
    }
  }
  return keys.back().value;
}

int64_t WrapTimeUs(int frame) {
  return static_cast<int64_t>(frame) * 1000000LL / 30;
}

std::string WrapWithoutAnimations(const std::string& xml) {
  auto pos = xml.find("<Animations>");
  if (pos == std::string::npos) {
    return xml;
  }
  return xml.substr(0, pos) + "</pagx>";
}

const char* WrapK06AnimatedXml() {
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
  <Animations>
    <Animation id="resize" duration="60" frameRate="30" loop="once">
      <Object target="A">
        <Channel name="width" type="float">
          <Key time="0" value="79" interpolation="linear"/>
          <Key time="15" value="80" interpolation="linear"/>
          <Key time="30" value="81" interpolation="linear"/>
          <Key time="45" value="80" interpolation="linear"/>
          <Key time="60" value="79"/>
        </Channel>
      </Object>
    </Animation>
  </Animations>
</pagx>)PAGX";
}

const char* WrapK07AnimatedXml() {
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
  <Animations>
    <Animation id="resize" duration="60" frameRate="30" loop="once">
      <Object target="A">
        <Channel name="width" type="float">
          <Key time="0" value="80" interpolation="linear"/>
          <Key time="30" value="240" interpolation="linear"/>
          <Key time="60" value="80"/>
        </Channel>
      </Object>
    </Animation>
  </Animations>
</pagx>)PAGX";
}

struct WrapPixelDiff {
  int diffPixels = 0;
  int maxChannelDiff = 0;
  int minX = -1;
  int minY = -1;
  int maxX = -1;
  int maxY = -1;
};

WrapPixelDiff MeasureWrapDiff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b,
                              int width, int height) {
  WrapPixelDiff diff = {};
  if (a.size() != b.size() || a.size() != static_cast<size_t>(width) * height * 4) {
    diff.diffPixels = -1;
    diff.maxChannelDiff = -1;
    return diff;
  }
  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++) {
      size_t idx = (static_cast<size_t>(y) * width + x) * 4;
      int pixelDelta = 0;
      for (int c = 0; c < 4; c++) {
        int delta = std::abs(static_cast<int>(a[idx + c]) - static_cast<int>(b[idx + c]));
        pixelDelta = std::max(pixelDelta, delta);
      }
      if (pixelDelta > 0) {
        diff.diffPixels++;
        if (diff.minX < 0 || x < diff.minX) diff.minX = x;
        if (diff.maxX < 0 || x > diff.maxX) diff.maxX = x;
        if (diff.minY < 0 || y < diff.minY) diff.minY = y;
        if (diff.maxY < 0 || y > diff.maxY) diff.maxY = y;
      }
      diff.maxChannelDiff = std::max(diff.maxChannelDiff, pixelDelta);
    }
  }
  return diff;
}

std::string WrapDiffMessage(const WrapPixelDiff& d) {
  return "diffPixels=" + std::to_string(d.diffPixels) +
         " maxChannelDiff=" + std::to_string(d.maxChannelDiff) + " bbox=(" +
         std::to_string(d.minX) + "," + std::to_string(d.minY) + ")-(" + std::to_string(d.maxX) +
         "," + std::to_string(d.maxY) + ")";
}

enum class WrapRowShape { ABC, AB_C, A_BC };

struct WrapExpectedFrame {
  WrapRowShape shape = WrapRowShape::ABC;
  int aRectWidth = 0;
  int bX = 0;
  int bY = 0;
  int cX = 0;
  int cY = 0;
  int cardHeight = 0;
  double aWidth = 0;
};

WrapExpectedFrame ComputeWrapExpected(bool k07, int frame) {
  WrapExpectedFrame e = {};
  int64_t timeUs = WrapTimeUs(frame);
  double framePos = static_cast<double>(timeUs) * 30.0 / 1.0e6;
  const std::vector<WrapKeyPoint> k6Keys = {{0, 79}, {15, 80}, {30, 81}, {45, 80}, {60, 79}};
  const std::vector<WrapKeyPoint> k7Keys = {{0, 80}, {30, 240}, {60, 80}};
  double aWidth = k07 ? WrapLinearEval(k7Keys, framePos) : WrapLinearEval(k6Keys, framePos);
  e.aWidth = aWidth;
  if (!k07) {
    e.shape = (frame <= 15 || frame >= 45) ? WrapRowShape::ABC : WrapRowShape::AB_C;
  } else {
    if (frame <= 3 || frame >= 57) {
      e.shape = WrapRowShape::ABC;
    } else if ((frame >= 4 && frame <= 15) || (frame >= 45 && frame <= 56)) {
      e.shape = WrapRowShape::AB_C;
    } else {
      e.shape = WrapRowShape::A_BC;
    }
  }
  e.aRectWidth = static_cast<int>(std::ceil(aWidth));
  e.bX = static_cast<int>(std::round(16.0 + aWidth + 12.0));
  e.bY = 16;
  e.cX = static_cast<int>(std::round(16.0 + aWidth + 12.0 + 96.0 + 12.0));
  e.cY = 16;
  if (e.shape == WrapRowShape::AB_C) {
    e.cX = 16;
    e.cY = 82;
  } else if (e.shape == WrapRowShape::A_BC) {
    e.bX = 16;
    e.bY = 82;
    e.cX = 124;
    e.cY = 82;
  }
  e.cardHeight = e.shape == WrapRowShape::ABC ? 84 : 150;
  return e;
}

std::vector<uint8_t> RenderDocPixels(const std::shared_ptr<pagx::PAGXDocument>& doc,
                                     const std::shared_ptr<pagx::PAGSurface>& surface, int width,
                                     int height) {
  if (doc == nullptr || surface == nullptr) {
    return {};
  }
  auto scene = pagx::PAGScene::Make(doc);
  if (scene == nullptr || !scene->draw(surface)) {
    return {};
  }
  std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4, 0);
  if (!surface->readPixels(pixels.data(), width * 4)) {
    return {};
  }
  return pixels;
}

std::string BuildWrapFixedReferenceXml(int cardWidth, const WrapExpectedFrame& e) {
  std::string xml = "<pagx width=\"320\" height=\"180\"><Layer left=\"0\" top=\"0\" width=\"" +
                    std::to_string(cardWidth) + "\" height=\"" + std::to_string(e.cardHeight) +
                    "\"><Rectangle width=\"100%\" height=\"100%\"/><Fill color=\"#FFFFFF\"/>" +
                    "<Layer left=\"0\" top=\"0\" width=\"" + std::to_string(cardWidth) +
                    "\" height=\"" + std::to_string(e.cardHeight) + "\">" +
                    "<Layer left=\"16\" top=\"16\" width=\"" + std::to_string(e.aRectWidth) +
                    "\" height=\"52\"><Rectangle width=\"100%\" height=\"100%\" "
                    "roundness=\"12\"/><Fill color=\"#FC593E\"/></Layer>" +
                    "<Layer left=\"" + std::to_string(e.bX) + "\" top=\"" + std::to_string(e.bY) +
                    "\" width=\"96\" height=\"52\"><Rectangle width=\"100%\" "
                    "height=\"100%\"/><Fill color=\"#2758EB\"/></Layer>" +
                    "<Layer left=\"" + std::to_string(e.cX) + "\" top=\"" + std::to_string(e.cY) +
                    "\" width=\"52\" height=\"52\"><Rectangle width=\"100%\" "
                    "height=\"100%\"/><Fill color=\"#08A58C\"/></Layer>" +
                    "</Layer></Layer></pagx>";
  return xml;
}

std::vector<uint8_t> RenderWrapFixedReference(int cardWidth, const WrapExpectedFrame& e,
                                              const std::shared_ptr<pagx::PAGSurface>& surface) {
  auto refDoc = pagx::PAGXImporter::FromXML(BuildWrapFixedReferenceXml(cardWidth, e));
  if (refDoc == nullptr) {
    return {};
  }
  refDoc->applyLayout();
  return RenderDocPixels(refDoc, surface, 320, 180);
}

std::vector<uint8_t> RenderStaticWithLayerSize(const std::string& xml, const std::string& id,
                                               float width, float height,
                                               const std::shared_ptr<pagx::PAGSurface>& surface) {
  auto doc = pagx::PAGXImporter::FromXML(xml);
  if (doc == nullptr) {
    return {};
  }
  auto* node = doc->findNode(id);
  if (node == nullptr) {
    return {};
  }
  auto* layer = static_cast<pagx::Layer*>(node);
  if (!std::isnan(width)) {
    layer->width = width;
    layer->percentWidth = NAN;
  }
  if (!std::isnan(height)) {
    layer->height = height;
    layer->percentHeight = NAN;
  }
  doc->applyLayout();
  return RenderDocPixels(doc, surface, static_cast<int>(doc->width), static_cast<int>(doc->height));
}

std::vector<uint8_t> DrawSceneAt(const std::shared_ptr<pagx::PAGScene>& scene,
                                 const std::shared_ptr<pagx::PAGAnimation>& timeline,
                                 int64_t timeUs, const std::shared_ptr<pagx::PAGSurface>& surface,
                                 int width, int height) {
  if (timeline != nullptr) {
    timeline->setCurrentTime(timeUs);
    timeline->apply();
  }
  if (scene == nullptr || surface == nullptr || !scene->draw(surface)) {
    return {};
  }
  std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4, 0);
  if (!surface->readPixels(pixels.data(), width * 4)) {
    return {};
  }
  return pixels;
}

struct WrapSceneHandles {
  std::shared_ptr<pagx::PAGXDocument> doc;
  std::shared_ptr<pagx::PAGScene> scene;
  std::shared_ptr<pagx::PAGAnimation> timeline;
  std::shared_ptr<pagx::PAGSurface> surface;
  const pagx::Layer* a = nullptr;
  const pagx::Layer* b = nullptr;
  const pagx::Layer* c = nullptr;
  const pagx::Layer* flow = nullptr;
  const pagx::Layer* card = nullptr;
  const pagx::Rectangle* bg = nullptr;
};

WrapSceneHandles MakeWrapSceneHandles(const std::string& xml) {
  WrapSceneHandles h;
  h.doc = pagx::PAGXImporter::FromXML(xml);
  if (h.doc == nullptr) {
    return h;
  }
  EXPECT_TRUE(h.doc->errors.empty());
  h.doc->applyLayout();
  h.a = static_cast<const pagx::Layer*>(h.doc->findNode("A"));
  h.b = static_cast<const pagx::Layer*>(h.doc->findNode("B"));
  h.c = static_cast<const pagx::Layer*>(h.doc->findNode("C"));
  h.flow = static_cast<const pagx::Layer*>(h.doc->findNode("flow"));
  h.card = static_cast<const pagx::Layer*>(h.doc->findNode("card"));
  h.bg = static_cast<const pagx::Rectangle*>(h.doc->findNode("background"));
  h.scene = pagx::PAGScene::Make(h.doc);
  if (h.scene != nullptr) {
    h.timeline = std::static_pointer_cast<pagx::PAGAnimation>(h.scene->getDefaultTimeline());
  }
  h.surface = pagx::PAGSurface::MakeOffscreen(static_cast<int>(h.doc->width),
                                              static_cast<int>(h.doc->height));
  return h;
}

void VerifyWrapKSampleScene(bool k07, int frame, const WrapSceneHandles& h,
                            const std::string& staticXml,
                            const std::shared_ptr<pagx::PAGSurface>& refSurface) {
  auto expected = ComputeWrapExpected(k07, frame);
  auto pixels = DrawSceneAt(h.scene, h.timeline, WrapTimeUs(frame), h.surface, 320, 180);
  ASSERT_EQ(pixels.size(), 320u * 180u * 4u) << "frame=" << frame;
  ASSERT_GT(CountNonZero(pixels), size_t(1000)) << "blank frame=" << frame;

  auto* binding = h.scene->mutableBinding();
  auto tgfxFlow = binding->get<tgfx::Layer>(h.flow);
  auto tgfxA = binding->get<tgfx::Layer>(h.a);
  auto tgfxB = binding->get<tgfx::Layer>(h.b);
  auto tgfxC = binding->get<tgfx::Layer>(h.c);
  auto tgfxBg = binding->get<tgfx::Rectangle>(h.bg);
  ASSERT_TRUE(tgfxFlow != nullptr && tgfxA != nullptr && tgfxB != nullptr && tgfxC != nullptr &&
              tgfxBg != nullptr);
  EXPECT_FLOAT_EQ(tgfxA->getRelativeMatrix(tgfxFlow.get()).getTranslateX(), 16.0f) << "f=" << frame;
  EXPECT_FLOAT_EQ(tgfxA->getRelativeMatrix(tgfxFlow.get()).getTranslateY(), 16.0f) << "f=" << frame;
  EXPECT_FLOAT_EQ(tgfxB->getRelativeMatrix(tgfxFlow.get()).getTranslateX(),
                  static_cast<float>(expected.bX))
      << "f=" << frame;
  EXPECT_FLOAT_EQ(tgfxB->getRelativeMatrix(tgfxFlow.get()).getTranslateY(),
                  static_cast<float>(expected.bY))
      << "f=" << frame;
  EXPECT_FLOAT_EQ(tgfxC->getRelativeMatrix(tgfxFlow.get()).getTranslateX(),
                  static_cast<float>(expected.cX))
      << "f=" << frame;
  EXPECT_FLOAT_EQ(tgfxC->getRelativeMatrix(tgfxFlow.get()).getTranslateY(),
                  static_cast<float>(expected.cY))
      << "f=" << frame;
  EXPECT_FLOAT_EQ(tgfxBg->size().height, static_cast<float>(expected.cardHeight)) << "f=" << frame;
  EXPECT_FLOAT_EQ(tgfxBg->size().width, k07 ? 300.0f : 284.0f) << "f=" << frame;

  auto* runtime = h.scene->rootComposition()->layoutRuntime.get();
  ASSERT_TRUE(runtime != nullptr);
  float effectiveWidth = h.a->width;
  auto it = runtime->inputs.find(h.a);
  if (it != runtime->inputs.end() && !std::isnan(it->second.width)) {
    effectiveWidth = it->second.width;
  }
  EXPECT_NEAR(effectiveWidth, expected.aWidth, 0.01) << "f=" << frame;

  auto staticPixels = RenderStaticWithLayerSize(staticXml, "A", effectiveWidth, NAN, refSurface);
  ASSERT_EQ(staticPixels.size(), pixels.size()) << "static render failed f=" << frame;
  auto staticDiff = MeasureWrapDiff(pixels, staticPixels, 320, 180);
  EXPECT_TRUE(staticDiff.diffPixels == 0 && staticDiff.maxChannelDiff == 0)
      << "runtime vs static f=" << frame << " " << WrapDiffMessage(staticDiff);

  auto refPixels = RenderWrapFixedReference(k07 ? 300 : 284, expected, refSurface);
  ASSERT_EQ(refPixels.size(), pixels.size());
  auto refDiff = MeasureWrapDiff(pixels, refPixels, 320, 180);
  EXPECT_TRUE(refDiff.diffPixels == 0 && refDiff.maxChannelDiff == 0)
      << "runtime vs independent ref f=" << frame << " " << WrapDiffMessage(refDiff);
}

std::string ReplaceWrapOnce(const std::string& text, const std::string& needle,
                            const std::string& replacement) {
  auto pos = text.find(needle);
  if (pos == std::string::npos) {
    return text;
  }
  return text.substr(0, pos) + replacement + text.substr(pos + needle.size());
}

}  // namespace

PAGX_TEST(PAGXAnimatedLayoutTest, WrapK06AllFramesAndNavigation) {
  const std::string fixture = WrapK06AnimatedXml();
  const std::string staticXml = WrapWithoutAnimations(fixture);
  auto h = MakeWrapSceneHandles(fixture);
  ASSERT_TRUE(h.scene != nullptr && h.timeline != nullptr);
  ASSERT_TRUE(h.a != nullptr && h.b != nullptr && h.c != nullptr && h.flow != nullptr);
  auto refSurface = pagx::PAGSurface::MakeOffscreen(320, 180);
  ASSERT_TRUE(refSurface != nullptr);

  std::vector<int> frames;
  for (int f = 0; f <= 60; f++) frames.push_back(f);
  for (int f = 60; f >= 0; f--) frames.push_back(f);
  const int jumps[] = {16, 15, 44, 45, 30, 16, 45, 15, 60, 0, 30, 15};
  for (int f : jumps) frames.push_back(f);

  for (int f : frames) {
    VerifyWrapKSampleScene(false, f, h, staticXml, refSurface);
    // Source document author fields, tree order and static layout results are never mutated.
    EXPECT_FLOAT_EQ(h.a->width, 79.0f);
    EXPECT_FLOAT_EQ(h.flow->layoutHeight, 84.0f);
    ASSERT_EQ(h.flow->children.size(), 3u);
    EXPECT_EQ(h.flow->children[0]->id, "A");
    EXPECT_EQ(h.flow->children[1]->id, "B");
    EXPECT_EQ(h.flow->children[2]->id, "C");
  }

  auto* runtime = h.scene->rootComposition()->layoutRuntime.get();
  ASSERT_TRUE(runtime != nullptr);
  DrawSceneAt(h.scene, h.timeline, WrapTimeUs(30), h.surface, 320, 180);
  int solved = runtime->solveCount;
  DrawSceneAt(h.scene, h.timeline, WrapTimeUs(30), h.surface, 320, 180);
  EXPECT_EQ(runtime->solveCount, solved);
  DrawSceneAt(h.scene, h.timeline, WrapTimeUs(31), h.surface, 320, 180);
  EXPECT_EQ(runtime->solveCount, solved + 1);
}

PAGX_TEST(PAGXAnimatedLayoutTest, WrapK07AllFramesAndNavigation) {
  const std::string fixture = WrapK07AnimatedXml();
  const std::string staticXml = WrapWithoutAnimations(fixture);
  auto h = MakeWrapSceneHandles(fixture);
  ASSERT_TRUE(h.scene != nullptr && h.timeline != nullptr);
  ASSERT_TRUE(h.a != nullptr && h.flow != nullptr);
  auto refSurface = pagx::PAGSurface::MakeOffscreen(320, 180);
  ASSERT_TRUE(refSurface != nullptr);

  std::vector<int> frames;
  for (int f = 0; f <= 60; f++) frames.push_back(f);
  for (int f = 60; f >= 0; f--) frames.push_back(f);
  const int jumps[] = {15, 16, 44, 45, 3, 4, 56, 57, 0, 30, 60, 15, 45, 16, 3};
  for (int f : jumps) frames.push_back(f);

  for (int f : frames) {
    VerifyWrapKSampleScene(true, f, h, staticXml, refSurface);
    EXPECT_FLOAT_EQ(h.a->width, 80.0f);
    EXPECT_FLOAT_EQ(h.flow->layoutHeight, 84.0f);
  }

  auto* runtime = h.scene->rootComposition()->layoutRuntime.get();
  ASSERT_TRUE(runtime != nullptr);
  DrawSceneAt(h.scene, h.timeline, WrapTimeUs(16), h.surface, 320, 180);
  int solved = runtime->solveCount;
  DrawSceneAt(h.scene, h.timeline, WrapTimeUs(16), h.surface, 320, 180);
  EXPECT_EQ(runtime->solveCount, solved);
}

namespace {

void VerifyWrapLiteralFrame(bool k07, int frame, int bX, int bY, int cX, int cY, float cardH) {
  const std::string fixture = k07 ? WrapK07AnimatedXml() : WrapK06AnimatedXml();
  const std::string staticXml = WrapWithoutAnimations(fixture);
  auto h = MakeWrapSceneHandles(fixture);
  ASSERT_TRUE(h.scene != nullptr && h.timeline != nullptr);
  auto refSurface = pagx::PAGSurface::MakeOffscreen(320, 180);
  ASSERT_TRUE(refSurface != nullptr);

  auto pixels = DrawSceneAt(h.scene, h.timeline, WrapTimeUs(frame), h.surface, 320, 180);
  ASSERT_EQ(pixels.size(), 320u * 180u * 4u);
  auto* binding = h.scene->mutableBinding();
  auto tgfxFlow = binding->get<tgfx::Layer>(h.flow);
  auto tgfxB = binding->get<tgfx::Layer>(h.b);
  auto tgfxC = binding->get<tgfx::Layer>(h.c);
  auto tgfxBg = binding->get<tgfx::Rectangle>(h.bg);
  ASSERT_TRUE(tgfxFlow != nullptr && tgfxB != nullptr && tgfxC != nullptr && tgfxBg != nullptr);

  EXPECT_FLOAT_EQ(tgfxB->getRelativeMatrix(tgfxFlow.get()).getTranslateX(), static_cast<float>(bX))
      << "f=" << frame;
  EXPECT_FLOAT_EQ(tgfxB->getRelativeMatrix(tgfxFlow.get()).getTranslateY(), static_cast<float>(bY))
      << "f=" << frame;
  EXPECT_FLOAT_EQ(tgfxC->getRelativeMatrix(tgfxFlow.get()).getTranslateX(), static_cast<float>(cX))
      << "f=" << frame;
  EXPECT_FLOAT_EQ(tgfxC->getRelativeMatrix(tgfxFlow.get()).getTranslateY(), static_cast<float>(cY))
      << "f=" << frame;
  EXPECT_FLOAT_EQ(tgfxBg->size().height, cardH) << "f=" << frame;

  WrapExpectedFrame e = ComputeWrapExpected(k07, frame);
  e.bX = bX;
  e.bY = bY;
  e.cX = cX;
  e.cY = cY;
  e.cardHeight = static_cast<int>(cardH);
  auto refPixels = RenderWrapFixedReference(k07 ? 300 : 284, e, refSurface);
  auto refDiff = MeasureWrapDiff(pixels, refPixels, 320, 180);
  EXPECT_TRUE(refDiff.diffPixels == 0 && refDiff.maxChannelDiff == 0)
      << "literal ref f=" << frame << " " << WrapDiffMessage(refDiff);

  float effW = static_cast<float>(e.aWidth);
  auto* runtime = h.scene->rootComposition()->layoutRuntime.get();
  auto it = runtime->inputs.find(h.a);
  if (it != runtime->inputs.end() && !std::isnan(it->second.width)) {
    effW = it->second.width;
  }
  auto staticPixels = RenderStaticWithLayerSize(staticXml, "A", effW, NAN, refSurface);
  auto staticDiff = MeasureWrapDiff(pixels, staticPixels, 320, 180);
  EXPECT_TRUE(staticDiff.diffPixels == 0 && staticDiff.maxChannelDiff == 0)
      << "literal static f=" << frame << " " << WrapDiffMessage(staticDiff);
}

}  // namespace

PAGX_TEST(PAGXAnimatedLayoutTest, WrapLiteralIntegerFrameTable) {
  struct LiteralFrame {
    int frame;
    int bX;
    int bY;
    int cX;
    int cY;
    float cardH;
  };
  const LiteralFrame k6Table[] = {
      {0, 107, 16, 215, 16, 84},  {15, 108, 16, 216, 16, 84}, {16, 108, 16, 16, 82, 150},
      {30, 109, 16, 16, 82, 150}, {44, 108, 16, 16, 82, 150}, {45, 108, 16, 216, 16, 84},
      {60, 107, 16, 215, 16, 84},
  };
  const LiteralFrame k7Table[] = {
      {0, 108, 16, 216, 16, 84},  {3, 124, 16, 232, 16, 84},  {4, 129, 16, 16, 82, 150},
      {15, 188, 16, 16, 82, 150}, {16, 16, 82, 124, 82, 150}, {30, 16, 82, 124, 82, 150},
      {44, 16, 82, 124, 82, 150}, {45, 188, 16, 16, 82, 150}, {56, 129, 16, 16, 82, 150},
      {57, 124, 16, 232, 16, 84}, {60, 108, 16, 216, 16, 84},
  };

  for (size_t i = 0; i < sizeof(k6Table) / sizeof(k6Table[0]); i++) {
    VerifyWrapLiteralFrame(false, k6Table[i].frame, k6Table[i].bX, k6Table[i].bY, k6Table[i].cX,
                           k6Table[i].cY, k6Table[i].cardH);
  }
  for (size_t i = 0; i < sizeof(k7Table) / sizeof(k7Table[0]); i++) {
    VerifyWrapLiteralFrame(true, k7Table[i].frame, k7Table[i].bX, k7Table[i].bY, k7Table[i].cX,
                           k7Table[i].cY, k7Table[i].cardH);
  }
}

PAGX_TEST(PAGXAnimatedLayoutTest, WrapSameHeightMemberSwapAndLoopRepeat) {
  const char* xml = R"PAGX(<pagx width="320" height="180">
  <Layer id="card" width="300">
    <Rectangle id="background" width="100%" height="100%"/><Fill color="#FFFFFF"/>
    <Layer id="flow" left="0" right="0" top="0" bottom="0" layout="horizontal" wrap="true" gap="12" lineGap="14" padding="16" alignment="center">
      <Layer id="A" width="160" height="52"><Rectangle width="100%" height="100%" roundness="12"/><Fill color="#FC593E"/></Layer>
      <Layer id="B" width="96" height="52"><Rectangle width="100%" height="100%"/><Fill color="#2758EB"/></Layer>
      <Layer id="C" width="52" height="52"><Rectangle width="100%" height="100%"/><Fill color="#08A58C"/></Layer>
    </Layer>
  </Layer>
  <Animations><Animation id="resize" duration="30" frameRate="30" loop="loop">
    <Object target="A"><Channel name="width" type="float">
      <Key time="0" value="160" interpolation="linear"/><Key time="15" value="161" interpolation="linear"/><Key time="30" value="160" interpolation="linear"/>
    </Channel></Object>
  </Animation></Animations>
</pagx>)PAGX";
  std::string fixture(xml);
  auto h = MakeWrapSceneHandles(fixture);
  ASSERT_TRUE(h.scene != nullptr && h.timeline != nullptr);
  auto refSurface = pagx::PAGSurface::MakeOffscreen(320, 180);
  ASSERT_TRUE(refSurface != nullptr);
  std::string staticXml = WrapWithoutAnimations(fixture);

  struct Sample {
    int64_t timeUs;
    int aWidth;
    int bX;
    int bY;
    int cX;
    int cY;
  };
  const int64_t f15Us = WrapTimeUs(15);
  const Sample samples[] = {
      {0, 160, 188, 16, 16, 82},
      {f15Us, 161, 16, 82, 124, 82},
      {f15Us, 161, 16, 82, 124, 82},
      {1000000, 160, 188, 16, 16, 82},
      {1000000 + f15Us, 161, 16, 82, 124, 82},
      {f15Us, 161, 16, 82, 124, 82},
      {0, 160, 188, 16, 16, 82},
  };
  for (const auto& s : samples) {
    auto pixels = DrawSceneAt(h.scene, h.timeline, s.timeUs, h.surface, 320, 180);
    ASSERT_EQ(pixels.size(), 320u * 180u * 4u);
    auto* binding = h.scene->mutableBinding();
    auto tgfxFlow = binding->get<tgfx::Layer>(h.flow);
    auto tgfxBg = binding->get<tgfx::Rectangle>(h.bg);
    ASSERT_TRUE(tgfxFlow != nullptr && tgfxBg != nullptr);
    EXPECT_FLOAT_EQ(
        binding->get<tgfx::Layer>(h.b)->getRelativeMatrix(tgfxFlow.get()).getTranslateX(),
        static_cast<float>(s.bX));
    EXPECT_FLOAT_EQ(
        binding->get<tgfx::Layer>(h.b)->getRelativeMatrix(tgfxFlow.get()).getTranslateY(),
        static_cast<float>(s.bY));
    EXPECT_FLOAT_EQ(
        binding->get<tgfx::Layer>(h.c)->getRelativeMatrix(tgfxFlow.get()).getTranslateX(),
        static_cast<float>(s.cX));
    EXPECT_FLOAT_EQ(
        binding->get<tgfx::Layer>(h.c)->getRelativeMatrix(tgfxFlow.get()).getTranslateY(),
        static_cast<float>(s.cY));
    // Parent height stays 150 and row count stays 2 across A=160 -> 161, yet B/C must move.
    EXPECT_FLOAT_EQ(tgfxBg->size().height, 150.0f);

    WrapExpectedFrame e = ComputeWrapExpected(true, 0);
    e.aWidth = s.aWidth;
    e.aRectWidth = s.aWidth;
    e.bX = s.bX;
    e.bY = s.bY;
    e.cX = s.cX;
    e.cY = s.cY;
    e.cardHeight = 150;
    auto refPixels = RenderWrapFixedReference(300, e, refSurface);
    auto refDiff = MeasureWrapDiff(pixels, refPixels, 320, 180);
    EXPECT_TRUE(refDiff.diffPixels == 0 && refDiff.maxChannelDiff == 0)
        << "t=" << s.timeUs << " " << WrapDiffMessage(refDiff);

    auto staticPixels =
        RenderStaticWithLayerSize(staticXml, "A", static_cast<float>(s.aWidth), NAN, refSurface);
    auto staticDiff = MeasureWrapDiff(pixels, staticPixels, 320, 180);
    EXPECT_TRUE(staticDiff.diffPixels == 0 && staticDiff.maxChannelDiff == 0)
        << "static t=" << s.timeUs << " " << WrapDiffMessage(staticDiff);
    EXPECT_FLOAT_EQ(h.a->width, 160.0f);
  }
}

PAGX_TEST(PAGXAnimatedLayoutTest, WrapTwoScenesIsolatedPlayback) {
  auto doc = pagx::PAGXImporter::FromXML(WrapK06AnimatedXml());
  ASSERT_TRUE(doc != nullptr);
  doc->applyLayout();
  auto scene1 = pagx::PAGScene::Make(doc);
  auto scene2 = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene1 != nullptr && scene2 != nullptr);
  auto t1 = std::static_pointer_cast<pagx::PAGAnimation>(scene1->getDefaultTimeline());
  auto t2 = std::static_pointer_cast<pagx::PAGAnimation>(scene2->getDefaultTimeline());
  ASSERT_TRUE(t1 != nullptr && t2 != nullptr);
  auto s1 = pagx::PAGSurface::MakeOffscreen(320, 180);
  auto s2 = pagx::PAGSurface::MakeOffscreen(320, 180);
  auto refSurface = pagx::PAGSurface::MakeOffscreen(320, 180);
  ASSERT_TRUE(s1 != nullptr && s2 != nullptr && refSurface != nullptr);

  auto* a = static_cast<pagx::Layer*>(doc->findNode("A"));
  auto* flow = static_cast<pagx::Layer*>(doc->findNode("flow"));
  ASSERT_TRUE(a != nullptr && flow != nullptr);
  const float sourceFlowStaticHeight = flow->layoutHeight;
  EXPECT_FLOAT_EQ(sourceFlowStaticHeight, 84.0f);

  const int f1s[] = {0, 15, 30, 16, 45, 44, 30, 15, 0, 30};
  const int f2s[] = {30, 45, 0, 44, 15, 16, 45, 30, 60, 16};
  for (int i = 0; i < 10; i++) {
    t1->setCurrentTime(WrapTimeUs(f1s[i]));
    t1->apply();
    t2->setCurrentTime(WrapTimeUs(f2s[i]));
    t2->apply();
    ASSERT_TRUE(scene1->draw(s1));
    ASSERT_TRUE(scene2->draw(s2));
    std::vector<uint8_t> p1(320 * 180 * 4, 0);
    std::vector<uint8_t> p2(320 * 180 * 4, 0);
    ASSERT_TRUE(s1->readPixels(p1.data(), 320 * 4));
    ASSERT_TRUE(s2->readPixels(p2.data(), 320 * 4));

    auto ref1 = RenderWrapFixedReference(284, ComputeWrapExpected(false, f1s[i]), refSurface);
    auto ref2 = RenderWrapFixedReference(284, ComputeWrapExpected(false, f2s[i]), refSurface);
    auto d1 = MeasureWrapDiff(p1, ref1, 320, 180);
    auto d2 = MeasureWrapDiff(p2, ref2, 320, 180);
    EXPECT_TRUE(d1.diffPixels == 0 && d1.maxChannelDiff == 0)
        << "instance1 i=" << i << " f=" << f1s[i] << " " << WrapDiffMessage(d1);
    EXPECT_TRUE(d2.diffPixels == 0 && d2.maxChannelDiff == 0)
        << "instance2 i=" << i << " f=" << f2s[i] << " " << WrapDiffMessage(d2);

    EXPECT_FLOAT_EQ(a->width, 79.0f);
    EXPECT_FLOAT_EQ(a->layoutBounds().width, 79.0f);
    EXPECT_FLOAT_EQ(flow->layoutHeight, sourceFlowStaticHeight);
  }
}

PAGX_TEST(PAGXAnimatedLayoutTest, WrapVerticalHeightDriverAndMirror) {
  const char* xml = R"PAGX(<pagx width="360" height="360">
  <Layer id="card" height="268">
    <Rectangle id="background" width="100%" height="100%"/><Fill color="#FFFFFF"/>
    <Layer id="flow" left="0" right="0" top="0" bottom="0" layout="vertical" wrap="true" gap="12" lineGap="14" padding="16" alignment="center">
      <Layer id="A" width="40" height="80"/>
      <Layer id="B" width="30" height="90"/>
      <Layer id="C" width="30" height="40"/>
    </Layer>
  </Layer>
  <Animations><Animation id="resize" duration="60" frameRate="30" loop="once">
    <Object target="A"><Channel name="height" type="float">
      <Key time="0" value="80" interpolation="linear"/><Key time="15" value="82" interpolation="linear"/>
      <Key time="30" value="90" interpolation="linear"/><Key time="60" value="80"/>
    </Channel></Object>
  </Animation></Animations>
</pagx>)PAGX";
  std::string fixture(xml);
  auto h = MakeWrapSceneHandles(fixture);
  ASSERT_TRUE(h.scene != nullptr && h.timeline != nullptr);
  h.surface = pagx::PAGSurface::MakeOffscreen(360, 360);
  auto refSurface = pagx::PAGSurface::MakeOffscreen(360, 360);
  ASSERT_TRUE(h.surface != nullptr && refSurface != nullptr);
  std::string staticXml = WrapWithoutAnimations(fixture);

  struct Sample {
    int frame;
    int aH;
    int bX;
    int bY;
    int cX;
    int cY;
    int bgW;
  };
  const Sample samples[] = {
      {0, 80, 21, 108, 21, 210, 72},  {15, 82, 21, 110, 21, 212, 72},
      {30, 90, 21, 118, 70, 16, 116}, {60, 80, 21, 108, 21, 210, 72},
      {30, 90, 21, 118, 70, 16, 116}, {0, 80, 21, 108, 21, 210, 72},
  };
  for (const auto& s : samples) {
    auto pixels = DrawSceneAt(h.scene, h.timeline, WrapTimeUs(s.frame), h.surface, 360, 360);
    ASSERT_EQ(pixels.size(), 360u * 360u * 4u);
    auto* binding = h.scene->mutableBinding();
    auto tgfxFlow = binding->get<tgfx::Layer>(h.flow);
    auto tgfxBg = binding->get<tgfx::Rectangle>(h.bg);
    ASSERT_TRUE(tgfxFlow != nullptr && tgfxBg != nullptr);
    EXPECT_FLOAT_EQ(
        binding->get<tgfx::Layer>(h.a)->getRelativeMatrix(tgfxFlow.get()).getTranslateX(), 16.0f);
    EXPECT_FLOAT_EQ(
        binding->get<tgfx::Layer>(h.a)->getRelativeMatrix(tgfxFlow.get()).getTranslateY(), 16.0f);
    EXPECT_FLOAT_EQ(
        binding->get<tgfx::Layer>(h.b)->getRelativeMatrix(tgfxFlow.get()).getTranslateX(),
        static_cast<float>(s.bX));
    EXPECT_FLOAT_EQ(
        binding->get<tgfx::Layer>(h.b)->getRelativeMatrix(tgfxFlow.get()).getTranslateY(),
        static_cast<float>(s.bY));
    EXPECT_FLOAT_EQ(
        binding->get<tgfx::Layer>(h.c)->getRelativeMatrix(tgfxFlow.get()).getTranslateX(),
        static_cast<float>(s.cX));
    EXPECT_FLOAT_EQ(
        binding->get<tgfx::Layer>(h.c)->getRelativeMatrix(tgfxFlow.get()).getTranslateY(),
        static_cast<float>(s.cY));
    EXPECT_FLOAT_EQ(tgfxBg->size().width, static_cast<float>(s.bgW));
    EXPECT_FLOAT_EQ(tgfxBg->size().height, 268.0f);

    auto staticPixels =
        RenderStaticWithLayerSize(staticXml, "A", NAN, static_cast<float>(s.aH), refSurface);
    ASSERT_EQ(staticPixels.size(), pixels.size());
    auto diff = MeasureWrapDiff(pixels, staticPixels, 360, 360);
    EXPECT_TRUE(diff.diffPixels == 0 && diff.maxChannelDiff == 0)
        << "vertical f=" << s.frame << " " << WrapDiffMessage(diff);
    EXPECT_FLOAT_EQ(h.a->height, 80.0f);
  }
}

PAGX_TEST(PAGXAnimatedLayoutTest, WrapContainerWidthDriverRelayout) {
  const char* xml = R"PAGX(<pagx width="360" height="240">
  <Layer id="card" width="320">
    <Rectangle id="background" width="100%" height="100%"/><Fill color="#FFFFFF"/>
    <Layer id="flow" left="0" top="0" width="292" layout="horizontal" wrap="true" gap="12" lineGap="14" padding="16" alignment="center">
      <Layer id="A" width="81" height="52"><Rectangle width="100%" height="100%" roundness="12"/><Fill color="#FC593E"/></Layer>
      <Layer id="B" width="96" height="52"><Rectangle width="100%" height="100%"/><Fill color="#2758EB"/></Layer>
      <Layer id="C" width="52" height="52"><Rectangle width="100%" height="100%"/><Fill color="#08A58C"/></Layer>
    </Layer>
  </Layer>
  <Animations><Animation id="resize" duration="60" frameRate="30" loop="once">
    <Object target="flow"><Channel name="width" type="float">
      <Key time="0" value="292" interpolation="linear"/><Key time="30" value="200" interpolation="linear"/><Key time="60" value="292"/>
    </Channel></Object>
  </Animation></Animations>
</pagx>)PAGX";
  std::string fixture(xml);
  auto h = MakeWrapSceneHandles(fixture);
  ASSERT_TRUE(h.scene != nullptr && h.timeline != nullptr);
  h.surface = pagx::PAGSurface::MakeOffscreen(360, 240);
  auto refSurface = pagx::PAGSurface::MakeOffscreen(360, 240);
  ASSERT_TRUE(h.surface != nullptr && refSurface != nullptr);
  std::string staticXml = WrapWithoutAnimations(fixture);

  struct Sample {
    int frame;
    int flowW;
    int bX;
    int bY;
    int cX;
    int cY;
    int cardH;
  };
  const Sample samples[] = {
      {0, 292, 109, 16, 217, 16, 84},  {30, 200, 16, 82, 124, 82, 150},
      {15, 246, 109, 16, 16, 82, 150}, {45, 246, 109, 16, 16, 82, 150},
      {60, 292, 109, 16, 217, 16, 84}, {30, 200, 16, 82, 124, 82, 150},
      {0, 292, 109, 16, 217, 16, 84},
  };
  for (const auto& s : samples) {
    auto pixels = DrawSceneAt(h.scene, h.timeline, WrapTimeUs(s.frame), h.surface, 360, 240);
    ASSERT_EQ(pixels.size(), 360u * 240u * 4u);
    auto* binding = h.scene->mutableBinding();
    auto tgfxFlow = binding->get<tgfx::Layer>(h.flow);
    auto tgfxBg = binding->get<tgfx::Rectangle>(h.bg);
    ASSERT_TRUE(tgfxFlow != nullptr && tgfxBg != nullptr);
    EXPECT_FLOAT_EQ(
        binding->get<tgfx::Layer>(h.b)->getRelativeMatrix(tgfxFlow.get()).getTranslateX(),
        static_cast<float>(s.bX));
    EXPECT_FLOAT_EQ(
        binding->get<tgfx::Layer>(h.b)->getRelativeMatrix(tgfxFlow.get()).getTranslateY(),
        static_cast<float>(s.bY));
    EXPECT_FLOAT_EQ(
        binding->get<tgfx::Layer>(h.c)->getRelativeMatrix(tgfxFlow.get()).getTranslateX(),
        static_cast<float>(s.cX));
    EXPECT_FLOAT_EQ(
        binding->get<tgfx::Layer>(h.c)->getRelativeMatrix(tgfxFlow.get()).getTranslateY(),
        static_cast<float>(s.cY));
    EXPECT_FLOAT_EQ(tgfxBg->size().height, static_cast<float>(s.cardH));
    EXPECT_FLOAT_EQ(tgfxBg->size().width, 320.0f);

    auto staticPixels =
        RenderStaticWithLayerSize(staticXml, "flow", static_cast<float>(s.flowW), NAN, refSurface);
    ASSERT_EQ(staticPixels.size(), pixels.size());
    auto diff = MeasureWrapDiff(pixels, staticPixels, 360, 240);
    EXPECT_TRUE(diff.diffPixels == 0 && diff.maxChannelDiff == 0)
        << "flow.width f=" << s.frame << " " << WrapDiffMessage(diff);
    EXPECT_FLOAT_EQ(h.flow->width, 292.0f);
  }
}

PAGX_TEST(PAGXAnimatedLayoutTest, WrapClipAndTransformSiblingRelayout) {
  const int frames[] = {0, 15, 16, 30, 44, 45, 60, 45, 30, 15, 0};

  // Derived clip on the wrap container itself tracks 84 <-> 150 every frame.
  {
    std::string fixture = ReplaceWrapOnce(WrapK06AnimatedXml(), "wrap=\"true\"",
                                          "wrap=\"true\" clipToBounds=\"true\"");
    ASSERT_NE(fixture.find("clipToBounds=\"true\""), std::string::npos);
    std::string staticXml = WrapWithoutAnimations(fixture);
    auto h = MakeWrapSceneHandles(fixture);
    ASSERT_TRUE(h.scene != nullptr && h.timeline != nullptr);
    auto refSurface = pagx::PAGSurface::MakeOffscreen(320, 180);
    ASSERT_TRUE(refSurface != nullptr);
    for (int frame : frames) {
      auto expected = ComputeWrapExpected(false, frame);
      auto pixels = DrawSceneAt(h.scene, h.timeline, WrapTimeUs(frame), h.surface, 320, 180);
      ASSERT_EQ(pixels.size(), 320u * 180u * 4u);
      auto tgfxFlow = h.scene->mutableBinding()->get<tgfx::Layer>(h.flow);
      ASSERT_TRUE(tgfxFlow != nullptr);
      EXPECT_FLOAT_EQ(tgfxFlow->scrollRect().width(), 284.0f);
      EXPECT_FLOAT_EQ(tgfxFlow->scrollRect().height(), static_cast<float>(expected.cardHeight));

      float effW = static_cast<float>(expected.aWidth);
      auto* runtime = h.scene->rootComposition()->layoutRuntime.get();
      auto it = runtime->inputs.find(h.a);
      if (it != runtime->inputs.end() && !std::isnan(it->second.width)) effW = it->second.width;
      auto staticPixels = RenderStaticWithLayerSize(staticXml, "A", effW, NAN, refSurface);
      auto diff = MeasureWrapDiff(pixels, staticPixels, 320, 180);
      EXPECT_TRUE(diff.diffPixels == 0 && diff.maxChannelDiff == 0)
          << "clip f=" << frame << " " << WrapDiffMessage(diff);
    }
  }

  // Sibling B carries its own authored offset and rotation: layout slots ignore them.
  {
    std::string fixture =
        ReplaceWrapOnce(WrapK06AnimatedXml(), "<Layer id=\"B\" width=\"96\" height=\"52\">",
                        "<Layer id=\"B\" width=\"96\" height=\"52\" x=\"5\" rotation=\"10\">");
    ASSERT_NE(fixture.find("rotation=\"10\""), std::string::npos);
    std::string staticXml = WrapWithoutAnimations(fixture);
    auto h = MakeWrapSceneHandles(fixture);
    ASSERT_TRUE(h.scene != nullptr && h.timeline != nullptr);
    auto refSurface = pagx::PAGSurface::MakeOffscreen(320, 180);
    ASSERT_TRUE(refSurface != nullptr);
    for (int frame : frames) {
      auto expected = ComputeWrapExpected(false, frame);
      auto pixels = DrawSceneAt(h.scene, h.timeline, WrapTimeUs(frame), h.surface, 320, 180);
      ASSERT_EQ(pixels.size(), 320u * 180u * 4u);
      auto* binding = h.scene->mutableBinding();
      auto tgfxFlow = binding->get<tgfx::Layer>(h.flow);
      auto tgfxC = binding->get<tgfx::Layer>(h.c);
      ASSERT_TRUE(tgfxFlow != nullptr && tgfxC != nullptr);
      EXPECT_FLOAT_EQ(tgfxC->getRelativeMatrix(tgfxFlow.get()).getTranslateX(),
                      static_cast<float>(expected.cX));
      EXPECT_FLOAT_EQ(tgfxC->getRelativeMatrix(tgfxFlow.get()).getTranslateY(),
                      static_cast<float>(expected.cY));

      float effW = static_cast<float>(expected.aWidth);
      auto* runtime = h.scene->rootComposition()->layoutRuntime.get();
      auto it = runtime->inputs.find(h.a);
      if (it != runtime->inputs.end() && !std::isnan(it->second.width)) effW = it->second.width;
      auto staticPixels = RenderStaticWithLayerSize(staticXml, "A", effW, NAN, refSurface);
      auto diff = MeasureWrapDiff(pixels, staticPixels, 320, 180);
      EXPECT_TRUE(diff.diffPixels == 0 && diff.maxChannelDiff == 0)
          << "transform sibling f=" << frame << " " << WrapDiffMessage(diff);
    }
  }

  // A mask straddling the wrap container keeps applying cleanly across row count changes.
  {
    std::string fixture = ReplaceWrapOnce(
        WrapK06AnimatedXml(), "<Layer id=\"card\" width=\"284\">",
        "<Layer id=\"wrapMask\" visible=\"false\"><Rectangle left=\"10\" top=\"10\" width=\"220\" "
        "height=\"120\" roundness=\"16\"/><Fill color=\"#FFFFFF\"/></Layer><Layer id=\"card\" "
        "width=\"284\" mask=\"@wrapMask\">");
    ASSERT_NE(fixture.find("mask=\"@wrapMask\""), std::string::npos);
    std::string staticXml = WrapWithoutAnimations(fixture);
    auto h = MakeWrapSceneHandles(fixture);
    ASSERT_TRUE(h.scene != nullptr && h.timeline != nullptr);
    auto refSurface = pagx::PAGSurface::MakeOffscreen(320, 180);
    ASSERT_TRUE(refSurface != nullptr);
    for (int frame : frames) {
      auto expected = ComputeWrapExpected(false, frame);
      auto pixels = DrawSceneAt(h.scene, h.timeline, WrapTimeUs(frame), h.surface, 320, 180);
      ASSERT_EQ(pixels.size(), 320u * 180u * 4u);
      EXPECT_GT(CountNonZero(pixels), size_t(10000));

      float effW = static_cast<float>(expected.aWidth);
      auto* runtime = h.scene->rootComposition()->layoutRuntime.get();
      auto it = runtime->inputs.find(h.a);
      if (it != runtime->inputs.end() && !std::isnan(it->second.width)) effW = it->second.width;
      auto staticPixels = RenderStaticWithLayerSize(staticXml, "A", effW, NAN, refSurface);
      auto diff = MeasureWrapDiff(pixels, staticPixels, 320, 180);
      EXPECT_TRUE(diff.diffPixels == 0 && diff.maxChannelDiff == 0)
          << "mask f=" << frame << " " << WrapDiffMessage(diff);
    }
  }
}

PAGX_TEST(PAGXAnimatedLayoutTest, WrapTextBoxChildRelayoutMatchesStatic) {
  const char* xml = R"PAGX(<pagx width="320" height="180">
  <Layer id="card" width="284">
    <Rectangle id="background" width="100%" height="100%"/><Fill color="#FFFFFF"/>
    <Layer id="flow" left="0" right="0" top="0" bottom="0" layout="horizontal" wrap="true" gap="12" lineGap="14" padding="16" alignment="center">
      <Layer id="A" width="79" height="52"><Rectangle width="100%" height="100%" roundness="12"/><Fill color="#FC593E"/></Layer>
      <Layer id="B" width="96">
        <TextBox width="100%" wordWrap="true" lineHeight="18">
          <Text text="Wrap words inside box B with text" fontFamily="Arial" fontSize="14"/>
          <Fill color="#111111"/>
        </TextBox>
      </Layer>
      <Layer id="C" width="52" height="52"><Rectangle width="100%" height="100%"/><Fill color="#08A58C"/></Layer>
    </Layer>
  </Layer>
  <Animations><Animation id="resize" duration="60" frameRate="30" loop="once">
    <Object target="A"><Channel name="width" type="float">
      <Key time="0" value="79" interpolation="linear"/><Key time="15" value="80" interpolation="linear"/>
      <Key time="30" value="81" interpolation="linear"/><Key time="45" value="80" interpolation="linear"/>
      <Key time="60" value="79"/>
    </Channel></Object>
  </Animation></Animations>
</pagx>)PAGX";
  std::string fixture(xml);
  auto h = MakeWrapSceneHandles(fixture);
  ASSERT_TRUE(h.scene != nullptr && h.timeline != nullptr);
  auto refSurface = pagx::PAGSurface::MakeOffscreen(320, 180);
  ASSERT_TRUE(refSurface != nullptr);
  std::string staticXml = WrapWithoutAnimations(fixture);
  const float sourceFlowH = h.flow->layoutHeight;

  const int frames[] = {0, 15, 16, 30, 44, 45, 60, 44, 30, 16, 15, 0};
  for (int frame : frames) {
    auto expected = ComputeWrapExpected(false, frame);
    auto pixels = DrawSceneAt(h.scene, h.timeline, WrapTimeUs(frame), h.surface, 320, 180);
    ASSERT_EQ(pixels.size(), 320u * 180u * 4u);
    EXPECT_GT(CountNonZero(pixels), size_t(10000));

    auto* binding = h.scene->mutableBinding();
    auto tgfxFlow = binding->get<tgfx::Layer>(h.flow);
    auto tgfxC = binding->get<tgfx::Layer>(h.c);
    ASSERT_TRUE(tgfxFlow != nullptr && tgfxC != nullptr);

    float effW = static_cast<float>(expected.aWidth);
    auto* runtime = h.scene->rootComposition()->layoutRuntime.get();
    auto it = runtime->inputs.find(h.a);
    if (it != runtime->inputs.end() && !std::isnan(it->second.width)) effW = it->second.width;

    auto staticDoc = pagx::PAGXImporter::FromXML(staticXml);
    ASSERT_TRUE(staticDoc != nullptr);
    auto* staticA = static_cast<pagx::Layer*>(staticDoc->findNode("A"));
    auto* staticC = static_cast<pagx::Layer*>(staticDoc->findNode("C"));
    ASSERT_TRUE(staticA != nullptr && staticC != nullptr);
    staticA->width = effW;
    staticDoc->applyLayout();
    EXPECT_FLOAT_EQ(tgfxC->getRelativeMatrix(tgfxFlow.get()).getTranslateX(),
                    staticC->layoutBounds().x);
    EXPECT_FLOAT_EQ(tgfxC->getRelativeMatrix(tgfxFlow.get()).getTranslateY(),
                    staticC->layoutBounds().y);
    auto staticPixels = RenderDocPixels(staticDoc, refSurface, 320, 180);
    ASSERT_EQ(staticPixels.size(), pixels.size());
    auto diff = MeasureWrapDiff(pixels, staticPixels, 320, 180);
    EXPECT_TRUE(diff.diffPixels == 0 && diff.maxChannelDiff == 0)
        << "textbox f=" << frame << " " << WrapDiffMessage(diff);
    EXPECT_FLOAT_EQ(h.flow->layoutHeight, sourceFlowH);
    EXPECT_FLOAT_EQ(h.a->width, 79.0f);
  }
}

PAGX_TEST(PAGXAnimatedLayoutTest, WrapChannelsRejectedByRuntimeBinding) {
  std::string fixture = ReplaceWrapOnce(
      WrapK06AnimatedXml(), "    </Animation>",
      "      <Object target=\"flow\"><Channel name=\"lineGap\" type=\"float\"><Key time=\"0\" "
      "value=\"40\" interpolation=\"linear\"/><Key time=\"60\" value=\"80\"/></Channel><Channel "
      "name=\"wrap\" type=\"bool\"><Key time=\"0\" value=\"false\"/><Key time=\"60\" "
      "value=\"false\"/></Channel></Object>\n    </Animation>");
  ASSERT_NE(fixture.find("name=\"lineGap\""), std::string::npos);
  ASSERT_NE(fixture.find("name=\"wrap\""), std::string::npos);
  auto h = MakeWrapSceneHandles(fixture);
  ASSERT_TRUE(h.scene != nullptr && h.timeline != nullptr);
  auto refSurface = pagx::PAGSurface::MakeOffscreen(320, 180);
  ASSERT_TRUE(refSurface != nullptr);
  const std::string cleanStaticXml = WrapWithoutAnimations(WrapK06AnimatedXml());

  const int frames[] = {0, 30, 60, 30, 0};
  for (int frame : frames) {
    auto pixels = DrawSceneAt(h.scene, h.timeline, WrapTimeUs(frame), h.surface, 320, 180);
    ASSERT_EQ(pixels.size(), 320u * 180u * 4u);
    EXPECT_TRUE(h.flow->wrap);
    EXPECT_FLOAT_EQ(h.flow->lineGap, 14.0f);

    auto expected = ComputeWrapExpected(false, frame);
    auto* binding = h.scene->mutableBinding();
    auto tgfxFlow = binding->get<tgfx::Layer>(h.flow);
    auto tgfxC = binding->get<tgfx::Layer>(h.c);
    ASSERT_TRUE(tgfxFlow != nullptr && tgfxC != nullptr);
    EXPECT_FLOAT_EQ(tgfxC->getRelativeMatrix(tgfxFlow.get()).getTranslateX(),
                    static_cast<float>(expected.cX));
    EXPECT_FLOAT_EQ(tgfxC->getRelativeMatrix(tgfxFlow.get()).getTranslateY(),
                    static_cast<float>(expected.cY));

    float effW = static_cast<float>(expected.aWidth);
    auto* runtime = h.scene->rootComposition()->layoutRuntime.get();
    auto it = runtime->inputs.find(h.a);
    if (it != runtime->inputs.end() && !std::isnan(it->second.width)) effW = it->second.width;
    auto staticPixels = RenderStaticWithLayerSize(cleanStaticXml, "A", effW, NAN, refSurface);
    auto diff = MeasureWrapDiff(pixels, staticPixels, 320, 180);
    EXPECT_TRUE(diff.diffPixels == 0 && diff.maxChannelDiff == 0)
        << "unwritable channel f=" << frame << " " << WrapDiffMessage(diff);
  }

  auto* binding = h.scene->mutableBinding();
  EXPECT_FALSE(binding->apply(h.flow, "wrap", pagx::KeyValue(false), 1.0f));
  EXPECT_FALSE(binding->apply(h.flow, "lineGap", pagx::KeyValue(40.0f), 1.0f));
  EXPECT_FALSE(
      binding->apply(h.flow, "lineArrangement", pagx::KeyValue(std::string("spaceBetween")), 1.0f));
  pagx::KeyValue out;
  EXPECT_FALSE(binding->read(h.flow, "lineGap", &out));
  EXPECT_FALSE(binding->read(h.flow, "lineArrangement", &out));
  EXPECT_TRUE(h.flow->wrap);
  EXPECT_FLOAT_EQ(h.flow->lineGap, 14.0f);
}

namespace {

int CountWrapColorChannelPixels(const std::vector<uint8_t>& pixels, int channel) {
  int count = 0;
  for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
    bool match = pixels[i + channel] > 240;
    for (int c = 0; c < 3; c++) {
      if (c != channel && pixels[i + c] >= 20) {
        match = false;
      }
    }
    if (match) {
      count++;
    }
  }
  return count;
}

int CountWrapRedPixels(const std::vector<uint8_t>& pixels) {
  return CountWrapColorChannelPixels(pixels, 0);
}

struct WrapRefColorRect {
  int x;
  int y;
  int w;
  int h;
  const char* color;
};

std::string BuildWrapColorRectsXml(int canvasSize, const std::vector<WrapRefColorRect>& rects) {
  std::string xml = "<pagx width=\"" + std::to_string(canvasSize) + "\" height=\"" +
                    std::to_string(canvasSize) + "\">";
  for (const auto& r : rects) {
    xml += "<Layer left=\"" + std::to_string(r.x) + "\" top=\"" + std::to_string(r.y) +
           "\" width=\"" + std::to_string(r.w) + "\" height=\"" + std::to_string(r.h) +
           "\"><Rectangle width=\"100%\" height=\"100%\"/><Fill color=\"" + r.color +
           "\"/></Layer>";
  }
  return xml + "</pagx>";
}

class PlaybackWrapCountingLayer : public pagx::Layer {
 public:
  void setLayoutSize(pagx::LayoutContext* context, float targetWidth, float targetHeight) override {
    if (counter != nullptr) {
      *counter += 1;
    }
    pagx::Layer::setLayoutSize(context, targetWidth, targetHeight);
  }

  int* counter = nullptr;
};

}  // namespace

PAGX_TEST(PAGXAnimatedLayoutTest, WrapPerpendicularNestedHeightAndClip) {
  const std::string xml = R"(
    <pagx width="160" height="120">
      <Layer layout="horizontal" width="120" wrap="true" clipToBounds="true">
        <Layer layout="horizontal" width="100" wrap="true">
          <Layer id="flow" layout="vertical" width="80" wrap="true" alignment="start">
            <Layer id="A" width="30" height="40">
              <Rectangle width="100%" height="100%"/><Fill color="#FF0000"/>
            </Layer>
            <Layer id="B" width="30" height="40">
              <Rectangle width="100%" height="100%"/><Fill color="#00FF00"/>
            </Layer>
          </Layer>
        </Layer>
      </Layer>
      <Animations>
        <Animation id="resize" duration="60" frameRate="30" loop="once">
          <Object target="A"><Channel name="height" type="float">
            <Key time="0" value="40" interpolation="linear"/>
            <Key time="30" value="60" interpolation="linear"/>
            <Key time="60" value="40"/>
          </Channel></Object>
        </Animation>
      </Animations>
    </pagx>)";
  auto wrapped = MakeWrapSceneHandles(xml);
  auto control = MakeWrapSceneHandles(ReplaceWrapOnce(
      xml, R"(layout="vertical" width="80" wrap="true")", R"(layout="vertical" width="80")"));
  ASSERT_TRUE(wrapped.timeline && control.timeline);
  for (int f = 0; f <= 60; ++f) {
    auto actual =
        DrawSceneAt(wrapped.scene, wrapped.timeline, WrapTimeUs(f), wrapped.surface, 160, 120);
    auto ref =
        DrawSceneAt(control.scene, control.timeline, WrapTimeUs(f), control.surface, 160, 120);
    ASSERT_EQ(actual.size(), 160u * 120u * 4u);
    ASSERT_EQ(ref.size(), actual.size());
    EXPECT_EQ(MeasureWrapDiff(actual, ref, 160, 120).diffPixels, 0) << "frame " << f;
  }
}

PAGX_TEST(PAGXAnimatedLayoutTest, WrapWideExactFitAndRealOverflow) {
  auto h = MakeWrapSceneHandles(R"(
    <pagx width="3840" height="120">
      <Layer id="flow" layout="horizontal" width="3840" wrap="true" gap="12" lineGap="14">
        <Layer id="A" width="1271.8" height="52"/>
        <Layer width="1272.8" height="52"/>
        <Layer id="C" width="1270.4" height="52">
          <Rectangle width="100%" height="100%"/><Fill color="#00FF00"/>
        </Layer>
      </Layer>
      <Animations>
        <Animation id="resize" duration="60" frameRate="30" loop="once">
          <Object target="A"><Channel name="width" type="float">
            <Key time="0" value="1271.8" interpolation="linear"/>
            <Key time="30" value="1272.8" interpolation="linear"/>
            <Key time="60" value="1272.801"/>
          </Channel></Object>
        </Animation>
      </Animations>
    </pagx>)");
  ASSERT_TRUE(h.timeline && h.flow && h.c);
  auto* binding = h.scene->mutableBinding();
  auto flow = binding->get<tgfx::Layer>(h.flow);
  auto c = binding->get<tgfx::Layer>(h.c);
  ASSERT_TRUE(flow && c);
  for (int frame : {0, 30, 60, 30, 0}) {
    auto pixels = DrawSceneAt(h.scene, h.timeline, WrapTimeUs(frame), h.surface, 3840, 120);
    ASSERT_EQ(pixels.size(), 3840u * 120u * 4u);
    auto matrix = c->getRelativeMatrix(flow.get());
    EXPECT_FLOAT_EQ(matrix.getTranslateY(), frame == 60 ? 66 : 0) << frame;
    EXPECT_FLOAT_EQ(matrix.getTranslateX(), frame == 60 ? 0 : (frame == 30 ? 2570 : 2569)) << frame;
  }
}

PAGX_TEST(PAGXAnimatedLayoutTest, WrapLineArrangementTracksContainerHeight) {
  const std::string xml = R"(
    <pagx width="320" height="300">
      <Layer id="flow" layout="horizontal" wrap="true" lineArrangement="spaceBetween"
             width="284" height="220" padding="16" gap="12" lineGap="14" clipToBounds="true">
        <Rectangle width="100%" height="100%"/><Fill color="#EEEEEE"/>
        <Layer id="A" width="150" height="52">
          <Rectangle width="100%" height="100%"/><Fill color="#FF0000"/>
        </Layer>
        <Layer id="B" width="150" height="52">
          <Rectangle width="100%" height="100%"/><Fill color="#00FF00"/>
        </Layer>
      </Layer>
      <Animations>
        <Animation id="resize" duration="60" frameRate="30" loop="once">
          <Object target="flow">
            <Channel name="height" type="float">
              <Key time="0" value="220" interpolation="linear"/>
              <Key time="30" value="260" interpolation="linear"/>
              <Key time="60" value="220"/>
            </Channel>
          </Object>
        </Animation>
      </Animations>
    </pagx>)";
  auto h = MakeWrapSceneHandles(xml);
  // Each child occupies its own row, so a vertical stack provides an independent pixel reference.
  auto control = MakeWrapSceneHandles(
      ReplaceWrapOnce(xml, R"(layout="horizontal" wrap="true" lineArrangement="spaceBetween")",
                      R"(layout="vertical" arrangement="spaceBetween")"));
  ASSERT_TRUE(h.timeline && h.flow && h.b && control.timeline);
  auto binding = h.scene->mutableBinding();
  auto flow = binding->get<tgfx::Layer>(h.flow);
  auto b = binding->get<tgfx::Layer>(h.b);
  ASSERT_TRUE(flow && b);
  auto check = [&](int f) {
    auto actual = DrawSceneAt(h.scene, h.timeline, WrapTimeUs(f), h.surface, 320, 300);
    auto ref =
        DrawSceneAt(control.scene, control.timeline, WrapTimeUs(f), control.surface, 320, 300);
    ASSERT_EQ(actual.size(), 320u * 300u * 4u);
    ASSERT_EQ(ref.size(), actual.size());
    auto diff = MeasureWrapDiff(actual, ref, 320, 300);
    EXPECT_EQ(diff.diffPixels, 0) << "frame " << f << " " << WrapDiffMessage(diff);
    if (f % 30 == 0) {
      EXPECT_FLOAT_EQ(b->getRelativeMatrix(flow.get()).getTranslateY(), f == 30 ? 192 : 152);
    }
  };
  for (int f = 0; f <= 60; f++) {
    check(f);
  }
  for (int f : {30, 0, 60, 15, 0}) {
    check(f);
  }
  EXPECT_FLOAT_EQ(h.flow->height, 220);
  EXPECT_FLOAT_EQ(h.flow->lineGap, 14);
}

PAGX_TEST(PAGXAnimatedLayoutTest, WrapLineArrangementRecomputesWhenRowCountChanges) {
  auto h = MakeWrapSceneHandles(R"(
    <pagx width="260" height="240">
      <Layer id="flow" layout="horizontal" wrap="true" lineArrangement="spaceBetween"
             width="220" height="220" padding="10" gap="10">
        <Layer id="A" width="60" height="20"/>
        <Layer id="B" width="60" height="20"/>
        <Layer id="C" width="60" height="20">
          <Rectangle width="100%" height="100%"/><Fill color="#00FF00"/>
        </Layer>
      </Layer>
      <Animations>
        <Animation id="resize" duration="60" frameRate="30" loop="once">
          <Object target="flow">
            <Channel name="width" type="float">
              <Key time="0" value="220" interpolation="linear"/>
              <Key time="30" value="160" interpolation="linear"/>
              <Key time="60" value="100"/>
            </Channel>
          </Object>
        </Animation>
      </Animations>
    </pagx>)");
  ASSERT_TRUE(h.timeline && h.flow && h.b && h.c);
  auto* binding = h.scene->mutableBinding();
  auto flow = binding->get<tgfx::Layer>(h.flow);
  auto b = binding->get<tgfx::Layer>(h.b);
  auto c = binding->get<tgfx::Layer>(h.c);
  ASSERT_TRUE(flow && b && c);
  for (int frame : {0, 30, 60, 30, 0}) {
    auto pixels = DrawSceneAt(h.scene, h.timeline, WrapTimeUs(frame), h.surface, 260, 240);
    ASSERT_EQ(pixels.size(), 260u * 240u * 4u);
    EXPECT_FLOAT_EQ(b->getRelativeMatrix(flow.get()).getTranslateY(), frame == 60 ? 100 : 10);
    EXPECT_FLOAT_EQ(c->getRelativeMatrix(flow.get()).getTranslateY(), frame == 0 ? 10 : 190);
  }
}

PAGX_TEST(PAGXAnimatedLayoutTest, WrapPercentCrossHeightMotionMatchesUnwrapped) {
  const std::string percentXml = R"PAGX(
  <pagx width="240" height="240">
    <Layer id="wrap" layout="horizontal" wrap="true" width="200" height="100" alignment="start">
      <Layer id="A" width="60" height="50%">
        <Rectangle width="100%" height="100%"/><Fill color="#FF0000"/>
      </Layer>
    </Layer>
    <Animations>
      <Animation id="resize" duration="60" frameRate="30" loop="once">
        <Object target="wrap">
          <Channel name="height" type="float">
            <Key time="0" value="100" interpolation="linear"/>
            <Key time="30" value="200" interpolation="linear"/>
            <Key time="60" value="100"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)PAGX";
  auto onH = MakeWrapSceneHandles(percentXml);
  auto offH = MakeWrapSceneHandles(ReplaceWrapOnce(percentXml, "wrap=\"true\"", "wrap=\"false\""));
  ASSERT_TRUE(onH.scene != nullptr && onH.timeline != nullptr);
  ASSERT_TRUE(offH.scene != nullptr && offH.timeline != nullptr);
  onH.flow = static_cast<const pagx::Layer*>(onH.doc->findNode("wrap"));
  ASSERT_TRUE(onH.a != nullptr && onH.flow != nullptr);

  std::vector<int> frames;
  for (int f = 0; f <= 60; f++) frames.push_back(f);
  for (int f = 60; f >= 0; f--) frames.push_back(f);
  const int jumps[] = {30, 0, 60, 45, 15, 30, 0};
  for (int f : jumps) frames.push_back(f);

  for (int f : frames) {
    auto onPixels = DrawSceneAt(onH.scene, onH.timeline, WrapTimeUs(f), onH.surface, 240, 240);
    auto offPixels = DrawSceneAt(offH.scene, offH.timeline, WrapTimeUs(f), offH.surface, 240, 240);
    ASSERT_EQ(onPixels.size(), 240u * 240u * 4u) << "f=" << f;
    ASSERT_EQ(offPixels.size(), onPixels.size()) << "f=" << f;
    auto diff = MeasureWrapDiff(onPixels, offPixels, 240, 240);
    EXPECT_TRUE(diff.diffPixels == 0 && diff.maxChannelDiff == 0)
        << "percent-motion wrap vs nowrap f=" << f << " " << WrapDiffMessage(diff);
  }

  auto refSurface = pagx::PAGSurface::MakeOffscreen(240, 240);
  ASSERT_TRUE(refSurface != nullptr);
  const WrapKeyPoint heightKeys[] = {{0, 100}, {30, 200}, {60, 100}};
  const std::vector<WrapKeyPoint> keys(heightKeys, heightKeys + 3);
  const int sampleFrames[] = {0, 15, 30, 45, 60};
  for (int f : sampleFrames) {
    double framePos = static_cast<double>(WrapTimeUs(f)) * 30.0 / 1.0e6;
    double expectedHeight = WrapLinearEval(keys, framePos);
    auto pixels = DrawSceneAt(onH.scene, onH.timeline, WrapTimeUs(f), onH.surface, 240, 240);
    ASSERT_EQ(pixels.size(), 240u * 240u * 4u);
    EXPECT_EQ(CountWrapRedPixels(pixels), static_cast<int>(60.0 * (expectedHeight * 0.5)))
        << "f=" << f;

    std::string refXml =
        "<pagx width=\"240\" height=\"240\"><Layer left=\"0\" top=\"0\" width=\"60\" height=\"" +
        std::to_string(expectedHeight * 0.5) +
        "\"><Rectangle width=\"100%\" height=\"100%\"/><Fill color=\"#FF0000\"/></Layer></pagx>";
    auto refDoc = pagx::PAGXImporter::FromXML(refXml);
    ASSERT_TRUE(refDoc != nullptr && refDoc->errors.empty());
    refDoc->applyLayout();
    auto refPixels = RenderDocPixels(refDoc, refSurface, 240, 240);
    ASSERT_EQ(refPixels.size(), pixels.size());
    auto refDiff = MeasureWrapDiff(pixels, refPixels, 240, 240);
    EXPECT_TRUE(refDiff.diffPixels == 0 && refDiff.maxChannelDiff == 0)
        << "independent ref f=" << f << " " << WrapDiffMessage(refDiff);
    EXPECT_TRUE(std::isnan(onH.a->height));
    EXPECT_FLOAT_EQ(onH.flow->height, 100.0f);
  }
}

PAGX_TEST(PAGXAnimatedLayoutTest, WrapPercentCrossSceneFixturesMatchReferences) {
  struct FixtureCase {
    int kind;
    const char* xml;
    std::vector<WrapRefColorRect> refRects;
    int red;
    int green;
    int blue;
  };
  const std::string singleXml = R"PAGX(
    <pagx width="320" height="320">
      <Layer id="wrap" layout="horizontal" wrap="true" width="200" height="200" alignment="start">
        <Layer id="A" width="60" height="50%"><Rectangle width="100%" height="100%"/><Fill color="#FF0000"/></Layer>
      </Layer>
    </pagx>)PAGX";
  const std::string rowXml = R"PAGX(
    <pagx width="320" height="320">
      <Layer id="wrap" layout="horizontal" wrap="true" width="100" height="200" alignment="start">
        <Layer id="A" width="60" height="50%"><Rectangle width="100%" height="100%"/><Fill color="#FF0000"/></Layer>
        <Layer id="B" width="60" height="20"><Rectangle width="100%" height="100%"/><Fill color="#00FF00"/></Layer>
      </Layer>
    </pagx>)PAGX";
  const std::string colXml = R"PAGX(
    <pagx width="320" height="320">
      <Layer id="wrap" layout="vertical" wrap="true" width="200" height="100" alignment="start">
        <Layer id="A" width="50%" height="60"><Rectangle width="100%" height="100%"/><Fill color="#FF0000"/></Layer>
        <Layer id="B" width="20" height="60"><Rectangle width="100%" height="100%"/><Fill color="#00FF00"/></Layer>
      </Layer>
    </pagx>)PAGX";
  const std::string floorXml = R"PAGX(
    <pagx width="320" height="320">
      <Layer id="wrap" layout="horizontal" width="200" padding="10" alignment="start" wrap="true">
        <Rectangle width="20" height="100"/><Fill color="#0000FF"/>
        <Layer id="A" width="60" height="50%"><Rectangle width="100%" height="100%"/><Fill color="#FF0000"/></Layer>
      </Layer>
    </pagx>)PAGX";
  const std::string hugXml = R"PAGX(
    <pagx width="320" height="320">
      <Layer id="wrap" layout="horizontal" wrap="true" width="100" alignment="start" padding="10" gap="5">
        <Layer id="A" width="60" height="30"/>
        <Layer id="B" width="60" height="50%"><Rectangle width="100%" height="100%"/><Fill color="#FF0000"/></Layer>
        <Layer id="C" width="60" height="40"><Rectangle width="100%" height="100%"/><Fill color="#00FF00"/></Layer>
      </Layer>
    </pagx>)PAGX";

  const FixtureCase cases[] = {
      {0, singleXml.c_str(), {{0, 0, 60, 100, "#FF0000"}}, 6000, 0, 0},
      {1, rowXml.c_str(), {{0, 0, 60, 100, "#FF0000"}, {0, 100, 60, 20, "#00FF00"}}, 6000, 1200, 0},
      {2, colXml.c_str(), {{0, 0, 100, 60, "#FF0000"}, {100, 0, 20, 60, "#00FF00"}}, 6000, 1200, 0},
      {3,
       floorXml.c_str(),
       {{10, 10, 20, 100, "#0000FF"}, {10, 10, 60, 50, "#FF0000"}},
       3000,
       0,
       1000},
      {4,
       hugXml.c_str(),
       {{10, 45, 60, 40, "#FF0000"}, {10, 90, 60, 40, "#00FF00"}},
       2400,
       2400,
       0},
  };

  auto refSurface = pagx::PAGSurface::MakeOffscreen(320, 320);
  ASSERT_TRUE(refSurface != nullptr);
  for (const auto& c : cases) {
    auto h = MakeWrapSceneHandles(c.xml);
    ASSERT_TRUE(h.scene != nullptr && h.surface != nullptr);
    auto* a = static_cast<pagx::Layer*>(h.doc->findNode("A"));
    auto* b = static_cast<pagx::Layer*>(h.doc->findNode("B"));
    auto* wrapNode = static_cast<pagx::Layer*>(h.doc->findNode("wrap"));
    ASSERT_TRUE(a != nullptr && wrapNode != nullptr);
    h.doc->applyLayout();
    auto ab = a->layoutBounds();

    if (c.kind == 0) {
      EXPECT_FLOAT_EQ(ab.x, 0.0f);
      EXPECT_FLOAT_EQ(ab.y, 0.0f);
      EXPECT_FLOAT_EQ(ab.width, 60.0f);
      EXPECT_FLOAT_EQ(ab.height, 100.0f);
    } else if (c.kind == 1) {
      ASSERT_TRUE(b != nullptr);
      auto bb = b->layoutBounds();
      EXPECT_FLOAT_EQ(ab.height, 100.0f);
      EXPECT_GE(bb.y, ab.y + ab.height - 0.001f);
      EXPECT_FLOAT_EQ(bb.x, 0.0f);
      EXPECT_FLOAT_EQ(bb.y, 100.0f);
    } else if (c.kind == 2) {
      ASSERT_TRUE(b != nullptr);
      auto bb = b->layoutBounds();
      EXPECT_FLOAT_EQ(ab.width, 100.0f);
      EXPECT_GE(bb.x, ab.x + ab.width - 0.001f);
      EXPECT_FLOAT_EQ(bb.x, 100.0f);
      EXPECT_FLOAT_EQ(bb.y, 0.0f);
      EXPECT_FLOAT_EQ(bb.height, 60.0f);
    } else if (c.kind == 3) {
      EXPECT_FLOAT_EQ(ab.x, 10.0f);
      EXPECT_FLOAT_EQ(ab.y, 10.0f);
      EXPECT_FLOAT_EQ(ab.height, 50.0f);
      EXPECT_FLOAT_EQ(wrapNode->layoutBounds().height, 120.0f);
    } else {
      auto* cc = static_cast<pagx::Layer*>(h.doc->findNode("C"));
      ASSERT_TRUE(cc != nullptr && b != nullptr);
      auto bb = b->layoutBounds();
      auto cb = cc->layoutBounds();
      EXPECT_GE(bb.y, ab.y + ab.height - 0.001f);
      EXPECT_GE(cb.y, bb.y + bb.height - 0.001f);
      EXPECT_FLOAT_EQ(ab.height, 30.0f);
      EXPECT_FLOAT_EQ(bb.y, 45.0f);
      EXPECT_FLOAT_EQ(bb.height, 40.0f);
      EXPECT_FLOAT_EQ(cb.y, 90.0f);
      EXPECT_FLOAT_EQ(wrapNode->layoutBounds().height, 140.0f);
    }

    auto pixels = DrawSceneAt(h.scene, h.timeline, WrapTimeUs(0), h.surface, 320, 320);
    ASSERT_EQ(pixels.size(), 320u * 320u * 4u);
    EXPECT_EQ(CountWrapColorChannelPixels(pixels, 0), c.red);
    EXPECT_EQ(CountWrapColorChannelPixels(pixels, 1), c.green);
    EXPECT_EQ(CountWrapColorChannelPixels(pixels, 2), c.blue);

    auto refDoc = pagx::PAGXImporter::FromXML(BuildWrapColorRectsXml(320, c.refRects));
    ASSERT_TRUE(refDoc != nullptr && refDoc->errors.empty());
    refDoc->applyLayout();
    auto refPixels = RenderDocPixels(refDoc, refSurface, 320, 320);
    ASSERT_EQ(refPixels.size(), pixels.size());
    auto diff = MeasureWrapDiff(pixels, refPixels, 320, 320);
    EXPECT_TRUE(diff.diffPixels == 0 && diff.maxChannelDiff == 0) << WrapDiffMessage(diff);
  }
}

PAGX_TEST(PAGXAnimatedLayoutTest, WrapPlaybackDeepNestedFlexLinearWork) {
  const std::string xml = R"PAGX(
  <pagx width="240" height="240">
    <Layer id="driver" width="160" height="120" layout="horizontal" alignment="start"/>
    <Animations>
      <Animation id="resize" duration="60" frameRate="30" loop="once">
        <Object target="driver">
          <Channel name="width" type="float">
            <Key time="0" value="160" interpolation="linear"/>
            <Key time="30" value="80" interpolation="linear"/>
            <Key time="60" value="160"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)PAGX";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr && doc->errors.empty());
  auto* driver = static_cast<pagx::Layer*>(doc->findNode("driver"));
  ASSERT_TRUE(driver != nullptr);

  const int depth = 12;
  int totalCalls = 0;
  std::vector<PlaybackWrapCountingLayer*> chain;
  for (int i = 0; i < depth; i++) {
    auto* layer = doc->makeNode<PlaybackWrapCountingLayer>();
    layer->id = "chain" + std::to_string(i);
    layer->layout = pagx::LayoutMode::Horizontal;
    layer->wrap = true;
    layer->flex = 1.0f;
    layer->counter = &totalCalls;
    if (i == 0) {
      driver->children.push_back(layer);
    } else {
      chain.back()->children.push_back(layer);
    }
    chain.push_back(layer);
  }
  auto* leaf = doc->makeNode<PlaybackWrapCountingLayer>();
  leaf->id = "leaf";
  leaf->height = 20.0f;
  leaf->flex = 1.0f;
  leaf->counter = &totalCalls;
  chain.back()->children.push_back(leaf);

  doc->applyLayout();
  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_TRUE(scene != nullptr);
  auto timeline = std::static_pointer_cast<pagx::PAGAnimation>(scene->getDefaultTimeline());
  ASSERT_TRUE(timeline != nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(240, 240);
  ASSERT_TRUE(surface != nullptr);
  auto* runtime = scene->rootComposition()->layoutRuntime.get();
  ASSERT_TRUE(runtime != nullptr);

  std::vector<int> frames = {0, 7, 15, 23, 30, 41, 52, 60, 52, 30, 15, 0};
  std::vector<std::vector<uint8_t>> firstPixels(61);
  for (int f : frames) {
    totalCalls = 0;
    auto pixels = DrawSceneAt(scene, timeline, WrapTimeUs(f), surface, 240, 240);
    ASSERT_EQ(pixels.size(), 240u * 240u * 4u);
    EXPECT_LE(totalCalls, depth * 40) << "playback deep flex wrap solve must be linear, f=" << f;
    if (!firstPixels[f].empty()) {
      EXPECT_EQ(PixelDiffCount(pixels, firstPixels[f]), 0) << "non-deterministic revisit f=" << f;
    } else {
      firstPixels[f] = pixels;
    }
    auto it = runtime->inputs.find(driver);
    ASSERT_TRUE(it != runtime->inputs.end() && !std::isnan(it->second.width));
    if (it->second.width != driver->width) {
      EXPECT_GT(totalCalls, 0) << "solve must run when animated width differs f=" << f;
      auto leafIt = runtime->results.find(leaf);
      ASSERT_TRUE(leafIt != runtime->results.end()) << "f=" << f;
      EXPECT_NEAR(leafIt->second.layoutHeight, 20.0f, 0.01f) << "f=" << f;
      EXPECT_NEAR(leafIt->second.layoutWidth, it->second.width, 1.0f) << "f=" << f;
    }
    EXPECT_FLOAT_EQ(driver->width, 160.0f);
  }
}

#endif  // PAG_TEST_ACCESS_PRIVATE

}  // namespace pag
