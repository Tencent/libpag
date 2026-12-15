/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2021 Tencent. All rights reserved.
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

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wdeprecated-literal-operator"
#include "nlohmann/json.hpp"
#pragma clang diagnostic pop
#include "utils/TestUtils.h"

namespace pag {
using nlohmann::json;
using namespace tgfx;

/**
 * 用例描述: PAGPlayer setComposition基础功能
 */
PAG_TEST(PAGPlayerTest, setComposition) {
  PAG_SETUP(TestPAGSurface, TestPAGPlayer, TestPAGFile);
  TestPAGPlayer->setComposition(nullptr);
  ASSERT_EQ(TestPAGPlayer->getComposition(), nullptr);
  auto container = PAGComposition::Make(720, 1080);
  TestPAGPlayer->setComposition(container);
  ASSERT_NE(TestPAGPlayer->getComposition(), nullptr);
}

/**
 * Player duration follows in-place file edits without requiring a flush.
 */
PAG_TEST(PAGPlayerTest, durationAfterFileEdits) {
  PAGPlayer player;
  EXPECT_EQ(player.duration(), 0);
  auto file = LoadPAGFile("resources/apitest/test.pag");
  ASSERT_NE(file, nullptr);
  ASSERT_EQ(file->frameRate(), 25);
  player.setComposition(file);
  EXPECT_EQ(player.duration(), 10000000);
  file->setDuration(2000000);
  EXPECT_EQ(player.duration(), 2000000);
  file->setDuration(3000000);
  EXPECT_EQ(player.duration(), 3000000);
  file->setStartTime(1000000);
  EXPECT_EQ(player.duration(), 3000000);
  file->setDuration(0);
  EXPECT_EQ(player.duration(), 10000000);
  file->setDuration(2000000);
  file->setDuration(-1);
  EXPECT_EQ(player.duration(), 10000000);
  file->setDuration(2030000);
  EXPECT_EQ(player.duration(), 2000000);
  player.setComposition(nullptr);
  EXPECT_EQ(player.duration(), 0);
}

/**
 * Dynamic roots publish zero-to-positive transitions and layer removals immediately.
 */
PAG_TEST(PAGPlayerTest, durationAfterDynamicEdits) {
  PAGPlayer player;
  auto root = PAGComposition::Make(100, 100);
  auto solid = PAGSolidLayer::Make(1000000, 100, 100, Red);
  ASSERT_TRUE(root->addLayer(solid));
  player.setComposition(root);
  EXPECT_EQ(player.duration(), 1000000);
  EXPECT_EQ(root->removeLayer(solid), solid);
  EXPECT_EQ(player.duration(), 0);
  ASSERT_TRUE(root->addLayer(solid));
  EXPECT_EQ(player.duration(), 1000000);
  solid->setStartTime(2000000);
  EXPECT_EQ(player.duration(), 3000000);
  root->removeAllLayers();
  EXPECT_EQ(player.duration(), 0);
  ASSERT_TRUE(root->addLayer(solid));
  EXPECT_EQ(player.duration(), 3000000);
}

/**
 * Nested dynamic timelines propagate child edits, but a root start time is not its duration.
 */
PAG_TEST(PAGPlayerTest, durationAfterNestedEdits) {
  PAGPlayer player;
  auto root = PAGComposition::Make(100, 100);
  auto nested = PAGComposition::Make(100, 100);
  auto solid = PAGSolidLayer::Make(1000000, 100, 100, Red);
  ASSERT_TRUE(nested->addLayer(solid));
  ASSERT_TRUE(root->addLayer(nested));
  player.setComposition(root);
  EXPECT_EQ(player.duration(), 1000000);
  solid->setStartTime(2000000);
  EXPECT_EQ(player.duration(), 3000000);
  nested->setStartTime(1000000);
  EXPECT_EQ(player.duration(), 4000000);
  root->setStartTime(5000000);
  EXPECT_EQ(player.duration(), 4000000);
  EXPECT_EQ(root->removeLayer(nested), nested);
  EXPECT_EQ(player.duration(), 0);
  ASSERT_TRUE(root->addLayer(nested));
  EXPECT_EQ(player.duration(), 4000000);
  EXPECT_EQ(nested->removeLayer(solid), solid);
  EXPECT_EQ(player.duration(), 1000000);
  nested->setStartTime(0);
  EXPECT_EQ(player.duration(), 0);
  ASSERT_TRUE(nested->addLayer(solid));
  EXPECT_EQ(player.duration(), 3000000);
}

/**
 * Moving a root between players and parent compositions updates both stages.
 */
PAG_TEST(PAGPlayerTest, durationAfterTransfers) {
  PAGPlayer firstPlayer;
  PAGPlayer secondPlayer;
  auto root = PAGComposition::Make(100, 100);
  auto solid = PAGSolidLayer::Make(1000000, 100, 100, Red);
  ASSERT_TRUE(root->addLayer(solid));
  firstPlayer.setComposition(root);
  EXPECT_EQ(firstPlayer.duration(), 1000000);
  secondPlayer.setComposition(root);
  EXPECT_EQ(firstPlayer.duration(), 0);
  EXPECT_EQ(secondPlayer.duration(), 1000000);
  auto parent = PAGComposition::Make(100, 100);
  ASSERT_TRUE(parent->addLayer(root));
  EXPECT_EQ(secondPlayer.duration(), 0);
  firstPlayer.setComposition(parent);
  EXPECT_EQ(firstPlayer.duration(), 1000000);
  root->setStartTime(1000000);
  EXPECT_EQ(firstPlayer.duration(), 2000000);
  secondPlayer.setComposition(root);
  EXPECT_EQ(firstPlayer.duration(), 0);
  EXPECT_EQ(secondPlayer.duration(), 1000000);
  auto stage = root->parent();
  ASSERT_NE(stage, nullptr);
  EXPECT_EQ(stage->removeLayer(root), root);
  EXPECT_EQ(secondPlayer.duration(), 0);
  secondPlayer.setComposition(root);
  EXPECT_EQ(secondPlayer.duration(), 1000000);
  secondPlayer.setComposition(nullptr);
  EXPECT_EQ(secondPlayer.duration(), 0);
}

/**
 * The first root determines duration even when stage duration is unchanged or layers reorder.
 */
PAG_TEST(PAGPlayerTest, durationAfterStageRootChanges) {
  PAGPlayer player;
  auto first = PAGComposition::Make(100, 100);
  auto second = PAGComposition::Make(100, 100);
  auto firstSolid = PAGSolidLayer::Make(1000000, 100, 100, Red);
  auto secondSolid = PAGSolidLayer::Make(3000000, 100, 100, Red);
  ASSERT_TRUE(first->addLayer(firstSolid));
  ASSERT_TRUE(second->addLayer(secondSolid));
  player.setComposition(first);
  auto stage = first->parent();
  ASSERT_NE(stage, nullptr);
  ASSERT_TRUE(stage->addLayer(second));
  EXPECT_EQ(player.duration(), 1000000);
  auto longerSolid = PAGSolidLayer::Make(2000000, 100, 100, Red);
  ASSERT_TRUE(first->addLayer(longerSolid));
  EXPECT_EQ(player.duration(), 2000000);
  EXPECT_EQ(first->removeLayer(longerSolid), longerSolid);
  EXPECT_EQ(player.duration(), 1000000);
  stage->swapLayer(first, second);
  EXPECT_EQ(player.duration(), 3000000);
  stage->setLayerIndex(first, 0);
  EXPECT_EQ(player.duration(), 1000000);
  ASSERT_TRUE(stage->addLayer(first));
  EXPECT_EQ(player.duration(), 3000000);
  ASSERT_TRUE(stage->addLayerAt(first, 0));
  EXPECT_EQ(player.duration(), 1000000);
  stage->swapLayerAt(0, 1);
  EXPECT_EQ(player.duration(), 3000000);
  auto nonComposition = PAGSolidLayer::Make(4000000, 100, 100, Red);
  ASSERT_TRUE(stage->addLayerAt(nonComposition, 0));
  EXPECT_EQ(player.duration(), 0);
  EXPECT_EQ(stage->removeLayerAt(0), nonComposition);
  EXPECT_EQ(player.duration(), 3000000);
  EXPECT_EQ(stage->removeLayer(second), second);
  EXPECT_EQ(player.duration(), 1000000);
  stage->removeAllLayers();
  EXPECT_EQ(player.duration(), 0);
}

namespace {
class DurationTestPlayer : public PAGPlayer {
 public:
  std::shared_ptr<std::mutex> getRootLocker() {
    return rootLocker;
  }
};

class DurationProbeComposition : public PAGComposition {
 public:
  static std::shared_ptr<DurationProbeComposition> Make(PAGPlayer* player) {
    auto composition =
        std::shared_ptr<DurationProbeComposition>(new DurationProbeComposition(player));
    composition->weakThis = composition;
    return composition;
  }

