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

#include "base/PAGTest.h"
#include "pagx/PAGLayer.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXImporter.h"
#include "pagx/nodes/Layer.h"
#include "pagx/types/LayerRole.h"
#include "utils/ProjectPath.h"

namespace pag {

static std::shared_ptr<pagx::PAGXDocument> LoadLayerRoleSample(const std::string& name) {
  return pagx::PAGXImporter::FromFile(ProjectPath::Absolute("resources/pagx/layer_role/" + name));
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

}  // namespace pag
