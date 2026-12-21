/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2026 Tencent. All rights reserved.
//
//  Licensed under the Apache License, Version 2.0 (the "License"); you may not use this file except
//  in compliance with the License. You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
//  unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the license.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <deque>
#include <limits>
#include <utility>
#include <vector>
#include "base/PAGTest.h"
#include "rendering/video/CodecOutputReader.h"

namespace pag {
namespace {
/** Models a buffer whose Ready state requires the source receipt to match its acquisition target. */
class CodecDeliveryBuffer : public tgfx::ImageBuffer {
 public:
  CodecDeliveryBuffer(int64_t receiptTimestamp, int64_t targetTimestamp,
                      tgfx::ImageBufferStatus deliveryState)
      : receiptTimestamp(receiptTimestamp), targetTimestamp(targetTimestamp),
        deliveryState(deliveryState) {
  }

  int width() const override {
    return 1;
  }

  int height() const override {
    return 1;
  }

  bool isAlphaOnly() const override {
    return false;
  }

  bool expired() const override {
    return status() == tgfx::ImageBufferStatus::Expired;
  }

  tgfx::ImageBufferStatus status() const override {
    return receiptTimestamp == targetTimestamp ? deliveryState : tgfx::ImageBufferStatus::Timeout;
  }

  const std::shared_ptr<tgfx::ColorSpace>& colorSpace() const override {
    return space;
  }

  const int64_t receiptTimestamp;
  const int64_t targetTimestamp;

 protected:
  std::shared_ptr<tgfx::TextureView> onMakeTexture(tgfx::Context*, bool) const override {
    return nullptr;
  }

 private:
  const tgfx::ImageBufferStatus deliveryState;
  std::shared_ptr<tgfx::ColorSpace> space = nullptr;
};

/** Injects native outputs and receipts into the same reader used by HardwareDecoder. */
class FakeCodecOutputSource : public CodecOutputSource {
 public:
  DecodingResult dequeue(CodecOutput* output) override {
    dequeueCount++;
    releaseCountsAtDequeue.push_back(releases.size());
    if (outputs.empty()) {
      return emptyResult;
    }
    *output = outputs.front();
    outputs.pop_front();
    return DecodingResult::Success;
  }

  bool release(int64_t index, bool render) override {
    releases.emplace_back(index, render);
    return releaseSucceeds;
  }

  std::shared_ptr<tgfx::ImageBuffer> acquire(int64_t timestampNanoseconds) override {
    acquisitionTargets.push_back(timestampNanoseconds);
    releaseCountsAtAcquire.push_back(releases.size());
    buffer = std::make_shared<CodecDeliveryBuffer>(receiptTimestamp, timestampNanoseconds,
                                                   deliveryState);
    return buffer;
  }

