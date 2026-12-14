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
#include "codec/Attributes.h"
#include "codec/CodecContext.h"
#include "codec/tags/BitmapSequence.h"
#include "codec/tags/EditableIndices.h"
#include "codec/tags/FileAttributes.h"
#include "codec/tags/FontTables.h"
#include "codec/tags/ImageScaleModes.h"
#include "codec/tags/ImageTables.h"
#include "codec/tags/MarkerTag.h"
#include "codec/tags/VideoSequence.h"
#include "codec/tags/effects/EffectCompositingOption.h"
#include "codec/utils/DecodeStream.h"
#include "pag/file.h"
#include "pag/pag.h"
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
 * 用例描述: 校验过大的数组长度会报错而不是被静默截断。
 */
PAG_TEST(PAGFuzzTest, OversizedArrayLength) {
  static const uint8_t oversizedBytes[] = {0xe8, 0x07, 0x00};
  static const uint8_t oversizedTexts[] = {0x00, 0xe8, 0x07, 0x00};

  CodecContext imagesContext = {};
  DecodeStream imagesStream(&imagesContext, oversizedBytes, sizeof(oversizedBytes));
  ReadEditableIndices(&imagesStream);
  std::unique_ptr<std::vector<int>> images(imagesContext.editableImages);
  std::unique_ptr<std::vector<int>> texts(imagesContext.editableTexts);
  ASSERT_EQ(imagesContext.errorMessages,
            std::vector<std::string>{"Array length exceeds the remaining bytes."});
  ASSERT_TRUE(images->empty());

  CodecContext textsContext = {};
  DecodeStream textsStream(&textsContext, oversizedTexts, sizeof(oversizedTexts));
  ReadEditableIndices(&textsStream);
  std::unique_ptr<std::vector<int>> textImages(textsContext.editableImages);
  std::unique_ptr<std::vector<int>> textIndices(textsContext.editableTexts);
  ASSERT_EQ(textsContext.errorMessages,
            std::vector<std::string>{"Array length exceeds the remaining bytes."});
  ASSERT_TRUE(textIndices->empty());

  CodecContext modesContext = {};
  DecodeStream modesStream(&modesContext, oversizedBytes, sizeof(oversizedBytes));
  ReadImageScaleModes(&modesStream);
  std::unique_ptr<std::vector<PAGScaleMode>> modes(modesContext.imageScaleModes);
  ASSERT_EQ(modesContext.errorMessages,
            std::vector<std::string>{"Array length exceeds the remaining bytes."});
  ASSERT_EQ(modes, nullptr);

  CodecContext pathContext = {};
  DecodeStream pathStream(&pathContext, oversizedBytes, sizeof(oversizedBytes));
  auto path = ReadPath(&pathStream);
  ASSERT_EQ(pathContext.errorMessages,
            std::vector<std::string>{"Array length exceeds the remaining bytes."});
  ASSERT_TRUE(path->verbs.empty());
}

/**
 * 用例描述: 校验渐变数组的长度和截断错误，并保留合法色标。
 */
PAG_TEST(PAGFuzzTest, GradientArrayLength) {
  static const uint8_t oversizedAlpha[] = {0xe8, 0x07, 0x00};
  static const uint8_t oversizedColor[] = {0x00, 0xe8, 0x07};
  const uint8_t* samples[] = {oversizedAlpha, oversizedColor};
  for (auto sample : samples) {
    CodecContext context = {};
    DecodeStream stream(&context, sample, sizeof(oversizedAlpha));
    auto gradient = ReadGradientColor(&stream);
    ASSERT_EQ(context.errorMessages,
              std::vector<std::string>{"Array length exceeds the remaining bytes."});
    ASSERT_TRUE(gradient->alphaStops.empty());
    ASSERT_TRUE(gradient->colorStops.empty());
  }

  static const uint8_t validBytes[] = {1, 1, 0, 0, 0, 0, 255, 0, 0, 0, 0, 12, 34, 56};
  CodecContext validContext = {};
  DecodeStream validStream(&validContext, validBytes, sizeof(validBytes));
  auto gradient = ReadGradientColor(&validStream);
  ASSERT_FALSE(validContext.hasException());
  ASSERT_EQ(gradient->alphaStops.size(), 1u);
  ASSERT_EQ(gradient->colorStops.size(), 1u);
  ASSERT_EQ(gradient->alphaStops[0].opacity, 255);
  const Color expectedColor = {12, 34, 56};
  ASSERT_EQ(gradient->colorStops[0].color, expectedColor);

  static const uint8_t truncatedBytes[17] = {2, 2};
  CodecContext truncatedContext = {};
  DecodeStream truncatedStream(&truncatedContext, truncatedBytes, sizeof(truncatedBytes));
  auto truncated = ReadGradientColor(&truncatedStream);
  ASSERT_EQ(truncatedContext.errorMessages,
            std::vector<std::string>{"End of file was encountered."});
  ASSERT_EQ(truncated->alphaStops.size(), 2u);
  ASSERT_TRUE(truncated->colorStops.empty());
}

