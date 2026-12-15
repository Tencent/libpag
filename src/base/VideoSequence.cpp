/////////////////////////////////////////////////////////////////////////////////////////////////
//
//  Tencent is pleased to support the open source community by making libpag available.
//
//  Copyright (C) 2021 THL A29 Limited, a Tencent company. All rights reserved.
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

#include <cstdint>
#include "base/utils/Verify.h"
#include "codec/utils/H264SPSParser.h"
#include "pag/file.h"

namespace pag {
VideoFrame::~VideoFrame() {
  delete fileBytes;
}

VideoSequence::~VideoSequence() {
  for (auto frame : frames) {
    delete frame;
  }

  for (auto header : headers) {
    delete header;
  }

  delete MP4Header;
}

bool VideoSequence::verify() const {
  if (!Sequence::verify() || frames.empty()) {
    VerifyFailed();
    return false;
  }
  // alphaStartX and alphaStartY come straight from the file without any other check.
  // getVideoWidth() and getVideoHeight() add them to width and height, and that size is used both to
  // configure the decoder and to read the decoder's frame buffer, while the buffer is sized from the
  // bitstream. A file that declares a larger video than the stream contains would make that read go
  // out of bounds, so the declared size may not exceed the coded size in the sequence parameter set.
  // The coded size is a little larger than the cropped size a decoder displays, so this bounds the
  // height of the read but not the width of one row. The software decoder path additionally rejects
  // a frame whose planes are narrower than the declared width, see
  // SoftwareDecoderWrapper::onRenderFrame().
  H264FrameSize frameSize = {};
  if (headers.empty() || headers[0] == nullptr ||
      !ParseH264SPSFrameSize(headers[0]->data(), headers[0]->length(), &frameSize)) {
    VerifyFailed();
    return false;
  }
  // alphaStartX and alphaStartY are unbounded integers from the file, so the sum is computed in 64
  // bits: a 32-bit add near INT32_MAX wraps to a negative value that would still satisfy the
  // bounds below and let an oversized declaration reach the decoder.
  const int64_t declaredWidth = static_cast<int64_t>(alphaStartX) + width;
  const int64_t declaredHeight = static_cast<int64_t>(alphaStartY) + height;
  if (width > frameSize.width || height > frameSize.height || declaredWidth <= 0 ||
      declaredHeight <= 0 || declaredWidth > frameSize.width || declaredHeight > frameSize.height) {
    VerifyFailed();
    return false;
  }
  auto frameNotNull = [](VideoFrame* frame) {
    return frame != nullptr && frame->fileBytes != nullptr;
  };
  if (!std::all_of(frames.begin(), frames.end(), frameNotNull)) {
    VerifyFailed();
    return false;
  }
  auto headerNotNull = [](ByteData* header) { return header != nullptr; };
  if (!std::all_of(headers.begin(), headers.end(), headerNotNull)) {
    VerifyFailed();
    return false;
  }
  return true;
}

// Rounds a declared video size up to the even size the exporter produces. A size that overflows a
// 32-bit integer saturates toward INT32_MAX instead of wrapping: a wrapped size turns negative and
// silently passes the bounds checks in verify(), so it must stay visibly too large.
static int32_t ToVideoSize(int64_t value) {
  if (value % 2 == 1) {
    value += 1;
  }
  if (value > INT32_MAX) {
    return INT32_MAX;
  }
  if (value < INT32_MIN) {
    return INT32_MIN;
  }
  return static_cast<int32_t>(value);
}

// The exact total width and height of the picture were not recorded when the video sequence frame
// was exported，You need to do the calculation yourself with width and alphaStartX，
// If an odd size is encountered, the exporter plugin automatically increments by one，
// This matches the rules for exporter plugin。
int32_t VideoSequence::getVideoWidth() const {
  return ToVideoSize(static_cast<int64_t>(alphaStartX) + width);
}

int32_t VideoSequence::getVideoHeight() const {
  return ToVideoSize(static_cast<int64_t>(alphaStartY) + height);
}
}  // namespace pag
