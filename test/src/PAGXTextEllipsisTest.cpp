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

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <sstream>
#include <unordered_map>
#include "base/PAGTest.h"
#include "cli/CommandRender.h"
#include "cli/CommandVerify.h"
#include "pagx/FontConfig.h"
#include "pagx/HTMLExporter.h"
#include "pagx/PAGExporter.h"
#include "pagx/PAGImporter.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGViewModel.h"
#include "pagx/PAGViewModelValueString.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/PPTExporter.h"
#include "pagx/SVGExporter.h"
#include "pagx/TextLayout.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/types/Overflow.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/Font.h"
#include "tgfx/core/TextBlob.h"
#include "tgfx/core/Typeface.h"
#include "tgfx/layers/vectors/Text.h"
#include "utils/Baseline.h"
#include "utils/PAGXTestUtils.h"
#include "utils/ProjectPath.h"
#include "utils/TestDir.h"
#include "utils/ZipTestUtils.h"

namespace pag {

static constexpr tgfx::Unichar ELLIPSIS_CHAR = 0x2026;

static std::string SamplePath(const std::string& name) {
  return ProjectPath::Absolute("resources/pagx/text_ellipsis/" + name);
}

static std::string FontPath() {
  return ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf");
}

static std::string EmojiFontPath() {
  return ProjectPath::Absolute("resources/font/NotoColorEmoji.ttf");
}

static std::string HebrewFontPath() {
  return ProjectPath::Absolute("resources/font/NotoSansHebrew-Regular.ttf");
}

static std::shared_ptr<tgfx::Typeface> SampleTypeface() {
  static auto typeface = tgfx::Typeface::MakeFromPath(FontPath());
  return typeface;
}

static std::shared_ptr<tgfx::Typeface> EmojiTypeface() {
  static auto typeface = tgfx::Typeface::MakeFromPath(EmojiFontPath());
  return typeface;
}

static std::shared_ptr<tgfx::Typeface> HebrewTypeface() {
  static auto typeface = tgfx::Typeface::MakeFromPath(HebrewFontPath());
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

// Registers the font at fontPath under its own name and makes the font at fallbackPath the first
// fallback of the document, so the glyphs it covers never depend on the fonts of the machine.
static std::shared_ptr<pagx::PAGXDocument> LoadSampleWithFallback(const std::string& name,
                                                                  const std::string& fontPath,
                                                                  const std::string& fallbackPath) {
  auto document = pagx::PAGXImporter::FromFile(SamplePath(name));
  if (document != nullptr) {
    pagx::FontConfig fontConfig = {};
    fontConfig.registerFont(fontPath, 0);
    fontConfig.addFallbackFont(fallbackPath, 0);
    document->applyLayout(&fontConfig);
  }
  return document;
}

// Registers the Hebrew font under the family name the samples write, with the sample font as the
// fallback, since the family name inside the file names its default instance.
static std::shared_ptr<pagx::PAGXDocument> LoadHebrewSample(const std::string& name) {
  auto document = pagx::PAGXImporter::FromFile(SamplePath(name));
  if (document != nullptr) {
    pagx::FontConfig fontConfig = {};
    fontConfig.registerFont(HebrewFontPath(), 0, "Noto Sans Hebrew", "Regular");
    fontConfig.addFallbackFont(FontPath(), 0);
    document->applyLayout(&fontConfig);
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
  float fontSize = 0;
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
    auto fontSize = run.font.getSize();
    for (size_t i = 0; i < run.glyphs.size(); i++) {
      glyphs.push_back({run.glyphs[i], typeface, fontSize, run.positions[i].x, run.positions[i].y});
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

// Compares the first count glyphs: the same glyph of the same typeface and size, at the place of
// the expected one moved right by shift. Without a shift the positions must agree exactly; a
// shift is added by the layout in a different order, so it is allowed a rounding difference.
static testing::AssertionResult SameGlyphs(const std::vector<PlacedGlyph>& actual,
                                           const std::vector<PlacedGlyph>& expected, size_t count,
                                           float shift = 0.0f) {
  if (actual.size() < count || expected.size() < count) {
    return testing::AssertionFailure() << "only " << actual.size() << " and " << expected.size()
                                       << " glyphs, " << count << " compared";
  }
  for (size_t i = 0; i < count; i++) {
    const auto& a = actual[i];
    const auto& e = expected[i];
    auto expectedX = e.x + shift;
    bool sameX = shift == 0.0f ? a.x == e.x : std::fabs(a.x - expectedX) < 0.001f;
    if (a.glyphID != e.glyphID || a.typeface != e.typeface || a.fontSize != e.fontSize || !sameX ||
        a.y != e.y) {
      return testing::AssertionFailure()
             << "glyph " << i << " is " << a.glyphID << " of " << a.typeface << " " << a.fontSize
             << " at (" << a.x << ", " << a.y << "), expected " << e.glyphID << " of " << e.typeface
             << " " << e.fontSize << " at (" << expectedX << ", " << e.y << ")";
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

// Returns the most opaque pixel inside the ink bounds of a glyph of the sample font, drawn by a
// TextBox whose origin is at (boxX, boxY) on the canvas.
static tgfx::Color GlyphInkColor(const tgfx::Bitmap& bitmap, const PlacedGlyph& glyph, float boxX,
                                 float boxY) {
  tgfx::Font font(SampleTypeface(), glyph.fontSize);
  auto bounds = font.getBounds(glyph.glyphID);
  auto left = static_cast<int>(std::floor(boxX + glyph.x + bounds.left));
  auto top = static_cast<int>(std::floor(boxY + glyph.y + bounds.top));
  auto right = static_cast<int>(std::ceil(boxX + glyph.x + bounds.right));
  auto bottom = static_cast<int>(std::ceil(boxY + glyph.y + bounds.bottom));
  tgfx::Color ink = {0.0f, 0.0f, 0.0f, 0.0f};
  for (int y = top; y < bottom; y++) {
    for (int x = left; x < right; x++) {
      auto color = bitmap.getColor(x, y);
      if (color.alpha > ink.alpha) {
        ink = color;
      }
    }
  }
  return ink;
}

static testing::AssertionResult SameColor(const tgfx::Color& actual, const tgfx::Color& expected) {
  bool close = actual.alpha >= 0.3f && std::fabs(actual.red - expected.red) < 0.05f &&
               std::fabs(actual.green - expected.green) < 0.05f &&
               std::fabs(actual.blue - expected.blue) < 0.05f;
  if (close) {
    return testing::AssertionSuccess();
  }
  return testing::AssertionFailure()
         << "color (" << actual.red << ", " << actual.green << ", " << actual.blue << ", "
         << actual.alpha << "), expected (" << expected.red << ", " << expected.green << ", "
         << expected.blue << ")";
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

  const std::vector<std::string> sizedSamples = {"single_line_fit.pagx",   "single_line_cut.pagx",
                                                 "trailing_space.pagx",    "binary_roundtrip.pagx",
                                                 "cjk_latin_mix.pagx",     "emoji_cluster.pagx",
                                                 "no_ellipsis_glyph.pagx", "rich_text_style.pagx",
                                                 "align_center_end.pagx",  "rtl.pagx",
                                                 "databind_update.pagx"};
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

/**
 * Test case: in mixed Chinese and Latin text the cut falls between two letters of a Latin word,
 * whether the word follows an ideograph directly or a space, instead of backing off to where the
 * word starts.
 */
PAGX_TEST(PAGXTextEllipsisTest, cjk_latin_mix) {
  auto document = LoadSample("cjk_latin_mix.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto ellipsisID = EllipsisGlyphID();
  ASSERT_NE(ellipsisID, 0);
  auto typeface = SampleTypeface();

  // "升级Premium会员" in a 100-wide box keeps "升级Pre": the ellipsis takes the place of the "m".
  auto* mixText = document->findNode<pagx::Text>("mix");
  ASSERT_TRUE(mixText != nullptr);
  auto mix = PlacedGlyphs(mixText);
  auto mixVisible = PlacedGlyphs(document.get(), "mixVisible");
  ASSERT_EQ(mixVisible.size(), 11u);
  ASSERT_EQ(mix.size(), 6u);
  EXPECT_TRUE(SameGlyphs(mix, mixVisible, 5));
  EXPECT_EQ(mix[4].glyphID, typeface->getGlyphID('e'));
  EXPECT_EQ(mixVisible[5].glyphID, typeface->getGlyphID('m'));
  EXPECT_EQ(mix.back().glyphID, ellipsisID);
  EXPECT_EQ(mix.back().x, mixVisible[5].x);
  EXPECT_LE(RightEdge(mixText), 100.0f);
  // Keeping the "m" as well leaves no room for the ellipsis.
  auto ellipsisAdvance = RightEdge(mixText) - mix.back().x;
  EXPECT_GT(mixVisible[6].x + ellipsisAdvance, 100.0f);

  // "会员 Premium plan" in a 130-wide box keeps "会员 Premi" rather than "会员".
  auto* latinText = document->findNode<pagx::Text>("latin");
  ASSERT_TRUE(latinText != nullptr);
  auto latin = PlacedGlyphs(latinText);
  auto latinVisible = PlacedGlyphs(document.get(), "latinVisible");
  ASSERT_EQ(latinVisible.size(), 15u);
  ASSERT_EQ(latin.size(), 9u);
  EXPECT_TRUE(SameGlyphs(latin, latinVisible, 8));
  EXPECT_EQ(latin[7].glyphID, typeface->getGlyphID('i'));
  EXPECT_EQ(latinVisible[8].glyphID, typeface->getGlyphID('u'));
  EXPECT_EQ(latin.back().glyphID, ellipsisID);
  EXPECT_EQ(latin.back().x, latinVisible[8].x);
  EXPECT_LE(RightEdge(latinText), 130.0f);
  EXPECT_GT(latinVisible[9].x + ellipsisAdvance, 130.0f);
}

/**
 * Test case: an emoji ZWJ sequence is one grapheme cluster, kept or cut off as a whole. The family
 * sequence typesets as a single glyph. A sequence the emoji font has no ligature for shows its
 * pictographs side by side, and the cut still never separates them although the box has room for
 * the first one.
 */
PAGX_TEST(PAGXTextEllipsisTest, emoji_cluster) {
  auto document = LoadSampleWithFallback("emoji_cluster.pagx", FontPath(), EmojiFontPath());
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto ellipsisID = EllipsisGlyphID();
  ASSERT_NE(ellipsisID, 0);
  auto sampleName = TypefaceName(SampleTypeface());
  auto emojiName = TypefaceName(EmojiTypeface());

  // "AB", the family and "CD" in a 72-wide box: the family stays whole, the ellipsis follows it.
  auto familyVisible = PlacedGlyphs(document.get(), "familyVisible");
  ASSERT_EQ(familyVisible.size(), 5u);
  ASSERT_EQ(familyVisible[2].typeface, emojiName);
  auto* familyText = document->findNode<pagx::Text>("family");
  ASSERT_TRUE(familyText != nullptr);
  auto family = PlacedGlyphs(familyText);
  ASSERT_EQ(family.size(), 4u);
  EXPECT_TRUE(SameGlyphs(family, familyVisible, 3));
  EXPECT_EQ(family.back().glyphID, ellipsisID);
  EXPECT_EQ(family.back().typeface, sampleName);
  EXPECT_EQ(family.back().x, familyVisible[3].x);
  EXPECT_LE(RightEdge(familyText), 72.0f);

  // In a 60-wide box the family is cut off whole.
  auto familyCut = PlacedGlyphs(document.get(), "familyCut");
  ASSERT_EQ(familyCut.size(), 3u);
  EXPECT_TRUE(SameGlyphs(familyCut, familyVisible, 2));
  EXPECT_EQ(familyCut.back().glyphID, ellipsisID);
  EXPECT_EQ(familyCut.back().x, familyVisible[2].x);

  // Dog, joiner and pizza are three glyphs of one cluster. The 80-wide box has room for "AB", the
  // dog and the zero-width joiner before the ellipsis, but not for the pizza, so all three go.
  auto pairVisible = PlacedGlyphs(document.get(), "pairVisible");
  ASSERT_EQ(pairVisible.size(), 7u);
  for (size_t i = 2; i < 5; i++) {
    ASSERT_EQ(pairVisible[i].typeface, emojiName) << i;
  }
  auto ellipsisAdvance = RightEdge(familyText) - family.back().x;
  ASSERT_LE(pairVisible[4].x + ellipsisAdvance, 80.0f);
  ASSERT_GT(pairVisible[5].x + ellipsisAdvance, 80.0f);
  auto pair = PlacedGlyphs(document.get(), "pair");
  ASSERT_EQ(pair.size(), 3u);
  EXPECT_TRUE(SameGlyphs(pair, pairVisible, 2));
  EXPECT_EQ(pair.back().glyphID, ellipsisID);
  EXPECT_EQ(pair.back().x, pairVisible[2].x);
}

/**
 * Test case: a Text whose font has no U+2026 ends its cut line with three full stops instead,
 * shaped through the same font fallback as the text. The emoji font has no full stop either, so
 * the stops come from the fallback font, right after the last kept emoji.
 */
PAGX_TEST(PAGXTextEllipsisTest, no_ellipsis_glyph) {
  ASSERT_EQ(EmojiTypeface()->getGlyphID(ELLIPSIS_CHAR), 0);
  ASSERT_EQ(EmojiTypeface()->getGlyphID('.'), 0);
  auto document = LoadSampleWithFallback("no_ellipsis_glyph.pagx", EmojiFontPath(), FontPath());
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();

  auto visible = PlacedGlyphs(document.get(), "emojiVisible");
  ASSERT_EQ(visible.size(), 5u);
  auto* cutText = document->findNode<pagx::Text>("emoji");
  ASSERT_TRUE(cutText != nullptr);
  auto cut = PlacedGlyphs(cutText);
  ASSERT_EQ(cut.size(), 5u);
  EXPECT_TRUE(SameGlyphs(cut, visible, 2));
  auto fullStop = SampleTypeface()->getGlyphID('.');
  ASSERT_NE(fullStop, 0);
  for (size_t i = 2; i < 5; i++) {
    EXPECT_EQ(cut[i].glyphID, fullStop) << i;
    EXPECT_EQ(cut[i].typeface, TypefaceName(SampleTypeface())) << i;
    EXPECT_EQ(cut[i].fontSize, 20.0f) << i;
    EXPECT_EQ(cut[i].y, visible[2].y) << i;
  }
  EXPECT_EQ(cut[2].x, visible[2].x);
  auto stopAdvance = cut[3].x - cut[2].x;
  EXPECT_GT(stopAdvance, 0.0f);
  EXPECT_NEAR(cut[4].x - cut[3].x, stopAdvance, 0.001f);
  EXPECT_NEAR(RightEdge(cutText) - cut[4].x, stopAdvance, 0.001f);
  EXPECT_LE(RightEdge(cutText), 70.0f);
  // One more emoji leaves no room for the stops.
  EXPECT_GT(visible[3].x + 3 * stopAdvance, 70.0f);
}

/**
 * Test case: in rich text the ellipsis is set in the Text of the last kept glyph, at its size and
 * painted with its fill: the large red value when the cut falls in it, the small grey label when
 * the value is cut off whole. A line that keeps nothing takes the Text of its first glyph, line by
 * line.
 */
PAGX_TEST(PAGXTextEllipsisTest, rich_text_style) {
  auto document = LoadSample("rich_text_style.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto ellipsisID = EllipsisGlyphID();
  ASSERT_NE(ellipsisID, 0);

  // "Total " at 16 and "1234567890" at 28 in a 150-wide box: "Total 12345" and a 28 ellipsis.
  auto valueLabel = PlacedGlyphs(document.get(), "valueLabel");
  ASSERT_EQ(valueLabel.size(), 6u);
  EXPECT_EQ(CountGlyph(valueLabel, ellipsisID), 0u);
  auto* valueText = document->findNode<pagx::Text>("value");
  ASSERT_TRUE(valueText != nullptr);
  auto value = PlacedGlyphs(valueText);
  ASSERT_EQ(value.size(), 6u);
  for (const auto& glyph : value) {
    EXPECT_EQ(glyph.fontSize, 28.0f);
  }
  EXPECT_EQ(value.back().glyphID, ellipsisID);
  EXPECT_NEAR(RightEdge(valueText) - value.back().x, 28.0f, 0.001f);
  EXPECT_LE(RightEdge(valueText), 150.0f);

  // A 60-wide box cuts the whole value and the space before it: "Total" and a 16 ellipsis.
  auto labelLabel = PlacedGlyphs(document.get(), "labelLabel");
  ASSERT_EQ(labelLabel.size(), 6u);
  EXPECT_TRUE(SameGlyphs(labelLabel, valueLabel, 5));
  EXPECT_EQ(labelLabel.back().glyphID, ellipsisID);
  EXPECT_EQ(labelLabel.back().fontSize, 16.0f);
  EXPECT_EQ(labelLabel.back().x, valueLabel[5].x);
  EXPECT_TRUE(PlacedGlyphs(document.get(), "labelValue").empty());

  // A 4-wide box keeps nothing of either line: each shows the ellipsis of its own first glyph.
  auto tinyLabel = PlacedGlyphs(document.get(), "tinyLabel");
  auto tinyValue = PlacedGlyphs(document.get(), "tinyValue");
  ASSERT_EQ(tinyLabel.size(), 1u);
  ASSERT_EQ(tinyValue.size(), 1u);
  EXPECT_EQ(tinyLabel[0].glyphID, ellipsisID);
  EXPECT_EQ(tinyLabel[0].fontSize, 16.0f);
  EXPECT_EQ(tinyLabel[0].x, 0.0f);
  EXPECT_EQ(tinyValue[0].glyphID, ellipsisID);
  EXPECT_EQ(tinyValue[0].fontSize, 28.0f);
  EXPECT_EQ(tinyValue[0].x, 0.0f);
  EXPECT_LT(tinyLabel[0].y, tinyValue[0].y);

  // Each ellipsis is painted with the fill of the Text it belongs to. The boxes sit at x 10 and
  // y 6 in layers placed at y 0, 56 and 112.
  auto bitmap = RenderSample("rich_text_style.pagx");
  ASSERT_FALSE(bitmap.isEmpty());
  EXPECT_TRUE(Baseline::Compare(bitmap, "PAGXTextEllipsisTest/rich_text_style"));
  auto red = tgfx::Color::FromRGBA(0xDC, 0x26, 0x26);
  auto grey = tgfx::Color::FromRGBA(0x6B, 0x72, 0x80);
  EXPECT_TRUE(SameColor(GlyphInkColor(bitmap, value.back(), 10, 6), red));
  EXPECT_TRUE(SameColor(GlyphInkColor(bitmap, labelLabel.back(), 10, 62), grey));
  EXPECT_TRUE(SameColor(GlyphInkColor(bitmap, tinyLabel[0], 10, 118), grey));
  EXPECT_TRUE(SameColor(GlyphInkColor(bitmap, tinyValue[0], 10, 118), red));
}

/**
 * Test case: a cut line is aligned as a whole, ellipsis included. Centered and end-aligned lines
 * keep the glyphs of the start-aligned one, moved right by half of and all of the room left in
 * the box. Justified text sets a cut line at the start instead of spreading it, both a line cut
 * for its width and the last line kept when lines below are dropped.
 */
PAGX_TEST(PAGXTextEllipsisTest, align_center_end) {
  auto document = LoadSample("align_center_end.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto ellipsisID = EllipsisGlyphID();
  ASSERT_NE(ellipsisID, 0);

  auto* startText = document->findNode<pagx::Text>("start");
  ASSERT_TRUE(startText != nullptr);
  auto start = PlacedGlyphs(startText);
  ASSERT_GE(start.size(), 2u);
  ASSERT_EQ(start.back().glyphID, ellipsisID);
  ASSERT_EQ(start.front().x, 0.0f);
  auto lineWidth = RightEdge(startText);
  ASSERT_LT(lineWidth, 129.0f);
  auto ellipsisAdvance = lineWidth - start.back().x;
  EXPECT_TRUE(SameGlyphs(PlacedGlyphs(document.get(), "center"), start, start.size(),
                         (130.0f - lineWidth) / 2));
  EXPECT_TRUE(
      SameGlyphs(PlacedGlyphs(document.get(), "end"), start, start.size(), 130.0f - lineWidth));
  auto* endText = document->findNode<pagx::Text>("end");
  ASSERT_TRUE(endText != nullptr);
  EXPECT_NEAR(RightEdge(endText), 130.0f, 0.001f);

  // Justified without wrapping: the first line is cut and set like the start-aligned one.
  auto justify = GlyphLines(PlacedGlyphs(document.get(), "justify"));
  ASSERT_EQ(justify.size(), 2u);
  EXPECT_TRUE(SameGlyphs(justify[0], start));

  // Wrapped into a box two lines high: the second line is the last one kept and ends with an
  // ellipsis after all its words.
  auto clampStart = GlyphLines(PlacedGlyphs(document.get(), "clampStart"));
  ASSERT_EQ(clampStart.size(), 2u);
  const auto& clampLine = clampStart[1];
  ASSERT_GE(clampLine.size(), 2u);
  ASSERT_EQ(clampLine.back().glyphID, ellipsisID);
  ASSERT_EQ(clampLine.front().x, 0.0f);
  auto clampWidth = clampLine.back().x + ellipsisAdvance;
  ASSERT_LT(clampWidth, 129.0f);
  auto clampCenter = GlyphLines(PlacedGlyphs(document.get(), "clampCenter"));
  ASSERT_EQ(clampCenter.size(), 2u);
  EXPECT_TRUE(SameGlyphs(clampCenter[1], clampLine, clampLine.size(), (130.0f - clampWidth) / 2));
  auto clampEnd = GlyphLines(PlacedGlyphs(document.get(), "clampEnd"));
  ASSERT_EQ(clampEnd.size(), 2u);
  EXPECT_TRUE(SameGlyphs(clampEnd[1], clampLine, clampLine.size(), 130.0f - clampWidth));
  // The first justified line is spread across the box, the cut second one is not.
  auto clampJustify = GlyphLines(PlacedGlyphs(document.get(), "clampJustify"));
  ASSERT_EQ(clampJustify.size(), 2u);
  ASSERT_EQ(clampJustify[0].size(), clampStart[0].size());
  EXPECT_GT(clampJustify[0].back().x, clampStart[0].back().x);
  EXPECT_TRUE(SameGlyphs(clampJustify[1], clampLine));
}

/**
 * Test case: a box three lines high clamps text of five lines to three and ends the third with an
 * ellipsis, while text of two or exactly three lines shows whole. Text that does not wrap is
 * clamped the same way, and a line already cut for its width gets no second ellipsis. An empty
 * last line shows the ellipsis in the style of the Text holding the line break that starts it,
 * or that ends it for an empty first line, laid out like a line holding the character. A box too
 * short for one line shows nothing; one without a width shows every line.
 */
PAGX_TEST(PAGXTextEllipsisTest, multi_line_clamp) {
  auto document = LoadSample("multi_line_clamp.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto ellipsisID = EllipsisGlyphID();
  ASSERT_NE(ellipsisID, 0);

  // Thirty ideographs fill three lines of ten in the 200-wide box, with baselines 24, 54 and 84
  // for a line height of 30; the box is 90 high.
  auto threeLines = GlyphLines(PlacedGlyphs(document.get(), "threeLines"));
  ASSERT_EQ(threeLines.size(), 3u);
  for (const auto& line : threeLines) {
    ASSERT_EQ(line.size(), 10u);
    EXPECT_EQ(CountGlyph(line, ellipsisID), 0u);
  }
  ASSERT_EQ(threeLines[2].front().y, 84.0f);

  // Fifty ideographs keep the same three lines, and the third ends with the ellipsis in place of
  // its tenth ideograph.
  auto* fiveLinesText = document->findNode<pagx::Text>("fiveLines");
  ASSERT_TRUE(fiveLinesText != nullptr);
  auto fiveLines = GlyphLines(PlacedGlyphs(fiveLinesText));
  ASSERT_EQ(fiveLines.size(), 3u);
  EXPECT_TRUE(SameGlyphs(fiveLines[0], threeLines[0]));
  EXPECT_TRUE(SameGlyphs(fiveLines[1], threeLines[1]));
  ASSERT_EQ(fiveLines[2].size(), 10u);
  EXPECT_TRUE(SameGlyphs(fiveLines[2], threeLines[2], 9));
  EXPECT_EQ(fiveLines[2].back().glyphID, ellipsisID);
  EXPECT_EQ(fiveLines[2].back().x, threeLines[2].back().x);
  EXPECT_EQ(RightEdge(fiveLinesText), 200.0f);
  EXPECT_EQ(fiveLinesText->textBounds.y + fiveLinesText->textBounds.height, 90.0f);

  auto twoLines = PlacedGlyphs(document.get(), "twoLines");
  EXPECT_EQ(twoLines.size(), 20u);
  EXPECT_EQ(GlyphLines(twoLines).size(), 2u);
  EXPECT_EQ(CountGlyph(twoLines, ellipsisID), 0u);

  // Five short lines that do not wrap: the third keeps all of its text before the ellipsis.
  auto noWrap = GlyphLines(PlacedGlyphs(document.get(), "noWrap"));
  ASSERT_EQ(noWrap.size(), 3u);
  EXPECT_EQ(noWrap[0].size(), 3u);
  EXPECT_EQ(noWrap[1].size(), 3u);
  ASSERT_EQ(noWrap[2].size(), 4u);
  EXPECT_EQ(noWrap[2].back().glyphID, ellipsisID);
  EXPECT_EQ(noWrap[2].back().x, 60.0f);
  EXPECT_EQ(noWrap[2].back().y, 84.0f);

  // The third line is too wide and already cut; dropping the fourth adds no second ellipsis.
  auto noWrapCut = PlacedGlyphs(document.get(), "noWrapCut");
  EXPECT_EQ(CountGlyph(noWrapCut, ellipsisID), 1u);
  auto noWrapCutLines = GlyphLines(noWrapCut);
  ASSERT_EQ(noWrapCutLines.size(), 3u);
  ASSERT_EQ(noWrapCutLines[2].size(), 10u);
  EXPECT_EQ(noWrapCutLines[2].back().glyphID, ellipsisID);
  EXPECT_EQ(noWrapCutLines[2].back().x, 180.0f);

  // A grey Text at 20 and a red one at 16 that starts with two line breaks, in a box with room
  // for the first two lines at their own heights: the second line is empty and was started by the
  // red Text, so the ellipsis is red and 16 high, placed exactly like the character on a line of
  // its own after the same first line.
  auto emptyLineFirst = PlacedGlyphs(document.get(), "emptyLineFirst");
  EXPECT_TRUE(SameGlyphs(emptyLineFirst, PlacedGlyphs(document.get(), "emptyLineReferenceFirst")));
  auto emptyLineReference = PlacedGlyphs(document.get(), "emptyLineReferenceRest");
  ASSERT_EQ(emptyLineReference.size(), 1u);
  ASSERT_EQ(emptyLineReference[0].glyphID, ellipsisID);
  auto emptyLineRest = PlacedGlyphs(document.get(), "emptyLineRest");
  EXPECT_TRUE(SameGlyphs(emptyLineRest, emptyLineReference));
  // Here the grey Text ends with the line break that starts the empty line, so the ellipsis is
  // grey and 20 high. With a fixed line height its baseline is one line height below the first.
  auto emptyLineSplitFirst = PlacedGlyphs(document.get(), "emptyLineSplitFirst");
  ASSERT_EQ(emptyLineSplitFirst.size(), 4u);
  EXPECT_EQ(emptyLineSplitFirst.back().glyphID, ellipsisID);
  EXPECT_EQ(emptyLineSplitFirst.back().fontSize, 20.0f);
  EXPECT_EQ(emptyLineSplitFirst.back().x, 0.0f);
  EXPECT_EQ(emptyLineSplitFirst.back().y, emptyLineSplitFirst.front().y + 30.0f);
  EXPECT_TRUE(PlacedGlyphs(document.get(), "emptyLineSplitRest").empty());
  // An empty first line has no line break before it and takes the style of the one ending it.
  auto leadingBreak = PlacedGlyphs(document.get(), "leadingBreakFirst");
  ASSERT_EQ(leadingBreak.size(), 1u);
  EXPECT_EQ(leadingBreak[0].glyphID, ellipsisID);
  EXPECT_EQ(leadingBreak[0].fontSize, 20.0f);
  EXPECT_EQ(leadingBreak[0].x, 0.0f);
  EXPECT_EQ(leadingBreak[0].y, emptyLineSplitFirst.front().y);
  EXPECT_TRUE(PlacedGlyphs(document.get(), "leadingBreakRest").empty());

  // Cutting a 28 high "1" off "Total 1234567890" leaves "Total" and a 16 high ellipsis, with room
  // to spare in the 84-wide box. That line is also the last one kept above "more", which is
  // dropped, and still ends with a single ellipsis.
  auto cutWithRoom = PlacedGlyphs(document.get(), "cutWithRoomLabel");
  ASSERT_EQ(cutWithRoom.size(), 6u);
  EXPECT_EQ(CountGlyph(cutWithRoom, ellipsisID), 1u);
  EXPECT_EQ(cutWithRoom.back().glyphID, ellipsisID);
  EXPECT_EQ(cutWithRoom.back().fontSize, 16.0f);
  EXPECT_LE(cutWithRoom.back().x + 2 * 16.0f, 84.0f);
  EXPECT_TRUE(PlacedGlyphs(document.get(), "cutWithRoomValue").empty());

  // The 26-high box holds the baseline of the first line, at 24, but not its 30 pixel line box.
  EXPECT_TRUE(PlacedGlyphs(document.get(), "tooShort").empty());

  auto noWidth = PlacedGlyphs(document.get(), "noWidth");
  EXPECT_EQ(noWidth.size(), 15u);
  EXPECT_EQ(GlyphLines(noWidth).size(), 5u);
  EXPECT_EQ(CountGlyph(noWidth, ellipsisID), 0u);

  auto bitmap = RenderSample("multi_line_clamp.pagx");
  ASSERT_FALSE(bitmap.isEmpty());
  EXPECT_TRUE(Baseline::Compare(bitmap, "PAGXTextEllipsisTest/multi_line_clamp"));
  // Nothing is drawn below the box of five lines, which ends at y 96; the lines of the box
  // without a width run on below its 90 rows, which end at y 536.
  EXPECT_FALSE(HasInk(bitmap, 0, 97, 219, 109));
  EXPECT_TRUE(HasInk(bitmap, 0, 537, 219, 609));
}

/**
 * Test case: a single line keeps its line whatever the box height, since the ellipsis cuts a line
 * that does not wrap on its width only; the line is placed exactly as in a box tall enough for it.
 * Both overflows keep a line whose line box ends on the box edge: 20.27 pixel text has 20 pixel
 * line boxes, so a box one of them high holds one line and a box two of them high holds two.
 */
PAGX_TEST(PAGXTextEllipsisTest, short_box_single_line) {
  auto document = LoadSample("short_box.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto ellipsisID = EllipsisGlyphID();
  ASSERT_NE(ellipsisID, 0);

  // Fourteen pixel text spans about 20.27 pixels and gets 20 pixel line boxes, so the 19 high box
  // is lower than one line while the 21 high one is not.
  auto tall = PlacedGlyphs(document.get(), "tall");
  ASSERT_EQ(tall.size(), 5u);
  EXPECT_TRUE(SameGlyphs(PlacedGlyphs(document.get(), "ellipsis"), tall));
  auto* ellipsisText = document->findNode<pagx::Text>("ellipsis");
  ASSERT_TRUE(ellipsisText != nullptr);
  EXPECT_LE(RightEdge(ellipsisText), 200.0f);

  // The short box still cuts a line that is wider than the box.
  auto cut = PlacedGlyphs(document.get(), "cut");
  ASSERT_FALSE(cut.empty());
  EXPECT_EQ(cut.back().glyphID, ellipsisID);
  EXPECT_EQ(CountGlyph(cut, ellipsisID), 1u);
  auto* cutText = document->findNode<pagx::Text>("cut");
  ASSERT_TRUE(cutText != nullptr);
  EXPECT_LE(RightEdge(cutText), 40.0f);

  // The 20 pixel line box fits the 20 high box, so overflow="hidden" keeps the line as well.
  EXPECT_TRUE(SameGlyphs(PlacedGlyphs(document.get(), "hidden"), tall));

  // Twenty eight ideographs wrap into two lines of a 20 pixel line height; the box is exactly
  // two line boxes high and keeps both.
  auto wrapLines = GlyphLines(PlacedGlyphs(document.get(), "wrap"));
  ASSERT_EQ(wrapLines.size(), 2u);
  EXPECT_EQ(wrapLines[1].size(), 14u);
  EXPECT_EQ(CountGlyph(wrapLines[1], ellipsisID), 0u);
}

/**
 * Test case: a line is kept while its line box ends inside the box, wherever its glyphs reach. The
 * 16 pixel font spans about 23 pixels from ascent to descent, so with a 22 pixel line height the
 * descent of the last kept line hangs below the box, and with a 40 pixel line height a line whose
 * glyphs end inside the box is dropped because its line box does not.
 */
PAGX_TEST(PAGXTextEllipsisTest, line_box_overflow) {
  auto document = LoadSample("line_box_overflow.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto ellipsisID = EllipsisGlyphID();
  ASSERT_NE(ellipsisID, 0);

  // Fifty ideographs wrap into fifteen a line in the 240-wide box. Two 22 pixel line boxes fill
  // the 44 high box exactly, so both lines stay and the second ends with the ellipsis.
  auto tightTwo = GlyphLines(PlacedGlyphs(document.get(), "tightTwo"));
  ASSERT_EQ(tightTwo.size(), 2u);
  EXPECT_EQ(tightTwo[1].front().y, tightTwo[0].front().y + 22.0f);
  EXPECT_EQ(CountGlyph(tightTwo[0], ellipsisID), 0u);
  EXPECT_EQ(tightTwo[1].back().glyphID, ellipsisID);

  auto tightThree = GlyphLines(PlacedGlyphs(document.get(), "tightThree"));
  ASSERT_EQ(tightThree.size(), 3u);
  EXPECT_EQ(tightThree[2].front().y, tightThree[0].front().y + 44.0f);
  EXPECT_EQ(tightThree[2].back().glyphID, ellipsisID);

  auto tightHidden = GlyphLines(PlacedGlyphs(document.get(), "tightHidden"));
  ASSERT_EQ(tightHidden.size(), 2u);
  EXPECT_EQ(tightHidden[0].size(), 15u);
  EXPECT_EQ(tightHidden[1].size(), 15u);
  EXPECT_EQ(CountGlyph(tightHidden[1], ellipsisID), 0u);

  // Lines that do not wrap follow the same rule.
  auto tightNoWrap = GlyphLines(PlacedGlyphs(document.get(), "tightNoWrap"));
  ASSERT_EQ(tightNoWrap.size(), 2u);
  EXPECT_EQ(tightNoWrap[1].back().glyphID, ellipsisID);

  // The second 40 pixel line box ends at 80, below the 72 high box, so only the first line stays.
  auto looseOne = GlyphLines(PlacedGlyphs(document.get(), "looseOne"));
  ASSERT_EQ(looseOne.size(), 1u);
  EXPECT_EQ(looseOne[0].back().glyphID, ellipsisID);

  auto looseTwo = GlyphLines(PlacedGlyphs(document.get(), "looseTwo"));
  ASSERT_EQ(looseTwo.size(), 2u);
  EXPECT_EQ(looseTwo[1].front().y, looseTwo[0].front().y + 40.0f);
  EXPECT_EQ(looseTwo[1].back().glyphID, ellipsisID);
}

// Compares glyphs placed by two layouts of the same right-aligned text, whose pen positions add
// up from different line starts and so may differ by rounding.
static testing::AssertionResult SameRightAlignedGlyphs(const std::vector<PlacedGlyph>& actual,
                                                       size_t actualStart,
                                                       const std::vector<PlacedGlyph>& expected,
                                                       size_t expectedStart, size_t count) {
  if (actualStart + count > actual.size() || expectedStart + count > expected.size()) {
    return testing::AssertionFailure()
           << "only " << actual.size() << " and " << expected.size() << " glyphs";
  }
  for (size_t i = 0; i < count; i++) {
    const auto& a = actual[actualStart + i];
    const auto& e = expected[expectedStart + i];
    if (a.glyphID != e.glyphID || a.typeface != e.typeface || std::fabs(a.x - e.x) >= 0.001f ||
        a.y != e.y) {
      return testing::AssertionFailure()
             << "glyph " << actualStart + i << " is " << a.glyphID << " at (" << a.x << ", " << a.y
             << "), expected " << e.glyphID << " at (" << e.x << ", " << e.y << ")";
    }
  }
  return testing::AssertionSuccess();
}

/**
 * Test case: right-to-left text is cut from its logical end, which is on the left, and the
 * ellipsis goes to the left end of the line. The kept glyphs stay right-aligned where they were.
 * When the line ends with a left-to-right word, that word is cut from its own end, and the
 * ellipsis still goes to the left end of the line, in the direction of the paragraph.
 */
PAGX_TEST(PAGXTextEllipsisTest, rtl) {
  auto document = LoadHebrewSample("rtl.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto typeface = HebrewTypeface();
  auto ellipsisID = typeface->getGlyphID(ELLIPSIS_CHAR);
  ASSERT_NE(ellipsisID, 0);

  // Glyphs come in visual order, so the first words of the text are at the right end. The
  // 130-wide box keeps the first two words and the first letter of the third.
  auto visible = PlacedGlyphs(document.get(), "visible");
  ASSERT_EQ(visible.size(), 30u);
  auto* cutText = document->findNode<pagx::Text>("cut");
  ASSERT_TRUE(cutText != nullptr);
  auto cut = PlacedGlyphs(cutText);
  ASSERT_EQ(cut.size(), 12u);
  EXPECT_EQ(cut.front().glyphID, ellipsisID);
  EXPECT_EQ(CountGlyph(cut, ellipsisID), 1u);
  EXPECT_EQ(cut[1].glyphID, typeface->getGlyphID(0x05D4));
  EXPECT_TRUE(SameRightAlignedGlyphs(cut, 1, visible, visible.size() - 11, 11));
  EXPECT_NEAR(RightEdge(cutText), 130.0f, 0.001f);
  // The ellipsis starts inside the box, and keeping one more letter would push it out.
  EXPECT_GE(cut.front().x, 0.0f);
  auto ellipsisAdvance = cut[1].x - cut[0].x;
  EXPECT_GT(ellipsisAdvance, 0.0f);
  EXPECT_LT(visible[visible.size() - 12].x - ellipsisAdvance, 0.0f);

  // "worldwide" after a Hebrew word shows left of it. Cut to "world", it is still read from left
  // to right, and the ellipsis is left of it rather than at its right end.
  auto mixedVisible = PlacedGlyphs(document.get(), "mixedVisible");
  ASSERT_EQ(mixedVisible.size(), 14u);
  auto* mixedText = document->findNode<pagx::Text>("mixed");
  ASSERT_TRUE(mixedText != nullptr);
  auto mixed = PlacedGlyphs(mixedText);
  ASSERT_EQ(mixed.size(), 11u);
  EXPECT_EQ(mixed.front().glyphID, ellipsisID);
  EXPECT_EQ(CountGlyph(mixed, ellipsisID), 1u);
  std::string word = "world";
  for (size_t i = 0; i < word.size(); i++) {
    EXPECT_EQ(mixed[1 + i].glyphID, typeface->getGlyphID(word[i])) << i;
    EXPECT_GT(mixed[1 + i].x, mixed[i].x) << i;
  }
  EXPECT_TRUE(SameRightAlignedGlyphs(mixed, 6, mixedVisible, 9, 5));
  EXPECT_NEAR(RightEdge(mixedText), 110.0f, 0.001f);
  EXPECT_GE(mixed.front().x, 0.0f);
}

/**
 * Test case: vertical text treats overflow="ellipsis" as "hidden". The columns past the left edge
 * of the box are dropped whole and no ellipsis is added, nor is a column cut that runs past the
 * bottom of a box that does not wrap. Without a width nothing is dropped. verify warns about
 * every vertical box with overflow="ellipsis", and about a missing width as well.
 */
PAGX_TEST(PAGXTextEllipsisTest, vertical) {
  auto document = LoadSample("vertical.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto ellipsisID = EllipsisGlyphID();
  ASSERT_NE(ellipsisID, 0);

  // Fifteen ideographs fill three columns of five, 30 wide each; the 60-wide box holds two.
  auto visible = PlacedGlyphs(document.get(), "visible");
  ASSERT_EQ(visible.size(), 15u);
  auto hidden = PlacedGlyphs(document.get(), "hidden");
  ASSERT_EQ(hidden.size(), 10u);
  ASSERT_TRUE(SameGlyphs(hidden, visible, hidden.size()));
  auto ellipsis = PlacedGlyphs(document.get(), "ellipsis");
  EXPECT_TRUE(SameGlyphs(ellipsis, hidden));
  EXPECT_EQ(CountGlyph(ellipsis, ellipsisID), 0u);

  // One column of ten ideographs is twice as tall as the box and stays whole.
  auto columnHidden = PlacedGlyphs(document.get(), "columnHidden");
  ASSERT_EQ(columnHidden.size(), 10u);
  auto column = PlacedGlyphs(document.get(), "column");
  EXPECT_TRUE(SameGlyphs(column, columnHidden));
  EXPECT_EQ(CountGlyph(column, ellipsisID), 0u);

  // The box without a width is as wide as its three columns, so they all move 30 to the right.
  auto autoGlyphs = PlacedGlyphs(document.get(), "auto");
  ASSERT_EQ(autoGlyphs.size(), visible.size());
  EXPECT_TRUE(SameGlyphs(autoGlyphs, visible, visible.size(), 30.0f));

  auto result = VerifySample("vertical.pagx");
  EXPECT_EQ(result.exitCode, 0) << result.text;
  for (const auto& expected : {"line 3: ELLIPSIS_VERTICAL: TextBox \"ellipsisBox\"",
                               "line 21: ELLIPSIS_VERTICAL: TextBox \"columnBox\"",
                               "line 33: ELLIPSIS_VERTICAL: TextBox \"autoBox\"",
                               "line 33: ELLIPSIS_NO_WIDTH: TextBox \"autoBox\""}) {
    EXPECT_NE(result.text.find(std::string("pagx verify: warning: ") + expected), std::string::npos)
        << expected << "\n"
        << result.text;
  }
  EXPECT_EQ(CountOccurrences(result.text, "ELLIPSIS_VERTICAL"), 3u) << result.text;
  EXPECT_EQ(CountOccurrences(result.text, "ELLIPSIS_NO_WIDTH"), 1u) << result.text;

  auto json = VerifySampleJson("vertical.pagx");
  EXPECT_EQ(json.exitCode, 0) << json.text;
  EXPECT_NE(json.text.find("\"ok\": true"), std::string::npos) << json.text;
  EXPECT_EQ(json.text.find("ELLIPSIS"), std::string::npos) << json.text;
}

// Returns the glyphs a scene draws for a Text, in the order of its runs. The runtime builds them
// again when a bound channel changes, while the document keeps its own layout.
static std::vector<PlacedGlyph> RuntimeGlyphs(pagx::PAGScene* scene, const pagx::Text* text) {
  std::vector<PlacedGlyph> glyphs = {};
  auto runtimeText = scene->mutableBinding()->get<tgfx::Text>(text);
  if (runtimeText == nullptr || runtimeText->textBlob() == nullptr) {
    return glyphs;
  }
  for (auto run : *runtimeText->textBlob()) {
    auto typeface = TypefaceName(run.font.getTypeface());
    for (size_t i = 0; i < run.glyphCount; i++) {
      PlacedGlyph glyph = {run.glyphs[i], typeface, run.font.getSize(), 0.0f, run.offsetY};
      if (run.positioning == tgfx::GlyphPositioning::Horizontal) {
        glyph.x = run.positions[i];
      } else if (run.positioning == tgfx::GlyphPositioning::Point) {
        glyph.x = run.positions[2 * i];
        glyph.y = run.positions[2 * i + 1];
      }
      glyphs.push_back(glyph);
    }
  }
  return glyphs;
}

/**
 * Test case: a ViewModel that writes a long text into a bound Text makes the runtime lay it out
 * again with the ellipsis, exactly as a document holding that text from the start, and writing
 * the short text back removes the ellipsis. Both a line cut for its width and the last line kept
 * in a box two lines high are rebuilt.
 */
PAGX_TEST(PAGXTextEllipsisTest, databind_update) {
  const std::string shortTitle = "Short title";
  const std::string longTitle = "The quick brown fox jumps over the lazy dog";
  const std::string shortBody = "春眠不觉晓";
  const std::string longBody = "春眠不觉晓处处闻啼鸟夜来风雨声花落知多少床前明月光";
  auto ellipsisID = EllipsisGlyphID();
  ASSERT_NE(ellipsisID, 0);

  // The same document laid out with the long texts written into it.
  auto reference = pagx::PAGXImporter::FromFile(SamplePath("databind_update.pagx"));
  ASSERT_TRUE(reference != nullptr);
  reference->findNode<pagx::Text>("title")->text = longTitle;
  reference->findNode<pagx::Text>("body")->text = longBody;
  LayoutWithSampleFont(reference.get());
  ASSERT_TRUE(reference->errors.empty()) << reference->errors.front();
  auto longTitleGlyphs = PlacedGlyphs(reference.get(), "title");
  ASSERT_FALSE(longTitleGlyphs.empty());
  ASSERT_EQ(longTitleGlyphs.back().glyphID, ellipsisID);
  auto longBodyGlyphs = PlacedGlyphs(reference.get(), "body");
  auto longBodyLines = GlyphLines(longBodyGlyphs);
  ASSERT_EQ(longBodyLines.size(), 2u);
  ASSERT_EQ(longBodyLines[1].back().glyphID, ellipsisID);

  auto document = LoadSample("databind_update.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto* title = document->findNode<pagx::Text>("title");
  auto* body = document->findNode<pagx::Text>("body");
  ASSERT_TRUE(title != nullptr && body != nullptr);
  auto shortTitleGlyphs = PlacedGlyphs(title);
  ASSERT_EQ(shortTitleGlyphs.size(), 11u);
  auto shortBodyGlyphs = PlacedGlyphs(body);
  ASSERT_EQ(shortBodyGlyphs.size(), 5u);

  auto scene = pagx::PAGScene::Make(document);
  ASSERT_TRUE(scene != nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(240, 120);
  ASSERT_TRUE(surface != nullptr);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), title), shortTitleGlyphs));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), body), shortBodyGlyphs));

  auto viewModel = scene->viewModel();
  ASSERT_TRUE(viewModel != nullptr);
  auto titleValue = viewModel->propertyString("title");
  auto bodyValue = viewModel->propertyString("body");
  ASSERT_TRUE(titleValue != nullptr && bodyValue != nullptr);
  titleValue->value(longTitle);
  bodyValue->value(longBody);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), title), longTitleGlyphs));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), body), longBodyGlyphs));

  titleValue->value(shortTitle);
  bodyValue->value(shortBody);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), title), shortTitleGlyphs));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), body), shortBodyGlyphs));
}

