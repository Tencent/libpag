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
//  license is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include "base/PAGTest.h"
#include "cli/CommandLayout.h"
#include "cli/CommandRender.h"
#include "cli/CommandVerify.h"
#include "nlohmann/json.hpp"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGDisplayOptions.h"
#include "pagx/PAGExporter.h"
#include "pagx/PAGImporter.h"
#include "pagx/PAGLayer.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/PAGXNodeChannel.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Layer.h"
#include "pagx/types/Data.h"
#include "pagx/types/LayerRole.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/Pixmap.h"
#include "utils/Baseline.h"
#include "utils/PAGXTestUtils.h"
#include "utils/ProjectPath.h"
#include "utils/TestDir.h"

namespace pag {

static constexpr float RECT_TOLERANCE = 0.001f;

static std::string SamplePath(const std::string& name) {
  return ProjectPath::Absolute("resources/pagx/layer_role/" + name);
}

static std::shared_ptr<pagx::PAGXDocument> LoadLayerRoleSample(const std::string& name) {
  return pagx::PAGXImporter::FromFile(SamplePath(name));
}

struct VerifyOutput {
  int exitCode = 0;
  std::string text = {};
};

static VerifyOutput VerifySample(const std::string& name) {
  std::streambuf* oldBuffer = std::cerr.rdbuf();
  std::ostringstream captured;
  std::cerr.rdbuf(captured.rdbuf());
  VerifyOutput output = {};
  output.exitCode =
      CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", SamplePath(name)});
  std::cerr.rdbuf(oldBuffer);
  output.text = captured.str();
  return output;
}

static size_t CountOccurrences(const std::string& text, const std::string& pattern) {
  size_t count = 0;
  for (auto pos = text.find(pattern); pos != std::string::npos;
       pos = text.find(pattern, pos + pattern.size())) {
    count++;
  }
  return count;
}

// Returns the output line that contains the given prefix, or an empty string.
static std::string FindLine(const std::string& text, const std::string& prefix) {
  auto start = text.find(prefix);
  if (start == std::string::npos) {
    return {};
  }
  auto end = text.find('\n', start);
  return text.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

// Finds the output line that contains the given prefix and checks that it mentions every word.
static testing::AssertionResult ReportsLine(const std::string& text, const std::string& prefix,
                                            const std::vector<std::string>& words) {
  auto line = FindLine(text, prefix);
  if (line.empty()) {
    return testing::AssertionFailure() << "no \"" << prefix << "\" in:\n" << text;
  }
  for (const auto& word : words) {
    if (line.find(word) == std::string::npos) {
      return testing::AssertionFailure() << "\"" << line << "\" does not mention " << word;
    }
  }
  return testing::AssertionSuccess();
}

static std::string LayoutText(std::vector<std::string> args) {
  std::streambuf* oldBuffer = std::cout.rdbuf();
  std::ostringstream captured;
  std::cout.rdbuf(captured.rdbuf());
  auto exitCode = CallRun(pagx::cli::RunLayout, std::move(args));
  std::cout.rdbuf(oldBuffer);
  return exitCode == 0 ? captured.str() : "";
}

static nlohmann::json LayoutJsonNodes(const std::string& path) {
  auto text = LayoutText({"layout", "--json", path});
  auto json = nlohmann::json::parse(text, nullptr, false);
  if (json.is_discarded() || !json.contains("nodes")) {
    return nlohmann::json::array();
  }
  return json["nodes"];
}

static const nlohmann::json* FindJsonNode(const nlohmann::json& nodes, const std::string& id) {
  for (const auto& node : nodes) {
    if (node.value("id", "") == id) {
      return &node;
    }
  }
  return nullptr;
}

static std::string OutputPath(const std::string& name) {
  auto dir = TestDir::GetRoot() + "/out/PAGXLayerRoleTest";
  std::filesystem::create_directories(dir);
  return dir + "/" + name;
}

static std::vector<uint8_t> ReadFileBytes(const std::string& path) {
  std::ifstream stream(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

static bool ContainsBytes(const std::vector<uint8_t>& bytes, const std::vector<uint8_t>& pattern) {
  return std::search(bytes.begin(), bytes.end(), pattern.begin(), pattern.end()) != bytes.end();
}

static std::shared_ptr<pagx::PAGLayer> FindPAGLayer(const std::shared_ptr<pagx::PAGLayer>& parent,
                                                    const std::string& id) {
  if (parent == nullptr) {
    return nullptr;
  }
  for (const auto& child : parent->getChildren()) {
    if (child->id() == id) {
      return child;
    }
    auto found = FindPAGLayer(child, id);
    if (found != nullptr) {
      return found;
    }
  }
  return nullptr;
}

static std::string HitHotspotId(const std::shared_ptr<pagx::PAGScene>& scene, float surfaceX,
                                float surfaceY) {
  auto layer = scene->hitTestHotspot(surfaceX, surfaceY);
  return layer != nullptr ? layer->id() : "";
}

static testing::AssertionResult RectNear(const pagx::Rect& rect, float x, float y, float width,
                                         float height) {
  if (std::fabs(rect.x - x) <= RECT_TOLERANCE && std::fabs(rect.y - y) <= RECT_TOLERANCE &&
      std::fabs(rect.width - width) <= RECT_TOLERANCE &&
      std::fabs(rect.height - height) <= RECT_TOLERANCE) {
    return testing::AssertionSuccess();
  }
  return testing::AssertionFailure()
         << "rect (" << rect.x << ", " << rect.y << ", " << rect.width << ", " << rect.height
         << ") is not (" << x << ", " << y << ", " << width << ", " << height << ")";
}

static testing::AssertionResult JsonBoundsNear(const nlohmann::json& node, float x, float y,
                                               float width, float height) {
  if (!node.contains("layoutBounds") || node["layoutBounds"].size() != 4) {
    return testing::AssertionFailure() << "no layoutBounds in " << node.dump();
  }
  const auto& bounds = node["layoutBounds"];
  auto rect = pagx::Rect::MakeXYWH(bounds[0].get<float>(), bounds[1].get<float>(),
                                   bounds[2].get<float>(), bounds[3].get<float>());
  return RectNear(rect, x, y, width, height);
}

static const pagx::Layer* FindLayer(const pagx::PAGXDocument* document, const std::string& id) {
  for (auto* layer : document->layers) {
    if (layer->id == id) {
      return layer;
    }
    for (auto* child : layer->children) {
      if (child->id == id) {
        return child;
      }
    }
  }
  return nullptr;
}

static testing::AssertionResult SameRoleLayers(const std::shared_ptr<pagx::PAGScene>& expected,
                                               const std::shared_ptr<pagx::PAGScene>& actual,
                                               pagx::LayerRole role) {
  auto expectedLayers = expected->getLayersByRole(role);
  auto actualLayers = actual->getLayersByRole(role);
  if (actualLayers.size() != expectedLayers.size()) {
    return testing::AssertionFailure()
           << actualLayers.size() << " role layers instead of " << expectedLayers.size();
  }
  for (size_t i = 0; i < expectedLayers.size(); i++) {
    auto id = expectedLayers[i]->id();
    if (actualLayers[i]->id() != id) {
      return testing::AssertionFailure()
             << "role layer " << i << " is " << actualLayers[i]->id() << " instead of " << id;
    }
    auto bounds = expected->getGlobalLayoutBounds(expectedLayers[i]);
    auto result = RectNear(actual->getGlobalLayoutBounds(actualLayers[i]), bounds.x, bounds.y,
                           bounds.width, bounds.height);
    if (!result) {
      return result << " for " << id;
    }
  }
  return testing::AssertionSuccess();
}

static testing::AssertionResult HasRoleLayer(const pagx::PAGXDocument* document,
                                             const std::string& id, pagx::LayerRole role, float x,
                                             float y, float width, float height) {
  auto* layer = document->findNode<pagx::Layer>(id);
  if (layer == nullptr) {
    return testing::AssertionFailure() << id << " is missing";
  }
  if (layer->role != role) {
    return testing::AssertionFailure() << id << " has role " << static_cast<int>(layer->role);
  }
  // The size must be explicit because a role layer has no content to measure it from.
  if (layer->width != width || layer->height != height) {
    return testing::AssertionFailure()
           << id << " is authored as " << layer->width << "x" << layer->height;
  }
  auto result = RectNear(layer->layoutBounds(), x, y, width, height);
  if (!result) {
    return result << " for " << id;
  }
  return testing::AssertionSuccess();
}

static std::vector<uint8_t> DrawScene(const std::shared_ptr<pagx::PAGScene>& scene, int width,
                                      int height) {
  auto surface = pagx::PAGSurface::MakeOffscreen(width, height);
  if (surface == nullptr || !scene->draw(surface)) {
    return {};
  }
  std::vector<uint8_t> pixels(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
  if (!surface->readPixels(pixels.data(), static_cast<size_t>(width) * 4)) {
    return {};
  }
  return pixels;
}

// Compares one RGBA pixel of a premultiplied buffer, allowing one step of rounding per channel.
static testing::AssertionResult PixelIs(const std::vector<uint8_t>& pixels, int width, int x, int y,
                                        int red, int green, int blue, int alpha) {
  auto offset = (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4;
  const int expected[4] = {red, green, blue, alpha};
  for (int channel = 0; channel < 4; channel++) {
    if (std::abs(static_cast<int>(pixels[offset + channel]) - expected[channel]) > 1) {
      return testing::AssertionFailure()
             << "pixel (" << x << ", " << y << ") is (" << static_cast<int>(pixels[offset]) << ", "
             << static_cast<int>(pixels[offset + 1]) << ", " << static_cast<int>(pixels[offset + 2])
             << ", " << static_cast<int>(pixels[offset + 3]) << ")";
    }
  }
  return testing::AssertionSuccess();
}

static tgfx::Bitmap RenderBitmap(std::vector<std::string> args) {
  std::vector<char*> argv = {};
  argv.reserve(args.size());
  for (auto& arg : args) {
    argv.push_back(arg.data());
  }
  return pagx::cli::RenderToBitmap(static_cast<int>(argv.size()), argv.data());
}

static bool IsRed(const tgfx::Color& color) {
  return color.red > 0.9f && color.green < 0.1f && color.blue < 0.1f && color.alpha > 0.9f;
}

static testing::AssertionResult SameColor(const tgfx::Color& actual, const tgfx::Color& expected) {
  const float tolerance = 1.0f / 255.0f;
  if (std::fabs(actual.red - expected.red) <= tolerance &&
      std::fabs(actual.green - expected.green) <= tolerance &&
      std::fabs(actual.blue - expected.blue) <= tolerance &&
      std::fabs(actual.alpha - expected.alpha) <= tolerance) {
    return testing::AssertionSuccess();
  }
  return testing::AssertionFailure()
         << "color (" << actual.red << ", " << actual.green << ", " << actual.blue << ", "
         << actual.alpha << ") is not (" << expected.red << ", " << expected.green << ", "
         << expected.blue << ", " << expected.alpha << ")";
}

/**
 * Test case: an empty Layer with role="slot" occupies the same space in a vertical container layout
 * as a content-sized sibling of the same height, so native views can be placed at its rectangle.
 */
PAGX_TEST(PAGXLayerRoleTest, slot_in_vertical_layout) {
  auto document = LoadLayerRoleSample("slot_in_vertical_layout.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();

  auto* slotA = FindLayer(document.get(), "slotA");
  auto* plainB = FindLayer(document.get(), "plainB");
  auto* slotC = FindLayer(document.get(), "slotC");
  auto* plainD = FindLayer(document.get(), "plainD");
  auto* slotE = FindLayer(document.get(), "slotE");
  ASSERT_TRUE(slotA != nullptr && plainB != nullptr && slotC != nullptr && plainD != nullptr &&
              slotE != nullptr);
  EXPECT_TRUE(slotA->role == pagx::LayerRole::Slot);
  EXPECT_TRUE(slotC->role == pagx::LayerRole::Slot);
  EXPECT_TRUE(plainB->role == pagx::LayerRole::None);

  document->applyLayout();
  auto slotABounds = slotA->layoutBounds();
  auto plainBBounds = plainB->layoutBounds();
  auto slotCBounds = slotC->layoutBounds();
  auto plainDBounds = plainD->layoutBounds();
  auto slotEBounds = slotE->layoutBounds();

  // The slot resolves the container content width (300 - 2 * 10) and its authored height.
  EXPECT_FLOAT_EQ(slotABounds.x, 10);
  EXPECT_FLOAT_EQ(slotABounds.y, 40);
  EXPECT_FLOAT_EQ(slotABounds.width, 280);
  EXPECT_FLOAT_EQ(slotABounds.height, 36);

  // A sibling of the same height sits at the same place and the next slot starts where the plain
  // sibling's flow position would: the slot both receives the cross-axis stretch and pushes the
  // following siblings down by its main-axis size plus the gap.
  EXPECT_FLOAT_EQ(plainBBounds.y, slotABounds.y + slotABounds.height + 6);
  EXPECT_FLOAT_EQ(slotCBounds.y, plainBBounds.y + plainBBounds.height + 6);
  EXPECT_FLOAT_EQ(plainDBounds.y, slotCBounds.y + slotCBounds.height + 6);
  EXPECT_FLOAT_EQ(slotEBounds.y, plainDBounds.y + plainDBounds.height + 6);
  EXPECT_FLOAT_EQ(slotEBounds.width, 120);
  EXPECT_FLOAT_EQ(slotEBounds.height, 24);
  EXPECT_EQ(slotC->layoutBounds().width, plainD->layoutBounds().width);

  auto scene = pagx::PAGScene::Make(document);
  ASSERT_TRUE(scene != nullptr);
  auto slots = scene->getLayersByRole(pagx::LayerRole::Slot);
  ASSERT_EQ(slots.size(), 3u);
  EXPECT_EQ(slots[0]->id(), "slotA");
  EXPECT_EQ(slots[1]->id(), "slotC");
  EXPECT_EQ(slots[2]->id(), "slotE");
  EXPECT_TRUE(slots[0]->role() == pagx::LayerRole::Slot);

  // The slot's local layout rectangle is the layout box, not the (empty) rendered content.
  auto localBounds = slots[0]->getLayoutBounds();
  EXPECT_FLOAT_EQ(localBounds.x, 0);
  EXPECT_FLOAT_EQ(localBounds.y, 0);
  EXPECT_FLOAT_EQ(localBounds.width, 280);
  EXPECT_FLOAT_EQ(localBounds.height, 36);

  // With identity zoom and offset the surface rectangle equals the document-space one.
  auto globalBounds = scene->getGlobalLayoutBounds(slots[0]);
  EXPECT_FLOAT_EQ(globalBounds.x, 10);
  EXPECT_FLOAT_EQ(globalBounds.y, 40);
  EXPECT_FLOAT_EQ(globalBounds.width, 280);
  EXPECT_FLOAT_EQ(globalBounds.height, 36);

  // A role layer paints nothing, so nothing is under a point inside an empty slot.
  EXPECT_TRUE(scene->getLayersUnderPoint(150, 50).empty());
}

/**
 * Test case: a percentage width on a slot resolves against the container's padded content width.
 */
PAGX_TEST(PAGXLayerRoleTest, slot_percent_width) {
  auto document = LoadLayerRoleSample("slot_percent_width.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();

  auto* page = FindLayer(document.get(), "slotPage");
  auto* slotFull = FindLayer(document.get(), "slotFull");
  auto* slotHalf = FindLayer(document.get(), "slotHalf");
  auto* tail = FindLayer(document.get(), "tail");
  ASSERT_TRUE(page != nullptr && slotFull != nullptr && slotHalf != nullptr && tail != nullptr);
  EXPECT_TRUE(slotFull->role == pagx::LayerRole::Slot);

  document->applyLayout();
  auto fullBounds = slotFull->layoutBounds();
  auto halfBounds = slotHalf->layoutBounds();
  auto tailBounds = tail->layoutBounds();

  // 240-wide page, the panel spans the page content width, and 12 of padding leaves 216 inside.
  EXPECT_FLOAT_EQ(page->layoutBounds().width, 240);
  EXPECT_FLOAT_EQ(fullBounds.x, 12);
  EXPECT_FLOAT_EQ(fullBounds.width, 216);
  EXPECT_FLOAT_EQ(fullBounds.height, 24);
  EXPECT_FLOAT_EQ(halfBounds.x, 12);
  EXPECT_FLOAT_EQ(halfBounds.y, fullBounds.y + fullBounds.height + 6);
  EXPECT_FLOAT_EQ(halfBounds.width, 108);
  EXPECT_FLOAT_EQ(halfBounds.height, 18);

  // A plain sibling after the slots stretches to the same content width, so the slots did not
  // shrink the content box.
  EXPECT_FLOAT_EQ(tailBounds.width, 216);
  EXPECT_FLOAT_EQ(tailBounds.y, halfBounds.y + halfBounds.height + 6);

  auto scene = pagx::PAGScene::Make(document);
  ASSERT_TRUE(scene != nullptr);
  auto slots = scene->getLayersByRole(pagx::LayerRole::Slot);
  ASSERT_EQ(slots.size(), 2u);
  EXPECT_EQ(slots[0]->id(), "slotFull");
  EXPECT_EQ(slots[1]->id(), "slotHalf");

  auto fullGlobal = scene->getGlobalLayoutBounds(slots[0]);
  EXPECT_FLOAT_EQ(fullGlobal.x, 12);
  EXPECT_FLOAT_EQ(fullGlobal.y, 12);
  EXPECT_FLOAT_EQ(fullGlobal.width, 216);
  EXPECT_FLOAT_EQ(fullGlobal.height, 24);

  auto halfGlobal = scene->getGlobalLayoutBounds(slots[1]);
  EXPECT_FLOAT_EQ(halfGlobal.y, halfBounds.y);
  EXPECT_FLOAT_EQ(halfGlobal.width, 108);

  // getLayersByRole with another role returns nothing, and non-role layers never show up.
  EXPECT_TRUE(scene->getLayersByRole(pagx::LayerRole::Hotspot).empty());
  EXPECT_TRUE(scene->getLayersByRole(pagx::LayerRole::None).empty());
}

/**
 * Test case: a 180x40 hotspot over a short line of text takes taps outside the glyphs, where
 * neither the text layer nor any other rendered content is under the point.
 */
PAGX_TEST(PAGXLayerRoleTest, hotspot_over_text) {
  auto document = LoadLayerRoleSample("hotspot_over_text.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto scene = pagx::PAGScene::Make(document);
  ASSERT_TRUE(scene != nullptr);

  auto hotspots = scene->getLayersByRole(pagx::LayerRole::Hotspot);
  ASSERT_EQ(hotspots.size(), 1u);
  auto hotspot = hotspots[0];
  EXPECT_EQ(hotspot->id(), "hs_label");
  // The hotspot reports its whole layout box although it renders nothing.
  EXPECT_TRUE(RectNear(scene->getGlobalLayoutBounds(hotspot), 20, 40, 180, 40));
  EXPECT_TRUE(scene->getGlobalBounds(hotspot).isEmpty());

  auto label = FindPAGLayer(scene->rootComposition(), "label");
  ASSERT_TRUE(label != nullptr);
  auto textBounds = scene->getGlobalBounds(label);
  ASSERT_FALSE(textBounds.isEmpty());
  // The glyphs cover only the start of the 180-wide line.
  EXPECT_LT(textBounds.x + textBounds.width, 110);

  // Right of the glyphs nothing is rendered, but the hotspot still takes the tap.
  EXPECT_FALSE(label->hitTestPoint(190, 60));
  EXPECT_TRUE(scene->getLayersUnderPoint(190, 60).empty());
  EXPECT_EQ(HitHotspotId(scene, 190, 60), "hs_label");

  // The glyphs themselves are covered as well.
  auto textCenterX = textBounds.x + textBounds.width / 2;
  auto textCenterY = textBounds.y + textBounds.height / 2;
  EXPECT_EQ(HitHotspotId(scene, textCenterX, textCenterY), "hs_label");

  // The edges of the layout box are inclusive, and anything beyond them misses.
  EXPECT_EQ(HitHotspotId(scene, 20, 40), "hs_label");
  EXPECT_EQ(HitHotspotId(scene, 200, 80), "hs_label");
  EXPECT_EQ(HitHotspotId(scene, 210, 60), "");
  EXPECT_EQ(HitHotspotId(scene, 100, 90), "");
}

/**
 * Test case: where two hotspots overlap, the upper one in drawing order wins. Rendered content
 * never takes part, and hiding the upper hotspot hands the tap to the one below.
 */
PAGX_TEST(PAGXLayerRoleTest, hotspot_order) {
  auto document = LoadLayerRoleSample("hotspot_order.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto scene = pagx::PAGScene::Make(document);
  ASSERT_TRUE(scene != nullptr);

  auto hotspots = scene->getLayersByRole(pagx::LayerRole::Hotspot);
  ASSERT_EQ(hotspots.size(), 2u);
  EXPECT_EQ(hotspots[0]->id(), "hs_back");
  EXPECT_EQ(hotspots[1]->id(), "hs_front");

  EXPECT_EQ(HitHotspotId(scene, 80, 65), "hs_front");
  EXPECT_EQ(HitHotspotId(scene, 50, 40), "hs_back");
  EXPECT_EQ(HitHotspotId(scene, 110, 90), "hs_front");
  // The opaque background below both hotspots is not a tap target.
  EXPECT_EQ(HitHotspotId(scene, 150, 20), "");

  hotspots[1]->setVisible(false);
  EXPECT_EQ(HitHotspotId(scene, 80, 65), "hs_back");
  EXPECT_EQ(HitHotspotId(scene, 110, 90), "");
}

/**
 * Test case: a hotspot under a hidden ancestor, or hidden itself, keeps its rectangle but does not
 * respond. Visibility is read from the current runtime state of the hotspot and all its ancestors.
 */
PAGX_TEST(PAGXLayerRoleTest, hotspot_hidden_ancestor) {
  auto document = LoadLayerRoleSample("hotspot_hidden_ancestor.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto scene = pagx::PAGScene::Make(document);
  ASSERT_TRUE(scene != nullptr);

  auto hotspots = scene->getLayersByRole(pagx::LayerRole::Hotspot);
  ASSERT_EQ(hotspots.size(), 3u);
  EXPECT_EQ(hotspots[0]->id(), "hs_inHidden");
  EXPECT_EQ(hotspots[1]->id(), "hs_selfHidden");
  EXPECT_EQ(hotspots[2]->id(), "hs_visible");

  EXPECT_TRUE(RectNear(scene->getGlobalLayoutBounds(hotspots[0]), 20, 10, 80, 40));
  EXPECT_EQ(HitHotspotId(scene, 60, 30), "");
  EXPECT_EQ(HitHotspotId(scene, 60, 80), "");
  EXPECT_EQ(HitHotspotId(scene, 60, 130), "hs_visible");

  auto group = FindPAGLayer(scene->rootComposition(), "hiddenGroup");
  ASSERT_TRUE(group != nullptr);
  group->setVisible(true);
  EXPECT_EQ(HitHotspotId(scene, 60, 30), "hs_inHidden");
  hotspots[0]->setVisible(false);
  EXPECT_EQ(HitHotspotId(scene, 60, 30), "");
  hotspots[1]->setVisible(true);
  EXPECT_EQ(HitHotspotId(scene, 60, 80), "hs_selfHidden");
}

/**
 * Test case: a hotspot rotated by 30 degrees is hit against its own rotated rectangle rather than
 * the axis-aligned box that getGlobalLayoutBounds reports for it.
 */
PAGX_TEST(PAGXLayerRoleTest, hotspot_rotated) {
  auto document = LoadLayerRoleSample("hotspot_rotated.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto scene = pagx::PAGScene::Make(document);
  ASSERT_TRUE(scene != nullptr);

  auto hotspots = scene->getLayersByRole(pagx::LayerRole::Hotspot);
  ASSERT_EQ(hotspots.size(), 1u);
  auto hotspot = hotspots[0];
  // A positive angle turns the x axis towards +y: cos(30) = 0.866, sin(30) = 0.5.
  auto matrix = hotspot->getGlobalMatrix();
  EXPECT_NEAR(matrix.a, 0.8660254f, RECT_TOLERANCE);
  EXPECT_NEAR(matrix.b, 0.5f, RECT_TOLERANCE);
  EXPECT_NEAR(matrix.tx, 60, RECT_TOLERANCE);
  EXPECT_NEAR(matrix.ty, 60, RECT_TOLERANCE);

  // The corners of the 100x40 rectangle land on (60, 60), (146.6, 110), (40, 94.64) and
  // (126.6, 144.64).
  EXPECT_TRUE(RectNear(scene->getGlobalLayoutBounds(hotspot), 40, 60, 106.60254f, 84.641016f));

  // Inside the rotated rectangle; (120, 130) lies outside the unrotated box at (60, 60, 100, 40).
  EXPECT_EQ(HitHotspotId(scene, 100, 100), "hs_rotated");
  EXPECT_EQ(HitHotspotId(scene, 120, 130), "hs_rotated");
  // Inside the axis-aligned box but outside the rotated rectangle; (140, 70) would hit the
  // unrotated box.
  EXPECT_EQ(HitHotspotId(scene, 140, 70), "");
  EXPECT_EQ(HitHotspotId(scene, 50, 130), "");
}

/**
 * Test case: a hotspot whose x is animated reports its rectangle and takes taps at the position of
 * the most recently applied frame.
 */
PAGX_TEST(PAGXLayerRoleTest, hotspot_animated) {
  auto document = LoadLayerRoleSample("hotspot_animated.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto scene = pagx::PAGScene::Make(document);
  ASSERT_TRUE(scene != nullptr);

  auto hotspots = scene->getLayersByRole(pagx::LayerRole::Hotspot);
  ASSERT_EQ(hotspots.size(), 1u);
  auto hotspot = hotspots[0];
  auto animation = scene->getAnimation("slide");
  ASSERT_TRUE(animation != nullptr);

  animation->setCurrentTime(0);
  animation->apply();
  EXPECT_TRUE(RectNear(scene->getGlobalLayoutBounds(hotspot), 20, 30, 60, 40));
  EXPECT_EQ(HitHotspotId(scene, 50, 50), "hs_moving");
  EXPECT_EQ(HitHotspotId(scene, 140, 50), "");

  // Half way through the slide from x = 20 to x = 200.
  animation->setCurrentTime(500000);
  animation->apply();
  EXPECT_TRUE(RectNear(scene->getGlobalLayoutBounds(hotspot), 110, 30, 60, 40));
  EXPECT_EQ(HitHotspotId(scene, 50, 50), "");
  EXPECT_EQ(HitHotspotId(scene, 140, 50), "hs_moving");

  // Moving the clock alone changes nothing until the frame is applied.
  animation->setCurrentTime(250000);
  EXPECT_TRUE(RectNear(scene->getGlobalLayoutBounds(hotspot), 110, 30, 60, 40));
  animation->apply();
  EXPECT_TRUE(RectNear(scene->getGlobalLayoutBounds(hotspot), 65, 30, 60, 40));
  EXPECT_EQ(HitHotspotId(scene, 70, 50), "hs_moving");
}

/**
 * Test case: with a display zoom and content offset, role rectangles are reported in surface
 * coordinates and hit testing takes surface points.
 */
PAGX_TEST(PAGXLayerRoleTest, zoom_offset) {
  auto document = LoadLayerRoleSample("zoom_offset.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto scene = pagx::PAGScene::Make(document);
  ASSERT_TRUE(scene != nullptr);

  auto slots = scene->getLayersByRole(pagx::LayerRole::Slot);
  auto hotspots = scene->getLayersByRole(pagx::LayerRole::Hotspot);
  ASSERT_EQ(slots.size(), 1u);
  ASSERT_EQ(hotspots.size(), 1u);
  EXPECT_TRUE(RectNear(scene->getGlobalLayoutBounds(hotspots[0]), 40, 70, 80, 30));
  EXPECT_EQ(HitHotspotId(scene, 60, 80), "hs_button");

  auto* options = scene->getDisplayOptions();
  options->setZoomScale(2);
  options->setContentOffset(15, -20);
  // surface = document * 2 + (15, -20)
  EXPECT_TRUE(RectNear(scene->getGlobalLayoutBounds(slots[0]), 35, 0, 360, 80));
  EXPECT_TRUE(RectNear(scene->getGlobalLayoutBounds(hotspots[0]), 95, 120, 160, 60));

  // The document-space point no longer hits, while its surface counterpart does.
  EXPECT_EQ(HitHotspotId(scene, 60, 80), "");
  EXPECT_EQ(HitHotspotId(scene, 175, 150), "hs_button");
  // The edges map back exactly onto the layout box and are inclusive.
  EXPECT_EQ(HitHotspotId(scene, 95, 120), "hs_button");
  EXPECT_EQ(HitHotspotId(scene, 255, 180), "hs_button");
  EXPECT_EQ(HitHotspotId(scene, 256, 180), "");
  EXPECT_EQ(HitHotspotId(scene, 255, 181), "");
  // A slot is never a tap target.
  EXPECT_EQ(HitHotspotId(scene, 100, 40), "");
}

/**
 * Test case: hotspots inside a nested Composition instance and inside an external sub-document are
 * found by getLayersByRole in drawing order, mapped through their instance layers, and hit tested.
 */
PAGX_TEST(PAGXLayerRoleTest, nested_composition) {
  auto document = LoadLayerRoleSample("nested_composition.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto paths = document->getExternalFilePaths();
  ASSERT_EQ(paths.size(), 1u);
  EXPECT_EQ(paths[0], "nested_child.pagx");
  auto childData = tgfx::Data::MakeFromFile(
      ProjectPath::Absolute("resources/pagx/layer_role/nested_child.pagx"));
  ASSERT_TRUE(childData != nullptr);
  ASSERT_TRUE(document->loadFileData(
      paths[0], pagx::Data::MakeWithCopy(childData->data(), childData->size())));

  auto scene = pagx::PAGScene::Make(document);
  ASSERT_TRUE(scene != nullptr);
  auto hotspots = scene->getLayersByRole(pagx::LayerRole::Hotspot);
  ASSERT_EQ(hotspots.size(), 3u);
  EXPECT_EQ(hotspots[0]->id(), "hs_top");
  EXPECT_EQ(hotspots[1]->id(), "hs_card");
  EXPECT_EQ(hotspots[2]->id(), "hs_child");

  // Nested rectangles are offset by the layers that instantiate their compositions.
  EXPECT_TRUE(RectNear(scene->getGlobalLayoutBounds(hotspots[1]), 60, 30, 80, 40));
  EXPECT_TRUE(RectNear(scene->getGlobalLayoutBounds(hotspots[2]), 170, 120, 60, 30));

  EXPECT_EQ(HitHotspotId(scene, 20, 20), "hs_top");
  EXPECT_EQ(HitHotspotId(scene, 100, 50), "hs_card");
  EXPECT_EQ(HitHotspotId(scene, 200, 135), "hs_child");
  // Inside the composition instance but outside its hotspot.
  EXPECT_EQ(HitHotspotId(scene, 55, 25), "");
}

/**
 * Test case: exporting to .pag keeps a hidden slot and a slot under a hidden ancestor, each with
 * its layout size written out, while hidden layers without any role below them are still
 * stripped.
 */
PAGX_TEST(PAGXLayerRoleTest, slot_hidden_export) {
  auto document = LoadLayerRoleSample("slot_hidden_export.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto path = OutputPath("slot_hidden_export.pag");
  ASSERT_TRUE(pagx::PAGExporter::ExportToPAG(document, path).success);
  pagx::PAGImportResult importResult = {};
  auto decoded = pagx::PAGImporter::LoadFromPAG(path, &importResult);
  ASSERT_TRUE(decoded != nullptr) << importResult.error;

  // The width comes from the stretch of the vertical layout, the height is authored.
  auto* slotHidden = decoded->findNode<pagx::Layer>("slot_hidden");
  ASSERT_TRUE(slotHidden != nullptr);
  EXPECT_TRUE(slotHidden->role == pagx::LayerRole::Slot);
  EXPECT_FALSE(slotHidden->visible);
  EXPECT_FLOAT_EQ(slotHidden->x, 10);
  EXPECT_FLOAT_EQ(slotHidden->y, 46);
  EXPECT_FLOAT_EQ(slotHidden->width, 280);
  EXPECT_FLOAT_EQ(slotHidden->height, 40);

  // A visible slot under a hidden ordinary layer keeps that ancestor alive too.
  auto* group = decoded->findNode<pagx::Layer>("hiddenGroup");
  ASSERT_TRUE(group != nullptr);
  EXPECT_FALSE(group->visible);
  auto* slotInHidden = decoded->findNode<pagx::Layer>("slot_inHidden");
  ASSERT_TRUE(slotInHidden != nullptr);
  EXPECT_TRUE(slotInHidden->role == pagx::LayerRole::Slot);
  EXPECT_TRUE(slotInHidden->visible);
  EXPECT_FLOAT_EQ(slotInHidden->width, 100);
  EXPECT_FLOAT_EQ(slotInHidden->height, 60);

  EXPECT_TRUE(decoded->findNode("hiddenPlain") == nullptr);
  EXPECT_EQ(decoded->layers.size(), 2u);

  auto scene = pagx::PAGScene::Make(decoded);
  ASSERT_TRUE(scene != nullptr);
  auto slots = scene->getLayersByRole(pagx::LayerRole::Slot);
  ASSERT_EQ(slots.size(), 2u);
  EXPECT_EQ(slots[0]->id(), "slot_hidden");
  EXPECT_EQ(slots[1]->id(), "slot_inHidden");
  EXPECT_FALSE(slots[0]->visible());
  EXPECT_TRUE(RectNear(scene->getGlobalLayoutBounds(slots[0]), 20, 56, 280, 40));
  EXPECT_TRUE(RectNear(scene->getGlobalLayoutBounds(slots[1]), 10, 150, 100, 60));
}

/**
 * Test case: role layers survive XML -> .pag -> decode -> XML with the same id, role, size and
 * position, whether they are positioned by constraints, sized by a flex layout or by opposite edges
 * that override an authored width, rotated, or placed inside a composition. The role is stored in
 * its own LayerRole tag that only role layers write.
 */
PAGX_TEST(PAGXLayerRoleTest, binary_roundtrip) {
  auto document = LoadLayerRoleSample("binary_roundtrip.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto path = OutputPath("binary_roundtrip.pag");
  ASSERT_TRUE(pagx::PAGExporter::ExportToPAG(document, path).success);
  pagx::PAGImportResult importResult = {};
  auto decoded = pagx::PAGImporter::LoadFromPAG(path, &importResult);
  ASSERT_TRUE(decoded != nullptr) << importResult.error;

  auto originalScene = pagx::PAGScene::Make(document);
  auto decodedScene = pagx::PAGScene::Make(decoded);
  ASSERT_TRUE(originalScene != nullptr);
  ASSERT_TRUE(decodedScene != nullptr);
  EXPECT_TRUE(SameRoleLayers(originalScene, decodedScene, pagx::LayerRole::Slot));
  EXPECT_TRUE(SameRoleLayers(originalScene, decodedScene, pagx::LayerRole::Hotspot));
  auto slots = decodedScene->getLayersByRole(pagx::LayerRole::Slot);
  ASSERT_EQ(slots.size(), 3u);
  EXPECT_EQ(slots[0]->id(), "slot_search");
  EXPECT_EQ(slots[1]->id(), "slot_footer");
  EXPECT_EQ(slots[2]->id(), "slot_badge");
  // The toolbar content width 344 minus two 32-wide items and two gaps of 8 leaves 264.
  EXPECT_TRUE(RectNear(decodedScene->getGlobalLayoutBounds(slots[0]), 48, 68, 264, 32));
  // Opposite edges override the authored width of 100, so the slot spans 360 - 2 * 16.
  EXPECT_TRUE(RectNear(decodedScene->getGlobalLayoutBounds(slots[1]), 16, 192, 328, 40));
  EXPECT_TRUE(RectNear(decodedScene->getGlobalLayoutBounds(slots[2]), 108, 138, 24, 24));
  auto hotspots = decodedScene->getLayersByRole(pagx::LayerRole::Hotspot);
  ASSERT_EQ(hotspots.size(), 3u);
  EXPECT_EQ(hotspots[0]->id(), "hs_close");
  EXPECT_EQ(hotspots[1]->id(), "hs_more");
  EXPECT_EQ(hotspots[2]->id(), "hs_rotated");

  // The hotspot's LayerBlock: LayerAttributes with x = 16, y = 8, width = 44 and height = 44, then
  // the LayerRole tag (code 368, one byte, Hotspot = 2) and End.
  auto bytes = ReadFileBytes(path);
  const std::vector<uint8_t> hotspotBlock = {
      0x1A, 0x58, 0x53, 0x58, 0x06, 0x30, 0x00, 0x00, 0x00, 0x80, 0x41, 0x00, 0x00, 0x00,
      0x41, 0x00, 0x00, 0x30, 0x42, 0x00, 0x00, 0x30, 0x42, 0x01, 0x5C, 0x02, 0x00, 0x00};
  EXPECT_TRUE(ContainsBytes(bytes, hotspotBlock));
  // The ordinary layer with the same box has no LayerRole tag.
  const std::vector<uint8_t> plainBlock = {0x17, 0x58, 0x53, 0x58, 0x06, 0x30, 0x00, 0x00, 0x00,
                                           0x80, 0x41, 0x00, 0x00, 0x00, 0x41, 0x00, 0x00, 0x30,
                                           0x42, 0x00, 0x00, 0x30, 0x42, 0x00, 0x00};
  EXPECT_TRUE(ContainsBytes(bytes, plainBlock));

  // Encoding the decoded document again reproduces the file byte for byte.
  auto reexportPath = OutputPath("binary_roundtrip_reexport.pag");
  ASSERT_TRUE(pagx::PAGExporter::ExportToPAG(decoded, reexportPath).success);
  EXPECT_TRUE(ReadFileBytes(reexportPath) == bytes);

  // The binary links a composition by reference and keeps no id for it, so name it the way the
  // exporter names id-less compositions before its own XML hop, letting the XML reference it.
  auto* cardInstance = decoded->findNode<pagx::Layer>("cardInstance");
  ASSERT_TRUE(cardInstance != nullptr && cardInstance->composition != nullptr);
  EXPECT_TRUE(cardInstance->composition->id.empty());
  cardInstance->composition->id = "card";
  auto reloaded = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*decoded));
  ASSERT_TRUE(reloaded != nullptr);
  ASSERT_TRUE(reloaded->errors.empty()) << reloaded->errors.front();
  reloaded->applyLayout();
  auto* reloadedDocument = reloaded.get();
  EXPECT_TRUE(HasRoleLayer(reloadedDocument, "hs_close", pagx::LayerRole::Hotspot, 16, 8, 44, 44));
  EXPECT_TRUE(HasRoleLayer(reloadedDocument, "slot_search", pagx::LayerRole::Slot, 48, 8, 264, 32));
  EXPECT_TRUE(HasRoleLayer(reloadedDocument, "hs_more", pagx::LayerRole::Hotspot, 320, 8, 32, 32));
  EXPECT_TRUE(
      HasRoleLayer(reloadedDocument, "hs_rotated", pagx::LayerRole::Hotspot, 200, 130, 80, 30));
  EXPECT_TRUE(
      HasRoleLayer(reloadedDocument, "slot_footer", pagx::LayerRole::Slot, 16, 192, 328, 40));
  EXPECT_TRUE(HasRoleLayer(reloadedDocument, "slot_badge", pagx::LayerRole::Slot, 88, 8, 24, 24));
  auto* closeFrame = reloaded->findNode<pagx::Layer>("closeFrame");
  ASSERT_TRUE(closeFrame != nullptr);
  EXPECT_TRUE(closeFrame->role == pagx::LayerRole::None);
  auto reloadedScene = pagx::PAGScene::Make(reloaded);
  ASSERT_TRUE(reloadedScene != nullptr);
  EXPECT_TRUE(SameRoleLayers(originalScene, reloadedScene, pagx::LayerRole::Slot));
  EXPECT_TRUE(SameRoleLayers(originalScene, reloadedScene, pagx::LayerRole::Hotspot));
}

/**
 * Test case: a decoder that does not know the LayerRole tag skips it by its length like any
 * unknown tag. The file loads without errors, and every role layer comes back as an ordinary empty
 * layer with its id, size and transform; only the role is lost.
 */
PAGX_TEST(PAGXLayerRoleTest, old_decoder_skip) {
  auto document = LoadLayerRoleSample("binary_roundtrip.pagx");
  ASSERT_TRUE(document != nullptr);
  auto path = OutputPath("old_decoder_skip.pag");
  ASSERT_TRUE(pagx::PAGExporter::ExportToPAG(document, path).success);

  pagx::PAGImporter::SkipLayerRoleTag = true;
  pagx::PAGImportResult oldResult = {};
  auto oldDecoded = pagx::PAGImporter::LoadFromPAG(path, &oldResult);
  pagx::PAGImporter::SkipLayerRoleTag = false;
  ASSERT_TRUE(oldDecoded != nullptr) << oldResult.error;
  EXPECT_TRUE(oldResult.success);
  EXPECT_TRUE(oldResult.error.empty());

  auto decoded = pagx::PAGImporter::LoadFromPAG(path);
  ASSERT_TRUE(decoded != nullptr);
  ASSERT_EQ(oldDecoded->layers.size(), decoded->layers.size());
  for (size_t i = 0; i < decoded->layers.size(); i++) {
    EXPECT_EQ(oldDecoded->layers[i]->id, decoded->layers[i]->id);
  }

  std::vector<std::string> roleIds = {"hs_close",   "slot_search", "hs_more",
                                      "hs_rotated", "slot_footer", "slot_badge"};
  for (const auto& id : roleIds) {
    auto* layer = decoded->findNode<pagx::Layer>(id);
    auto* oldLayer = oldDecoded->findNode<pagx::Layer>(id);
    ASSERT_TRUE(layer != nullptr && oldLayer != nullptr) << id;
    EXPECT_TRUE(layer->role != pagx::LayerRole::None) << id;
    EXPECT_TRUE(oldLayer->role == pagx::LayerRole::None) << id;
    EXPECT_EQ(oldLayer->x, layer->x) << id;
    EXPECT_EQ(oldLayer->y, layer->y) << id;
    EXPECT_EQ(oldLayer->width, layer->width) << id;
    EXPECT_EQ(oldLayer->height, layer->height) << id;
  }
  // LayerTransform precedes the skipped tag, and the inline composition follows its layer.
  EXPECT_FLOAT_EQ(oldDecoded->findNode<pagx::Layer>("hs_rotated")->rotation, 30);
  EXPECT_TRUE(oldDecoded->findNode("cardBackground") != nullptr);

  auto scene = pagx::PAGScene::Make(oldDecoded);
  ASSERT_TRUE(scene != nullptr);
  EXPECT_TRUE(scene->getLayersByRole(pagx::LayerRole::Slot).empty());
  EXPECT_TRUE(scene->getLayersByRole(pagx::LayerRole::Hotspot).empty());
}

/**
 * Test case: verify reports every kind of content on a role layer as an error on that layer's line:
 * vector contents, child layers, a composition reference, layer styles, filters and a mask. An
 * empty role layer next to them is not reported.
 */
PAGX_TEST(PAGXLayerRoleTest, role_has_content) {
  auto result = VerifySample("role_has_content.pagx");
  EXPECT_NE(result.exitCode, 0);
  EXPECT_TRUE(ReportsLine(result.text, ".pagx:2: ROLE_HAS_CONTENT: hotspot layer \"hs_shape\"",
                          {"vector contents"}));
  EXPECT_TRUE(ReportsLine(result.text, ".pagx:6: ROLE_HAS_CONTENT: slot layer \"slot_child\"",
                          {"child layers"}));
  EXPECT_TRUE(ReportsLine(result.text,
                          ".pagx:12: ROLE_HAS_CONTENT: hotspot layer \"hs_composition\"",
                          {"composition"}));
  EXPECT_TRUE(ReportsLine(result.text, ".pagx:13: ROLE_HAS_CONTENT: slot layer \"slot_styled\"",
                          {"layer styles"}));
  EXPECT_TRUE(ReportsLine(result.text, ".pagx:16: ROLE_HAS_CONTENT: hotspot layer \"hs_filtered\"",
                          {"filters"}));
  EXPECT_TRUE(
      ReportsLine(result.text, ".pagx:23: ROLE_HAS_CONTENT: slot layer \"slot_masked\"", {"mask"}));
  EXPECT_EQ(CountOccurrences(result.text, "ROLE_HAS_CONTENT"), 6u) << result.text;
  EXPECT_EQ(result.text.find("hs_clean"), std::string::npos) << result.text;
}

/**
 * Test case: the builders ignore whatever a non-conforming role layer carries, in the static build
 * used by `pagx render` and in the runtime scene: the shape, the child layer and the composition
 * on role layers are not drawn, while an ordinary layer next to them is. At runtime the role layer
 * instantiates neither its child layers nor its composition, and still answers role queries.
 */
PAGX_TEST(PAGXLayerRoleTest, role_content_ignored) {
  auto bitmap = RenderBitmap({"render", SamplePath("role_has_content.pagx")});
  ASSERT_FALSE(bitmap.isEmpty());
  EXPECT_EQ(bitmap.getColor(50, 30).alpha, 0.0f);
  EXPECT_EQ(bitmap.getColor(150, 30).alpha, 0.0f);
  EXPECT_EQ(bitmap.getColor(250, 30).alpha, 0.0f);
  auto reference = bitmap.getColor(150, 150);
  EXPECT_EQ(reference.alpha, 1.0f);
  EXPECT_EQ(reference.blue, 1.0f);

  auto document = LoadLayerRoleSample("role_has_content.pagx");
  ASSERT_TRUE(document != nullptr);
  auto scene = pagx::PAGScene::Make(document);
  ASSERT_TRUE(scene != nullptr);
  auto pixels = DrawScene(scene, 300, 200);
  ASSERT_FALSE(pixels.empty());
  EXPECT_TRUE(PixelIs(pixels, 300, 50, 30, 0, 0, 0, 0));
  EXPECT_TRUE(PixelIs(pixels, 300, 150, 30, 0, 0, 0, 0));
  EXPECT_TRUE(PixelIs(pixels, 300, 250, 30, 0, 0, 0, 0));
  EXPECT_TRUE(PixelIs(pixels, 300, 150, 150, 0, 0, 255, 255));

  auto root = scene->rootComposition();
  EXPECT_TRUE(FindPAGLayer(root, "slotChildContent") == nullptr);
  EXPECT_TRUE(FindPAGLayer(root, "badgeBackground") == nullptr);
  auto compositionHotspot = FindPAGLayer(root, "hs_composition");
  ASSERT_TRUE(compositionHotspot != nullptr);
  EXPECT_TRUE(compositionHotspot->layerType() == pagx::LayerType::Layer);
  EXPECT_TRUE(compositionHotspot->getChildren().empty());
  EXPECT_TRUE(scene->getLayersUnderPoint(50, 30).empty());

  auto hotspots = scene->getLayersByRole(pagx::LayerRole::Hotspot);
  ASSERT_EQ(hotspots.size(), 4u);
  EXPECT_EQ(hotspots[0]->id(), "hs_shape");
  EXPECT_EQ(hotspots[1]->id(), "hs_composition");
  EXPECT_EQ(hotspots[2]->id(), "hs_filtered");
  EXPECT_EQ(hotspots[3]->id(), "hs_clean");
  EXPECT_EQ(scene->getLayersByRole(pagx::LayerRole::Slot).size(), 3u);
  EXPECT_EQ(HitHotspotId(scene, 250, 30), "hs_composition");
}

/**
 * Test case: a role layer whose layout leaves its width or height at zero is an error, whether no
 * size input was given at all, a vertical layout stretches only its width, or a zero width is
 * authored. Sizes from a percentage, an authored height or opposite edges pass, and the generic
 * empty-layer hint is not raised for role layers, which are empty by definition.
 */
PAGX_TEST(PAGXLayerRoleTest, role_no_size) {
  auto result = VerifySample("role_no_size.pagx");
  EXPECT_NE(result.exitCode, 0);
  EXPECT_TRUE(
      ReportsLine(result.text, ".pagx:2: ROLE_NO_SIZE: hotspot layer \"hs_noSize\"", {"0x0"}));
  EXPECT_TRUE(
      ReportsLine(result.text, ".pagx:4: ROLE_NO_SIZE: slot layer \"slot_noHeight\"", {"200x0"}));
  EXPECT_TRUE(
      ReportsLine(result.text, ".pagx:7: ROLE_NO_SIZE: hotspot layer \"hs_zeroWidth\"", {"0x40"}));
  EXPECT_EQ(CountOccurrences(result.text, "ROLE_NO_SIZE"), 3u) << result.text;
  EXPECT_EQ(result.text.find("empty Layer"), std::string::npos) << result.text;
}

/**
 * Test case: role layer ids must be unique across the whole scene. Two root layers sharing an id,
 * one composition instanced twice, and an id reused inside an external sub-document are each
 * reported once; ids that occur once, including inside the sub-document, are not.
 */
PAGX_TEST(PAGXLayerRoleTest, role_id_dup) {
  auto result = VerifySample("role_id_dup.pagx");
  EXPECT_NE(result.exitCode, 0);
  EXPECT_TRUE(ReportsLine(result.text, "ROLE_ID_DUPLICATE: hotspot layer \"hs_dup\"", {"2 uses"}));
  EXPECT_TRUE(ReportsLine(result.text, ".pagx:15: ROLE_ID_DUPLICATE: hotspot layer \"hs_item\"",
                          {"2 uses"}));
  EXPECT_TRUE(ReportsLine(result.text, ".pagx:6,7: ROLE_ID_DUPLICATE: hotspot layer \"hs_shared\"",
                          {"2 uses"}));
  EXPECT_EQ(CountOccurrences(result.text, "ROLE_ID_DUPLICATE"), 3u) << result.text;
  EXPECT_EQ(result.text.find("hs_unique"), std::string::npos) << result.text;
  EXPECT_EQ(result.text.find("hs_childOnly"), std::string::npos) << result.text;
  // The external sub-document is loaded, so the layer instantiating it is not empty.
  EXPECT_EQ(result.text.find("empty Layer"), std::string::npos) << result.text;
}

/**
 * Test case: a role layer without an id is an error, because hosts look role layers up by id.
 */
PAGX_TEST(PAGXLayerRoleTest, role_id_missing) {
  auto result = VerifySample("role_id_missing.pagx");
  EXPECT_NE(result.exitCode, 0);
  EXPECT_TRUE(ReportsLine(result.text, ".pagx:2: ROLE_ID_MISSING: hotspot layer has no id", {}));
  EXPECT_EQ(CountOccurrences(result.text, "ROLE_ID_MISSING"), 1u) << result.text;
}

/**
 * Test case: drawing attributes on a role layer have no effect and are reported as a warning that
 * names them, without failing verification.
 */
PAGX_TEST(PAGXLayerRoleTest, role_ignored_attr) {
  auto result = VerifySample("role_ignored_attr.pagx");
  EXPECT_EQ(result.exitCode, 0) << result.text;
  EXPECT_TRUE(ReportsLine(result.text,
                          "pagx verify: warning: line 2: ROLE_IGNORED_ATTR: hotspot layer "
                          "\"hs_faded\"",
                          {"alpha", "blendMode"}));
  EXPECT_TRUE(ReportsLine(result.text,
                          "pagx verify: warning: line 3: ROLE_IGNORED_ATTR: slot layer "
                          "\"slot_clipped\"",
                          {"clipToBounds", "antiAlias"}));
  // Layout derives a scrollRect from clipToBounds; only an authored one is named.
  EXPECT_EQ(FindLine(result.text, "\"slot_clipped\"").find("scrollRect"), std::string::npos);
  EXPECT_TRUE(ReportsLine(result.text,
                          "pagx verify: warning: line 5: ROLE_IGNORED_ATTR: slot layer "
                          "\"slot_scrolled\"",
                          {"scrollRect"}));
  EXPECT_EQ(CountOccurrences(result.text, "ROLE_IGNORED_ATTR"), 3u) << result.text;
}

/**
 * Test case: a slot rotated by itself, under a non-uniformly scaled ancestor, or inside a skewed
 * composition instance is reported as a warning. A uniformly scaled slot and a rotated hotspot are
 * not, since a native view can still be laid over them.
 */
PAGX_TEST(PAGXLayerRoleTest, slot_transformed) {
  auto result = VerifySample("slot_transformed.pagx");
  EXPECT_EQ(result.exitCode, 0) << result.text;
  EXPECT_TRUE(ReportsLine(
      result.text, "pagx verify: warning: line 2: SLOT_TRANSFORMED: slot layer \"slot_rotated\"",
      {}));
  EXPECT_TRUE(ReportsLine(
      result.text,
      "pagx verify: warning: line 4: SLOT_TRANSFORMED: slot layer \"slot_inStretched\"", {}));
  EXPECT_TRUE(ReportsLine(
      result.text, "pagx verify: warning: line 13: SLOT_TRANSFORMED: slot layer \"slot_inCard\"",
      {}));
  EXPECT_EQ(CountOccurrences(result.text, "SLOT_TRANSFORMED"), 3u) << result.text;
}

/**
 * Test case: documents that use slots and hotspots as specified pass verify without any role
 * diagnostic or warning.
 */
PAGX_TEST(PAGXLayerRoleTest, role_verify_clean) {
  const std::vector<std::string> samples = {
      "slot_in_vertical_layout.pagx", "slot_percent_width.pagx", "slot_hidden_export.pagx",
      "hotspot_over_text.pagx",       "hotspot_order.pagx",      "hotspot_hidden_ancestor.pagx",
      "hotspot_rotated.pagx",         "hotspot_animated.pagx",   "zoom_offset.pagx"};
  for (const auto& sample : samples) {
    auto result = VerifySample(sample);
    EXPECT_EQ(result.exitCode, 0) << sample << ":\n" << result.text;
    EXPECT_EQ(result.text.find("ROLE_"), std::string::npos) << sample << ":\n" << result.text;
    EXPECT_EQ(result.text.find("SLOT_"), std::string::npos) << sample << ":\n" << result.text;
  }
}

/**
 * Test case: a DataBind from an image ViewModel property to an ImagePattern's image channel passes
 * verify and drives the pattern at runtime. The channel table lists the channel as bindable only:
 * keyframes cannot drive it and it needs no layout pass. On the document it reads back the
 * referenced Image resource by id.
 */
PAGX_TEST(PAGXLayerRoleTest, image_channel_verify) {
  auto result = VerifySample("image_channel_verify.pagx");
  EXPECT_EQ(result.exitCode, 0) << result.text;
  EXPECT_TRUE(result.text.empty()) << result.text;

  EXPECT_TRUE(pagx::ChannelExists(pagx::NodeType::ImagePattern, "image"));
  EXPECT_FALSE(pagx::IsAnimatableChannel(pagx::NodeType::ImagePattern, "image"));
  EXPECT_FALSE(pagx::RequiresLayout(pagx::NodeType::ImagePattern, "image"));

  auto document = LoadLayerRoleSample("image_channel_verify.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto* pattern = document->findNode<pagx::ImagePattern>("photoPattern");
  ASSERT_TRUE(pattern != nullptr);
  pagx::KeyValue value = {};
  ASSERT_TRUE(pagx::GetNodeChannel(pattern, "image", &value));
  auto* imageRef = std::get_if<pagx::ImageRef>(&value);
  ASSERT_TRUE(imageRef != nullptr);
  EXPECT_EQ(imageRef->id, "redImage");

  // The authored pattern image is red; the bound ViewModel default replaces it with blue.
  auto scene = pagx::PAGScene::Make(document);
  ASSERT_TRUE(scene != nullptr);
  auto pixels = DrawScene(scene, 100, 100);
  ASSERT_FALSE(pixels.empty());
  EXPECT_TRUE(PixelIs(pixels, 100, 50, 50, 0, 0, 255, 255));
}

/**
 * Test case: a hotspot appended at the end of an auto-layout root outside the layout flow keeps its
 * role and rectangle through export to .pag, and `pagx layout` reports both, as JSON and as XML.
 * The hotspot covers the icon and the title, grown to 44 high. Its constraints resolve inside the
 * root's padded content box, so left 0 and top 17 put it at (16, 33). Layers without a role carry
 * no role field.
 */
PAGX_TEST(PAGXLayerRoleTest, hotspot_expand_pag_layout) {
  auto sourcePath = SamplePath("hotspot_expand.pagx");
  auto sourceNodes = LayoutJsonNodes(sourcePath);
  auto* sourceHotspot = FindJsonNode(sourceNodes, "hs_openDetail_coupon");
  ASSERT_TRUE(sourceHotspot != nullptr);
  EXPECT_EQ(sourceHotspot->value("role", ""), "hotspot");
  EXPECT_TRUE(JsonBoundsNear(*sourceHotspot, 16, 33, 172, 44));

  auto document = LoadLayerRoleSample("hotspot_expand.pagx");
  ASSERT_TRUE(document != nullptr);
  auto pagPath = OutputPath("hotspot_expand.pag");
  ASSERT_TRUE(pagx::PAGExporter::ExportToPAG(document, pagPath).success);
  auto nodes = LayoutJsonNodes(pagPath);
  auto* hotspot = FindJsonNode(nodes, "hs_openDetail_coupon");
  ASSERT_TRUE(hotspot != nullptr);
  EXPECT_EQ(hotspot->value("role", ""), "hotspot");
  EXPECT_TRUE(JsonBoundsNear(*hotspot, 16, 33, 172, 44));
  auto* title = FindJsonNode(nodes, "title");
  ASSERT_TRUE(title != nullptr);
  EXPECT_FALSE(title->contains("role"));
  EXPECT_TRUE(JsonBoundsNear(*title, 68, 50, 120, 20));

  auto xml = LayoutText({"layout", pagPath});
  EXPECT_NE(xml.find("id=\"hs_openDetail_coupon\" role=\"hotspot\""), std::string::npos) << xml;
  EXPECT_EQ(CountOccurrences(xml, "role="), 1u) << xml;
}

/**
 * Test case: a slot rewritten in place in the middle of a horizontal row keeps the row's flow: the
 * next sibling stays where a same-sized content layer would put it, and after export to .pag the
 * slot still reports its role and rectangle through `pagx layout --json`.
 */
PAGX_TEST(PAGXLayerRoleTest, slot_in_row_pag_layout) {
  auto document = LoadLayerRoleSample("slot_in_row.pagx");
  ASSERT_TRUE(document != nullptr);
  auto pagPath = OutputPath("slot_in_row.pag");
  ASSERT_TRUE(pagx::PAGExporter::ExportToPAG(document, pagPath).success);
  auto nodes = LayoutJsonNodes(pagPath);
  auto* slot = FindJsonNode(nodes, "slot_nickname");
  ASSERT_TRUE(slot != nullptr);
  EXPECT_EQ(slot->value("role", ""), "slot");
  // Padding 12, a 40-wide avatar and a gap of 8 put the slot at x = 60, centered in the 64 row.
  EXPECT_TRUE(JsonBoundsNear(*slot, 60, 20, 160, 24));
  auto* badge = FindJsonNode(nodes, "badge");
  ASSERT_TRUE(badge != nullptr);
  EXPECT_TRUE(JsonBoundsNear(*badge, 228, 22, 48, 20));
}

/**
 * Test case: `pagx render --show-roles` fills slot rectangles in translucent blue and outlines every
 * visible hotspot in red, including a rotated one and one inside a composition instance, while a
 * hotspot under a hidden ancestor is left out. Scoped to a layer with --id, it keeps the overlay of
 * the role layers under that layer.
 */
PAGX_TEST(PAGXLayerRoleTest, show_roles) {
  auto path = SamplePath("show_roles.pagx");
  auto overlay = RenderBitmap({"render", "--show-roles", "--scale", "2", path});
  ASSERT_FALSE(overlay.isEmpty());
  tgfx::Pixmap overlayPixels(overlay);
  EXPECT_TRUE(Baseline::Compare(overlayPixels, "PAGXLayerRoleTest/show_roles"));

  auto plain = RenderBitmap({"render", path});
  auto marked = RenderBitmap({"render", "--show-roles", path});
  ASSERT_FALSE(plain.isEmpty());
  ASSERT_FALSE(marked.isEmpty());
  EXPECT_EQ(marked.width(), plain.width());
  EXPECT_EQ(marked.height(), plain.height());
  // Inside the slot the white card turns blue.
  auto slotPlain = plain.getColor(146, 52);
  auto slotMarked = marked.getColor(146, 52);
  EXPECT_EQ(slotPlain.blue, slotPlain.red);
  EXPECT_GT(slotMarked.blue, slotMarked.red + 0.2f);
  // The outlines of the card hotspot and of the hotspot inside the composition instance are red.
  EXPECT_TRUE(IsRed(marked.getColor(20, 60)));
  EXPECT_TRUE(IsRed(marked.getColor(174, 120)));
  EXPECT_FALSE(IsRed(plain.getColor(174, 120)));
  // The hotspot under the hidden group is not outlined.
  EXPECT_TRUE(SameColor(marked.getColor(110, 120), plain.getColor(110, 120)));
  EXPECT_TRUE(SameColor(marked.getColor(130, 100), plain.getColor(130, 100)));

  auto card = RenderBitmap({"render", "--show-roles", "--id", "card", path});
  ASSERT_FALSE(card.isEmpty());
  EXPECT_EQ(card.width(), 200);
  EXPECT_EQ(card.height(), 64);
  auto cardSlot = card.getColor(126, 32);
  EXPECT_GT(cardSlot.blue, cardSlot.red + 0.2f);
  EXPECT_TRUE(IsRed(card.getColor(0, 40)));

  EXPECT_NE(CallRun(pagx::cli::RunRender, {"render", "--show-roles", "--time", "0", path}), 0);
  EXPECT_NE(CallRun(pagx::cli::RunRender, {"render", "--show-roles", "--legacy", path}), 0);
}

}  // namespace pag
