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
//  license is distributed on an "AS IS" basis, without warranties or conditions of any kind,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include "image-correction/ImageColorCorrectionParser.h"
#include "image-correction/ImageCorrectionBudget.h"
#include "image-correction/ImageCorrectionInjector.h"
#include "pagx/PAGImage.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXImporter.h"
#include "pagx/nodes/Image.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/Image.h"
#include "utils/ProjectPath.h"
#include "utils/TestUtils.h"

namespace pag {
namespace {

constexpr int VALUE_COUNT = pagx::COLOR_CORRECTION_VALUE_COUNT;

std::string MakeResourcesXML(const std::vector<std::string>& ids) {
  std::string xml =
      "<pagx width=\"100\" height=\"100\">\n  <Layer id=\"L\" width=\"100\" height=\"100\"/>\n";
  xml += "  <Resources>\n";
  for (const auto& id : ids) {
    xml += "    <Image id=\"" + id + "\" source=\"hash:" + id + "\"/>\n";
  }
  xml += "  </Resources>\n</pagx>\n";
  return xml;
}

std::shared_ptr<pagx::PAGXDocument> MakeDocumentWithImages(const std::vector<std::string>& ids) {
  return pagx::PAGXImporter::FromXML(MakeResourcesXML(ids));
}

std::string EncodeLegacyKey(const std::array<float, VALUE_COUNT>& values) {
  std::string key = {};
  for (auto value : values) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    char buffer[9] = {};
    std::snprintf(buffer, sizeof(buffer), "%08x", bits);
    key += buffer;
  }
  return key;
}

std::array<float, VALUE_COUNT> MakeValues(float exposure, float contrast, float saturation) {
  auto values = std::array<float, VALUE_COUNT>();
  values.fill(0);
  values[0] = exposure;
  values[1] = contrast;
  values[2] = saturation;
  return values;
}

std::shared_ptr<tgfx::Image> MakeDecodedImage() {
  auto data =
      tgfx::Data::MakeFromFile(ProjectPath::Absolute("resources/apitest/imageReplacement.png"));
  if (data == nullptr) {
    return nullptr;
  }
  return tgfx::Image::MakeFromEncoded(data);
}

}  // namespace

/**
 * Test case: the five parse states are distinguished, including boundary values, non-numeric
 * tokens and out-of-range magnitudes.
 */
PAGX_TEST(PAGXImageCorrectionTest, ParseReportsEveryState) {
  auto doc = MakeDocumentWithImages({"img"});
  ASSERT_TRUE(doc != nullptr);
  auto* image = doc->findNode<pagx::Image>("img");
  ASSERT_TRUE(image != nullptr);
  auto correction = pagx::ColorCorrection();

  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Absent);

  image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0,0,0,0,0,0,0";
  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Inactive);

  image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0.5,-0.25,0,0.125,0,0,0";
  ASSERT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Active);
  EXPECT_FLOAT_EQ(correction.exposure, 0.5f);
  EXPECT_FLOAT_EQ(correction.contrast, -0.25f);
  EXPECT_FLOAT_EQ(correction.temperature, 0.125f);

  image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "2:0.5,0,0,0,0,0,0";
  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction),
            pagx::ColorCorrectionState::UnsupportedVersion);

  image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0.5,0,0";
  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Invalid);

  image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0.5,0,0,0,0,0,0,0";
  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Invalid);

  image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:abc,0,0,0,0,0,0";
  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Invalid);

  image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:nan,0,0,0,0,0,0";
  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Invalid);

  image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:9,0,0,0,0,0,0";
  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Invalid);

  image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:-9,0,0,0,0,0,0";
  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Invalid);

  image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:8,0,0,0,0,0,0";
  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Active);
  EXPECT_FLOAT_EQ(correction.exposure, 8.0f);

  image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:-8,-0,-0,-0,-0,-0,-0";
  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Active);

  image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:-0,-0,-0,-0,-0,-0,-0";
  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Inactive);
}

/**
 * Test case: customData is authoritative. Once the key exists, a historical path suffix is never
 * consulted, even when the customData value itself is unusable.
 */
