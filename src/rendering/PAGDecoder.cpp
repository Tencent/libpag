/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2023 Tencent. All rights reserved.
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

#include <platform/Platform.h>
#include "base/utils/Log.h"
#include "base/utils/TGFXCast.h"
#include "base/utils/TimeUtil.h"
#include "pag/pag.h"
#include "rendering/CompositionReader.h"
#include "rendering/caches/DiskCache.h"
#include "rendering/gpu/Devices.h"
#include "rendering/layers/ContentVersion.h"
#include "rendering/sequences/SequenceRetryPolicy.h"
#include "rendering/utils/BitmapBuffer.h"
#include "rendering/utils/LockGuard.h"
#include "tgfx/core/Clock.h"

namespace pag {

// Cache keys isolate pixels produced before the current delivery and cacheability policy. Bump
// this prefix when either that policy or the on-disk format changes; old files are evicted by the
// DiskCache size limit instead of being migrated.
static constexpr char PAG_DECODER_CACHE_KEY_PREFIX[] = "PAGDecoder.v3.";

static std::string DefaultCacheKeyGeneratorFunc(PAGDecoder* decoder,
                                                std::shared_ptr<PAGComposition> composition) {
  if (!composition->isPAGFile() || pag::ContentVersion::Get(composition) > 0) {
    return "";
  }
  auto filePath = static_cast<PAGFile*>(composition.get())->path();
  filePath = Platform::Current()->getSandboxPath(filePath);
  if (filePath.empty()) {
    return "";
  }
  return filePath + "." + std::to_string(decoder->width()) + "x" +
         std::to_string(decoder->height());
}

Composition* PAGDecoder::GetSingleComposition(std::shared_ptr<PAGComposition> pagComposition) {
  auto numChildren = pagComposition->numChildren();
  if (numChildren == 0) {
    auto composition = static_cast<PreComposeLayer*>(pagComposition->layer)->composition;
    if (composition->type() == CompositionType::Bitmap ||
        composition->type() == CompositionType::Video) {
      return composition;
    }
  }
  if (numChildren == 1) {
    auto firstLayer = pagComposition->getLayerAt(0);
    if (firstLayer->layerType() == LayerType::PreCompose) {
      return GetSingleComposition(std::static_pointer_cast<PAGComposition>(firstLayer));
    }
  }
  return nullptr;
}

std::pair<int, float> PAGDecoder::GetFrameCountAndRate(
    std::shared_ptr<PAGComposition> pagComposition, float maxFrameRate) {
  auto composition = GetSingleComposition(pagComposition);
  auto compositionFrameRate =
      composition != nullptr ? composition->frameRate : pagComposition->frameRate();
  auto frameRate = std::min(maxFrameRate, compositionFrameRate);
  auto duration = pagComposition->duration();
  auto numFrames = static_cast<int>(round(static_cast<double>(duration) * frameRate / 1000000.0));
  return {numFrames, frameRate};
}

std::vector<TimeRange> PAGDecoder::GetStaticTimeRange(std::shared_ptr<PAGComposition> composition,
                                                      int numFrames) {
  LockGuard autoLock(composition->rootLocker);
  std::vector<TimeRange> timeRanges = {};
  auto startTime = composition->startTimeInternal();
  auto duration = composition->durationInternal();
  auto oldLayerTime = composition->currentTimeInternal();
  composition->gotoTime(startTime);
  TimeRange timeRange = {0, 0};
  for (int i = 1; i < numFrames; i++) {
    auto progress = FrameToProgress(static_cast<Frame>(i), numFrames);
    auto layerTime = startTime + ProgressToTime(progress, duration);
    if (!composition->gotoTime(layerTime)) {
      timeRange.end++;
      continue;
    }
    if (timeRange.duration() > 1) {
      timeRanges.push_back(timeRange);
    }
    timeRange = {i, i};
  }
  if (timeRange.duration() > 1) {
    timeRanges.push_back(timeRange);
  }
  composition->gotoTime(oldLayerTime);
  return timeRanges;
}

std::shared_ptr<PAGDecoder> PAGDecoder::MakeFrom(std::shared_ptr<PAGComposition> composition,
                                                 float maxFrameRate, float scale) {
  if (composition == nullptr || maxFrameRate <= 0 || scale <= 0) {
    return nullptr;
  }
  // Limit scale based on single composition size ratio
  auto singleComposition = GetSingleComposition(composition);
  if (singleComposition != nullptr && composition->width() > 0 && composition->height() > 0) {
    float widthRatio =
        static_cast<float>(singleComposition->width) / static_cast<float>(composition->width());
    float heightRatio =
        static_cast<float>(singleComposition->height) / static_cast<float>(composition->height());
    float maxScale = std::min(widthRatio, heightRatio);
    scale = std::min(scale, maxScale);
  }
  auto width = roundf(static_cast<float>(composition->width()) * scale);
  auto height = roundf(static_cast<float>(composition->height()) * scale);
  auto result = GetFrameCountAndRate(composition, maxFrameRate);
  // Derive a self-owned shared device from the caller's current GPU context right away, while
  // the context is still guaranteed to be alive. On the GL backend Devices::MakeForAsyncThread()
  // creates a brand-new share-context device that reads the caller's context exactly once, so
  // the decoder no longer depends on the lifetime of that context afterwards. This removes the
  // use-after-free that happened when the raw context pointer was dereferenced later on a
  // background thread in readFrame(). If there is no current host context, MakeForAsyncThread()
  // returns nullptr and CompositionReader's internal default-device fallback picks one up on
  // demand — matching the original pre-refactor behavior.
  auto sharedDevice = Devices::MakeForAsyncThread();
  return std::shared_ptr<PAGDecoder>(
      new PAGDecoder(std::move(composition), static_cast<int>(width), static_cast<int>(height),
                     result.first, result.second, maxFrameRate, std::move(sharedDevice)));
}

PAGDecoder::PAGDecoder(std::shared_ptr<PAGComposition> composition, int width, int height,
                       int numFrames, float frameRate, float maxFrameRate,
                       std::shared_ptr<tgfx::Device> sharedDevice)
    : _width(width), _height(height), _numFrames(numFrames), _frameRate(frameRate),
      maxFrameRate(maxFrameRate), sharedDevice(std::move(sharedDevice)) {
  container = PAGComposition::Make(width, height);
  container->addLayer(composition);
  staticTimeRanges = GetStaticTimeRange(composition, _numFrames);
  lastImageInfo = new tgfx::ImageInfo();
}

PAGDecoder::~PAGDecoder() {
  // Hold the locker so member teardown serializes against any in-flight readFrame() call, which
  // holds the same locker on another thread. Correctness primarily relies on the owner keeping a
  // strong reference to the PAGDecoder for the whole duration of the readFrame() call; this lock is
  // the in-object defense that ensures teardown waits out a call already in progress rather than
  // destroying the CompositionReader (and its PAGPlayer) from under it (issue #3684).
  std::lock_guard<std::mutex> autoLock(locker);
  reader = nullptr;
  sequenceFile = nullptr;
  container = nullptr;
  cacheKeyGeneratorFun = nullptr;
  delete lastImageInfo;
  lastImageInfo = nullptr;
}

int PAGDecoder::numFrames() {
  std::lock_guard<std::mutex> autoLock(locker);
  checkCompositionChange(getComposition());
  return _numFrames;
}

float PAGDecoder::frameRate() {
  std::lock_guard<std::mutex> autoLock(locker);
  checkCompositionChange(getComposition());
  return _frameRate;
}

bool PAGDecoder::checkFrameChanged(int index) {
  std::lock_guard<std::mutex> autoLock(locker);
  if (index < 0 || index >= _numFrames) {
    LOGE("PAGDecoder::readFrame() The index is out of range!");
    return false;
  }
  checkCompositionChange(getComposition());
  if (index == lastReadIndex) {
    return false;
  }
  auto timeRange = GetTimeRangeContains(staticTimeRanges, index);
  return !timeRange.contains(lastReadIndex);
}

bool PAGDecoder::readFrame(int index, void* pixels, size_t rowBytes, ColorType colorType,
                           AlphaType alphaType) {
  std::lock_guard<std::mutex> autoLock(locker);
  auto info =
      tgfx::ImageInfo::Make(_width, _height, ToTGFX(colorType), ToTGFX(alphaType), rowBytes);
  auto bitmap = BitmapBuffer::Wrap(info, pixels);
  return readFrameInternal(index, bitmap);
}

bool PAGDecoder::readFrame(int index, HardwareBufferRef hardwareBuffer) {
  std::lock_guard<std::mutex> autoLock(locker);
  auto bitmap = BitmapBuffer::Wrap(hardwareBuffer);
  return readFrameInternal(index, bitmap);
}

bool PAGDecoder::readFrameInternal(int index, std::shared_ptr<BitmapBuffer> bitmap) {
  if (bitmap == nullptr) {
    LOGE("PAGDecoder::readFrame() The specified bitmap buffer is invalid!");
    return false;
  }
  auto composition = getComposition();
  checkCompositionChange(composition);
  if (index < 0 || index >= _numFrames) {
    LOGE("PAGDecoder::readFrame() The index is out of range!");
    return false;
  }
  if (!checkSequenceFile(composition, bitmap->info())) {
    return false;
  }
#ifdef __ANDROID__
  bool success = false;
  switch (sequenceFile->tryReadFrame(index, bitmap)) {
    case SequenceCacheReadStatus::Hit:
      success = true;
      break;
    case SequenceCacheReadStatus::Busy:
      return false;
    case SequenceCacheReadStatus::Miss:
    case SequenceCacheReadStatus::Failed:
      break;
  }
#else
  auto success = sequenceFile->readFrame(index, bitmap);
#endif
  auto cacheable = true;
  if (!success) {
    // A failed render marks the whole decoder, not just the frame: the failing part is usually a
    // sequence decoder shared by every frame, and any frame rendered without it is incomplete.
    // Without the cooldown, looped playback would re-render every frame at full cost on every
    // pass and keep the CPU/GPU continuously busy (issue #3738). The cooldown uses the same
    // graduated backoff as RenderCache (SequenceRetryDelay): it starts short so a transient
    // decode failure (for example an iOS background fallback) recovers on the next retry instead
    // of freezing for the full ceiling, and escalates toward the ceiling only for persistent
    // failures, keeping the two layers aligned so each retry actually re-attempts the decode.
    if (tgfx::Clock::Now() < failedRenderRetryTime) {
      return false;
    }
    success = renderFrame(composition, index, bitmap);
    if (success) {
      failedRenderRetryTime = 0;
      failedRenderCount = 0;
      cacheable = reader->isFrameCacheable();
      if (cacheable) {
#ifdef __ANDROID__
        sequenceFile->writeFrameAsync(index, bitmap);
#else
        if (!sequenceFile->writeFrame(index, bitmap)) {
          LOGE("PAGDecoder::readFrame() Failed to write frame to SequenceFile!");
        }
#endif
      }
    } else if (reader != nullptr && reader->hasPendingFrame()) {
      failedRenderRetryTime = 0;
      failedRenderCount = 0;
    } else {
      failedRenderRetryTime = tgfx::Clock::Now() + SequenceRetryDelay(failedRenderCount);
      failedRenderCount++;
    }
  }
  if (sequenceFile->isComplete() && composition != nullptr) {
    if (reader != nullptr) {
      reader = nullptr;
      if (composition.use_count() != 1) {
        container->addLayer(composition);
      }
    } else if (composition.use_count() <= 2) {
      container->removeAllLayers();
    }
  }
  if (success) {
    // Display-only pixels must be read again even for this index when delivery recovers. Consumers
    // also use checkFrameChanged() after a read to decide whether it can enter a memory cache.
    lastReadIndex = cacheable ? index : -1;
  }
  return success;
}

bool PAGDecoder::renderFrame(std::shared_ptr<PAGComposition> composition, int index,
                             std::shared_ptr<BitmapBuffer> bitmap) {
  if (composition == nullptr) {
    reader = nullptr;
    LOGE(
        "PAGDecoder: Failed to get PAGComposition! the associated PAGComposition "
        "may be added to another parent after the PAGDecoder was created.");
    return false;
  }
  if (reader == nullptr) {
    reader = CompositionReader::Make(_width, _height, sharedDevice);
    if (reader == nullptr) {
      LOGE("PAGDecoder::renderFrame() Failed to create a CompositionReader!");
      return false;
    }
    reader->setComposition(composition);
  }
  auto progress = FrameToProgress(static_cast<Frame>(index), _numFrames);
  return reader->readFrame(progress, bitmap);
}

bool PAGDecoder::checkSequenceFile(std::shared_ptr<PAGComposition> composition,
                                   const tgfx::ImageInfo& info) {
  if (sequenceFile != nullptr) {
    if (*lastImageInfo != info) {
      LOGE(
          "PAGDecoder::readFrame() The rowBytes, colorType or alphaType is not the same as the "
          "previous call!");
      return false;
    }
    return true;
  }
  if (composition == nullptr) {
    LOGE(
        "PAGDecoder: Failed to get PAGComposition! the associated PAGComposition "
        "may be added to another parent after the PAGDecoder was created.");
    return false;
  }
  auto key = generateCacheKey(composition);
  // Version all PAGDecoder pixel caches, including DiskSequenceReader's nested decoder caches,
  // so pixels rendered before delivery validation cannot be reused.
  if (!key.empty()) {
    key = std::string(PAG_DECODER_CACHE_KEY_PREFIX) + key;
  }
  sequenceFile = DiskCache::OpenSequence(key, info, _numFrames, _frameRate, staticTimeRanges);
  if (sequenceFile == nullptr) {
    LOGE("PAGDecoder: Failed to open SequenceFile!");
    return false;
  }
  *lastImageInfo = info;
  return true;
}

void PAGDecoder::checkCompositionChange(std::shared_ptr<PAGComposition> composition) {
  if (composition == nullptr) {
    return;
  }
  auto contentVersion = ContentVersion::Get(composition);
  if (contentVersion == lastContentVersion) {
    return;
  }
  sequenceFile = nullptr;
  lastContentVersion = contentVersion;
  lastReadIndex = -1;
  failedRenderRetryTime = 0;
  failedRenderCount = 0;
  auto result = GetFrameCountAndRate(composition, maxFrameRate);
  _numFrames = result.first;
  _frameRate = result.second;
  staticTimeRanges = GetStaticTimeRange(composition, _numFrames);
}

std::string PAGDecoder::generateCacheKey(std::shared_ptr<PAGComposition> composition) {
  return cacheKeyGeneratorFun == nullptr ? DefaultCacheKeyGeneratorFunc(this, composition)
                                         : cacheKeyGeneratorFun(this, composition);
}

std::shared_ptr<PAGComposition> PAGDecoder::getComposition() {
  if (container->numChildren() == 1) {
    return std::static_pointer_cast<PAGComposition>(container->getLayerAt(0));
  }
  if (reader != nullptr) {
    return reader->getComposition();
  }
  return nullptr;
}

void PAGDecoder::setCacheKeyGeneratorFun(
    std::function<std::string(PAGDecoder*, std::shared_ptr<PAGComposition> composition)> fun) {
  cacheKeyGeneratorFun = fun;
}

}  // namespace pag
