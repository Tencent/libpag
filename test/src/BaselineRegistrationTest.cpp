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

#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>
#include "base/PAGTest.h"
#include "gtest/gtest-spi.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/Task.h"
#include "utils/Baseline.h"
#include "utils/TestDir.h"

namespace pag {
namespace {
#if !defined(UPDATE_BASELINE) && defined(PAG_TEST_ACCESS_PRIVATE)
class BaselineCacheDirectory {
 public:
  explicit BaselineCacheDirectory(const std::string& name)
      : rootPath(TestDir::GetRoot() + "/out/BaselineRegistrationTest/" + name),
        baselinePath(rootPath + "/baseline"), cachePath(rootPath + "/cache"),
        outputPath(rootPath + "/output") {
  }

  ~BaselineCacheDirectory() {
    std::error_code error;
    std::filesystem::remove_all(rootPath, error);
    EXPECT_FALSE(error) << error.message();
  }

  /** Recreates an isolated cache fixture without touching the real baseline cache. */
  bool prepare() {
    std::error_code error;
    std::filesystem::remove_all(rootPath, error);
    if (error) {
      return false;
    }
    std::filesystem::create_directories(baselinePath, error);
    if (error) {
      return false;
    }
    std::filesystem::create_directories(cachePath, error);
    if (error) {
      return false;
    }
    std::ofstream marker(cachePath + "/toolchain.txt");
    marker << PAG_BASELINE_TOOLCHAIN << std::endl;
    marker.close();
    return !marker.fail();
  }

