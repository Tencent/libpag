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
//  Unless required by applicable law or agreed to in writing, software distributed under the
//  License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. See the License for the specific language governing permissions and
//  limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <array>
#include <atomic>
#include "rendering/CompositionReader.h"
#include "rendering/caches/RenderCache.h"
#include "rendering/caches/SequenceFile.h"
#include "rendering/graphics/Graphic.h"
#include "rendering/sequences/SequenceImageQueue.h"
#include "rendering/sequences/SequenceInfo.h"
#include "rendering/video/FrameRead.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/gpu/Context.h"
#include "utils/TestUtils.h"

namespace pag {
#ifdef PAG_TEST_ACCESS_PRIVATE
namespace {
static int64_t SequenceTime = 0;

static int64_t SequenceClock() {
  return SequenceTime;
}

class DeliveryBuffer : public tgfx::ImageBuffer {
 public:
  int width() const override {
    return 2;
  }

  int height() const override {
    return 2;
  }

  bool isAlphaOnly() const override {
    return false;
  }

  bool expired() const override {
    return status() == tgfx::ImageBufferStatus::Expired;
  }

  tgfx::ImageBufferStatus status() const override {
    return delivery;
  }

  const std::shared_ptr<tgfx::ColorSpace>& colorSpace() const override {
    return space;
  }

  tgfx::ImageBufferStatus delivery = tgfx::ImageBufferStatus::Pending;

 protected:
  std::shared_ptr<tgfx::TextureView> onMakeTexture(tgfx::Context*, bool) const override {
    return nullptr;
  }

 private:
  std::shared_ptr<tgfx::ColorSpace> space = nullptr;
};

struct RetryDeliveryState {
  std::atomic_int reads = 0;
  int uploads = 0;
  int draws = 0;
  std::atomic<FrameVerification> verification = FrameVerification::Verified;
  tgfx::ImageBufferStatus nextDelivery = tgfx::ImageBufferStatus::Timeout;
};

class RetryDeliveryBuffer : public DeliveryBuffer {
 public:
  explicit RetryDeliveryBuffer(std::shared_ptr<RetryDeliveryState> state)
      : state(std::move(state)) {
  }

  tgfx::ImageBufferStatus status() const override {
    return delivered->load(std::memory_order_acquire);
  }

 protected:
  std::shared_ptr<tgfx::TextureView> onMakeTexture(tgfx::Context* context,
                                                   bool mipmapped) const override {
    state->uploads++;
    delivered->store(state->nextDelivery, std::memory_order_release);
    if (state->nextDelivery != tgfx::ImageBufferStatus::Ready) {
      return nullptr;
    }
    tgfx::Bitmap bitmap = {};
    if (!bitmap.allocPixels(2, 2, false, false)) {
      delivered->store(tgfx::ImageBufferStatus::Failed, std::memory_order_release);
      return nullptr;
    }
    uint8_t pixels[] = {0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255};
    auto info =
        tgfx::ImageInfo::Make(2, 2, tgfx::ColorType::RGBA_8888, tgfx::AlphaType::Premultiplied);
    if (!bitmap.writePixels(info, pixels)) {
      delivered->store(tgfx::ImageBufferStatus::Failed, std::memory_order_release);
      return nullptr;
    }
    auto texture = bitmap.makeBuffer()->onMakeTexture(context, mipmapped);
    if (texture == nullptr) {
      delivered->store(tgfx::ImageBufferStatus::Failed, std::memory_order_release);
    }
    return texture;
  }

 private:
  std::shared_ptr<RetryDeliveryState> state = nullptr;
  std::shared_ptr<std::atomic<tgfx::ImageBufferStatus>> delivered =
      std::make_shared<std::atomic<tgfx::ImageBufferStatus>>(tgfx::ImageBufferStatus::Pending);
};

class RetryVideoReader : public SequenceReader {
 public:
  explicit RetryVideoReader(std::shared_ptr<RetryDeliveryState> state) : state(std::move(state)) {
  }

  int width() const override {
    return 2;
  }

  int height() const override {
    return 2;
  }

