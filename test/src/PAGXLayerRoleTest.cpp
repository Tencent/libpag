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

#include <cmath>
#include "base/PAGTest.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGDisplayOptions.h"
#include "pagx/PAGLayer.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXImporter.h"
#include "pagx/nodes/Layer.h"
#include "pagx/types/Data.h"
#include "pagx/types/LayerRole.h"
#include "tgfx/core/Data.h"
#include "utils/ProjectPath.h"

namespace pag {

static constexpr float RECT_TOLERANCE = 0.001f;

static std::shared_ptr<pagx::PAGXDocument> LoadLayerRoleSample(const std::string& name) {
  return pagx::PAGXImporter::FromFile(ProjectPath::Absolute("resources/pagx/layer_role/" + name));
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

}  // namespace pag
