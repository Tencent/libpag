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

#include <cstdint>
#include <map>
#include <thread>
#include <vector>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wdeprecated-literal-operator"
#include "nlohmann/json.hpp"
#pragma clang diagnostic pop
#include "codec/CodecContext.h"
#include "codec/utils/DecodeStream.h"
#include "pag/file.h"
#include "pag/pag.h"
#include "tgfx/core/Clock.h"
#include "tgfx/core/Task.h"
#include "utils/TestUtils.h"

namespace pag {
using namespace tgfx;
using nlohmann::json;

static VectorComposition* MakeVectorComposition(ID id) {
  auto composition = new VectorComposition();
  composition->id = id;
  composition->width = 100;
  composition->height = 100;
  composition->duration = 60;
  composition->frameRate = 30;
  return composition;
}

static PreComposeLayer* MakePreComposeLayer(ID compositionID) {
  auto reference = new Composition();
  reference->id = compositionID;
  reference->duration = 60;
  auto layer = PreComposeLayer::Wrap(reference).release();
  layer->id = compositionID;
  return layer;
}

static Layer* MakeLayer(ID id) {
  auto layer = new Layer();
  layer->id = id;
  layer->duration = 60;
  layer->transform = Transform2D::MakeDefault().release();
  return layer;
}

/**
 * 用例描述: 校验加载混淆过的错误 PAG 文件是否会崩溃。
 */
PAG_TEST(PAGFuzzTest, DecodeFiles) {
  auto files = GetAllPAGFiles("resources/fuzz");
  for (auto& file : files) {
    auto pagFile = PAGFile::Load(file);
    ASSERT_EQ(pagFile, nullptr);
  }
}

/**
 * 用例描述: 校验预合成循环引用的文件不会导致栈溢出。
 */
PAG_TEST(PAGFuzzTest, PreComposeReferenceCycle) {
  auto leafComposition = MakeVectorComposition(1);
  auto mainComposition = MakeVectorComposition(2);
  mainComposition->layers.push_back(MakePreComposeLayer(leafComposition->id));

  std::vector<Composition*> compositions = {leafComposition, mainComposition};
  Codec::InstallReferences(compositions);
  auto file = Codec::VerifyAndMake(compositions, {});
  ASSERT_NE(file, nullptr);

  auto validBytes = Codec::Encode(file);
  ASSERT_NE(validBytes, nullptr);
  ASSERT_NE(File::Load(validBytes->data(), validBytes->length()), nullptr);

  // 让预合成图层指回主合成自身，编码后即得到循环引用的文件。
  static_cast<PreComposeLayer*>(mainComposition->layers[0])->composition = mainComposition;
  auto cycleBytes = Codec::Encode(file);
  ASSERT_NE(cycleBytes, nullptr);
  ASSERT_EQ(File::Load(cycleBytes->data(), cycleBytes->length()), nullptr);
}

// Builds a chain of compositions, each one references the next by a pre-compose layer.
static std::vector<Composition*> MakePreComposeChain(int count, bool reversed) {
  std::vector<Composition*> compositions(count);
  for (int i = 0; i < count; i++) {
    auto composition = MakeVectorComposition(static_cast<ID>(i + 1));
    if (i + 1 < count) {
      composition->layers.push_back(MakePreComposeLayer(static_cast<ID>(i + 2)));
    }
    compositions[reversed ? count - 1 - i : i] = composition;
  }
  return compositions;
}

/**
 * 用例描述: 校验预合成嵌套过深的文件不会导致栈溢出。
 */
PAG_TEST(PAGFuzzTest, PreComposeNestingDepth) {
  // Should be the same as MaxCompositionNestingDepth in Codec.cpp.
  const int maxDepth = 128;
  auto compositions = MakePreComposeChain(maxDepth, false);
  Codec::InstallReferences(compositions);
  ASSERT_NE(Codec::VerifyAndMake(compositions, {}), nullptr);

  compositions = MakePreComposeChain(maxDepth + 1, false);
  Codec::InstallReferences(compositions);
  ASSERT_EQ(Codec::VerifyAndMake(compositions, {}), nullptr);

  compositions = MakePreComposeChain(maxDepth + 1, true);
  Codec::InstallReferences(compositions);
  ASSERT_EQ(Codec::VerifyAndMake(compositions, {}), nullptr);

  compositions = MakePreComposeChain(maxDepth * 2, false);
  Codec::InstallReferences(compositions);
  ASSERT_EQ(Codec::VerifyAndMake(compositions, {}), nullptr);
}

/**
 * 用例描述: 校验图层父级链成环的文件不会导致死循环。
 */
PAG_TEST(PAGFuzzTest, LayerParentCycle) {
  auto mainComposition = MakeVectorComposition(1);
  auto layer = MakeLayer(2);
  mainComposition->layers.push_back(layer);

  std::vector<Composition*> compositions = {mainComposition};
  Codec::InstallReferences(compositions);
  auto file = Codec::VerifyAndMake(compositions, {});
  ASSERT_NE(file, nullptr);

  auto validBytes = Codec::Encode(file);
  ASSERT_NE(validBytes, nullptr);
  ASSERT_NE(File::Load(validBytes->data(), validBytes->length()), nullptr);

  layer->parent = layer;
  auto bytes = Codec::Encode(file);
  ASSERT_NE(bytes, nullptr);
  ASSERT_EQ(File::Load(bytes->data(), bytes->length()), nullptr);
}

/**
 * 用例描述: 校验合法的图层父级链可以通过，成环的父级链会被拒绝。
 */
PAG_TEST(PAGFuzzTest, LayerParentChain) {
  auto mainComposition = MakeVectorComposition(1);
  auto firstLayer = MakeLayer(2);
  auto secondLayer = MakeLayer(3);
  auto thirdLayer = MakeLayer(4);
  mainComposition->layers = {firstLayer, secondLayer, thirdLayer};

  std::vector<Composition*> compositions = {mainComposition};
  Codec::InstallReferences(compositions);
  secondLayer->parent = firstLayer;
  thirdLayer->parent = secondLayer;
  auto file = Codec::VerifyAndMake(compositions, {});
  ASSERT_NE(file, nullptr);

  auto validBytes = Codec::Encode(file);
  ASSERT_NE(validBytes, nullptr);
  ASSERT_NE(File::Load(validBytes->data(), validBytes->length()), nullptr);

  firstLayer->parent = secondLayer;
  secondLayer->parent = firstLayer;
  auto cycleBytes = Codec::Encode(file);
  ASSERT_NE(cycleBytes, nullptr);
  ASSERT_EQ(File::Load(cycleBytes->data(), cycleBytes->length()), nullptr);
}

/**
 * 用例描述: 校验循环引用的合成在更新静态时间区间时不会无限递归。
 */
PAG_TEST_PRIVATE(PAGFuzzTest, StaticTimeRangesCycle) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
    auto firstComposition = MakeVectorComposition(1);
    auto secondComposition = MakeVectorComposition(2);
    firstComposition->layers.push_back(MakePreComposeLayer(secondComposition->id));
    secondComposition->layers.push_back(MakePreComposeLayer(firstComposition->id));

