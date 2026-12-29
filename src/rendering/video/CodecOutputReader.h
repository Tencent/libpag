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

#pragma once

#include "rendering/video/CodecTimeline.h"
#include "rendering/video/DecodingResult.h"
#include "rendering/video/FrameRead.h"

namespace pag {
struct CodecOutput {
  int64_t index = -1;
  int64_t timestamp = 0;
  int32_t size = 0;
  bool endOfStream = false;
};

/** Native codec operations without an Android dependency. acquire() binds the requested microsecond
 * timestamp; its buffer may become Ready only after the underlying reader verifies that target. */
class CodecOutputSource {
 public:
  virtual ~CodecOutputSource() = default;

  /** Returns the next native output and its unmodified microsecond presentation timestamp. */
  virtual DecodingResult dequeue(CodecOutput* output) = 0;

  /** Releases a native output, optionally submitting its pixels to the image reader. */
  virtual bool release(int64_t index, bool render) = 0;

  /** Acquires a deferred buffer bound to the exact native output timestamp in microseconds. */
  virtual std::shared_ptr<tgfx::ImageBuffer> acquire(int64_t timestampMicroseconds) = 0;
};

/** Owns output ordering, frame credentials and release failures for a single codec timeline. */
class CodecOutputReader {
 public:
  explicit CodecOutputReader(CodecTimeline& timeline) : timeline(timeline) {
  }

  /** Discards any unread output before accepting the next image or end marker. */
  DecodingResult decode(CodecOutputSource& source);

  /** Submits the pending image once, then acquires or retries the same timestamp-bound buffer. */
  std::shared_ptr<tgfx::ImageBuffer> render(CodecOutputSource& source);

  /** Returns the business presentation time, without the codec epoch translation. */
  int64_t presentationTime() const {
    return outputPresentationTime;
  }

  /** Returns the delivery metadata produced by the last acquire operation. */
  std::shared_ptr<FrameRead> getFrameRead() const {
    return frameRead;
  }

  /** Clears output references only after native flush has successfully reclaimed them. */
  void reset();

  /** Invalidates outstanding credentials without forgetting an output still owned by the codec. */
  void invalidate();

  /** Attempts to release any retained native output during teardown, even after invalidation. */
  bool discardPendingOutput(CodecOutputSource& source);

 private:
  CodecTimeline& timeline;
  int64_t pendingOutputIndex = -1;
  int64_t outputTimestamp = 0;
  int64_t outputPresentationTime = 0;
  bool outputEndPending = false;
  std::shared_ptr<FrameRead> frameRead = nullptr;

  bool releasePendingOutput(CodecOutputSource& source, bool render);
};
}  // namespace pag
