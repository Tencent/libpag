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
#include <iostream>
#include <iterator>
#include <sstream>
#include "base/PAGTest.h"
#include "cli/CommandRender.h"
#include "cli/CommandVerify.h"
#include "pagx/FontConfig.h"
#include "pagx/PAGExporter.h"
#include "pagx/PAGImporter.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/TextLayout.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/types/Overflow.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/Typeface.h"
#include "utils/Baseline.h"
#include "utils/PAGXTestUtils.h"
#include "utils/ProjectPath.h"
#include "utils/TestDir.h"

namespace pag {

static constexpr tgfx::Unichar ELLIPSIS_CHAR = 0x2026;

static std::string SamplePath(const std::string& name) {
  return ProjectPath::Absolute("resources/pagx/text_ellipsis/" + name);
}

static std::string FontPath() {
  return ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
}

static std::shared_ptr<tgfx::Typeface> SampleTypeface() {
  static auto typeface = tgfx::Typeface::MakeFromPath(FontPath());
  return typeface;
}

static tgfx::GlyphID EllipsisGlyphID() {
  return SampleTypeface()->getGlyphID(ELLIPSIS_CHAR);
}

static void LayoutWithSampleFont(pagx::PAGXDocument* document) {
  auto typeface = SampleTypeface();
  pagx::FontConfig fontConfig = {};
  fontConfig.registerFont(FontPath(), 0, typeface->fontFamily(), typeface->fontStyle());
  document->applyLayout(&fontConfig);
}

static std::shared_ptr<pagx::PAGXDocument> LoadSample(const std::string& name) {
  auto document = pagx::PAGXImporter::FromFile(SamplePath(name));
  if (document != nullptr) {
    LayoutWithSampleFont(document.get());
  }
  return document;
}

static std::string TypefaceName(const std::shared_ptr<tgfx::Typeface>& typeface) {
  return typeface != nullptr ? typeface->fontFamily() + " " + typeface->fontStyle() : "";
}

// One glyph of a typeset Text, in the coordinates of its TextBox. Every layout pass registers the
// font anew, so the typeface is told apart by name rather than by instance.
struct PlacedGlyph {
  tgfx::GlyphID glyphID = 0;
  std::string typeface = {};
  float x = 0;
  float y = 0;
};

static std::vector<PlacedGlyph> PlacedGlyphs(const pagx::Text* text) {
  std::vector<PlacedGlyph> glyphs = {};
  if (text == nullptr || text->glyphData == nullptr) {
    return glyphs;
  }
  for (const auto& run : text->glyphData->layoutRuns) {
    auto typeface = TypefaceName(run.font.getTypeface());
    for (size_t i = 0; i < run.glyphs.size(); i++) {
      glyphs.push_back({run.glyphs[i], typeface, run.positions[i].x, run.positions[i].y});
    }
  }
  return glyphs;
}

static std::vector<PlacedGlyph> PlacedGlyphs(const pagx::PAGXDocument* document,
                                             const std::string& textId) {
  return PlacedGlyphs(document->findNode<pagx::Text>(textId));
}

// Splits glyphs into lines by their baseline, in typesetting order.
static std::vector<std::vector<PlacedGlyph>> GlyphLines(const std::vector<PlacedGlyph>& glyphs) {
  std::vector<std::vector<PlacedGlyph>> lines = {};
  for (const auto& glyph : glyphs) {
    if (lines.empty() || lines.back().back().y != glyph.y) {
      lines.emplace_back();
    }
    lines.back().push_back(glyph);
  }
  return lines;
}

static size_t CountGlyph(const std::vector<PlacedGlyph>& glyphs, tgfx::GlyphID glyphID) {
  size_t count = 0;
  for (const auto& glyph : glyphs) {
    if (glyph.glyphID == glyphID) {
      count++;
    }
  }
  return count;
}

// Compares the first count glyphs exactly: the same glyph of the same typeface at the same place.
static testing::AssertionResult SameGlyphs(const std::vector<PlacedGlyph>& actual,
                                           const std::vector<PlacedGlyph>& expected, size_t count) {
  if (actual.size() < count || expected.size() < count) {
    return testing::AssertionFailure() << "only " << actual.size() << " and " << expected.size()
                                       << " glyphs, " << count << " compared";
  }
  for (size_t i = 0; i < count; i++) {
    const auto& a = actual[i];
    const auto& e = expected[i];
    if (a.glyphID != e.glyphID || a.typeface != e.typeface || a.x != e.x || a.y != e.y) {
      return testing::AssertionFailure()
             << "glyph " << i << " is " << a.glyphID << " of " << a.typeface << " at (" << a.x
             << ", " << a.y << "), expected " << e.glyphID << " of " << e.typeface << " at (" << e.x
             << ", " << e.y << ")";
    }
  }
  return testing::AssertionSuccess();
}

static testing::AssertionResult SameGlyphs(const std::vector<PlacedGlyph>& actual,
                                           const std::vector<PlacedGlyph>& expected) {
  if (actual.size() != expected.size()) {
    return testing::AssertionFailure() << actual.size() << " glyphs instead of " << expected.size();
  }
  return SameGlyphs(actual, expected, expected.size());
}

static float RightEdge(const pagx::Text* text) {
  return text->textBounds.x + text->textBounds.width;
}

static tgfx::Bitmap RenderSample(const std::string& name) {
  std::vector<std::string> args = {"render", "--font", FontPath(), SamplePath(name)};
  std::vector<char*> argv = {};
  for (auto& arg : args) {
    argv.push_back(arg.data());
  }
  return pagx::cli::RenderToBitmap(static_cast<int>(argv.size()), argv.data());
}

// Returns true when any pixel in the inclusive rectangle is not fully transparent.
static bool HasInk(const tgfx::Bitmap& bitmap, int left, int top, int right, int bottom) {
  for (int y = top; y <= bottom; y++) {
    for (int x = left; x <= right; x++) {
      if (bitmap.getColor(x, y).alpha > 0.0f) {
        return true;
      }
    }
  }
  return false;
}

struct CommandOutput {
  int exitCode = 0;
  std::string text = {};
};

static CommandOutput VerifySample(const std::string& name) {
  std::streambuf* oldBuffer = std::cerr.rdbuf();
  std::ostringstream captured;
  std::cerr.rdbuf(captured.rdbuf());
  CommandOutput output = {};
  output.exitCode =
      CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout", SamplePath(name)});
  std::cerr.rdbuf(oldBuffer);
  output.text = captured.str();
  return output;
}

static CommandOutput VerifySampleJson(const std::string& name) {
  std::streambuf* oldOut = std::cout.rdbuf();
  std::streambuf* oldErr = std::cerr.rdbuf();
  std::ostringstream capturedOut;
  std::ostringstream capturedErr;
  std::cout.rdbuf(capturedOut.rdbuf());
  std::cerr.rdbuf(capturedErr.rdbuf());
  CommandOutput output = {};
  output.exitCode = CallRun(pagx::cli::RunVerify, {"verify", "--skip-render", "--skip-layout",
                                                   "--json", SamplePath(name)});
  std::cout.rdbuf(oldOut);
  std::cerr.rdbuf(oldErr);
  output.text = capturedOut.str();
  return output;
}

static size_t CountOccurrences(const std::string& text, const std::string& pattern) {
  size_t count = 0;
  for (auto pos = text.find(pattern); pos != std::string::npos;
       pos = text.find(pattern, pos + pattern.size())) {
    count++;
  }
  return count;
}

static std::string OutputPath(const std::string& name) {
  auto dir = TestDir::GetRoot() + "/out/PAGXTextEllipsisTest";
  std::filesystem::create_directories(dir);
  return dir + "/" + name;
}

static std::vector<uint8_t> ReadFileBytes(const std::string& path) {
  std::ifstream stream(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

static bool WriteFileBytes(const std::string& path, const std::vector<uint8_t>& bytes) {
  std::ofstream stream(path, std::ios::binary);
  stream.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
  return stream.good();
}

// Decoded binaries keep no ids on text nodes, so their boxes are found by position.
static pagx::TextBox* FirstTextBox(const pagx::PAGXDocument* document) {
  for (auto* layer : document->layers) {
    for (auto* element : layer->contents) {
      if (element->nodeType() == pagx::NodeType::TextBox) {
        return static_cast<pagx::TextBox*>(element);
      }
    }
  }
  return nullptr;
}

static pagx::Text* FirstText(const pagx::TextBox* textBox) {
  for (auto* element : textBox->elements) {
    if (element->nodeType() == pagx::NodeType::Text) {
      return static_cast<pagx::Text*>(element);
    }
  }
  return nullptr;
}

/**
 * Test case: a line that fits its box typesets exactly as with overflow="visible", with or without
 * word wrapping, and still does when the box is exactly as wide as the line. One pixel less and
 * the line ends with an ellipsis.
 */
PAGX_TEST(PAGXTextEllipsisTest, single_line_fit) {
  auto document = LoadSample("single_line_fit.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto ellipsisID = EllipsisGlyphID();
  ASSERT_NE(ellipsisID, 0);

  auto visible = PlacedGlyphs(document.get(), "visible");
  ASSERT_EQ(visible.size(), 11u);
  EXPECT_EQ(CountGlyph(visible, ellipsisID), 0u);
  EXPECT_TRUE(SameGlyphs(PlacedGlyphs(document.get(), "fit"), visible));
  EXPECT_TRUE(SameGlyphs(PlacedGlyphs(document.get(), "wrap"), visible));
  auto* fit = document->findNode<pagx::Text>("fit");
  auto* visibleText = document->findNode<pagx::Text>("visible");
  ASSERT_TRUE(fit != nullptr && visibleText != nullptr);
  EXPECT_EQ(RightEdge(fit), RightEdge(visibleText));

  // A content-sized box measures the line, so a box set to that width holds it exactly.
  auto* autoBox = document->findNode<pagx::TextBox>("autoBox");
  auto* fitBox = document->findNode<pagx::TextBox>("fitBox");
  ASSERT_TRUE(autoBox != nullptr && fitBox != nullptr);
  auto lineWidth = autoBox->layoutBounds().width;
  ASSERT_GT(lineWidth, 100.0f);
  ASSERT_LT(lineWidth, 200.0f);
  fitBox->width = lineWidth;
  LayoutWithSampleFont(document.get());
  EXPECT_TRUE(SameGlyphs(PlacedGlyphs(fit), visible));

  fitBox->width = lineWidth - 1;
  LayoutWithSampleFont(document.get());
  auto narrowed = PlacedGlyphs(fit);
  ASSERT_FALSE(narrowed.empty());
  EXPECT_EQ(narrowed.back().glyphID, ellipsisID);
  EXPECT_LE(RightEdge(fit), lineWidth - 1);
}

/**
 * Test case: a line wider than its box keeps the longest prefix of whole clusters that leaves room
 * for the font's U+2026 glyph, laid out exactly as without truncation, and nothing of it reaches
 * past the box. A box narrower than the ellipsis shows the ellipsis alone. Without word wrapping
 * every line of the text is checked on its own; wrapped lines are never cut one by one.
 */
PAGX_TEST(PAGXTextEllipsisTest, single_line_cut) {
  auto document = LoadSample("single_line_cut.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto ellipsisID = EllipsisGlyphID();
  ASSERT_NE(ellipsisID, 0);

  auto* cutText = document->findNode<pagx::Text>("cut");
  auto* visibleText = document->findNode<pagx::Text>("visible");
  ASSERT_TRUE(cutText != nullptr && visibleText != nullptr);
  auto cut = PlacedGlyphs(cutText);
  auto visible = PlacedGlyphs(visibleText);
  ASSERT_EQ(visible.size(), 43u);
  ASSERT_GT(RightEdge(visibleText), 130.0f);
  ASSERT_GE(cut.size(), 2u);
  EXPECT_EQ(cut.back().glyphID, ellipsisID);
  EXPECT_EQ(cut.back().typeface, TypefaceName(SampleTypeface()));
  EXPECT_EQ(CountGlyph(cut, ellipsisID), 1u);
  auto kept = cut.size() - 1;
  ASSERT_LT(kept + 1, visible.size());
  EXPECT_TRUE(SameGlyphs(cut, visible, kept));
  // The ellipsis takes the place of the first glyph cut off.
  EXPECT_EQ(cut.back().x, visible[kept].x);
  EXPECT_EQ(cut.back().y, visible[kept].y);
  // The line ends inside the box, and keeping one more glyph would push it out.
  auto right = RightEdge(cutText);
  EXPECT_LE(right, 130.0f);
  auto ellipsisAdvance = right - cut.back().x;
  EXPECT_GT(ellipsisAdvance, 0.0f);
  EXPECT_GT(visible[kept + 1].x + ellipsisAdvance, 130.0f);

  // A box narrower than the ellipsis shows only the ellipsis, even though it sticks out.
  auto* narrowText = document->findNode<pagx::Text>("narrow");
  auto narrow = PlacedGlyphs(narrowText);
  ASSERT_EQ(narrow.size(), 1u);
  EXPECT_EQ(narrow[0].glyphID, ellipsisID);
  EXPECT_EQ(narrow[0].x, 0.0f);
  EXPECT_GT(RightEdge(narrowText), 10.0f);

  // Ideographs and the ellipsis are one em wide each: five of them and the ellipsis fill 120.
  auto* cjkText = document->findNode<pagx::Text>("cjk");
  auto cjk = PlacedGlyphs(cjkText);
  ASSERT_EQ(cjk.size(), 6u);
  EXPECT_EQ(cjk.back().glyphID, ellipsisID);
  EXPECT_EQ(cjk.back().x, 100.0f);
  EXPECT_EQ(RightEdge(cjkText), 120.0f);

  // Without word wrapping each line is cut on its own; the short middle line is left whole.
  auto lines = GlyphLines(PlacedGlyphs(document.get(), "lines"));
  ASSERT_EQ(lines.size(), 3u);
  EXPECT_EQ(lines[0].back().glyphID, ellipsisID);
  EXPECT_EQ(lines[1].size(), 8u);
  EXPECT_EQ(CountGlyph(lines[1], ellipsisID), 0u);
  EXPECT_EQ(lines[2].back().glyphID, ellipsisID);
  EXPECT_LE(lines[0].back().x + ellipsisAdvance, 130.0f);
  EXPECT_LE(lines[2].back().x + ellipsisAdvance, 130.0f);

  // Wrapped text puts each ideograph on a line of its own, wider than the box, and keeps them.
  auto wrapped = PlacedGlyphs(document.get(), "wrapped");
  EXPECT_EQ(wrapped.size(), 3u);
  EXPECT_EQ(GlyphLines(wrapped).size(), 3u);
  EXPECT_EQ(CountGlyph(wrapped, ellipsisID), 0u);

  auto bitmap = RenderSample("single_line_cut.pagx");
  ASSERT_FALSE(bitmap.isEmpty());
  EXPECT_TRUE(Baseline::Compare(bitmap, "PAGXTextEllipsisTest/single_line_cut"));
  // The box spans x 10 to 140: the cut line stays inside it while the untruncated one runs on.
  EXPECT_FALSE(HasInk(bitmap, 141, 4, 319, 36));
  EXPECT_TRUE(HasInk(bitmap, 141, 44, 319, 76));
}

/**
 * Test case: white space left at the end of the kept text is removed together with the cut, so
 * the ellipsis follows the last visible character: one space, several spaces and an ideographic
 * space alike. Trailing spaces that hang past the box do not count as overflow.
 */
PAGX_TEST(PAGXTextEllipsisTest, trailing_space) {
  auto document = LoadSample("trailing_space.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto ellipsisID = EllipsisGlyphID();
  ASSERT_NE(ellipsisID, 0);
  auto letterO = SampleTypeface()->getGlyphID('o');
  auto* oneSpaceText = document->findNode<pagx::Text>("oneSpace");
  ASSERT_TRUE(oneSpaceText != nullptr);

  // "Hello world" in an 80-wide box: there is room for "Hello " and the ellipsis but not for the
  // "w", so a cut that kept the space would end in "Hello …".
  auto oneSpace = PlacedGlyphs(oneSpaceText);
  auto oneSpaceVisible = PlacedGlyphs(document.get(), "oneSpaceVisible");
  ASSERT_EQ(oneSpaceVisible.size(), 11u);
  ASSERT_EQ(oneSpace.size(), 6u);
  ASSERT_EQ(oneSpace.back().glyphID, ellipsisID);
  auto ellipsisAdvance = RightEdge(oneSpaceText) - oneSpace.back().x;
  ASSERT_LE(oneSpaceVisible[6].x + ellipsisAdvance, 80.0f);
  ASSERT_GT(oneSpaceVisible[7].x + ellipsisAdvance, 80.0f);
  EXPECT_TRUE(SameGlyphs(oneSpace, oneSpaceVisible, 5));
  EXPECT_EQ(oneSpace[4].glyphID, letterO);
  EXPECT_EQ(oneSpace.back().x, oneSpaceVisible[5].x);

  // "Hello   world": the room for "Hello  " and the ellipsis keeps no space either.
  auto threeSpaces = PlacedGlyphs(document.get(), "threeSpaces");
  auto threeSpacesVisible = PlacedGlyphs(document.get(), "threeSpacesVisible");
  ASSERT_EQ(threeSpacesVisible.size(), 13u);
  ASSERT_LE(threeSpacesVisible[7].x + ellipsisAdvance, 80.0f);
  ASSERT_EQ(threeSpaces.size(), 6u);
  EXPECT_TRUE(SameGlyphs(threeSpaces, threeSpacesVisible, 5));
  EXPECT_EQ(threeSpaces.back().glyphID, ellipsisID);
  EXPECT_EQ(threeSpaces.back().x, threeSpacesVisible[5].x);

  // The 90-wide box has room for "你好　" and the ellipsis; the ideographic space goes too.
  auto ideographic = PlacedGlyphs(document.get(), "ideographic");
  ASSERT_EQ(ideographic.size(), 3u);
  EXPECT_EQ(ideographic[0].glyphID, SampleTypeface()->getGlyphID(0x4F60));
  EXPECT_EQ(ideographic[1].glyphID, SampleTypeface()->getGlyphID(0x597D));
  EXPECT_EQ(ideographic.back().glyphID, ellipsisID);
  EXPECT_EQ(ideographic.back().x, 40.0f);

  // "Hello   " fits a 60-wide box once its trailing spaces hang: it is not cut.
  auto* hangingVisibleText = document->findNode<pagx::Text>("hangingVisible");
  ASSERT_TRUE(hangingVisibleText != nullptr);
  auto hangingVisible = PlacedGlyphs(hangingVisibleText);
  ASSERT_EQ(hangingVisible.size(), 8u);
  ASSERT_GT(RightEdge(hangingVisibleText), 60.0f);
  ASSERT_LE(hangingVisible[5].x, 60.0f);
  EXPECT_TRUE(SameGlyphs(PlacedGlyphs(document.get(), "hanging"), hangingVisible));
}

/**
 * Test case: a TextBox without a width never truncates, even when its text is wider than the box
 * would be, and verify warns about it without failing. Boxes that get their width from a value,
 * from opposite edges or from a percentage do truncate and raise no warning.
 */
PAGX_TEST(PAGXTextEllipsisTest, width_nan) {
  auto document = LoadSample("width_nan.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto ellipsisID = EllipsisGlyphID();
  ASSERT_NE(ellipsisID, 0);

  auto autoVisible = PlacedGlyphs(document.get(), "autoVisible");
  ASSERT_EQ(autoVisible.size(), 19u);
  auto autoGlyphs = PlacedGlyphs(document.get(), "auto");
  EXPECT_TRUE(SameGlyphs(autoGlyphs, autoVisible));
  EXPECT_EQ(CountGlyph(autoGlyphs, ellipsisID), 0u);

  const std::vector<std::pair<std::string, float>> sizedBoxes = {{"fixed", 120.0f},
                                                                 {"edges", 120.0f},
                                                                 {"percent", 128.0f}};
  for (const auto& [textId, boxWidth] : sizedBoxes) {
    auto* text = document->findNode<pagx::Text>(textId);
    ASSERT_TRUE(text != nullptr) << textId;
    auto glyphs = PlacedGlyphs(text);
    ASSERT_FALSE(glyphs.empty()) << textId;
    EXPECT_EQ(glyphs.back().glyphID, ellipsisID) << textId;
    EXPECT_LE(RightEdge(text), boxWidth) << textId;
  }

  auto result = VerifySample("width_nan.pagx");
  EXPECT_EQ(result.exitCode, 0) << result.text;
  EXPECT_NE(
      result.text.find("pagx verify: warning: line 3: ELLIPSIS_NO_WIDTH: TextBox \"autoBox\""),
      std::string::npos)
      << result.text;
  EXPECT_EQ(CountOccurrences(result.text, "ELLIPSIS_NO_WIDTH"), 1u) << result.text;

  // The warning leaves the JSON report clean.
  auto json = VerifySampleJson("width_nan.pagx");
  EXPECT_EQ(json.exitCode, 0) << json.text;
  EXPECT_NE(json.text.find("\"ok\": true"), std::string::npos) << json.text;
  EXPECT_EQ(json.text.find("ELLIPSIS"), std::string::npos) << json.text;

  const std::vector<std::string> sizedSamples = {"single_line_fit.pagx", "single_line_cut.pagx",
                                                 "trailing_space.pagx", "binary_roundtrip.pagx"};
  for (const auto& sample : sizedSamples) {
    auto sampleResult = VerifySample(sample);
    EXPECT_EQ(sampleResult.text.find("ELLIPSIS_"), std::string::npos) << sample << ":\n"
                                                                      << sampleResult.text;
  }
}

/**
 * Test case: overflow="ellipsis" survives XML -> .pag -> decode -> XML, and the decoded box
 * truncates the same way when it re-typesets. The value is the single byte 2 in the TextBox
 * attributes, and a value this decoder does not know falls back to the default, visible.
 */
PAGX_TEST(PAGXTextEllipsisTest, binary_roundtrip) {
  auto document = LoadSample("binary_roundtrip.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto expected = PlacedGlyphs(document.get(), "cut");
  ASSERT_FALSE(expected.empty());
  ASSERT_EQ(expected.back().glyphID, EllipsisGlyphID());

  auto path = OutputPath("binary_roundtrip.pag");
  ASSERT_TRUE(pagx::PAGExporter::ExportToPAG(document, path).success);
  pagx::PAGImportResult importResult = {};
  auto decoded = pagx::PAGImporter::LoadFromPAG(path, &importResult);
  ASSERT_TRUE(decoded != nullptr) << importResult.error;
  auto* decodedBox = FirstTextBox(decoded.get());
  ASSERT_TRUE(decodedBox != nullptr);
  EXPECT_EQ(decodedBox->overflow, pagx::Overflow::Ellipsis);
  LayoutWithSampleFont(decoded.get());
  EXPECT_TRUE(SameGlyphs(PlacedGlyphs(FirstText(decodedBox)), expected));

  // Encoding the decoded document again reproduces the file byte for byte.
  auto bytes = ReadFileBytes(path);
  auto reexportPath = OutputPath("binary_roundtrip_reexport.pag");
  ASSERT_TRUE(pagx::PAGExporter::ExportToPAG(decoded, reexportPath).success);
  EXPECT_TRUE(ReadFileBytes(reexportPath) == bytes);

  auto xml = pagx::PAGXExporter::ToXML(*decoded);
  EXPECT_NE(xml.find("overflow=\"ellipsis\""), std::string::npos) << xml;
  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(reloaded != nullptr);
  ASSERT_TRUE(reloaded->errors.empty()) << reloaded->errors.front();
  auto* reloadedBox = FirstTextBox(reloaded.get());
  ASSERT_TRUE(reloadedBox != nullptr);
  EXPECT_EQ(reloadedBox->overflow, pagx::Overflow::Ellipsis);

  // The same document with overflow="hidden" differs in one byte only: 2 against 1.
  auto* box = document->findNode<pagx::TextBox>("cutBox");
  ASSERT_TRUE(box != nullptr);
  box->overflow = pagx::Overflow::Hidden;
  auto hiddenPath = OutputPath("binary_roundtrip_hidden.pag");
  ASSERT_TRUE(pagx::PAGExporter::ExportToPAG(document, hiddenPath).success);
  auto hiddenBytes = ReadFileBytes(hiddenPath);
  ASSERT_EQ(hiddenBytes.size(), bytes.size());
  std::vector<size_t> differences = {};
  for (size_t i = 0; i < bytes.size(); i++) {
    if (bytes[i] != hiddenBytes[i]) {
      differences.push_back(i);
    }
  }
  ASSERT_EQ(differences.size(), 1u);
  auto offset = differences.front();
  EXPECT_EQ(bytes[offset], 2);
  EXPECT_EQ(hiddenBytes[offset], 1);

  auto unknownBytes = bytes;
  unknownBytes[offset] = 3;
  auto unknownPath = OutputPath("binary_roundtrip_unknown.pag");
  ASSERT_TRUE(WriteFileBytes(unknownPath, unknownBytes));
  pagx::PAGImportResult unknownResult = {};
  auto unknown = pagx::PAGImporter::LoadFromPAG(unknownPath, &unknownResult);
  ASSERT_TRUE(unknown != nullptr) << unknownResult.error;
  EXPECT_TRUE(unknownResult.success);
  auto* unknownBox = FirstTextBox(unknown.get());
  ASSERT_TRUE(unknownBox != nullptr);
  EXPECT_EQ(unknownBox->overflow, pagx::Overflow::Visible);
}

}  // namespace pag
