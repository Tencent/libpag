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

#if defined(__APPLE__)

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <random>
#include <thread>
#include <vector>
#include "gtest/gtest.h"
#include "platform/cocoa/private/HardwareDecodeContext.h"

namespace pag {
namespace {
constexpr int DecodeCyclesPerPool = 40;

struct DeliveryBatch {
  std::vector<VTDecodeOutputContext*> contexts = {};
  std::condition_variable completed = {};
  bool delivered = false;
};

// Shared state between producer threads (standing in for decode threads of several decoders) and
// the single delivery thread (standing in for VideoToolbox emitting a bounded late callback).
struct GraveyardStressState {
  std::mutex queueMutex = {};
  std::condition_variable queueChanged = {};
  std::vector<DeliveryBatch*> pendingDelivery = {};
  bool producersDone = false;
  std::atomic<size_t> peakGraveyard = {0};
};

// Delivers every parked context's buffer and acknowledges the batch so its producer can move on.
void RunDeliveryThread(GraveyardStressState* state) {
  while (true) {
    std::vector<DeliveryBatch*> batches;
    {
      std::unique_lock<std::mutex> lock(state->queueMutex);
      while (state->pendingDelivery.empty() && !state->producersDone) {
        state->queueChanged.wait(lock);
      }
      if (state->pendingDelivery.empty()) {
        return;
      }
      batches.swap(state->pendingDelivery);
    }
    for (auto* batch : batches) {
      for (auto* context : batch->contexts) {
        context->deliverBuffer(nullptr);
      }
      std::lock_guard<std::mutex> lock(state->queueMutex);
      batch->delivered = true;
      batch->completed.notify_one();
    }
  }
}

void WaitForDelivery(GraveyardStressState* state, DeliveryBatch* batch) {
  std::unique_lock<std::mutex> lock(state->queueMutex);
  state->pendingDelivery.push_back(batch);
  state->queueChanged.notify_one();
  while (!batch->delivered) {
    batch->completed.wait(lock);
  }
}

void RecordPeak(GraveyardStressState* state, size_t value) {
  size_t previous = state->peakGraveyard.load(std::memory_order_relaxed);
  while (value > previous &&
         !state->peakGraveyard.compare_exchange_weak(previous, value, std::memory_order_relaxed)) {
  }
}

// Park late callbacks by destroying the pool before publishing the batch. Each producer waits for
// its own batch before starting another pool, while other producers may still sweep the graveyard
// during delivery.
void RunProducerThread(GraveyardStressState* state, unsigned seed) {
  std::mt19937 rng(seed);
  for (int poolIndex = 0; poolIndex < 150; ++poolIndex) {
    DeliveryBatch batch;
    {
      VTDecodeContextPool pool;
      for (int cycle = 0; cycle < DecodeCyclesPerPool; ++cycle) {
        auto* context = pool.create();
        switch (rng() % 3) {
          case 0:
            context->deliverBuffer(nullptr);
            context->takeBuffer();
            break;
          case 1:
            context->takeBuffer();
            batch.contexts.push_back(context);
            break;
          default:
            context->takeBuffer();
            context->abandon();
            break;
        }
        pool.reclaimResolved();
      }
    }
    RecordPeak(state, VTDecodeGraveyardSize());
    if (!batch.contexts.empty()) {
      WaitForDelivery(state, &batch);
    }
  }
}

// Sweeps the shared graveyard, the only public trigger being a pool reclaim.
void SweepGraveyard() {
  VTDecodeContextPool pool;
  pool.reclaimResolved();
}
}  // namespace

/**
 * Hammers the process-wide graveyard from several concurrent decoders while one thread delivers the
 * late callbacks, then asserts it drains back to its baseline once every bounded callback has
 * landed. A use-after-free or double-free of a context under the concurrent deliver-vs-reclaim race
 * would crash this test; a leak would leave the graveyard above baseline. It verifies the premise
 * that the graveyard only ever parks pending bounded-delay frames and self-drains without unbounded
 * accumulation.
 */
TEST(VTDecodeContextPoolTest, GraveyardSelfDrainsUnderStress) {
  SweepGraveyard();
  const size_t baseline = VTDecodeGraveyardSize();

  GraveyardStressState state;
  const unsigned producerCount = 4;

  std::thread deliveryThread(RunDeliveryThread, &state);
  std::vector<std::thread> producers;
  for (unsigned index = 0; index < producerCount; ++index) {
    producers.emplace_back(RunProducerThread, &state, 20261117u + index);
  }
  for (auto& producer : producers) {
    producer.join();
  }
  {
    std::lock_guard<std::mutex> lock(state.queueMutex);
    state.producersDone = true;
  }
  state.queueChanged.notify_one();
  deliveryThread.join();

  // Every late callback has now landed; a final sweep must return the graveyard to its baseline.
  SweepGraveyard();
  EXPECT_EQ(VTDecodeGraveyardSize(), baseline);

  // The producer's next pool sweeps the previous batch before parking a new one. The bound follows
  // from the workload and holds even when the delivery thread is descheduled.
  const auto peak = state.peakGraveyard.load();
  EXPECT_GT(peak, baseline);
  EXPECT_LE(peak, baseline + static_cast<size_t>(producerCount) * DecodeCyclesPerPool);
}
}  // namespace pag

#endif  // defined(__APPLE__)
