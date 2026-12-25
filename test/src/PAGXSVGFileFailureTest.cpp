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

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>
#include "pagx/PAGXDocument.h"
#include "pagx/SVGExporter.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "utils/TestUtils.h"

namespace pag {
namespace {

#ifdef _WIN32
static void SetSvgTestEnv(const char* name, const char* value) {
  _putenv_s(name, value);
}

static void UnsetSvgTestEnv(const char* name) {
  _putenv_s(name, "");
}
#else
static void SetSvgTestEnv(const char* name, const char* value) {
  setenv(name, value, 1);
}

static void UnsetSvgTestEnv(const char* name) {
  unsetenv(name);
}
#endif

std::shared_ptr<pagx::PAGXDocument> MakeFileFailureDocument() {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rectangle = doc->makeNode<pagx::Rectangle>();
  rectangle->position = {50, 50};
  rectangle->size = {80, 80};
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {1, 0, 0, 1};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = color;
  layer->contents = {rectangle, fill};
  doc->layers.push_back(layer);
  return doc;
}

std::string ReadBytes(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
}

void WriteBytes(const std::filesystem::path& path, const std::string& bytes) {
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  output << bytes;
}

size_t CountSiblingTemporaries(const std::filesystem::path& target) {
  size_t count = 0;
  auto prefix = target.filename().string() + ".tmp-";
  for (const auto& entry : std::filesystem::directory_iterator(target.parent_path())) {
    if (entry.path().filename().string().rfind(prefix, 0) == 0) {
      count++;
    }
  }
  return count;
}

}  // namespace

// A write flush close or rename failure must report false and leave the previous bytes untouched,
// without leaking the sibling temporary file.
PAG_TEST(PAGXSVGFileFailureTest, ToFileKeepsPreviousBytesOnInjectedFailure) {
  auto doc = MakeFileFailureDocument();
  auto directory = std::filesystem::temp_directory_path() / "pagx_svg_file_failure";
  std::filesystem::remove_all(directory);
  std::filesystem::create_directories(directory);
  auto path = directory / "output.svg";
  WriteBytes(path, "OLD");

  const char* stages[] = {"write", "flush", "close", "replace"};
  for (const char* stage : stages) {
    SetSvgTestEnv("PAGX_SVG_FAIL_STAGE", stage);
    EXPECT_FALSE(pagx::SVGExporter::ToFile(*doc, path.string())) << stage;
    EXPECT_EQ(ReadBytes(path), "OLD") << stage;
    EXPECT_EQ(CountSiblingTemporaries(path), 0u) << stage;
  }
  UnsetSvgTestEnv("PAGX_SVG_FAIL_STAGE");
  EXPECT_EQ(CountSiblingTemporaries(path), 0u);

  // A target that cannot be replaced exercises the real rename error path, not the injected hook.
  auto directoryTarget = directory / "occupied.svg";
  std::filesystem::create_directories(directoryTarget / "child");
  EXPECT_FALSE(pagx::SVGExporter::ToFile(*doc, directoryTarget.string()));
  EXPECT_TRUE(std::filesystem::is_directory(directoryTarget));
  EXPECT_EQ(CountSiblingTemporaries(directoryTarget), 0u);

  ASSERT_TRUE(pagx::SVGExporter::ToFile(*doc, path.string()));
  EXPECT_NE(ReadBytes(path).find("<svg"), std::string::npos);
  std::filesystem::remove_all(directory);
}

// An exhausted output budget must fail the export instead of truncating the existing file, and a
// null diagnostics sink must not turn the same failure into a success.
PAG_TEST(PAGXSVGFileFailureTest, BudgetExhaustionKeepsPreviousBytes) {
  auto doc = MakeFileFailureDocument();
  auto path = std::filesystem::temp_directory_path() / "pagx_svg_budget_failure.svg";
  WriteBytes(path, "OLD");

  pagx::SVGExportOptions options = {};
  options.budget.maxOutputBytes = 8;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  EXPECT_TRUE(pagx::SVGExporter::ToSVG(*doc, options).empty());
  ASSERT_FALSE(diagnostics.empty());
  EXPECT_EQ(diagnostics.front().reasonCode, "budget-exceeded");

  EXPECT_FALSE(pagx::SVGExporter::ToFile(*doc, path.string(), options));
  EXPECT_EQ(ReadBytes(path), "OLD");

  pagx::SVGExportOptions withoutSink = options;
  withoutSink.diagnostics = nullptr;
  EXPECT_TRUE(pagx::SVGExporter::ToSVG(*doc, withoutSink).empty());
  EXPECT_FALSE(pagx::SVGExporter::ToFile(*doc, path.string(), withoutSink));
  EXPECT_EQ(ReadBytes(path), "OLD");

  ASSERT_TRUE(pagx::SVGExporter::ToFile(*doc, path.string()));
  EXPECT_NE(ReadBytes(path).find("<svg"), std::string::npos);
  std::filesystem::remove(path);
}

// An invalid document makes ToSVG empty; ToFile must then fail before touching the target.
PAG_TEST(PAGXSVGFileFailureTest, EmptyOutputKeepsPreviousBytes) {
  auto doc = MakeFileFailureDocument();
  auto path = std::filesystem::temp_directory_path() / "pagx_svg_empty_output.svg";
  WriteBytes(path, "OLD");
  doc->width = std::numeric_limits<float>::infinity();
  EXPECT_TRUE(pagx::SVGExporter::ToSVG(*doc).empty());
  EXPECT_FALSE(pagx::SVGExporter::ToFile(*doc, path.string()));
  EXPECT_EQ(ReadBytes(path), "OLD");
  std::filesystem::remove(path);
}

}  // namespace pag
