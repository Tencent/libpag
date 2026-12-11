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

#include "CodecOutputReader.h"
#include "base/utils/Log.h"

namespace pag {
DecodingResult CodecOutputReader::decode(CodecOutputSource& source) {
  if (!timeline.isValid()) {
    return DecodingResult::Error;
  }
  if (!releasePendingOutput(source, false)) {
    return DecodingResult::Error;
  }
  if (outputEndPending) {
    return DecodingResult::EndOfStream;
  }
  CodecOutput output = {};
  auto result = source.dequeue(&output);
  if (result != DecodingResult::Success) {
    if (result == DecodingResult::Error) {
      invalidate();
    }
    return result;
  }
  if (output.index < 0) {
    invalidate();
    return DecodingResult::Error;
  }
  pendingOutputIndex = output.index;
  if (!CodecTimeline::hasImage(output.endOfStream, output.size)) {
    frameRead = nullptr;
    outputEndPending = true;
    return releasePendingOutput(source, false) ? DecodingResult::EndOfStream
                                               : DecodingResult::Error;
  }
  int64_t presentationTime = 0;
  if (!timeline.decode(output.timestamp, &presentationTime)) {
    int64_t epoch = 0;
    auto stale = timeline.encode(0, &epoch) && output.timestamp >= 0 && output.timestamp < epoch;
    if (!releasePendingOutput(source, false)) {
      return DecodingResult::Error;
    }
    if (stale) {
      return DecodingResult::TryAgainLater;
    }
    LOGE("CodecOutputReader: Invalid output timestamp %lld for codec epoch %lld.",
         static_cast<long long>(output.timestamp), static_cast<long long>(epoch));
    invalidate();
    return DecodingResult::Error;
  }
  outputTimestamp = output.timestamp;
  outputPresentationTime = presentationTime;
  outputEndPending = output.endOfStream;
  frameRead = nullptr;
  return DecodingResult::Success;
}

std::shared_ptr<tgfx::ImageBuffer> CodecOutputReader::render(CodecOutputSource& source) {
  if (!timeline.isValid()) {
    return nullptr;
  }
  auto hasOutput = pendingOutputIndex != -1;
  if (!hasOutput && (frameRead == nullptr || !frameRead->isCurrent())) {
    return nullptr;
  }
  auto timestamp = outputTimestamp * 1000;
  if (hasOutput && !releasePendingOutput(source, true)) {
    return nullptr;
  }
  frameRead = std::make_shared<FrameRead>();
  frameRead->sourceGeneration = timeline.generation;
  frameRead->generation = timeline.generation->load(std::memory_order_acquire);
  frameRead->options->targetTimestamp = timestamp;
  frameRead->verifiedTargetTimestamp = timestamp;
  frameRead->buffer = source.acquire(timestamp);
  return frameRead->buffer;
}

void CodecOutputReader::reset() {
  pendingOutputIndex = -1;
  outputTimestamp = 0;
  outputPresentationTime = 0;
  outputEndPending = false;
  frameRead = nullptr;
}

void CodecOutputReader::invalidate() {
  timeline.invalidate();
  frameRead = nullptr;
}

bool CodecOutputReader::discardPendingOutput(CodecOutputSource& source) {
  return releasePendingOutput(source, false);
}

bool CodecOutputReader::releasePendingOutput(CodecOutputSource& source, bool render) {
  if (pendingOutputIndex == -1) {
    return true;
  }
  if (source.release(pendingOutputIndex, render)) {
    pendingOutputIndex = -1;
    return true;
  }
  // Retain the index for teardown instead of exhausting the codec output pool silently.
  invalidate();
  return false;
}
}  // namespace pag