  const std::string rootPath;
  const std::string baselinePath;
  const std::string cachePath;
  const std::string outputPath;
};

static bool WriteBaselineTestFile(const std::string& path, const std::string& contents) {
  std::ofstream file(path, std::ios::binary);
  file << contents;
  file.close();
  return !file.fail();
}

#if !defined(__EMSCRIPTEN__)
static bool WriteVersionChangeCache(const BaselineCacheDirectory& directory) {
  return WriteBaselineTestFile(directory.baselinePath + "/version.json",
                               "{\"suite\":{\"image\":\"v2\"}}\n") &&
         WriteBaselineTestFile(directory.cachePath + "/version.json",
                               "{\"suite\":{\"image\":\"v1\"}}\n") &&
         WriteBaselineTestFile(directory.cachePath + "/md5.json",
                               "{\"suite\":{\"image\":\"old-digest\"}}\n");
}
#endif

static std::string ReadBaselineTestFile(const std::string& path) {
  std::ifstream file(path);
  return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
#endif

#if defined(TGFX_USE_METAL)
static void ExpectRegistrationFailure(const std::function<bool()>& compare) {
  testing::TestPartResultArray failures;
  bool result = true;
  {
    testing::ScopedFakeTestPartResultReporter reporter(
        testing::ScopedFakeTestPartResultReporter::INTERCEPT_ONLY_CURRENT_THREAD, &failures);
    result = compare();
  }
  EXPECT_FALSE(result);
  ASSERT_EQ(failures.size(), 1);
  EXPECT_EQ(failures.GetTestPartResult(0).type(), testing::TestPartResult::kNonFatalFailure);
  EXPECT_NE(std::string(failures.GetTestPartResult(0).message())
                .find("Shared-atlas pixel comparison requires a pixel-test declaration"),
            std::string::npos);
}
#endif
}  // namespace

PAG_TEST(BaselineRegistrationTest, UnmarkedCaseDoesNotRegisterPixels) {
  EXPECT_FALSE(PAGTest::IsPixelComparison());
}

#ifdef PAG_TEST_ACCESS_PRIVATE
PAG_TEST(BaselineRegistrationTest, NonGpuExceptionsAreLimitedToTheirKeys) {
  EXPECT_TRUE(Baseline::IsNonGpuPixelComparison("PAGImageTest", "image2", "PAGImageTest/image2"));
  EXPECT_FALSE(Baseline::IsNonGpuPixelComparison("PAGImageTest", "image2", "PAGImageTest/image"));
  EXPECT_FALSE(Baseline::IsNonGpuPixelComparison("PAGImageTest", "image3", "PAGImageTest/image2"));
  EXPECT_TRUE(Baseline::IsNonGpuPixelComparison("PAGXHtmlTest", "HtmlScreenshotCompare",
                                                "PAGXTest/html/sample"));
  EXPECT_FALSE(Baseline::IsNonGpuPixelComparison("PAGXHtmlTest", "HtmlScreenshotCompare",
                                                 "PAGXCliTest/RenderText"));
  EXPECT_FALSE(
      Baseline::IsNonGpuPixelComparison("PAGXCliTest", "Render_Text", "PAGXTest/html/sample"));
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
PAG_PIXEL_TEST(BaselineRegistrationTest, RegisteredCaseIsRecognizedBeforeComparison) {
  EXPECT_TRUE(PAGTest::IsPixelComparison());
  EXPECT_TRUE(Baseline::CheckPixelComparison("BaselineRegistrationTest/registered"));
}
#endif

#ifdef PAG_TEST_ACCESS_PRIVATE
PAG_PIXEL_TEST(BaselineRegistrationTest, RegisteredCaseIsRecognizedInTask) {
  bool recognized = false;
  auto task = tgfx::Task::Run([&recognized] {
    recognized = PAGTest::IsPixelComparison() &&
                 Baseline::CheckPixelComparison("BaselineRegistrationTest/registered-task", true);
  });
  ASSERT_NE(task, nullptr);
  task->wait();
  EXPECT_TRUE(recognized);
}
#endif

CLI_TEST(BaselineCliRegistrationTest, UnmarkedCommandDoesNotRegisterPixels) {
  EXPECT_FALSE(PAGTest::IsPixelComparison());
}

#ifdef PAG_TEST_ACCESS_PRIVATE
CLI_PIXEL_TEST(BaselineCliRegistrationTest, RegisteredCommandIsRecognizedBeforeComparison) {
  EXPECT_TRUE(PAGTest::IsPixelComparison());
  EXPECT_TRUE(Baseline::CheckPixelComparison("BaselineCliRegistrationTest/registered"));
}
#endif

#if !defined(UPDATE_BASELINE) && defined(PAG_TEST_ACCESS_PRIVATE)
PAG_TEST(BaselineRegistrationTest, ReadsJSONWithoutChangingMetadata) {
  BaselineCacheDirectory directory("ReadsJSONWithoutChangingMetadata");
  ASSERT_TRUE(directory.prepare());
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  const nlohmann::json metadata = {{"suite", {{"image", "v1"}, {"invalid", 1}}}};
  auto previous = metadata;
  EXPECT_EQ(instance.getJSONValue(metadata, "suite/image"), "v1");
  EXPECT_EQ(instance.getJSONValue(metadata, "/suite//image/"), "v1");
  EXPECT_TRUE(instance.getJSONValue(metadata, "suite/missing").empty());
  EXPECT_TRUE(instance.getJSONValue(metadata, "missing/image").empty());
  EXPECT_TRUE(instance.getJSONValue(metadata, "suite/image/nested").empty());
  EXPECT_TRUE(instance.getJSONValue(metadata, "suite/invalid").empty());
  EXPECT_TRUE(instance.getJSONValue(metadata, "").empty());
  EXPECT_EQ(metadata, previous);
}

PAG_TEST(BaselineRegistrationTest, CountsComparisonsWithoutChangingExpectedValues) {
  BaselineCacheDirectory directory("CountsComparisonsWithoutChangingExpectedValues");
  ASSERT_TRUE(directory.prepare());
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  instance.baselineVersions = {{"suite", {{"image", "v1"}}}};
  instance.cacheVersions = instance.baselineVersions;
  instance.cacheMD5 = {{"suite", {{"image", "expected"}}}};
  auto expected = instance.cacheMD5;
  EXPECT_TRUE(instance.compareMd5("suite/image", "expected"));
  EXPECT_FALSE(instance.compareMd5("suite/image", "actual"));
  EXPECT_EQ(instance.cacheMD5, expected);
  auto stats = instance.comparisonStats();
  EXPECT_EQ(stats.compared, 2u);
  EXPECT_EQ(stats.versionSkipped, 0u);
  EXPECT_EQ(stats.missingBaseline, 0u);
}

PAG_TEST(BaselineRegistrationTest, CountsAcceptedVersionChangesSeparately) {
  BaselineCacheDirectory directory("CountsAcceptedVersionChangesSeparately");
  ASSERT_TRUE(directory.prepare());
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  instance.baselineVersions = {{"suite", {{"image", "v2"}}}};
  instance.cacheVersions = {{"suite", {{"image", "v1"}}}};
  instance.cacheMD5 = {{"suite", {{"image", "expected"}}}};
  EXPECT_TRUE(instance.compareMd5("suite/image", "actual"));
  auto stats = instance.comparisonStats();
  EXPECT_EQ(stats.compared, 0u);
  EXPECT_EQ(stats.versionSkipped, 1u);
  EXPECT_EQ(stats.missingBaseline, 0u);
}

PAG_TEST(BaselineRegistrationTest, CountsNewRegisteredKeysSeparately) {
  BaselineCacheDirectory directory("CountsNewRegisteredKeysSeparately");
  ASSERT_TRUE(directory.prepare());
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  instance.baselineVersions = {{"suite", {{"image", "v1"}, {"new", "v2"}}}};
  instance.cacheVersions = {{"suite", {{"image", "v1"}}}};
  instance.cacheMD5 = {{"suite", {{"image", "expected"}}}};
  auto versions = instance.cacheVersions;
  auto md5 = instance.cacheMD5;
#if defined(__EMSCRIPTEN__)
  EXPECT_FALSE(instance.compareMd5("suite/new", "actual"));
  EXPECT_EQ(instance.comparisonStats().versionSkipped, 0u);
  EXPECT_EQ(instance.comparisonStats().missingBaseline, 1u);
#else
  EXPECT_TRUE(instance.compareMd5("suite/new", "actual"));
  EXPECT_EQ(instance.comparisonStats().versionSkipped, 1u);
  EXPECT_EQ(instance.comparisonStats().missingBaseline, 0u);
#endif
  EXPECT_EQ(instance.comparisonStats().compared, 0u);
  EXPECT_EQ(instance.cacheVersions, versions);
  EXPECT_EQ(instance.cacheMD5, md5);
  EXPECT_TRUE(instance.compareMd5("suite/image", "expected"));
  EXPECT_EQ(instance.comparisonStats().compared, 1u);
}

PAG_TEST(BaselineRegistrationTest, EmptyCacheIsNotAnAcceptedNewKey) {
  BaselineCacheDirectory directory("EmptyCacheIsNotAnAcceptedNewKey");
  ASSERT_TRUE(directory.prepare());
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  instance.baselineVersions = {{"suite", {{"new", "v2"}}}};
  EXPECT_FALSE(instance.compareMd5("suite/new", "actual"));
  EXPECT_TRUE(instance.cacheVersions.empty());
  EXPECT_TRUE(instance.cacheMD5.empty());
  EXPECT_FALSE(instance.compareMd5("suite/new", "actual"));
  EXPECT_EQ(instance.comparisonStats().versionSkipped, 0u);
  EXPECT_EQ(instance.comparisonStats().missingBaseline, 2u);
}

PAG_TEST(BaselineRegistrationTest, MissingCachedVersionIsNotANewKey) {
  BaselineCacheDirectory directory("MissingCachedVersionIsNotANewKey");
  ASSERT_TRUE(directory.prepare());
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  instance.baselineVersions = {{"suite", {{"image", "v2"}}}};
  instance.cacheVersions = {{"suite", {{"existing", "v1"}}}};
  instance.cacheMD5 = {{"suite", {{"existing", "expected"}, {"image", "orphaned"}}}};
  EXPECT_FALSE(instance.compareMd5("suite/image", "actual"));
  EXPECT_EQ(instance.comparisonStats().versionSkipped, 0u);
  EXPECT_EQ(instance.comparisonStats().missingBaseline, 1u);
}

PAG_TEST(BaselineRegistrationTest, RejectsMissingRegisteredBaseline) {
  Baseline instance("/missing/baseline", "/missing/cache", "/missing/output");
  EXPECT_FALSE(instance.compareMd5("suite/image", "actual"));
  EXPECT_EQ(instance.comparisonStats().missingBaseline, 1u);
}

PAG_TEST(BaselineRegistrationTest, MissingCacheIsNotAnAcceptedVersionChange) {
  BaselineCacheDirectory directory("MissingCacheIsNotAnAcceptedVersionChange");
  ASSERT_TRUE(directory.prepare());
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  instance.baselineVersions = {{"suite", {{"image", "v2"}, {"existing", "v1"}}}};
  instance.cacheVersions = {{"suite", {{"image", "v1"}, {"existing", "v1"}}}};
  instance.cacheMD5 = {{"suite", {{"existing", "expected"}}}};
  EXPECT_FALSE(instance.compareMd5("suite/image", "actual"));
  EXPECT_EQ(instance.comparisonStats().missingBaseline, 1u);
  EXPECT_EQ(instance.comparisonStats().versionSkipped, 0u);
  instance.cacheVersions = instance.baselineVersions;
  EXPECT_FALSE(instance.compareMd5("suite/image", "actual"));
  EXPECT_EQ(instance.comparisonStats().compared, 0u);
}

PAG_TEST(BaselineRegistrationTest, TruncatedCacheVersionIsNotANewKey) {
  BaselineCacheDirectory directory("TruncatedCacheVersionIsNotANewKey");
  ASSERT_TRUE(directory.prepare());
  ASSERT_TRUE(WriteBaselineTestFile(directory.baselinePath + "/version.json",
                                    "{\"suite\":{\"new\":\"v2\"}}\n"));
  ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/version.json",
                                    "{\"suite\":{\"existing\":\"v1\""));
  ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/md5.json",
                                    "{\"suite\":{\"existing\":\"expected\"}}\n"));
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  EXPECT_FALSE(instance.cacheToolchainMismatch);
  EXPECT_TRUE(instance.cacheVersions.empty());
  EXPECT_FALSE(instance.compareMd5("suite/new", "actual"));
  EXPECT_EQ(instance.comparisonStats().versionSkipped, 0u);
  EXPECT_EQ(instance.comparisonStats().missingBaseline, 1u);
}