    std::vector<Composition*> compositions = {firstComposition, secondComposition};
    Codec::InstallReferences(compositions);

    // The cyclic reference is rejected by the codec, so the recursion is triggered directly here
    // to cover the flag ordering in VectorComposition::updateStaticTimeRanges().
    firstComposition->updateStaticTimeRanges();

    ASSERT_TRUE(firstComposition->staticTimeRangeUpdated);
    ASSERT_TRUE(secondComposition->staticTimeRangeUpdated);
    ASSERT_FALSE(firstComposition->staticTimeRanges.empty());
    ASSERT_FALSE(secondComposition->staticTimeRanges.empty());

    delete firstComposition;
    delete secondComposition;
  )
  // clang-format on
}

/**
 * 用例描述: 校验数组长度只有在剩余字节足够容纳时才会被接受。
 */
PAG_TEST(PAGFuzzTest, DecodeArrayLength) {
  // clang-format off
  static const uint8_t validBytes[] = {0x02, 0x01, 0x02};
  static const uint8_t packedBitsBytes[] = {0x04, 0xff, 0xff};
  static const uint8_t oversizedBytes[] = {0xff, 0xff, 0xff, 0xff, 0x0f};
  static const uint8_t truncatedBytes[] = {0x80};
  // clang-format on

  CodecContext validContext = {};
  DecodeStream validStream(&validContext, validBytes, sizeof(validBytes));
  ASSERT_EQ(validStream.readEncodedArrayLength(), 2u);
  ASSERT_FALSE(validContext.hasException());

  CodecContext packedBitsContext = {};
  DecodeStream packedBitsStream(&packedBitsContext, packedBitsBytes, sizeof(packedBitsBytes));
  ASSERT_EQ(packedBitsStream.readEncodedArrayLength(3), 4u);
  ASSERT_FALSE(packedBitsContext.hasException());

  CodecContext oversizedContext = {};
  DecodeStream oversizedStream(&oversizedContext, oversizedBytes, sizeof(oversizedBytes));
  ASSERT_EQ(oversizedStream.readEncodedArrayLength(), 0u);
  ASSERT_TRUE(oversizedContext.hasException());

  CodecContext truncatedContext = {};
  DecodeStream truncatedStream(&truncatedContext, truncatedBytes, sizeof(truncatedBytes));
  ASSERT_EQ(truncatedStream.readEncodedArrayLength(), 0u);
  ASSERT_TRUE(truncatedContext.hasException());
}