// Returns whether the scene still draws the Text. A text whose layout has no glyphs is turned off.
static bool RuntimeTextEnabled(pagx::PAGScene* scene, const pagx::Text* text) {
  auto runtimeText = scene->mutableBinding()->get<tgfx::Text>(text);
  return runtimeText != nullptr && runtimeText->enabled();
}

static std::vector<uint8_t> ReadPixels(pagx::PAGSurface* surface, int width, int height) {
  std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4);
  if (!surface->readPixels(pixels.data(), static_cast<size_t>(width) * 4)) {
    return {};
  }
  return pixels;
}

static size_t InkPixels(const std::vector<uint8_t>& pixels) {
  size_t count = 0;
  for (size_t i = 0; i < pixels.size(); i += 4) {
    if (pixels[i] != 0 || pixels[i + 1] != 0 || pixels[i + 2] != 0 || pixels[i + 3] != 0) {
      count++;
    }
  }
  return count;
}

/**
 * Test case: a text written at runtime is laid out again on the axes its box sizes from its
 * content. An ellipsis box without a height cuts the newly written line and keeps it inside the
 * box, a hidden box without a height keeps every line of the taller text, a box without a width
 * stops wrapping at the width measured from its first text, and a box with a width and a height
 * still cuts its line. Every result matches the same document laid out with the long text from
 * the start.
 */