PAG_TEST(BaselineRegistrationTest, TruncatedCacheMD5IsNotAnAcceptedVersionChange) {
  BaselineCacheDirectory directory("TruncatedCacheMD5IsNotAnAcceptedVersionChange");
  ASSERT_TRUE(directory.prepare());
  ASSERT_TRUE(WriteBaselineTestFile(directory.baselinePath + "/version.json",
                                    "{\"suite\":{\"image\":\"v2\"}}\n"));
  ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/version.json",
                                    "{\"suite\":{\"image\":\"v1\"}}\n"));
  ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/md5.json",
                                    "{\"suite\":{\"image\":\"old-digest"));

  Baseline reader(directory.baselinePath, directory.cachePath, directory.outputPath);
  EXPECT_FALSE(reader.cacheToolchainMismatch);
  EXPECT_TRUE(reader.cacheMD5.empty());
  EXPECT_FALSE(reader.compareMd5("suite/image", "old-digest"));
  reader.baselineVersions["suite"]["new"] = "v2";
  EXPECT_FALSE(reader.compareMd5("suite/new", "actual"));
  auto stats = reader.comparisonStats();
  EXPECT_EQ(stats.compared, 0u);
  EXPECT_EQ(stats.versionSkipped, 0u);
  EXPECT_EQ(stats.missingBaseline, 2u);
}

