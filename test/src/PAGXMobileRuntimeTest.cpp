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
//  Unless required by applicable law or agreed to in writing, software distributed under the
//  license is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. see the license for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include "base/PAGTest.h"
#include "pagx/FontConfig.h"
#include "pagx/PAGExporter.h"
#include "pagx/PAGFont.h"
#include "pagx/PAGImporter.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/TextLayout.h"
#include "pagx/nodes/Text.h"
#include "tgfx/core/Typeface.h"
#include "utils/ProjectPath.h"
#include "utils/TestDir.h"

// The process-wide font registry and the system font lookup are src-internal. Tests include them
// to check that a registration reaches documents laid out without their own FontConfig, and to
// find the installed face of a TTC collection instead of hard-coding its index.
#include "pagx/GlobalFontRegistry.h"
#include "pagx/SystemFonts.h"

namespace pag {

namespace {

std::string SamplePath(const std::string& name) {
  return ProjectPath::Absolute("resources/pagx/mobile_runtime/" + name);
}

std::string SampleFontPath() {
  return ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
}

std::string OutputPath(const std::string& name) {
  auto dir = TestDir::GetRoot() + "/out/PAGXMobileRuntimeTest";
  std::filesystem::create_directories(dir);
  return dir + "/" + name;
}

std::vector<uint8_t> ReadFileBytes(const std::string& path) {
  std::ifstream stream(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

std::shared_ptr<pagx::PAGXDocument> LoadSample(const std::string& name) {
  return pagx::PAGXImporter::FromFile(SamplePath(name));
}

void LayoutWithSampleFont(pagx::PAGXDocument* document) {
  auto typeface = tgfx::Typeface::MakeFromPath(SampleFontPath(), 0);
  if (typeface == nullptr) {
    return;
  }
  pagx::FontConfig fontConfig = {};
  fontConfig.registerFont(SampleFontPath(), 0, typeface->fontFamily(), typeface->fontStyle());
  document->applyLayout(&fontConfig);
}

// One glyph of a typeset Text, in the coordinates of its TextBox.
struct PlacedGlyph {
  tgfx::GlyphID glyphID = 0;
  std::string typeface = {};
  float fontSize = 0;
  float x = 0;
  float y = 0;
};

std::string TypefaceName(const std::shared_ptr<tgfx::Typeface>& typeface) {
  return typeface != nullptr ? typeface->fontFamily() + " " + typeface->fontStyle() : "";
}

std::vector<PlacedGlyph> PlacedGlyphs(const pagx::Text* text) {
  std::vector<PlacedGlyph> glyphs = {};
  if (text == nullptr || text->glyphData == nullptr) {
    return glyphs;
  }
  for (const auto& run : text->glyphData->layoutRuns) {
    auto typeface = TypefaceName(run.font.getTypeface());
    for (size_t i = 0; i < run.glyphs.size(); i++) {
      glyphs.push_back(
          {run.glyphs[i], typeface, run.font.getSize(), run.positions[i].x, run.positions[i].y});
    }
  }
  return glyphs;
}

std::vector<PlacedGlyph> PlacedGlyphs(const pagx::PAGXDocument* document,
                                      const std::string& textId) {
  return PlacedGlyphs(document->findNode<pagx::Text>(textId));
}

testing::AssertionResult SameGlyphs(const std::vector<PlacedGlyph>& actual,
                                    const std::vector<PlacedGlyph>& expected) {
  if (actual.size() != expected.size()) {
    return testing::AssertionFailure() << actual.size() << " glyphs instead of " << expected.size();
  }
  for (size_t i = 0; i < expected.size(); i++) {
    const auto& a = actual[i];
    const auto& e = expected[i];
    if (a.glyphID != e.glyphID || a.typeface != e.typeface || a.fontSize != e.fontSize ||
        a.x != e.x || a.y != e.y) {
      return testing::AssertionFailure()
             << "glyph " << i << " is " << a.glyphID << " of " << a.typeface << " " << a.fontSize
             << " at (" << a.x << ", " << a.y << "), expected " << e.glyphID << " of " << e.typeface
             << " " << e.fontSize << " at (" << e.x << ", " << e.y << ")";
    }
  }
  return testing::AssertionSuccess();
}

}  // namespace

/**
 * Test case: a PAG v4 binary loaded from memory decodes to the same document as the file loader,
 * including its text, image and composition content, reports the same format and tag level, and
 * does not alias the caller's buffer. Invalid memory inputs are rejected like invalid files.
 */
PAGX_TEST(PAGXMobileRuntimeTest, load_pag_bytes) {
  auto document = LoadSample("load_pag_bytes.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  LayoutWithSampleFont(document.get());

  auto pagPath = OutputPath("load_pag_bytes.pag");
  auto exportResult = pagx::PAGExporter::ExportToPAG(document, pagPath);
  ASSERT_TRUE(exportResult.success);
  auto bytes = ReadFileBytes(pagPath);
  ASSERT_GE(bytes.size(), 16u);

  pagx::PAGImportResult shortResult = {};
  EXPECT_EQ(pagx::PAGImporter::LoadFromPAG(bytes.data(), 15, &shortResult), nullptr);
  EXPECT_FALSE(shortResult.error.empty());
  pagx::PAGImportResult nullResult = {};
  EXPECT_EQ(pagx::PAGImporter::LoadFromPAG(nullptr, 0, &nullResult), nullptr);
  EXPECT_FALSE(nullResult.error.empty());

  pagx::PAGImportResult fileResult = {};
  auto fileDocument = pagx::PAGImporter::LoadFromPAG(pagPath, &fileResult);
  ASSERT_TRUE(fileDocument != nullptr) << fileResult.error;
  EXPECT_TRUE(fileResult.success);
  EXPECT_EQ(fileResult.format, pagx::PAGFormat::PAGv4);

  pagx::PAGImportResult memoryResult = {};
  auto memoryDocument = pagx::PAGImporter::LoadFromPAG(bytes.data(), bytes.size(), &memoryResult);
  ASSERT_TRUE(memoryDocument != nullptr) << memoryResult.error;
  EXPECT_TRUE(memoryResult.success);
  EXPECT_EQ(memoryResult.format, fileResult.format);
  EXPECT_EQ(memoryResult.tagLevel, fileResult.tagLevel);

  auto memoryXML = pagx::PAGXExporter::ToXML(*memoryDocument);
  EXPECT_EQ(memoryXML, pagx::PAGXExporter::ToXML(*fileDocument));

  // The bytes are copied, so overwriting the caller's buffer leaves the document intact.
  std::fill(bytes.begin(), bytes.end(), static_cast<uint8_t>(0));
  EXPECT_EQ(pagx::PAGXExporter::ToXML(*memoryDocument), memoryXML);
}

/**
 * Test case: registering one face of a TTC collection under an explicit key makes text that asks
 * for that key typeset with the registered face, matching the result of registering the same face
 * by the names inside the file. The in-memory overload registers the same face.
 */
PAGX_TEST(PAGXMobileRuntimeTest, register_ttc_face) {
  auto semiboldLocation = pagx::SystemFonts::FindFont("PingFang SC", "Semibold");
  if (semiboldLocation.path.empty()) {
    GTEST_SKIP() << "PingFang SC Semibold is not installed";
  }
  auto semiboldFace =
      tgfx::Typeface::MakeFromPath(semiboldLocation.path, semiboldLocation.ttcIndex);
  ASSERT_TRUE(semiboldFace != nullptr);
  auto regularLocation = pagx::SystemFonts::FindFont("PingFang SC", "Regular");
  ASSERT_FALSE(regularLocation.path.empty());
  auto regularFace = tgfx::Typeface::MakeFromPath(regularLocation.path, regularLocation.ttcIndex);
  ASSERT_TRUE(regularFace != nullptr);
  ASSERT_NE(semiboldFace->fontStyle(), regularFace->fontStyle());

  pagx::GlobalFontRegistry::ResetForTesting();
  EXPECT_FALSE(pagx::PAGFont::RegisterFont("", 0, "PingFang SC", "Semibold"));
  EXPECT_FALSE(pagx::PAGFont::RegisterFont("/tmp/definitely_missing_font.ttc", 0, "PingFang SC",
                                           "Semibold"));
  EXPECT_TRUE(pagx::PAGFont::RegisterFont(semiboldLocation.path, semiboldLocation.ttcIndex,
                                          "PingFang SC", "Semibold"));

  auto document = LoadSample("ttc_face.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  document->applyLayout();
  auto semiboldGlyphs = PlacedGlyphs(document.get(), "semibold");
  ASSERT_FALSE(semiboldGlyphs.empty());
  auto expectedTypeface = TypefaceName(semiboldFace);
  for (const auto& glyph : semiboldGlyphs) {
    EXPECT_EQ(glyph.typeface, expectedTypeface);
  }

  // Registering the same face by the names inside the file typesets the text identically.
  auto fileKeyDocument = LoadSample("ttc_face.pagx");
  ASSERT_TRUE(fileKeyDocument != nullptr);
  pagx::FontConfig fileKeyConfig = {};
  fileKeyConfig.registerFont(semiboldLocation.path, semiboldLocation.ttcIndex);
  fileKeyDocument->applyLayout(&fileKeyConfig);
  EXPECT_TRUE(SameGlyphs(PlacedGlyphs(fileKeyDocument.get(), "semibold"), semiboldGlyphs));

  // The in-memory overload registers the same face.
  auto bytes = ReadFileBytes(semiboldLocation.path);
  ASSERT_FALSE(bytes.empty());
  pagx::GlobalFontRegistry::ResetForTesting();
  EXPECT_TRUE(pagx::PAGFont::RegisterFont(bytes.data(), bytes.size(), semiboldLocation.ttcIndex,
                                          "PingFang SC", "Semibold"));
  auto bytesDocument = LoadSample("ttc_face.pagx");
  ASSERT_TRUE(bytesDocument != nullptr);
  bytesDocument->applyLayout();
  EXPECT_TRUE(SameGlyphs(PlacedGlyphs(bytesDocument.get(), "semibold"), semiboldGlyphs));

  pagx::GlobalFontRegistry::ResetForTesting();
}

}  // namespace pag