  int64_t durationOnAdd = -1;
  int64_t durationOnRemove = -1;

 protected:
  void onAddToStage(PAGStage* pagStage) override {
    durationOnAdd = player->duration();
    PAGComposition::onAddToStage(pagStage);
  }

  void onRemoveFromStage() override {
    durationOnRemove = player->duration();
    PAGComposition::onRemoveFromStage();
  }

 private:
  PAGPlayer* player;

  explicit DurationProbeComposition(PAGPlayer* player) : PAGComposition(100, 100), player(player) {
  }
};

struct DurationQueryState {
  std::mutex mutex;
  std::condition_variable condition;
  bool started = false;
  bool completed = false;
  int64_t duration = 0;
};

void QueryPlayerDuration(PAGPlayer* player, DurationQueryState* state) {
  {
    std::lock_guard<std::mutex> stateLock(state->mutex);
    state->started = true;
    state->condition.notify_all();
  }
  auto duration = player->duration();
  std::lock_guard<std::mutex> stateLock(state->mutex);
  state->duration = duration;
  state->completed = true;
  state->condition.notify_all();
}

struct DurationReadState {
  std::atomic<bool> stop = false;
  std::atomic<int> reads = 0;
  int invalidReads = 0;
};

void ObservePlayerDuration(PAGPlayer* player, DurationReadState* state) {
  while (!state->stop.load()) {
    auto duration = player->duration();
    if (duration != 1000000 && duration != 3000000) {
      state->invalidReads++;
    }
    state->reads++;
  }
}
}  // namespace

/**
 * Public duration completes while another thread still owns rootLocker on every compiler.
 */
PAG_TEST(PAGPlayerTest, durationDoesNotWaitForRootLock) {
  DurationTestPlayer player;
  auto root = PAGComposition::Make(100, 100);
  auto solid = PAGSolidLayer::Make(1000000, 100, 100, Red);
  ASSERT_TRUE(root->addLayer(solid));
  player.setComposition(root);
  DurationQueryState state;
  std::unique_lock<std::mutex> rootLock(*player.getRootLocker());
  std::thread worker(QueryPlayerDuration, &player, &state);
  bool started = false;
  bool completedWhileLocked = false;
  {
    std::unique_lock<std::mutex> stateLock(state.mutex);
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!state.started) {
      if (state.condition.wait_until(stateLock, deadline) == std::cv_status::timeout) {
        break;
      }
    }
    started = state.started;
    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (started && !state.completed) {
      if (state.condition.wait_until(stateLock, deadline) == std::cv_status::timeout) {
        break;
      }
    }
    completedWhileLocked = state.completed;
  }
  rootLock.unlock();
  worker.join();
  EXPECT_TRUE(started);
  EXPECT_TRUE(completedWhileLocked);
  EXPECT_EQ(state.duration, 1000000);
}