PAG_TEST(BaselineRegistrationTest, CachePublicationRecordsActualToolchain) {
  BaselineCacheDirectory directory("CachePublicationRecordsActualToolchain");
  ASSERT_TRUE(directory.prepare());
  const std::string versions = "{\"suite\":{\"image\":\"v1\"}}\n";
  ASSERT_TRUE(WriteBaselineTestFile(directory.baselinePath + "/version.json", versions));
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  instance.outputMD5 = {{"suite", {{"image", "new-digest"}}}};
  ASSERT_TRUE(WriteBaselineTestFile(instance.cacheToolchainPath, "previous-toolchain Release\n"));

  ASSERT_TRUE(instance.writeCacheData());
  EXPECT_EQ(ReadBaselineTestFile(instance.cacheMD5Path), instance.outputMD5.dump(4) + "\n");
  EXPECT_EQ(ReadBaselineTestFile(instance.cacheVersionPath), versions);
  EXPECT_EQ(ReadBaselineTestFile(instance.cacheToolchainPath),
            std::string(PAG_BASELINE_TOOLCHAIN) + "\n");
  EXPECT_FALSE(std::filesystem::exists(instance.cacheToolchainPath + ".tmp"));
}

PAG_TEST(BaselineRegistrationTest, CachePublicationDropsUnregisteredKeys) {
  BaselineCacheDirectory directory("CachePublicationDropsUnregisteredKeys");
  ASSERT_TRUE(directory.prepare());
  const std::string versions =
      "{\"suite\":{\"image\":\"v1\",\"otherBackend\":\"v2\",\"nested\":{\"data\":\"v3\"},"
      "\"unused\":{}}}\n";
  ASSERT_TRUE(WriteBaselineTestFile(directory.baselinePath + "/version.json", versions));
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  instance.outputMD5 = {{"suite",
                         {{"image", "image-digest"},
                          {"newImage", "new-digest"},
                          {"nested", {{"data", "data-digest"}, {"newData", "new-data-digest"}}}}},
                        {"unregisteredSuite", {{"image", "orphaned-digest"}}}};
  auto original = instance.outputMD5;
  const nlohmann::json expected = {
      {"suite", {{"image", "image-digest"}, {"nested", {{"data", "data-digest"}}}}}};

  ASSERT_TRUE(instance.writeCacheData());
  EXPECT_EQ(ReadBaselineTestFile(instance.cacheVersionPath), versions);
  EXPECT_EQ(ReadBaselineTestFile(instance.cacheMD5Path), expected.dump(4) + "\n");
  EXPECT_EQ(instance.outputMD5, original);
  Baseline reader(directory.baselinePath, directory.cachePath, directory.outputPath);
  EXPECT_TRUE(reader.compareMd5("suite/image", "image-digest"));
  EXPECT_TRUE(reader.compareMd5("suite/nested/data", "data-digest"));
  reader.baselineVersions["suite"]["newImage"] = "accepted-version";
#if defined(__EMSCRIPTEN__)
  EXPECT_FALSE(reader.compareMd5("suite/newImage", "new-digest"));
#else
  EXPECT_TRUE(reader.compareMd5("suite/newImage", "new-digest"));
  EXPECT_EQ(reader.comparisonStats().versionSkipped, 1u);
#endif
}

PAG_TEST(BaselineRegistrationTest, CachePublicationFiltersAgainstTheStagedLedger) {
  BaselineCacheDirectory directory("CachePublicationFiltersAgainstTheStagedLedger");
  ASSERT_TRUE(directory.prepare());
  ASSERT_TRUE(WriteBaselineTestFile(directory.baselinePath + "/version.json",
                                    "{\"suite\":{\"image\":\"v1\",\"removed\":\"v1\"}}\n"));
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  instance.outputMD5 = {{"suite", {{"image", "image-digest"}, {"removed", "removed-digest"}}}};
  const std::string versions = "{\"suite\":{\"image\":\"v2\"}}\n";
  ASSERT_TRUE(WriteBaselineTestFile(directory.baselinePath + "/version.json", versions));
  const nlohmann::json expected = {{"suite", {{"image", "image-digest"}}}};

  ASSERT_TRUE(instance.writeCacheData());
  EXPECT_EQ(ReadBaselineTestFile(instance.cacheVersionPath), versions);
  EXPECT_EQ(ReadBaselineTestFile(instance.cacheMD5Path), expected.dump(4) + "\n");
}

