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

#pragma once

#include <atomic>
#include "rendering/video/VideoDecoderFactory.h"
#include "rendering/video/VideoDemuxer.h"
#include "tgfx/core/Bitmap.h"

namespace pag {
#ifdef PAG_TEST_ACCESS_PRIVATE
class ANRVideoDemuxer : public VideoDemuxer {
 public:
  VideoFormat getFormat() override {
    VideoFormat format = {};
    format.width = 1000;
    format.height = 1000;
    format.duration = 1000000;
    format.frameRate = 30;
    return format;
  }

  VideoSample nextSample() override {
    if (sampleSent) {
      return {};
    }
    sampleSent = true;
    return {sampleData, sizeof(sampleData), 0};
  }

  int64_t getSampleTimeAt(int64_t) override {
    return 0;
  }

  bool needSeeking(int64_t, int64_t) override {
    return false;
  }

  void seekTo(int64_t) override {
  }

  void reset() override {
    sampleSent = false;
  }

 private:
  uint8_t sampleData[4] = {0, 0, 0, 1};
  bool sampleSent = false;
};

class ANRVideoDecoder : public VideoDecoder {
 public:
  ANRVideoDecoder(bool stalled, std::atomic_int* decodeCount)
      : stalled(stalled), decodeCount(decodeCount) {
  }

  DecodingResult onSendBytes(void*, size_t, int64_t) override {
    return DecodingResult::Success;
  }

  DecodingResult onEndOfStream() override {
    return DecodingResult::Success;
  }

  DecodingResult onDecodeFrame() override {
    (*decodeCount)++;
    return stalled ? DecodingResult::TryAgainLater : DecodingResult::Success;
  }

  void onFlush() override {
  }

  std::shared_ptr<tgfx::ImageBuffer> onRenderFrame() override {
    if (stalled) {
      return nullptr;
    }
    tgfx::Bitmap bitmap = {};
    if (!bitmap.allocPixels(2, 2, false, false)) {
      return nullptr;
    }
    return bitmap.makeBuffer();
  }

  int64_t presentationTime() override {
    return stalled ? -1 : 0;
  }

 private:
  bool stalled = false;
  std::atomic_int* decodeCount = nullptr;
};

class ANRVideoDecoderFactory : public VideoDecoderFactory {
 public:
  ANRVideoDecoderFactory(bool stalled, std::atomic_int* decodeCount)
      : stalled(stalled), decodeCount(decodeCount) {
  }

  bool isHardwareBacked() const override {
    return false;
  }

  int createCount() const {
    return decoderCreateCount.load();
  }

 protected:
  std::unique_ptr<VideoDecoder> onCreateDecoder(const VideoFormat&) const override {
    decoderCreateCount++;
    return std::make_unique<ANRVideoDecoder>(stalled, decodeCount);
  }

 private:
  bool stalled = false;
  std::atomic_int* decodeCount = nullptr;
  mutable std::atomic_int decoderCreateCount = 0;
};
#endif
}  // namespace pag