/**
 * Removing and attaching roots during replacement preserves the previous published duration.
 */
PAG_TEST(PAGPlayerTest, durationPublishesAfterCompositionReplacement) {
  PAGPlayer player;
  auto first = DurationProbeComposition::Make(&player);
  auto second = DurationProbeComposition::Make(&player);
  ASSERT_TRUE(first->addLayer(PAGSolidLayer::Make(1000000, 100, 100, Red)));
  ASSERT_TRUE(second->addLayer(PAGSolidLayer::Make(3000000, 100, 100, Red)));
  player.setComposition(first);
  EXPECT_EQ(first->durationOnAdd, 0);
  EXPECT_EQ(player.duration(), 1000000);
  player.setComposition(second);
  EXPECT_EQ(first->durationOnRemove, 1000000);
  EXPECT_EQ(second->durationOnAdd, 1000000);
  EXPECT_EQ(player.duration(), 3000000);
  player.setComposition(nullptr);
  EXPECT_EQ(second->durationOnRemove, 3000000);
  EXPECT_EQ(player.duration(), 0);
}

/**
 * Concurrent readers see complete root durations while roots are replaced and edited.
 */
PAG_TEST(PAGPlayerTest, durationDuringConcurrentEdits) {
  PAGPlayer player;
  auto first = PAGComposition::Make(100, 100);
  auto second = PAGComposition::Make(100, 100);
  auto firstSolid = PAGSolidLayer::Make(1000000, 100, 100, Red);
  auto secondSolid = PAGSolidLayer::Make(3000000, 100, 100, Red);
  ASSERT_TRUE(first->addLayer(firstSolid));
  ASSERT_TRUE(second->addLayer(secondSolid));
  player.setComposition(first);
  DurationReadState state;
  std::thread worker(ObservePlayerDuration, &player, &state);
  auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (state.reads.load() == 0 && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::yield();
  }
  for (int index = 0; index < 1000; index++) {
    player.setComposition(second);
    secondSolid->setStartTime(-2000000);
    secondSolid->setStartTime(0);
    player.setComposition(first);
    firstSolid->setStartTime(2000000);
    firstSolid->setStartTime(0);
  }
  state.stop = true;
  worker.join();
  EXPECT_GT(state.reads.load(), 0);
  EXPECT_EQ(state.invalidReads, 0);
  EXPECT_EQ(player.duration(), 1000000);
}