PAG_TEST(BaselineRegistrationTest, CachePublicationRejectsNoRegisteredDigests) {
  BaselineCacheDirectory directory("CachePublicationRejectsNoRegisteredDigests");
  ASSERT_TRUE(directory.prepare());
  ASSERT_TRUE(WriteBaselineTestFile(directory.baselinePath + "/version.json",
                                    "{\"suite\":{\"image\":\"v1\"}}\n"));
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  instance.outputMD5 = {{"suite", {{"orphan", "orphaned-digest"}}}};
  const std::string oldMD5 = "{\"suite\":{\"image\":\"old-digest\"}}\n";
  ASSERT_TRUE(WriteBaselineTestFile(instance.cacheMD5Path, oldMD5));
  ASSERT_TRUE(WriteBaselineTestFile(instance.cacheToolchainPath, "previous-toolchain Release\n"));

  EXPECT_FALSE(instance.writeCacheData());
  EXPECT_FALSE(instance.cacheError.empty());
  EXPECT_EQ(ReadBaselineTestFile(instance.cacheMD5Path), oldMD5);
  EXPECT_FALSE(std::filesystem::exists(instance.cacheVersionPath + ".tmp"));
  EXPECT_FALSE(std::filesystem::exists(instance.cacheToolchainPath));
}

PAG_TEST(BaselineRegistrationTest, CachePublicationRejectsInvalidStagedLedger) {
  BaselineCacheDirectory directory("CachePublicationRejectsInvalidStagedLedger");
  ASSERT_TRUE(directory.prepare());
  ASSERT_TRUE(WriteBaselineTestFile(directory.baselinePath + "/version.json",
                                    "{\"suite\":{\"image\":\"v1\"}}\n"));
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  instance.outputMD5 = {{"suite", {{"image", "image-digest"}}}};
  ASSERT_TRUE(WriteBaselineTestFile(directory.baselinePath + "/version.json", "{broken"));

  EXPECT_FALSE(instance.writeCacheData());
  EXPECT_EQ(instance.cacheError, "missing or invalid staged version ledger");
  EXPECT_FALSE(std::filesystem::exists(instance.cacheVersionPath + ".tmp"));
  EXPECT_FALSE(std::filesystem::exists(instance.cacheMD5Path));
  EXPECT_FALSE(std::filesystem::exists(instance.cacheToolchainPath));
}

PAG_TEST(BaselineRegistrationTest, CachePublicationRejectsMixedInvalidLedgerContent) {
  BaselineCacheDirectory directory("CachePublicationRejectsMixedInvalidLedgerContent");
  ASSERT_TRUE(directory.prepare());
  const std::string versions = "{\"suite\":{\"image\":\"v1\"}}\n";
  const std::string oldMD5 = "{\"suite\":{\"image\":\"old-digest\"}}\n";
  const std::vector<nlohmann::json> invalidValues = {"", 42, nullptr, false,
                                                     nlohmann::json::array({"v1"})};
  for (const auto& value : invalidValues) {
    const nlohmann::json invalidLedger = {
        {"suite", {{"image", "v2"}, {"nested", {{"invalid", value}}}}}};
    ASSERT_TRUE(WriteBaselineTestFile(directory.baselinePath + "/version.json",
                                      invalidLedger.dump() + "\n"));
    ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/version.json", versions));
    ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/md5.json", oldMD5));
    Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
    instance.outputMD5 = {{"suite", {{"image", "new-digest"}}}};

    EXPECT_FALSE(instance.writeCacheData());
    EXPECT_EQ(instance.cacheError, "missing or invalid staged version ledger");
    EXPECT_EQ(ReadBaselineTestFile(instance.cacheVersionPath), versions);
    EXPECT_EQ(ReadBaselineTestFile(instance.cacheMD5Path), oldMD5);
    EXPECT_FALSE(std::filesystem::exists(instance.cacheVersionPath + ".tmp"));
    EXPECT_FALSE(std::filesystem::exists(instance.cacheToolchainPath));
  }
}

PAG_TEST(BaselineRegistrationTest, CachePublicationRejectsInvalidLedgerKeys) {
  BaselineCacheDirectory directory("CachePublicationRejectsInvalidLedgerKeys");
  ASSERT_TRUE(directory.prepare());
  const std::vector<std::string> invalidKeys = {"", "__proto__", "constructor", "prototype"};
  for (const auto& key : invalidKeys) {
    const nlohmann::json versions = {{"suite", {{"image", "v1"}, {key, "v2"}}}};
    ASSERT_TRUE(
        WriteBaselineTestFile(directory.baselinePath + "/version.json", versions.dump() + "\n"));
    Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
    instance.outputMD5 = {{"suite", {{"image", "image-digest"}}}};

    EXPECT_FALSE(instance.writeCacheData());
    EXPECT_EQ(instance.cacheError, "missing or invalid staged version ledger");
    EXPECT_FALSE(std::filesystem::exists(instance.cacheVersionPath + ".tmp"));
    EXPECT_FALSE(std::filesystem::exists(instance.cacheMD5Path));
    EXPECT_FALSE(std::filesystem::exists(instance.cacheToolchainPath));
  }
}