PAGX_TEST(PAGXTextEllipsisTest, runtime_reflow) {
  const std::string longLatin = "The quick brown fox jumps over the lazy dog";
  const std::string longCjk = "春眠不觉晓处处闻啼鸟夜来风雨声花落知多少";
  auto ellipsisID = EllipsisGlyphID();
  ASSERT_NE(ellipsisID, 0);

  auto reference = pagx::PAGXImporter::FromFile(SamplePath("runtime_reflow.pagx"));
  ASSERT_TRUE(reference != nullptr);
  reference->findNode<pagx::Text>("cut")->text = longLatin;
  reference->findNode<pagx::Text>("clamp")->text = longCjk;
  reference->findNode<pagx::Text>("grow")->text = longLatin;
  reference->findNode<pagx::Text>("fixed")->text = longLatin;
  LayoutWithSampleFont(reference.get());
  ASSERT_TRUE(reference->errors.empty()) << reference->errors.front();

  auto longCut = PlacedGlyphs(reference.get(), "cut");
  ASSERT_EQ(GlyphLines(longCut).size(), 1u);
  ASSERT_EQ(longCut.back().glyphID, ellipsisID);
  EXPECT_LE(RightEdge(reference->findNode<pagx::Text>("cut")), 130.0f);
  auto longClamp = PlacedGlyphs(reference.get(), "clamp");
  ASSERT_EQ(GlyphLines(longClamp).size(), 3u);
  EXPECT_EQ(CountGlyph(longClamp, ellipsisID), 0u);
  auto longGrow = PlacedGlyphs(reference.get(), "grow");
  ASSERT_EQ(GlyphLines(longGrow).size(), 1u);
  auto longFixed = PlacedGlyphs(reference.get(), "fixed");
  ASSERT_EQ(GlyphLines(longFixed).size(), 1u);
  ASSERT_EQ(longFixed.back().glyphID, ellipsisID);

  auto document = LoadSample("runtime_reflow.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto* cut = document->findNode<pagx::Text>("cut");
  auto* clamp = document->findNode<pagx::Text>("clamp");
  auto* grow = document->findNode<pagx::Text>("grow");
  auto* fixed = document->findNode<pagx::Text>("fixed");
  ASSERT_TRUE(cut != nullptr && clamp != nullptr && grow != nullptr && fixed != nullptr);
  auto shortCut = PlacedGlyphs(cut);
  auto shortClamp = PlacedGlyphs(clamp);
  auto shortGrow = PlacedGlyphs(grow);
  auto shortFixed = PlacedGlyphs(fixed);

  auto scene = pagx::PAGScene::Make(document);
  ASSERT_TRUE(scene != nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(320, 320);
  ASSERT_TRUE(surface != nullptr);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), cut), shortCut));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), clamp), shortClamp));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), grow), shortGrow));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), fixed), shortFixed));

  auto viewModel = scene->viewModel();
  ASSERT_TRUE(viewModel != nullptr);
  auto cutValue = viewModel->propertyString("cut");
  auto clampValue = viewModel->propertyString("clamp");
  auto growValue = viewModel->propertyString("grow");
  auto fixedValue = viewModel->propertyString("fixed");
  ASSERT_TRUE(cutValue != nullptr && clampValue != nullptr && growValue != nullptr &&
              fixedValue != nullptr);
  cutValue->value(longLatin);
  clampValue->value(longCjk);
  growValue->value(longLatin);
  fixedValue->value(longLatin);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), cut), longCut));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), clamp), longClamp));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), grow), longGrow));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), fixed), longFixed));

  cutValue->value("Short");
  clampValue->value("春眠不觉晓");
  growValue->value("Hi");
  fixedValue->value("Short");
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), cut), shortCut));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), clamp), shortClamp));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), grow), shortGrow));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), fixed), shortFixed));
}