PAGX_TEST(PAGXImageCorrectionTest, CustomDataOverridesLegacyPath) {
  auto doc = MakeDocumentWithImages({"img"});
  ASSERT_TRUE(doc != nullptr);
  auto* image = doc->findNode<pagx::Image>("img");
  ASSERT_TRUE(image != nullptr);
  image->filePath = "hash:abc" + std::string(pagx::COLOR_CORRECTION_PATH_MARKER) +
                    EncodeLegacyKey(MakeValues(0.5f, 0, 0));
  auto correction = pagx::ColorCorrection();
  ASSERT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Active);
  EXPECT_FLOAT_EQ(correction.exposure, 0.5f);

  image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "9:0.5,0,0,0,0,0,0";
  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction),
            pagx::ColorCorrectionState::UnsupportedVersion);
}

/**
 * Test case: the historical path suffix is decoded when customData has no key, and an all-zero set
 * is Inactive so it never reaches baking.
 */
PAGX_TEST(PAGXImageCorrectionTest, LegacyPathIsReadWithoutCustomData) {
  auto doc = MakeDocumentWithImages({"img"});
  ASSERT_TRUE(doc != nullptr);
  auto* image = doc->findNode<pagx::Image>("img");
  ASSERT_TRUE(image != nullptr);
  auto correction = pagx::ColorCorrection();

  image->filePath = "hash:abc" + std::string(pagx::COLOR_CORRECTION_PATH_MARKER) +
                    EncodeLegacyKey(MakeValues(-0.25f, 0.5f, 0));
  ASSERT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Active);
  EXPECT_FLOAT_EQ(correction.exposure, -0.25f);
  EXPECT_FLOAT_EQ(correction.contrast, 0.5f);

  image->filePath = "hash:abc" + std::string(pagx::COLOR_CORRECTION_PATH_MARKER) +
                    EncodeLegacyKey(MakeValues(0, 0, 0));
  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Inactive);

  image->filePath = "hash:abc" + std::string(pagx::COLOR_CORRECTION_PATH_MARKER) + "abc";
  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Invalid);

  image->filePath = "hash:abc";
  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Absent);
}

/**
 * Test case: an embedded NUL in a legacy key is not treated as a hex digit and leaves the caller's
 * parameters untouched.
 */
PAGX_TEST(PAGXImageCorrectionTest, LegacyPathRejectsEmbeddedNul) {
  auto doc = MakeDocumentWithImages({"img"});
  ASSERT_TRUE(doc != nullptr);
  auto* image = doc->findNode<pagx::Image>("img");
  ASSERT_TRUE(image != nullptr);
  std::string key = "1234";
  key.push_back('\0');
  key += "abc";
  ASSERT_EQ(key.size(), 8u);
  image->filePath = "hash:abc" + std::string(pagx::COLOR_CORRECTION_PATH_MARKER) + key;

  auto correction = pagx::ColorCorrection();
  correction.exposure = 0.5f;
  EXPECT_EQ(pagx::ParseColorCorrection(*image, &correction), pagx::ColorCorrectionState::Invalid);
  EXPECT_FLOAT_EQ(correction.exposure, 0.5f);
}

/**
 * Test case: canonical() identifies a parameter set, folding negative zero into zero so the cache
 * key matches what is rendered.
 */
PAGX_TEST(PAGXImageCorrectionTest, CanonicalKeyFoldsNegativeZero) {
  auto positive = pagx::ColorCorrection();
  positive.exposure = 0.5f;
  positive.contrast = 0;
  auto negativeZero = pagx::ColorCorrection();
  negativeZero.exposure = 0.5f;
  negativeZero.contrast = -0.0f;
  EXPECT_EQ(positive.canonical(), negativeZero.canonical());

  auto different = pagx::ColorCorrection();
  different.exposure = 0.5f;
  different.contrast = 0.125f;
  EXPECT_NE(positive.canonical(), different.canonical());

  auto inactive = pagx::ColorCorrection();
  EXPECT_FALSE(inactive.isActive());
  inactive.shadows = -0.5f;
  EXPECT_TRUE(inactive.isActive());
}

/**
 * Test case: active parameter sets are counted after deduplication, which is the number of corrected
 * textures an injection adds.
 */