#if !defined(__EMSCRIPTEN__)
PAG_TEST(BaselineRegistrationTest, NewKeysRejectMismatchedToolchain) {
  BaselineCacheDirectory directory("NewKeysRejectMismatchedToolchain");
  ASSERT_TRUE(directory.prepare());
  ASSERT_TRUE(WriteVersionChangeCache(directory));
  ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/toolchain.txt",
                                    "previous-toolchain Release\n"));
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  instance.baselineVersions["suite"]["new"] = "v2";
  EXPECT_FALSE(instance.compareMd5("suite/new", "actual"));
  EXPECT_EQ(instance.comparisonStats().versionSkipped, 0u);
  EXPECT_EQ(instance.comparisonStats().missingBaseline, 1u);
}

PAG_TEST(BaselineRegistrationTest, CachePublishedByAnotherToolchainIsRejected) {
  BaselineCacheDirectory directory("CachePublishedByAnotherToolchainIsRejected");
  ASSERT_TRUE(directory.prepare());
  ASSERT_TRUE(WriteVersionChangeCache(directory));
  ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/toolchain.txt",
                                    "previous-toolchain Release\n"));

  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  EXPECT_FALSE(instance.compareMd5("suite/image", "old-digest"));
  auto stats = instance.comparisonStats();
  EXPECT_EQ(stats.compared, 0u);
  EXPECT_EQ(stats.versionSkipped, 0u);
  EXPECT_EQ(stats.missingBaseline, 1u);
}

PAG_TEST(BaselineRegistrationTest, CompilerVersionMismatchIsNotAnAcceptedVersionChange) {
  BaselineCacheDirectory directory("CompilerVersionMismatchIsNotAnAcceptedVersionChange");
  ASSERT_TRUE(directory.prepare());
  ASSERT_TRUE(WriteVersionChangeCache(directory));
  std::string toolchain = PAG_BASELINE_TOOLCHAIN;
  auto versionStart = toolchain.find(' ');
  auto versionEnd = toolchain.rfind(' ');
  ASSERT_NE(versionStart, std::string::npos);
  ASSERT_GT(versionEnd, versionStart);
  toolchain.replace(versionStart + 1, versionEnd - versionStart - 1, "0.0.0");
  ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/toolchain.txt", toolchain + "\n"));

  Baseline reader(directory.baselinePath, directory.cachePath, directory.outputPath);
  EXPECT_FALSE(reader.compareMd5("suite/image", "old-digest"));
  auto stats = reader.comparisonStats();
  EXPECT_EQ(stats.compared, 0u);
  EXPECT_EQ(stats.versionSkipped, 0u);
  EXPECT_EQ(stats.missingBaseline, 1u);
}

PAG_TEST(BaselineRegistrationTest, MissingToolchainMarkerIsNotAnAcceptedVersionChange) {
  BaselineCacheDirectory directory("MissingToolchainMarkerIsNotAnAcceptedVersionChange");
  ASSERT_TRUE(directory.prepare());
  ASSERT_TRUE(WriteVersionChangeCache(directory));
  std::error_code error;
  ASSERT_TRUE(std::filesystem::remove(directory.cachePath + "/toolchain.txt", error));
  ASSERT_FALSE(error);

  Baseline reader(directory.baselinePath, directory.cachePath, directory.outputPath);
  EXPECT_FALSE(reader.compareMd5("suite/image", "old-digest"));
  auto stats = reader.comparisonStats();
  EXPECT_EQ(stats.compared, 0u);
  EXPECT_EQ(stats.versionSkipped, 0u);
  EXPECT_EQ(stats.missingBaseline, 1u);
}

PAG_TEST(BaselineRegistrationTest, EmptyToolchainMarkerIsNotAnAcceptedVersionChange) {
  BaselineCacheDirectory directory("EmptyToolchainMarkerIsNotAnAcceptedVersionChange");
  ASSERT_TRUE(directory.prepare());
  ASSERT_TRUE(WriteVersionChangeCache(directory));
  ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/toolchain.txt", ""));

  Baseline reader(directory.baselinePath, directory.cachePath, directory.outputPath);
  EXPECT_FALSE(reader.compareMd5("suite/image", "old-digest"));
  auto stats = reader.comparisonStats();
  EXPECT_EQ(stats.compared, 0u);
  EXPECT_EQ(stats.versionSkipped, 0u);
  EXPECT_EQ(stats.missingBaseline, 1u);
}

PAG_TEST(BaselineRegistrationTest, MultilineToolchainMarkerIsNotAnAcceptedVersionChange) {
  BaselineCacheDirectory directory("MultilineToolchainMarkerIsNotAnAcceptedVersionChange");
  ASSERT_TRUE(directory.prepare());
  ASSERT_TRUE(WriteVersionChangeCache(directory));
  ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/toolchain.txt",
                                    std::string(PAG_BASELINE_TOOLCHAIN) + "\nextra-line\n"));

  Baseline reader(directory.baselinePath, directory.cachePath, directory.outputPath);
  EXPECT_FALSE(reader.compareMd5("suite/image", "old-digest"));
  auto stats = reader.comparisonStats();
  EXPECT_EQ(stats.compared, 0u);
  EXPECT_EQ(stats.versionSkipped, 0u);
  EXPECT_EQ(stats.missingBaseline, 1u);
}

