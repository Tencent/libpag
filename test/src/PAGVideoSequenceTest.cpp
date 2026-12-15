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

#include <cstdint>
#include "codec/TagHeader.h"
#include "codec/tags/VideoSequence.h"
#include "rendering/utils/MemoryCalculator.h"
#include "utils/TestUtils.h"

namespace pag {

// A video sequence declares its own width, height, alphaStartX and alphaStartY, and
// getVideoWidth()/getVideoHeight() add the offsets to the sizes. That declared size is what the
// decoder is configured with and what tgfx copies out of the decoder's frame buffer, so a file that
// declares more than the encoded stream contains must be rejected at load time. The bytes below are
// the offsets of the video sequence header inside the two assets, where an encoded int32 is stored
// for each field.
struct SequenceHeader {
  const char* path;
  size_t heightOffset;
  int32_t height;
  size_t alphaOffset;
  int32_t alphaValue;
};

// wz_mvp.pag packs the alpha plane below the color plane, so it sets alphaStartY.
// RootLayerVideoOffset.pag packs it side by side, so it sets alphaStartX. Both fields patched below
// are stored in two bytes in these assets.
static constexpr SequenceHeader SEQUENCE_HEADERS[] = {
    {"resources/apitest/wz_mvp.pag", 103, 253, 110, 258},
    {"assets/RootLayerVideoOffset.pag", 92, 1080, 98, 720},
};

// Encodes value the way the PAG writer does and fails when it does not fit in capacity.
static bool EncodeInt32(uint8_t* out, size_t capacity, int32_t value, size_t* encodedLength) {
  auto encoded = static_cast<uint32_t>(value < 0 ? -value : value) << 1;
  if (value < 0) {
    encoded |= 1;
  }
  size_t count = 0;
  while (true) {
    if (count >= capacity) {
      return false;
    }
    auto group = static_cast<uint8_t>(encoded & 0x7F);
    encoded >>= 7;
    if (encoded != 0) {
      out[count++] = static_cast<uint8_t>(group | 0x80);
    } else {
      out[count++] = group;
      break;
    }
  }
  *encodedLength = count;
  return true;
}

// Decodes the value stored in fieldLength bytes, to check a sample still starts from the value the
// asset declares.
static bool DecodeInt32(const uint8_t* data, size_t fieldLength, int32_t* value) {
  uint32_t encoded = 0;
  for (size_t i = 0; i < fieldLength; i++) {
    encoded |= static_cast<uint32_t>(data[i] & 0x7F) << (7 * i);
    if ((data[i] & 0x80) == 0) {
      if (i + 1 != fieldLength) {
        return false;
      }
      auto magnitude = static_cast<int32_t>(encoded >> 1);
      *value = (encoded & 1) != 0 ? -magnitude : magnitude;
      return true;
    }
  }
  return false;
}

// Returns a copy of the asset with the given field of its video sequence header replaced by
// newValue. The field currently has to hold originalValue and the new value has to need the same
// number of bytes, so the rest of the file stays readable. Returns nullptr if the asset does not
// have the expected layout.
static std::shared_ptr<tgfx::Data> MakeSample(const SequenceHeader& header, size_t offset,
                                              int32_t originalValue, int32_t newValue) {
  auto bytes = ReadFile(header.path);
  constexpr size_t fieldLength = 2;
  if (bytes == nullptr || bytes->size() <= offset + fieldLength) {
    return nullptr;
  }
  auto raw = static_cast<const uint8_t*>(bytes->data());
  int32_t value = 0;
  uint8_t encoded[4] = {};
  size_t encodedLength = 0;
  if (!DecodeInt32(raw + offset, fieldLength, &value) || value != originalValue ||
      !EncodeInt32(encoded, sizeof(encoded), newValue, &encodedLength) ||
      encodedLength != fieldLength) {
    return nullptr;
  }
  auto sample = tgfx::Data::MakeWithCopy(bytes->data(), bytes->size());
  auto writable = const_cast<uint8_t*>(static_cast<const uint8_t*>(sample->data()));
  memcpy(writable + offset, encoded, fieldLength);
  return sample;
}

static void ExpectLoadResult(const std::shared_ptr<tgfx::Data>& sample, bool expected) {
  if (sample == nullptr) {
    FAIL() << "failed to build the sample";
    return;
  }
  auto pagFile = PAGFile::Load(sample->data(), sample->size());
  if (expected) {
    EXPECT_NE(pagFile, nullptr);
  } else {
    EXPECT_EQ(pagFile, nullptr);
  }
}

static std::shared_ptr<tgfx::Data> MakeVideoSizeSample(const SequenceHeader& header, bool vertical,
                                                       int32_t size, int32_t alphaOffset) {
  SCOPED_TRACE(header.path);
  auto bytes = ReadFile(header.path);
  if (bytes == nullptr || bytes->size() <= 9) {
    ADD_FAILURE() << "视频样本不存在或文件头不完整。";
    return nullptr;
  }
  CodecContext context = {};
  auto raw = static_cast<const uint8_t*>(bytes->data());
  if (memcmp(raw, "PAG", 3) != 0 || raw[8] != 'U') {
    ADD_FAILURE() << "视频样本必须是未压缩的 PAG 文件。";
    return nullptr;
  }
  DecodeStream fileHeader(&context, raw + 4, 4);
  if (fileHeader.readUint32() != bytes->size() - 9) {
    ADD_FAILURE() << "视频样本的文件体长度与文件头不符。";
    return nullptr;
  }
  DecodeStream source(&context, raw + 9, static_cast<uint32_t>(bytes->size() - 9));
  EncodeStream body(&context);
  bool modified = false;
  while (source.bytesAvailable() > 0 && !context.hasException()) {
    auto tag = ReadTagHeader(&source);
    if (tag.code == TagCode::End) {
      WriteEndTag(&body);
      break;
    }
    auto payload = source.readBytes(tag.length);
    if (tag.code == TagCode::VideoCompositionBlock) {
      EncodeStream replacement(&context);
      replacement.writeEncodedUint32(payload.readEncodedUint32());
      auto hasAlpha = payload.readBoolean();
      replacement.writeBoolean(hasAlpha);
      if (!hasAlpha) {
        ADD_FAILURE() << "视频样本必须包含独立 alpha 通道。";
        return nullptr;
      }
      while (payload.bytesAvailable() > 0 && !context.hasException()) {
        auto nestedTag = ReadTagHeader(&payload);
        if (nestedTag.code == TagCode::End) {
          WriteEndTag(&replacement);
          break;
        }
        auto nestedPayload = payload.readBytes(nestedTag.length);
        if (nestedTag.code == TagCode::VideoSequence) {
          std::unique_ptr<VideoSequence> sequence(ReadVideoSequence(&nestedPayload, hasAlpha));
          if (context.hasException() || sequence == nullptr) {
            ADD_FAILURE() << "视频样本的 VideoSequence 无法解码。";
            return nullptr;
          }
          if (vertical) {
            if (size != 0) {
              sequence->height = size;
            }
            sequence->alphaStartY = alphaOffset;
          } else {
            if (size != 0) {
              sequence->width = size;
            }
            sequence->alphaStartX = alphaOffset;
          }
          EncodeStream sequenceBytes(&context);
          auto parameter = std::make_pair(sequence.get(), hasAlpha);
          WriteVideoSequence(&sequenceBytes, &parameter);
          WriteTagHeader(&replacement, &sequenceBytes, nestedTag.code);
          modified = true;
        } else {
          auto original = ByteData::MakeCopy(nestedPayload.data(), nestedPayload.length());
          WriteTagHeader(&replacement, original.get(), nestedTag.code);
        }
      }
      WriteTagHeader(&body, &replacement, tag.code);
    } else {
      auto original = ByteData::MakeCopy(payload.data(), payload.length());
      WriteTagHeader(&body, original.get(), tag.code);
    }
  }
  if (context.hasException() || !modified) {
    ADD_FAILURE() << "视频样本标签布局不符或缺少 VideoSequence。";
    return nullptr;
  }
  EncodeStream result(&context);
  for (int i = 0; i < 4; i++) {
    result.writeUint8(raw[i]);
  }
  result.writeUint32(body.length());
  result.writeUint8(raw[8]);
  result.writeBytes(&body);
  auto sample = result.release();
  if (context.hasException() || sample == nullptr) {
    ADD_FAILURE() << "修改后的视频样本编码失败。";
    return nullptr;
  }
  return tgfx::Data::MakeWithCopy(sample->data(), sample->length());
}

// The unmodified assets declare a video size that matches the encoded stream, so they still load.
PAG_TEST(PAGVideoSequenceTest, AcceptsDeclaredSizeMatchingStream) {
  for (auto& header : SEQUENCE_HEADERS) {
    ExpectLoadResult(ReadFile(header.path), true);
  }
}

// Raising the declared height makes the container claim a video that the encoded stream does not
// contain, which used to make the upload read past the decoder's frame buffer.
PAG_TEST(PAGVideoSequenceTest, RejectsDeclaredHeightLargerThanStream) {
  for (auto& header : SEQUENCE_HEADERS) {
    ExpectLoadResult(MakeSample(header, header.heightOffset, header.height, 4095), false);
  }
}

// The alpha offsets are added to the declared width and height, so a large one inflates the
// declared video size in the same way.
PAG_TEST(PAGVideoSequenceTest, RejectsAlphaStartBeyondImageSize) {
  for (auto& header : SEQUENCE_HEADERS) {
    ExpectLoadResult(MakeSample(header, header.alphaOffset, header.alphaValue, 4000), false);
  }
}

/**
 * 用例描述: 通过公共加载接口拒绝溢出和非正视频尺寸，所有编译器均注册该用例。
 */
PAG_TEST(PAGVideoSequenceTest, RejectsVideoSizeOverflowFromFile) {
  for (size_t i = 0; i < 2; i++) {
    const auto& header = SEQUENCE_HEADERS[i];
    auto vertical = i == 0;
    ExpectLoadResult(MakeVideoSizeSample(header, vertical, 0, header.alphaValue), true);
    ExpectLoadResult(MakeVideoSizeSample(header, vertical, 0, INT32_MAX), false);
    ExpectLoadResult(MakeVideoSizeSample(header, vertical, 0, -INT32_MAX), false);
  }
}

/**
 * 用例描述: 负偏移不能用来抵消超过编码尺寸的原始宽高。
 */
PAG_TEST(PAGVideoSequenceTest, RejectsOversizedDimensionsWithNegativeOffsets) {
  for (size_t i = 0; i < 2; i++) {
    const auto& header = SEQUENCE_HEADERS[i];
    auto vertical = i != 0;
    ExpectLoadResult(MakeVideoSizeSample(header, vertical, 2000000000, -1999999500), false);
  }
}

/**
 * 用例描述: 原始尺寸及总尺寸合法时保留历史负偏移兼容性。
 */
PAG_TEST(PAGVideoSequenceTest, AcceptsBoundedNegativeOffset) {
  ExpectLoadResult(MakeVideoSizeSample(SEQUENCE_HEADERS[0], false, 0, -1), true);
  ExpectLoadResult(MakeVideoSizeSample(SEQUENCE_HEADERS[1], true, 0, -1), true);
}

/**
 * 用例描述: 视频和位图资源内存计算使用 64 位乘法。
 */
PAG_TEST(PAGVideoSequenceTest, GraphicsMemoryUses64BitArithmetic) {
  VideoComposition video;
  video.duration = 1;
  auto sequence = new VideoSequence();
  sequence->width = 16384;
  sequence->height = 16384;
  sequence->alphaStartX = 1;
  video.sequences.push_back(sequence);
  auto videoLayer = PreComposeLayer::Wrap(&video);
  std::vector<TimeRange> ranges = {{0, 0}};
  std::unordered_map<void*, std::vector<TimeRange>*> timeRanges = {{&video, &ranges}};
  std::unordered_map<void*, tgfx::Point> scales;
  auto memories =
      MemoryCalculator::GetRootLayerGraphicsMemoriesPreFrame(videoLayer.get(), scales, timeRanges);
  EXPECT_EQ(memories, std::vector<int64_t>{3221225472LL});

  sequence->alphaStartX = 0;
  memories =
      MemoryCalculator::GetRootLayerGraphicsMemoriesPreFrame(videoLayer.get(), scales, timeRanges);
  EXPECT_EQ(memories, std::vector<int64_t>{2147483648LL});

  BitmapComposition bitmap;
  bitmap.duration = 1;
  auto bitmapSequence = new BitmapSequence();
  bitmapSequence->width = 32768;
  bitmapSequence->height = 32768;
  bitmap.sequences.push_back(bitmapSequence);
  auto bitmapLayer = PreComposeLayer::Wrap(&bitmap);
  timeRanges = {{&bitmap, &ranges}};
  memories =
      MemoryCalculator::GetRootLayerGraphicsMemoriesPreFrame(bitmapLayer.get(), scales, timeRanges);
  EXPECT_EQ(memories, std::vector<int64_t>{4294967296LL});
}

}  // namespace pag
