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

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>
#include "base/PAGTest.h"
#include "cli/CliUtils.h"
#include "cli/CommandBounds.h"
#include "cli/CommandEmbed.h"
#include "cli/CommandExport.h"
#include "cli/CommandFont.h"
#include "cli/CommandFormat.h"
#include "cli/CommandImport.h"
#include "cli/CommandLayout.h"
#include "cli/CommandRender.h"
#include "cli/CommandResolve.h"
#include "cli/CommandVerify.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/Text.h"
#include "pagx/types/Data.h"
#include "renderer/ImageEmbedder.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Pixmap.h"
#include "utils/Baseline.h"
#include "utils/CliTestUtils.h"
#include "utils/PAGXTestUtils.h"
#include "utils/ProjectPath.h"
#include "utils/TestDir.h"

namespace pag {

namespace {

void SetTestEnv(const char* name, const char* value) {
#ifdef _WIN32
  _putenv_s(name, value);
#else
  setenv(name, value, 1);
#endif
}

void UnsetTestEnv(const char* name) {
#ifdef _WIN32
  _putenv_s(name, "");
#else
  unsetenv(name);
#endif
}

}  // namespace
using namespace tgfx;

static std::string TempSubdir(const std::string& subdir) {
  auto dir = TempDir();
  if (!subdir.empty()) {
    dir += "/" + subdir;
    std::filesystem::create_directories(dir);
  }
  return dir;
}

static void ExpectWriteFailure(int (*run)(int, char*[]), std::vector<std::string> args) {
  StreamCapture errors(std::cerr);
  EXPECT_EQ(CallRun(run, std::move(args)), 1);
  EXPECT_NE(errors.str().find("failed to write"), std::string::npos) << errors.str();
}

static std::string CopyToTemp(const std::string& resourceName, const std::string& tempName,
                              const std::string& subdir = {}) {
  auto src = TestResourcePath(resourceName);
  auto dst = TempSubdir(subdir) + "/" + tempName;
  std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing);
  return dst;
}

static std::string CopyResourceToTemp(const std::string& resourceRelPath,
                                      const std::string& tempName, const std::string& subdir = {}) {
  auto src = ProjectPath::Absolute(resourceRelPath);
  auto dst = TempSubdir(subdir) + "/" + tempName;
  std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing);
  return dst;
}

static bool CompareRenderedImage(const std::string& imagePath, const std::string& key) {
  auto codec = ImageCodec::MakeFrom(imagePath);
  if (codec == nullptr) {
    return false;
  }
  Bitmap bitmap(codec->width(), codec->height(), false, false);
  if (bitmap.isEmpty()) {
    return false;
  }
  Pixmap pixmap(bitmap);
  if (!codec->readPixels(pixmap.info(), pixmap.writablePixels())) {
    return false;
  }
  return Baseline::Compare(pixmap, key);
}

static Bitmap RenderCLI(std::vector<std::string> args) {
  std::vector<char*> argv = {};
  argv.reserve(args.size());
  for (auto& arg : args) {
    argv.push_back(arg.data());
  }
  return pagx::cli::RenderToBitmap(static_cast<int>(argv.size()), argv.data());
}

static bool RenderAndCompare(std::vector<std::string> args, const std::string& key) {
  auto bitmap = RenderCLI(args);
  if (bitmap.isEmpty()) {
    return false;
  }
  Pixmap pixmap(bitmap);
  return Baseline::Compare(pixmap, key);
}

static std::string ExportToSVG(const std::string& pagxResourceName, const std::string& svgTempName,
                               std::vector<std::string> extraExportArgs = {}) {
  auto pagxPath = TestResourcePath(pagxResourceName);
  auto svgPath = TempDir() + "/" + svgTempName;
  std::vector<std::string> args = {"export", "--input", pagxPath, "--output", svgPath};
  for (auto& arg : extraExportArgs) {
    args.push_back(std::move(arg));
  }
  auto ret = CallRun(pagx::cli::RunExport, std::move(args));
  EXPECT_EQ(ret, 0);
  return svgPath;
}