/**
 * 用例描述: 校验离散关键帧在分配前检查后续时间字节，截断时不再读取后续阶段。
 */
PAG_TEST(PAGFuzzTest, KeyframeArrayLength) {
  AttributeConfig<bool> config(AttributeType::DiscreteProperty, false);
  AttributeFlag flag = {true, true, false};
  static const uint8_t oversizedBytes[] = {0xe8, 0x07, 0x00};
  CodecContext oversizedContext = {};
  DecodeStream oversizedStream(&oversizedContext, oversizedBytes, sizeof(oversizedBytes));
  std::unique_ptr<Property<bool>> oversized(ReadProperty(&oversizedStream, config, flag));
  ASSERT_EQ(oversized, nullptr);
  ASSERT_EQ(oversizedContext.errorMessages,
            std::vector<std::string>{"Array length exceeds the remaining bytes."});

  static const uint8_t validBytes[] = {2, 0, 1, 2, 5};
  CodecContext validContext = {};
  DecodeStream validStream(&validContext, validBytes, sizeof(validBytes));
  std::unique_ptr<Property<bool>> valid(ReadProperty(&validStream, config, flag));
  ASSERT_NE(valid, nullptr);
  ASSERT_FALSE(validContext.hasException());
  ASSERT_TRUE(valid->animatable());
  auto animatable = static_cast<AnimatableProperty<bool>*>(valid.get());
  ASSERT_EQ(animatable->keyframes.size(), 2u);
  EXPECT_EQ(animatable->keyframes[0]->startTime, 0);
  EXPECT_EQ(animatable->keyframes[0]->endTime, 1);
  EXPECT_EQ(animatable->keyframes[1]->endTime, 2);
  EXPECT_TRUE(animatable->keyframes[0]->startValue);
  EXPECT_FALSE(animatable->keyframes[0]->endValue);
  EXPECT_TRUE(animatable->keyframes[1]->endValue);

  static const uint8_t truncatedBytes[] = {2, 0, 1};
  CodecContext truncatedContext = {};
  DecodeStream truncatedStream(&truncatedContext, truncatedBytes, sizeof(truncatedBytes));
  std::unique_ptr<Property<bool>> truncated(ReadProperty(&truncatedStream, config, flag));
  ASSERT_EQ(truncated, nullptr);
  ASSERT_EQ(truncatedContext.errorMessages,
            std::vector<std::string>{"End of file was encountered."});
}

/**
 * 用例描述: 渐变语料中的合法数组和关键帧继续正常加载。
 */
PAG_TEST(PAGFuzzTest, GradientFilesLoad) {
  auto files = GetAllPAGFiles("resources/gradient");
  ASSERT_FALSE(files.empty());
  for (const auto& file : files) {
    EXPECT_NE(PAGFile::Load(file), nullptr) << file;
  }
}

/**
 * 用例描述: 校验计数驱动的表及序列不会按畸形长度预分配记录。
 */