 protected:
  std::shared_ptr<tgfx::ImageBuffer> onMakeBuffer(
      Frame targetFrame, const std::shared_ptr<SequenceReadResult>& result) override {
    state->reads++;
    auto frame = std::make_shared<FrameRead>();
    frame->options->targetTimestamp = targetFrame;
    frame->verifiedTargetTimestamp = targetFrame;
    frame->verification = state->verification.load(std::memory_order_acquire);
    frame->buffer = std::make_shared<RetryDeliveryBuffer>(state);
    result->setFrameRead(frame);
    return frame->buffer;
  }

  void onReportPerformance(Performance*, int64_t) override {
  }

 private:
  std::shared_ptr<RetryDeliveryState> state = nullptr;
};

class DeliverySequenceInfo : public SequenceInfo {
 public:
  DeliverySequenceInfo() : SequenceInfo(nullptr) {
  }

  std::shared_ptr<SequenceReader> makeReader(std::shared_ptr<File>, PAGFile*, bool) override {
    return std::make_shared<RetryVideoReader>(state);
  }

  std::shared_ptr<tgfx::Image> makeStaticImage(
      std::shared_ptr<File> file, bool useDiskCache,
      std::shared_ptr<SequenceReadResult> result) override {
    auto generator = std::make_shared<StaticSequenceGenerator>(std::move(file), weakThis.lock(), 2,
                                                               2, useDiskCache, std::move(result));
    return tgfx::Image::MakeFrom(std::move(generator));
  }

  std::shared_ptr<tgfx::Image> makeFrameImage(std::shared_ptr<SequenceReader> reader,
                                              Frame targetFrame, bool,
                                              std::shared_ptr<SequenceReadResult> result) override {
    auto generator =
        std::make_shared<SequenceFrameGenerator>(std::move(reader), targetFrame, std::move(result));
    return tgfx::Image::MakeFrom(std::move(generator));
  }

  ID uniqueID() const override {
    return 1;
  }

  int width() const override {
    return 2;
  }

  int height() const override {
    return 2;
  }

  Frame duration() const override {
    return 2;
  }

  bool staticContent() const override {
    return staticSequence;
  }

  bool isVideo() const override {
    return video;
  }

  bool staticSequence = false;
  bool video = true;
  std::shared_ptr<RetryDeliveryState> state = std::make_shared<RetryDeliveryState>();
};

static std::shared_ptr<tgfx::Image> MakeTestImage() {
  tgfx::Bitmap bitmap = {};
  if (!bitmap.allocPixels(2, 2, false, false)) {
    return nullptr;
  }
  return tgfx::Image::MakeFrom(bitmap);
}

static void AddTestSnapshot(RenderCache* cache, ID assetID,
                            const std::shared_ptr<tgfx::Image>& image) {
  auto snapshot = new Snapshot(image, tgfx::Matrix::I());
  snapshot->assetID = assetID;
  cache->graphicsMemory += snapshot->memoryUsage();
  cache->snapshotCaches[assetID] = snapshot;
  cache->snapshotLRU.push_front(snapshot);
  cache->snapshotPositions[snapshot] = cache->snapshotLRU.begin();
}

static void SetDrawnSequenceResult(RenderCache* cache, ID assetID,
                                   const std::shared_ptr<SequenceReadResult>& result,
                                   bool staticSequence, bool video) {
  if (staticSequence) {
    cache->usedStaticSequences[assetID] = result;
    cache->drawnStaticSequences.insert(assetID);
    if (video) {
      cache->staticVideoSequenceIDs.insert(assetID);
    }
  } else {
    auto& usage = cache->usedSequences[assetID][0];
    usage.result = result;
    usage.drawn = true;
    usage.video = video;
  }
}

static std::shared_ptr<tgfx::Image> GetSequenceImage(
    RenderCache* cache, const std::shared_ptr<DeliverySequenceInfo>& sequence) {
  return sequence->staticContent() ? cache->getStaticSequenceImage(sequence)
                                   : cache->getSequenceImage(sequence, 0);
}

class DecoderSequenceGraphic : public Graphic {
 public:
  explicit DecoderSequenceGraphic(std::shared_ptr<DeliverySequenceInfo> sequence)
      : sequence(std::move(sequence)) {
  }

  void measureBounds(tgfx::Rect* bounds) const override {
    *bounds = tgfx::Rect::MakeWH(4, 4);
  }

  bool hitTest(RenderCache*, float, float) override {
    return false;
  }

  GraphicType type() const override {
    return GraphicType::Unknown;
  }

  bool getPath(tgfx::Path*) const override {
    return false;
  }