PAGX_TEST(PAGXImageCorrectionTest, ActiveParametersAreCountedAfterDeduplication) {
  auto doc = MakeDocumentWithImages({"img1", "img2", "img3", "img4"});
  ASSERT_TRUE(doc != nullptr);
  auto refs = doc->getImageNodesByFilePath("hash:img1");
  ASSERT_EQ(refs.size(), 1u);
  auto* first = refs[0].image;
  auto* second = doc->findNode<pagx::Image>("img2");
  auto* third = doc->findNode<pagx::Image>("img3");
  auto* fourth = doc->findNode<pagx::Image>("img4");
  ASSERT_TRUE(first != nullptr && second != nullptr && third != nullptr && fourth != nullptr);
  first->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0.5,0,0,0,0,0,0";
  second->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0.5,0,0,0,0,0,0";
  third->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0,0.5,0,0,0,0,0";
  fourth->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0,0,0,0,0,0,0";

  auto all = doc->getImageNodes();
  EXPECT_TRUE(pagx::HasActiveColorCorrection(all));
  EXPECT_EQ(pagx::CountActiveColorCorrections(all), 2u);
  const auto summary = pagx::SummarizeImageCorrections(all);
  EXPECT_EQ(summary.activeVariants, 2u);
  EXPECT_EQ(summary.worstState, pagx::ColorCorrectionState::Active);
}

/**
 * Test case: the shared footprint estimate applies the mipmap multiplier for each active variant
 * and rejects unusable dimensions without overflowing.
 */
PAGX_TEST(PAGXImageCorrectionTest, CorrectedTextureEstimateHandlesInvalidDimensions) {
  EXPECT_EQ(pagx::EstimateCorrectedTextureBytes(0, 10), 0u);
  EXPECT_EQ(pagx::EstimateCorrectedTextureBytes(10, -1), 0u);
  EXPECT_EQ(pagx::EstimateCorrectedBytes(10.0f, 10.0f, 0), 0u);
  EXPECT_EQ(pagx::EstimateCorrectedBytes(0.0f, 10.0f, 2), 0u);

  const uint64_t oneTexture = static_cast<uint64_t>(10 * 10 * 4 * 4 / 3);
  EXPECT_EQ(pagx::EstimateCorrectedTextureBytes(10, 10), oneTexture);
  EXPECT_EQ(pagx::EstimateCorrectedBytes(10.0f, 10.0f, 3), oneTexture * 3);
}

/**
 * Test case: eviction ignores visible and protected paths, and releases the largest off-viewport
 * entries first until the requested byte deficit is covered.
 */
PAGX_TEST(PAGXImageCorrectionTest, CorrectionEvictionPrefersLargeOffscreenEntries) {
  const std::vector<pagx::CorrectionBudgetEntry> entries = {
      {"visible", 1000, true},
      {"offscreen-small", 50, false},
      {"protected", 500, false},
      {"offscreen-large", 100, false},
  };
  const auto plan = pagx::PlanCorrectionEvictions(entries, 120, "protected");
  EXPECT_TRUE(plan.satisfiesNeed);
  EXPECT_EQ(plan.freedBytes, 150u);
  ASSERT_EQ(plan.paths.size(), 2u);
  EXPECT_EQ(plan.paths[0], "offscreen-large");
  EXPECT_EQ(plan.paths[1], "offscreen-small");
}

/**
 * Test case: when every resident correction is visible, the new correction is rejected instead of
 * degrading a visible path.
 */
PAGX_TEST(PAGXImageCorrectionTest, CorrectionEvictionRejectsWhenAllCandidatesAreVisible) {
  const std::vector<pagx::CorrectionBudgetEntry> entries = {
      {"visible-a", 100, true},
      {"visible-b", 200, true},
  };
  const auto plan = pagx::PlanCorrectionEvictions(entries, 100, "new-path");
  EXPECT_FALSE(plan.satisfiesNeed);
  EXPECT_EQ(plan.freedBytes, 0u);
  EXPECT_TRUE(plan.paths.empty());
}

/**
 * Test case: only evicted paths that are visible again are selected for restoration, up to the
 * per-frame limit.
 */
PAGX_TEST(PAGXImageCorrectionTest, CorrectionRestoreSelectsVisiblePathsWithinLimit) {
  const std::vector<pagx::CorrectionBudgetEntry> entries = {
      {"offscreen", 100, false},
      {"visible-a", 100, true},
      {"visible-b", 100, true},
      {"visible-c", 100, true},
  };
  const auto selected = pagx::SelectCorrectionsToRestore(entries, 2);
  ASSERT_EQ(selected.size(), 2u);
  EXPECT_EQ(selected[0], "visible-a");
  EXPECT_EQ(selected[1], "visible-b");
}

/**
 * Test case: a path mixing one Active and one Inactive node allocates one corrected variant, and
 * the Active state is reported as the worst state.
 */