PAG_TEST(PAGFuzzTest, RecordArrayLengths) {
  static const uint8_t oversizedBytes[] = {0xe8, 0x07};
  CodecContext fontsContext = {};
  DecodeStream fontsStream(&fontsContext, oversizedBytes, sizeof(oversizedBytes));
  ReadFontTables(&fontsStream);
  ASSERT_EQ(fontsContext.errorMessages,
            std::vector<std::string>{"Array length exceeds the remaining bytes."});
  ASSERT_TRUE(fontsContext.fontIDMap.empty());

  CodecContext imagesContext = {};
  DecodeStream imagesStream(&imagesContext, oversizedBytes, sizeof(oversizedBytes));
  ReadImageTables(&imagesStream, &imagesContext.images);
  ASSERT_EQ(imagesContext.errorMessages,
            std::vector<std::string>{"Array length exceeds the remaining bytes."});
  ASSERT_TRUE(imagesContext.images.empty());

  CodecContext markersContext = {};
  DecodeStream markersStream(&markersContext, oversizedBytes, sizeof(oversizedBytes));
  std::vector<Marker*> markers;
  ReadMarkerList(&markersStream, &markers);
  ASSERT_EQ(markersContext.errorMessages,
            std::vector<std::string>{"Array length exceeds the remaining bytes."});
  ASSERT_TRUE(markers.empty());

  CodecContext sequenceContext = {};
  EncodeStream bitmapBytes(&sequenceContext);
  bitmapBytes.writeEncodedInt32(1);
  bitmapBytes.writeEncodedInt32(1);
  bitmapBytes.writeFloat(30);
  bitmapBytes.writeEncodedUint32(1000);
  auto bitmapData = bitmapBytes.release();
  DecodeStream bitmapStream(&sequenceContext, bitmapData->data(), bitmapData->length());
  std::unique_ptr<BitmapSequence> bitmap(ReadBitmapSequence(&bitmapStream));
  ASSERT_EQ(sequenceContext.errorMessages,
            std::vector<std::string>{"Array length exceeds the remaining bytes."});
  ASSERT_TRUE(bitmap->frames.empty());

  CodecContext videoContext = {};
  EncodeStream videoBytes(&videoContext);
  videoBytes.writeEncodedInt32(1);
  videoBytes.writeEncodedInt32(1);
  videoBytes.writeFloat(30);
  videoBytes.writeEncodedUint32(0);
  videoBytes.writeEncodedUint32(0);
  videoBytes.writeEncodedUint32(1000);
  auto videoData = videoBytes.release();
  DecodeStream videoStream(&videoContext, videoData->data(), videoData->length());
  std::unique_ptr<VideoSequence> video(ReadVideoSequence(&videoStream, false));
  ASSERT_EQ(videoContext.errorMessages,
            std::vector<std::string>{"Array length exceeds the remaining bytes."});
  ASSERT_TRUE(video->frames.empty());

  CodecContext warningsContext = {};
  static const uint8_t warningsBytes[] = {0, 0, 0, 0, 0, 0, 0xe8, 0x07};
  DecodeStream warningsStream(&warningsContext, warningsBytes, sizeof(warningsBytes));
  FileAttributes attributes = {};
  ReadFileAttributes(&warningsStream, &attributes);
  ASSERT_EQ(warningsContext.errorMessages,
            std::vector<std::string>{"Array length exceeds the remaining bytes."});
  ASSERT_TRUE(attributes.warnings.empty());

  CodecContext masksContext = {};
  DecodeStream masksStream(&masksContext, oversizedBytes, sizeof(oversizedBytes));
  Effect effect;
  BlockConfig block;
  EffectCompositingOptionTag(&block, &effect);
  AttributeFlag flag = {true, false, false};
  ASSERT_EQ(block.configs.size(), block.targets.size());
  size_t masksIndex = block.configs.size();
  for (size_t i = 0; i < block.configs.size(); i++) {
    if (block.configs[i]->attributeType == AttributeType::Custom) {
      ASSERT_EQ(masksIndex, block.configs.size()) << "存在多个 Custom 属性，无法唯一定位遮罩引用。";
      masksIndex = i;
    }
  }
  ASSERT_LT(masksIndex, block.configs.size()) << "未找到遮罩引用的 Custom 属性。";
  block.configs[masksIndex]->readAttribute(&masksStream, flag, block.targets[masksIndex]);
  ASSERT_EQ(masksContext.errorMessages,
            std::vector<std::string>{"Array length exceeds the remaining bytes."});
  ASSERT_TRUE(effect.maskReferences.empty());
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