CLI_TEST(PAGXCliTest, Format_PreserveNewline) {
  auto inputPath = TestResourcePath("format_preserve_newline.pagx");
  auto outputPath = TempDir() + "/format_newline_out.pagx";
  auto ret = CallRun(pagx::cli::RunFormat, {"format", "-o", outputPath, inputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_TRUE(output.find("&#10;") != std::string::npos);
  EXPECT_TRUE(output.find("Hello&#10;World") != std::string::npos);
}

//==============================================================================
// Format tests
//==============================================================================

CLI_TEST(PAGXCliTest, Format_Indentation) {
  auto inputPath = TestResourcePath("format_messy_indent.pagx");
  auto outputPath = TempDir() + "/messy_out.pagx";
  auto ret = CallRun(pagx::cli::RunFormat, {"format", "-o", outputPath, inputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_TRUE(output.find("  <Layer") != std::string::npos);
  EXPECT_TRUE(output.find("    <Rectangle") != std::string::npos);
  EXPECT_TRUE(output.find("    <Fill") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Format_AttributeReordering) {
  auto inputPath = TestResourcePath("format_attr_order.pagx");
  auto outputPath = TempDir() + "/attr_order_out.pagx";
  auto ret = CallRun(pagx::cli::RunFormat, {"format", "-o", outputPath, inputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  auto namePos = output.find("name=");
  auto alphaPos = output.find("alpha=");
  ASSERT_NE(namePos, std::string::npos);
  ASSERT_NE(alphaPos, std::string::npos);
  EXPECT_LT(namePos, alphaPos);
  auto rectPos = output.find("<Rectangle");
  ASSERT_NE(rectPos, std::string::npos);
  auto leftPos = output.find("left=", rectPos);
  auto widthPos = output.find("width=", rectPos);
  ASSERT_NE(leftPos, std::string::npos);
  ASSERT_NE(widthPos, std::string::npos);
  EXPECT_LT(leftPos, widthPos);
}

CLI_TEST(PAGXCliTest, Format_PreservesValues) {
  auto inputPath = TestResourcePath("format_preserve_values.pagx");
  auto outputPath = TempDir() + "/preserve_out.pagx";
  auto ret = CallRun(pagx::cli::RunFormat, {"format", "-o", outputPath, inputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_TRUE(output.find("visible=\"true\"") != std::string::npos);
  EXPECT_TRUE(output.find("alpha=\"1\"") != std::string::npos);
  EXPECT_TRUE(output.find("roundness=\"0\"") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Format_CustomIndent) {
  auto inputPath = TestResourcePath("verify_simple.pagx");
  auto outputPath = TempDir() + "/indent4_out.pagx";
  auto ret =
      CallRun(pagx::cli::RunFormat, {"format", "--indent", "4", "-o", outputPath, inputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_TRUE(output.find("    <Layer") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Format_DeepNesting) {
  auto inputPath = TestResourcePath("format_deep_nesting.pagx");
  auto outputPath = TempDir() + "/deep_out.pagx";
  auto ret = CallRun(pagx::cli::RunFormat, {"format", "-o", outputPath, inputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_TRUE(output.find("        <Rectangle") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Format_ResourcesBlock) {
  auto inputPath = TestResourcePath("format_resources.pagx");
  auto outputPath = TempDir() + "/resources_out.pagx";
  auto ret = CallRun(pagx::cli::RunFormat, {"format", "-o", outputPath, inputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_TRUE(output.find("  <Resources>") != std::string::npos);
  EXPECT_TRUE(output.find("    <PathData") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Format_InPlace) {
  auto inputPath = CopyToTemp("format_messy_indent.pagx", "format_inplace.pagx");
  auto ret = CallRun(pagx::cli::RunFormat, {"format", inputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(inputPath);
  EXPECT_TRUE(output.find("  <Layer") != std::string::npos);
  EXPECT_TRUE(output.find("    <Rectangle") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Format_IndentZero) {
  auto inputPath = TestResourcePath("verify_simple.pagx");
  auto outputPath = TempDir() + "/indent0_out.pagx";
  auto ret =
      CallRun(pagx::cli::RunFormat, {"format", "--indent", "0", "-o", outputPath, inputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_TRUE(output.find("<Layer") != std::string::npos);
  EXPECT_TRUE(output.find("  <Layer") == std::string::npos);
}

// Formatting preserves XML comments, blank lines, CDATA sections, and does not insert an XML
// declaration when the original file has none.
CLI_TEST(PAGXCliTest, Format_PreserveCommentsAndBlankLines) {
  auto inputPath = TestResourcePath("format_comments.pagx");
  auto outputPath = TempDir() + "/format_comments_out.pagx";
  auto ret = CallRun(pagx::cli::RunFormat, {"format", "-o", outputPath, inputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_TRUE(output.find("<!-- Top-level comment describing the file -->") != std::string::npos);
  EXPECT_TRUE(output.find("<!-- Section A -->") != std::string::npos);
  EXPECT_TRUE(output.find("<!-- Section B -->") != std::string::npos);
  EXPECT_TRUE(output.find("</Layer>\n\n  <!-- Section B -->") != std::string::npos);
  EXPECT_TRUE(output.find("<![CDATA[Hello & <World>]]>") != std::string::npos);
  EXPECT_TRUE(output.find("<?xml") == std::string::npos);
}

CLI_TEST(PAGXCliTest, Format_InvalidFile) {
  auto inputPath = TestResourcePath("verify_not_xml.pagx");
  auto outputPath = TempDir() + "/format_invalid_out.pagx";
  auto ret = CallRun(pagx::cli::RunFormat, {"format", "-o", outputPath, inputPath});
  EXPECT_NE(ret, 0);
}

//==============================================================================
// Bounds tests
//==============================================================================

CLI_TEST(PAGXCliTest, Bounds_AllLayers) {
  auto inputPath = TestResourcePath("bounds_layout.pagx");
  auto ret = CallRun(pagx::cli::RunBounds, {"bounds", inputPath});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Bounds_XPathById) {
  auto inputPath = TestResourcePath("bounds_layout.pagx");
  auto ret =
      CallRun(pagx::cli::RunBounds, {"bounds", "--xpath", "//Layer[@id='header']", inputPath});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Bounds_XPathNested) {
  auto inputPath = TestResourcePath("bounds_layout.pagx");
  auto ret =
      CallRun(pagx::cli::RunBounds, {"bounds", "--xpath", "//Layer[@id='card1']", inputPath});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Bounds_JsonOutput) {
  auto inputPath = TestResourcePath("bounds_layout.pagx");
  auto ret = CallRun(pagx::cli::RunBounds, {"bounds", "--json", inputPath});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Bounds_RelativeCoords) {
  auto inputPath = TestResourcePath("bounds_layout.pagx");
  auto ret = CallRun(pagx::cli::RunBounds, {"bounds", "--relative", "//Layer[@id='content']",
                                            "--xpath", "//Layer[@id='card1']", inputPath});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Bounds_MissingFile) {
  auto ret = CallRun(pagx::cli::RunBounds, {"bounds", "nonexistent_file.pagx"});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Bounds_IdTopLevel) {
  auto inputPath = TestResourcePath("bounds_layout.pagx");
  auto ret = CallRun(pagx::cli::RunBounds, {"bounds", "--id", "header", inputPath});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Bounds_IdNested) {
  auto inputPath = TestResourcePath("bounds_layout.pagx");
  auto ret = CallRun(pagx::cli::RunBounds, {"bounds", "--id", "card1", inputPath});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Bounds_IdWithJson) {
  auto inputPath = TestResourcePath("bounds_layout.pagx");
  auto ret = CallRun(pagx::cli::RunBounds, {"bounds", "--id", "sidebar", "--json", inputPath});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Bounds_IdWithRelative) {
  auto inputPath = TestResourcePath("bounds_layout.pagx");
  auto ret = CallRun(pagx::cli::RunBounds, {"bounds", "--id", "card1", "--relative",
                                            "//Layer[@id='content']", inputPath});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Bounds_IdNotFound) {
  auto inputPath = TestResourcePath("bounds_layout.pagx");
  auto ret = CallRun(pagx::cli::RunBounds, {"bounds", "--id", "nonexistent", inputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Bounds_IdAndXPathMutuallyExclusive) {
  auto inputPath = TestResourcePath("bounds_layout.pagx");
  auto ret = CallRun(pagx::cli::RunBounds,
                     {"bounds", "--id", "header", "--xpath", "//Layer[1]", inputPath});
  EXPECT_NE(ret, 0);
}

static std::string WriteTempRenderFile(const std::string& name, const std::string& xml) {
  auto path = TempDir() + "/" + name;
  std::ofstream out(path);
  out << xml;
  return path;
}

static tgfx::Bitmap RenderCliFile(std::vector<std::string> args, const std::string& path) {
  args.push_back(path);
  std::vector<char*> argv = {};
  for (auto& arg : args) {
    argv.push_back(arg.data());
  }
  return pagx::cli::RenderToBitmap(static_cast<int>(argv.size()), argv.data());
}

CLI_TEST(PAGXCliTest, Render_DecimalScalePreservesDimensions) {
  auto path = WriteTempRenderFile(
      "render_decimal_scale.pagx",
      "<pagx width=\"100\" height=\"100\"><Layer>"
      "<Rectangle position=\"50,50\" size=\"100,100\"/><Fill color=\"#3366FF\"/>"
      "</Layer></pagx>");
  auto tenth = RenderCliFile({"render", "--scale", "0.1"}, path);
  ASSERT_FALSE(tenth.isEmpty());
  EXPECT_EQ(tenth.width(), 10);
  EXPECT_EQ(tenth.height(), 10);
  auto fifth = RenderCliFile({"render", "--scale", "0.2"}, path);
  ASSERT_FALSE(fifth.isEmpty());
  EXPECT_EQ(fifth.width(), 20);
  EXPECT_EQ(fifth.height(), 20);
}

CLI_TEST(PAGXCliTest, Render_TargetViewUsesDocumentWindow) {
  auto path = WriteTempRenderFile(
      "render_target_view.pagx",
      "<pagx width=\"300\" height=\"500\" targetLayer=\"@target\" outputBounds=\"0,0,300,500\">\n"
      "  <Layer id=\"container\">\n"
      "    <Layer id=\"preceding\">\n"
      "      <Rectangle position=\"150,250\" size=\"300,500\"/>\n"
      "      <Fill color=\"#FF0000\"/>\n"
      "    </Layer>\n"
      "    <Layer id=\"target\">\n"
      "      <Rectangle position=\"40,300\" size=\"80,40\"/>\n"
      "      <Fill color=\"#0000FF\"/>\n"
      "    </Layer>\n"
      "    <Layer id=\"later\"/>\n"
      "  </Layer>\n"
      "</pagx>\n");
  auto bitmap = RenderCliFile({"render"}, path);
  ASSERT_FALSE(bitmap.isEmpty());
  EXPECT_EQ(bitmap.width(), 300);
  EXPECT_EQ(bitmap.height(), 500);
  // The preceding full-page rectangle is sampling context only; it must not be delivered.
  EXPECT_NEAR(bitmap.getColor(200, 100).alpha, 0.0f, 0.01f);
  auto target = bitmap.getColor(40, 300);
  EXPECT_GT(target.blue, 0.9f);
  EXPECT_GT(target.alpha, 0.99f);
}

CLI_TEST(PAGXCliTest, Render_TargetViewBackgroundFillsPaddingAndBlendsAlpha) {
  auto path = WriteTempRenderFile(
      "render_target_view_background.pagx",
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" outputBounds=\"0,0,100,100\">"
      "<Layer id=\"target\" alpha=\"0.5\">"
      "<Rectangle position=\"50,50\" size=\"40,40\"/><Fill color=\"#0000FF\"/>"
      "</Layer></pagx>");
  auto bitmap = RenderCliFile({"render", "--background", "#00FF00"}, path);
  ASSERT_FALSE(bitmap.isEmpty());
  auto padding = bitmap.getColor(10, 10);
  EXPECT_NEAR(padding.red, 0.0f, 0.01f);
  EXPECT_NEAR(padding.green, 1.0f, 0.01f);
  EXPECT_NEAR(padding.blue, 0.0f, 0.01f);
  EXPECT_NEAR(padding.alpha, 1.0f, 0.01f);
  auto target = bitmap.getColor(50, 50);
  EXPECT_NEAR(target.red, 0.0f, 0.01f);
  EXPECT_NEAR(target.green, 0.5f, 0.01f);
  EXPECT_NEAR(target.blue, 0.5f, 0.01f);
  EXPECT_NEAR(target.alpha, 1.0f, 0.01f);
}

CLI_TEST(PAGXCliTest, Render_TargetViewCropIsRelativeToTarget) {
  auto path = WriteTempRenderFile(
      "render_target_view_crop.pagx",
      "<pagx width=\"300\" height=\"500\" targetLayer=\"@target\" outputBounds=\"0,0,300,500\">\n"
      "  <Layer id=\"target\">\n"
      "    <Rectangle position=\"40,300\" size=\"80,40\"/>\n"
      "    <Fill color=\"#0000FF\"/>\n"
      "  </Layer>\n"
      "</pagx>\n");
  auto bitmap = RenderCliFile({"render", "--crop", "0,0,40,20"}, path);
  ASSERT_FALSE(bitmap.isEmpty());
  EXPECT_EQ(bitmap.width(), 40);
  EXPECT_EQ(bitmap.height(), 20);
  EXPECT_GT(bitmap.getColor(20, 10).blue, 0.9f);
}

CLI_TEST(PAGXCliTest, Render_TargetViewExplicitSelectionWins) {
  auto path = WriteTempRenderFile(
      "render_target_view_explicit.pagx",
      "<pagx width=\"300\" height=\"500\" targetLayer=\"@target\" outputBounds=\"0,0,300,500\">\n"
      "  <Layer id=\"target\">\n"
      "    <Rectangle position=\"40,300\" size=\"80,40\"/>\n"
      "    <Fill color=\"#0000FF\"/>\n"
      "  </Layer>\n"
      "  <Layer id=\"other\">\n"
      "    <Rectangle position=\"50,50\" size=\"100,60\"/>\n"
      "    <Fill color=\"#00FF00\"/>\n"
      "  </Layer>\n"
      "</pagx>\n");
  auto bitmap = RenderCliFile({"render", "--id", "other"}, path);
  ASSERT_FALSE(bitmap.isEmpty());
  EXPECT_EQ(bitmap.width(), 100);
  EXPECT_EQ(bitmap.height(), 60);
  EXPECT_GT(bitmap.getColor(50, 30).green, 0.9f);
}

CLI_TEST(PAGXCliTest, Export_TargetViewRejectedByWriters) {
  struct ViewCase {
    const char* name;
    const char* attributes;
  };
  const ViewCase cases[] = {
      {"paired", "targetLayer=\"@target\" outputBounds=\"0,0,50,50\""},
      {"single_field", "targetLayer=\"@target\""},
      {"invalid_bounds", "targetLayer=\"@target\" outputBounds=\"0,0,0,50\""},
      {"missing_target", "targetLayer=\"@missing\" outputBounds=\"0,0,50,50\""},
      {"unparsed_bounds", "targetLayer=\"@target\" outputBounds=\"0,0,bad,50\""},
  };
  struct FormatCase {
    const char* cliName;
    const char* exportLabel;
  };
  const FormatCase formats[] = {{"svg", "SVG"}, {"html", "HTML"}, {"pptx", "PPT"}};
  for (const auto& viewCase : cases) {
    auto fileName = "export_target_view_" + std::string(viewCase.name) + ".pagx";
    auto path = WriteTempRenderFile(
        fileName, "<pagx width=\"100\" height=\"100\" " + std::string(viewCase.attributes) +
                      ">\n"
                      "  <Layer id=\"target\">\n"
                      "    <Rectangle position=\"50,50\" size=\"100,100\"/>\n"
                      "    <Fill color=\"#3366FF\"/>\n"
                      "  </Layer>\n"
                      "</pagx>\n");
    for (const auto& format : formats) {
      auto output = TempDir() + "/export_target_view_" + viewCase.name + "." + format.cliName;
      std::filesystem::remove(output);
      StreamCapture errCapture(std::cerr);
      auto ret = CallRun(pagx::cli::RunExport, {"export", "--format", format.cliName, "--input",
                                                path, "--output", output});
      auto stderrText = errCapture.str();
      EXPECT_NE(ret, 0) << viewCase.name << " " << format.cliName;
      auto expected = std::string(format.exportLabel) +
                      " export does not support documents with targetLayer/outputBounds.";
      EXPECT_NE(stderrText.find(expected), std::string::npos)
          << viewCase.name << " " << format.cliName << ": " << stderrText;
      EXPECT_EQ(stderrText.find("failed to write"), std::string::npos)
          << viewCase.name << " " << format.cliName << ": " << stderrText;
      EXPECT_FALSE(std::filesystem::exists(output)) << viewCase.name << " " << format.cliName;
    }
  }
}

CLI_TEST(PAGXCliTest, Export_OutputBoundsRoundTripPassesVerify) {
  auto doc = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" "
      "outputBounds=\"0,0,0.00001,0.00002\"><Layer id=\"target\">"
      "<Rectangle position=\"0,0\" size=\"10,10\"/><Fill color=\"#FF0000\"/>"
      "</Layer></pagx>");
  ASSERT_NE(doc, nullptr);
  ASSERT_TRUE(doc->errors.empty());
  auto xml = pagx::PAGXExporter::ToXML(*doc);
  auto attribute = xml.find("outputBounds=\"");
  ASSERT_NE(attribute, std::string::npos);
  auto valueStart = attribute + std::strlen("outputBounds=\"");
  auto valueEnd = xml.find('"', valueStart);
  ASSERT_NE(valueEnd, std::string::npos);
  auto value = xml.substr(valueStart, valueEnd - valueStart);
  // The schema requires decimal notation for outputBounds.
  EXPECT_EQ(value.find_first_of("eE"), std::string::npos) << value;

  auto path = WriteTempRenderFile("export_output_bounds_roundtrip.pagx", xml);
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Render_TargetViewRejectsTimeAndInvalidFields) {
  auto path = WriteTempRenderFile(
      "render_target_view_time.pagx",
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" outputBounds=\"0,0,100,100\">\n"
      "  <Layer id=\"target\"/>\n"
      "</pagx>\n");
  EXPECT_TRUE(RenderCliFile({"render", "--time", "0"}, path).isEmpty());

  auto invalidPath = WriteTempRenderFile(
      "render_target_view_invalid.pagx",
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@missing\" outputBounds=\"0,0,10,10\">\n"
      "  <Layer id=\"target\"/>\n"
      "</pagx>\n");
  EXPECT_TRUE(RenderCliFile({"render"}, invalidPath).isEmpty());
  // An explicit selection must not mask an invalid target view.
  EXPECT_TRUE(RenderCliFile({"render", "--id", "target"}, invalidPath).isEmpty());
}

//==============================================================================
// Render tests — Verify rendered output matches baseline screenshots
//==============================================================================

CLI_PIXEL_TEST(PAGXCliTest, Render_Basic) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  EXPECT_TRUE(RenderAndCompare({"render", inputPath}, "PAGXCliTest/RenderBasic"));
}

CLI_PIXEL_TEST(PAGXCliTest, Render_Gradient) {
  auto inputPath = TestResourcePath("render_gradient.pagx");
  EXPECT_TRUE(RenderAndCompare({"render", inputPath}, "PAGXCliTest/RenderGradient"));
}

CLI_PIXEL_TEST(PAGXCliTest, Render_Scale) {
  auto inputPath = TestResourcePath("render_scale.pagx");
  EXPECT_TRUE(RenderAndCompare({"render", "--scale", "2.0", inputPath}, "PAGXCliTest/RenderScale"));
}

CLI_PIXEL_TEST(PAGXCliTest, Render_Crop) {
  auto inputPath = TestResourcePath("render_crop.pagx");
  EXPECT_TRUE(
      RenderAndCompare({"render", "--crop", "50,50,100,100", inputPath}, "PAGXCliTest/RenderCrop"));
}

CLI_PIXEL_TEST(PAGXCliTest, Render_Background) {
  auto inputPath = TestResourcePath("render_background.pagx");
  EXPECT_TRUE(RenderAndCompare({"render", "--background", "#0088FF", inputPath},
                               "PAGXCliTest/RenderBackground"));
}

CLI_TEST(PAGXCliTest, Render_BackdropStyles) {
  auto inputPath = TestResourcePath("render_layer_backdrop.pagx");
  std::vector<std::string> args = {"render", inputPath};
  std::vector<char*> argv;
  for (auto& arg : args) {
    argv.push_back(arg.data());
  }
  auto bitmap = pagx::cli::RenderToBitmap(static_cast<int>(argv.size()), argv.data());
  ASSERT_FALSE(bitmap.isEmpty());
  EXPECT_EQ(bitmap.width(), 320);
  EXPECT_EQ(bitmap.height(), 180);

  auto blurredRed = bitmap.getColor(90, 55);
  auto glassBlue = bitmap.getColor(230, 55);
  EXPECT_GT(blurredRed.red, blurredRed.blue);
  EXPECT_GT(glassBlue.blue, glassBlue.red);
  EXPECT_GT(blurredRed.alpha, 0.99f);
  EXPECT_GT(glassBlue.alpha, 0.99f);
}

// --time must drive both the top-level animations and the timelines mounted on Composition slots,
// honoring each slot's evaluationOffset and playing state.
CLI_TEST(PAGXCliTest, Render_TimeDrivesCompositionTimelines) {
  auto start = RenderAnimatedTimelinesAt("0.05");
  ASSERT_FALSE(start.isEmpty());
  EXPECT_GT(start.getColor(50, 50).blue, 0.9f);
  EXPECT_GT(start.getColor(150, 50).green, 0.9f);
  EXPECT_GT(start.getColor(250, 50).green, 0.9f);

  // Frame 12: past the top-level switch at frame 10, still inside the slot's 5-frame offset.
  auto delayed = RenderAnimatedTimelinesAt("0.2");
  ASSERT_FALSE(delayed.isEmpty());
  EXPECT_GT(delayed.getColor(50, 50).red, 0.9f);
  EXPECT_LT(delayed.getColor(50, 50).blue, 0.1f);
  EXPECT_GT(delayed.getColor(150, 50).green, 0.9f);
  EXPECT_LT(delayed.getColor(150, 50).red, 0.1f);

  // Frame 18: the offset slot has switched to red, the paused slot keeps its first frame.
  auto switched = RenderAnimatedTimelinesAt("0.3");
  ASSERT_FALSE(switched.isEmpty());
  EXPECT_GT(switched.getColor(150, 50).red, 0.9f);
  EXPECT_LT(switched.getColor(150, 50).green, 0.1f);
  EXPECT_GT(switched.getColor(250, 50).green, 0.9f);
  EXPECT_LT(switched.getColor(250, 50).red, 0.1f);
}

static void ExpectSamePixels(const tgfx::Bitmap& expected, const tgfx::Bitmap& actual) {
  ASSERT_FALSE(expected.isEmpty());
  ASSERT_FALSE(actual.isEmpty());
  ASSERT_EQ(actual.width(), expected.width());
  ASSERT_EQ(actual.height(), expected.height());
  tgfx::Pixmap expectedPixels(expected);
  tgfx::Pixmap actualPixels(actual);
  auto packedRowBytes = static_cast<size_t>(expected.width()) * 4;
  ASSERT_GE(expectedPixels.rowBytes(), packedRowBytes);
  ASSERT_GE(actualPixels.rowBytes(), packedRowBytes);
  auto* expectedData = static_cast<const uint8_t*>(expectedPixels.pixels());
  auto* actualData = static_cast<const uint8_t*>(actualPixels.pixels());
  for (int row = 0; row < expected.height(); ++row) {
    EXPECT_EQ(std::memcmp(actualData + static_cast<size_t>(row) * actualPixels.rowBytes(),
                          expectedData + static_cast<size_t>(row) * expectedPixels.rowBytes(),
                          packedRowBytes),
              0)
        << "row " << row;
  }
}

CLI_TEST(PAGXCliTest, Render_FrameSequenceMatchesSingleFrameTimes) {
  auto inputPath = TestResourcePath("render_animated_timelines.pagx");
  auto framesDir = TempDir() + "/animated_frame_sequence";
  std::filesystem::remove_all(framesDir);
  auto ret =
      CallRun(pagx::cli::RunRender, {"render", "--frames-dir", framesDir, "--fps", "20",
                                     "--duration", "0.35", "--background", "#FFFFFF", inputPath});
  ASSERT_EQ(ret, 0);

  const char* timeSeconds[] = {"0", "0.05", "0.1", "0.15", "0.2", "0.25", "0.3"};
  for (int frame = 0; frame < 7; ++frame) {
    char fileName[32] = {};
    std::snprintf(fileName, sizeof(fileName), "f_%06d.png", frame);
    auto codec = tgfx::ImageCodec::MakeFrom(framesDir + "/" + fileName);
    ASSERT_NE(codec, nullptr) << "frame " << frame;
    tgfx::Bitmap actual(codec->width(), codec->height(), false, false);
    ASSERT_FALSE(actual.isEmpty());
    {
      tgfx::Pixmap actualPixels(actual);
      ASSERT_TRUE(codec->readPixels(actualPixels.info(), actualPixels.writablePixels()));
    }
    auto expected = RenderAnimatedTimelinesAt(timeSeconds[frame], true);
    ExpectSamePixels(expected, actual);
  }
}

CLI_TEST(PAGXCliTest, Render_FrameSequenceRejectsNonEmptyDirectory) {
  auto inputPath = TestResourcePath("render_animated_timelines.pagx");
  auto framesDir = TempDir() + "/nonempty_frame_sequence";
  std::filesystem::remove_all(framesDir);
  std::filesystem::create_directories(framesDir);
  auto staleFile = framesDir + "/stale.png";
  {
    std::ofstream out(staleFile);
    out << "keep";
  }
  std::string errors;
  int ret = 0;
  {
    StreamCapture capturedErr(std::cerr);
    ret = CallRun(pagx::cli::RunRender,
                  {"render", "--frames-dir", framesDir, "--fps", "20", inputPath});
    errors = capturedErr.str();
  }
  EXPECT_NE(ret, 0);
  EXPECT_NE(errors.find("must be empty"), std::string::npos);
  EXPECT_EQ(ReadTextFile(staleFile), "keep");
  EXPECT_FALSE(std::filesystem::is_empty(framesDir));
}

CLI_PIXEL_TEST(PAGXCliTest, Render_WebpFormat) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempDir() + "/RenderWebpFormat.webp";
  auto ret =
      CallRun(pagx::cli::RunRender, {"render", "-o", outputPath, "--format", "webp", inputPath});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(CompareRenderedImage(outputPath, "PAGXCliTest/RenderWebpFormat"));
}

CLI_PIXEL_TEST(PAGXCliTest, Render_JpgFormat) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempDir() + "/RenderJpgFormat.jpg";
  auto ret =
      CallRun(pagx::cli::RunRender, {"render", "-o", outputPath, "--format", "jpg", inputPath});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(CompareRenderedImage(outputPath, "PAGXCliTest/RenderJpgFormat"));
}

CLI_TEST(PAGXCliTest, Render_Quality) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempDir() + "/RenderQuality.webp";
  auto ret = CallRun(pagx::cli::RunRender, {"render", "-o", outputPath, "--format", "webp",
                                            "--quality", "80", inputPath});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
  EXPECT_GT(std::filesystem::file_size(outputPath), 0u);
}

CLI_PIXEL_TEST(PAGXCliTest, Render_CombinedOptions) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  EXPECT_TRUE(RenderAndCompare(
      {"render", "--scale", "2.0", "--crop", "0,0,200,200", "--background", "#FFFF00", inputPath},
      "PAGXCliTest/RenderCombinedOptions"));
}

CLI_PIXEL_TEST(PAGXCliTest, Render_Text) {
  auto inputPath = TestResourcePath("render_text.pagx");
  EXPECT_TRUE(RenderAndCompare({"render", inputPath}, "PAGXCliTest/RenderText"));
}

CLI_TEST(PAGXCliTest, Render_MissingFile) {
  auto outputPath = TempDir() + "/RenderMissingFile.png";
  std::string errors;
  int ret = 0;
  {
    StreamCapture capturedErr(std::cerr);
    ret = CallRun(pagx::cli::RunRender, {"render", "-o", outputPath, "nonexistent.pagx"});
    errors = capturedErr.str();
  }
  EXPECT_NE(ret, 0);
  EXPECT_NE(errors.find("pagx render: error: failed to load"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Render_DefaultOutput) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto ret = CallRun(pagx::cli::RunRender, {"render", inputPath});
  EXPECT_EQ(ret, 0);
  auto defaultOutput = ProjectPath::Absolute("resources/cli/render_basic.png");
  EXPECT_TRUE(std::filesystem::exists(defaultOutput));
  std::filesystem::remove(defaultOutput);
}

CLI_TEST(PAGXCliTest, Render_InvalidScale) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempDir() + "/RenderInvalidScale.png";
  std::string errors;
  int ret = 0;
  {
    StreamCapture capturedErr(std::cerr);
    ret = CallRun(pagx::cli::RunRender, {"render", "-o", outputPath, "--scale", "0", inputPath});
    errors = capturedErr.str();
  }
  EXPECT_NE(ret, 0);
  EXPECT_NE(errors.find("pagx render: error: invalid scale"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Render_FontAndSequenceErrorsUseTheErrorPrefix) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  std::string errors;
  int ret = 0;
  {
    StreamCapture capturedErr(std::cerr);
    ret = CallRun(pagx::cli::RunRender,
                  {"render", "--font", TempDir() + "/missing-font.ttf", inputPath});
    errors = capturedErr.str();
  }
  EXPECT_NE(ret, 0);
  EXPECT_NE(errors.find("pagx render: error: failed to load font"), std::string::npos);

  auto framesPath = TempDir() + "/render-sequence-not-a-directory";
  {
    std::ofstream out(framesPath);
    out << "file";
  }
  {
    StreamCapture capturedErr(std::cerr);
    ret = CallRun(pagx::cli::RunRender, {"render", "--frames-dir", framesPath, inputPath});
    errors = capturedErr.str();
  }
  EXPECT_NE(ret, 0);
  EXPECT_NE(errors.find("pagx render: error: failed to create directory"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Render_InvalidCrop) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempDir() + "/RenderInvalidCrop.png";
  auto ret =
      CallRun(pagx::cli::RunRender, {"render", "-o", outputPath, "--crop", "abc", inputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Render_InvalidBackground) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempDir() + "/RenderInvalidBg.png";
  auto ret = CallRun(pagx::cli::RunRender,
                     {"render", "-o", outputPath, "--background", "notacolor", inputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Render_UnsupportedFormat) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempDir() + "/RenderUnsupported.bmp";
  auto ret =
      CallRun(pagx::cli::RunRender, {"render", "-o", outputPath, "--format", "bmp", inputPath});
  EXPECT_NE(ret, 0);
}

CLI_PIXEL_TEST(PAGXCliTest, Render_IdFull) {
  auto inputPath = TestResourcePath("render_layer_target.pagx");
  EXPECT_TRUE(RenderAndCompare({"render", inputPath}, "PAGXCliTest/RenderIdFull"));
}

CLI_PIXEL_TEST(PAGXCliTest, Render_IdBadge) {
  auto inputPath = TestResourcePath("render_layer_target.pagx");
  EXPECT_TRUE(
      RenderAndCompare({"render", "--id", "badge", inputPath}, "PAGXCliTest/RenderIdBadge"));
}

CLI_PIXEL_TEST(PAGXCliTest, Render_IdCard) {
  auto inputPath = TestResourcePath("render_layer_target.pagx");
  EXPECT_TRUE(RenderAndCompare({"render", "--id", "card", inputPath}, "PAGXCliTest/RenderIdCard"));
}

CLI_PIXEL_TEST(PAGXCliTest, Render_IdBanner) {
  auto inputPath = TestResourcePath("render_layer_target.pagx");
  EXPECT_TRUE(
      RenderAndCompare({"render", "--id", "banner", inputPath}, "PAGXCliTest/RenderIdBanner"));
}

CLI_PIXEL_TEST(PAGXCliTest, Render_IdNestedIcon) {
  auto inputPath = TestResourcePath("render_layer_target.pagx");
  EXPECT_TRUE(
      RenderAndCompare({"render", "--id", "icon", inputPath}, "PAGXCliTest/RenderIdNestedIcon"));
}

CLI_PIXEL_TEST(PAGXCliTest, Render_IdWithScale) {
  auto inputPath = TestResourcePath("render_layer_target.pagx");
  EXPECT_TRUE(RenderAndCompare({"render", "--id", "banner", "--scale", "2", inputPath},
                               "PAGXCliTest/RenderIdWithScale"));
}

CLI_PIXEL_TEST(PAGXCliTest, Render_IdWithCrop) {
  auto inputPath = TestResourcePath("render_layer_target.pagx");
  EXPECT_TRUE(RenderAndCompare({"render", "--id", "banner", "--crop", "60,0,120,80", inputPath},
                               "PAGXCliTest/RenderIdWithCrop"));
}

CLI_PIXEL_TEST(PAGXCliTest, Render_XPathLayer) {
  auto inputPath = TestResourcePath("render_layer_target.pagx");
  EXPECT_TRUE(RenderAndCompare({"render", "--xpath", "//Layer[@id='badge']", inputPath},
                               "PAGXCliTest/RenderXPathLayer"));
}

CLI_TEST(PAGXCliTest, Render_IdNotFound) {
  auto inputPath = TestResourcePath("render_layer_target.pagx");
  auto outputPath = TempDir() + "/RenderIdNotFound.png";
  auto ret =
      CallRun(pagx::cli::RunRender, {"render", "-o", outputPath, "--id", "nonexistent", inputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Render_IdAndXPathMutuallyExclusive) {
  auto inputPath = TestResourcePath("render_layer_target.pagx");
  auto outputPath = TempDir() + "/RenderMutualExclusive.png";
  auto ret = CallRun(pagx::cli::RunRender, {"render", "-o", outputPath, "--id", "badge", "--xpath",
                                            "//Layer[1]", inputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Render_XPathNoMatch) {
  auto inputPath = TestResourcePath("render_layer_target.pagx");
  auto outputPath = TempDir() + "/RenderXPathNoMatch.png";
  auto ret = CallRun(pagx::cli::RunRender,
                     {"render", "-o", outputPath, "--xpath", "//Layer[@id='nope']", inputPath});
  EXPECT_NE(ret, 0);
}

//==============================================================================
// Font tests
//==============================================================================

CLI_TEST(PAGXCliTest, Font_FromFile) {
  auto fontPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  auto ret = CallRun(pagx::cli::RunFont, {"font", "--file", fontPath});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Font_JsonOutput) {
  auto fontPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  auto ret = CallRun(pagx::cli::RunFont, {"font", "--file", fontPath, "--json"});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Font_FileNotFound) {
  auto ret = CallRun(pagx::cli::RunFont, {"font", "--file", "nonexistent.ttf"});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Font_MutualExclusive) {
  auto ret = CallRun(pagx::cli::RunFont, {"font", "--file", "x.ttf", "--name", "Arial"});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Font_NoSource) {
  auto ret = CallRun(pagx::cli::RunFont, {"font"});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, FontInfo_Retired_PrintsRedirectError) {
  const std::string expected =
      "pagx font: 'info' subcommand has been removed, use 'pagx font' instead";

  // Variant 1: with a positional argument
  {
    std::streambuf* oldCerr = std::cerr.rdbuf();
    std::ostringstream capturedErr;
    std::cerr.rdbuf(capturedErr.rdbuf());
    auto ret = CallRun(pagx::cli::RunFont, {"font", "info", "--file", "x.otf"});
    std::cerr.rdbuf(oldCerr);
    EXPECT_EQ(ret, 1);
    EXPECT_NE(capturedErr.str().find(expected), std::string::npos);
  }

  // Variant 2: no extra arguments
  {
    std::streambuf* oldCerr = std::cerr.rdbuf();
    std::ostringstream capturedErr;
    std::cerr.rdbuf(capturedErr.rdbuf());
    auto ret = CallRun(pagx::cli::RunFont, {"font", "info"});
    std::cerr.rdbuf(oldCerr);
    EXPECT_EQ(ret, 1);
    EXPECT_NE(capturedErr.str().find(expected), std::string::npos);
  }
}

CLI_TEST(PAGXCliTest, Font_HelpShowsCurrentFlags) {
  std::streambuf* oldCout = std::cout.rdbuf();
  std::ostringstream capturedOut;
  std::cout.rdbuf(capturedOut.rdbuf());
  auto ret = CallRun(pagx::cli::RunFont, {"font", "--help"});
  std::cout.rdbuf(oldCout);

  EXPECT_EQ(ret, 0);
  auto help = capturedOut.str();
  EXPECT_NE(help.find("--list"), std::string::npos);
  EXPECT_NE(help.find("--file"), std::string::npos);
  EXPECT_NE(help.find("--name"), std::string::npos);
  EXPECT_NE(help.find("--size"), std::string::npos);
  EXPECT_NE(help.find("--json"), std::string::npos);
  EXPECT_EQ(help.find("embed"), std::string::npos);
  EXPECT_EQ(help.find(" info "), std::string::npos);
  EXPECT_EQ(help.find(" info\n"), std::string::npos);
  EXPECT_EQ(help.find("\n  info "), std::string::npos);
}

CLI_TEST(PAGXCliTest, FontList_TextOutput) {
  std::streambuf* oldCout = std::cout.rdbuf();
  std::ostringstream capturedOut;
  std::cout.rdbuf(capturedOut.rdbuf());
  auto ret = CallRun(pagx::cli::RunFont, {"font", "--list"});
  std::cout.rdbuf(oldCout);

  EXPECT_EQ(ret, 0);
  auto out = capturedOut.str();
  EXPECT_FALSE(out.empty());
  EXPECT_NE(out.find('\n'), std::string::npos);
  int nonEmptyLines = 0;
  size_t start = 0;
  while (start < out.size()) {
    size_t end = out.find('\n', start);
    if (end == std::string::npos) {
      end = out.size();
    }
    if (end > start) {
      std::string line = out.substr(start, end - start);
      if (line.find_first_not_of(" \t\r") != std::string::npos) {
        ++nonEmptyLines;
      }
    }
    start = end + 1;
  }
  EXPECT_GE(nonEmptyLines, 2);
}

CLI_TEST(PAGXCliTest, FontList_JsonOutput) {
  std::streambuf* oldCout = std::cout.rdbuf();
  std::ostringstream capturedOut;
  std::cout.rdbuf(capturedOut.rdbuf());
  auto ret = CallRun(pagx::cli::RunFont, {"font", "--list", "--json"});
  std::cout.rdbuf(oldCout);

  EXPECT_EQ(ret, 0);
  auto out = capturedOut.str();
  EXPECT_FALSE(out.empty());
  auto trimEnd = out.find_last_not_of(" \t\r\n");
  ASSERT_NE(trimEnd, std::string::npos);
  auto trimStart = out.find_first_not_of(" \t\r\n");
  ASSERT_NE(trimStart, std::string::npos);
  EXPECT_EQ(out[trimStart], '[');
  EXPECT_EQ(out[trimEnd], ']');
  EXPECT_NE(out.find("\"family\""), std::string::npos);
  EXPECT_NE(out.find("\"styles\""), std::string::npos);
}

CLI_TEST(PAGXCliTest, FontList_MutualExclusive) {
  const std::string expected = "pagx font: --list cannot be combined with --file or --name";

  // Variant 1: --list + --file
  {
    std::streambuf* oldCerr = std::cerr.rdbuf();
    std::ostringstream capturedErr;
    std::cerr.rdbuf(capturedErr.rdbuf());
    auto ret = CallRun(pagx::cli::RunFont, {"font", "--list", "--file", "x.otf"});
    std::cerr.rdbuf(oldCerr);
    EXPECT_EQ(ret, 1);
    EXPECT_NE(capturedErr.str().find(expected), std::string::npos);
  }

  // Variant 2: --list + --name
  {
    std::streambuf* oldCerr = std::cerr.rdbuf();
    std::ostringstream capturedErr;
    std::cerr.rdbuf(capturedErr.rdbuf());
    auto ret = CallRun(pagx::cli::RunFont, {"font", "--list", "--name", "Arial"});
    std::cerr.rdbuf(oldCerr);
    EXPECT_EQ(ret, 1);
    EXPECT_NE(capturedErr.str().find(expected), std::string::npos);
  }
}

CLI_TEST(PAGXCliTest, Font_UnknownSubcommand) {
  std::streambuf* oldCerr = std::cerr.rdbuf();
  std::ostringstream capturedErr;
  std::cerr.rdbuf(capturedErr.rdbuf());
  auto ret = CallRun(pagx::cli::RunFont, {"font", "xyz"});
  std::cerr.rdbuf(oldCerr);
  EXPECT_NE(ret, 0);
  EXPECT_NE(capturedErr.str().find("pagx font: unknown subcommand 'xyz'"), std::string::npos);
}

CLI_TEST(PAGXCliTest, FontEmbed_Retired_PrintsRedirectError) {
  const std::string expected =
      "pagx font: 'embed' subcommand has been removed, use 'pagx embed' instead";

  // Variant 1: with a positional argument
  {
    std::streambuf* oldCerr = std::cerr.rdbuf();
    std::ostringstream capturedErr;
    std::cerr.rdbuf(capturedErr.rdbuf());
    auto ret = CallRun(pagx::cli::RunFont, {"font", "embed", "some.pagx"});
    std::cerr.rdbuf(oldCerr);
    EXPECT_EQ(ret, 1);
    EXPECT_NE(capturedErr.str().find(expected), std::string::npos);
  }

  // Variant 2: no extra arguments
  {
    std::streambuf* oldCerr = std::cerr.rdbuf();
    std::ostringstream capturedErr;
    std::cerr.rdbuf(capturedErr.rdbuf());
    auto ret = CallRun(pagx::cli::RunFont, {"font", "embed"});
    std::cerr.rdbuf(oldCerr);
    EXPECT_EQ(ret, 1);
    EXPECT_NE(capturedErr.str().find(expected), std::string::npos);
  }
}

//==============================================================================
// Lint tests
//==============================================================================

CLI_TEST(PAGXCliTest, Verify_C6_HighRepeaterCopies) {
  auto inputPath = TestResourcePath("verify_c6_high_repeater.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);  // warning returns non-zero
  EXPECT_TRUE(output.find("Repeater produces") != std::string::npos);
  EXPECT_TRUE(output.find("total copies") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_C6_NestedRepeaterProduct) {
  auto inputPath = TestResourcePath("verify_c6_nested_repeater.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);  // warning returns non-zero
  EXPECT_TRUE(output.find("Repeater produces") != std::string::npos);
  EXPECT_TRUE(output.find("total copies") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_C7_HighBlurRadius) {
  auto inputPath = TestResourcePath("verify_c7_high_blur.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("BlurFilter radius too large") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_C8_StrokeAlignmentInRepeater) {
  auto inputPath = TestResourcePath("verify_c8_stroke_align.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("inside Repeater forces CPU rendering") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_C9_DashedStrokeInRepeater) {
  auto inputPath = TestResourcePath("verify_c9_dashed_stroke.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("dashed Stroke inside Repeater") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_C10_ComplexPath) {
  auto inputPath = TestResourcePath("verify_c10_complex_path.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("verbs (> 1024)") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_C11_LowOpacityHighCost) {
  auto inputPath = TestResourcePath("verify_c11_low_opacity.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("opacity") != std::string::npos);
  EXPECT_TRUE(output.find("high-cost children") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_C11_LowOpacityHighCostGlassStyle) {
  auto inputPath = TestResourcePath("verify_c11_low_opacity_glass.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("opacity") != std::string::npos);
  EXPECT_TRUE(output.find("high-cost children") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_C13_SimpleRectangleMask) {
  // The mask is 100x50 while the layer frame is 150x75, so replacing it with clipToBounds would
  // change the rendered area and no such advice may be emitted.
  auto inputPath = TestResourcePath("verify_c13_simple_rect_mask.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  EXPECT_NE(ret, 0);
  EXPECT_FALSE(oss.str().empty());
  EXPECT_EQ(oss.str().find("rectangular alpha mask can use clipToBounds"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_RectMaskMatchingFrameSuggestsClipToBounds) {
  auto inputPath = TestResourcePath("verify_rect_mask_matching_frame.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("rectangular alpha mask can use clipToBounds") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_MaskWithAuthoredOffsetDoesNotSuggestBoundsClip) {
  auto inputPath = TempDir() + "/mask_authored_offset.pagx";
  {
    std::ofstream file(inputPath);
    file << "<pagx width=\"200\" height=\"100\">"
            "<Layer id=\"m\" visible=\"false\"><Rectangle position=\"100,50\" size=\"200,100\"/>"
            "<Fill color=\"#FFFFFF\"/></Layer>"
            "<Layer left=\"0\" top=\"0\" x=\"20\" width=\"200\" height=\"100\" mask=\"@m\">"
            "<Rectangle position=\"100,50\" size=\"200,100\"/><Fill color=\"#FF0000\"/>"
            "</Layer></pagx>";
  }
  std::ostringstream output;
  auto* old = std::cerr.rdbuf(output.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  EXPECT_NE(ret, 0);
  EXPECT_FALSE(output.str().empty());
  EXPECT_EQ(output.str().find("rectangular alpha mask can use clipToBounds"), std::string::npos);
  EXPECT_EQ(output.str().find("mask covers entire canvas"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_RectMaskInDifferentAncestorSpaceDoesNotSuggestClip) {
  auto inputPath = TempDir() + "/mask_different_ancestor_space.pagx";
  {
    std::ofstream file(inputPath);
    file << "<pagx width=\"240\" height=\"100\">"
            "<Layer id=\"m\" visible=\"false\"><Rectangle position=\"50,50\" size=\"100,100\"/>"
            "<Fill color=\"#FFFFFF\"/></Layer>"
            "<Layer x=\"120\"><Layer id=\"owner\" width=\"100\" height=\"100\" mask=\"@m\">"
            "<Rectangle position=\"50,50\" size=\"100,100\"/><Fill color=\"#FF0000\"/>"
            "</Layer></Layer></pagx>";
  }
  const std::vector<std::vector<std::string>> commands = {
      {"verify", "--skip-render", "--skip-layout", inputPath},
      {"verify", "--skip-render", "--skip-layout", "--id", "owner", inputPath}};
  for (const auto& command : commands) {
    std::ostringstream output;
    auto* old = std::cerr.rdbuf(output.rdbuf());
    CallRun(pagx::cli::RunVerify, command);
    std::cerr.rdbuf(old);
    EXPECT_EQ(output.str().find("rectangular alpha mask can use clipToBounds"), std::string::npos);
    EXPECT_EQ(output.str().find("mask covers entire canvas"), std::string::npos);
  }
  std::vector<std::string> renderArgs = {"render", inputPath};
  std::vector<char*> argv = {renderArgs[0].data(), renderArgs[1].data()};
  auto bitmap = pagx::cli::RenderToBitmap(static_cast<int>(argv.size()), argv.data());
  ASSERT_FALSE(bitmap.isEmpty());
  EXPECT_FLOAT_EQ(bitmap.getColor(150, 50).alpha, 0);
}

CLI_TEST(PAGXCliTest, Verify_RectMaskInSharedTransformedSpaceSuggestsClip) {
  auto inputPath = TempDir() + "/mask_shared_transformed_space.pagx";
  {
    std::ofstream file(inputPath);
    file << "<pagx width=\"240\" height=\"100\"><Layer x=\"120\">"
            "<Layer id=\"m\" visible=\"false\"><Rectangle position=\"50,50\" size=\"100,100\"/>"
            "<Fill color=\"#FFFFFF\"/></Layer>"
            "<Layer width=\"100\" height=\"100\" mask=\"@m\">"
            "<Rectangle position=\"50,50\" size=\"100,100\"/><Fill color=\"#FF0000\"/>"
            "</Layer></Layer></pagx>";
  }
  std::ostringstream output;
  auto* old = std::cerr.rdbuf(output.rdbuf());
  CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  EXPECT_NE(output.str().find("rectangular alpha mask can use clipToBounds"), std::string::npos);
  std::vector<std::string> renderArgs = {"render", inputPath};
  std::vector<char*> argv = {renderArgs[0].data(), renderArgs[1].data()};
  auto bitmap = pagx::cli::RenderToBitmap(static_cast<int>(argv.size()), argv.data());
  ASSERT_FALSE(bitmap.isEmpty());
  EXPECT_FLOAT_EQ(bitmap.getColor(150, 50).alpha, 1);
}

CLI_TEST(PAGXCliTest, Verify_FullCanvasMaskInTransformedSpaceIsNotRedundant) {
  auto inputPath = TempDir() + "/mask_transformed_canvas_space.pagx";
  {
    std::ofstream file(inputPath);
    file << "<pagx width=\"240\" height=\"100\"><Layer x=\"120\">"
            "<Layer id=\"m\" visible=\"false\"><Rectangle position=\"120,50\" size=\"240,100\"/>"
            "<Fill color=\"#FFFFFF\"/></Layer>"
            "<Layer width=\"100\" height=\"100\" mask=\"@m\">"
            "<Rectangle position=\"50,50\" size=\"100,100\"/><Fill color=\"#FF0000\"/>"
            "</Layer></Layer></pagx>";
  }
  std::ostringstream output;
  auto* old = std::cerr.rdbuf(output.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  // A fully clean run returns 0 with no diagnostics.
  EXPECT_EQ(ret, 0);
  EXPECT_EQ(output.str().find("mask covers entire canvas"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_ValidFile) {
  auto inputPath = TestResourcePath("verify_simple.pagx");
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Verify_MissingFile) {
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "nonexistent_file.pagx"});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Verify_JsonOutput) {
  auto inputPath = TestResourcePath("verify_simple.pagx");
  std::streambuf* old = std::cout.rdbuf();
  std::ostringstream oss;
  std::cout.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify,
                     {"verify", "--json", "--skip-render", "--skip-layout", inputPath});
  std::cout.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("\"ok\": true") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_Help) {
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--help"});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Verify_UnknownOption) {
  auto inputPath = TestResourcePath("verify_simple.pagx");
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--unknown", inputPath});
  EXPECT_NE(ret, 0);
}

// Extractable Composition detection: consecutive pair with subtree should warn,
// leaf Layers and containers with TextBox should not.
CLI_TEST(PAGXCliTest, Verify_ExtractableComposition) {
  auto inputPath = TestResourcePath("verify_extractable_composition.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  // Should detect exactly 2 warnings: case 1 (consecutive pair) + case 2 (subtree repeat)
  size_t pos = 0;
  int count = 0;
  while ((pos = output.find("structurally identical Layers", pos)) != std::string::npos) {
    count++;
    pos += 28;
  }
  EXPECT_EQ(count, 3);  // case 1 (pair) + case 2 (subtree) + case 3b (triple sequence)
}

CLI_TEST(PAGXCliTest, Verify_MissingInput) {
  auto ret = CallRun(pagx::cli::RunVerify, {"verify"});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Verify_EmptyNodes) {
  auto inputPath = TestResourcePath("verify_empty_nodes.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  // Pure empty Layer and empty Group should be detected.
  EXPECT_NE(output.find("empty Layer with no content"), std::string::npos);
  EXPECT_NE(output.find("empty Group with no elements"), std::string::npos);
  // Empty nodes with explicit size, size-dependent constraints, or in parent layout should
  // NOT be detected. Verify that only 2 diagnostics are reported (emptyLayer + empty Group).
  int count = 0;
  std::string marker = "empty ";
  size_t pos = 0;
  while ((pos = output.find(marker, pos)) != std::string::npos) {
    count++;
    pos += marker.size();
  }
  EXPECT_EQ(count, 2);
}

// NOTE: The Verify_FullCanvasClipMask test is now exercisable because the verify command
// uses a different detection path (DetectFullCanvasClipMask on the document model).

CLI_TEST(PAGXCliTest, Verify_UnreferencedResources) {
  auto inputPath = TestResourcePath("verify_unref_resources.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("unreferenced resource") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_DuplicatePathData) {
  auto inputPath = TestResourcePath("verify_duplicate_pathdata.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("duplicate PathData") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_DuplicateGradient) {
  auto inputPath = TestResourcePath("verify_duplicate_gradient.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("duplicate") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_MergeableGroups) {
  auto inputPath = TestResourcePath("verify_mergeable_groups.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("consecutive Groups share identical painters") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_UnwrappableGroup) {
  auto inputPath = TestResourcePath("verify_unwrappable_group.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("redundant first-child Group") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_PathToPrimitive) {
  auto inputPath = TestResourcePath("verify_path_to_primitive.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("Path draws an") != std::string::npos);
}

// Heart (M C C C C Z) and diamond (M L L L Z) shapes should NOT be reported as replaceable.
// The ellipse detection validates cardinal positions and kappa-ratio control points,
// correctly rejecting non-elliptical curves like the heart shape.
CLI_TEST(PAGXCliTest, Verify_PathNonPrimitive) {
  auto inputPath = TestResourcePath("verify_path_non_primitive.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  // Diamond (M L L L Z) should NOT be reported as a rectangle (edges not axis-aligned).
  EXPECT_TRUE(output.find("Path draws an axis-aligned rectangle") == std::string::npos);
}

// Verify_LocalizableCoordinates: The old lint had a "localizable coordinates" check for Layer x/y
// attributes, but the new verify command does not include this check. The test resource triggers
// no diagnostics in verify. Adjusted to verify clean exit.
CLI_TEST(PAGXCliTest, Verify_LocalizableCoordinates) {
  auto inputPath = TestResourcePath("verify_localizable_coords.pagx");
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Verify_ExtractableCompositions) {
  auto inputPath = TestResourcePath("verify_extractable_compositions.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);  // warning returns non-zero
  EXPECT_TRUE(output.find("structurally identical Layers") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_DowngradeableLayer) {
  auto inputPath = TestResourcePath("verify_downgradeable_layer.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);  // warning returns non-zero
  EXPECT_TRUE(output.find("child Layer(s) use no Layer-exclusive features") != std::string::npos);
}

// The same shape with a GlassStyle on the parent: following the advice would move the children's
// geometry into the parent and change what the style masks with, so the advice must be withheld.
CLI_TEST(PAGXCliTest, Verify_DowngradeableLayerWithGlass) {
  auto inputPath = TestResourcePath("verify_downgradeable_layer_glass.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  // Another diagnostic may raise the exit code, so only the absence of this one is asserted, and
  // the fixture must still report something or the absence would prove nothing.
  EXPECT_FALSE(output.empty());
  EXPECT_EQ(output.find("child Layer(s) use no Layer-exclusive features"), std::string::npos);
}

// Two identical Glass Layers with subtrees: extracting either into a Composition would leave it
// without geometry of its own, so both the window and the subtree rules must skip them. Only
// identical copies reach either rule, so both document copies carry the GlassStyle.
CLI_TEST(PAGXCliTest, Verify_StructurallyIdenticalGlassLayers) {
  const std::string body =
      "<Layer width=\"100\" height=\"100\"><Layer width=\"100%\" height=\"100%\">"
      "<Layer left=\"5\" top=\"5\" width=\"90\" height=\"90\"><Rectangle width=\"100%\" "
      "height=\"100%\"/><Fill color=\"#FF0000\"/></Layer></Layer>";
  const std::string files[] = {"structurally_identical_glass.pagx",
                               "structurally_identical_plain.pagx"};
  std::string output[2];
  for (int i = 0; i < 2; i++) {
    auto inputPath = TempDir() + "/" + files[i];
    {
      std::ofstream file(inputPath);
      file << "<pagx width=\"200\" height=\"200\">";
      for (int copy = 0; copy < 2; copy++) {
        file << body;
        if (i == 0) {
          file << "<GlassStyle/>";
        }
        file << "</Layer>";
      }
      file << "</pagx>";
    }
    std::ostringstream oss;
    auto* old = std::cerr.rdbuf(oss.rdbuf());
    CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
    std::cerr.rdbuf(old);
    output[i] = oss.str();
  }
  EXPECT_TRUE(output[1].find("structurally identical Layers") != std::string::npos)
      << "the plain fixture must trigger the advice, otherwise the absence proves nothing";
  EXPECT_EQ(output[0].find("structurally identical Layers"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_MergeableAdjacentLayers) {
  auto inputPath = TestResourcePath("verify_mergeable_adjacent_layers.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("adjacent Layer(s) can be merged into one") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_UnknownAttribute) {
  auto inputPath = TestResourcePath("verify_unknown_attribute.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("attribute 'rotation' is not allowed") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_WarningKeepsSourceLine) {
  auto inputPath = TempDir() + "/VerifyWarningSourceLine.pagx";
  std::ofstream inputFile(inputPath);
  ASSERT_TRUE(inputFile.is_open());
  inputFile << R"PAGX(<pagx width="100" height="100">
  <Layer width="100" height="100">
    <TextureFilter id="texture" sizeY="150"/>
  </Layer>
</pagx>
)PAGX";
  inputFile.close();

  StreamCapture capturedOut(std::cout);
  StreamCapture capturedErr(std::cerr);
  auto ret = CallRun(pagx::cli::RunVerify,
                     {"verify", "--json", "--skip-render", "--skip-layout", inputPath});
  auto stdoutText = capturedOut.str();
  auto stderrText = capturedErr.str();

  EXPECT_NE(ret, 0) << stderrText;
  EXPECT_NE(stderrText.find("pagx verify: warning: line 3:"), std::string::npos) << stderrText;
  EXPECT_EQ(stderrText.find("warning: warning:"), std::string::npos) << stderrText;
  EXPECT_NE(stdoutText.find("\"lines\": [3]"), std::string::npos) << stdoutText;
  EXPECT_NE(stdoutText.find("warning: TextureFilter sizeY was clamped"), std::string::npos)
      << stdoutText;
}

CLI_TEST(PAGXCliTest, Verify_IncludeInLayoutWithoutFlexLayout) {
  auto inputPath = TestResourcePath("verify_include_in_layout_no_parent.pagx");
  auto doc = pagx::PAGXImporter::FromFile(inputPath);
  ASSERT_NE(doc, nullptr);
  doc->applyLayout();
  auto* parent = doc->findNode<pagx::Layer>("noLayout");
  ASSERT_NE(parent, nullptr);
  EXPECT_FLOAT_EQ(parent->layoutBounds().width, 0);
  EXPECT_FLOAT_EQ(parent->layoutBounds().height, 0);
  for (const auto* id : {"", "excluded"}) {
    SCOPED_TRACE(id);
    std::vector<std::string> args = {"verify", "--skip-render", "--skip-layout", inputPath};
    if (std::string(id).size() > 0) args.insert(args.end(), {"--id", id});
    std::ostringstream output;
    auto* previous = std::cerr.rdbuf(output.rdbuf());
    auto status = CallRun(pagx::cli::RunVerify, args);
    std::cerr.rdbuf(previous);
    EXPECT_EQ(status, 0) << output.str();
  }
}

CLI_TEST(PAGXCliTest, Verify_IncludeInLayoutAtRoot) {
  auto inputPath = TempDir() + "/verify_root_include_in_layout.pagx";
  std::ofstream(inputPath) << R"(<pagx width="100" height="100">
    <Layer includeInLayout="false">
      <Rectangle size="50,50"/><Fill color="#FF0000"/>
    </Layer>
  </pagx>)";
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("includeInLayout=\"false\" has no effect") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_SiblingMaskIsExcludedFromIneffectiveLayoutWarning) {
  auto path = TempDir() + "/verify_sibling_mask.pagx";
  std::ofstream(path) << R"(<pagx width="100" height="100">
    <Layer id="wrapper">
      <Layer id="mask" visible="false" includeInLayout="false">
        <Ellipse position="30,30" size="40,40"/><Fill color="#FFFFFF"/>
      </Layer>
      <Layer id="owner" mask="@mask" maskType="alpha">
        <Rectangle position="50,50" size="100,100"/><Fill color="#FF0000"/>
      </Layer>
    </Layer>
  </pagx>)";
  for (const auto* id : {"", "mask", "wrapper"}) {
    SCOPED_TRACE(id);
    std::vector<std::string> args = {"verify", "--skip-render", "--skip-layout", path};
    if (std::string(id).size() > 0) args.insert(args.end(), {"--id", id});
    std::ostringstream output;
    auto* previous = std::cerr.rdbuf(output.rdbuf());
    auto status = CallRun(pagx::cli::RunVerify, args);
    std::cerr.rdbuf(previous);
    EXPECT_EQ(status, 0) << output.str();
    EXPECT_EQ(output.str().find("includeInLayout=\"false\" has no effect"), std::string::npos);
  }
}

CLI_TEST(PAGXCliTest, Verify_FlexNoParentLayout) {
  auto inputPath = TestResourcePath("verify_flex_no_parent_layout.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("flex has no effect") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_FullCanvasClipMask) {
  auto inputPath = TestResourcePath("verify_full_canvas_clip.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("mask covers entire canvas") != std::string::npos);
}

//==============================================================================
// Export tests — PAGX to SVG
//==============================================================================

CLI_TEST(PAGXCliTest, Export_PagxToSvg_Basic) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempDir() + "/ExportSVG_Basic.svg";
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
  auto output = ReadTextFile(outputPath);
  EXPECT_NE(output.find("<svg"), std::string::npos);
  EXPECT_NE(output.find("</svg>"), std::string::npos);
  EXPECT_NE(output.find("xmlns=\"http://www.w3.org/2000/svg\""), std::string::npos);
}

CLI_TEST(PAGXCliTest, Export_PagxToSvg_Gradient) {
  auto inputPath = TestResourcePath("render_gradient.pagx");
  auto outputPath = TempDir() + "/ExportSVG_Gradient.svg";
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_TRUE(output.find("<svg") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Export_PagxToSvg_CustomIndent) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempDir() + "/ExportSVG_Indent4.svg";
  auto ret = CallRun(pagx::cli::RunExport,
                     {"export", "--svg-indent", "4", "--input", inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_TRUE(output.find("    <") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Export_PagxToSvg_NoXmlDeclaration) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempDir() + "/ExportSVG_NoXml.svg";
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--svg-no-xml-declaration", "--input",
                                            inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_TRUE(output.find("<?xml") == std::string::npos);
  EXPECT_EQ(output.find("<svg"), 0u);
}

CLI_TEST(PAGXCliTest, Export_PagxToSvg_ForceFormat) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempDir() + "/ExportSVG_ForceFormat.out";
  auto ret = CallRun(pagx::cli::RunExport,
                     {"export", "--format", "svg", "--input", inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_NE(output.find("<svg"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Export_PagxToSvg_MissingFile) {
  auto outputPath = TempDir() + "/ExportSVG_Missing.svg";
  auto ret = CallRun(pagx::cli::RunExport,
                     {"export", "--input", "nonexistent.pagx", "--output", outputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Export_PagxToSvg_InvalidFile) {
  auto inputPath = TestResourcePath("verify_not_xml.pagx");
  auto outputPath = TempDir() + "/ExportSVG_Invalid.svg";
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Export_UnknownOption) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--unknown", "--input", inputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Export_MissingInput) {
  auto ret = CallRun(pagx::cli::RunExport, {"export"});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Export_MissingFormat) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--input", inputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Export_UnsupportedFormat) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--format", "xyz", "--input", inputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Export_PagxToSvg_Text) {
  auto inputPath = TestResourcePath("render_text.pagx");
  auto outputPath = TempDir() + "/ExportSVG_Text.svg";
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_NE(output.find("<svg"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Export_PagxToSvg_Scale) {
  auto inputPath = TestResourcePath("render_scale.pagx");
  auto outputPath = TempDir() + "/ExportSVG_Scale.svg";
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_NE(output.find("<svg"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Export_PagxToSvg_ValidateSimple) {
  auto inputPath = TestResourcePath("verify_simple.pagx");
  auto outputPath = TempDir() + "/ExportSVG_ValidateSimple.svg";
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_NE(output.find("<svg"), std::string::npos);
  EXPECT_NE(output.find("</svg>"), std::string::npos);
}

//==============================================================================
// Import tests — SVG to PAGX
//==============================================================================

CLI_TEST(PAGXCliTest, Import_SvgToPagx_Basic) {
  auto svgPath = ExportToSVG("render_basic.pagx", "ImportSVG_Basic.svg");
  auto outputPath = TempDir() + "/ImportSVG_Basic.pagx";
  auto ret = CallRun(pagx::cli::RunImport, {"import", "--input", svgPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
  auto output = ReadTextFile(outputPath);
  EXPECT_NE(output.find("<pagx"), std::string::npos);
  EXPECT_NE(output.find("</pagx>"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Import_SvgToPagx_Gradient) {
  auto svgPath = ExportToSVG("render_gradient.pagx", "ImportSVG_Gradient.svg");
  auto outputPath = TempDir() + "/ImportSVG_Gradient.pagx";
  auto ret = CallRun(pagx::cli::RunImport, {"import", "--input", svgPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_NE(output.find("<pagx"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Import_SvgToPagx_Text) {
  auto svgPath = ExportToSVG("render_text.pagx", "ImportSVG_Text.svg");
  auto outputPath = TempDir() + "/ImportSVG_Text.pagx";
  auto ret = CallRun(pagx::cli::RunImport, {"import", "--input", svgPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_NE(output.find("<pagx"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Import_SvgToPagx_RoundTrip) {
  auto svgPath = ExportToSVG("verify_simple.pagx", "ImportSVG_RoundTrip.svg");
  auto outputPath = TempDir() + "/ImportSVG_RoundTrip.pagx";
  auto ret = CallRun(pagx::cli::RunImport, {"import", "--input", svgPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Import_SvgToPagx_Scale) {
  auto svgPath = ExportToSVG("render_scale.pagx", "ImportSVG_Scale.svg");
  auto outputPath = TempDir() + "/ImportSVG_Scale.pagx";
  auto ret = CallRun(pagx::cli::RunImport, {"import", "--input", svgPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_NE(output.find("<pagx"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Import_ForceFormat) {
  auto svgPath = ExportToSVG("render_basic.pagx", "ImportSVG_ForceFormat.xml", {"--format", "svg"});
  auto outputPath = TempDir() + "/ImportSVG_ForceFormat.pagx";
  auto ret = CallRun(pagx::cli::RunImport,
                     {"import", "--format", "svg", "--input", svgPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_NE(output.find("<pagx"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Import_DefaultOutput) {
  auto svgPath = ExportToSVG("render_basic.pagx", "ImportSVG_Default.svg");
  auto ret = CallRun(pagx::cli::RunImport, {"import", "--input", svgPath});
  EXPECT_EQ(ret, 0);
  auto defaultOutput = TempDir() + "/ImportSVG_Default.pagx";
  EXPECT_TRUE(std::filesystem::exists(defaultOutput));
}

CLI_TEST(PAGXCliTest, Import_MissingFile) {
  auto outputPath = TempDir() + "/ImportSVG_Missing.pagx";
  auto ret = CallRun(pagx::cli::RunImport,
                     {"import", "--input", "nonexistent.svg", "--output", outputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Import_InvalidSvg) {
  auto inputPath = TestResourcePath("verify_not_xml.pagx");
  auto outputPath = TempDir() + "/ImportSVG_Invalid.pagx";
  auto ret = CallRun(pagx::cli::RunImport,
                     {"import", "--format", "svg", "--input", inputPath, "--output", outputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Import_UnknownOption) {
  auto ret = CallRun(pagx::cli::RunImport, {"import", "--unknown", "--input", "test.svg"});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Import_MissingInput) {
  auto ret = CallRun(pagx::cli::RunImport, {"import"});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Import_UnsupportedFormat) {
  auto ret = CallRun(pagx::cli::RunImport, {"import", "--format", "xyz", "--input", "test.xyz"});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Import_UnknownFormatInference) {
  auto ret = CallRun(pagx::cli::RunImport, {"import", "--input", "test.unknown"});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Import_Help) {
  auto ret = CallRun(pagx::cli::RunImport, {"import", "--help"});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Import_HelpShort) {
  auto ret = CallRun(pagx::cli::RunImport, {"import", "-h"});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Import_SvgOptions) {
  auto svgPath = ExportToSVG("render_basic.pagx", "ImportSVG_Options.svg");
  auto outputPath = TempDir() + "/ImportSVG_Options.pagx";
  auto ret = CallRun(pagx::cli::RunImport,
                     {"import", "--svg-no-expand-use", "--svg-flatten-transforms",
                      "--svg-preserve-unknown", "--input", svgPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_NE(output.find("<pagx"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Import_MissingPositionalFile) {
  auto ret = CallRun(pagx::cli::RunImport, {"import", "somefile.svg"});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Import_PositionalAndDirectoryOutput) {
  auto svgPath = ExportToSVG("render_basic.pagx", "positional.svg");
  auto dir = TempDir() + "/import-directory";
  EXPECT_EQ(CallRun(pagx::cli::RunImport,
                    {"import", svgPath, "--output-dir", dir, "--output-name", "renamed"}),
            0);
  EXPECT_TRUE(std::filesystem::is_regular_file(dir + "/renamed.pagx"));
  EXPECT_NE(CallRun(pagx::cli::RunImport, {"import", svgPath, "--input", svgPath}), 0);
  EXPECT_NE(CallRun(pagx::cli::RunImport,
                    {"import", svgPath, "-o", dir + "/a.pagx", "--output-dir", dir}),
            0);
  EXPECT_NE(CallRun(pagx::cli::RunImport,
                    {"import", svgPath, "--output-dir", dir, "--output-name", "../outside"}),
            0);
  EXPECT_NE(CallRun(pagx::cli::RunImport, {"import", svgPath, "--html-no-snapshot"}), 0);
}

CLI_TEST(PAGXCliTest, Import_SubsetResolvesNestedSvg) {
  auto input = TempDir() + "/subset.html";
  std::ofstream(input) << "<html><body style=\"width:20px;height:20px\"><svg width=\"20\" "
                          "height=\"20\"><rect width=\"20\" height=\"20\" fill=\"red\"/>"
                          "</svg></body></html>";
  auto output = TempDir() + "/subset.pagx";
  EXPECT_EQ(CallRun(pagx::cli::RunImport, {"import", input, "--html-no-snapshot", "-o", output}),
            0);
  auto xml = ReadTextFile(output);
  EXPECT_NE(xml.find("<Rectangle"), std::string::npos);
  EXPECT_EQ(xml.find("import="), std::string::npos);
}

//==============================================================================
// Import — ImportString / ImportFile library entry points and RunImport options
//==============================================================================

// ImportString infers `svg` from the root element tag and produces a document.
CLI_TEST(PAGXCliTest, ImportString_SvgInferredFromContent) {
  auto result = pagx::cli::ImportString(
      "<svg width=\"10\" height=\"10\"><rect width=\"10\" height=\"10\" fill=\"#F00\"/></svg>", "",
      {});
  EXPECT_TRUE(result.error.empty());
  ASSERT_NE(result.document, nullptr);
}

// ImportString infers `html` from an <html>/<body> root and produces a document.
CLI_TEST(PAGXCliTest, ImportString_HtmlInferredFromContent) {
  auto result = pagx::cli::ImportString(
      "<html><body style=\"width:20px;height:20px\"><div "
      "style=\"width:20px;height:20px;background:#00F\"></div></body></html>",
      "", {});
  EXPECT_TRUE(result.error.empty());
  ASSERT_NE(result.document, nullptr);
}

// A forced format overrides the content-tag inference.
CLI_TEST(PAGXCliTest, ImportString_ForcedFormat) {
  auto result = pagx::cli::ImportString(
      "<svg width=\"10\" height=\"10\"><circle cx=\"5\" cy=\"5\" r=\"4\"/></svg>", "svg", {});
  EXPECT_TRUE(result.error.empty());
  ASSERT_NE(result.document, nullptr);
}

// An unrecognised format yields an error and no document.
CLI_TEST(PAGXCliTest, ImportString_UnsupportedFormat) {
  auto result = pagx::cli::ImportString("<foo/>", "", {});
  EXPECT_FALSE(result.error.empty());
  EXPECT_EQ(result.document, nullptr);
}

// Content with no element tag falls back to an empty inferred format → unsupported.
CLI_TEST(PAGXCliTest, ImportString_NoTagUnsupported) {
  auto result = pagx::cli::ImportString("just some text", "", {});
  EXPECT_FALSE(result.error.empty());
}

// Malformed SVG content fails to parse and reports an error.
CLI_TEST(PAGXCliTest, ImportString_FailedParse) {
  auto result = pagx::cli::ImportString("<svg", "svg", {});
  EXPECT_FALSE(result.error.empty());
  EXPECT_EQ(result.document, nullptr);
}

// ImportFile with an explicit SVG file resolves and produces a document (exercises the file path
// and the extension-based format inference).
CLI_TEST(PAGXCliTest, ImportFile_SvgExtensionInferred) {
  auto svgPath = ExportToSVG("render_basic.pagx", "ImportFileSvg_Basic.svg");
  auto result = pagx::cli::ImportFile(svgPath, "", {});
  EXPECT_TRUE(result.error.empty());
  ASSERT_NE(result.document, nullptr);
}

// `htm` / `xhtml` extensions normalise to `html`. With the snapshot pre-pass disabled the file is
// imported directly, so a flat inline-styled document round-trips without invoking Node.
CLI_TEST(PAGXCliTest, ImportFile_HtmExtensionNormalizedNoSnapshot) {
  auto htmPath = TempDir() + "/ImportFile_Alias.htm";
  {
    std::ofstream out(htmPath);
    out << "<html><body style=\"width:20px;height:20px\"><div "
           "style=\"width:20px;height:20px;background:#0F0\"></div></body></html>";
  }
  auto result = pagx::cli::ImportFile(htmPath, "", {}, NAN, NAN, pagx::cli::HTMLSource::Subset);
  EXPECT_TRUE(result.error.empty());
  ASSERT_NE(result.document, nullptr);
}

// An explicitly configured snapshot driver must resolve to a regular file. Do not silently pass a
// missing path to Node or fall back to an unrelated script discovered elsewhere.
CLI_TEST(PAGXCliTest, ImportFile_InvalidSnapshotBinRejected) {
  auto htmlPath = TempDir() + "/ImportFile_InvalidSnapshotBin.html";
  {
    std::ofstream out(htmlPath);
    out << "<html><body style=\"width:20px;height:20px\"></body></html>";
  }
  const char* previousBin = std::getenv("PAGX_HTML_SNAPSHOT_BIN");
  std::string savedBin = previousBin ? previousBin : "";
  SetTestEnv("PAGX_HTML_SNAPSHOT_BIN", "/definitely/not/a/snapshot-driver.js");
  auto result = pagx::cli::ImportFile(htmlPath, "", {});
  if (previousBin) {
    SetTestEnv("PAGX_HTML_SNAPSHOT_BIN", savedBin.c_str());
  } else {
    UnsetTestEnv("PAGX_HTML_SNAPSHOT_BIN");
  }
  EXPECT_NE(result.error.find("html-snapshot script not found"), std::string::npos);
  EXPECT_EQ(result.document, nullptr);
}

// A URL input while the snapshot pre-pass is disabled is rejected: the importers cannot fetch
// http(s) themselves.
CLI_TEST(PAGXCliTest, ImportFile_UrlWithoutSnapshotRejected) {
  auto result = pagx::cli::ImportFile("https://example.com/demo", "", {}, NAN, NAN,
                                      pagx::cli::HTMLSource::Subset);
  EXPECT_FALSE(result.error.empty());
  EXPECT_EQ(result.document, nullptr);
}

// RunImport with a URL input but no --output is rejected during option parsing.
CLI_TEST(PAGXCliTest, Import_UrlRequiresOutput) {
  auto ret = CallRun(pagx::cli::RunImport, {"import", "--input", "https://example.com/demo"});
  EXPECT_NE(ret, 0);
}

// RunImport with --no-resolve keeps the SVG import path but skips directive resolution; the output
// PAGX is still written.
CLI_TEST(PAGXCliTest, Import_NoResolve) {
  auto svgPath = ExportToSVG("render_basic.pagx", "ImportNoResolve.svg");
  auto outputPath = TempDir() + "/ImportNoResolve.pagx";
  auto ret = CallRun(pagx::cli::RunImport,
                     {"import", "--input", svgPath, "--output", outputPath, "--no-resolve"});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
}

// RunImport with --verbose prints warnings (if any) and still succeeds.
CLI_TEST(PAGXCliTest, Import_Verbose) {
  auto svgPath = ExportToSVG("render_basic.pagx", "ImportVerbose.svg");
  auto outputPath = TempDir() + "/ImportVerbose.pagx";
  auto ret = CallRun(pagx::cli::RunImport,
                     {"import", "--input", svgPath, "--output", outputPath, "--verbose"});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
}

CLI_TEST(PAGXCliTest, Import_VerboseDoesNotDuplicateWarningPrefix) {
  auto svgPath = TempDir() + "/ImportVerboseWarning.svg";
  std::ofstream svgFile(svgPath);
  ASSERT_TRUE(svgFile.is_open());
  svgFile << R"SVG(
<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
  <defs>
    <filter id="texture">
      <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                    seed="-1" data-pagx-seed="-1" result="noise"/>
      <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                         xChannelSelector="R" yChannelSelector="G"/>
    </filter>
  </defs>
  <rect x="20" y="20" width="60" height="60" filter="url(#texture)"/>
</svg>
)SVG";
  svgFile.close();

  auto outputPath = TempDir() + "/ImportVerboseWarning.pagx";
  StreamCapture capturedErr(std::cerr);
  auto ret = CallRun(pagx::cli::RunImport,
                     {"import", "--input", svgPath, "--output", outputPath, "--verbose"});
  auto stderrText = capturedErr.str();
  EXPECT_EQ(ret, 0) << stderrText;
  EXPECT_NE(stderrText.find("pagx import: warning: line "), std::string::npos) << stderrText;
  EXPECT_EQ(stderrText.find("warning: warning:"), std::string::npos) << stderrText;
}

CLI_TEST(PAGXCliTest, LoadDocumentUsesCanonicalDiagnosticSeverity) {
  auto inputPath = TempDir() + "/CliUnprefixedDiagnostic.pagx";
  std::ofstream inputFile(inputPath);
  ASSERT_TRUE(inputFile.is_open());
  inputFile << R"PAGX(<pagx width="100" height="100">
  <Layer visible="maybe"/>
</pagx>
)PAGX";
  inputFile.close();

  StreamCapture capturedErr(std::cerr);
  auto doc = pagx::cli::LoadDocument(inputPath, "pagx verify");
  auto stderrText = capturedErr.str();
  ASSERT_NE(doc, nullptr);
  EXPECT_NE(
      stderrText.find("pagx verify: error: line 2: Invalid value 'maybe' for 'visible' attribute."),
      std::string::npos)
      << stderrText;
  EXPECT_EQ(stderrText.find("warning:"), std::string::npos) << stderrText;
}

CLI_TEST(PAGXCliTest, ExportHtmlUsesCanonicalWarningPrefix) {
  auto inputPath = TempDir() + "/CliTextureWarning.pagx";
  std::ofstream inputFile(inputPath);
  ASSERT_TRUE(inputFile.is_open());
  inputFile << R"PAGX(<pagx width="100" height="100">
  <Layer width="100" height="100">
    <Rectangle position="50,50" size="80,80"/>
    <Fill color="#3366CC"/>
    <TextureFilter sizeX="8" sizeY="8" radius="4"/>
  </Layer>
</pagx>
)PAGX";
  inputFile.close();

  auto outputPath = TempDir() + "/CliTextureWarning.html";
  std::filesystem::remove(outputPath);
  StreamCapture capturedErr(std::cerr);
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  auto stderrText = capturedErr.str();
  EXPECT_EQ(ret, 0) << stderrText;
  EXPECT_NE(stderrText.find("pagx export: warning: TextureFilter"), std::string::npos)
      << stderrText;
  EXPECT_EQ(stderrText.find("HTMLExporter:"), std::string::npos) << stderrText;
  EXPECT_EQ(stderrText.find("warning: warning:"), std::string::npos) << stderrText;
}

// RunImport with --images external (the default, spelled explicitly) succeeds.
CLI_TEST(PAGXCliTest, Import_ImagesExternal) {
  auto svgPath = ExportToSVG("render_basic.pagx", "ImportImagesExternal.svg");
  auto outputPath = TempDir() + "/ImportImagesExternal.pagx";
  auto ret = CallRun(pagx::cli::RunImport, {"import", "--input", svgPath, "--output", outputPath,
                                            "--images", "external"});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
}

// RunImport with --images embed inlines images (none here, but exercises the option + storage pass).
CLI_TEST(PAGXCliTest, Import_ImagesEmbed) {
  auto svgPath = ExportToSVG("render_basic.pagx", "ImportImagesEmbed.svg");
  auto outputPath = TempDir() + "/ImportImagesEmbed.pagx";
  auto ret = CallRun(pagx::cli::RunImport,
                     {"import", "--input", svgPath, "--output", outputPath, "--images", "embed"});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
}

CLI_TEST(PAGXCliTest, ImportRejectsIncompleteAndNonFiniteNumbers) {
  for (const std::string value : {"0.25px", "nan", "inf", "1e309", "1e-400", " ", "0"}) {
    EXPECT_EQ(CallRun(pagx::cli::RunImport,
                      {"import", "sample.html", "--render", "--render-scale", value}),
              2)
        << value;
  }
}

CLI_TEST(PAGXCliTest, Import_HTMLFontReplacementUsesExactFace) {
  auto input = TempDir() + "/font-replacement.html";
  auto output = TempDir() + "/font-replacement.pagx";
  std::ofstream(input) << "<html><body style='width:100px;height:50px'>"
                          "<span style='font-family:Source;font-size:20px;font-weight:600'>A</span>"
                          "</body></html>";
  ASSERT_EQ(CallRun(pagx::cli::RunImport,
                    {"import", "--input", input, "--output", output, "--html-no-snapshot",
                     "--font-replacement", "Source", "600", "normal", "Target", "Bold"}),
            0);
  auto xml = ReadTextFile(output);
  EXPECT_NE(xml.find("fontFamily=\"Target\""), std::string::npos);
  EXPECT_NE(xml.find("fontStyle=\"Bold\""), std::string::npos);
  EXPECT_EQ(xml.find("font-request"), std::string::npos);
  EXPECT_NE(CallRun(pagx::cli::RunImport,
                    {"import", "--input", input, "--output", output, "--html-no-snapshot",
                     "--font-replacement", "Source", "NaN", "normal", "Target", "Bold"}),
            0);
  EXPECT_EQ(CallRun(pagx::cli::RunImport,
                    {"import", "--input", input, "--output", output, "--html-no-snapshot",
                     "--font-replacement", "Source", "600", "normal", "Target", "Bold",
                     "--font-replacement", "source", "600", "normal", "Other", "Medium"}),
            2);
}

// A CSS font stack can start with a hyphenated family (-apple-system), which the positional value
// rule reads as an option; binding it with '=' keeps the stack verbatim.
CLI_TEST(PAGXCliTest, Import_HTMLFontReplacementAcceptsHyphenatedStack) {
  auto input = TempDir() + "/font-replacement-stack.html";
  auto output = TempDir() + "/font-replacement-stack.pagx";
  std::ofstream(input) << "<html><body style='width:100px;height:50px'>"
                          "<span style=\"font-family:-apple-system, LongCang;font-size:20px;"
                          "font-weight:600\">A</span>"
                          "</body></html>";
  ASSERT_EQ(
      CallRun(pagx::cli::RunImport,
              {"import", "--input", input, "--output", output, "--html-no-snapshot",
               "--font-replacement=-apple-system, LongCang", "600", "normal", "Target", "Bold"}),
      0);
  auto xml = ReadTextFile(output);
  EXPECT_NE(xml.find("fontFamily=\"Target\""), std::string::npos);
  EXPECT_NE(xml.find("fontStyle=\"Bold\""), std::string::npos);
}

// An invalid --images value is rejected during option parsing.
CLI_TEST(PAGXCliTest, Import_ImagesInvalid) {
  auto ret = CallRun(pagx::cli::RunImport, {"import", "--input", "test.svg", "--images", "bogus"});
  EXPECT_NE(ret, 0);
}

// --image-base-dir overrides the directory used to resolve relative image paths.
CLI_TEST(PAGXCliTest, Import_ImageBaseDir) {
  auto svgPath = ExportToSVG("render_basic.pagx", "ImportImageBaseDir.svg");
  auto outputPath = TempDir() + "/ImportImageBaseDir.pagx";
  auto ret = CallRun(pagx::cli::RunImport, {"import", "--input", svgPath, "--output", outputPath,
                                            "--image-base-dir", TempDir()});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
}

CLI_TEST(PAGXCliTest, Export_Help) {
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--help"});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Export_HelpShort) {
  auto ret = CallRun(pagx::cli::RunExport, {"export", "-h"});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Export_InvalidIndent_NonNumeric) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--svg-indent", "abc", "--input", inputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Export_InvalidIndent_OutOfRange) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--svg-indent", "20", "--input", inputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Export_InvalidIndent_Negative) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--svg-indent", "-1", "--input", inputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Export_InvalidIndent_Partial) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--svg-indent", "4abc", "--input", inputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Export_UnexpectedArgument) {
  auto ret = CallRun(pagx::cli::RunExport, {"export", "somefile.pagx"});
  EXPECT_NE(ret, 0);
}

//==============================================================================
// Export tests — PAGX to PPTX
//==============================================================================

#ifdef PAG_BUILD_PPT

CLI_TEST(PAGXCliTest, Export_PagxToPptx_Basic) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempDir() + "/ExportPPTX_Basic.pptx";
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
  EXPECT_GT(std::filesystem::file_size(outputPath), 0u);
}

CLI_TEST(PAGXCliTest, Export_PagxToPptx_ForceFormat) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempDir() + "/ExportPPTX_ForceFormat.out";
  auto ret = CallRun(pagx::cli::RunExport,
                     {"export", "--format", "pptx", "--input", inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
  EXPECT_GT(std::filesystem::file_size(outputPath), 0u);
}

CLI_TEST(PAGXCliTest, Export_PagxToPptx_Gradient) {
  auto inputPath = TestResourcePath("render_gradient.pagx");
  auto outputPath = TempDir() + "/ExportPPTX_Gradient.pptx";
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
  EXPECT_GT(std::filesystem::file_size(outputPath), 0u);
}

CLI_TEST(PAGXCliTest, Export_PagxToPptx_Text) {
  auto inputPath = TestResourcePath("render_text.pagx");
  auto outputPath = TempDir() + "/ExportPPTX_Text.pptx";
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
}

CLI_TEST(PAGXCliTest, Export_PagxToPptx_NoConvertTextToPath) {
  auto inputPath = TestResourcePath("render_text.pagx");
  auto outputPath = TempDir() + "/ExportPPTX_NoText2Path.pptx";
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
  EXPECT_GT(std::filesystem::file_size(outputPath), 0u);
}

CLI_TEST(PAGXCliTest, Export_PagxToPptx_NoBakeUnsupported) {
  auto inputPath = TestResourcePath("verify_simple.pagx");
  auto outputPath = TempDir() + "/ExportPPTX_NoBakeUnsupported.pptx";
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--ppt-no-bake-unsupported", "--input",
                                            inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
}

CLI_TEST(PAGXCliTest, Export_PagxToPptx_MissingFile) {
  auto outputPath = TempDir() + "/ExportPPTX_Missing.pptx";
  auto ret = CallRun(pagx::cli::RunExport,
                     {"export", "--input", "nonexistent.pagx", "--output", outputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Export_PagxToPptx_InvalidFile) {
  auto inputPath = TestResourcePath("verify_not_xml.pagx");
  auto outputPath = TempDir() + "/ExportPPTX_Invalid.pptx";
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Export_PagxToPptx_DefaultOutput) {
  auto inputPath = CopyToTemp("render_basic.pagx", "ExportPPTXDefault.pagx");
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--format", "pptx", "--input", inputPath});
  EXPECT_EQ(ret, 0);
  auto defaultOutput = TempDir() + "/ExportPPTXDefault.pptx";
  EXPECT_TRUE(std::filesystem::exists(defaultOutput));
}

CLI_TEST(PAGXCliTest, Export_PagxToPptx_WriteFailure) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempSubdir("ExportWriteFailure.pptx");
  ExpectWriteFailure(pagx::cli::RunExport,
                     {"export", "--input", inputPath, "--output", outputPath});
}

CLI_TEST(PAGXCliTest, Export_PagxToPptx_Scale) {
  auto inputPath = TestResourcePath("render_scale.pagx");
  auto outputPath = TempDir() + "/ExportPPTX_Scale.pptx";
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
}

CLI_TEST(PAGXCliTest, Export_PagxToPptx_ValidateSimple) {
  auto inputPath = TestResourcePath("verify_simple.pagx");
  auto outputPath = TempDir() + "/ExportPPTX_ValidateSimple.pptx";
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
  EXPECT_GT(std::filesystem::file_size(outputPath), 0u);
}

// Multiple --input flags produce a multi-slide deck, one slide per input in the
// order given. slide2.xml only appears when the second document became its own slide.
CLI_TEST(PAGXCliTest, Export_PagxToPptx_MultipleInputs) {
  auto firstInput = TestResourcePath("render_basic.pagx");
  auto secondInput = TestResourcePath("render_gradient.pagx");
  auto outputPath = TempDir() + "/ExportPPTX_MultiSlide.pptx";
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--input", firstInput, "--input", secondInput,
                                            "--output", outputPath});
  EXPECT_EQ(ret, 0);
  ASSERT_TRUE(std::filesystem::exists(outputPath));
  auto bytes = ReadBinaryTestFile(outputPath);
  EXPECT_NE(bytes.find("ppt/slides/slide1.xml"), std::string::npos);
  EXPECT_NE(bytes.find("ppt/slides/slide2.xml"), std::string::npos);
  EXPECT_EQ(bytes.find("ppt/slides/slide3.xml"), std::string::npos);
}

// Repeating --input three times yields three slides; the default output name is
// derived from the first input.
CLI_TEST(PAGXCliTest, Export_PagxToPptx_ThreeInputsDefaultOutput) {
  auto firstInput = CopyToTemp("render_basic.pagx", "ExportPPTXThree.pagx");
  auto secondInput = TestResourcePath("render_gradient.pagx");
  auto thirdInput = TestResourcePath("render_text.pagx");
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--format", "pptx", "--input", firstInput,
                                            "--input", secondInput, "--input", thirdInput});
  EXPECT_EQ(ret, 0);
  auto defaultOutput = TempDir() + "/ExportPPTXThree.pptx";
  ASSERT_TRUE(std::filesystem::exists(defaultOutput));
  auto bytes = ReadBinaryTestFile(defaultOutput);
  EXPECT_NE(bytes.find("ppt/slides/slide3.xml"), std::string::npos);
  EXPECT_EQ(bytes.find("ppt/slides/slide4.xml"), std::string::npos);
}

// A single --input still yields a valid one-slide deck (no slide2.xml), confirming
// the vector refactor did not regress the single-document path.
CLI_TEST(PAGXCliTest, Export_PagxToPptx_SingleInputOneSlide) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempDir() + "/ExportPPTX_SingleSlide.pptx";
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  auto bytes = ReadBinaryTestFile(outputPath);
  EXPECT_NE(bytes.find("ppt/slides/slide1.xml"), std::string::npos);
  EXPECT_EQ(bytes.find("ppt/slides/slide2.xml"), std::string::npos);
}

// --ppt-ignore-glyphruns swaps the pre-shaped glyph paths for editable a:t runs, so the readable
// text ends up in the slide XML. --text-to-path is its opposite and wins when both are given.
CLI_TEST(PAGXCliTest, Export_PagxToPptx_IgnoreGlyphRuns) {
  auto inputPath = TestResourcePath("render_text.pagx");
  auto editablePath = TempDir() + "/ExportPPTX_IgnoreGlyphRuns.pptx";
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output",
                                            editablePath, "--ppt-ignore-glyphruns"});
  EXPECT_EQ(ret, 0);
  ASSERT_TRUE(std::filesystem::exists(editablePath));
  EXPECT_GT(std::filesystem::file_size(editablePath), 0u);

  auto pathsPath = TempDir() + "/ExportPPTX_IgnoreGlyphRunsWithTextToPath.pptx";
  ret = CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", pathsPath,
                                       "--ppt-ignore-glyphruns", "--text-to-path"});
  EXPECT_EQ(ret, 0);
  ASSERT_TRUE(std::filesystem::exists(pathsPath));
  // Combining the two flags must behave exactly like --text-to-path alone.
  auto textToPathOnlyPath = TempDir() + "/ExportPPTX_TextToPathOnly.pptx";
  ret = CallRun(pagx::cli::RunExport,
                {"export", "--input", inputPath, "--output", textToPathOnlyPath, "--text-to-path"});
  EXPECT_EQ(ret, 0);
  EXPECT_EQ(ReadTextFile(pathsPath), ReadTextFile(textToPathOnlyPath));
}

// If one of several inputs fails to load, the whole export aborts with an error
// rather than silently dropping the bad slide.
CLI_TEST(PAGXCliTest, Export_PagxToPptx_MultipleInputsOneMissing) {
  auto firstInput = TestResourcePath("render_basic.pagx");
  auto outputPath = TempDir() + "/ExportPPTX_MultiMissing.pptx";
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--input", firstInput, "--input",
                                            "nonexistent.pagx", "--output", outputPath});
  EXPECT_NE(ret, 0);
}

#endif  // PAG_BUILD_PPT

CLI_TEST(PAGXCliTest, Export_NoConvertTextToPath) {
  auto inputPath = TestResourcePath("render_text.pagx");
  auto outputPath = TempDir() + "/ExportSVG_NoConvertText.svg";
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  EXPECT_EQ(ret, 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_NE(output.find("<svg"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Export_DefaultOutput) {
  auto inputPath = CopyToTemp("render_basic.pagx", "ExportDefault.pagx");
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--format", "svg", "--input", inputPath});
  EXPECT_EQ(ret, 0);
  auto defaultOutput = TempDir() + "/ExportDefault.svg";
  EXPECT_TRUE(std::filesystem::exists(defaultOutput));
}

CLI_TEST(PAGXCliTest, Export_InferFormatFromOutputNoExt) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempDir() + "/ExportInferNoExt";
  auto ret =
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", outputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Export_DefaultOutputNoExtInput) {
  auto inputPath = CopyToTemp("render_basic.pagx", "ExportNoExt");
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--input", inputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Export_WriteFailure) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto outputPath = TempSubdir("ExportWriteFailure.svg");
  ExpectWriteFailure(pagx::cli::RunExport,
                     {"export", "--input", inputPath, "--output", outputPath});
}

// Multiple --input flags are only meaningful for the multi-slide pptx deck; every
// other format takes a single document, so a repeated --input is rejected up front.
CLI_TEST(PAGXCliTest, Export_MultipleInputsRejectedForSvg) {
  auto firstInput = TestResourcePath("render_basic.pagx");
  auto secondInput = TestResourcePath("render_gradient.pagx");
  auto outputPath = TempDir() + "/ExportMultiSvg.svg";
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--input", firstInput, "--input", secondInput,
                                            "--output", outputPath});
  EXPECT_NE(ret, 0);
  EXPECT_FALSE(std::filesystem::exists(outputPath));
}

// Animations are opt-in, so the flag that enables them is the positive, HTML-scoped one. Neither the
// unprefixed spelling nor a negated alias exists: there is no compatibility layer to keep in step.
CLI_TEST(PAGXCliTest, Export_HtmlAnimationsFlagIsPrefixed) {
  auto inputPath = CopyResourceToTemp(
      "resources/pagx_to_html/animations/fill/04_alpha_on_text.pagx", "CliHtmlAnim.pagx");
  auto withAnimations = TempDir() + "/CliHtmlAnim_on.html";
  auto staticOutput = TempDir() + "/CliHtmlAnim_static.html";

  EXPECT_EQ(CallRun(pagx::cli::RunExport, {"export", "--html-animations", "--input", inputPath,
                                           "--output", withAnimations}),
            0);
  EXPECT_EQ(
      CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", staticOutput}), 0);

  EXPECT_NE(ReadTextFile(withAnimations).find("@keyframes"), std::string::npos);
  EXPECT_EQ(ReadTextFile(staticOutput).find("@keyframes"), std::string::npos);
  EXPECT_NE(CallRun(pagx::cli::RunExport, {"export", "--html-no-animations", "--input", inputPath,
                                           "--output", staticOutput}),
            0);
  EXPECT_NE(CallRun(pagx::cli::RunExport,
                    {"export", "--no-animations", "--input", inputPath, "--output", staticOutput}),
            0);
}

// A format-scoped flag used with another format used to be dropped without a word, so the export
// silently produced output the caller did not ask for.
CLI_TEST(PAGXCliTest, Export_RejectsFormatScopedFlagOnOtherFormat) {
  auto inputPath = TestResourcePath("render_basic.pagx");
  auto svgOutput = TempDir() + "/CliRejectFlag.svg";
  auto htmlOutput = TempDir() + "/CliRejectFlag.html";
  // The output directory survives between runs, so drop stale files before asserting nothing is
  // written for the rejected invocations.
  std::filesystem::remove(svgOutput);
  std::filesystem::remove(htmlOutput);

  EXPECT_NE(CallRun(pagx::cli::RunExport,
                    {"export", "--html-animations", "--input", inputPath, "--output", svgOutput}),
            0);
  EXPECT_FALSE(std::filesystem::exists(svgOutput));

  EXPECT_NE(CallRun(pagx::cli::RunExport,
                    {"export", "--svg-indent", "4", "--input", inputPath, "--output", htmlOutput}),
            0);
  EXPECT_FALSE(std::filesystem::exists(htmlOutput));

  EXPECT_NE(CallRun(pagx::cli::RunExport, {"export", "--ppt-ignore-glyphruns", "--input", inputPath,
                                           "--output", svgOutput}),
            0);
  EXPECT_FALSE(std::filesystem::exists(svgOutput));

  EXPECT_EQ(CallRun(pagx::cli::RunExport,
                    {"export", "--svg-indent", "4", "--input", inputPath, "--output", svgOutput}),
            0);
  EXPECT_TRUE(std::filesystem::exists(svgOutput));
}

CLI_TEST(PAGXCliTest, Import_WriteFailure) {
  auto svgPath = TestResourcePath("import_external.svg");
  auto outputPath = TempDir() + "/ImportWriteFailure.pagx";
  // Import rejects directories during argument parsing. Block the temporary file it writes instead.
  std::filesystem::create_directories(outputPath + ".tmp");
  ExpectWriteFailure(pagx::cli::RunImport, {"import", "--input", svgPath, "--output", outputPath});
}

CLI_TEST(PAGXCliTest, Import_DefaultOutputNoExtInput) {
  auto svgPath = ExportToSVG("render_basic.pagx", "ImportNoExt", {"--format", "svg"});
  auto ret = CallRun(pagx::cli::RunImport, {"import", "--format", "svg", "--input", svgPath});
  EXPECT_EQ(ret, 0);
  auto defaultOutput = TempDir() + "/ImportNoExt.pagx";
  EXPECT_TRUE(std::filesystem::exists(defaultOutput));
}

//==============================================================================
// LayoutCheck tests
//==============================================================================

CLI_TEST(PAGXCliTest, Layout_Help) {
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", "--help"});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Layout_MissingFile) {
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", "nonexistent.pagx"});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Layout_MissingInput) {
  auto ret = CallRun(pagx::cli::RunLayout, {"layout"});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Layout_UnknownOption) {
  auto path = TestResourcePath("layout_clean.pagx");
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", "--bogus", path});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Layout_Clean) {
  auto path = TestResourcePath("layout_clean.pagx");
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", path});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Layout_CleanProblemsOnly) {
  auto path = TestResourcePath("layout_clean.pagx");
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Layout_Overlap) {
  auto path = TestResourcePath("layout_overlap.pagx");
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", path});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Layout_Clipped) {
  auto path = TestResourcePath("layout_clipped.pagx");
  std::streambuf* old = std::cout.rdbuf();
  std::ostringstream oss;
  std::cout.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", path});
  std::cout.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  // In global mode, overflow Layer should show absolute coordinates.
  EXPECT_TRUE(output.find("bounds=\"150,150,100,100\"") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Layout_Absolute) {
  auto path = TestResourcePath("layout_absolute.pagx");
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", path});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Layout_ZeroSize) {
  auto path = TestResourcePath("layout_zero_size.pagx");
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", path});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Layout_IdNode) {
  auto path = TestResourcePath("layout_overlap.pagx");
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", "--id", "parent", path});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Layout_IdNodeRelativeCoords) {
  auto path = TestResourcePath("layout_clipped.pagx");
  std::streambuf* old = std::cout.rdbuf();
  std::ostringstream oss;
  std::cout.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", "--id", "overflow", path});
  std::cout.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  // The overflow Layer is at x=150 y=150 in the document, but when targeted via --id
  // its bounds should start from (0,0) as the coordinate origin.
  EXPECT_TRUE(output.find("bounds=\"0,0,100,100\"") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Layout_IdNodeNotFound) {
  auto path = TestResourcePath("layout_overlap.pagx");
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", "--id", "nonexistent_id", path});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, Layout_XPath) {
  auto path = TestResourcePath("layout_overlap.pagx");
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", "--xpath", "//Layer[@id='parent']", path});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Layout_CheckXml) {
  auto path = TestResourcePath("layout_overlap.pagx");
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  // Manual-positioned Layers without container layout no longer trigger overlap warnings.
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Layout_CheckClean) {
  auto path = TestResourcePath("layout_clean.pagx");
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Layout_CheckOverlap) {
  auto path = TestResourcePath("layout_overlap.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  // Manual-positioned Layers without container layout no longer trigger overlap warnings.
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("overlapping siblings") == std::string::npos);
}

CLI_TEST(PAGXCliTest, Layout_Elements) {
  auto path = TestResourcePath("layout_elements.pagx");
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", path});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Layout_BoundsOnly) {
  auto path = TestResourcePath("layout_margins.pagx");
  std::streambuf* old = std::cout.rdbuf();
  std::ostringstream oss;
  std::cout.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", path});
  std::cout.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  // margins attribute should no longer appear in layout output.
  EXPECT_TRUE(output.find("margins=") == std::string::npos);
  // bounds should still be present.
  EXPECT_TRUE(output.find("bounds=\"0,0,400,300\"") != std::string::npos);
  EXPECT_TRUE(output.find("bounds=\"20,30,200,100\"") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Layout_Placeholder) {
  auto path = TestResourcePath("verify_placeholder.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  // The third child Layer (id="bad") has zero width, should trigger a diagnostic.
  EXPECT_TRUE(output.find("zero size") != std::string::npos);
}

// Background Rectangle on a layout Layer should not trigger overlap warnings with child Layers.
CLI_TEST(PAGXCliTest, Layout_BackgroundNoOverlap) {
  auto path = TestResourcePath("verify_background.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("overlapping siblings") == std::string::npos);
}

// Manual-positioned Layers without container layout should not trigger overlap warnings.
CLI_TEST(PAGXCliTest, Layout_ManualPositionNoOverlap) {
  auto path = TestResourcePath("verify_layout_overlap.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("overlapping siblings") == std::string::npos);
}

// Text with system fonts should be measured correctly via font fallback (not zero-size).
CLI_TEST(PAGXCliTest, Layout_TextFontFallback) {
  auto path = TestResourcePath("verify_text_fallback.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("zero size") == std::string::npos);
}

// Line Paths have preferred size clamped to 1px minimum, so they should not trigger zero-size
// warnings. Content-measured Layers containing line Paths also get a non-zero size.
CLI_TEST(PAGXCliTest, Layout_PathZeroSize) {
  auto path = TestResourcePath("verify_path_zero.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("zero size") == std::string::npos);
}

// Content origin offset: unconstrained Path starts at (50, 50), not (0, 0).
CLI_TEST(PAGXCliTest, Layout_ContentOriginOffset) {
  auto path = TestResourcePath("verify_content_offset.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("children start at (50,50), not (0,0)") != std::string::npos);
  EXPECT_TRUE(output.find("container measurement inaccurate") != std::string::npos);
}

// Content origin offset with negative coordinates.
CLI_TEST(PAGXCliTest, Layout_ContentOriginOffsetNeg) {
  auto path = TestResourcePath("verify_content_offset_neg.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("children start at (-20,0), not (0,0)") != std::string::npos);
}

// Content at origin (0, 0) — no offset problem.
CLI_TEST(PAGXCliTest, Layout_ContentAtOrigin) {
  auto path = TestResourcePath("verify_content_at_origin.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("container measurement inaccurate") == std::string::npos);
}

// Content origin offset not reported when Layer has explicit width/height.
CLI_TEST(PAGXCliTest, Layout_ContentOriginOffsetExplicitSize) {
  auto path = TestResourcePath("verify_content_offset_explicit_size.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("container measurement inaccurate") == std::string::npos);
}

// Content origin offset: a constrained Group at (0,0) covers the origin, so the minimum
// coordinate across all children is (0,0) and no offset problem is reported.
CLI_TEST(PAGXCliTest, Layout_ContentOriginOffsetConstrained) {
  auto path = TestResourcePath("verify_content_offset_constrained.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  // The constrained Group at left=0,top=0 has layoutBounds starting at (0,0),
  // so minX=0, minY=0 — no offset problem.
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("container measurement inaccurate") == std::string::npos);
}

// Content origin offset not reported when Layer is a flex child (engine assigns size).
CLI_TEST(PAGXCliTest, Layout_ContentOriginOffsetFlex) {
  auto path = TestResourcePath("verify_content_offset_flex.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("container measurement inaccurate") == std::string::npos);
}

// Content origin offset detected inside a Group that has constraints.
CLI_TEST(PAGXCliTest, Layout_ContentOriginOffsetGroup) {
  auto path = TestResourcePath("verify_content_offset_group.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("children start at (20,20), not (0,0)") != std::string::npos);
}

// Content origin offset NOT reported for a Group without constraints (painter scope isolation only).
// The Group's measurement doesn't affect positioning when it has no constraints.
CLI_TEST(PAGXCliTest, Layout_ContentOriginOffsetGroupNoConstraints) {
  auto path = TestResourcePath("verify_content_offset_group_no_constraints.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("container measurement inaccurate") == std::string::npos);
}

// Content origin offset NOT reported for a Layer with no constraints and not in parent layout.
// The Layer's measurement doesn't affect any positioning.
CLI_TEST(PAGXCliTest, Layout_ContentOriginOffsetLayerUnpositioned) {
  auto path = TestResourcePath("verify_content_offset_layer_unpositioned.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("container measurement inaccurate") == std::string::npos);
}

// Content origin offset NOT reported for a Layer with includeInLayout=false and no constraints.
// Even though parent has container layout, the Layer is excluded and unpositioned.
CLI_TEST(PAGXCliTest, Layout_ContentOriginOffsetExcludedFromLayout) {
  auto path = TestResourcePath("verify_content_offset_excluded_from_layout.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("container measurement inaccurate") == std::string::npos);
}

// Content origin offset reported for a Layer in parent container layout (positioned by layout).
CLI_TEST(PAGXCliTest, Layout_ContentOriginOffsetInParentLayout) {
  auto path = TestResourcePath("verify_content_offset_in_parent_layout.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("children start at (50,50), not (0,0)") != std::string::npos);
}

// Content origin offset NOT reported when container has a mix of constrained and unconstrained
// children. The constrained child (Text with left/top/right/bottom) defines the intended content
// region, so offset of unconstrained siblings is acceptable.
CLI_TEST(PAGXCliTest, Layout_ContentOriginOffsetMixedConstraints) {
  auto path = TestResourcePath("verify_content_offset_mixed_constraints.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("container measurement inaccurate") == std::string::npos);
}

// Flex child in content-measured parent (no main-axis size to distribute).
CLI_TEST(PAGXCliTest, Layout_FlexNoParentSize) {
  auto path = TestResourcePath("verify_flex_no_parent_size.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("flex has no effect, parent") != std::string::npos);
}

// Flex child with explicit parent size — no problem.
CLI_TEST(PAGXCliTest, Layout_FlexWithParentSize) {
  auto path = TestResourcePath("verify_flex_with_parent_size.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("flex child") == std::string::npos);
  EXPECT_TRUE(output.find("no space to distribute") == std::string::npos);
}

// Nested flex: parent gets main-axis size from grandparent — no false positive.
CLI_TEST(PAGXCliTest, Layout_FlexNested) {
  auto path = TestResourcePath("verify_flex_nested.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("flex child") == std::string::npos);
  EXPECT_TRUE(output.find("no space to distribute") == std::string::npos);
}

// Flex child — parent derives main-axis size from opposite-pair constraints.
CLI_TEST(PAGXCliTest, Layout_FlexConstraintParent) {
  auto path = TestResourcePath("verify_flex_constraint_parent.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("flex child") == std::string::npos);
}

// Flex child zero-size with parent that has opposite-pair constraints deriving zero height.
// The diagnostic should report zero-size and indicate the parent height is 0.
CLI_TEST(PAGXCliTest, Layout_FlexConstraintZeroParent) {
  auto path = TestResourcePath("verify_flex_constraint_zero_parent.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("zero size") != std::string::npos);
  EXPECT_TRUE(output.find("parent height is 0") != std::string::npos);
}

// Flex in horizontal layout with content-measured parent — same problem, different axis.
CLI_TEST(PAGXCliTest, Layout_FlexHorizontal) {
  auto path = TestResourcePath("verify_flex_horizontal.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("parent") != std::string::npos &&
              output.find("is 0") != std::string::npos);
}

// --depth limits Layer nesting depth. depth=1 shows root + direct child Layers but not
// grandchild Layers. Elements inside each shown Layer are always included.
CLI_TEST(PAGXCliTest, Layout_Depth) {
  auto path = TestResourcePath("layout_depth.pagx");
  std::streambuf* old = std::cout.rdbuf();
  std::ostringstream oss;
  std::cout.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", "--depth", "1", path});
  std::cout.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  // Root and direct child Layers should be present.
  EXPECT_TRUE(output.find("id=\"root\"") != std::string::npos);
  EXPECT_TRUE(output.find("id=\"child1\"") != std::string::npos);
  EXPECT_TRUE(output.find("id=\"child2\"") != std::string::npos);
  // Grandchild Layers should NOT be present (depth exceeded).
  EXPECT_TRUE(output.find("id=\"grandchild1\"") == std::string::npos);
  EXPECT_TRUE(output.find("id=\"grandchild2\"") == std::string::npos);
}

// --depth 0 means unlimited (same as no --depth).
CLI_TEST(PAGXCliTest, Layout_DepthZero) {
  auto path = TestResourcePath("layout_depth.pagx");
  std::streambuf* old = std::cout.rdbuf();
  std::ostringstream oss;
  std::cout.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", "--depth", "0", path});
  std::cout.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  // All nodes should be present with unlimited depth.
  EXPECT_TRUE(output.find("id=\"root\"") != std::string::npos);
  EXPECT_TRUE(output.find("id=\"grandchild1\"") != std::string::npos);
  EXPECT_TRUE(output.find("id=\"grandchild2\"") != std::string::npos);
}

// Container overflow: children total main-axis size exceeds parent available space.
CLI_TEST(PAGXCliTest, Layout_ContainerOverflow) {
  auto path = TestResourcePath("verify_container_overflow.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("children overflow") != std::string::npos);
}

// Negative constraint-derived size: left+right exceeds parent width.
CLI_TEST(PAGXCliTest, Layout_NegativeConstraintSize) {
  auto path = TestResourcePath("verify_negative_constraint.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("negative derived size") != std::string::npos);
}

// Element constraint conflict: centerX overrides left on a VectorElement.
CLI_TEST(PAGXCliTest, Layout_ElementConstraintConflict) {
  auto path = TestResourcePath("verify_element_constraint_conflict.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("left ignored, centerX takes priority") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Layout_OffCanvas) {
  auto path = TestResourcePath("verify_offcanvas.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("completely outside visible region, not visible") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Layout_ChildExceedsParent) {
  auto path = TestResourcePath("verify_child_exceeds_parent.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  // Both cases (wider child and negative-coord child) should trigger.
  auto count = 0;
  std::string::size_type pos = 0;
  while ((pos = output.find("child extends beyond parent bounds", pos)) != std::string::npos) {
    count++;
    pos += 34;
  }
  EXPECT_EQ(count, 2);
}

CLI_TEST(PAGXCliTest, Layout_ChildExceedsClippedParent) {
  // clipToBounds=true should NOT trigger DetectChildExceedingParent
  auto path = TestResourcePath("verify_child_exceeds_clipped.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("child extends beyond parent bounds") == std::string::npos);
}

CLI_TEST(PAGXCliTest, Layout_OffsetChildInContentMeasuredParent) {
  auto path = TempDir() + "/verify_content_measured_offset.pagx";
  std::ofstream(path) << R"(<pagx width="200" height="200">
    <Layer id="wrapper">
      <Layer id="offset" x="100" y="100" width="50" height="50">
        <Rectangle size="50,50"/><Fill color="#FF0000"/>
      </Layer>
    </Layer>
  </pagx>)";
  VerifyFile(path, "content-measured wrapper with an authored child offset");
}

CLI_TEST(PAGXCliTest, Layout_ChildBoundsCheckAssignedAxes) {
  struct Case {
    const char* parentAttrs;
    const char* wrapperAttrs;
    const char* childAttrs;
    bool exceeds;
  };
  const Case cases[] = {
      {"width=\"1000\" height=\"1000\"", "width=\"100\"", "y=\"150\"", false},
      {"width=\"1000\" height=\"1000\"", "height=\"100\"", "x=\"150\"", false},
      {"width=\"1000\" height=\"1000\"", "width=\"100\"", "x=\"150\"", true},
      {"width=\"100\" height=\"100\" layout=\"horizontal\"", "", "y=\"150\"", true},
      {"width=\"100\" height=\"100\" layout=\"vertical\"", "", "x=\"150\"", true},
      {"width=\"100\" height=\"100\" layout=\"horizontal\"", "flex=\"1\"", "x=\"150\"", true},
      {"width=\"1000\" height=\"1000\"", "width=\"50%\"", "x=\"600\"", true},
      {"width=\"1000\" height=\"1000\"", "left=\"10\" right=\"10\"", "x=\"990\"", true},
  };
  auto path = TempDir() + "/verify_assigned_axis_bounds.pagx";
  for (const auto& testCase : cases) {
    SCOPED_TRACE(testCase.parentAttrs);
    SCOPED_TRACE(testCase.wrapperAttrs);
    SCOPED_TRACE(testCase.childAttrs);
    std::ofstream(path) << "<pagx width=\"2000\" height=\"2000\"><Layer id=\"outer\" "
                        << testCase.parentAttrs << "><Layer id=\"wrapper\" "
                        << testCase.wrapperAttrs
                        << "><Layer id=\"child\" width=\"50\" height=\"50\" " << testCase.childAttrs
                        << "><Rectangle size=\"50,50\"/><Fill color=\"#FF0000\"/>"
                           "</Layer></Layer></Layer></pagx>";
    for (const auto* id : {"", "wrapper"}) {
      SCOPED_TRACE(id);
      std::vector<std::string> args = {"verify", "--skip-render", "--skip-layout", path};
      if (std::string(id).size() > 0) args.insert(args.end(), {"--id", id});
      std::ostringstream output;
      auto* previous = std::cerr.rdbuf(output.rdbuf());
      auto status = CallRun(pagx::cli::RunVerify, args);
      std::cerr.rdbuf(previous);
      EXPECT_EQ(status, testCase.exceeds ? 1 : 0) << output.str();
      EXPECT_EQ(output.str().find("child extends beyond parent bounds") != std::string::npos,
                testCase.exceeds)
          << output.str();
    }
  }
}

CLI_TEST(PAGXCliTest, Layout_MaskBoundsAreIndependentOfParent) {
  auto path = TempDir() + "/verify_mask_bounds.pagx";
  // A mask's visibility flag is ignored while it is referenced. Its region and descendants
  // need not fit inside the wrapper, and a retained hidden mask is not visible overflow either.
  std::ofstream(path) << R"(<pagx width="100" height="100">
    <Layer id="wrapper" width="50" height="50">
      <Layer id="mask" includeInLayout="false" width="200" height="200">
        <Layer id="maskContent" x="150" width="100" height="100">
          <Ellipse size="100,100"/><Fill color="#FFFFFF"/>
        </Layer>
      </Layer>
      <Layer id="retainedMask" visible="false" includeInLayout="false" width="200" height="200">
        <Ellipse size="200,200"/><Fill color="#FFFFFF"/>
      </Layer>
      <Layer id="owner" mask="@mask" maskType="luminance" width="50" height="50">
        <Rectangle size="50,50"/><Fill color="#FF0000"/>
      </Layer>
    </Layer>
  </pagx>)";
  for (const auto* id : {"", "mask", "maskContent", "wrapper"}) {
    SCOPED_TRACE(id);
    std::vector<std::string> args = {"verify", "--skip-render", "--skip-layout", path};
    if (std::string(id).size() > 0) args.insert(args.end(), {"--id", id});
    std::ostringstream output;
    auto* previous = std::cerr.rdbuf(output.rdbuf());
    auto status = CallRun(pagx::cli::RunVerify, args);
    std::cerr.rdbuf(previous);
    EXPECT_EQ(status, 0) << output.str();
  }
}

CLI_TEST(PAGXCliTest, Layout_MaskAndHiddenConstraintsRemainChecked) {
  auto path = TempDir() + "/verify_hidden_constraints.pagx";
  for (bool isMask : {false, true}) {
    SCOPED_TRACE(isMask);
    std::ofstream(path) << R"(<pagx width="100" height="100">
      <Layer id="wrapper" width="100" height="100">
        <Layer id="hidden" visible="false" includeInLayout="false" width="100" height="100">
          <Rectangle left="80" right="80" height="10"/><Fill color="#FFFFFF"/>
        </Layer>
        <Layer id="owner" width="100" height="100" )"
                        << (isMask ? "mask=\"@hidden\"" : "") << R"(>
          <Rectangle size="100,100"/><Fill color="#FF0000"/>
        </Layer>
      </Layer>
    </pagx>)";
    for (const auto* id : {"", "hidden"}) {
      SCOPED_TRACE(id);
      std::vector<std::string> args = {"verify", "--skip-render", "--skip-layout", path};
      if (std::string(id).size() > 0) args.insert(args.end(), {"--id", id});
      std::ostringstream output;
      auto* previous = std::cerr.rdbuf(output.rdbuf());
      auto status = CallRun(pagx::cli::RunVerify, args);
      std::cerr.rdbuf(previous);
      EXPECT_EQ(status, 1);
      EXPECT_NE(output.str().find("negative derived size"), std::string::npos) << output.str();
    }
  }
}

CLI_TEST(PAGXCliTest, Layout_InvisibleInClippedContainer) {
  auto path = TestResourcePath("verify_invisible.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  // Cases 1-3,5 trigger invisible detection; Case 4 (partial overlap) should NOT trigger.
  auto count = 0;
  std::string::size_type pos = 0;
  while ((pos = output.find("completely outside visible region", pos)) != std::string::npos) {
    count++;
    pos += 32;
  }
  EXPECT_EQ(count, 4);
}

CLI_TEST(PAGXCliTest, Layout_RedundantConstraintCenterX) {
  auto path = TestResourcePath("verify_redundant_centerx.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("left ignored, centerX takes priority") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Layout_RedundantConstraintCenterY) {
  auto path = TestResourcePath("verify_redundant_centery.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("ignored, centerY takes priority") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Layout_RedundantConstraintLeftZero) {
  auto path = TestResourcePath("verify_redundant_left_zero.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("left=\"0\" redundant") != std::string::npos);
}

CLI_TEST(PAGXCliTest, Layout_RedundantConstraintTopZero) {
  auto path = TestResourcePath("verify_redundant_top_zero.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("top=\"0\" redundant") != std::string::npos);
}

// centerX/centerY on VectorElement inside content-measured Layer — ineffective.
CLI_TEST(PAGXCliTest, Layout_IneffectiveCenterLayer) {
  auto path = TestResourcePath("verify_ineffective_center_layer.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("centerX ineffective") != std::string::npos);
  EXPECT_TRUE(output.find("centerY ineffective") != std::string::npos);
}

// centerX/centerY on VectorElement inside content-measured Group — ineffective.
CLI_TEST(PAGXCliTest, Layout_IneffectiveCenterGroup) {
  auto path = TestResourcePath("verify_ineffective_center_group.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("centerX ineffective") != std::string::npos);
  EXPECT_TRUE(output.find("centerY ineffective") != std::string::npos);
}

// centerX/centerY on VectorElement inside explicit-size Layer — valid, no problem.
CLI_TEST(PAGXCliTest, Layout_IneffectiveCenterExplicitSize) {
  auto path = TestResourcePath("verify_ineffective_center_explicit.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("centerX ineffective") == std::string::npos);
  EXPECT_TRUE(output.find("centerY ineffective") == std::string::npos);
}

// Content origin offset: Layer with opposite-edge constraints (left+right) derives size from
// constraints, not from content measurement. Should NOT report content-origin-offset.
CLI_TEST(PAGXCliTest, Layout_ContentOriginOffsetOppositeConstraint) {
  auto path = TestResourcePath("verify_content_offset_opposite_constraint.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_TRUE(output.find("container measurement inaccurate") == std::string::npos);
}

// Group with opposite-edge constraints (left+right+top+bottom) has constraint-derived size.
// centerX/centerY on child elements should NOT be reported as ineffective.
CLI_TEST(PAGXCliTest, Layout_IneffectiveCenterGroupConstrained) {
  auto path = TestResourcePath("verify_ineffective_center_group_constrained.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("centerX ineffective") == std::string::npos);
  EXPECT_TRUE(output.find("centerY ineffective") == std::string::npos);
}

// TextBox with explicit width="0" height="0" is anchor mode (point text).
// Should NOT trigger zero-size warning.
CLI_TEST(PAGXCliTest, Layout_ZeroSizeExplicit) {
  auto path = TestResourcePath("verify_zero_size_explicit.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("zero size") == std::string::npos);
}

// Empty layer (no contents, no children) in a layout should NOT trigger zero-size diagnostic,
// while a sibling with content and zero width should still trigger it.
CLI_TEST(PAGXCliTest, Layout_ZeroSizeEmpty) {
  auto path = TestResourcePath("verify_zero_size_empty.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  // The non-empty Layer with width="0" should trigger zero-size.
  EXPECT_TRUE(output.find("zero size (0x50)") != std::string::npos);
  // The empty leaf Layer (line 5) should NOT trigger zero-size.
  EXPECT_TRUE(output.find(":5: zero size") == std::string::npos);
}

// Skeleton-phase containers: nested Layers with layout attributes and painters (Fill/Stroke) but
// no leaf content (Rectangle/Ellipse/Path/Text/etc.) anywhere in the subtree. Zero size is
// expected and should NOT trigger a diagnostic.
CLI_TEST(PAGXCliTest, Layout_ZeroSizeNoLeaf) {
  auto path = TestResourcePath("verify_zero_size_no_leaf.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("zero size") == std::string::npos);
}

// Container with explicit zero width but leaf content (Rectangle) deep in the subtree.
// Zero size IS a real problem and should be reported.
CLI_TEST(PAGXCliTest, Layout_ZeroSizeDeepLeaf) {
  auto path = TestResourcePath("verify_zero_size_deep_leaf.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("zero size (0x100)") != std::string::npos);
}

// Polystar without explicit position should have auto-position applied at import time.
// Content-measured Layer should NOT report content-origin-offset.
CLI_TEST(PAGXCliTest, Layout_PolystarOrigin) {
  auto path = TestResourcePath("verify_polystar_origin.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("container measurement inaccurate") == std::string::npos);
}

// stretch-fill Rectangle inside a padded Layer should be detected.
CLI_TEST(PAGXCliTest, Layout_PaddingStretch) {
  auto path = TestResourcePath("verify_padding_stretch.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("stretch-fill element affected by padding") != std::string::npos);
}

// stretch-fill divider (left="0" right="0") inside a padded Layer should be detected.
CLI_TEST(PAGXCliTest, Layout_PaddingStretchDivider) {
  auto path = TestResourcePath("verify_padding_stretch_divider.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("stretch-fill element affected by padding") != std::string::npos);
}

// Correct nested container (background in outer, padding in inner) should NOT trigger.
CLI_TEST(PAGXCliTest, Layout_PaddingStretchNested) {
  auto path = TestResourcePath("verify_padding_stretch_nested.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("stretch-fill element affected by padding") == std::string::npos);
}

// Layers at different positions but identical structure should be detected as extractable.
CLI_TEST(PAGXCliTest, Verify_CompositionPositionDiff) {
  auto inputPath = TestResourcePath("verify_composition_position_diff.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_NE(output.find("structurally identical Layers"), std::string::npos);
}

// Layers with different blendMode should NOT be detected as extractable.
CLI_TEST(PAGXCliTest, Verify_CompositionBlendModeDiff) {
  auto inputPath = TestResourcePath("verify_composition_blendmode_diff.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(output.find("structurally identical Layers"), std::string::npos);
}

// Layers with different Fill fillRule should NOT be detected as extractable.
CLI_TEST(PAGXCliTest, Verify_CompositionFillRuleDiff) {
  auto inputPath = TestResourcePath("verify_composition_fillrule_diff.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(output.find("structurally identical Layers"), std::string::npos);
}

// Groups with different Stroke cap should NOT be detected as mergeable.
CLI_TEST(PAGXCliTest, Verify_GroupsDifferentCap) {
  auto inputPath = TestResourcePath("verify_groups_different_cap.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(output.find("consecutive Groups share identical painters"), std::string::npos);
}

// Gradients differing only in matrix should be detected as duplicates.
CLI_TEST(PAGXCliTest, Verify_GradientMatrixDiff) {
  auto inputPath = TestResourcePath("verify_gradient_matrix_diff.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_NE(output.find("duplicate"), std::string::npos);
}

// Layers with different matrix but identical structure should be detected (matrix is stripped).
CLI_TEST(PAGXCliTest, Verify_CompositionMatrixDiff) {
  auto inputPath = TestResourcePath("verify_composition_matrix_diff.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_NE(output.find("structurally identical Layers"), std::string::npos);
}

// Layers with different constraints but identical structure should be detected (constraints are
// stripped from root).
CLI_TEST(PAGXCliTest, Verify_CompositionConstraintDiff) {
  auto inputPath = TestResourcePath("verify_composition_constraint_diff.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_NE(output.find("structurally identical Layers"), std::string::npos);
}

// Layers with different flex/includeInLayout but identical structure should be detected.
CLI_TEST(PAGXCliTest, Verify_CompositionFlexDiff) {
  auto inputPath = TestResourcePath("verify_composition_flex_diff.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_NE(output.find("structurally identical Layers"), std::string::npos);
}

// Layers with different id/name but identical structure should be detected (id/name are stripped).
CLI_TEST(PAGXCliTest, Verify_CompositionIdNameDiff) {
  auto inputPath = TestResourcePath("verify_composition_id_name_diff.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_NE(output.find("structurally identical Layers"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_CompositionPreservesDescendantIdentity) {
  auto path = TempDir() + "/verify_composition_descendant_identity.pagx";
  std::ofstream(path) << R"(<pagx width="200" height="100">
    <Layer id="first" width="100" height="100">
      <Layer id="firstChild" width="100" height="100">
        <Layer id="firstLeaf" width="100" height="100">
          <Rectangle size="100,100"/><Fill color="#FF0000"/>
        </Layer>
      </Layer>
    </Layer>
    <Layer id="second" x="100" width="100" height="100">
      <Layer id="secondChild" width="100" height="100">
        <Layer id="secondLeaf" width="100" height="100">
          <Rectangle size="100,100"/><Fill color="#FF0000"/>
        </Layer>
      </Layer>
    </Layer>
  </pagx>)";
  VerifyFile(path, "composition candidates with independently addressable descendants");
}

// Layers with different layout mode should NOT be detected as identical.
CLI_TEST(PAGXCliTest, Verify_CompositionLayoutDiff) {
  auto inputPath = TestResourcePath("verify_composition_layout_diff.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(output.find("structurally identical Layers"), std::string::npos);
}

// Groups with identical Fill+Stroke should be detected as mergeable.
CLI_TEST(PAGXCliTest, Verify_GroupsMergeableFillStroke) {
  auto inputPath = TestResourcePath("verify_groups_mergeable_fillstroke.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  EXPECT_NE(output.find("consecutive Groups share identical painters"), std::string::npos);
}

// Groups with different Fill color should NOT be detected as mergeable.
CLI_TEST(PAGXCliTest, Verify_GroupsDifferentFillColor) {
  auto inputPath = TestResourcePath("verify_groups_different_fill_color.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(output.find("consecutive Groups share identical painters"), std::string::npos);
}

// Gradients with different ColorStop values should NOT be detected as duplicates.
CLI_TEST(PAGXCliTest, Verify_GradientColorStopDiff) {
  auto inputPath = TestResourcePath("verify_gradient_colorstop_diff.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(output.find("duplicate"), std::string::npos);
}

// Two different PathData should NOT be detected as duplicates.
CLI_TEST(PAGXCliTest, Verify_PathDataDifferent) {
  auto inputPath = TestResourcePath("verify_pathdata_different.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(output.find("duplicate PathData"), std::string::npos);
}

//==============================================================================
// Import directive tests (inline <svg> and import attribute)
//==============================================================================

CLI_TEST(PAGXCliTest, ImportDirective_ParseExternalSource) {
  auto inputPath = TestResourcePath("import_node_basic.pagx");
  auto doc = pagx::PAGXImporter::FromFile(inputPath);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->errors.empty());

  ASSERT_GE(doc->layers.size(), 1u);
  auto* layer = doc->layers[0];
  EXPECT_EQ(layer->importDirective.source, "import_external.svg");
  EXPECT_TRUE(layer->importDirective.content.empty());
}

CLI_TEST(PAGXCliTest, ImportDirective_ParseInlineContent) {
  auto inputPath = TestResourcePath("import_node_basic.pagx");
  auto doc = pagx::PAGXImporter::FromFile(inputPath);
  ASSERT_NE(doc, nullptr);
  ASSERT_GE(doc->layers.size(), 2u);
  auto* layer = doc->layers[1];
  EXPECT_TRUE(layer->importDirective.source.empty());
  EXPECT_FALSE(layer->importDirective.content.empty());
  EXPECT_NE(layer->importDirective.content.find("<svg"), std::string::npos);
  EXPECT_NE(layer->importDirective.content.find("<circle"), std::string::npos);
}

CLI_TEST(PAGXCliTest, ImportDirective_ExportRoundTrip) {
  auto inputPath = TestResourcePath("import_node_basic.pagx");
  auto doc = pagx::PAGXImporter::FromFile(inputPath);
  ASSERT_NE(doc, nullptr);

  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("import=\"import_external.svg\""), std::string::npos);
  EXPECT_NE(xml.find("<svg"), std::string::npos);

  auto doc2 = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc2, nullptr);
  ASSERT_GE(doc2->layers.size(), 2u);
  EXPECT_EQ(doc2->layers[0]->importDirective.source, "import_external.svg");
  EXPECT_NE(doc2->layers[1]->importDirective.content.find("<svg"), std::string::npos);
}

CLI_TEST(PAGXCliTest, ImportDirective_HasUnresolvedImports) {
  auto withImport = TestResourcePath("import_node_basic.pagx");
  auto doc1 = pagx::PAGXImporter::FromFile(withImport);
  ASSERT_NE(doc1, nullptr);
  EXPECT_TRUE(doc1->hasUnresolvedImports());

  auto withoutImport = TestResourcePath("import_node_none.pagx");
  auto doc2 = pagx::PAGXImporter::FromFile(withoutImport);
  ASSERT_NE(doc2, nullptr);
  EXPECT_FALSE(doc2->hasUnresolvedImports());
}

//==============================================================================
// Resolve command tests
//==============================================================================

CLI_TEST(PAGXCliTest, Resolve_ExpandExternalSource) {
  auto pagxPath = CopyToTemp("import_node_basic.pagx", "resolve_external.pagx");
  CopyToTemp("import_external.svg", "import_external.svg");
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve", pagxPath});
  EXPECT_EQ(ret, 0);

  auto doc = pagx::PAGXImporter::FromFile(pagxPath);
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(doc->hasUnresolvedImports());
}

CLI_TEST(PAGXCliTest, Resolve_JoinPathLeavesUrisAndAbsolutePathsAlone) {
  // Shared classification: only a relative file path may be re-rooted against the document
  // directory. A non-http scheme must not become baseDir + "ftp://..." either.
  EXPECT_EQ(pagx::cli::JoinPath("/base/", "icon.svg"), "/base/icon.svg");
  EXPECT_EQ(pagx::cli::JoinPath("/base/", "nested/icon.svg"), "/base/nested/icon.svg");
  EXPECT_EQ(pagx::cli::JoinPath("/base/", "ftp://host/icon.svg"), "ftp://host/icon.svg");
  EXPECT_EQ(pagx::cli::JoinPath("/base/", "mailto:icon@example.com"), "mailto:icon@example.com");
  EXPECT_EQ(pagx::cli::JoinPath("/base/", "HTTP://host/icon.svg"), "HTTP://host/icon.svg");
  EXPECT_EQ(pagx::cli::JoinPath("/base/", "C:/assets/icon.svg"), "C:/assets/icon.svg");
  EXPECT_EQ(pagx::cli::JoinPath("/base/", R"(\\?\C:\assets\icon.svg)"),
            R"(\\?\C:\assets\icon.svg)");
}

CLI_TEST(PAGXCliTest, Resolve_BoxedInlineSvgKeepsVisualWrapper) {
  auto imported = pagx::cli::ImportString(
      R"HTML(<html><body style="width:80px;height:80px">
        <svg width="60" height="40" style="width:60px;height:40px;
             border:2px solid #FF0000;box-shadow:0 2px 4px #0008;
             transform:translate(5px,6px)">
          <rect width="60" height="40" fill="#00F"/>
        </svg>
      </body></html>)HTML",
      "html", {});
  ASSERT_TRUE(imported.error.empty());
  ASSERT_NE(imported.document, nullptr);
  EXPECT_TRUE(imported.document->hasUnresolvedImports());

  auto stats = pagx::cli::ResolveDocument(imported.document.get(), "", {});
  EXPECT_EQ(stats.resolvedCount, 1);
  EXPECT_EQ(stats.errorCount, 0);
  EXPECT_FALSE(imported.document->hasUnresolvedImports());
  ASSERT_EQ(imported.document->layers.size(), 1u);
  ASSERT_EQ(imported.document->layers.front()->children.size(), 1u);
  auto* svgLayer = imported.document->layers.front()->children.front();
  EXPECT_FLOAT_EQ(svgLayer->matrix.tx, 5.0f);
  EXPECT_FLOAT_EQ(svgLayer->matrix.ty, 6.0f);

  auto xml = pagx::PAGXExporter::ToXML(*imported.document);
  EXPECT_NE(xml.find("<Stroke"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Resolve_NoImportNodes) {
  auto pagxPath = CopyToTemp("import_node_none.pagx", "resolve_none.pagx");
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve", pagxPath});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Resolve_OutputToNewFile) {
  auto pagxPath = TestResourcePath("import_node_basic.pagx");
  auto outputPath = TempDir() + "/resolve_output.pagx";
  CopyToTemp("import_external.svg", "import_external.svg");
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve", pagxPath, "-o", outputPath});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));

  auto doc = pagx::PAGXImporter::FromFile(outputPath);
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(doc->hasUnresolvedImports());
}

CLI_TEST(PAGXCliTest, Resolve_MissingFile) {
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve", "nonexistent.pagx"});
  EXPECT_NE(ret, 0);
}

CLI_PIXEL_TEST(PAGXCliTest, Resolve_MultiLayerPreservesIsolation) {
  // Resolving an inline SVG with two sibling paths must preserve their common source depth:
  // each path and its painter live in a separate peer Group. Flattening only the first path while
  // grouping the second would make the output asymmetric and can change painter accumulation.
  auto pagxPath = CopyToTemp("import_resolve_multi_layer.pagx", "resolve_multi_layer.pagx");
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve", pagxPath});
  EXPECT_EQ(ret, 0);

  auto doc = pagx::PAGXImporter::FromFile(pagxPath);
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(doc->hasUnresolvedImports());

  ASSERT_EQ(doc->layers.size(), 1u);
  auto* hostLayer = doc->layers[0];
  EXPECT_TRUE(hostLayer->children.empty());
  ASSERT_EQ(hostLayer->contents.size(), 2u);
  for (auto* element : hostLayer->contents) {
    ASSERT_EQ(element->nodeType(), pagx::NodeType::Group);
    auto* group = static_cast<pagx::Group*>(element);
    ASSERT_EQ(group->elements.size(), 2u);
    EXPECT_EQ(group->elements[0]->nodeType(), pagx::NodeType::Path);
    EXPECT_EQ(group->elements[1]->nodeType(), pagx::NodeType::Stroke);
  }

  // Screenshot test: render the resolved file and compare against baseline.
  EXPECT_TRUE(RenderAndCompare({"render", pagxPath}, "PAGXCliTest/ImportResolve_MultiLayer"));
}

CLI_TEST(PAGXCliTest, Resolve_SkewSiblingKeepsAllLayers) {
  // The first sibling has both a tiny scale and a real skew. Skew detection must be
  // scale-independent, and one non-downgradable matrix must keep every sibling in children so
  // contents/children paint ordering cannot reverse them.
  auto pagxPath = CopyToTemp("import_resolve_skew_siblings.pagx", "resolve_skew_siblings.pagx");
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve", pagxPath});
  EXPECT_EQ(ret, 0);

  auto doc = pagx::PAGXImporter::FromFile(pagxPath);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->layers.size(), 1u);
  auto* hostLayer = doc->layers[0];
  EXPECT_TRUE(hostLayer->contents.empty());
  ASSERT_EQ(hostLayer->children.size(), 2u);
  EXPECT_FALSE(hostLayer->children[0]->matrix.isIdentity());
  EXPECT_TRUE(hostLayer->children[1]->matrix.isIdentity());
}

CLI_TEST(PAGXCliTest, Resolve_TransformableSiblingMatricesBecomeGroups) {
  auto pagxPath =
      CopyToTemp("import_resolve_transformed_siblings.pagx", "resolve_transformed_siblings.pagx");
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve", pagxPath});
  EXPECT_EQ(ret, 0);

  auto doc = pagx::PAGXImporter::FromFile(pagxPath);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->layers.size(), 1u);
  auto* hostLayer = doc->layers[0];
  EXPECT_TRUE(hostLayer->children.empty());
  ASSERT_EQ(hostLayer->contents.size(), 2u);
  ASSERT_EQ(hostLayer->contents[0]->nodeType(), pagx::NodeType::Group);
  auto* transformed = static_cast<pagx::Group*>(hostLayer->contents[0]);
  EXPECT_FLOAT_EQ(transformed->position.x, 4.0f);
  EXPECT_FLOAT_EQ(transformed->position.y, 5.0f);
  EXPECT_FLOAT_EQ(transformed->rotation, 30.0f);
  EXPECT_FLOAT_EQ(transformed->scale.x, 2.0f);
  EXPECT_FLOAT_EQ(transformed->scale.y, 3.0f);
  EXPECT_EQ(hostLayer->contents[1]->nodeType(), pagx::NodeType::Group);
}

CLI_TEST(PAGXCliTest, Resolve_DeduplicatesInlineSvgImageIds) {
  // Each inline <svg> is imported by its own SVGImporter, which restarts auto-generated id
  // numbering from scratch, so two unrelated <image> elements both become Image id="image1".
  // Resolving must rename the collision so the two ImagePatterns keep pointing at distinct images.
  auto pagxPath = CopyToTemp("import_resolve_dup_image_id.pagx", "resolve_dup_image_id.pagx");
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve", pagxPath});
  EXPECT_EQ(ret, 0);

  auto doc = pagx::PAGXImporter::FromFile(pagxPath);
  ASSERT_NE(doc, nullptr);
  for (const auto& error : doc->errors) {
    EXPECT_EQ(error.find("Duplicate node id"), std::string::npos) << error;
  }

  std::unordered_set<std::string> imageIds;
  std::vector<const pagx::Image*> images;
  for (const auto& node : doc->nodes) {
    if (node->nodeType() == pagx::NodeType::Image) {
      auto* image = static_cast<const pagx::Image*>(node.get());
      EXPECT_TRUE(imageIds.insert(image->id).second) << "duplicate Image id " << image->id;
      images.push_back(image);
    }
  }
  ASSERT_EQ(images.size(), 2u);
  EXPECT_NE(images[0], images[1]);

  std::vector<const pagx::Image*> patternTargets;
  for (const auto& node : doc->nodes) {
    if (node->nodeType() == pagx::NodeType::ImagePattern) {
      auto* pattern = static_cast<const pagx::ImagePattern*>(node.get());
      ASSERT_NE(pattern->image, nullptr);
      patternTargets.push_back(pattern->image);
    }
  }
  ASSERT_EQ(patternTargets.size(), 2u);
  EXPECT_NE(patternTargets[0], patternTargets[1]);
}

CLI_TEST(PAGXCliTest, Resolve_AddsResolvedFromComment) {
  auto pagxPath = CopyToTemp("import_node_basic.pagx", "resolve_comment.pagx");
  CopyToTemp("import_external.svg", "import_external.svg");
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve", pagxPath});
  EXPECT_EQ(ret, 0);

  // Read the output file and check for resolved-from comments.
  std::ifstream file(pagxPath);
  std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  EXPECT_NE(content.find("Resolved from: import_external.svg"), std::string::npos);
  EXPECT_NE(content.find("Resolved from: inline svg"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Resolve_LayerWithExplicitSizeScalesContent) {
  auto pagxPath = CopyToTemp("resolve_scaled_layer.pagx", "resolve_scaled_layer.pagx");
  CopyToTemp("import_external.svg", "import_external.svg");
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve", pagxPath});
  EXPECT_EQ(ret, 0);

  auto doc = pagx::PAGXImporter::FromFile(pagxPath);
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(doc->hasUnresolvedImports());

  // External SVG (48x48 viewBox) into 96x96 Layer → scale factor 2.
  ASSERT_GE(doc->layers.size(), 2u);
  auto* scaledExternal = doc->layers[0];
  EXPECT_EQ(scaledExternal->width, 96);
  EXPECT_EQ(scaledExternal->height, 96);

  // Inline SVG (24x24 viewBox) into 48x48 Layer → scale factor 2.
  auto* scaledInline = doc->layers[1];
  EXPECT_EQ(scaledInline->width, 48);
  EXPECT_EQ(scaledInline->height, 48);

  // Both layers should have content (resolved successfully).
  EXPECT_FALSE(scaledExternal->contents.empty() && scaledExternal->children.empty());
  EXPECT_FALSE(scaledInline->contents.empty() && scaledInline->children.empty());
}

CLI_TEST(PAGXCliTest, Resolve_LayerWithContentsSkipsResolve) {
  auto pagxPath = CopyToTemp("resolve_conflict_contents.pagx", "resolve_conflict_contents.pagx");
  CopyToTemp("import_external.svg", "import_external.svg");

  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve", pagxPath});
  std::cerr.rdbuf(old);

  // Conflicting Layer is counted as an error, so resolve returns non-zero.
  EXPECT_NE(ret, 0);
  auto warning = oss.str();
  EXPECT_NE(warning.find("warning"), std::string::npos);
  EXPECT_NE(warning.find("skipping resolve"), std::string::npos);

  // The import should remain unresolved because the Layer was skipped.
  auto doc = pagx::PAGXImporter::FromFile(pagxPath);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->hasUnresolvedImports());
}

CLI_TEST(PAGXCliTest, Resolve_LayerWithChildrenSkipsResolve) {
  auto pagxPath = CopyToTemp("resolve_conflict_children.pagx", "resolve_conflict_children.pagx");
  CopyToTemp("import_external.svg", "import_external.svg");

  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve", pagxPath});
  std::cerr.rdbuf(old);

  // Conflicting Layer is counted as an error, so resolve returns non-zero.
  EXPECT_NE(ret, 0);
  auto warning = oss.str();
  EXPECT_NE(warning.find("warning"), std::string::npos);
  EXPECT_NE(warning.find("skipping resolve"), std::string::npos);

  // The import should remain unresolved because the Layer was skipped.
  auto doc = pagx::PAGXImporter::FromFile(pagxPath);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->hasUnresolvedImports());
}

CLI_TEST(PAGXCliTest, Resolve_Help) {
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve", "--help"});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Resolve_HelpShort) {
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve", "-h"});
  EXPECT_EQ(ret, 0);
}

CLI_TEST(PAGXCliTest, Resolve_MissingInput) {
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve"});
  std::cerr.rdbuf(old);
  EXPECT_NE(ret, 0);
  EXPECT_NE(oss.str().find("missing input file"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Resolve_UnknownOption) {
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve", "--bogus", "in.pagx"});
  std::cerr.rdbuf(old);
  EXPECT_NE(ret, 0);
  EXPECT_NE(oss.str().find("unknown option"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Resolve_UnexpectedArgument) {
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunResolve, {"resolve", "a.pagx", "b.pagx"});
  std::cerr.rdbuf(old);
  EXPECT_NE(ret, 0);
  EXPECT_NE(oss.str().find("unexpected argument"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Resolve_WriteFailure) {
  auto pagxPath = CopyToTemp("import_node_basic.pagx", "resolve_write_fail_input.pagx");
  CopyToTemp("import_external.svg", "import_external.svg");
  auto outputPath = TempSubdir("ResolveWriteFailure.pagx");
  ExpectWriteFailure(pagx::cli::RunResolve, {"resolve", pagxPath, "-o", outputPath});
}

CLI_TEST(PAGXCliTest, Resolve_SvgFlattenTransformsOption) {
  auto pagxPath = CopyToTemp("import_node_basic.pagx", "resolve_svg_opt_input.pagx");
  CopyToTemp("import_external.svg", "import_external.svg");
  auto outputPath = TempDir() + "/resolve_svg_opt_out.pagx";
  auto ret = CallRun(pagx::cli::RunResolve,
                     {"resolve", pagxPath, "--svg-flatten-transforms", "-o", outputPath});
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(std::filesystem::exists(outputPath));
  auto doc = pagx::PAGXImporter::FromFile(outputPath);
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(doc->hasUnresolvedImports());
}

//==============================================================================
// CLI unresolved import checks
//==============================================================================

CLI_TEST(PAGXCliTest, UnresolvedImport_LayoutRejects) {
  auto pagxPath = TestResourcePath("import_node_basic.pagx");
  auto ret = CallRun(pagx::cli::RunLayout, {"layout", pagxPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, UnresolvedImport_RenderRejects) {
  auto pagxPath = TestResourcePath("import_node_basic.pagx");
  auto outputPath = TempDir() + "/unresolved_render.png";
  auto ret = CallRun(pagx::cli::RunRender, {"render", "-o", outputPath, pagxPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, UnresolvedImport_BoundsRejects) {
  auto pagxPath = TestResourcePath("import_node_basic.pagx");
  auto ret = CallRun(pagx::cli::RunBounds, {"bounds", pagxPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, UnresolvedImport_ExportRejects) {
  auto pagxPath = TestResourcePath("import_node_basic.pagx");
  auto outputPath = TempDir() + "/unresolved_export.svg";
  auto ret = CallRun(pagx::cli::RunExport, {"export", "--input", pagxPath, "--output", outputPath});
  EXPECT_NE(ret, 0);
}

CLI_TEST(PAGXCliTest, LazyInlineSvg_LayoutRenderBoundsAndExport) {
  auto inputPath = TempDir() + "/lazy_inline_svg.pagx";
  {
    std::ofstream file(inputPath);
    file << R"(<pagx version="1.0" width="40" height="40">
  <Layer id="host" width="40" height="40">
    <svg xmlns="http://www.w3.org/2000/svg" width="40" height="40">
      <rect x="0" y="0" width="20" height="20" fill="#FF0000"/>
    </svg>
  </Layer>
</pagx>)";
  }
  auto doc = pagx::PAGXImporter::FromFile(inputPath);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->hasUnresolvedImports());
  {
    StreamCapture output(std::cout);
    EXPECT_EQ(CallRun(pagx::cli::RunLayout, {"layout", inputPath}), 0);
    EXPECT_EQ(CallRun(pagx::cli::RunBounds, {"bounds", inputPath}), 0);
  }
  auto pngPath = TempDir() + "/lazy_inline_svg.png";
  EXPECT_EQ(CallRun(pagx::cli::RunRender, {"render", inputPath, "-o", pngPath}), 0);
  EXPECT_TRUE(std::filesystem::exists(pngPath));
  auto svgPath = TempDir() + "/lazy_inline_svg.svg";
  EXPECT_EQ(CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", svgPath}),
            0);
  EXPECT_FALSE(ReadTextFile(svgPath).empty());
  auto htmlPath = TempDir() + "/lazy_inline_svg.html";
  EXPECT_EQ(CallRun(pagx::cli::RunExport, {"export", "--input", inputPath, "--output", htmlPath}),
            0);
  EXPECT_FALSE(ReadTextFile(htmlPath).empty());
  auto embedPath = TempDir() + "/lazy_inline_svg_embedded.pagx";
  EXPECT_EQ(CallRun(pagx::cli::RunEmbed, {"embed", inputPath, "--skip-fonts", "-o", embedPath}), 0);
  EXPECT_EQ(ReadTextFile(embedPath).find("<svg"), std::string::npos);
  auto embedded = pagx::PAGXImporter::FromFile(embedPath);
  ASSERT_NE(embedded, nullptr);
  EXPECT_FALSE(embedded->hasUnresolvedImports());
}

CLI_TEST(PAGXCliTest, Import_ExtensionlessSourceUsesContentFormat) {
  auto inputPath = TempDir() + "/extensionless_svg_source";
  {
    std::ofstream file(inputPath, std::ios::binary);
    file << "<!-- <html> -->\r\n<svg\r\n xmlns=\"http://www.w3.org/2000/svg\" "
            "width=\"20\" height=\"20\"><rect width=\"20\" height=\"20\" "
            "fill=\"#00FF00\"/></svg>";
  }
  auto outputPath = TempDir() + "/extensionless_svg_imported.pagx";
  EXPECT_EQ(CallRun(pagx::cli::RunImport, {"import", "--input", inputPath, "--output", outputPath}),
            0);
  EXPECT_NE(ReadTextFile(outputPath).find("#00FF00"), std::string::npos);
  auto doc = pagx::PAGXImporter::FromFile(outputPath);
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(doc->hasUnresolvedImports());
}

CLI_TEST(PAGXCliTest, Embed_InlineTextAndImageAreFlattenedAndPersisted) {
  CopyResourceToTemp("resources/apitest/image_as_mask.png", "inline_embed_image.png");
  auto inputPath = TempDir() + "/inline_embed_resources.pagx";
  {
    std::ofstream file(inputPath);
    file << R"(<pagx width="100" height="100">
  <Layer width="100" height="100">
    <svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">
      <image href="inline_embed_image.png" x="0" y="0" width="20" height="20"/>
      <text x="0" y="50" font-size="24" fill="#000000">Embed</text>
    </svg>
  </Layer>
</pagx>)";
  }
  auto outputPath = TempDir() + "/inline_embed_resources_out.pagx";
  auto fontPath = ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
  EXPECT_EQ(
      CallRun(pagx::cli::RunEmbed, {"embed", inputPath, "--fallback", fontPath, "-o", outputPath}),
      0);
  auto output = ReadTextFile(outputPath);
  EXPECT_EQ(output.find("<svg"), std::string::npos);
  EXPECT_EQ(output.find("inline_embed_image.png"), std::string::npos);
  auto doc = pagx::PAGXImporter::FromFile(outputPath);
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(doc->hasUnresolvedImports());
  bool hasText = false;
  bool hasImage = false;
  for (const auto& node : doc->nodes) {
    if (node->nodeType() == pagx::NodeType::Text) {
      auto* text = static_cast<pagx::Text*>(node.get());
      hasText = true;
      EXPECT_FALSE(text->glyphRuns.empty());
      for (auto* run : text->glyphRuns) {
        EXPECT_TRUE(doc->ownsNode(run));
        EXPECT_TRUE(doc->ownsNode(run->font));
      }
    } else if (node->nodeType() == pagx::NodeType::Image) {
      auto* image = static_cast<pagx::Image*>(node.get());
      hasImage = true;
      EXPECT_TRUE(image->filePath.empty());
      EXPECT_NE(image->data, nullptr);
    }
  }
  EXPECT_TRUE(hasText);
  EXPECT_TRUE(hasImage);
}

CLI_TEST(PAGXCliTest, Resolve_ExplicitImportOverridesInlineSvg) {
  auto inputPath = TempDir() + "/explicit_import_inline.pagx";
  auto svgPath = TempDir() + "/explicit_import.svg";
  {
    std::ofstream file(svgPath);
    file << R"(<svg xmlns="http://www.w3.org/2000/svg" width="20" height="20">
  <rect width="20" height="20" fill="#00FF00"/>
</svg>)";
  }
  {
    std::ofstream file(inputPath);
    file << R"(<pagx version="1.0" width="20" height="20">
  <Layer id="host" width="20" height="20" import="explicit_import.svg">
    <svg xmlns="http://www.w3.org/2000/svg" width="20" height="20">
      <rect width="20" height="20" fill="#FF0000"/>
    </svg>
  </Layer>
</pagx>)";
  }
  auto document = pagx::PAGXImporter::FromFile(inputPath);
  ASSERT_NE(document, nullptr);
  document->applyLayout();
  auto* host = document->findNode<pagx::Layer>("host");
  ASSERT_NE(host, nullptr);
  EXPECT_EQ(host->composition, nullptr);
  EXPECT_EQ(host->externalDoc, nullptr);
  EXPECT_TRUE(document->hasUnresolvedImports());
  auto outputPath = TempDir() + "/explicit_import_flattened.pagx";
  EXPECT_EQ(CallRun(pagx::cli::RunResolve, {"resolve", inputPath, "-o", outputPath}), 0);
  auto output = ReadTextFile(outputPath);
  EXPECT_NE(output.find("#00FF00"), std::string::npos);
  EXPECT_EQ(output.find("#FF0000"), std::string::npos);
  auto flattened = pagx::PAGXImporter::FromFile(outputPath);
  ASSERT_NE(flattened, nullptr);
  EXPECT_FALSE(flattened->hasUnresolvedImports());
}

CLI_TEST(PAGXCliTest, Resolve_InlineImageEmbedHonorsBaseDirectory) {
  auto imageBaseDir = TempDir() + "/inline_image_source";
  std::filesystem::create_directories(imageBaseDir);
  auto imagePath = imageBaseDir + "/override_inline_image.png";
  std::filesystem::copy_file(ProjectPath::Absolute("resources/apitest/image_as_mask.png"),
                             imagePath, std::filesystem::copy_options::overwrite_existing);
  auto inputPath = TempDir() + "/inline_image_base.pagx";
  {
    std::ofstream file(inputPath);
    file << R"(<pagx width="20" height="20">
  <Layer width="20" height="20">
    <svg xmlns="http://www.w3.org/2000/svg" width="20" height="20">
      <image href="override_inline_image.png" width="20" height="20"/>
    </svg>
  </Layer>
</pagx>)";
  }
  auto outputPath = TempDir() + "/inline_image_base_out.pagx";
  EXPECT_EQ(CallRun(pagx::cli::RunResolve, {"resolve", inputPath, "--images", "embed",
                                            "--image-base-dir", imageBaseDir, "-o", outputPath}),
            0);
  auto doc = pagx::PAGXImporter::FromFile(outputPath);
  ASSERT_NE(doc, nullptr);
  bool embedded = false;
  for (const auto& node : doc->nodes) {
    if (node->nodeType() == pagx::NodeType::Image) {
      auto* image = static_cast<pagx::Image*>(node.get());
      EXPECT_TRUE(image->filePath.empty());
      EXPECT_NE(image->data, nullptr);
      embedded = image->data != nullptr;
    }
  }
  EXPECT_TRUE(embedded);
}

//==============================================================================
// Verify screenshot output
//==============================================================================

CLI_TEST(PAGXCliTest, LazyInlineResourcesUseTheSameDirectoryAsResolve) {
  auto directory = TempDir() + "/lazy_relative_resources";
  std::filesystem::create_directories(directory + "/assets");
  std::filesystem::copy_file(ProjectPath::Absolute("resources/apitest/image_as_mask.png"),
                             directory + "/assets/image.png",
                             std::filesystem::copy_options::overwrite_existing);
  auto inputPath = directory + "/input.pagx";
  {
    std::ofstream file(inputPath);
    file << R"(<pagx width="40" height="40">
  <Layer width="40" height="40">
    <svg xmlns="http://www.w3.org/2000/svg" width="40" height="40">
      <image href="assets/image.png" width="40" height="40"/>
    </svg>
  </Layer>
</pagx>)";
  }
  auto doc = pagx::PAGXImporter::FromFile(inputPath);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->layers.size(), 1u);
  EXPECT_EQ(doc->layers[0]->externalDoc, nullptr);
  doc->applyLayout();
  auto mounted = doc->layers[0]->externalDoc;
  ASSERT_NE(mounted, nullptr);
  EXPECT_EQ(mounted->getExternalImagePaths(),
            std::vector<std::string>({directory + "/assets/image.png"}));
  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("href=\"assets/image.png\""), std::string::npos);
  auto direct = RenderCLI({"render", inputPath});
  ASSERT_FALSE(direct.isEmpty());
  auto outputPath = TempDir() + "/lazy_relative_flattened.pagx";
  ASSERT_EQ(
      CallRun(pagx::cli::RunResolve, {"resolve", inputPath, "--images", "embed", "-o", outputPath}),
      0);
  auto resolved = RenderCLI({"render", outputPath});
  ASSERT_FALSE(resolved.isEmpty());
  ASSERT_EQ(direct.width(), resolved.width());
  ASSERT_EQ(direct.height(), resolved.height());
  float alpha = 0;
  for (int y = 0; y < direct.height(); y++) {
    for (int x = 0; x < direct.width(); x++) {
      auto expected = direct.getColor(x, y);
      auto actual = resolved.getColor(x, y);
      EXPECT_FLOAT_EQ(actual.red, expected.red);
      EXPECT_FLOAT_EQ(actual.green, expected.green);
      EXPECT_FLOAT_EQ(actual.blue, expected.blue);
      EXPECT_FLOAT_EQ(actual.alpha, expected.alpha);
      alpha += expected.alpha;
    }
  }
  EXPECT_GT(alpha, 0);
}

CLI_TEST(PAGXCliTest, FileSubDocumentInlineResourcesKeepTheirOwnDirectory) {
  auto directory = TempDir() + "/nested_relative_resources";
  std::filesystem::create_directories(directory + "/child/assets");
  auto inputPath = directory + "/input.pagx";
  {
    std::ofstream file(inputPath);
    file << "<pagx width=\"40\" height=\"40\"><Layer composition=\"child/scene.pagx\"/></pagx>";
  }
  auto doc = pagx::PAGXImporter::FromFile(inputPath);
  ASSERT_NE(doc, nullptr);
  std::string childXML = R"(<pagx width="40" height="40">
  <Layer width="40" height="40">
    <svg xmlns="http://www.w3.org/2000/svg" width="40" height="40">
      <image href="assets/image.png" width="40" height="40"/>
    </svg>
  </Layer>
</pagx>)";
  EXPECT_TRUE(doc->loadFileData("child/scene.pagx",
                                pagx::Data::MakeWithCopy(childXML.data(), childXML.size())));
  ASSERT_EQ(doc->layers.size(), 1u);
  auto child = doc->layers[0]->externalDoc;
  ASSERT_NE(child, nullptr);
  EXPECT_EQ(child->getExternalImagePaths(),
            std::vector<std::string>({directory + "/child/assets/image.png"}));
  auto* native = doc->makeNode<pagx::Image>();
  native->filePath = "/absolute/image.png";
  auto* uri = child->makeNode<pagx::Image>();
  uri->filePath = "data:image/png;base64,AA==";
  doc->applyLayout();
  EXPECT_EQ(native->filePath, "/absolute/image.png");
  EXPECT_EQ(uri->filePath, "data:image/png;base64,AA==");
}

CLI_TEST(PAGXCliTest, Verify_WritesScreenshot) {
  auto inputPath = TestResourcePath("import_node_none.pagx");
  auto pngPath = TempDir() + "/import_node_none.png";
  auto layoutPath = TempDir() + "/import_node_none.layout.xml";
  std::filesystem::remove(pngPath);
  std::filesystem::remove(layoutPath);
  auto tempPagx = CopyToTemp("import_node_none.pagx", "import_node_none.pagx");

  auto oldCwd = std::filesystem::current_path();
  std::filesystem::current_path(TempDir());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", tempPagx});
  std::filesystem::current_path(oldCwd);
  EXPECT_EQ(ret, 0);

  auto expectedPng = TempDir() + "/import_node_none.png";
  auto expectedLayout = TempDir() + "/import_node_none.layout.xml";
  EXPECT_TRUE(std::filesystem::exists(expectedPng));
  EXPECT_TRUE(std::filesystem::exists(expectedLayout));
  EXPECT_GT(std::filesystem::file_size(expectedPng), 0u);
}

// Content not centered inside a fixed-size Layer with centerX/centerY — should report.
CLI_TEST(PAGXCliTest, Layout_CenteringAsymmetryLayer) {
  auto path = TestResourcePath("verify_centering_asymmetry_layer.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("left margin") != std::string::npos);
  EXPECT_TRUE(output.find("top margin") != std::string::npos);
}

// Content not centered inside a fixed-size Group with centerX/centerY — should report.
CLI_TEST(PAGXCliTest, Layout_CenteringAsymmetryGroup) {
  auto path = TestResourcePath("verify_centering_asymmetry_group.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  EXPECT_TRUE(output.find("left margin") != std::string::npos);
  EXPECT_TRUE(output.find("top margin") != std::string::npos);
}

// Content fills the centered container — no asymmetry, should pass clean.
CLI_TEST(PAGXCliTest, Layout_CenteringAsymmetryClean) {
  auto path = TestResourcePath("verify_centering_asymmetry_clean.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("visual bounds of all contents not centered") == std::string::npos);
}

// Content-measured container with centerX/centerY — skip check, should pass clean.
CLI_TEST(PAGXCliTest, Layout_CenteringAsymmetryContentMeasured) {
  auto path = TestResourcePath("verify_centering_asymmetry_content_measured.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_TRUE(output.find("visual bounds of all contents not centered") == std::string::npos);
}

// Nested: outer Layer centered, inner child Layer contains off-center Path — recursive detection.
CLI_TEST(PAGXCliTest, Layout_CenteringAsymmetryNested) {
  auto path = TestResourcePath("verify_centering_asymmetry_nested.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", path});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 1);
  // Both outer and inner layers should report asymmetry.
  auto first = output.find("visual bounds of all contents not centered");
  EXPECT_TRUE(first != std::string::npos);
  auto second = output.find("visual bounds of all contents not centered", first + 1);
  EXPECT_TRUE(second != std::string::npos);
}

CLI_TEST(PAGXCliTest, Verify_PainterLeak) {
  auto inputPath = TestResourcePath("verify_painter_leak.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_NE(ret, 0);
  auto count = 0;
  std::string::size_type pos = 0;
  while ((pos = output.find("painter leaks geometry", pos)) != std::string::npos) {
    count++;
    pos++;
  }
  EXPECT_EQ(count, 4);
}

CLI_TEST(PAGXCliTest, Verify_PainterLeakClean) {
  auto inputPath = TestResourcePath("verify_painter_leak_clean.pagx");
  std::streambuf* old = std::cerr.rdbuf();
  std::ostringstream oss;
  std::cerr.rdbuf(oss.rdbuf());
  auto ret = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", inputPath});
  std::cerr.rdbuf(old);
  auto output = oss.str();
  EXPECT_EQ(ret, 0);
  EXPECT_EQ(output.find("painter leaks geometry"), std::string::npos);
}

//==============================================================================
// Embed tests
//==============================================================================

CLI_TEST(PAGXCliTest, Embed_LocalImagePaths) {
  auto imagePath = ProjectPath::Absolute("resources/apitest/image_as_mask.png");
  auto imageBytes = ReadBinaryTestFile(imagePath);
  ASSERT_FALSE(imageBytes.empty());
  std::vector<std::string> paths = {imagePath};
#ifdef _WIN32
  paths.push_back("\\\\?\\" + std::filesystem::path(imagePath).make_preferred().string());
#endif
  for (const auto& path : paths) {
    SCOPED_TRACE(path);
    auto document = pagx::PAGXDocument::Make(100, 100);
    ASSERT_NE(document, nullptr);
    auto* image = document->makeNode<pagx::Image>();
    image->filePath = path;
    pagx::ImageEmbedder embedder;
    ASSERT_TRUE(embedder.embed(document.get()));
    EXPECT_TRUE(image->filePath.empty());
    ASSERT_NE(image->data, nullptr);
    ASSERT_EQ(image->data->size(), imageBytes.size());
    EXPECT_EQ(memcmp(image->data->bytes(), imageBytes.data(), imageBytes.size()), 0);
  }
}

CLI_TEST(PAGXCliTest, Embed_UrlPathsRemainExternal) {
  std::vector<std::string> paths = {"http://example.invalid/image.png",
                                    "https://example.invalid/image.png",
                                    "file:///nonexistent/image.png", "data:image/png;base64,AA=="};
  for (const auto& path : paths) {
    SCOPED_TRACE(path);
    auto document = pagx::PAGXDocument::Make(100, 100);
    ASSERT_NE(document, nullptr);
    auto* image = document->makeNode<pagx::Image>();
    image->filePath = path;
    pagx::ImageEmbedder embedder;
    EXPECT_TRUE(embedder.embed(document.get()));
    EXPECT_EQ(image->filePath, path);
    EXPECT_EQ(image->data, nullptr);
  }
}

#ifdef _WIN32
CLI_TEST(PAGXCliTest, Embed_ExtendedMissingImageFails) {
  auto imagePath = ProjectPath::Absolute("resources/apitest/image_embedder_missing.png");
  imagePath = "\\\\?\\" + std::filesystem::path(imagePath).make_preferred().string();
  ASSERT_FALSE(std::filesystem::exists(imagePath));
  auto document = pagx::PAGXDocument::Make(100, 100);
  ASSERT_NE(document, nullptr);
  auto* image = document->makeNode<pagx::Image>();
  image->filePath = imagePath;
  pagx::ImageEmbedder embedder;
  EXPECT_FALSE(embedder.embed(document.get()));
  EXPECT_EQ(embedder.lastErrorPath(), imagePath);
  EXPECT_EQ(image->filePath, imagePath);
  EXPECT_EQ(image->data, nullptr);
}
#endif

CLI_TEST(PAGXCliTest, Embed_BothDefault_EmbedsFontsAndImages) {
  auto tempPagx = CopyToTemp("embed_sample.pagx", "embed_sample.pagx");
  auto tempPng = CopyResourceToTemp("resources/apitest/image_as_mask.png", "image_as_mask.png");
  auto outPagx = TempDir() + "/embed_both_out.pagx";
  // EMBED-09 implicitly covered: embed_sample.pagx references image_as_mask.png by relative path;
  // resolution happens at PAGXImporter::FromFile load time per D1.2.
  std::streambuf* oldCout = std::cout.rdbuf();
  std::ostringstream capturedOut;
  std::cout.rdbuf(capturedOut.rdbuf());
  auto ret = CallRun(pagx::cli::RunEmbed, {"embed", tempPagx, "-o", outPagx});
  std::cout.rdbuf(oldCout);
  EXPECT_EQ(ret, 0);
  EXPECT_NE(capturedOut.str().find("pagx embed: wrote"), std::string::npos);
  auto document = pagx::PAGXImporter::FromFile(outPagx);
  ASSERT_NE(document, nullptr);
  EXPECT_TRUE(document->getExternalFilePaths().empty());
  bool hasImageData = false;
  bool hasFontNode = false;
  for (auto& node : document->nodes) {
    if (node->nodeType() == pagx::NodeType::Image) {
      auto* image = static_cast<pagx::Image*>(node.get());
      if (image->data != nullptr) {
        hasImageData = true;
      }
    }
    if (node->nodeType() == pagx::NodeType::Font) {
      hasFontNode = true;
    }
  }
  EXPECT_TRUE(hasImageData);
  EXPECT_TRUE(hasFontNode);
}

CLI_TEST(PAGXCliTest, Embed_SkipFonts_ImagesOnly) {
  auto tempPagx = CopyToTemp("embed_sample.pagx", "embed_sample.pagx");
  auto tempPng = CopyResourceToTemp("resources/apitest/image_as_mask.png", "image_as_mask.png");
  auto outPagx = TempDir() + "/embed_skipfonts_out.pagx";
  auto ret = CallRun(pagx::cli::RunEmbed, {"embed", "--skip-fonts", tempPagx, "-o", outPagx});
  EXPECT_EQ(ret, 0);
  auto document = pagx::PAGXImporter::FromFile(outPagx);
  ASSERT_NE(document, nullptr);
  bool hasImageData = false;
  bool hasFontNode = false;
  for (auto& node : document->nodes) {
    if (node->nodeType() == pagx::NodeType::Image) {
      auto* image = static_cast<pagx::Image*>(node.get());
      if (image->data != nullptr) {
        hasImageData = true;
      }
    }
    if (node->nodeType() == pagx::NodeType::Font) {
      hasFontNode = true;
    }
  }
  EXPECT_TRUE(hasImageData);
  EXPECT_FALSE(hasFontNode);
}

CLI_TEST(PAGXCliTest, Embed_SkipImages_FontsOnly) {
  auto tempPagx = CopyToTemp("embed_sample.pagx", "embed_sample.pagx");
  auto tempPng = CopyResourceToTemp("resources/apitest/image_as_mask.png", "image_as_mask.png");
  auto outPagx = TempDir() + "/embed_skipimgs_out.pagx";
  auto ret = CallRun(pagx::cli::RunEmbed, {"embed", "--skip-images", tempPagx, "-o", outPagx});
  EXPECT_EQ(ret, 0);
  auto document = pagx::PAGXImporter::FromFile(outPagx);
  ASSERT_NE(document, nullptr);
  bool hasFilePath = false;
  bool hasNoImageData = true;
  bool hasFontNode = false;
  for (auto& node : document->nodes) {
    if (node->nodeType() == pagx::NodeType::Image) {
      auto* image = static_cast<pagx::Image*>(node.get());
      if (!image->filePath.empty()) {
        hasFilePath = true;
      }
      if (image->data != nullptr) {
        hasNoImageData = false;
      }
    }
    if (node->nodeType() == pagx::NodeType::Font) {
      hasFontNode = true;
    }
  }
  EXPECT_TRUE(hasFilePath);
  EXPECT_TRUE(hasNoImageData);
  EXPECT_TRUE(hasFontNode);
}

CLI_TEST(PAGXCliTest, Embed_BothSkipFlags_ExitsWithError) {
  auto tempPagx = CopyToTemp("embed_sample.pagx", "embed_sample.pagx");
  auto tempPng = CopyResourceToTemp("resources/apitest/image_as_mask.png", "image_as_mask.png");
  auto contentBefore = ReadTextFile(tempPagx);
  std::streambuf* oldCerr = std::cerr.rdbuf();
  std::ostringstream capturedErr;
  std::cerr.rdbuf(capturedErr.rdbuf());
  auto ret = CallRun(pagx::cli::RunEmbed, {"embed", "--skip-fonts", "--skip-images", tempPagx});
  std::cerr.rdbuf(oldCerr);
  EXPECT_EQ(ret, 1);
  EXPECT_NE(capturedErr.str().find("pagx embed: --skip-fonts and --skip-images cannot both be set"),
            std::string::npos);
  auto contentAfter = ReadTextFile(tempPagx);
  EXPECT_EQ(contentBefore, contentAfter);
}

CLI_TEST(PAGXCliTest, Embed_FontFile_AutoRegistersAndEmbeds) {
  auto tempPagx = CopyToTemp("embed_font_file.pagx", "embed_font_file.pagx", "embed_fontfile_auto");
  CopyResourceToTemp("resources/font/NotoSansSC-Regular.otf", "NotoSansSC-Regular.otf",
                     "embed_fontfile_auto");
  auto outPagx = TempDir() + "/embed_fontfile_out.pagx";
  StreamCapture outCapture(std::cout);
  auto ret = CallRun(pagx::cli::RunEmbed, {"embed", tempPagx, "-o", outPagx});
  EXPECT_EQ(ret, 0);
  EXPECT_NE(outCapture.str().find("pagx embed: wrote"), std::string::npos);
  auto document = pagx::PAGXImporter::FromFile(outPagx);
  ASSERT_NE(document, nullptr);
  bool hasFileFont = false;
  bool hasEmbedFont = false;
  for (auto& node : document->nodes) {
    if (node->nodeType() == pagx::NodeType::Font) {
      auto* font = static_cast<pagx::Font*>(node.get());
      if (!font->file.empty()) {
        hasFileFont = true;
        EXPECT_TRUE(font->id == "noto");
        // fileOriginal should be preserved; the resolved absolute path must not be written out.
        EXPECT_EQ(font->fileOriginal, "NotoSansSC-Regular.otf")
            << "fileOriginal should retain the verbatim relative path from the source XML";
      }
      if (font->id.find("__embed_font_") == 0) {
        hasEmbedFont = true;
      }
    }
  }
  EXPECT_TRUE(hasFileFont);
  EXPECT_TRUE(hasEmbedFont);
}

CLI_TEST(PAGXCliTest, Embed_FileFlag_RejectedAsUnknown) {
  auto tempPagx = CopyToTemp("embed_sample.pagx", "embed_sample.pagx");
  StreamCapture errCapture(std::cerr);
  auto ret = CallRun(pagx::cli::RunEmbed, {"embed", "--file", "font.ttf", tempPagx});
  EXPECT_EQ(ret, 1);
  EXPECT_NE(errCapture.str().find("pagx embed: unknown option"), std::string::npos);
}

CLI_TEST(PAGXCliTest, Embed_FontFileImport_RoundTrips) {
  // Import a PAGX with Font(file) — verify file path survives import without existence check
  // (D-05: no file existence check during import).
  auto path = TestResourcePath("embed_font_file.pagx");
  auto document = pagx::PAGXImporter::FromFile(path);
  ASSERT_NE(document, nullptr);
  bool foundFileFont = false;
  for (auto& node : document->nodes) {
    if (node->nodeType() == pagx::NodeType::Font) {
      auto* font = static_cast<pagx::Font*>(node.get());
      if (!font->file.empty()) {
        foundFileFont = true;
        EXPECT_NE(font->file.find("NotoSansSC-Regular"), std::string::npos)
            << "Font::file should contain the resolved font filename";
      }
    }
  }
  EXPECT_TRUE(foundFileFont);
}

CLI_TEST(PAGXCliTest, Embed_MissingFontFile_FailsLoud) {
  auto tempPagx = CopyToTemp("embed_font_file.pagx", "embed_font_file.pagx");
  auto content = ReadTextFile(tempPagx);
  auto pos = content.find("NotoSansSC-Regular.otf");
  ASSERT_NE(pos, std::string::npos);
  content.replace(pos, std::strlen("NotoSansSC-Regular.otf"), "nonexistent_font.otf");
  std::ofstream out(tempPagx);
  out << content;
  out.close();
  auto outPagx = TempDir() + "/embed_missing_font_out.pagx";
  StreamCapture errCapture(std::cerr);
  auto ret = CallRun(pagx::cli::RunEmbed, {"embed", tempPagx, "-o", outPagx});
  EXPECT_EQ(ret, 1);
  EXPECT_NE(errCapture.str().find("pagx embed: failed to load font '"), std::string::npos);
  EXPECT_FALSE(std::filesystem::exists(outPagx));
}

CLI_TEST(PAGXCliTest, Embed_FontFile_ReembedPreservesNode) {
  auto tempDir = TempSubdir("embed_reembed");
  auto tempPagx = CopyToTemp("embed_font_file.pagx", "embed_font_file.pagx", "embed_reembed");
  CopyResourceToTemp("resources/font/NotoSansSC-Regular.otf", "NotoSansSC-Regular.otf",
                     "embed_reembed");
  // The font reference stays relative, so the re-embed pass resolves it against the input file's
  // directory. Keep the intermediate files next to the copied font.
  auto pass1 = tempDir + "/embed_reembed_pass1.pagx";
  auto pass2 = tempDir + "/embed_reembed_pass2.pagx";
  auto ret1 = CallRun(pagx::cli::RunEmbed, {"embed", tempPagx, "-o", pass1});
  EXPECT_EQ(ret1, 0);
  auto ret2 = CallRun(pagx::cli::RunEmbed, {"embed", pass1, "-o", pass2});
  EXPECT_EQ(ret2, 0);
  auto doc2 = pagx::PAGXImporter::FromFile(pass2);
  ASSERT_NE(doc2, nullptr);
  bool hasFileFont = false;
  for (auto& node : doc2->nodes) {
    if (node->nodeType() == pagx::NodeType::Font) {
      auto* font = static_cast<pagx::Font*>(node.get());
      if (!font->file.empty()) {
        hasFileFont = true;
        EXPECT_TRUE(font->id == "noto");
        // fileOriginal must survive the second embed round-trip unchanged.
        EXPECT_EQ(font->fileOriginal, "NotoSansSC-Regular.otf")
            << "fileOriginal must not become absolute after a second embed round-trip";
      }
    }
  }
  EXPECT_TRUE(hasFileFont);
}

CLI_TEST(PAGXCliTest, Embed_AlreadyEmbeddedImage_IsNoOp) {
  auto tempPagx = CopyToTemp("embed_sample.pagx", "embed_sample.pagx");
  auto tempPng = CopyResourceToTemp("resources/apitest/image_as_mask.png", "image_as_mask.png");
  auto out1 = TempDir() + "/embed_idempot_pass1.pagx";
  auto out2 = TempDir() + "/embed_idempot_pass2.pagx";
  auto ret1 = CallRun(pagx::cli::RunEmbed, {"embed", tempPagx, "-o", out1});
  EXPECT_EQ(ret1, 0);
  auto ret2 = CallRun(pagx::cli::RunEmbed, {"embed", out1, "-o", out2});
  EXPECT_EQ(ret2, 0);
  EXPECT_EQ(ReadTextFile(out1), ReadTextFile(out2));
}

CLI_TEST(PAGXCliTest, Embed_MissingImage_FailsLoud) {
  auto tempPagx = CopyToTemp("embed_sample.pagx", "embed_missing.pagx");
  auto content = ReadTextFile(tempPagx);
  auto pos = content.find("image_as_mask.png");
  ASSERT_NE(pos, std::string::npos);
  content.replace(pos, strlen("image_as_mask.png"), "missing.png");
  std::ofstream out(tempPagx);
  out << content;
  out.close();
  auto outPagx = TempDir() + "/embed_missing_out.pagx";
  std::streambuf* oldCerr = std::cerr.rdbuf();
  std::ostringstream capturedErr;
  std::cerr.rdbuf(capturedErr.rdbuf());
  auto ret = CallRun(pagx::cli::RunEmbed, {"embed", tempPagx, "-o", outPagx});
  std::cerr.rdbuf(oldCerr);
  EXPECT_EQ(ret, 1);
  EXPECT_NE(capturedErr.str().find("pagx embed: failed to load image '"), std::string::npos);
  EXPECT_FALSE(std::filesystem::exists(outPagx));
}

CLI_TEST(PAGXCliTest, Embed_UrlImageSource_NotInlinedAndSucceeds) {
  auto tempPagx = CopyToTemp("embed_url_image.pagx", "embed_url_image.pagx");
  CopyResourceToTemp("resources/apitest/image_as_mask.png", "image_as_mask.png");

  // getExternalFilePaths() is host-facing and returns all external paths including URL sources.
  auto document = pagx::PAGXImporter::FromFile(tempPagx);
  ASSERT_NE(document, nullptr);
  EXPECT_EQ(document->getExternalFilePaths().size(), 3u);

  // getExternalImagePaths() excludes URL-scheme paths; only the local image is returned.
  auto imagePaths = document->getExternalImagePaths();
  ASSERT_EQ(imagePaths.size(), 1u);
  EXPECT_NE(imagePaths.front().find("image_as_mask.png"), std::string::npos);

  auto outPagx = TempDir() + "/embed_url_out.pagx";
  std::streambuf* oldCout = std::cout.rdbuf();
  std::ostringstream capturedOut;
  std::cout.rdbuf(capturedOut.rdbuf());
  auto ret = CallRun(pagx::cli::RunEmbed, {"embed", tempPagx, "-o", outPagx});
  std::cout.rdbuf(oldCout);
  EXPECT_EQ(ret, 0);
  EXPECT_NE(capturedOut.str().find("pagx embed: wrote"), std::string::npos);

  auto result = pagx::PAGXImporter::FromFile(outPagx);
  ASSERT_NE(result, nullptr);
  bool hasLocalImageData = false;
  bool hasHttpsUrlPreserved = false;
  bool hasFileUrlPreserved = false;
  for (auto& node : result->nodes) {
    if (node->nodeType() == pagx::NodeType::Image) {
      auto* image = static_cast<pagx::Image*>(node.get());
      if (image->data != nullptr) {
        hasLocalImageData = true;
      }
      if (image->filePath.find("https://") == 0) {
        hasHttpsUrlPreserved = true;
      }
      if (image->filePath.find("file://") == 0) {
        hasFileUrlPreserved = true;
      }
    }
  }
  EXPECT_TRUE(hasLocalImageData);
  EXPECT_TRUE(hasHttpsUrlPreserved);
  EXPECT_TRUE(hasFileUrlPreserved);
}

CLI_TEST(PAGXCliTest, Embed_Success_PrintsWroteAndExitsZero) {
  auto tempPagx = CopyToTemp("embed_sample.pagx", "embed_sample.pagx");
  auto tempPng = CopyResourceToTemp("resources/apitest/image_as_mask.png", "image_as_mask.png");
  auto outPagx = TempDir() + "/embed_success_out.pagx";
  std::streambuf* oldCout = std::cout.rdbuf();
  std::ostringstream capturedOut;
  std::cout.rdbuf(capturedOut.rdbuf());
  auto ret = CallRun(pagx::cli::RunEmbed, {"embed", tempPagx, "-o", outPagx});
  std::cout.rdbuf(oldCout);
  EXPECT_EQ(ret, 0);
  auto output = capturedOut.str();
  EXPECT_NE(output.find("pagx embed: wrote"), std::string::npos);
  EXPECT_NE(output.find(outPagx), std::string::npos);
}

CLI_TEST(PAGXCliTest, Embed_Usage_NoInputErrors_HelpPrints) {
  std::streambuf* oldCerr = std::cerr.rdbuf();
  std::ostringstream capturedErr;
  std::cerr.rdbuf(capturedErr.rdbuf());
  auto ret = CallRun(pagx::cli::RunEmbed, {"embed"});
  std::cerr.rdbuf(oldCerr);
  EXPECT_EQ(ret, 1);
  EXPECT_NE(capturedErr.str().find("pagx embed: missing input file"), std::string::npos);

  std::streambuf* oldCout = std::cout.rdbuf();
  std::ostringstream capturedOut;
  std::cout.rdbuf(capturedOut.rdbuf());
  auto helpRet = CallRun(pagx::cli::RunEmbed, {"embed", "--help"});
  std::cout.rdbuf(oldCout);
  EXPECT_EQ(helpRet, 0);
  auto helpOutput = capturedOut.str();
  EXPECT_NE(helpOutput.find("Usage: pagx embed"), std::string::npos);
  EXPECT_NE(helpOutput.find("--skip-fonts"), std::string::npos);
  EXPECT_NE(helpOutput.find("--skip-images"), std::string::npos);
}

}  // namespace pag