/**
 * Root duration retains frame conversion semantics when child frame rates differ.
 */
PAG_TEST(PAGPlayerTest, durationAfterMixedFrameRateEdits) {
  PAGPlayer player;
  auto root = PAGComposition::Make(100, 100);
  auto file = LoadPAGFile("resources/apitest/test.pag");
  ASSERT_NE(file, nullptr);
  ASSERT_EQ(file->frameRate(), 25);
  auto solid = PAGSolidLayer::Make(1000000, 100, 100, Red);
  ASSERT_EQ(solid->frameRate(), 60);
  ASSERT_TRUE(root->addLayer(file));
  ASSERT_TRUE(root->addLayer(solid));
  player.setComposition(root);
  file->setDuration(2030000);
  EXPECT_EQ(file->duration(), 2000000);
  EXPECT_EQ(player.duration(), root->duration());
  EXPECT_EQ(player.duration(), 2000000);
  file->setStartTime(70000);
  EXPECT_EQ(player.duration(), root->duration());
  EXPECT_EQ(root->removeLayer(solid), solid);
  EXPECT_EQ(player.duration(), file->startTime() + file->duration());
}

/**
 * 用例描述: PAGPlayerTest基础功能
 */
PAG_PIXEL_TEST(PAGPlayerTest, pagPlayer) {
  PAG_SETUP(TestPAGSurface, TestPAGPlayer, TestPAGFile);
  auto container = PAGComposition::Make(720, 1080);
  TestPAGPlayer->setComposition(container);
  ASSERT_NE(TestPAGPlayer->getComposition(), nullptr);
  auto rootLayer = LoadPAGFile("resources/apitest/test.pag");
  auto pagCom = std::static_pointer_cast<PAGComposition>(rootLayer->getLayerAt(0));
  int size = pagCom->numChildren();
  for (int i = 0; i < size; i++) {
    auto layer = pagCom->getLayerAt(0);
    layer->setCurrentTime(3 * 1000000);
    container->addLayer(pagCom->getLayerAt(0));
  }

  ASSERT_EQ(TestPAGSurface->width(), 720);
  ASSERT_EQ(TestPAGSurface->height(), 1080);
  ASSERT_EQ(container->numChildren(), 6);

  auto pagFile2 = LoadPAGFile("resources/apitest/test.pag");
  auto pagComposition2 = std::static_pointer_cast<PAGComposition>(pagFile2->getLayerAt(0));
  TestPAGPlayer->setComposition(pagComposition2);
  TestPAGPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(TestPAGSurface, "PAGPlayerTest/pagPlayer_setComposition"));
  TestPAGPlayer->setComposition(container);
  TestPAGPlayer->flush();
  EXPECT_TRUE(Baseline::Compare(TestPAGSurface, "PAGPlayerTest/pagPlayer_setComposition2"));
}

