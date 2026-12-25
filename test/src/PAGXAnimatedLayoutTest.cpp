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
  return static_cast<size_t>(std::count_if(pixels.begin(), pixels.end(),
                                           [](uint8_t value) { return value != 0; }));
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
    auto* object =
        static_cast<pagx::Animation*>(fx.doc->animations.front())->objects.front();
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
  ASSERT_TRUE(scene->mutableBinding()->apply(fx.text, "text", pagx::KeyValue{std::string("Short")},
                                             1.0f));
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
    auto refreshedInner =
        std::static_pointer_cast<tgfx::VectorGroup>(refreshedBox->elements()[2]);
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
  ASSERT_TRUE(scene->mutableBinding()->apply(text2, "text", pagx::KeyValue{std::string("Two")}, 1.0f));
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

#endif  // PAG_TEST_ACCESS_PRIVATE

}  // namespace pag
