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

#include "HardwareDecoder.h"
#include "base/utils/Log.h"
#include "rendering/video/FrameRead.h"
#include "tgfx/core/Buffer.h"

namespace pag {

static const int TIMEOUT_US = 1000;

HardwareDecoder::HardwareDecoder(const VideoFormat& format) : timeline(format.duration) {
  isValid = timeline.isValid() && initDecoder(format);
}

HardwareDecoder::~HardwareDecoder() {
  timeline.invalidate();
  frameRead = nullptr;
  releaseOutputBuffer(false);
  if (videoDecoder != nullptr) {
    media_status_t status;
    status = AMediaCodec_stop(videoDecoder);
    if (status != AMEDIA_OK) {
      LOGE("HardwareDecoder: Error on stopping videoDecoder.\n");
    }

    status = AMediaCodec_delete(videoDecoder);
    if (status != AMEDIA_OK) {
      LOGE("HardwareDecoder: Error on deleting videoDecoder.\n");
    }
    videoDecoder = nullptr;
  }
  if (nativeWindow != nullptr) {
    ANativeWindow_release(nativeWindow);
    nativeWindow = nullptr;
  }

  if (bufferInfo != nullptr) {
    delete bufferInfo;
    bufferInfo = nullptr;
  }
  if (videoSurface.get() != nullptr) {
    JNIEnvironment environment;
    auto env = environment.current();
    if (env != nullptr) {
      JVideoSurface::Release(env, videoSurface.get());
    }
  }
}

bool HardwareDecoder::initDecoder(const VideoFormat& format) {
  LOGE("HardwareDecoder: START Hardware Decoder.\n");

  auto mediaFormat = AMediaFormat_new();
  AMediaFormat_setString(mediaFormat, AMEDIAFORMAT_KEY_MIME, format.mimeType.c_str());
  AMediaFormat_setInt32(mediaFormat, AMEDIAFORMAT_KEY_WIDTH, format.width);
  AMediaFormat_setInt32(mediaFormat, AMEDIAFORMAT_KEY_HEIGHT, format.height);

  if (format.mimeType == "video/hevc") {
    if (!format.headers.empty()) {
      const char* keyString = "csd-0";
      size_t dataLength = 0;
      for (auto& header : format.headers) {
        dataLength += header->size();
      }
      tgfx::Buffer buffer(dataLength);
      size_t pos = 0;
      for (auto& header : format.headers) {
        buffer.writeRange(pos, header->size(), header->data());
        pos += header->size();
      }
      AMediaFormat_setBuffer(mediaFormat, keyString, buffer.data(), buffer.size());
    }
  } else {
    int index = 0;
    for (auto& header : format.headers) {
      char keyString[6];
      snprintf(keyString, 6, "csd-%d", index);
      AMediaFormat_setBuffer(mediaFormat, keyString, const_cast<uint8_t*>(header->bytes()),
                             header->size());
      index++;
    }
  }

  AMediaFormat_setFloat(mediaFormat, AMEDIAFORMAT_KEY_FRAME_RATE, format.frameRate);
  videoDecoder = AMediaCodec_createDecoderByType(format.mimeType.c_str());
  if (videoDecoder == nullptr) {
    AMediaFormat_delete(mediaFormat);
    return false;
  }

  JNIEnvironment environment;
  auto env = environment.current();
  if (env == nullptr) {
    AMediaFormat_delete(mediaFormat);
    AMediaCodec_delete(videoDecoder);
    videoDecoder = nullptr;
    return false;
  }

  auto videoSurfaceLocal = JVideoSurface::Make(env, format.width, format.height);
  if (videoSurfaceLocal == nullptr) {
    AMediaFormat_delete(mediaFormat);
    AMediaCodec_delete(videoDecoder);
    videoDecoder = nullptr;
    return false;
  }
  videoSurface = videoSurfaceLocal;
  env->DeleteLocalRef(videoSurfaceLocal);

  imageReader = JVideoSurface::GetImageReader(env, videoSurface.get());
  if (imageReader == nullptr) {
    AMediaFormat_delete(mediaFormat);
    AMediaCodec_delete(videoDecoder);
    videoDecoder = nullptr;
    return false;
  }

  auto surface = imageReader->createInputSurface();
  if (surface == nullptr) {
    AMediaFormat_delete(mediaFormat);
    AMediaCodec_delete(videoDecoder);
    videoDecoder = nullptr;
    return false;
  }

  nativeWindow = ANativeWindow_fromSurface(env, surface);

  // createInputSurface() returns a caller-owned Surface. Release it after
  // ANativeWindow_fromSurface() holds its own reference to the underlying buffer.
  auto surfaceClass = env->FindClass("android/view/Surface");
  auto releaseMethod = env->GetMethodID(surfaceClass, "release", "()V");
  env->CallVoidMethod(surface, releaseMethod);
  env->DeleteLocalRef(surfaceClass);
  env->DeleteLocalRef(surface);

  media_status_t status;
  status = AMediaCodec_configure(videoDecoder, mediaFormat, nativeWindow, nullptr, 0);
  AMediaFormat_delete(mediaFormat);
  if (status != AMEDIA_OK) {
    LOGE("HardwareDecoder: Error on configuring videoDecoder.\n");
    ANativeWindow_release(nativeWindow);
    nativeWindow = nullptr;
    AMediaCodec_delete(videoDecoder);
    videoDecoder = nullptr;
    return false;
  }

  status = AMediaCodec_start(videoDecoder);
  if (status != AMEDIA_OK) {
    LOGE("HardwareDecoder: Error on starting videoDecoder.\n");
    ANativeWindow_release(nativeWindow);
    nativeWindow = nullptr;
    AMediaCodec_delete(videoDecoder);
    videoDecoder = nullptr;
    return false;
  }

  bufferInfo = new AMediaCodecBufferInfo();
  return true;
}

DecodingResult HardwareDecoder::onSendBytes(void* bytes, size_t length, int64_t time) {
  int64_t codecTime = 0;
  if (!isValid || !timeline.encode(time, &codecTime)) {
    return DecodingResult::Error;
  }
  ssize_t inputBufferIndex = AMediaCodec_dequeueInputBuffer(videoDecoder, TIMEOUT_US);
  size_t outsize;
  if (inputBufferIndex >= 0) {
    uint8_t* inputBuffer = AMediaCodec_getInputBuffer(videoDecoder, inputBufferIndex, &outsize);
    if (inputBuffer == nullptr || length > outsize) {
      LOGE("HardwareDecoder: Error on getting input buffer index.\n");
      return pag::DecodingResult::Error;
    }
    memcpy(inputBuffer, bytes, length);
    if (AMediaCodec_queueInputBuffer(videoDecoder, inputBufferIndex, 0, length, codecTime, 0) !=
        AMEDIA_OK) {
      LOGE("HardwareDecoder: Error on queuing input buffer in onSendBytes.\n");
      return pag::DecodingResult::Error;
    }
    disableFlush = false;
    return pag::DecodingResult::Success;
  }
  return pag::DecodingResult::TryAgainLater;
}

DecodingResult HardwareDecoder::onDecodeFrame() {
  if (!isValid) {
    return DecodingResult::Error;
  }
  if (lastOutputBufferIndex != -1 && !releaseOutputBuffer(false)) {
    return DecodingResult::Error;
  }
  if (outputEndPending) {
    return DecodingResult::EndOfStream;
  }
  ssize_t outputBufferIndex = AMediaCodec_dequeueOutputBuffer(videoDecoder, bufferInfo, TIMEOUT_US);
  if (outputBufferIndex < 0) {
    return DecodingResult::TryAgainLater;
  }
  lastOutputBufferIndex = outputBufferIndex;
  auto endOfStream = (bufferInfo->flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != 0;
  if (!CodecTimeline::hasImage(endOfStream, bufferInfo->size)) {
    return releaseOutputBuffer(false) ? DecodingResult::EndOfStream : DecodingResult::Error;
  }
  if (!timeline.decode(bufferInfo->presentationTimeUs, &outputPresentationTime)) {
    return releaseOutputBuffer(false) ? DecodingResult::TryAgainLater : DecodingResult::Error;
  }
  outputEndPending = endOfStream;
  return DecodingResult::Success;
}

void HardwareDecoder::onFlush() {
  if (disableFlush) {
    return;
  }
  frameRead = nullptr;
  if (!timeline.restart()) {
    isValid = false;
  }
  if (AMediaCodec_flush(videoDecoder) != AMEDIA_OK) {
    timeline.invalidate();
    isValid = false;
    LOGE("HardwareDecoder: Error on Decoder Flush.");
  }
  bufferInfo->flags = 0;
  bufferInfo->presentationTimeUs = 0;
  outputPresentationTime = 0;
  outputEndPending = false;
  lastOutputBufferIndex = -1;
}

int64_t HardwareDecoder::presentationTime() {
  return outputPresentationTime;
}

DecodingResult HardwareDecoder::onEndOfStream() {
  if (!isValid) {
    return DecodingResult::Error;
  }
  ssize_t inputBufferIndex = AMediaCodec_dequeueInputBuffer(videoDecoder, TIMEOUT_US);
  if (inputBufferIndex >= 0) {
    if (AMediaCodec_queueInputBuffer(videoDecoder, inputBufferIndex, 0, 0, 0,
                                     AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != AMEDIA_OK) {
      LOGE("HardwareDecoder: Error on queuing input buffer in EndOfStream.\n");
      return pag::DecodingResult::Error;
    }
    disableFlush = false;
    return pag::DecodingResult::Success;
  }
  return pag::DecodingResult::TryAgainLater;
}

std::shared_ptr<tgfx::ImageBuffer> HardwareDecoder::onRenderFrame() {
  if (!isValid) {
    return nullptr;
  }
  auto previousRead = frameRead;
  auto hasOutput = lastOutputBufferIndex != -1;
  if (!hasOutput && (previousRead == nullptr || !previousRead->isCurrent())) {
    return nullptr;
  }
  auto timestamp =
      hasOutput ? bufferInfo->presentationTimeUs * 1000 : previousRead->options->targetTimestamp;
  if (hasOutput && !releaseOutputBuffer(true)) {
    frameRead = nullptr;
    return nullptr;
  }
  frameRead = std::make_shared<FrameRead>();
  frameRead->sourceGeneration = timeline.generation;
  frameRead->generation = timeline.generation->load(std::memory_order_acquire);
  frameRead->options->targetTimestamp = timestamp;
  frameRead->verifiedTargetTimestamp = timestamp;
  frameRead->buffer = imageReader->acquireNextBuffer(timestamp);
  return frameRead->buffer;
}

std::shared_ptr<FrameRead> HardwareDecoder::getFrameRead() {
  return frameRead;
}

bool HardwareDecoder::releaseOutputBuffer(bool render) {
  if (lastOutputBufferIndex != -1) {
    if (AMediaCodec_releaseOutputBuffer(videoDecoder, lastOutputBufferIndex, render) == AMEDIA_OK) {
      lastOutputBufferIndex = -1;
      return true;
    }
    // Keep the index for teardown and invalidate outstanding reads instead of silently exhausting
    // the codec's output pool. The next decode attempt must rebuild this decoder.
    isValid = false;
    timeline.invalidate();
    frameRead = nullptr;
    LOGE("HardwareDecoder: Error on releasing Output Buffer.");
  }
  return false;
}

}  // namespace pag