/**
 * 用例描述: PAGPlayerTest 切换PAGSurface
 */
PAG_PIXEL_TEST(PAGPlayerTest, switchPAGSurface) {
  auto pagFile1 = LoadPAGFile("resources/apitest/test.pag");
  auto pagSurface1 = OffscreenSurface::Make(pagFile1->width(), pagFile1->height());
  auto pagPlayer1 = std::make_unique<PAGPlayer>();
  pagPlayer1->setSurface(pagSurface1);
  pagPlayer1->setComposition(pagFile1);
  pagPlayer1->setProgress(0);
  pagPlayer1->flush();
  pagPlayer1->setSurface(nullptr);

  auto pagPlayer2 = std::make_unique<PAGPlayer>();
  auto pagFile2 = LoadPAGFile("resources/apitest/ZC2.pag");
  pagPlayer2->setComposition(pagFile2);
  pagPlayer2->setSurface(pagSurface1);
  pagPlayer2->setProgress(0.5f);
  auto status = pagPlayer2->flush();
  ASSERT_EQ(status, true);

  EXPECT_TRUE(Baseline::Compare(pagSurface1, "PAGPlayerTest/switchPAGSurface"));
}

/**
 * 用例描述: PAGPlayerTest基础功能
 */
PAG_PIXEL_TEST(PAGPlayerTest, autoClear) {
  auto pagFile = LoadPAGFile("resources/apitest/AlphaTrackMatte.pag");
  auto pagSurface = OffscreenSurface::Make(pagFile->width(), pagFile->height());
  ASSERT_TRUE(pagSurface != nullptr);
  auto pagPlayer = std::make_unique<PAGPlayer>();
  pagPlayer->setSurface(pagSurface);
  pagPlayer->setComposition(pagFile);
  pagPlayer->flush();

  auto pagFile2 = LoadPAGFile("resources/gradient/grad_alpha.pag");
  pagPlayer->setComposition(pagFile2);
  pagPlayer->setAutoClear(false);
  pagPlayer->flush();

  Bitmap bitmap(pagSurface->width(), pagSurface->height(), false, false);
  Pixmap pixmap(bitmap);
  ASSERT_FALSE(pixmap.isEmpty());
  auto result = pagSurface->readPixels(ToPAG(pixmap.colorType()), ToPAG(pixmap.alphaType()),
                                       pixmap.writablePixels(), pixmap.rowBytes());
  ASSERT_TRUE(result);
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGPlayerTest/autoClear_autoClear_false_flush0"));

  pagPlayer->flush();
  result = pagSurface->readPixels(ToPAG(pixmap.colorType()), ToPAG(pixmap.alphaType()),
                                  pixmap.writablePixels(), pixmap.rowBytes());
  ASSERT_TRUE(result);
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGPlayerTest/autoClear_autoClear_false_flush1"));

  pagPlayer->setAutoClear(true);
  pagPlayer->flush();
  result = pagSurface->readPixels(ToPAG(pixmap.colorType()), ToPAG(pixmap.alphaType()),
                                  pixmap.writablePixels(), pixmap.rowBytes());
  ASSERT_TRUE(result);
  EXPECT_TRUE(Baseline::Compare(pagSurface, "PAGPlayerTest/autoClear_autoClear_true"));
}

}  // namespace pag