PAG_TEST(BaselineRegistrationTest, CacheToolchainMarkerAcceptsLineEndings) {
  BaselineCacheDirectory directory("CacheToolchainMarkerAcceptsLineEndings");
  ASSERT_TRUE(directory.prepare());
  ASSERT_TRUE(WriteVersionChangeCache(directory));
  const std::string lineEndings[] = {"\n", "\r\n", ""};
  for (const auto& lineEnding : lineEndings) {
    SCOPED_TRACE(lineEnding.size());
    ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/toolchain.txt",
                                      std::string(PAG_BASELINE_TOOLCHAIN) + lineEnding));
    Baseline reader(directory.baselinePath, directory.cachePath, directory.outputPath);
    EXPECT_FALSE(reader.cacheToolchainMismatch);
    EXPECT_TRUE(reader.compareMd5("suite/image", "actual"));
    auto stats = reader.comparisonStats();
    EXPECT_EQ(stats.compared, 0u);
    EXPECT_EQ(stats.versionSkipped, 1u);
    EXPECT_EQ(stats.missingBaseline, 0u);
  }
}
#endif

PAG_TEST(BaselineRegistrationTest, CachePublicationPublishesVersionBeforeMD5) {
  BaselineCacheDirectory directory("CachePublicationPublishesVersionBeforeMD5");
  ASSERT_TRUE(directory.prepare());
  const std::string oldMD5 = "{\"suite\":{\"image\":\"old-digest\"}}\n";
  ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/md5.json", oldMD5));
  const std::string oldVersions = "{\"suite\":{\"image\":\"v1\"}}\n";
  ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/version.json", oldVersions));
  const std::string versions = "{\"suite\":{\"image\":\"v2\"}}\n";
  ASSERT_TRUE(WriteBaselineTestFile(directory.baselinePath + "/version.json", versions));
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  instance.outputMD5 = {{"suite", {{"image", "new-digest"}}}};
  std::error_code error;
  std::filesystem::create_directory(instance.cacheMD5Path + ".tmp", error);
  ASSERT_FALSE(error);

  EXPECT_FALSE(instance.writeCacheData());
  EXPECT_FALSE(instance.cacheError.empty());
  EXPECT_EQ(ReadBaselineTestFile(instance.cacheVersionPath), versions);
  EXPECT_EQ(ReadBaselineTestFile(instance.cacheMD5Path), oldMD5);
#if !defined(__EMSCRIPTEN__)
  EXPECT_FALSE(std::filesystem::exists(instance.cacheToolchainPath));
  Baseline reader(directory.baselinePath, directory.cachePath, directory.outputPath);
  EXPECT_FALSE(reader.compareMd5("suite/image", "old-digest"));
  auto stats = reader.comparisonStats();
  EXPECT_EQ(stats.compared, 0u);
  EXPECT_EQ(stats.versionSkipped, 0u);
  EXPECT_EQ(stats.missingBaseline, 1u);
#endif
}

PAG_TEST(BaselineRegistrationTest, CachePublicationStopsWhenVersionCannotBeStaged) {
  BaselineCacheDirectory directory("CachePublicationStopsWhenVersionCannotBeStaged");
  ASSERT_TRUE(directory.prepare());
  const std::string oldVersions = "{\"suite\":{\"image\":\"v1\"}}\n";
  ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/version.json", oldVersions));
  const std::string oldMD5 = "{\"suite\":{\"image\":\"old-digest\"}}\n";
  ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/md5.json", oldMD5));
  const std::string versions = "{\"suite\":{\"image\":\"v2\"}}\n";
  ASSERT_TRUE(WriteBaselineTestFile(directory.baselinePath + "/version.json", versions));
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  instance.outputMD5 = {{"suite", {{"image", "new-digest"}}}};
  std::error_code error;
  std::filesystem::create_directory(instance.cacheVersionPath + ".tmp", error);
  ASSERT_FALSE(error);

  EXPECT_FALSE(instance.writeCacheData());
  EXPECT_FALSE(instance.cacheError.empty());
  EXPECT_EQ(ReadBaselineTestFile(instance.cacheVersionPath), oldVersions);
  EXPECT_EQ(ReadBaselineTestFile(instance.cacheMD5Path), oldMD5);
  EXPECT_FALSE(std::filesystem::exists(instance.cacheMD5Path + ".tmp"));
  EXPECT_FALSE(std::filesystem::exists(instance.cacheToolchainPath));
#if !defined(__EMSCRIPTEN__)
  Baseline reader(directory.baselinePath, directory.cachePath, directory.outputPath);
  EXPECT_FALSE(reader.compareMd5("suite/image", "old-digest"));
  auto stats = reader.comparisonStats();
  EXPECT_EQ(stats.compared, 0u);
  EXPECT_EQ(stats.versionSkipped, 0u);
  EXPECT_EQ(stats.missingBaseline, 1u);
#endif
}