/**
 * Test case: writing an empty string into a bound Text leaves nothing drawn, and writing the text
 * back draws it again with the same glyphs. A later long text is cut with the ellipsis as usual.
 */
PAGX_TEST(PAGXTextEllipsisTest, runtime_empty_text) {
  const std::string longText = "The quick brown fox jumps over the lazy dog";
  auto ellipsisID = EllipsisGlyphID();
  ASSERT_NE(ellipsisID, 0);

  auto document = LoadSample("runtime_empty_text.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto* text = document->findNode<pagx::Text>("text");
  ASSERT_TRUE(text != nullptr);
  auto shortGlyphs = PlacedGlyphs(text);
  ASSERT_EQ(shortGlyphs.size(), 2u);

  auto scene = pagx::PAGScene::Make(document);
  ASSERT_TRUE(scene != nullptr);
  auto surface = pagx::PAGSurface::MakeOffscreen(160, 60);
  ASSERT_TRUE(surface != nullptr);
  ASSERT_TRUE(scene->draw(surface));
  auto initial = ReadPixels(surface.get(), 160, 60);
  ASSERT_FALSE(initial.empty());
  EXPECT_GT(InkPixels(initial), 0u);
  EXPECT_TRUE(RuntimeTextEnabled(scene.get(), text));

  auto value = scene->viewModel()->propertyString("text");
  ASSERT_TRUE(value != nullptr);

  value->value("");
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_FALSE(RuntimeTextEnabled(scene.get(), text));
  auto empty = ReadPixels(surface.get(), 160, 60);
  ASSERT_FALSE(empty.empty());
  EXPECT_EQ(InkPixels(empty), 0u);

  value->value(longText);
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(RuntimeTextEnabled(scene.get(), text));
  auto longGlyphs = RuntimeGlyphs(scene.get(), text);
  ASSERT_FALSE(longGlyphs.empty());
  EXPECT_EQ(longGlyphs.back().glyphID, ellipsisID);
  auto drawn = ReadPixels(surface.get(), 160, 60);
  ASSERT_FALSE(drawn.empty());
  EXPECT_GT(InkPixels(drawn), 0u);

  value->value("Hi");
  ASSERT_TRUE(scene->draw(surface));
  EXPECT_TRUE(RuntimeTextEnabled(scene.get(), text));
  EXPECT_TRUE(SameGlyphs(RuntimeGlyphs(scene.get(), text), shortGlyphs));
  auto restored = ReadPixels(surface.get(), 160, 60);
  ASSERT_FALSE(restored.empty());
  EXPECT_GT(InkPixels(restored), 0u);
}

static std::string ExportHTML(pagx::PAGXDocument* document) {
  pagx::HTMLExportOptions options = {};
  options.extractStyleSheet = false;
  return pagx::HTMLExporter::ToHTML(*document, OutputPath("html_export_assets"),
                                    pagx::HTMLOutputMode::Fragment, options);
}

using CSSStyle = std::map<std::string, std::string>;

// Returns the declarations in the style of an element with the given tag opened before the first
// occurrence of marker: the nearest one for back 0, the one before it for back 1, and so on. A
// property declared twice keeps its last value, as in CSS.
static CSSStyle StyleBefore(const std::string& html, const std::string& marker,
                            const std::string& tag, size_t back = 0) {
  CSSStyle declarations = {};
  auto pos = html.find(marker);
  for (size_t i = 0; i <= back && pos != std::string::npos && pos > 0; i++) {
    pos = html.rfind("<" + tag, pos - 1);
  }
  if (pos == std::string::npos) {
    return declarations;
  }
  auto tagEnd = html.find('>', pos);
  auto styleStart = html.find("style=\"", pos);
  if (styleStart == std::string::npos || styleStart > tagEnd) {
    return declarations;
  }
  styleStart += 7;
  auto style = html.substr(styleStart, html.find('"', styleStart) - styleStart);
  size_t start = 0;
  while (start < style.size()) {
    auto end = std::min(style.find(';', start), style.size());
    auto declaration = style.substr(start, end - start);
    auto colon = declaration.find(':');
    if (colon != std::string::npos) {
      declarations[declaration.substr(0, colon)] = declaration.substr(colon + 1);
    }
    start = end + 1;
  }
  return declarations;
}

static std::string CSSValue(const CSSStyle& style, const std::string& property) {
  auto result = style.find(property);
  return result != style.end() ? result->second : "";
}

static std::string Describe(const CSSStyle& style) {
  std::string text = {};
  for (const auto& [property, value] : style) {
    text += property + ":" + value + ";";
  }
  return text;
}

static bool HasEllipsisCSS(const CSSStyle& style) {
  return style.count("text-overflow") > 0 || style.count("-webkit-line-clamp") > 0 ||
         style.count("-webkit-box-orient") > 0;
}

/**
 * Test case: HTML export reproduces overflow="ellipsis" with CSS. A box that does not wrap cuts
 * its lines with text-overflow. A box with a height clamps its lines to as many as its content
 * height holds at its line height, or at the height of its first line when the line height is
 * automatic; a box that does not wrap and has a height does both. A box that wraps without a
 * height and one without a width get none of it, and one lower than a line only clips. When the
 * box centers its lines, the CSS goes to the element holding them. Rich text in Groups before an
 * empty TextBox and a Text written after one get the same CSS. Vertical text clips like
 * overflow="hidden".
 */
PAGX_TEST(PAGXTextEllipsisTest, html_export) {
  auto document = LoadSample("html_export.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();
  auto html = ExportHTML(document.get());
  ASSERT_FALSE(html.empty());

  const auto single = StyleBefore(html, "Single line cut short", "div");
  EXPECT_EQ(CSSValue(single, "white-space"), "nowrap") << Describe(single);
  EXPECT_EQ(CSSValue(single, "overflow"), "hidden") << Describe(single);
  EXPECT_EQ(CSSValue(single, "text-overflow"), "ellipsis") << Describe(single);
  EXPECT_EQ(single.count("-webkit-line-clamp"), 0u) << Describe(single);
  EXPECT_EQ(single.count("display"), 0u) << Describe(single);

  const auto multi = StyleBefore(html, "Multiple lines clamped", "div");
  EXPECT_EQ(CSSValue(multi, "display"), "-webkit-box") << Describe(multi);
  EXPECT_EQ(CSSValue(multi, "-webkit-line-clamp"), "3") << Describe(multi);
  EXPECT_EQ(CSSValue(multi, "-webkit-box-orient"), "vertical") << Describe(multi);
  EXPECT_EQ(CSSValue(multi, "overflow"), "hidden") << Describe(multi);
  EXPECT_EQ(multi.count("text-overflow"), 0u) << Describe(multi);
  EXPECT_EQ(multi.count("white-space"), 0u) << Describe(multi);

  // The first line of 20 pixel text is about 29 high, so two lines fit in 60, not three.
  const auto autoLine = StyleBefore(html, "Automatic line height", "div");
  EXPECT_EQ(CSSValue(autoLine, "-webkit-line-clamp"), "2") << Describe(autoLine);
  EXPECT_EQ(autoLine.count("line-height"), 0u) << Describe(autoLine);

  const auto both = StyleBefore(html, "Lines that do not wrap", "div");
  EXPECT_EQ(CSSValue(both, "white-space"), "nowrap") << Describe(both);
  EXPECT_EQ(CSSValue(both, "text-overflow"), "ellipsis") << Describe(both);
  EXPECT_EQ(CSSValue(both, "display"), "-webkit-box") << Describe(both);
  EXPECT_EQ(CSSValue(both, "-webkit-line-clamp"), "2") << Describe(both);
  EXPECT_EQ(CSSValue(both, "-webkit-box-orient"), "vertical") << Describe(both);
  EXPECT_EQ(CSSValue(both, "overflow"), "hidden") << Describe(both);

  // A padding of 10 leaves 80 of the 100 for the lines.
  const auto padded = StyleBefore(html, "Padding leaves room", "div");
  EXPECT_EQ(CSSValue(padded, "-webkit-line-clamp"), "2") << Describe(padded);

  for (const auto* marker : {"Wrapped without a height", "No width at all"}) {
    const auto plain = StyleBefore(html, marker, "div");
    EXPECT_FALSE(plain.empty()) << marker;
    EXPECT_FALSE(HasEllipsisCSS(plain)) << marker << ": " << Describe(plain);
    EXPECT_EQ(plain.count("overflow"), 0u) << marker << ": " << Describe(plain);
  }

  const auto tooShort = StyleBefore(html, "Box lower than one line", "div");
  EXPECT_EQ(CSSValue(tooShort, "overflow"), "hidden") << Describe(tooShort);
  EXPECT_FALSE(HasEllipsisCSS(tooShort)) << Describe(tooShort);
  EXPECT_EQ(tooShort.count("display"), 0u) << Describe(tooShort);

  const auto middleOuter = StyleBefore(html, "Centered in its box", "div", 1);
  EXPECT_EQ(CSSValue(middleOuter, "display"), "flex") << Describe(middleOuter);
  EXPECT_FALSE(HasEllipsisCSS(middleOuter)) << Describe(middleOuter);
  const auto middleInner = StyleBefore(html, "Centered in its box", "div");
  EXPECT_EQ(CSSValue(middleInner, "text-overflow"), "ellipsis") << Describe(middleInner);
  EXPECT_EQ(CSSValue(middleInner, "overflow"), "hidden") << Describe(middleInner);
  EXPECT_EQ(CSSValue(middleInner, "display"), "-webkit-box") << Describe(middleInner);
  EXPECT_EQ(CSSValue(middleInner, "-webkit-line-clamp"), "2") << Describe(middleInner);

  const auto vertical = StyleBefore(html, "竖排", "div");
  EXPECT_EQ(CSSValue(vertical, "writing-mode"), "vertical-rl") << Describe(vertical);
  EXPECT_EQ(CSSValue(vertical, "overflow"), "hidden") << Describe(vertical);
  EXPECT_FALSE(HasEllipsisCSS(vertical)) << Describe(vertical);

  // A Text after an empty TextBox is written as a span of its own that takes the box styles.
  const auto detachedOuter = StyleBefore(html, "Text after an empty box", "span", 1);
  EXPECT_EQ(CSSValue(detachedOuter, "display"), "flex") << Describe(detachedOuter);
  EXPECT_FALSE(HasEllipsisCSS(detachedOuter)) << Describe(detachedOuter);
  const auto detachedInner = StyleBefore(html, "Text after an empty box", "span");
  EXPECT_EQ(CSSValue(detachedInner, "text-overflow"), "ellipsis") << Describe(detachedInner);
  EXPECT_EQ(CSSValue(detachedInner, "overflow"), "hidden") << Describe(detachedInner);
  EXPECT_EQ(CSSValue(detachedInner, "display"), "-webkit-box") << Describe(detachedInner);
  EXPECT_EQ(CSSValue(detachedInner, "-webkit-line-clamp"), "2") << Describe(detachedInner);

  // Groups of Text and Fill before an empty TextBox are written as spans inside one container.
  const auto richNear = StyleBefore(html, "Groups before", "div");
  EXPECT_EQ(CSSValue(richNear, "text-overflow"), "ellipsis") << Describe(richNear);
  EXPECT_EQ(CSSValue(richNear, "overflow"), "hidden") << Describe(richNear);
  EXPECT_EQ(CSSValue(richNear, "display"), "-webkit-box") << Describe(richNear);
  EXPECT_EQ(CSSValue(richNear, "-webkit-line-clamp"), "2") << Describe(richNear);
  const auto richMiddleOuter = StyleBefore(html, "Centered groups", "div", 1);
  EXPECT_EQ(CSSValue(richMiddleOuter, "display"), "flex") << Describe(richMiddleOuter);
  EXPECT_FALSE(HasEllipsisCSS(richMiddleOuter)) << Describe(richMiddleOuter);
  const auto richMiddleInner = StyleBefore(html, "Centered groups", "div");
  EXPECT_EQ(CSSValue(richMiddleInner, "text-overflow"), "ellipsis") << Describe(richMiddleInner);
  EXPECT_EQ(CSSValue(richMiddleInner, "display"), "-webkit-box") << Describe(richMiddleInner);
  EXPECT_EQ(CSSValue(richMiddleInner, "-webkit-line-clamp"), "2") << Describe(richMiddleInner);
}

// The character data of every element with the given tag, in document order.
static std::vector<std::string> ElementTexts(const std::string& xml, const std::string& tag) {
  std::vector<std::string> texts = {};
  const std::string open = "<" + tag;
  const std::string close = "</" + tag + ">";
  size_t pos = 0;
  while ((pos = xml.find(open, pos)) != std::string::npos) {
    auto afterTag = pos + open.size();
    if (afterTag < xml.size() && xml[afterTag] != '>' && xml[afterTag] != ' ') {
      pos = afterTag;
      continue;
    }
    auto start = xml.find('>', pos);
    if (start == std::string::npos) {
      break;
    }
    auto end = xml.find(close, start);
    if (end == std::string::npos) {
      break;
    }
    texts.push_back(xml.substr(start + 1, end - start - 1));
    pos = end + close.size();
  }
  return texts;
}

// The element text that holds the given marker, or an empty string when no element does.
static std::string ElementTextWith(const std::vector<std::string>& texts,
                                   const std::string& marker) {
  for (const auto& text : texts) {
    if (text.find(marker) != std::string::npos) {
      return text;
    }
  }
  return {};
}

static bool HasElementText(const std::vector<std::string>& texts, const std::string& value) {
  for (const auto& text : texts) {
    if (text == value) {
      return true;
    }
  }
  return false;
}

static bool EndsWithEllipsis(const std::string& text) {
  static const std::string ellipsis = "…";
  return text.size() >= ellipsis.size() &&
         text.compare(text.size() - ellipsis.size(), ellipsis.size(), ellipsis) == 0;
}

// Asserts that an export writes the ellipsis at the end of every cut line of export_ellipsis.pagx:
// the text kept in front of it, the ellipsis alone when the box holds no text at all, and no
// ellipsis on the lines that fit.
static void ExpectExportedEllipsis(const std::vector<std::string>& texts, const std::string& dump) {
  auto cut = ElementTextWith(texts, "Cut");
  ASSERT_FALSE(cut.empty()) << dump;
  EXPECT_TRUE(EndsWithEllipsis(cut)) << cut;
  EXPECT_EQ(dump.find("Echo"), std::string::npos) << dump;

  // A box too narrow for a single cluster shows the ellipsis alone instead of the whole string.
  EXPECT_EQ(dump.find("NarrowFoxtrot"), std::string::npos) << dump;
  EXPECT_TRUE(HasElementText(texts, "…")) << dump;

  EXPECT_EQ(ElementTextWith(texts, "Visible"), "VisibleJuliet Kilo Lima") << dump;

  auto firstLine = ElementTextWith(texts, "Lines");
  ASSERT_FALSE(firstLine.empty()) << dump;
  EXPECT_TRUE(EndsWithEllipsis(firstLine)) << firstLine;
  EXPECT_EQ(ElementTextWith(texts, "Papa"), "Papa") << dump;
  auto lastLine = ElementTextWith(texts, "Quebec");
  ASSERT_FALSE(lastLine.empty()) << dump;
  EXPECT_TRUE(EndsWithEllipsis(lastLine)) << lastLine;

  auto richValue = ElementTextWith(texts, "Value");
  ASSERT_FALSE(richValue.empty()) << dump;
  EXPECT_TRUE(EndsWithEllipsis(richValue)) << richValue;
  EXPECT_EQ(dump.find("Whiskey"), std::string::npos) << dump;
  EXPECT_FALSE(EndsWithEllipsis(ElementTextWith(texts, "Label"))) << dump;
}

/**
 * Test case: SVG export writes the ellipsis at the end of a line that overflow="ellipsis" cut.
 */
PAGX_TEST(PAGXTextEllipsisTest, svg_export) {
  auto document = LoadSample("export_ellipsis.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();

  pagx::FontConfig fontConfig = {};
  auto typeface = SampleTypeface();
  fontConfig.registerFont(FontPath(), 0, typeface->fontFamily(), typeface->fontStyle());
  pagx::SVGExportOptions options = {};
  options.fontConfig = &fontConfig;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty());

  ExpectExportedEllipsis(ElementTexts(svg, "tspan"), svg);
}

#ifdef PAG_BUILD_PPT
/**
 * Test case: PPT export writes the ellipsis at the end of a line that overflow="ellipsis" cut.
 */
PAGX_TEST(PAGXTextEllipsisTest, ppt_export) {
  auto document = LoadSample("export_ellipsis.pagx");
  ASSERT_TRUE(document != nullptr);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();

  pagx::FontConfig fontConfig = {};
  auto typeface = SampleTypeface();
  fontConfig.registerFont(FontPath(), 0, typeface->fontFamily(), typeface->fontStyle());
  pagx::PPTExportOptions options = {};
  options.fontConfig = &fontConfig;
  auto data = pagx::PPTExporter::ToData({document.get()}, options);
  ASSERT_TRUE(data != nullptr);

  std::unordered_map<std::string, std::string> entries = {};
  std::string error = {};
  ASSERT_TRUE(ExtractZipEntries(data.get(), &entries, &error)) << error;
  auto slide = entries.at("ppt/slides/slide1.xml");

  ExpectExportedEllipsis(ElementTexts(slide, "a:t"), slide);
}
#endif

// Asserts that an export writes three U+002E at the end of the cut line of no_ellipsis_glyph.pagx
// and no U+2026 anywhere: the font the ellipsis takes has no U+2026, so the renderer draws three
// dots and the export mirrors that.
static void ExpectExportedDots(const std::vector<std::string>& texts, const std::string& dump) {
  EXPECT_EQ(dump.find("…"), std::string::npos) << dump;
  int dotted = 0;
  for (const auto& text : texts) {
    if (text.size() >= 3 && text.compare(text.size() - 3, 3, "...") == 0) {
      dotted++;
    }
  }
  EXPECT_GE(dotted, 1) << dump;
}

/**
 * Test case: SVG export writes three U+002E when the font the ellipsis takes has no U+2026.
 */
PAGX_TEST(PAGXTextEllipsisTest, svg_export_no_ellipsis_glyph) {
  auto document = pagx::PAGXImporter::FromFile(SamplePath("no_ellipsis_glyph.pagx"));
  ASSERT_TRUE(document != nullptr);
  pagx::FontConfig fontConfig = {};
  fontConfig.registerFont(EmojiFontPath(), 0);
  fontConfig.addFallbackFont(FontPath(), 0);
  document->applyLayout(&fontConfig);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();

  pagx::SVGExportOptions options = {};
  options.fontConfig = &fontConfig;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty());

  auto texts = ElementTexts(svg, "tspan");
  auto plain = ElementTexts(svg, "text");
  texts.insert(texts.end(), plain.begin(), plain.end());
  ExpectExportedDots(texts, svg);
}

#ifdef PAG_BUILD_PPT
/**
 * Test case: PPT export writes three U+002E when the font the ellipsis takes has no U+2026.
 */
PAGX_TEST(PAGXTextEllipsisTest, ppt_export_no_ellipsis_glyph) {
  auto document = pagx::PAGXImporter::FromFile(SamplePath("no_ellipsis_glyph.pagx"));
  ASSERT_TRUE(document != nullptr);
  pagx::FontConfig fontConfig = {};
  fontConfig.registerFont(EmojiFontPath(), 0);
  fontConfig.addFallbackFont(FontPath(), 0);
  document->applyLayout(&fontConfig);
  ASSERT_TRUE(document->errors.empty()) << document->errors.front();

  pagx::PPTExportOptions options = {};
  options.fontConfig = &fontConfig;
  auto data = pagx::PPTExporter::ToData({document.get()}, options);
  ASSERT_TRUE(data != nullptr);

  std::unordered_map<std::string, std::string> entries = {};
  std::string error = {};
  ASSERT_TRUE(ExtractZipEntries(data.get(), &entries, &error)) << error;
  auto slide = entries.at("ppt/slides/slide1.xml");

  ExpectExportedDots(ElementTexts(slide, "a:t"), slide);
}
#endif

}  // namespace pag
