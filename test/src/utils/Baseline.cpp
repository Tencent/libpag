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

#include "Baseline.h"
// tgfx already implements MD5 for every supported platform. Reusing that private helper keeps
// baseline hashes identical across OpenGL / Metal / D3D12 and avoids a CommonCrypto dependency
// on Windows.
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <system_error>
#include "base/utils/USE.h"
#include "core/utils/MD5.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wdeprecated-literal-operator"
#include "nlohmann/json.hpp"
#pragma clang diagnostic pop
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Surface.h"
#include "utils/DevicePool.h"
#include "utils/TestDir.h"
#include "utils/TestUtils.h"

namespace pag {
using namespace tgfx;

static std::unique_ptr<Baseline> baseline = nullptr;
static const std::string BASELINE_ROOT = ProjectPath::Absolute("test/baseline");
static const std::string CACHE_ROOT = TestDir::GetRoot() + "/baseline/.cache/" + PAG_BACKEND_NAME;
static const std::string EXISTING_OUT_ROOT = TestDir::GetRoot() + "/out";
#ifdef GENERATE_BASELINE_IMAGES
static const std::string OUT_ROOT = TestDir::GetRoot() + "/baseline-out";
#else
static const std::string OUT_ROOT = TestDir::GetRoot() + "/out";
#endif
static const std::string WEBP_FILE_EXT = ".webp";

static void RemoveEmptyFolder(const std::filesystem::path& path) {
  if (!std::filesystem::is_directory(path)) {
    if (path.filename() == ".DS_Store") {
      std::filesystem::remove(path);
    }
    return;
  }
  for (const auto& entry : std::filesystem::directory_iterator(path)) {
    RemoveEmptyFolder(entry.path());
  }
  if (std::filesystem::is_empty(path)) {
    std::filesystem::remove(path);
  }
}

static Baseline::ComparisonStats CompletedComparisonStats = {};

void Baseline::SetUp() {
  CompletedComparisonStats = {};
  baseline = std::make_unique<Baseline>(BASELINE_ROOT, CACHE_ROOT, OUT_ROOT);
}

void Baseline::TearDown() {
  baseline->saveData();
  CompletedComparisonStats = baseline->comparisonStats();
  baseline = nullptr;
}

Baseline::ComparisonStats Baseline::GetComparisonStats() {
  return baseline ? baseline->comparisonStats() : CompletedComparisonStats;
}

Baseline::ComparisonStats Baseline::comparisonStats() const {
  return {compared.load(), versionSkipped.load(), missingBaseline.load()};
}

bool Baseline::Compare(std::shared_ptr<tgfx::Surface> surface, const std::string& key) {
  return baseline->compare(surface, key);
}

bool Baseline::Compare(const Bitmap& bitmap, const std::string& key) {
  return baseline->compare(bitmap, key);
}

bool Baseline::Compare(const Pixmap& pixmap, const std::string& key) {
  return baseline->compare(pixmap, key);
}

bool Baseline::Compare(const std::shared_ptr<PAGSurface>& surface, const std::string& key) {
  return baseline->compare(surface, key);
}

bool Baseline::Compare(const std::shared_ptr<pagx::PAGSurface>& surface, const std::string& key) {
  return baseline->compare(surface, key);
}

bool Baseline::Compare(const std::shared_ptr<ByteData>& byteData, const std::string& key) {
  return baseline->compare(byteData, key);
}

bool Baseline::IsNonGpuPixelComparison(const std::string& testSuite, const std::string& testName,
                                       const std::string& key) {
  // CPU codec output and external Chromium screenshots do not use libpag's shared glyph atlas.
  return (testSuite == "PAGImageTest" && testName == "image2" && key == "PAGImageTest/image2") ||
         (testSuite == "PAGXHtmlTest" && testName == "HtmlScreenshotCompare" &&
          key.rfind("PAGXTest/html/", 0) == 0);
}

bool Baseline::CheckPixelComparison(const std::string& key, bool allowNonGpu) {
#if PAG_TEST_HAS_SHARED_GLYPH_ATLAS
  if (PAGTest::IsPixelComparison()) {
    return true;
  }
  const auto* test = testing::UnitTest::GetInstance()->current_test_info();
  if (allowNonGpu && test != nullptr &&
      IsNonGpuPixelComparison(test->test_suite_name(), test->name(), key)) {
    return true;
  }
  ADD_FAILURE()
      << "Shared-atlas pixel comparison requires a pixel-test declaration before rendering: "
      << (test ? test->test_suite_name() : "<no test>") << "."
      << (test ? test->name() : "<no test>") << ", key=" << key
      << ". Use PAG_PIXEL_TEST, PAGX_PIXEL_TEST or CLI_PIXEL_TEST.";
  return false;
#else
  USE(key);
  USE(allowNonGpu);
  return true;
#endif
}

bool Baseline::compare(std::shared_ptr<tgfx::Surface> surface, const std::string& key) {
  if (!CheckPixelComparison(key) || surface == nullptr) {
    return false;
  }
  Bitmap bitmap(surface->width(), surface->height(), false, false);
  Pixmap pixmap(bitmap);
  auto result = surface->readPixels(pixmap.info(), pixmap.writablePixels());
  if (!result) {
    return false;
  }
  return compare(pixmap, key);
}

bool Baseline::compare(const Bitmap& bitmap, const std::string& key) {
  if (!CheckPixelComparison(key, true) || bitmap.isEmpty()) {
    return false;
  }
  Pixmap pixmap(bitmap);
  return compare(pixmap, key);
}

std::string DumpMD5(const void* bytes, size_t size) {
  auto digestArray = tgfx::MD5::Calculate(bytes, size);
  unsigned char digest[16];
  for (size_t i = 0; i < 16; ++i) {
    digest[i] = digestArray[i];
  }
  char buffer[33];
  char* position = buffer;
  for (unsigned char i : digest) {
    snprintf(position, 3, "%02x", i);
    position += 2;
  }
  return {buffer, 32};
}

#ifdef GENERATE_BASELINE_IMAGES
bool Baseline::tryCopyExistingBaseline(const std::string& key, const std::string& md5) {
  auto existingPath = EXISTING_OUT_ROOT + "/" + key + "_base" + WEBP_FILE_EXT;
  if (!std::filesystem::exists(existingPath)) {
    return false;
  }
  auto baselineVersion = getJSONValue(baselineVersions, key);
  auto cacheVersion = getJSONValue(cacheVersions, key);
  if (baselineVersion.empty() || baselineVersion != cacheVersion) {
    return false;
  }
  if (getJSONValue(cacheMD5, key) != md5) {
    return false;
  }
  auto destPath = OUT_ROOT + "/" + key + "_base" + WEBP_FILE_EXT;
  std::filesystem::create_directories(std::filesystem::path(destPath).parent_path());
  std::filesystem::copy(existingPath, destPath, std::filesystem::copy_options::overwrite_existing);
  return true;
}
#endif

bool Baseline::compare(const Pixmap& pixmap, const std::string& key) {
  if (!CheckPixelComparison(key, true) || pixmap.isEmpty()) {
    return false;
  }
  std::string md5;
  if (pixmap.rowBytes() == pixmap.info().minRowBytes()) {
    md5 = DumpMD5(pixmap.pixels(), pixmap.byteSize());
  } else {
    Bitmap newBitmap(pixmap.width(), pixmap.height(), pixmap.isAlphaOnly(), false);
    Pixmap newPixmap(newBitmap);
    auto result = pixmap.readPixels(newPixmap.info(), newPixmap.writablePixels());
    if (!result) {
      return false;
    }
    md5 = DumpMD5(newPixmap.pixels(), newPixmap.byteSize());
  }
  auto result = compareMd5(key, md5);
  if (result) {
    RemoveImage(key);
  } else {
    SaveImage(pixmap, key);
  }
#ifdef GENERATE_BASELINE_IMAGES
  if (!tryCopyExistingBaseline(key, md5)) {
    SaveImage(pixmap, key + "_base");
  }
#endif
  return result;
}

bool Baseline::compare(const std::shared_ptr<PAGSurface>& surface, const std::string& key) {
  if (!CheckPixelComparison(key) || surface == nullptr) {
    return false;
  }
  Bitmap bitmap(surface->width(), surface->height(), false, false);
  Pixmap pixmap(bitmap);
  auto result = surface->readPixels(ToPAG(pixmap.colorType()), ToPAG(pixmap.alphaType()),
                                    pixmap.writablePixels(), pixmap.rowBytes());
  if (!result) {
    return false;
  }
  return compare(pixmap, key);
}

bool Baseline::compare(const std::shared_ptr<pagx::PAGSurface>& surface, const std::string& key) {
  if (!CheckPixelComparison(key) || surface == nullptr) {
    return false;
  }
  Bitmap bitmap(surface->width(), surface->height(), false, false);
  Pixmap pixmap(bitmap);
  auto result = surface->readPixels(pixmap.writablePixels(), pixmap.rowBytes());
  if (!result) {
    return false;
  }
  return compare(pixmap, key);
}

bool Baseline::compare(const std::shared_ptr<ByteData>& byteData, const std::string& key) {
  if (!byteData || static_cast<int>(byteData->length()) == 0) {
    return false;
  }
  std::string md5 = DumpMD5(byteData->data(), byteData->length());
  return compareMd5(key, md5);
}

#ifndef UPDATE_BASELINE
static void CreateFolder(const std::string& path) {
  std::filesystem::path filePath = path;
  std::filesystem::create_directories(filePath.parent_path());
}
#endif

static nlohmann::json ReadBaselineJSON(const std::string& path) {
  std::ifstream file(path);
  if (!file.is_open()) {
    return nlohmann::json::object();
  }
  auto content = nlohmann::json::parse(file, nullptr, false);
  if (!content.is_object()) {
    std::cerr << "Invalid baseline cache JSON: " << path << std::endl;
    return nlohmann::json::object();
  }
  return content;
}

#if !defined(__EMSCRIPTEN__) && !defined(UPDATE_BASELINE)
static std::string ReadToolchainMarker(const std::string& path) {
  std::ifstream file(path);
  if (!file.is_open()) {
    return {};
  }
  std::string marker;
  std::getline(file, marker);
  if (!marker.empty() && marker.back() == '\r') {
    marker.pop_back();
  }
  if (!file.eof() && file.peek() != std::ifstream::traits_type::eof()) {
    return {};
  }
  return file.bad() ? std::string() : marker;
}
#endif

Baseline::Baseline(const std::string& baselinePath, const std::string& cachePath,
                   const std::string& outputPath, const std::string& prefix) {
  baselineVersionPath = baselinePath + "/" + prefix + "version.json";
  cacheVersionPath = cachePath + "/" + prefix + "version.json";
  cacheMD5Path = cachePath + "/" + prefix + "md5.json";
  cacheToolchainPath = cachePath + "/" + prefix + "toolchain.txt";
  outVersionPath = outputPath + "/" + prefix + "version.json";
  outMD5Path = outputPath + "/" + prefix + "md5.json";

  baselineVersions = ReadBaselineJSON(baselineVersionPath);
  cacheVersions = ReadBaselineJSON(cacheVersionPath);
  cacheMD5 = ReadBaselineJSON(cacheMD5Path);

#if !defined(__EMSCRIPTEN__) && !defined(UPDATE_BASELINE)
  // The marker is the publication commit point. A missing or unreadable marker must not make a
  // failed publication indistinguishable from a complete cache whose versions legitimately differ.
  // Web validates its separate provenance/hash manifest before staging the cache into MEMFS.
  auto cacheToolchain = ReadToolchainMarker(cacheToolchainPath);
  cacheToolchainMismatch = cacheToolchain != PAG_BASELINE_TOOLCHAIN;
  if (cacheToolchainMismatch) {
    std::cerr << "Baseline cache at " << cachePath << " has toolchain '" << cacheToolchain
              << "' but this binary requires '" << PAG_BASELINE_TOOLCHAIN
              << "'; refresh the incomplete or incompatible cache before pixel comparisons.\n";
  }
#else
  cacheToolchainMismatch = false;
#endif

  std::ifstream headFile(cachePath + "/HEAD");
  if (headFile.is_open()) {
    headFile >> currentVersion;
    headFile.close();
  }
}

static bool IsValidVersionLedger(const nlohmann::json& versions) {
  if (!versions.is_object()) {
    return false;
  }
  for (auto entry = versions.begin(); entry != versions.end(); ++entry) {
    auto& key = entry.key();
    if (key.empty() || key == "__proto__" || key == "constructor" || key == "prototype") {
      return false;
    }
    if (entry.value().is_object()) {
      if (!IsValidVersionLedger(entry.value())) {
        return false;
      }
    } else if (!entry.value().is_string() || entry.value().get<std::string>().empty()) {
      return false;
    }
  }
  return true;
}

static nlohmann::json FilterRegisteredMD5(const nlohmann::json& md5,
                                          const nlohmann::json& versions) {
  auto filtered = nlohmann::json::object();
  if (!md5.is_object() || !versions.is_object()) {
    return filtered;
  }
  for (auto entry = md5.begin(); entry != md5.end(); ++entry) {
    auto version = versions.find(entry.key());
    if (version == versions.end()) {
      continue;
    }
    if (entry.value().is_object()) {
      auto child = FilterRegisteredMD5(entry.value(), version.value());
      if (!child.empty()) {
        filtered[entry.key()] = std::move(child);
      }
    } else if (entry.value().is_string() && version.value().is_string() &&
               !version.value().get<std::string>().empty()) {
      filtered[entry.key()] = entry.value();
    }
  }
  return filtered;
}

bool Baseline::writeCacheData() {
  cacheError.clear();
  std::error_code error;
  auto cacheDirectory = std::filesystem::path(cacheMD5Path).parent_path();
  std::filesystem::create_directories(cacheDirectory, error);
  if (error) {
    cacheError = "cannot create " + cacheDirectory.string() + ": " + error.message();
    return false;
  }
  // Invalidate provenance before replacing any cache data. Interrupted or failed publications
  // must not leave an old toolchain marker attached to newly written MD5 values.
  std::filesystem::remove(cacheToolchainPath, error);
  if (error) {
    cacheError = "cannot remove the previous toolchain marker: " + error.message();
    return false;
  }
  // Stage and replace complete files before publishing the commit marker. Readers reject the
  // absent marker throughout this interval, so independent file replacements cannot be mistaken
  // for an accepted version change even when a publication is interrupted.
  auto versionTempPath = cacheVersionPath + ".tmp";
  std::filesystem::copy_file(baselineVersionPath, versionTempPath,
                             std::filesystem::copy_options::overwrite_existing, error);
  if (error) {
    cacheError = "cannot stage " + cacheVersionPath + ": " + error.message();
    return false;
  }
  // Use the exact staged ledger so unregistered digests cannot form one-sided cache entries.
  auto stagedVersions = ReadBaselineJSON(versionTempPath);
  if (stagedVersions.empty() || !IsValidVersionLedger(stagedVersions)) {
    cacheError = "missing or invalid staged version ledger";
    std::filesystem::remove(versionTempPath, error);
    return false;
  }
  auto registeredMD5 = FilterRegisteredMD5(outputMD5, stagedVersions);
  if (registeredMD5.empty()) {
    cacheError = "no registered MD5 values to publish";
    std::filesystem::remove(versionTempPath, error);
    return false;
  }
  std::filesystem::rename(versionTempPath, cacheVersionPath, error);
  if (error) {
    auto message = error.message();
    std::filesystem::remove(versionTempPath, error);
    cacheError = "cannot replace " + cacheVersionPath + ": " + message;
    return false;
  }
  auto md5TempPath = cacheMD5Path + ".tmp";
  std::ofstream md5File(md5TempPath);
  md5File << std::setw(4) << registeredMD5 << std::endl;
  md5File.close();
  if (md5File.fail()) {
    cacheError = "cannot stage " + cacheMD5Path;
    std::filesystem::remove(md5TempPath, error);
    return false;
  }
  std::filesystem::rename(md5TempPath, cacheMD5Path, error);
  if (error) {
    auto message = error.message();
    std::filesystem::remove(md5TempPath, error);
    cacheError = "cannot replace " + cacheMD5Path + ": " + message;
    return false;
  }
  auto temporaryToolchainPath = cacheToolchainPath + ".tmp";
  std::ofstream toolchainFile(temporaryToolchainPath);
  toolchainFile << PAG_BASELINE_TOOLCHAIN << std::endl;
  toolchainFile.close();
  if (toolchainFile.fail()) {
    cacheError = "cannot stage the toolchain marker";
    std::filesystem::remove(temporaryToolchainPath, error);
    return false;
  }
  std::filesystem::rename(temporaryToolchainPath, cacheToolchainPath, error);
  if (error) {
    cacheError = "cannot publish the toolchain marker: " + error.message();
    return false;
  }
  return true;
}

void Baseline::saveData() {
#ifdef UPDATE_BASELINE
  if (!PAGTest::HasFailure()) {
#ifdef GENERATE_BASELINE_IMAGES
    auto outPath = TestDir::GetRoot() + "/out";
    std::filesystem::remove_all(outPath);
    if (std::filesystem::exists(OUT_ROOT)) {
      std::filesystem::rename(OUT_ROOT, outPath);
    }
#endif
    if (!writeCacheData()) {
      ADD_FAILURE() << "Failed to publish baseline cache at " << cacheMD5Path
                    << (cacheError.empty() ? std::string() : ": " + cacheError);
    }
  } else {
    std::filesystem::remove_all(OUT_ROOT);
  }
  USE(RemoveEmptyFolder);
#else
  std::filesystem::remove(outMD5Path);
  if (!outputMD5.empty()) {
    CreateFolder(outMD5Path);
    std::ofstream outMD5File(outMD5Path);
    outMD5File << std::setw(4) << outputMD5 << std::endl;
    outMD5File.close();
  }
  CreateFolder(outVersionPath);
  std::ofstream versionFile(outVersionPath);
  versionFile << std::setw(4) << outputVersions << std::endl;
  versionFile.close();
  RemoveEmptyFolder(OUT_ROOT);
#endif
}

bool Baseline::compareMd5(const std::string& key, const std::string& md5) {
#ifdef UPDATE_BASELINE
  setJSONValue(outputMD5, key, md5);
  return true;
#endif
  auto baselineVersion = getJSONValue(baselineVersions, key);
  auto cacheVersion = getJSONValue(cacheVersions, key);
  auto expectedMD5 = getJSONValue(cacheMD5, key);
  auto missing = baselineVersion.empty() || cacheVersions.empty() || cacheMD5.empty() ||
                 cacheToolchainMismatch;
#if defined(__EMSCRIPTEN__)
  missing = missing || cacheVersion.empty() || expectedMD5.empty();
#else
  // Only keys absent from both files in a nonempty cache are new. A one-sided entry is incomplete,
  // not an accepted version change, even when its version differs from the repository ledger.
  missing = missing || (cacheVersion.empty() != expectedMD5.empty());
#endif
  bool matches = false;
  if (missing) {
    ++missingBaseline;
  } else if (baselineVersion != cacheVersion) {
    ++versionSkipped;
    matches = true;
  } else {
    ++compared;
    matches = expectedMD5 == md5;
  }
  if (!matches) {
    setJSONValue(outputVersions, key, currentVersion);
    setJSONValue(outputMD5, key, md5);
    return false;
  }
  setJSONValue(outputVersions, key, baselineVersion);
  return true;
}

static std::vector<std::string> SplitJSONKey(const std::string& key) {
  std::vector<std::string> keys = {};
  size_t start;
  size_t end = 0;
  while ((start = key.find_first_not_of('/', end)) != std::string::npos) {
    end = key.find('/', start);
    keys.push_back(key.substr(start, end - start));
  }
  return keys;
}

static nlohmann::json* FindJSON(nlohmann::json& md5JSON, const std::string& key,
                                std::string* lastKey) {
  auto keys = SplitJSONKey(key);
  *lastKey = keys.back();
  keys.pop_back();
  auto json = &md5JSON;
  for (auto& jsonKey : keys) {
    if ((*json)[jsonKey] == nullptr) {
      (*json)[jsonKey] = {};
    }
    json = &(*json)[jsonKey];
  }
  return json;
}

std::string Baseline::getJSONValue(const nlohmann::json& target, const std::string& key) {
  std::lock_guard<std::mutex> autoLock(locker);
  auto keys = SplitJSONKey(key);
  if (keys.empty()) {
    return "";
  }
  auto json = &target;
  for (const auto& jsonKey : keys) {
    if (!json->is_object()) {
      return "";
    }
    auto value = json->find(jsonKey);
    if (value == json->end()) {
      return "";
    }
    json = &value.value();
  }
  return json->is_string() ? json->get<std::string>() : "";
}

void Baseline::setJSONValue(nlohmann::json& target, const std::string& key,
                            const std::string& value) {
  std::lock_guard<std::mutex> autoLock(locker);
  std::string jsonKey;
  auto json = FindJSON(target, key, &jsonKey);
  (*json)[jsonKey] = value;
}
}  // namespace pag