PAGX_TEST(PAGXImageCorrectionTest, MixedActiveAndInactiveNodesShareOneVariant) {
  auto doc = MakeDocumentWithImages({"active", "inactive"});
  ASSERT_TRUE(doc != nullptr);
  auto* active = doc->findNode<pagx::Image>("active");
  auto* inactive = doc->findNode<pagx::Image>("inactive");
  ASSERT_TRUE(active != nullptr && inactive != nullptr);
  active->filePath = "hash:shared";
  inactive->filePath = "hash:shared";
  active->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0.5,0,0,0,0,0,0";
  inactive->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0,0,0,0,0,0,0";

  const auto refs = doc->getImageNodesByFilePath("hash:shared");
  ASSERT_EQ(refs.size(), 2u);
  const auto summary = pagx::SummarizeImageCorrections(refs);
  EXPECT_EQ(summary.activeVariants, 1u);
  EXPECT_EQ(summary.worstState, pagx::ColorCorrectionState::Active);
  EXPECT_EQ(pagx::CountActiveColorCorrections(refs), 1u);
}

/**
 * Test case: one injection overwrites every node of the batch, shares one corrected image between
 * nodes with equal parameters, and leaves nodes without active parameters on the source payload.
 */
PAGX_TEST(PAGXImageCorrectionTest, InjectCorrectedImagesCoversEveryNode) {
  auto doc = MakeDocumentWithImages({"img1", "img2", "img3"});
  ASSERT_TRUE(doc != nullptr);
  auto refs = doc->getImageNodes();
  ASSERT_EQ(refs.size(), 3u);
  refs[0].image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0.5,0,0,0,0,0,0";
  refs[1].image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0.5,0,0,0,0,0,0";
  refs[2].image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0,0,0,0,0,0,0";

  auto decoded = MakeDecodedImage();
  ASSERT_TRUE(decoded != nullptr);
  auto original =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/rotation.jpg"));
  ASSERT_TRUE(original != nullptr);
  pagx::InjectSource source = {};
  source.original = original;
  source.decoded = decoded;

  auto result = pagx::InjectCorrectedImages(refs, source);
  EXPECT_EQ(result.outcome(), pagx::InjectOutcome::Applied);
  EXPECT_TRUE(result.degraded.empty());
  ASSERT_EQ(result.corrected.size(), 1u);
  EXPECT_TRUE(result.correctedBytes > 0);

  auto corrected = pagx::LayerBuilder::GetNodeRuntimeImage(refs[0].image);
  ASSERT_TRUE(corrected != nullptr);
  EXPECT_NE(corrected, original);
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[1].image), corrected);
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[2].image), original);
}

/**
 * Test case: without a decoded source every active node is reported as degraded while the batch is
 * still applied, so no node keeps a stale payload.
 */
PAGX_TEST(PAGXImageCorrectionTest, InjectWithoutSourceDegradesActiveNodes) {
  auto doc = MakeDocumentWithImages({"img1", "img2"});
  ASSERT_TRUE(doc != nullptr);
  auto refs = doc->getImageNodes();
  ASSERT_EQ(refs.size(), 2u);
  refs[0].image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0.5,0,0,0,0,0,0";

  auto original =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/rotation.jpg"));
  ASSERT_TRUE(original != nullptr);
  pagx::InjectSource source = {};
  source.original = original;

  auto result = pagx::InjectCorrectedImages(refs, source);
  EXPECT_EQ(result.outcome(), pagx::InjectOutcome::AppliedWithFallback);
  ASSERT_EQ(result.degraded.size(), 1u);
  EXPECT_EQ(result.degraded[0], refs[0].image);
  EXPECT_TRUE(result.corrected.empty());
  EXPECT_EQ(result.correctedBytes, 0u);
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[0].image), original);
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[1].image), original);
}

/**
 * Test case: a byte-loaded batch with an empty original preserves every non-active node's existing
 * runtime image, including mixed invalid states. Active nodes still clear to Image::data when their
 * correction cannot be produced.
 */