  void prepare(RenderCache*) const override {
  }

  void draw(Canvas* canvas) const override {
    sequence->state->draws++;
    tgfx::Paint paint = {};
    paint.setColor(tgfx::Color::Red());
    canvas->drawRect(tgfx::Rect::MakeWH(4, 4), paint);
    auto image = GetSequenceImage(canvas->getCache(), sequence);
    if (image != nullptr) {
      canvas->drawImage(image, tgfx::SamplingOptions(tgfx::FilterMode::Nearest));
    }
  }

 private:
  std::shared_ptr<DeliverySequenceInfo> sequence = nullptr;
};

class DecoderSequencePlayer : public PAGPlayer {
 public:
  explicit DecoderSequencePlayer(std::shared_ptr<Graphic> graphic) : graphic(std::move(graphic)) {
  }

 protected:
  bool flushInternal(BackendSemaphore* signalSemaphore) override {
    prepareInternal();
    lastGraphic = graphic;
    return PAGPlayer::flushInternal(signalSemaphore);
  }

 private:
  std::shared_ptr<Graphic> graphic = nullptr;
};

class ContextLock {
 public:
  explicit ContextLock(std::shared_ptr<tgfx::Device> device) : device(std::move(device)) {
    context = this->device->lockContext();
  }

  ~ContextLock() {
    if (context != nullptr) {
      device->unlock();
    }
  }

  tgfx::Context* context = nullptr;

