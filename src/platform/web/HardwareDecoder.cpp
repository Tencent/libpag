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

#include "HardwareDecoder.h"
#include <emscripten.h>
#include "WebVideoSequenceDemuxer.h"
#include "base/utils/TimeUtil.h"
#include "rendering/sequences/VideoSequenceDemuxer.h"
#include "rendering/video/FrameRead.h"

namespace emscripten {
class val;
}
using namespace emscripten;

namespace pag {
HardwareDecoder::HardwareDecoder(const VideoFormat& format) {
  auto demuxer = static_cast<WebVideoSequenceDemuxer*>(format.demuxer);
  file = demuxer->file;
  rootFile = demuxer->pagFile;
  auto sequence = demuxer->sequence;
  _width = sequence->getVideoWidth();
  _height = sequence->getVideoHeight();
  frameRate = sequence->frameRate;
  // The TS SDK assigns Module.videoReaderManager before rendering video content. Embedders
  // driving the wasm API directly (e.g. the web test runner) never set it, so a missing
  // manager must degrade to "no hardware decoder" instead of crashing on an undefined JS
  // object; the factory list then falls back to the remaining decoder factories.
  emscripten::val videoReaderManager = val::module_property("videoReaderManager");
  if (!videoReaderManager.isUndefined()) {
    videoReader = videoReaderManager.call<val>("getVideoReaderByID",
                                               static_cast<int>(sequence->composition->uniqueID));
    if (!videoReader.isUndefined()) {
      auto video = videoReader.call<val>("getVideo");
      if (!video.isNull()) {
        imageReader = tgfx::VideoElementReader::MakeFrom(video, _width, _height);
      }
    }
  }
}

HardwareDecoder::~HardwareDecoder() {
  sourceGeneration->fetch_add(1, std::memory_order_acq_rel);
}

DecodingResult HardwareDecoder::onSendBytes(void*, size_t, int64_t time) {
  pendingTimeStamp = time;
  return DecodingResult::Success;
}

DecodingResult HardwareDecoder::onEndOfStream() {
  endOfStream = true;
  return DecodingResult::Success;
}

DecodingResult HardwareDecoder::onDecodeFrame() {
  if (endOfStream) {
    return DecodingResult::EndOfStream;
  }
  currentTimeStamp = pendingTimeStamp;
  return DecodingResult::Success;
}

void HardwareDecoder::onFlush() {
  sourceGeneration->fetch_add(1, std::memory_order_acq_rel);
  currentFrame = -1;
  lastDecodedBuffer = nullptr;
  frameRead = nullptr;
  pendingTimeStamp = 0;
  currentTimeStamp = 0;
  endOfStream = false;
}

int64_t HardwareDecoder::presentationTime() {
  return currentTimeStamp;
}

std::shared_ptr<tgfx::ImageBuffer> HardwareDecoder::onRenderFrame() {
  if (imageReader != nullptr && !videoReader.isUndefined() && !videoReader.isNull()) {
    int frameId = videoReader.call<int>("getCurrentFrame");
    if (frameId < 0 || frameId != TimeToFrame(currentTimeStamp, frameRate)) {
      return nullptr;
    }
    if (currentFrame < 0 || currentFrame != frameId || lastDecodedBuffer == nullptr ||
        lastDecodedBuffer->expired() ||
        lastDecodedBuffer->status() == tgfx::ImageBufferStatus::Expired ||
        lastDecodedBuffer->status() == tgfx::ImageBufferStatus::Timeout ||
        lastDecodedBuffer->status() == tgfx::ImageBufferStatus::Failed) {
      lastDecodedBuffer = imageReader->acquireNextBuffer();
      if (lastDecodedBuffer != nullptr) {
        currentFrame = frameId;
      }
      frameRead = std::make_shared<FrameRead>();
      frameRead->verification = FrameVerification::Unverified;
      frameRead->sourceGeneration = sourceGeneration;
      frameRead->generation = sourceGeneration->load(std::memory_order_acquire);
      frameRead->buffer = lastDecodedBuffer;
    }
  }
  return lastDecodedBuffer;
}

std::shared_ptr<FrameRead> HardwareDecoder::getFrameRead() {
  return frameRead;
}
}  // namespace pag