  std::deque<CodecOutput> outputs;
  std::vector<std::pair<int64_t, bool>> releases;
  std::vector<int64_t> acquisitionTargets;
  std::vector<size_t> releaseCountsAtAcquire;
  std::vector<size_t> releaseCountsAtDequeue;
  std::shared_ptr<CodecDeliveryBuffer> buffer = nullptr;
  int64_t receiptTimestamp = -1;
  int dequeueCount = 0;
  bool releaseSucceeds = true;
  DecodingResult emptyResult = DecodingResult::TryAgainLater;
  tgfx::ImageBufferStatus deliveryState = tgfx::ImageBufferStatus::Ready;
};
}  // namespace

PAG_TEST(CodecOutputReaderTest, NativeTimestampBindsReadyCredentialAtAcquire) {
  CodecTimeline timeline(3000);
  CodecOutputReader reader(timeline);
  FakeCodecOutputSource source;
  source.outputs.push_back({7, 1234, 1, false});
  source.receiptTimestamp = 1234000;
  ASSERT_EQ(reader.decode(source), DecodingResult::Success);
  EXPECT_EQ(reader.presentationTime(), 1234);
  EXPECT_EQ(reader.getFrameRead(), nullptr);
  ASSERT_NE(reader.render(source), nullptr);
  auto read = reader.getFrameRead();
  ASSERT_NE(read, nullptr);
  EXPECT_EQ(read->buffer, source.buffer);
  EXPECT_EQ(read->sourceGeneration, timeline.generation);
  EXPECT_EQ(read->generation, timeline.generation->load());
  EXPECT_EQ(read->options->targetTimestamp, 1234000);
  EXPECT_EQ(read->verifiedTargetTimestamp, source.buffer->targetTimestamp);
  EXPECT_TRUE(read->hasVerifiedDelivery());
  ASSERT_EQ(source.releases.size(), 1u);
  EXPECT_EQ(source.releases[0], std::make_pair(int64_t{7}, true));
  EXPECT_EQ(source.acquisitionTargets, std::vector<int64_t>({1234000}));
  EXPECT_EQ(source.releaseCountsAtAcquire, std::vector<size_t>({1}));
}

PAG_TEST(CodecOutputReaderTest, FlushOffsetIsNotAPlaybackTime) {
  CodecTimeline timeline(3000);
  CodecOutputReader reader(timeline);
  FakeCodecOutputSource source;
  source.outputs.push_back({1, 1000, 1, false});
  source.receiptTimestamp = 1000000;
  ASSERT_EQ(reader.decode(source), DecodingResult::Success);
  ASSERT_NE(reader.render(source), nullptr);
  auto previousRead = reader.getFrameRead();
  ASSERT_TRUE(previousRead->hasVerifiedDelivery());
  ASSERT_TRUE(timeline.restart());
  reader.reset();
  EXPECT_FALSE(previousRead->isCurrent());
  EXPECT_FALSE(previousRead->hasVerifiedDelivery());
  EXPECT_EQ(reader.getFrameRead(), nullptr);
  int64_t rawTimestamp = 0;
  ASSERT_TRUE(timeline.encode(1000, &rawTimestamp));
  ASSERT_EQ(rawTimestamp, 4001);
  source.outputs.push_back({2, rawTimestamp, 1, false});
  source.receiptTimestamp = rawTimestamp * 1000;
  ASSERT_EQ(reader.decode(source), DecodingResult::Success);
  EXPECT_EQ(reader.presentationTime(), 1000);
  ASSERT_NE(reader.render(source), nullptr);
  EXPECT_EQ(source.acquisitionTargets.back(), 4001000);
  EXPECT_EQ(reader.getFrameRead()->options->targetTimestamp, 4001000);
  EXPECT_TRUE(reader.getFrameRead()->hasVerifiedDelivery());
}

PAG_TEST(CodecOutputReaderTest, ReorderedOutputsPreserveTheirOwnMediaTimesAndTargets) {
  CodecTimeline timeline(3000);
  ASSERT_TRUE(timeline.restart());
  CodecOutputReader reader(timeline);
  FakeCodecOutputSource source;
  for (auto mediaTime : {int64_t{2000}, int64_t{0}, int64_t{1000}}) {
    int64_t rawTimestamp = 0;
    ASSERT_TRUE(timeline.encode(mediaTime, &rawTimestamp));
    source.outputs.push_back({mediaTime, rawTimestamp, 1, false});
    source.receiptTimestamp = rawTimestamp * 1000;
    ASSERT_EQ(reader.decode(source), DecodingResult::Success);
    EXPECT_EQ(reader.presentationTime(), mediaTime);
    ASSERT_NE(reader.render(source), nullptr);
    EXPECT_EQ(source.acquisitionTargets.back(), rawTimestamp * 1000);
    EXPECT_TRUE(reader.getFrameRead()->hasVerifiedDelivery());
  }
  EXPECT_EQ(source.acquisitionTargets, std::vector<int64_t>({5001000, 3001000, 4001000}));
}

PAG_TEST(CodecOutputReaderTest, MismatchedReceiptTimesOutWithoutVerification) {
  for (auto receipt : {int64_t{0}, int64_t{2000000}}) {
    CodecTimeline timeline(3000);
    CodecOutputReader reader(timeline);
    FakeCodecOutputSource source;
    source.outputs.push_back({1, 1000, 1, false});
    source.receiptTimestamp = receipt;
    ASSERT_EQ(reader.decode(source), DecodingResult::Success);
    ASSERT_NE(reader.render(source), nullptr);
    EXPECT_EQ(source.buffer->status(), tgfx::ImageBufferStatus::Timeout);
    EXPECT_EQ(source.acquisitionTargets, std::vector<int64_t>({1000000}));
    EXPECT_FALSE(reader.getFrameRead()->matchesTarget());
    EXPECT_FALSE(reader.getFrameRead()->hasVerifiedDelivery());
  }
}

PAG_TEST(CodecOutputReaderTest, SameSampleRetryAcquiresWithoutDoubleRelease) {
  CodecTimeline timeline(3000);
  CodecOutputReader reader(timeline);
  FakeCodecOutputSource source;
  source.outputs.push_back({1, 1000, 1, false});
  ASSERT_EQ(reader.decode(source), DecodingResult::Success);
  ASSERT_NE(reader.render(source), nullptr);
  EXPECT_FALSE(reader.getFrameRead()->hasVerifiedDelivery());
  ASSERT_EQ(reader.decode(source), DecodingResult::TryAgainLater);
  source.receiptTimestamp = 1000000;
  ASSERT_NE(reader.render(source), nullptr);
  EXPECT_TRUE(reader.getFrameRead()->hasVerifiedDelivery());
  EXPECT_EQ(source.releases.size(), 1u);
  EXPECT_EQ(source.acquisitionTargets, std::vector<int64_t>({1000000, 1000000}));
}

PAG_TEST(CodecOutputReaderTest, OldGenerationOutputIsDiscardedBeforeCurrentOutput) {
  CodecTimeline timeline(3000);
  ASSERT_TRUE(timeline.restart());
  CodecOutputReader reader(timeline);
  FakeCodecOutputSource source;
  source.outputs.push_back({1, 3000, 1, true});
  source.outputs.push_back({2, 4001, 1, false});
  ASSERT_EQ(reader.decode(source), DecodingResult::TryAgainLater);
  EXPECT_TRUE(timeline.isValid());
  EXPECT_EQ(reader.render(source), nullptr);
  EXPECT_TRUE(source.acquisitionTargets.empty());
  ASSERT_EQ(source.releases.size(), 1u);
  EXPECT_EQ(source.releases[0], std::make_pair(int64_t{1}, false));
  ASSERT_EQ(reader.decode(source), DecodingResult::Success);
  EXPECT_EQ(reader.presentationTime(), 1000);
  source.receiptTimestamp = 4001000;
  ASSERT_NE(reader.render(source), nullptr);
  EXPECT_TRUE(reader.getFrameRead()->hasVerifiedDelivery());
}

PAG_TEST(CodecOutputReaderTest, NegativeAndOutOfRangeTimestampsAreErrorsNotStale) {
  for (auto timestamp : {int64_t{-1}, int64_t{6002}, std::numeric_limits<int64_t>::max()}) {
    CodecTimeline timeline(3000);
    ASSERT_TRUE(timeline.restart());
    CodecOutputReader reader(timeline);
    FakeCodecOutputSource source;
    source.outputs.push_back({9, timestamp, 1, false});
    ASSERT_EQ(reader.decode(source), DecodingResult::Error);
    EXPECT_FALSE(timeline.isValid());
    EXPECT_EQ(reader.render(source), nullptr);
    EXPECT_EQ(reader.getFrameRead(), nullptr);
    ASSERT_EQ(source.releases.size(), 1u);
    EXPECT_EQ(source.releases[0], std::make_pair(int64_t{9}, false));
    EXPECT_TRUE(source.acquisitionTargets.empty());
    EXPECT_EQ(reader.decode(source), DecodingResult::Error);
    EXPECT_EQ(source.dequeueCount, 1);
  }
}

PAG_TEST(CodecOutputReaderTest, EmptyEndMarkerIgnoresTimestampAndNeverAcquires) {
  for (auto timestamp : {int64_t{-1}, int64_t{0}, std::numeric_limits<int64_t>::max()}) {
    CodecTimeline timeline(3000);
    ASSERT_TRUE(timeline.restart());
    CodecOutputReader reader(timeline);
    FakeCodecOutputSource source;
    source.outputs.push_back({3, timestamp, 0, true});
    EXPECT_EQ(reader.decode(source), DecodingResult::EndOfStream);
    EXPECT_TRUE(timeline.isValid());
    EXPECT_EQ(reader.render(source), nullptr);
    EXPECT_EQ(reader.getFrameRead(), nullptr);
    EXPECT_TRUE(source.acquisitionTargets.empty());
    ASSERT_EQ(source.releases.size(), 1u);
    EXPECT_EQ(source.releases[0], std::make_pair(int64_t{3}, false));
    EXPECT_EQ(reader.decode(source), DecodingResult::EndOfStream);
    EXPECT_EQ(source.dequeueCount, 1);
    EXPECT_EQ(source.releases.size(), 1u);
  }
}

PAG_TEST(CodecOutputReaderTest, EmptyEndMarkerClearsPreviousRetry) {
  CodecTimeline timeline(3000);
  CodecOutputReader reader(timeline);
  FakeCodecOutputSource source;
  source.outputs.push_back({1, 1000, 1, false});
  source.outputs.push_back({2, -1, 0, true});
  ASSERT_EQ(reader.decode(source), DecodingResult::Success);
  ASSERT_NE(reader.render(source), nullptr);
  EXPECT_EQ(reader.decode(source), DecodingResult::EndOfStream);
  EXPECT_EQ(reader.render(source), nullptr);
  EXPECT_EQ(source.acquisitionTargets.size(), 1u);
  EXPECT_EQ(reader.getFrameRead(), nullptr);
}

PAG_TEST(CodecOutputReaderTest, ImageEndMarkerRendersBeforeEndOfStream) {
  CodecTimeline timeline(3000);
  CodecOutputReader reader(timeline);
  FakeCodecOutputSource source;
  source.outputs.push_back({5, 3000, 1, true});
  source.receiptTimestamp = 3000000;
  ASSERT_EQ(reader.decode(source), DecodingResult::Success);
  EXPECT_TRUE(source.releases.empty());
  ASSERT_NE(reader.render(source), nullptr);
  EXPECT_TRUE(reader.getFrameRead()->hasVerifiedDelivery());
  ASSERT_EQ(source.releases.size(), 1u);
  EXPECT_EQ(source.releases[0], std::make_pair(int64_t{5}, true));
  EXPECT_EQ(reader.decode(source), DecodingResult::EndOfStream);
  EXPECT_EQ(reader.decode(source), DecodingResult::EndOfStream);
  EXPECT_EQ(source.releases.size(), 1u);
  EXPECT_EQ(source.dequeueCount, 1);
}

PAG_TEST(CodecOutputReaderTest, UnrenderedOutputIsReleasedBeforeDequeue) {
  CodecTimeline timeline(3000);
  CodecOutputReader reader(timeline);
  FakeCodecOutputSource source;
  source.outputs.push_back({1, 1000, 1, false});
  source.outputs.push_back({2, 2000, 1, false});
  ASSERT_EQ(reader.decode(source), DecodingResult::Success);
  ASSERT_EQ(reader.decode(source), DecodingResult::Success);
  ASSERT_EQ(source.releases.size(), 1u);
  EXPECT_EQ(source.releases[0], std::make_pair(int64_t{1}, false));
  EXPECT_EQ(reader.presentationTime(), 2000);
  EXPECT_EQ(source.releaseCountsAtDequeue, std::vector<size_t>({0, 1}));
  EXPECT_TRUE(source.acquisitionTargets.empty());
  EXPECT_TRUE(reader.discardPendingOutput(source));
  ASSERT_EQ(source.releases.size(), 2u);
  EXPECT_EQ(source.releases[1], std::make_pair(int64_t{2}, false));
}

PAG_TEST(CodecOutputReaderTest, FirstRenderReleaseFailureNeverAcquires) {
  CodecTimeline timeline(3000);
  CodecOutputReader reader(timeline);
  FakeCodecOutputSource source;
  source.outputs.push_back({8, 1000, 1, false});
  source.releaseSucceeds = false;
  ASSERT_EQ(reader.decode(source), DecodingResult::Success);
  EXPECT_EQ(reader.render(source), nullptr);
  EXPECT_EQ(reader.getFrameRead(), nullptr);
  EXPECT_EQ(reader.render(source), nullptr);
  EXPECT_EQ(reader.decode(source), DecodingResult::Error);
  EXPECT_TRUE(source.acquisitionTargets.empty());
  EXPECT_EQ(source.releases.size(), 1u);
  source.releaseSucceeds = true;
  EXPECT_TRUE(reader.discardPendingOutput(source));
  ASSERT_EQ(source.releases.size(), 2u);
  EXPECT_EQ(source.releases[0], std::make_pair(int64_t{8}, true));
  EXPECT_EQ(source.releases[1], std::make_pair(int64_t{8}, false));
}

PAG_TEST(CodecOutputReaderTest, RenderReleaseFailureRetainsIndexAndInvalidatesCredentials) {
  CodecTimeline timeline(3000);
  CodecOutputReader reader(timeline);
  FakeCodecOutputSource source;
  source.outputs.push_back({1, 1000, 1, false});
  source.receiptTimestamp = 1000000;
  ASSERT_EQ(reader.decode(source), DecodingResult::Success);
  ASSERT_NE(reader.render(source), nullptr);
  auto previousRead = reader.getFrameRead();
  ASSERT_TRUE(previousRead->hasVerifiedDelivery());
  source.outputs.push_back({8, 2000, 1, false});
  ASSERT_EQ(reader.decode(source), DecodingResult::Success);
  source.releaseSucceeds = false;
  EXPECT_EQ(reader.render(source), nullptr);
  EXPECT_FALSE(timeline.isValid());
  EXPECT_FALSE(previousRead->hasVerifiedDelivery());
  EXPECT_EQ(reader.getFrameRead(), nullptr);
  EXPECT_EQ(source.acquisitionTargets.size(), 1u);
  EXPECT_EQ(reader.render(source), nullptr);
  EXPECT_EQ(reader.decode(source), DecodingResult::Error);
  EXPECT_EQ(source.dequeueCount, 2);
  EXPECT_EQ(source.releases.size(), 2u);
  source.releaseSucceeds = true;
  EXPECT_TRUE(reader.discardPendingOutput(source));
  ASSERT_EQ(source.releases.size(), 3u);
  EXPECT_EQ(source.releases[1], std::make_pair(int64_t{8}, true));
  EXPECT_EQ(source.releases[2], std::make_pair(int64_t{8}, false));
  EXPECT_TRUE(reader.discardPendingOutput(source));
  EXPECT_EQ(source.releases.size(), 3u);
}

PAG_TEST(CodecOutputReaderTest, DiscardReleaseFailureStopsDequeueAndAcquire) {
  for (auto output : {CodecOutput{4, 1000, 1, false}, CodecOutput{4, -1, 0, true},
                      CodecOutput{4, -1, 1, false}}) {
    CodecTimeline timeline(3000);
    CodecOutputReader reader(timeline);
    FakeCodecOutputSource source;
    source.outputs.push_back(output);
    source.releaseSucceeds = false;
    if (!output.endOfStream && output.timestamp >= 0) {
      ASSERT_EQ(reader.decode(source), DecodingResult::Success);
    }
    EXPECT_EQ(reader.decode(source), DecodingResult::Error);
    EXPECT_FALSE(timeline.isValid());
    EXPECT_EQ(reader.render(source), nullptr);
    EXPECT_TRUE(source.acquisitionTargets.empty());
    EXPECT_EQ(source.dequeueCount, 1);
    ASSERT_EQ(source.releases.size(), 1u);
    EXPECT_EQ(source.releases[0], std::make_pair(int64_t{4}, false));
    source.releaseSucceeds = true;
    EXPECT_TRUE(reader.discardPendingOutput(source));
    ASSERT_EQ(source.releases.size(), 2u);
    EXPECT_EQ(source.releases[1], std::make_pair(int64_t{4}, false));
  }
}

PAG_TEST(CodecOutputReaderTest, SuccessfulFlushForgetsNativeReclaimedIndex) {
  CodecTimeline timeline(3000);
  CodecOutputReader reader(timeline);
  FakeCodecOutputSource source;
  source.outputs.push_back({6, 1000, 1, true});
  ASSERT_EQ(reader.decode(source), DecodingResult::Success);
  ASSERT_TRUE(timeline.restart());
  reader.reset();
  EXPECT_EQ(reader.presentationTime(), 0);
  EXPECT_EQ(reader.render(source), nullptr);
  EXPECT_EQ(reader.decode(source), DecodingResult::TryAgainLater);
  EXPECT_TRUE(reader.discardPendingOutput(source));
  EXPECT_TRUE(source.releases.empty());
  EXPECT_TRUE(source.acquisitionTargets.empty());
}

PAG_TEST(CodecOutputReaderTest, FailedFlushRetainsNativeIndexForTeardown) {
  CodecTimeline timeline(3000);
  CodecOutputReader reader(timeline);
  FakeCodecOutputSource source;
  source.outputs.push_back({6, 1000, 1, false});
  ASSERT_EQ(reader.decode(source), DecodingResult::Success);
  ASSERT_TRUE(timeline.restart());
  reader.invalidate();
  EXPECT_EQ(reader.decode(source), DecodingResult::Error);
  EXPECT_EQ(reader.render(source), nullptr);
  EXPECT_TRUE(reader.discardPendingOutput(source));
  ASSERT_EQ(source.releases.size(), 1u);
  EXPECT_EQ(source.releases[0], std::make_pair(int64_t{6}, false));
  EXPECT_TRUE(source.acquisitionTargets.empty());
}
}  // namespace pag