PAGX_TEST(PAGXImageCorrectionTest, ByteInjectionPreservesNonActiveRuntimeImages) {
  auto doc = MakeDocumentWithImages({"active", "absent", "inactive", "invalid", "unsupported"});
  ASSERT_TRUE(doc != nullptr);
  auto refs = doc->getImageNodes();
  ASSERT_EQ(refs.size(), 5u);
  refs[0].image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0.5,0,0,0,0,0,0";
  refs[2].image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0,0,0,0,0,0,0";
  refs[3].image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "1:0.5,0,0";
  refs[4].image->customData[pagx::COLOR_CORRECTION_DATA_KEY] = "2:0.5,0,0,0,0,0,0";

  auto original =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/rotation.jpg"));
  ASSERT_TRUE(original != nullptr);
  std::vector<pagx::ImageRuntimePayload> initialPayloads = {};
  initialPayloads.reserve(refs.size());
  for (const auto& ref : refs) {
    initialPayloads.push_back({ref.owner, ref.image, original});
  }
  ASSERT_TRUE(doc->loadImages(initialPayloads));

  pagx::InjectSource source = {};
  source.decoded = MakeDecodedImage();
  ASSERT_TRUE(source.decoded != nullptr);
  auto result = pagx::InjectCorrectedImages(refs, source);
  EXPECT_EQ(result.outcome(), pagx::InjectOutcome::Applied);
  auto corrected = pagx::LayerBuilder::GetNodeRuntimeImage(refs[0].image);
  ASSERT_TRUE(corrected != nullptr);
  EXPECT_NE(corrected, original);
  for (size_t index = 1; index < refs.size(); ++index) {
    EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[index].image), original);
  }

  EXPECT_TRUE(pagx::ClearActiveInjectedImages(refs));
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[0].image), nullptr);
  for (size_t index = 1; index < refs.size(); ++index) {
    EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[index].image), original);
  }

  ASSERT_TRUE(doc->loadImages(initialPayloads));
  source.decoded = nullptr;
  result = pagx::InjectCorrectedImages(refs, source);
  EXPECT_EQ(result.outcome(), pagx::InjectOutcome::AppliedWithFallback);
  ASSERT_EQ(result.degraded.size(), 1u);
  EXPECT_EQ(result.degraded[0], refs[0].image);
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[0].image), nullptr);
  for (size_t index = 1; index < refs.size(); ++index) {
    EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[index].image), original);
  }
}

/**
 * Test case: clearing removes the runtime image from every node of the batch.
 */
PAGX_TEST(PAGXImageCorrectionTest, ClearInjectedImagesDropsEveryPayload) {
  auto doc = MakeDocumentWithImages({"img1", "img2"});
  ASSERT_TRUE(doc != nullptr);
  auto refs = doc->getImageNodes();
  ASSERT_EQ(refs.size(), 2u);
  auto original =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/rotation.jpg"));
  ASSERT_TRUE(original != nullptr);
  pagx::InjectSource source = {};
  source.original = original;
  ASSERT_EQ(pagx::InjectCorrectedImages(refs, source).outcome(), pagx::InjectOutcome::Applied);
  ASSERT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[0].image), original);
  ASSERT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[1].image), original);

  EXPECT_TRUE(pagx::ClearInjectedImages(refs));
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[0].image), nullptr);
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[1].image), nullptr);

  EXPECT_TRUE(pagx::ClearInjectedImages({}));
}

/**
 * Test case: a batch holding an invalid ref is rejected before anything is written, so the nodes
 * keep their previous payload.
 */
PAGX_TEST(PAGXImageCorrectionTest, InjectRejectsInvalidRefs) {
  auto doc = MakeDocumentWithImages({"img1"});
  ASSERT_TRUE(doc != nullptr);
  auto refs = doc->getImageNodes();
  ASSERT_EQ(refs.size(), 1u);
  auto original =
      pagx::PAGImage::MakeFromPath(ProjectPath::Absolute("resources/apitest/rotation.jpg"));
  ASSERT_TRUE(original != nullptr);
  pagx::InjectSource source = {};
  source.original = original;
  ASSERT_EQ(pagx::InjectCorrectedImages(refs, source).outcome(), pagx::InjectOutcome::Applied);

  std::vector<pagx::ImageNodeRef> invalid = {};
  invalid.push_back(refs[0]);
  invalid.push_back({});
  auto result = pagx::InjectCorrectedImages(invalid, source);
  EXPECT_EQ(result.outcome(), pagx::InjectOutcome::NotApplied);
  EXPECT_FALSE(result.injected);
  EXPECT_EQ(pagx::LayerBuilder::GetNodeRuntimeImage(refs[0].image), original);
}

/**
 * Test case: an empty ref list reports success without touching anything, which is how a caller
 * distinguishes "nothing to inject" from a rejected batch.
 */
PAGX_TEST(PAGXImageCorrectionTest, InjectEmptyRefListSucceeds) {
  pagx::InjectSource source = {};
  auto result = pagx::InjectCorrectedImages({}, source);
  EXPECT_TRUE(result.injected);
  EXPECT_EQ(result.outcome(), pagx::InjectOutcome::Applied);
}

}  // namespace pag