/**
 * 用例描述: 校验声明长度远超剩余字节的数组不会按声明长度分配内存。
 */
PAG_TEST(PAGFuzzTest, OversizedArrayLength) {
  // clang-format off
  // PAG header + tag 83 (EditableIndices) + tag 94 (ImageScaleModes), each declaring 0xFFFFFFFF
  // items in a 5-byte payload.
  static const uint8_t editableIndices[] = {0x50, 0x41, 0x47, 0x01, 0x09, 0x00, 0x00, 0x00, 0x55,
                                            0xc5, 0x14, 0xff, 0xff, 0xff, 0xff, 0x0f, 0x00, 0x00};
  static const uint8_t imageScaleModes[] = {0x50, 0x41, 0x47, 0x01, 0x09, 0x00, 0x00, 0x00, 0x55,
                                            0x85, 0x17, 0xff, 0xff, 0xff, 0xff, 0x0f, 0x00, 0x00};
  // clang-format on

  // 按声明长度分配会申请 16GB 并空转约 43 亿次，因此用耗时兜住回归。
  auto startTime = tgfx::Clock::Now();
  ASSERT_EQ(PAGFile::Load(editableIndices, sizeof(editableIndices)), nullptr);
  ASSERT_EQ(PAGFile::Load(imageScaleModes, sizeof(imageScaleModes)), nullptr);
  ASSERT_LT(tgfx::Clock::Now() - startTime, 2000000);
}

/**
 * 用例描述: 校验视频序列声明的尺寸溢出时会被拒绝，且不会回绕成负数。
 */
PAG_TEST_PRIVATE(PAGFuzzTest, VideoSequenceSizeOverflow) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
    auto pagFile = LoadPAGFile("resources/apitest/video_sequence_with_mp4header.pag");
    ASSERT_NE(pagFile, nullptr);
    auto preComposeLayer = static_cast<const PreComposeLayer*>(pagFile->getLayer());
    ASSERT_NE(preComposeLayer->composition, nullptr);
    ASSERT_EQ(preComposeLayer->composition->type(), CompositionType::Video);
    auto videoComposition = static_cast<VideoComposition*>(preComposeLayer->composition);
    ASSERT_FALSE(videoComposition->sequences.empty());
    auto videoSequence = videoComposition->sequences.at(0);
    ASSERT_TRUE(videoSequence->verify());

    videoSequence->alphaStartX = INT32_MAX;
    ASSERT_FALSE(videoSequence->verify());
    ASSERT_EQ(videoSequence->getVideoWidth(), INT32_MAX);

    videoSequence->alphaStartX = 0;
    videoSequence->alphaStartY = INT32_MIN;
    ASSERT_FALSE(videoSequence->verify());
    ASSERT_LE(videoSequence->getVideoHeight(), 0);

    videoSequence->alphaStartY = 0;
    ASSERT_TRUE(videoSequence->verify());
  )
  // clang-format on
}
}  // namespace pag