PAG_TEST(BaselineRegistrationTest, CachePublicationFailureInvalidatesOldToolchain) {
  BaselineCacheDirectory directory("CachePublicationFailureInvalidatesOldToolchain");
  ASSERT_TRUE(directory.prepare());
  const std::string oldVersions = "{\"suite\":{\"image\":\"v1\"}}\n";
  ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/version.json", oldVersions));
  ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/md5.json",
                                    "{\"suite\":{\"image\":\"old-digest\"}}\n"));
  const std::string versions = "{\"suite\":{\"image\":\"v2\"}}\n";
  ASSERT_TRUE(WriteBaselineTestFile(directory.baselinePath + "/version.json", versions));
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  instance.outputMD5 = {{"suite", {{"image", "new-digest"}}}};
  std::error_code error;
  std::filesystem::create_directory(instance.cacheToolchainPath + ".tmp", error);
  ASSERT_FALSE(error);

  EXPECT_FALSE(instance.writeCacheData());
  EXPECT_EQ(ReadBaselineTestFile(instance.cacheMD5Path), instance.outputMD5.dump(4) + "\n");
  EXPECT_EQ(ReadBaselineTestFile(instance.cacheVersionPath), versions);
  EXPECT_FALSE(std::filesystem::exists(instance.cacheToolchainPath));
#if !defined(__EMSCRIPTEN__)
  Baseline reader(directory.baselinePath, directory.cachePath, directory.outputPath);
  EXPECT_FALSE(reader.compareMd5("suite/image", "new-digest"));
  auto stats = reader.comparisonStats();
  EXPECT_EQ(stats.compared, 0u);
  EXPECT_EQ(stats.versionSkipped, 0u);
  EXPECT_EQ(stats.missingBaseline, 1u);
#endif
}

PAG_TEST(BaselineRegistrationTest, CachePublicationStopsWhenToolchainCannotBeInvalidated) {
  BaselineCacheDirectory directory("CachePublicationStopsWhenToolchainCannotBeInvalidated");
  ASSERT_TRUE(directory.prepare());
  const std::string oldMD5 = "{\"suite\":{\"image\":\"old-digest\"}}\n";
  ASSERT_TRUE(WriteBaselineTestFile(directory.cachePath + "/md5.json", oldMD5));
  Baseline instance(directory.baselinePath, directory.cachePath, directory.outputPath);
  instance.outputMD5 = {{"suite", {{"image", "new-digest"}}}};
  std::error_code error;
  ASSERT_TRUE(std::filesystem::remove(instance.cacheToolchainPath, error));
  ASSERT_FALSE(error);
  std::filesystem::create_directory(instance.cacheToolchainPath, error);
  ASSERT_FALSE(error);
  ASSERT_TRUE(WriteBaselineTestFile(instance.cacheToolchainPath + "/occupied", "occupied"));

  EXPECT_FALSE(instance.writeCacheData());
  EXPECT_EQ(ReadBaselineTestFile(instance.cacheMD5Path), oldMD5);
}
#endif

#if defined(TGFX_USE_METAL)
PAG_TEST(BaselineRegistrationTest, RejectsUnregisteredPixmapBeforeMd5) {
  tgfx::Bitmap bitmap(1, 1, false, false);
  tgfx::Pixmap pixmap(bitmap);
  ASSERT_FALSE(pixmap.isEmpty());
  ExpectRegistrationFailure([&pixmap] {
    return Baseline::Compare(pixmap, "BaselineRegistrationTest/unregistered-pixmap");
  });
}

PAG_TEST(BaselineRegistrationTest, RejectsUnregisteredBitmapBeforeMd5) {
  tgfx::Bitmap bitmap(1, 1, false, false);
  ASSERT_FALSE(bitmap.isEmpty());
  ExpectRegistrationFailure([&bitmap] {
    return Baseline::Compare(bitmap, "BaselineRegistrationTest/unregistered-bitmap");
  });
}

PAG_TEST(BaselineRegistrationTest, RejectsUnregisteredSurfacesBeforeReadback) {
  ExpectRegistrationFailure([] {
    return Baseline::Compare(std::shared_ptr<tgfx::Surface>{},
                             "BaselineRegistrationTest/unregistered-tgfx-surface");
  });
  ExpectRegistrationFailure([] {
    return Baseline::Compare(std::shared_ptr<PAGSurface>{},
                             "BaselineRegistrationTest/unregistered-pag-surface");
  });
  ExpectRegistrationFailure([] {
    return Baseline::Compare(std::shared_ptr<pagx::PAGSurface>{},
                             "BaselineRegistrationTest/unregistered-pagx-surface");
  });
}

PAG_TEST(BaselineRegistrationTest, RejectsUnregisteredAsyncSnapshot) {
  tgfx::Bitmap bitmap(1, 1, false, false);
  ASSERT_FALSE(bitmap.isEmpty());
  auto task = tgfx::Task::Run([bitmap] {
    ExpectRegistrationFailure([&bitmap] {
      return Baseline::Compare(bitmap, "BaselineRegistrationTest/unregistered-task");
    });
  });
  ASSERT_NE(task, nullptr);
  task->wait();
}

CLI_TEST(BaselineCliRegistrationTest, RejectsUnregisteredCommandPixels) {
  tgfx::Bitmap bitmap(1, 1, false, false);
  tgfx::Pixmap pixmap(bitmap);
  ASSERT_FALSE(pixmap.isEmpty());
  ExpectRegistrationFailure(
      [&pixmap] { return Baseline::Compare(pixmap, "BaselineCliRegistrationTest/unregistered"); });
}
#endif
}  // namespace pag