 private:
  std::shared_ptr<tgfx::Device> device = nullptr;
};
}  // namespace

PAG_TEST(SequenceDeliveryTest, VideoFailureIgnoreThresholdDoesNotApplyToBitmap) {
  for (auto staticSequence : {false, true}) {
    for (auto video : {false, true}) {
      auto stage = PAGStage::Make(2, 2);
      RenderCache cache(stage.get());
      cache.sequenceClock = SequenceClock;
      SequenceTime = 0;
      auto failed = std::make_shared<SequenceReadResult>();
      failed->status.store(SequenceReadStatus::Failed);
      SetDrawnSequenceResult(&cache, 1, failed, staticSequence, video);
      cache.checkSequenceDecodeFailure();
      EXPECT_TRUE(cache.hasSequenceDecodeFailure());
      EXPECT_EQ(cache.sequenceFailureStates[1].firstFailureTime, 0);

      SequenceTime = 1999999;
      cache.beginFrame();
      SetDrawnSequenceResult(&cache, 1, failed, staticSequence, video);
      cache.checkSequenceDecodeFailure();
      EXPECT_TRUE(cache.hasSequenceFrameUnavailable());
      EXPECT_TRUE(cache.hasSequenceDecodeFailure());
      EXPECT_FALSE(cache.hasUncacheableSequenceFrames());

      SequenceTime = 2000000;
      cache.beginFrame();
      SetDrawnSequenceResult(&cache, 1, failed, staticSequence, video);
      cache.checkSequenceDecodeFailure();
      EXPECT_EQ(cache.hasSequenceFrameUnavailable(), !video);
      EXPECT_EQ(cache.hasSequenceDecodeFailure(), !video);
      EXPECT_EQ(cache.hasUncacheableSequenceFrames(), video);
      EXPECT_EQ(cache.sequenceFailureStates[1].consecutiveFailures, 3U);
      EXPECT_EQ(cache.sequenceFailureStates[1].firstFailureTime, 0);
      EXPECT_EQ(cache.sequenceFailureStates[1].ignored, video);
    }
  }
}

PAG_TEST(SequenceDeliveryTest, VideoPendingNeverStartsIgnoreTimer) {
  for (auto staticSequence : {false, true}) {
    auto stage = PAGStage::Make(2, 2);
    RenderCache cache(stage.get());
    cache.sequenceClock = SequenceClock;
    auto pending = std::make_shared<SequenceReadResult>();
    for (auto now : {0, 3000000}) {
      SequenceTime = now;
      cache.beginFrame();
      SetDrawnSequenceResult(&cache, 1, pending, staticSequence, true);
      cache.checkSequenceDecodeFailure();
      EXPECT_TRUE(cache.hasSequenceFramePending());
      EXPECT_TRUE(cache.hasSequenceFrameUnavailable());
      EXPECT_FALSE(cache.hasSequenceDecodeFailure());
      EXPECT_FALSE(cache.hasUncacheableSequenceFrames());
      EXPECT_TRUE(cache.sequenceFailureStates.empty());
      EXPECT_FALSE(cache.isSequenceIgnored(1, true));
    }
  }
}

PAG_TEST(SequenceDeliveryTest, IgnoredVideoPendingDoesNotSuppressOtherSequenceGates) {
  for (auto staticSequence : {false, true}) {
    auto stage = PAGStage::Make(2, 2);
    RenderCache cache(stage.get());
    cache.sequenceClock = SequenceClock;
    SequenceTime = 0;
    cache.recordSequenceFailure(1);
    SequenceTime = 2000000;
    auto pending = std::make_shared<SequenceReadResult>();
    SetDrawnSequenceResult(&cache, 1, pending, staticSequence, true);
    cache.checkSequenceDecodeFailure();
    EXPECT_FALSE(cache.hasSequenceFramePending());
    EXPECT_FALSE(cache.hasSequenceFrameUnavailable());
    EXPECT_FALSE(cache.hasSequenceDecodeFailure());
    EXPECT_TRUE(cache.hasUncacheableSequenceFrames());
    EXPECT_EQ(cache.sequenceFailureStates[1].consecutiveFailures, 1U);

    cache.beginFrame();
    SetDrawnSequenceResult(&cache, 1, pending, staticSequence, true);
    SetDrawnSequenceResult(&cache, 2, pending, staticSequence, true);
    cache.checkSequenceDecodeFailure();
    EXPECT_TRUE(cache.hasSequenceFramePending());
    EXPECT_TRUE(cache.hasSequenceFrameUnavailable());
    EXPECT_FALSE(cache.hasSequenceDecodeFailure());
    EXPECT_EQ(cache.sequenceFailureStates.size(), 1U);

    cache.beginFrame();
    auto failed = std::make_shared<SequenceReadResult>();
    failed->status.store(SequenceReadStatus::Failed);
    SetDrawnSequenceResult(&cache, 1, pending, staticSequence, true);
    SetDrawnSequenceResult(&cache, 2, failed, staticSequence, false);
    cache.checkSequenceDecodeFailure();
    EXPECT_TRUE(cache.hasSequenceFrameUnavailable());
    EXPECT_TRUE(cache.hasSequenceDecodeFailure());
  }
}

PAG_TEST(SequenceDeliveryTest, PrefetchCooldownQueriesDoNotVetoCurrentFrame) {
  auto stage = PAGStage::Make(2, 2);
  RenderCache cache(stage.get());
  cache.sequenceClock = SequenceClock;
  SequenceTime = 10000000;
  cache.recordSequenceFailure(1);
  cache.beginFrame();
  auto sequence = std::make_shared<DeliverySequenceInfo>();
  cache.prepareStaticSequenceImage(sequence);
  cache.prepareSequenceImage(sequence, 0);
  cache.prepareNextFrame();
  EXPECT_FALSE(cache.canRetrySequence(1));
  cache.checkSequenceDecodeFailure();
  EXPECT_FALSE(cache.hasSequenceFramePending());
  EXPECT_FALSE(cache.hasSequenceFrameUnavailable());
  EXPECT_FALSE(cache.hasSequenceDecodeFailure());
  EXPECT_FALSE(cache.hasUncacheableSequenceFrames());
  EXPECT_FALSE(cache.sequenceCacheInvalidated());
  EXPECT_EQ(cache.sequenceFailureStates[1].consecutiveFailures, 1U);
}

PAG_TEST(SequenceDeliveryTest, UnverifiedReadySequencePublishesWithoutCaching) {
  for (auto staticSequence : {false, true}) {
    auto stage = PAGStage::Make(2, 2);
    RenderCache cache(stage.get());
    auto result = std::make_shared<SequenceReadResult>();
    result->status.store(SequenceReadStatus::Succeeded);
    auto buffer = std::make_shared<DeliveryBuffer>();
    buffer->delivery = tgfx::ImageBufferStatus::Ready;
    auto frame = result->getFrameRead();
    frame->buffer = buffer;
    frame->options->targetTimestamp = 1000;
    frame->verification = FrameVerification::Unverified;
    auto image = MakeTestImage();
    ASSERT_NE(image, nullptr);
    AddTestSnapshot(&cache, 2, image);
    AddTestSnapshot(&cache, 3, image);
    cache.frameSnapshotIDs.insert(2);
    SetDrawnSequenceResult(&cache, 1, result, staticSequence, true);
    cache.checkSequenceDecodeFailure();
    EXPECT_FALSE(frame->hasVerifiedDelivery());
    EXPECT_FALSE(cache.hasSequenceFramePending());
    EXPECT_FALSE(cache.hasSequenceFrameUnavailable());
    EXPECT_FALSE(cache.hasSequenceDecodeFailure());
    EXPECT_TRUE(cache.hasUncacheableSequenceFrames());
    EXPECT_FALSE(cache.sequenceCacheInvalidated());
    EXPECT_FALSE(cache.hasSnapshot(2));
    EXPECT_TRUE(cache.hasSnapshot(3));
    EXPECT_TRUE(cache.sequenceFailureStates.empty());
    cache.beginFrame();
    EXPECT_FALSE(cache.hasUncacheableSequenceFrames());
  }
}

PAG_TEST(SequenceDeliveryTest, IgnoredVideoRetryUploadsAndRecoversAfterCooldown) {
  for (auto staticSequence : {false, true}) {
    auto device = DevicePool::Make();
    ASSERT_NE(device, nullptr);
    ContextLock contextLock(device);
    auto context = contextLock.context;
    ASSERT_NE(context, nullptr);
    auto stage = PAGStage::Make(2, 2);
    RenderCache cache(stage.get());
    cache.context = context;
    cache.sequenceClock = SequenceClock;
    SequenceTime = 10000000;
    auto sequence = std::make_shared<DeliverySequenceInfo>();
    sequence->weakThis = sequence;
    sequence->staticSequence = staticSequence;
    if (!staticSequence) {
      auto reader = sequence->makeReader(nullptr, nullptr, false);
      cache.sequenceCaches[1].push_back(new SequenceImageQueue(sequence, reader, 0, false));
    }
    auto image = GetSequenceImage(&cache, sequence);
    ASSERT_NE(image, nullptr);
    auto textureImage = image->makeTextureImage(context);
    ASSERT_NE(textureImage, nullptr);
    context->submit(context->flush());
    cache.checkSequenceDecodeFailure();
    EXPECT_EQ(sequence->state->uploads, 1);
    EXPECT_TRUE(cache.hasSequenceFrameUnavailable());
    EXPECT_TRUE(cache.hasSequenceDecodeFailure());
    EXPECT_EQ(cache.sequenceFailureStates[1].consecutiveFailures, 1U);

    SequenceTime += 2000000;
    cache.beginFrame();
    auto snapshotImage = MakeTestImage();
    ASSERT_NE(snapshotImage, nullptr);
    AddTestSnapshot(&cache, 2, snapshotImage);
    AddTestSnapshot(&cache, 3, snapshotImage);
    cache.frameSnapshotIDs.insert(2);
    EXPECT_EQ(GetSequenceImage(&cache, sequence), nullptr);
    EXPECT_EQ(GetSequenceImage(&cache, sequence), nullptr);
    context->submit(context->flush());
    cache.checkSequenceDecodeFailure();
    EXPECT_EQ(sequence->state->uploads, 2);
    EXPECT_FALSE(cache.hasSequenceFrameUnavailable());
    EXPECT_FALSE(cache.hasSequenceDecodeFailure());
    EXPECT_TRUE(cache.hasUncacheableSequenceFrames());
    EXPECT_FALSE(cache.hasSnapshot(2));
    EXPECT_TRUE(cache.hasSnapshot(3));
    EXPECT_EQ(cache.sequenceFailureStates[1].consecutiveFailures, 2U);
    auto retryTime = cache.sequenceFailureStates[1].retryAfterTime;

    SequenceTime = retryTime - 1;
    cache.beginFrame();
    EXPECT_EQ(GetSequenceImage(&cache, sequence), nullptr);
    EXPECT_EQ(GetSequenceImage(&cache, sequence), nullptr);
    context->submit(context->flush());
    cache.checkSequenceDecodeFailure();
    EXPECT_EQ(sequence->state->uploads, 2);
    EXPECT_FALSE(cache.hasSequenceFrameUnavailable());
    EXPECT_EQ(cache.sequenceFailureStates[1].retryAfterTime, retryTime);
    EXPECT_EQ(cache.sequenceFailureStates[1].consecutiveFailures, 2U);

    SequenceTime = retryTime;
    sequence->state->nextDelivery = tgfx::ImageBufferStatus::Pending;
    cache.beginFrame();
    EXPECT_EQ(GetSequenceImage(&cache, sequence), nullptr);
    EXPECT_EQ(GetSequenceImage(&cache, sequence), nullptr);
    context->submit(context->flush());
    cache.checkSequenceDecodeFailure();
    EXPECT_EQ(sequence->state->uploads, 3);
    EXPECT_FALSE(cache.hasSequenceFramePending());
    EXPECT_FALSE(cache.hasSequenceFrameUnavailable());
    EXPECT_FALSE(cache.hasSequenceDecodeFailure());
    EXPECT_TRUE(cache.hasUncacheableSequenceFrames());
    EXPECT_EQ(cache.sequenceFailureStates[1].consecutiveFailures, 2U);
    retryTime = cache.sequenceFailureStates[1].retryAfterTime;
    EXPECT_GT(retryTime, SequenceTime);

    SequenceTime = retryTime - 1;
    cache.beginFrame();
    EXPECT_EQ(GetSequenceImage(&cache, sequence), nullptr);
    EXPECT_EQ(GetSequenceImage(&cache, sequence), nullptr);
    context->submit(context->flush());
    cache.checkSequenceDecodeFailure();
    EXPECT_EQ(sequence->state->uploads, 3);
    EXPECT_EQ(cache.sequenceFailureStates[1].consecutiveFailures, 2U);

    SequenceTime = retryTime;
    sequence->state->nextDelivery = tgfx::ImageBufferStatus::Ready;
    cache.beginFrame();
    cache.clearSequenceCacheInvalidation();
    AddTestSnapshot(&cache, 1, snapshotImage);
    AddTestSnapshot(&cache, 2, snapshotImage);
    cache.frameSnapshotIDs.insert(2);
    EXPECT_EQ(GetSequenceImage(&cache, sequence), nullptr);
    EXPECT_EQ(GetSequenceImage(&cache, sequence), nullptr);
    context->submit(context->flush());
    cache.checkSequenceDecodeFailure();
    EXPECT_EQ(sequence->state->uploads, 4);
    EXPECT_FALSE(cache.hasSequenceFramePending());
    EXPECT_FALSE(cache.hasSequenceFrameUnavailable());
    EXPECT_FALSE(cache.hasSequenceDecodeFailure());
    EXPECT_TRUE(cache.hasUncacheableSequenceFrames());
    EXPECT_TRUE(cache.sequenceFailureStates.empty());
    EXPECT_TRUE(cache.sequenceCacheInvalidated());
    EXPECT_FALSE(cache.hasSnapshot(1));
    EXPECT_FALSE(cache.hasSnapshot(2));
    EXPECT_TRUE(cache.hasSnapshot(3));

    cache.beginFrame();
    image = GetSequenceImage(&cache, sequence);
    ASSERT_NE(image, nullptr);
    textureImage = image->makeTextureImage(context);
    ASSERT_NE(textureImage, nullptr);
    context->submit(context->flush());
    cache.checkSequenceDecodeFailure();
    EXPECT_FALSE(cache.hasSequenceFramePending());
    EXPECT_FALSE(cache.hasSequenceFrameUnavailable());
    EXPECT_FALSE(cache.hasSequenceDecodeFailure());
    EXPECT_FALSE(cache.hasUncacheableSequenceFrames());
    EXPECT_TRUE(cache.sequenceFailureStates.empty());
  }
}

// Controlled delivery metadata exercises cache wiring, not native timestamp verification.
PAG_TEST(SequenceDeliveryTest, DecoderUnverifiedFramesStayOutOfSequenceFileUntilVerified) {
  auto device = DevicePool::Make();
  ASSERT_NE(device, nullptr);
  auto composition = PAGComposition::Make(4, 4);
  ASSERT_NE(composition, nullptr);
  auto solid = PAGSolidLayer::Make(1000000, 4, 4, Red);
  ASSERT_NE(solid, nullptr);
  ASSERT_TRUE(composition->addLayer(solid));
  auto decoder = PAGDecoder::MakeFrom(composition);
  ASSERT_NE(decoder, nullptr);
  ASSERT_GT(decoder->numFrames(), 0);
  auto sequence = std::make_shared<DeliverySequenceInfo>();
  sequence->weakThis = sequence;
  sequence->state->nextDelivery = tgfx::ImageBufferStatus::Ready;
  sequence->state->verification.store(FrameVerification::Unverified);
  auto graphic = std::make_shared<DecoderSequenceGraphic>(sequence);
  auto reader = CompositionReader::Make(4, 4, device);
  ASSERT_NE(reader, nullptr);
  delete reader->pagPlayer;
  auto player = new DecoderSequencePlayer(graphic);
  reader->pagPlayer = player;
  player->renderCache->setStrictSequencePublication(true);
  player->setSurface(PAGSurface::MakeFrom(reader->drawable));
  decoder->reader = reader;
  reader->setComposition(composition);
  decoder->checkCompositionChange(composition);
  auto cache = player->renderCache;
  auto sequenceReader = sequence->makeReader(nullptr, nullptr, false);
  auto queue = new SequenceImageQueue(sequence, sequenceReader, 0, false);
  cache->sequenceCaches[1].push_back(queue);
  std::array<uint8_t, 64> pixels = {};
  std::array<uint8_t, 64> cachedPixels = {};
  auto info =
      tgfx::ImageInfo::Make(4, 4, tgfx::ColorType::RGBA_8888, tgfx::AlphaType::Premultiplied, 16);
  auto cachedBitmap = BitmapBuffer::Wrap(info, cachedPixels.data());
  ASSERT_NE(cachedBitmap, nullptr);

  for (int read = 0; read < 2; read++) {
    ASSERT_TRUE(
        decoder->readFrame(0, pixels.data(), 16, ColorType::RGBA_8888, AlphaType::Premultiplied));
    ASSERT_NE(decoder->sequenceFile, nullptr);
    EXPECT_FALSE(reader->isFrameCacheable());
    EXPECT_TRUE(decoder->checkFrameChanged(0));
    EXPECT_EQ(decoder->sequenceFile->cachedFrames, 0);
    EXPECT_EQ(decoder->sequenceFile->pendingIndex, -1);
    EXPECT_EQ(decoder->sequenceFile->frames[0].size, 0U);
    EXPECT_EQ(decoder->sequenceFile->tryReadFrame(0, cachedBitmap), SequenceCacheReadStatus::Miss);
    EXPECT_EQ(sequence->state->draws, read + 1);
    EXPECT_EQ(pixels[0], 0);
    EXPECT_EQ(pixels[1], 255);
    EXPECT_EQ(pixels[3], 255);
    EXPECT_EQ(pixels[60], 255);
    EXPECT_EQ(pixels[61], 0);
    EXPECT_EQ(pixels[63], 255);
    EXPECT_EQ(decoder->failedRenderCount, 0U);
    EXPECT_EQ(decoder->failedRenderRetryTime, 0);
  }

  sequence->state->verification.store(FrameVerification::Verified);
  ASSERT_NE(queue->currentResult, nullptr);
  auto frame = queue->currentResult->getFrameRead();
  ASSERT_TRUE(frame->hasValidBuffer());
  frame->verification = FrameVerification::Verified;
  ASSERT_TRUE(
      decoder->readFrame(0, pixels.data(), 16, ColorType::RGBA_8888, AlphaType::Premultiplied));
  EXPECT_TRUE(reader->isFrameCacheable());
  EXPECT_FALSE(decoder->checkFrameChanged(0));
  EXPECT_EQ(decoder->sequenceFile->tryReadFrame(0, cachedBitmap), SequenceCacheReadStatus::Hit);
  EXPECT_TRUE(decoder->sequenceFile->frames[0].size > 0 ||
              decoder->sequenceFile->pendingIndex == 0);
  EXPECT_EQ(pixels[0], 0);
  EXPECT_EQ(pixels[1], 255);
  EXPECT_EQ(pixels[3], 255);
  EXPECT_EQ(cachedPixels, pixels);
  auto draws = sequence->state->draws;
  ASSERT_TRUE(
      decoder->readFrame(0, pixels.data(), 16, ColorType::RGBA_8888, AlphaType::Premultiplied));
  EXPECT_FALSE(decoder->checkFrameChanged(0));
  EXPECT_EQ(sequence->state->draws, draws);
}
#endif
}  // namespace pag
