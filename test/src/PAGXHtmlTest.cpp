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

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "base/PAGTest.h"
#include "pagx/HTMLExporter.h"
#include "pagx/HTMLImporter.h"
#include "pagx/PAGAnimation.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGSurface.h"
#include "pagx/PAGXDefaults.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXImporter.h"
#include "pagx/html/HTMLTextureFilterRenderer.h"
#include "pagx/html/HTMLWriter.h"
#include "pagx/html/animation/HTMLAnimationChannelBinding.h"
#include "pagx/html/animation/HTMLAnimationChannelRoles.h"
#include "pagx/html/animation/HTMLAnimationChannelTypes.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/RangeSelector.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/RoundCorner.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/nodes/TextureFilter.h"
#include "pagx/nodes/TrimPath.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/RasterUtils.h"
#include "pagx/utils/Woff2FontGenerator.h"
#include "renderer/LayerBuilder.h"
#include "renderer/ToTGFX.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/Path.h"
#include "tgfx/core/Pixmap.h"
#include "utils/Baseline.h"
#include "utils/CliTestUtils.h"
#include "utils/PAGXTextureTestUtils.h"
#include "utils/ProjectPath.h"
#include "woff2/decode.h"

namespace pag {

// The tests in this file are about the animation path, so they ask for it explicitly. A test that
// grades the static route passes `false` here instead of flipping an option.
static std::string ConvertToHTML(const std::shared_ptr<pagx::PAGXDocument>& doc,
                                 const pagx::HTMLExportOptions& options, bool exportAnimations,
                                 std::vector<std::string>* warnings = nullptr) {
  if (doc == nullptr) {
    return "";
  }
  // Shared tmp asset dir for all string-assertion tests. Individual tests assert HTML text
  // content only; the PNG files written here are not validated, so cross-test filename
  // collisions (e.g. dgc0.png from two different samples) are harmless.
  auto tmpAssets = ProjectPath::Absolute("test/out/PAGXHtmlTest/tmp-assets");
  return pagx::HTMLExporter::ToHTML(*doc, tmpAssets, pagx::HTMLOutputMode::Fragment, options,
                                    exportAnimations, nullptr, warnings);
}

static std::string ConvertToHTML(const std::shared_ptr<pagx::PAGXDocument>& doc,
                                 const pagx::HTMLExportOptions& options = {},
                                 std::vector<std::string>* warnings = nullptr) {
  return ConvertToHTML(doc, options, true, warnings);
}

static std::string LoadAndConvert(const std::string& pagxPath,
                                  const pagx::HTMLExportOptions& options = {},
                                  bool exportAnimations = true) {
  return ConvertToHTML(pagx::PAGXImporter::FromFile(pagxPath), options, exportAnimations);
}

static std::string LoadXMLAndConvert(const std::string& xml,
                                     const pagx::HTMLExportOptions& options = {},
                                     bool exportAnimations = true) {
  return ConvertToHTML(pagx::PAGXImporter::FromXML(xml), options, exportAnimations);
}

static std::string FindTagContaining(const std::string& html, const std::string& marker) {
  auto markerPos = html.find(marker);
  if (markerPos == std::string::npos) {
    return "";
  }
  auto tagStart = html.rfind('<', markerPos);
  auto tagEnd = html.find('>', markerPos);
  if (tagStart == std::string::npos || tagEnd == std::string::npos || tagEnd < tagStart) {
    return "";
  }
  return html.substr(tagStart, tagEnd - tagStart + 1);
}

static float FindCssPixelValue(const std::string& tag, const std::string& property) {
  auto propertyPos = tag.find(property + ":");
  if (propertyPos == std::string::npos) {
    return NAN;
  }
  auto valuePos = propertyPos + property.size() + 1;
  auto valueEnd = tag.find("px", valuePos);
  if (valueEnd == std::string::npos) {
    return NAN;
  }
  return std::stof(tag.substr(valuePos, valueEnd - valuePos));
}

static std::string FindEnclosingFilterTag(const std::string& html, const std::string& marker) {
  auto markerPos = html.find(marker);
  if (markerPos == std::string::npos) {
    return "";
  }
  auto tagStart = html.rfind("<filter ", markerPos);
  if (tagStart == std::string::npos) {
    return "";
  }
  auto tagEnd = html.find('>', tagStart);
  if (tagEnd == std::string::npos) {
    return "";
  }
  return html.substr(tagStart, tagEnd - tagStart + 1);
}

static float FindFloatAttribute(const std::string& tag, const std::string& name) {
  auto marker = name + "=\"";
  auto position = tag.find(marker);
  if (position == std::string::npos) {
    return NAN;
  }
  position += marker.size();
  char* end = nullptr;
  auto value = std::strtof(tag.c_str() + position, &end);
  return end == tag.c_str() + position ? NAN : value;
}

static std::string FindAttribute(const std::string& tag, const std::string& name) {
  auto pos = tag.find(name + "=\"");
  if (pos == std::string::npos) {
    return "";
  }
  pos += name.size() + 2;
  auto end = tag.find('"', pos);
  if (end == std::string::npos) {
    return "";
  }
  return tag.substr(pos, end - pos);
}

static int CountOpaquePixelsInFirstInlinePNG(const std::string& html) {
  static constexpr const char* prefix = "data:image/png;base64,";
  auto prefixPos = html.find(prefix);
  if (prefixPos == std::string::npos) {
    return -1;
  }
  auto payloadStart = prefixPos + std::strlen(prefix);
  auto payloadEnd = payloadStart;
  while (payloadEnd < html.size()) {
    auto c = html[payloadEnd];
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '+' && c != '/' && c != '=') {
      break;
    }
    ++payloadEnd;
  }
  auto data =
      pagx::Base64Decode(std::string_view(html).substr(payloadStart, payloadEnd - payloadStart));
  if (data == nullptr) {
    return -1;
  }
  auto codec = tgfx::ImageCodec::MakeFrom(ToTGFXData(data));
  if (codec == nullptr) {
    return -1;
  }
  tgfx::Bitmap bitmap(codec->width(), codec->height(), false, false);
  tgfx::Pixmap pixmap(bitmap);
  if (!codec->readPixels(pixmap.info(), pixmap.writablePixels())) {
    return -1;
  }
  int opaquePixels = 0;
  for (int y = 0; y < codec->height(); ++y) {
    const auto* row = reinterpret_cast<const uint8_t*>(pixmap.pixels()) + y * pixmap.rowBytes();
    for (int x = 0; x < codec->width(); ++x) {
      if (row[x * 4 + 3] > 0) {
        ++opaquePixels;
      }
    }
  }
  return opaquePixels;
}

static pagx::Animation* AddTestAnimation(const std::shared_ptr<pagx::PAGXDocument>& doc,
                                         const std::string& id) {
  auto* animation = doc->makeNode<pagx::Animation>(id);
  animation->duration = 60;
  animation->frameRate = 60;
  doc->animations.push_back(animation);
  return animation;
}

static pagx::AnimationObject* AddTestAnimationObject(const std::shared_ptr<pagx::PAGXDocument>& doc,
                                                     pagx::Animation* animation,
                                                     const std::string& target) {
  auto* object = doc->makeNode<pagx::AnimationObject>();
  object->target = target;
  animation->objects.push_back(object);
  return object;
}

static void AddTestFloatChannel(const std::shared_ptr<pagx::PAGXDocument>& doc,
                                pagx::AnimationObject* object, const std::string& name,
                                float value) {
  auto* channel = doc->makeNode<pagx::TypedChannel<float>>();
  channel->name = name;
  channel->keyframes.push_back({0, value, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(channel);
}

// Defined further down, next to the other keyframe helpers. Declared here so the tests above them can
// ask for a specific stop instead of scanning the whole sheet for a substring.
static std::string AnimationNameOfTag(const std::string& tag);
static std::string KeyframesRuleNamed(const std::string& html, const std::string& name);
static std::string FindRuleContaining(const std::string& html, const std::string& needle);
static std::string RuleStopAt(const std::string& rule, const std::string& percent);
static std::string KeyframeStopOf(const std::string& html, const std::string& idMarker,
                                  const std::string& percent);

static size_t CountOccurrences(const std::string& text, const std::string& needle) {
  size_t count = 0;
  size_t pos = 0;
  while ((pos = text.find(needle, pos)) != std::string::npos) {
    count++;
    pos += needle.size();
  }
  return count;
}

struct DecodedCharStringBounds {
  bool valid = false;
  float minX = 0;
  float maxX = 0;
  // Number of rmoveto operators, i.e. how many contours the program starts. The encoder may emit
  // several rmoveto for one source contour when a single movement is split, so this equals the
  // contour count only for outlines whose deltas fit the operand range.
  int moveToCount = 0;
};

static DecodedCharStringBounds DecodeCharStringXBounds(const std::vector<uint8_t>& charString) {
  DecodedCharStringBounds result = {};
  std::vector<float> operands;
  float x = 0;
  size_t index = 0;
  while (index < charString.size()) {
    uint8_t value = charString[index++];
    if (value >= 32 && value <= 246) {
      operands.push_back(static_cast<float>(value) - 139.0f);
      continue;
    }
    if (value >= 247 && value <= 250 && index < charString.size()) {
      operands.push_back(static_cast<float>((value - 247) * 256 + charString[index++] + 108));
      continue;
    }
    if (value >= 251 && value <= 254 && index < charString.size()) {
      operands.push_back(-static_cast<float>((value - 251) * 256 + charString[index++] + 108));
      continue;
    }
    if (value == 28 && index + 1 < charString.size()) {
      auto integer = static_cast<int16_t>((static_cast<uint16_t>(charString[index]) << 8) |
                                          charString[index + 1]);
      index += 2;
      operands.push_back(static_cast<float>(integer));
      continue;
    }
    if (value == 255 && index + 3 < charString.size()) {
      auto fixed = static_cast<int32_t>((static_cast<uint32_t>(charString[index]) << 24) |
                                        (static_cast<uint32_t>(charString[index + 1]) << 16) |
                                        (static_cast<uint32_t>(charString[index + 2]) << 8) |
                                        charString[index + 3]);
      index += 4;
      operands.push_back(static_cast<float>(fixed) / 65536.0f);
      continue;
    }
    if ((value == 21 || value == 5) && operands.size() == 2) {
      if (value == 21) {
        result.moveToCount++;
      }
      x += operands[0];
    } else if (value == 8 && operands.size() == 6) {
      x += operands[0] + operands[2] + operands[4];
    } else if (value == 14) {
      result.valid = true;
      break;
    } else {
      return {};
    }
    result.minX = std::min(result.minX, x);
    result.maxX = std::max(result.maxX, x);
    operands.clear();
  }
  return result;
}

static std::vector<std::string> GetHtmlTestFiles() {
  std::vector<std::string> files = {};
  auto dir = ProjectPath::Absolute("resources/pagx_to_html");
  if (!std::filesystem::exists(dir)) {
    return files;
  }
  for (const auto& entry : std::filesystem::directory_iterator(dir)) {
    if (entry.path().extension() == ".pagx") {
      files.push_back(entry.path().string());
    }
  }
  std::sort(files.begin(), files.end());
  return files;
}

static std::string WrapHtmlDocument(const std::string& fragment, int width, int height) {
  return "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><style>"
         "body{margin:0;padding:0;background:transparent;width:" +
         std::to_string(width) + "px;height:" + std::to_string(height) +
         "px;overflow:hidden}</style></head>\n<body>\n" + fragment + "\n</body></html>";
}

// Result of exporting one PAGX sample into a wrapped HTML file on disk.
struct ExportedSample {
  bool success = false;  // false when load/export fails; inspect logs for the reason
  int width = 0;         // document width, needed by screenshot callers
  int height = 0;        // document height, same
  std::string htmlPath;  // absolute path of the wrapped HTML file written to disk
};

// Generates the wrapped HTML for one PAGX sample and writes it next to `outDir`. Rasterizes
// any Diamond / tiled-ImagePattern / PlusDarker fills into `outDir/static-img/` using a
// per-sample name prefix so multiple samples can share that single directory without id
// collisions. This helper is shared by BatchConvertAll (structural smoke test) and
// HtmlScreenshotCompare (Puppeteer pixel comparison) so the two paths stay in lockstep —
// any change to HTMLExportOptions, wrapper contents, or output paths needs to happen here
// and affect both call sites at once.
static ExportedSample ExportSampleHtmlToFile(const std::string& pagxPath,
                                             const std::string& outDir) {
  ExportedSample result;
  auto baseName = std::filesystem::path(pagxPath).stem().string();
  result.htmlPath = outDir + "/" + baseName + ".html";

  auto doc = pagx::PAGXImporter::FromFile(pagxPath);
  if (!doc) {
    std::cerr << "ExportSampleHtmlToFile: failed to load " << pagxPath << "\n";
    return result;
  }

  result.width = static_cast<int>(doc->width);
  result.height = static_cast<int>(doc->height);

  pagx::HTMLExportOptions opts;
  // Resource directory follows the new HTMLExporter convention: sibling directory named after
  // the HTML file stem. Multiple samples in the same outDir therefore get independent asset
  // sub-directories (outDir/<baseName>/), no filename-prefix gymnastics required.
  auto resourceDir = outDir + "/" + baseName;
  auto fragment =
      pagx::HTMLExporter::ToHTML(*doc, resourceDir, pagx::HTMLOutputMode::Fragment, opts);
  if (fragment.empty()) {
    std::cerr << "ExportSampleHtmlToFile: ToHTML returned empty for " << baseName << "\n";
    return result;
  }
  if (fragment.find("data-pagx-version") == std::string::npos) {
    std::cerr << "ExportSampleHtmlToFile: missing data-pagx-version in " << baseName << "\n";
    return result;
  }

  auto fullHtml = WrapHtmlDocument(fragment, result.width, result.height);
  std::ofstream htmlFile(result.htmlPath, std::ios::binary);
  if (!htmlFile) {
    std::cerr << "ExportSampleHtmlToFile: cannot open " << result.htmlPath << " for writing\n";
    return result;
  }
  htmlFile.write(fullHtml.data(), static_cast<std::streamsize>(fullHtml.size()));

  result.success = true;
  return result;
}

// =============================================================================
// Batch test: ensure every .pagx file in resources/pagx_to_html/ converts successfully
// =============================================================================

CLI_TEST(PAGXHtmlTest, BatchConvertAll) {
  auto files = GetHtmlTestFiles();
  ASSERT_FALSE(files.empty()) << "No .pagx files found in resources/pagx_to_html/";
  auto outDir = ProjectPath::Absolute("test/out/PAGXHtmlTest");
  std::filesystem::create_directories(outDir);
  for (const auto& filePath : files) {
    auto result = ExportSampleHtmlToFile(filePath, outDir);
    EXPECT_TRUE(result.success) << "Failed to export: " << filePath;
  }
}

// =============================================================================
// Root document
// =============================================================================

CLI_TEST(PAGXHtmlTest, TargetViewZipExportRejected) {
  auto doc = pagx::PAGXImporter::FromXML(
      "<pagx width=\"100\" height=\"100\" targetLayer=\"@target\" outputBounds=\"0,0,50,50\">"
      "<Layer id=\"target\"><Rectangle position=\"50,50\" size=\"100,100\"/>"
      "<Fill color=\"#3366FF\"/></Layer></pagx>");
  ASSERT_NE(doc, nullptr);
  const std::string expected =
      "HTML export does not support documents with targetLayer/outputBounds.";

  std::string error;
  EXPECT_EQ(pagx::HTMLExporter::ToData(*doc, {}, &error), nullptr);
  EXPECT_EQ(error, expected);

  std::string htmlError;
  auto html = pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/PAGXHtmlTest"),
                                         pagx::HTMLOutputMode::Fragment, {}, &htmlError);
  EXPECT_TRUE(html.empty());
  EXPECT_EQ(htmlError, expected);

  auto outPath = ProjectPath::Absolute("test/out/PAGXHtmlTest/target_view_rejected.html");
  std::filesystem::remove(outPath);
  std::string fileError;
  EXPECT_FALSE(pagx::HTMLExporter::ToFile(*doc, outPath, {}, &fileError));
  EXPECT_EQ(fileError, expected);
  EXPECT_FALSE(std::filesystem::exists(outPath));
}

CLI_TEST(PAGXHtmlTest, RootDocument) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/root_document.pagx"));
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("data-pagx-version"), std::string::npos);
  EXPECT_NE(html.find("width: 320px"), std::string::npos);
  EXPECT_NE(html.find("height: 220px"), std::string::npos);
  EXPECT_NE(html.find("overflow: hidden"), std::string::npos);
  EXPECT_NE(html.find("position: relative"), std::string::npos);
  EXPECT_NE(html.find("data-pagx-version"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, FullDocumentKeepsOriginalSizeAndAllowsScrolling) {
  auto doc = pagx::PAGXImporter::FromFile(
      ProjectPath::Absolute("resources/pagx_to_html/root_document.pagx"));
  ASSERT_TRUE(doc != nullptr);
  auto tmpAssets = ProjectPath::Absolute("test/out/PAGXHtmlTest/tmp-assets");
  auto html = pagx::HTMLExporter::ToHTML(*doc, tmpAssets, pagx::HTMLOutputMode::FullDocument);
  ASSERT_FALSE(html.empty());

  EXPECT_NE(html.find("name=\"viewport\""), std::string::npos);
  EXPECT_NE(html.find("data-pagx-viewport"), std::string::npos);
  EXPECT_NE(html.find("html { margin:0;padding:0;min-width:320px;min-height:220px }"),
            std::string::npos);
  EXPECT_NE(html.find("body { margin:0;padding:0;width:320px;height:220px;overflow:auto"),
            std::string::npos);
  EXPECT_NE(html.find("style=\"position:relative;width:320px;height:220px;overflow:visible\""),
            std::string::npos);
  EXPECT_EQ(html.find("const scale=availableWidth/designWidth"), std::string::npos);
  EXPECT_EQ(html.find("canvas.style.transform='scale('+scale+')'"), std::string::npos);
  EXPECT_EQ(html.find("new ResizeObserver(resize).observe(viewport)"), std::string::npos);
}

// =============================================================================
// Layer attributes
// =============================================================================

CLI_TEST(PAGXHtmlTest, LayerVisibility) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/layer_visibility.pagx"));
  ASSERT_FALSE(html.empty());
  // Accept either the class form ("display: none" in a CSS rule) or the inlined form
  // ("display:none" in a style="..." attribute) — both are valid Pretty output.
  EXPECT_TRUE(html.find("display: none") != std::string::npos ||
              html.find("display:none") != std::string::npos);
}

CLI_TEST(PAGXHtmlTest, LayerAlpha) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/layer_alpha.pagx"));
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("opacity: 0.3"), std::string::npos);
  EXPECT_NE(html.find("opacity: 0.7"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, LayerTransformXY) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/layer_transform_xy.pagx"));
  ASSERT_FALSE(html.empty());
  // Layer x/y resolve to renderPosition and are emitted as left/top on absolute-positioned layers.
  EXPECT_NE(html.find("left: 55px"), std::string::npos);
  EXPECT_NE(html.find("left: 145px"), std::string::npos);
  EXPECT_NE(html.find("top: 50px"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, LayerTransformMatrix) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/layer_transform_matrix.pagx"));
  ASSERT_FALSE(html.empty());
  // A 45-degree rotation matrix is simplified to rotate(45deg) instead of matrix(...).
  EXPECT_NE(html.find("rotate("), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, LayerTransformMatrix3D) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/layer_transform_matrix3d.pagx"));
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("matrix3d("), std::string::npos);
  // Accept both Pretty class-rule ("transform-style: preserve-3d") and inlined
  // ("transform-style:preserve-3d") forms.
  EXPECT_TRUE(html.find("transform-style: preserve-3d") != std::string::npos ||
              html.find("transform-style:preserve-3d") != std::string::npos);
}

CLI_TEST(PAGXHtmlTest, LayerStaticZUsesMatrix3DTransform) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("zLayer");
  layer->z = 30;
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->size = {20, 20};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = doc->makeNode<pagx::SolidColor>();
  layer->contents.push_back(ellipse);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto html = ConvertToHTML(doc);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("matrix3d(1,0,0,0,0,1,0,0,0,0,1,0,0,0,30,1)"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, LayerTransformComponentsUseMatrix3DTransform) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>("componentLayer");
  layer->x = 10;
  layer->scaleX = 2;
  layer->scaleY = 3;
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->size = {20, 20};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = doc->makeNode<pagx::SolidColor>();
  layer->contents.push_back(ellipse);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto html = ConvertToHTML(doc);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("matrix3d(2,0,0,0,0,3,0,0,0,0,1,0,10,0,0,1)"), std::string::npos);
  EXPECT_EQ(html.find("left:10px"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, LayerAuthoredXYAddsToConstraintPosition) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* parent = doc->makeNode<pagx::Layer>("parent");
  parent->width = 200;
  parent->height = 100;
  auto* layer = doc->makeNode<pagx::Layer>("localPosition");
  layer->x = 20;
  layer->y = 10;
  layer->width = 20;
  layer->height = 20;
  layer->left = 100;
  layer->top = 30;
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->size = {20, 20};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = doc->makeNode<pagx::SolidColor>();
  layer->contents.push_back(ellipse);
  layer->contents.push_back(fill);
  parent->children.push_back(layer);
  doc->layers.push_back(parent);

  auto html = ConvertToHTML(doc, options);
  auto tag = FindTagContaining(html, "id=\"localPosition\"");
  ASSERT_FALSE(tag.empty());
  EXPECT_NE(tag.find("left:100px"), std::string::npos);
  EXPECT_NE(tag.find("top:30px"), std::string::npos);
  EXPECT_NE(tag.find("transform:translate(20px,10px)"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, FlexLayerAuthoredXYAddsToFlowSlotWithoutEncodingSlot) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* parent = doc->makeNode<pagx::Layer>("flexParent");
  parent->width = 200;
  parent->height = 100;
  parent->layout = pagx::LayoutMode::Horizontal;
  auto* leading = doc->makeNode<pagx::Layer>("leading");
  leading->width = 20;
  leading->height = 20;
  parent->children.push_back(leading);
  auto* layer = doc->makeNode<pagx::Layer>("flexLocal");
  layer->x = 5;
  layer->y = 3;
  layer->width = 20;
  layer->height = 20;
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->size = {20, 20};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = doc->makeNode<pagx::SolidColor>();
  layer->contents.push_back(ellipse);
  layer->contents.push_back(fill);
  parent->children.push_back(layer);
  doc->layers.push_back(parent);

  auto html = ConvertToHTML(doc, options);
  auto tag = FindTagContaining(html, "id=\"flexLocal\"");
  ASSERT_FALSE(tag.empty());
  EXPECT_EQ(tag.find("left:"), std::string::npos);
  EXPECT_EQ(tag.find("top:"), std::string::npos);
  EXPECT_NE(tag.find("transform:translate(5px,3px)"), std::string::npos);
}

static std::shared_ptr<pagx::PAGXDocument> MakeMatrix3DPositionDocument(bool constrained) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* parent = doc->makeNode<pagx::Layer>("parent");
  parent->width = 200;
  parent->height = 200;
  auto* layer = doc->makeNode<pagx::Layer>("matrix3DLayer");
  layer->x = 50;
  layer->y = 60;
  layer->width = 30;
  layer->height = 40;
  if (constrained) {
    layer->left = 5;
    layer->top = 7;
    parent->children.push_back(layer);
    doc->layers.push_back(parent);
  } else {
    doc->layers.push_back(layer);
  }
  layer->matrix3D.values[12] = 10;
  layer->matrix3D.values[13] = 20;
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->size = {20, 20};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = doc->makeNode<pagx::SolidColor>();
  layer->contents.push_back(ellipse);
  layer->contents.push_back(fill);
  return doc;
}

CLI_TEST(PAGXHtmlTest, LayerMatrix3DOverridesAuthoredXYAndKeepsLayoutPosition) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;

  auto authoredDoc = MakeMatrix3DPositionDocument(false);
  auto authoredHtml = ConvertToHTML(authoredDoc, options);
  auto authoredTag = FindTagContaining(authoredHtml, "matrix3d(");
  ASSERT_FALSE(authoredTag.empty());
  EXPECT_NE(authoredTag.find("matrix3d(1,0,0,0,0,1,0,0,0,0,1,0,10,20,0,1)"), std::string::npos);
  EXPECT_EQ(authoredTag.find("translate("), std::string::npos);
  EXPECT_EQ(authoredHtml.find("left:50px"), std::string::npos);
  EXPECT_EQ(authoredHtml.find("left: 50px"), std::string::npos);
  EXPECT_EQ(authoredHtml.find("top:60px"), std::string::npos);
  EXPECT_EQ(authoredHtml.find("top: 60px"), std::string::npos);

  auto constrainedDoc = MakeMatrix3DPositionDocument(true);
  auto constrainedHtml = ConvertToHTML(constrainedDoc, options);
  auto constrainedTag = FindTagContaining(constrainedHtml, "matrix3d(");
  ASSERT_FALSE(constrainedTag.empty());
  EXPECT_NE(constrainedTag.find("left:5px"), std::string::npos);
  EXPECT_NE(constrainedTag.find("top:7px"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, FlexMatrix3DKeepsFlowSlotWithoutAddingSlotToTransform) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* parent = doc->makeNode<pagx::Layer>("flexParent");
  parent->width = 200;
  parent->height = 100;
  parent->layout = pagx::LayoutMode::Horizontal;
  auto* leading = doc->makeNode<pagx::Layer>("leadingFlexItem");
  leading->width = 20;
  leading->height = 40;
  parent->children.push_back(leading);
  auto* layer = doc->makeNode<pagx::Layer>("flexMatrix3D");
  layer->x = 50;
  layer->y = 60;
  layer->width = 30;
  layer->height = 40;
  layer->matrix3D.values[12] = 10;
  layer->matrix3D.values[13] = 20;
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->size = {20, 20};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = doc->makeNode<pagx::SolidColor>();
  layer->contents.push_back(ellipse);
  layer->contents.push_back(fill);
  parent->children.push_back(layer);
  doc->layers.push_back(parent);

  auto html = ConvertToHTML(doc, options);
  auto tag = FindTagContaining(html, "matrix3d(");
  ASSERT_FALSE(tag.empty());
  EXPECT_EQ(tag.find("left:"), std::string::npos);
  EXPECT_EQ(tag.find("top:"), std::string::npos);
  EXPECT_NE(tag.find("matrix3d(1,0,0,0,0,1,0,0,0,0,1,0,10,20,0,1)"), std::string::npos);
  auto layoutPosition = layer->layoutPosition();
  EXPECT_FLOAT_EQ(layoutPosition.x, 20);
  EXPECT_FLOAT_EQ(layoutPosition.y, 0);
}

static pagx::Layer* AddEllipseLayer(pagx::PAGXDocument* doc, const std::string& id) {
  auto* layer = doc->makeNode<pagx::Layer>(id);
  layer->width = 40;
  layer->height = 40;
  auto* ellipse = doc->makeNode<pagx::Ellipse>();
  ellipse->size = {20, 20};
  auto* fill = doc->makeNode<pagx::Fill>();
  fill->color = doc->makeNode<pagx::SolidColor>();
  layer->contents.push_back(ellipse);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);
  return layer;
}

CLI_TEST(PAGXHtmlTest, LayerTransformPriority) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* positionLayer = AddEllipseLayer(doc.get(), "positionLayer");
  positionLayer->x = 10;
  positionLayer->y = 10;
  auto* matrixLayer = AddEllipseLayer(doc.get(), "matrixLayer");
  matrixLayer->x = 999;
  matrixLayer->y = 999;
  matrixLayer->matrix = pagx::Matrix::Translate(10, 10);
  auto* matrix3DLayer = AddEllipseLayer(doc.get(), "matrix3DLayer");
  matrix3DLayer->x = 999;
  matrix3DLayer->y = 999;
  matrix3DLayer->matrix = pagx::Matrix::Translate(40, 50);
  matrix3DLayer->matrix3D.values[12] = 30;
  matrix3DLayer->matrix3D.values[13] = 40;

  auto html = ConvertToHTML(doc, options);
  ASSERT_FALSE(html.empty());
  auto positionTag = FindTagContaining(html, "id=\"positionLayer\"");
  auto matrixTag = FindTagContaining(html, "id=\"matrixLayer\"");
  auto matrix3DTag = FindTagContaining(html, "id=\"matrix3DLayer\"");
  ASSERT_FALSE(positionTag.empty());
  ASSERT_FALSE(matrixTag.empty());
  ASSERT_FALSE(matrix3DTag.empty());
  EXPECT_NE(positionTag.find("left:10px"), std::string::npos);
  EXPECT_NE(positionTag.find("top:10px"), std::string::npos);
  EXPECT_EQ(html.find("left:999px"), std::string::npos);
  EXPECT_EQ(html.find("left: 999px"), std::string::npos);
  EXPECT_EQ(html.find("top:999px"), std::string::npos);
  EXPECT_EQ(html.find("top: 999px"), std::string::npos);
  EXPECT_NE(matrixTag.find("translate(10px,10px)"), std::string::npos);
  EXPECT_NE(matrix3DTag.find("matrix3d(1,0,0,0,0,1,0,0,0,0,1,0,30,40,0,1)"), std::string::npos);
  EXPECT_EQ(html.find("translate(40px,50px)"), std::string::npos);
  EXPECT_EQ(matrix3DTag.find("left:999px"), std::string::npos);
  EXPECT_EQ(matrix3DTag.find("top:999px"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, LayerBlendModes) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/layer_blend_modes.pagx"));
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("mix-blend-mode: multiply"), std::string::npos);
  EXPECT_NE(html.find("mix-blend-mode: screen"), std::string::npos);
  EXPECT_NE(html.find("mix-blend-mode: overlay"), std::string::npos);
  EXPECT_NE(html.find("mix-blend-mode: darken"), std::string::npos);
  EXPECT_NE(html.find("mix-blend-mode: lighten"), std::string::npos);
  EXPECT_NE(html.find("mix-blend-mode: color-dodge"), std::string::npos);
  EXPECT_NE(html.find("mix-blend-mode: color-burn"), std::string::npos);
  EXPECT_NE(html.find("mix-blend-mode: hard-light"), std::string::npos);
  EXPECT_NE(html.find("mix-blend-mode: soft-light"), std::string::npos);
  EXPECT_NE(html.find("mix-blend-mode: difference"), std::string::npos);
  EXPECT_NE(html.find("mix-blend-mode: exclusion"), std::string::npos);
  EXPECT_NE(html.find("mix-blend-mode: hue"), std::string::npos);
  EXPECT_NE(html.find("mix-blend-mode: saturation"), std::string::npos);
  EXPECT_NE(html.find("mix-blend-mode: luminosity"), std::string::npos);
  EXPECT_NE(html.find("mix-blend-mode: plus-lighter"), std::string::npos);
  // plusDarker has no CSS equivalent — should have some fallback
}

CLI_TEST(PAGXHtmlTest, LayerGroupOpacity) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/layer_group_opacity.pagx"));
  ASSERT_FALSE(html.empty());
  // groupOpacity=true: opacity on the parent div
  // groupOpacity=false: opacity distributed to children
  EXPECT_NE(html.find("opacity: 0.5"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, GlassStylePreservesBaseContent) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(R"(
<pagx width="120" height="120">
  <Layer id="glass-layer" left="0" right="0" top="0" bottom="0">
    <Rectangle position="60,60" size="80,60" roundness="12"/>
    <Fill color="#336699"/>
    <GlassStyle refraction="70" frost="8"/>
  </Layer>
</pagx>)",
                                options);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("id=\"glass-layer\""), std::string::npos);
  EXPECT_TRUE(html.find("width:80px") != std::string::npos ||
              html.find("width: 80px") != std::string::npos);
  EXPECT_EQ(html.find("backdrop-filter"), std::string::npos);
  EXPECT_EQ(html.find("GlassStyle"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, MultipleDropShadowStylesUseOneFilterSource) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/unit/drop_shadow_styles.pagx"), options);
  ASSERT_FALSE(html.empty());
  size_t filterCount = 0;
  for (size_t pos = 0; (pos = html.find("<filter ", pos)) != std::string::npos; pos++) {
    filterCount++;
  }
  EXPECT_EQ(filterCount, static_cast<size_t>(1));
  EXPECT_EQ(html.find(") url(#filter"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, ParentDropShadowWithShadowedChildAvoidsWrapperFilter) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/unit/parent_child_drop_shadow.pagx"), options);
  ASSERT_FALSE(html.empty());

  auto idPos = html.find("id=\"parent\"");
  ASSERT_NE(idPos, std::string::npos);
  auto tagStart = html.rfind('<', idPos);
  ASSERT_NE(tagStart, std::string::npos);
  auto tagEnd = html.find('>', idPos);
  ASSERT_NE(tagEnd, std::string::npos);
  auto tag = html.substr(tagStart, tagEnd - tagStart);
  EXPECT_EQ(tag.find("filter:"), std::string::npos);
  EXPECT_NE(html.find("box-shadow:0 5px 10px rgba(0,0,0,0.102)"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, LayerNesting) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/layer_nesting.pagx"));
  ASSERT_FALSE(html.empty());
  // Nested layers produce multiple <div> elements inside the root.
  EXPECT_NE(html.find("<div"), std::string::npos);
}

// =============================================================================
// Geometry elements
// =============================================================================

CLI_TEST(PAGXHtmlTest, GeometryRectangle) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/geometry_rectangle.pagx"));
  ASSERT_FALSE(html.empty());
  // CSS path: div with border-radius
  EXPECT_NE(html.find("border-radius"), std::string::npos);
  // Check center-point conversion: center=50,50 size=80,60 → left=10px, top=20px
  EXPECT_NE(html.find("width: 80px"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, RectangleStrokeRoundnessIsClampedToBounds) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/unit/rectangle_stroke_roundness.pagx"),
      options);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("rx=\"18\""), std::string::npos);
  EXPECT_NE(html.find("ry=\"18\""), std::string::npos);
  EXPECT_EQ(html.find("rx=\"80\""), std::string::npos);
  EXPECT_EQ(html.find("ry=\"80\""), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, GeometryEllipse) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/geometry_ellipse.pagx"));
  ASSERT_FALSE(html.empty());
  // Accept both class-rule and inlined forms.
  EXPECT_TRUE(html.find("border-radius: 50%") != std::string::npos ||
              html.find("border-radius:50%") != std::string::npos);
}

CLI_TEST(PAGXHtmlTest, DashedEllipseIsExportedAsTopStartedPath) {
  auto html = LoadXMLAndConvert(R"(
    <pagx width="200" height="200">
      <Layer width="200" height="200">
        <Ellipse position="100,100" size="80,80"/>
        <Stroke color="#000000" width="4" dashes="10,6"/>
      </Layer>
    </pagx>)");
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "stroke-dasharray");
  ASSERT_FALSE(tag.empty());
  // `<ellipse>` always begins its contour at 3 o'clock and can only draw the default direction,
  // while a PAGX Ellipse begins at 12 o'clock and honours `reversed`. A dash pattern is measured
  // from the contour start and wraps at the closing seam, so a constant offset on `<ellipse>`
  // cannot align it around the whole contour: the seam stays at a different point and the pattern
  // jumps there by the perimeter modulo the dash period. The 80x80 oval with a "10,6" pattern is
  // deliberately non-integral (80*pi mod 16 = 11.33), so the seam cannot hide the mismatch.
  EXPECT_EQ(tag.find("<ellipse"), std::string::npos);
  ASSERT_NE(tag.find("<path"), std::string::npos);
  auto d = FindAttribute(tag, "d");
  ASSERT_FALSE(d.empty());
  auto path = pagx::PathDataFromSVGString(d);
  ASSERT_GE(path.verbs().size(), 4u);
  ASSERT_GE(path.points().size(), 4u);
  EXPECT_EQ(path.verbs()[0], pagx::PathVerb::Move);
  EXPECT_EQ(path.verbs()[1], pagx::PathVerb::Cubic);
  // Top centre, then the first segment heads right towards 3 o'clock.
  EXPECT_NEAR(path.points()[0].x, 100.0f, 0.01f);
  EXPECT_NEAR(path.points()[0].y, 60.0f, 0.01f);
  EXPECT_GT(path.points()[1].x, path.points()[0].x);
  EXPECT_NEAR(path.points()[3].x, 140.0f, 0.01f);
  EXPECT_NEAR(path.points()[3].y, 100.0f, 0.01f);
}

CLI_TEST(PAGXHtmlTest, ReversedDashedEllipseIsExportedAsTopStartedPath) {
  auto html = LoadXMLAndConvert(R"(
    <pagx width="200" height="200">
      <Layer width="200" height="200">
        <Ellipse position="100,100" size="80,80" reversed="true"/>
        <Stroke color="#000000" width="4" dashes="10,6"/>
      </Layer>
    </pagx>)");
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "stroke-dasharray");
  ASSERT_FALSE(tag.empty());
  EXPECT_EQ(tag.find("<ellipse"), std::string::npos);
  ASSERT_NE(tag.find("<path"), std::string::npos);
  auto d = FindAttribute(tag, "d");
  ASSERT_FALSE(d.empty());
  auto path = pagx::PathDataFromSVGString(d);
  ASSERT_GE(path.verbs().size(), 4u);
  ASSERT_GE(path.points().size(), 4u);
  EXPECT_EQ(path.verbs()[0], pagx::PathVerb::Move);
  EXPECT_EQ(path.verbs()[1], pagx::PathVerb::Cubic);
  // The same top centre start, but the first segment heads left towards 9 o'clock.
  EXPECT_NEAR(path.points()[0].x, 100.0f, 0.01f);
  EXPECT_NEAR(path.points()[0].y, 60.0f, 0.01f);
  EXPECT_LT(path.points()[1].x, path.points()[0].x);
  EXPECT_NEAR(path.points()[3].x, 60.0f, 0.01f);
  EXPECT_NEAR(path.points()[3].y, 100.0f, 0.01f);
}

// The parameterization comes from the native oval: top midpoint, then 3, 6 and 9 o'clock clockwise,
// closing back onto the start point. The semi-axes differ (40 against 30), so swapping the x and y
// control offsets moves the checked control points even though the four anchors stay put.
CLI_TEST(PAGXHtmlTest, DashedEllipseFollowsTheNativeContourOrder) {
  auto html = LoadXMLAndConvert(R"(
    <pagx width="240" height="200">
      <Layer width="240" height="200">
        <Ellipse position="120,100" size="80,60"/>
        <Stroke color="#000000" width="4" dashes="10,6"/>
      </Layer>
    </pagx>)");
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "stroke-dasharray");
  ASSERT_FALSE(tag.empty());
  auto d = FindAttribute(tag, "d");
  ASSERT_FALSE(d.empty());
  auto path = pagx::PathDataFromSVGString(d);
  ASSERT_EQ(path.verbs().size(), 6u);
  ASSERT_EQ(path.points().size(), 13u);
  EXPECT_EQ(path.verbs()[0], pagx::PathVerb::Move);
  for (size_t i = 1; i <= 4; i++) {
    EXPECT_EQ(path.verbs()[i], pagx::PathVerb::Cubic);
  }
  EXPECT_EQ(path.verbs().back(), pagx::PathVerb::Close);
  // Anchors: top midpoint, 3, 6, 9 o'clock, then back onto the start point.
  EXPECT_NEAR(path.points()[0].x, 120.0f, 0.01f);
  EXPECT_NEAR(path.points()[0].y, 70.0f, 0.01f);
  EXPECT_NEAR(path.points()[3].x, 160.0f, 0.01f);
  EXPECT_NEAR(path.points()[3].y, 100.0f, 0.01f);
  EXPECT_NEAR(path.points()[6].x, 120.0f, 0.01f);
  EXPECT_NEAR(path.points()[6].y, 130.0f, 0.01f);
  EXPECT_NEAR(path.points()[9].x, 80.0f, 0.01f);
  EXPECT_NEAR(path.points()[9].y, 100.0f, 0.01f);
  EXPECT_NEAR(path.points()[12].x, 120.0f, 0.01f);
  EXPECT_NEAR(path.points()[12].y, 70.0f, 0.01f);
  // Quarter-oval control offsets use 4/3*(sqrt(2)-1) scaled by the matching semi-axis: the first
  // control leaves along the top by rx, the second arrives on the 3 o'clock anchor by ry.
  EXPECT_NEAR(path.points()[1].x, 142.0914f, 0.01f);
  EXPECT_NEAR(path.points()[1].y, 70.0f, 0.01f);
  EXPECT_NEAR(path.points()[2].x, 160.0f, 0.01f);
  EXPECT_NEAR(path.points()[2].y, 83.4315f, 0.01f);
}

CLI_TEST(PAGXHtmlTest, ReversedDashedEllipseFollowsTheNativeContourOrder) {
  auto html = LoadXMLAndConvert(R"(
    <pagx width="240" height="200">
      <Layer width="240" height="200">
        <Ellipse position="120,100" size="80,60" reversed="true"/>
        <Stroke color="#000000" width="4" dashes="10,6"/>
      </Layer>
    </pagx>)");
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "stroke-dasharray");
  ASSERT_FALSE(tag.empty());
  auto d = FindAttribute(tag, "d");
  ASSERT_FALSE(d.empty());
  auto path = pagx::PathDataFromSVGString(d);
  ASSERT_EQ(path.verbs().size(), 6u);
  ASSERT_EQ(path.points().size(), 13u);
  EXPECT_EQ(path.verbs()[0], pagx::PathVerb::Move);
  for (size_t i = 1; i <= 4; i++) {
    EXPECT_EQ(path.verbs()[i], pagx::PathVerb::Cubic);
  }
  EXPECT_EQ(path.verbs().back(), pagx::PathVerb::Close);
  // Same anchors in reverse order: top midpoint, 9, 6, 3 o'clock, back onto the start point.
  EXPECT_NEAR(path.points()[0].x, 120.0f, 0.01f);
  EXPECT_NEAR(path.points()[0].y, 70.0f, 0.01f);
  EXPECT_NEAR(path.points()[3].x, 80.0f, 0.01f);
  EXPECT_NEAR(path.points()[3].y, 100.0f, 0.01f);
  EXPECT_NEAR(path.points()[6].x, 120.0f, 0.01f);
  EXPECT_NEAR(path.points()[6].y, 130.0f, 0.01f);
  EXPECT_NEAR(path.points()[9].x, 160.0f, 0.01f);
  EXPECT_NEAR(path.points()[9].y, 100.0f, 0.01f);
  EXPECT_NEAR(path.points()[12].x, 120.0f, 0.01f);
  EXPECT_NEAR(path.points()[12].y, 70.0f, 0.01f);
  EXPECT_NEAR(path.points()[1].x, 97.9086f, 0.01f);
  EXPECT_NEAR(path.points()[1].y, 70.0f, 0.01f);
  EXPECT_NEAR(path.points()[2].x, 80.0f, 0.01f);
  EXPECT_NEAR(path.points()[2].y, 83.4315f, 0.01f);
}

// A stroke without a dash pattern has no arc-length consumer, so the semantic element is kept.
CLI_TEST(PAGXHtmlTest, PlainStrokedEllipseKeepsTheEllipseElement) {
  auto html = LoadXMLAndConvert(R"(
    <pagx width="240" height="200">
      <Layer width="240" height="200">
        <Ellipse position="120,100" size="80,60"/>
        <Stroke color="#000000" width="4"/>
      </Layer>
    </pagx>)");
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "stroke-width");
  ASSERT_FALSE(tag.empty());
  EXPECT_NE(tag.find("<ellipse"), std::string::npos);
  EXPECT_EQ(tag.find("<path"), std::string::npos);
  EXPECT_EQ(tag.find("stroke-dasharray"), std::string::npos);
  auto cx = FindAttribute(tag, "cx");
  auto cy = FindAttribute(tag, "cy");
  auto rx = FindAttribute(tag, "rx");
  auto ry = FindAttribute(tag, "ry");
  ASSERT_FALSE(cx.empty());
  ASSERT_FALSE(cy.empty());
  ASSERT_FALSE(rx.empty());
  ASSERT_FALSE(ry.empty());
  EXPECT_NEAR(std::stof(cx), 120.0f, 0.01f);
  EXPECT_NEAR(std::stof(cy), 100.0f, 0.01f);
  EXPECT_NEAR(std::stof(rx), 40.0f, 0.01f);
  EXPECT_NEAR(std::stof(ry), 30.0f, 0.01f);
}

// A reversed rounded rectangle starts at the right edge's upper tangent and rounds the top-right
// corner counter-clockwise before walking the top edge towards the left. Reordering the edges
// without reordering the corners would keep the sweep flag of a clockwise traversal, which turns
// every corner inwards and offsets the dash pattern along the wrong contour.
CLI_TEST(PAGXHtmlTest, ReversedDashedRoundedRectKeepsTheNativeContour) {
  auto html = LoadXMLAndConvert(R"(
    <pagx width="240" height="200">
      <Layer width="240" height="200">
        <Rectangle position="120,100" size="200,140" roundness="30" reversed="true"/>
        <Stroke color="#000000" width="4" dashes="10,6"/>
      </Layer>
    </pagx>)");
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "stroke-dasharray");
  ASSERT_FALSE(tag.empty());
  auto d = FindAttribute(tag, "d");
  ASSERT_FALSE(d.empty());
  auto path = pagx::PathDataFromSVGString(d);
  ASSERT_GE(path.verbs().size(), 9u);
  ASSERT_GE(path.points().size(), 16u);
  EXPECT_EQ(path.verbs()[0], pagx::PathVerb::Move);
  EXPECT_EQ(path.verbs().back(), pagx::PathVerb::Close);
  // Start on the right edge's upper tangent: (x + w, y + roundness).
  EXPECT_NEAR(path.points()[0].x, 220.0f, 0.01f);
  EXPECT_NEAR(path.points()[0].y, 60.0f, 0.01f);
  // The first segment rounds the top-right corner up to the top tangent, so its control point
  // stays on the right edge and moves upwards; an inverted corner would move leftwards instead.
  ASSERT_EQ(path.verbs()[1], pagx::PathVerb::Cubic);
  EXPECT_NEAR(path.points()[1].x, 220.0f, 0.1f);
  EXPECT_LT(path.points()[1].y, 60.0f);
  EXPECT_NEAR(path.points()[3].x, 190.0f, 0.01f);
  EXPECT_NEAR(path.points()[3].y, 30.0f, 0.01f);
  // Then the top edge is walked towards the left.
  ASSERT_EQ(path.verbs()[2], pagx::PathVerb::Line);
  EXPECT_NEAR(path.points()[4].x, 50.0f, 0.01f);
  EXPECT_NEAR(path.points()[4].y, 30.0f, 0.01f);
  // Remaining corners, straight edges and the closing edge, in traversal order.
  ASSERT_EQ(path.verbs()[3], pagx::PathVerb::Cubic);
  EXPECT_NEAR(path.points()[7].x, 20.0f, 0.01f);
  EXPECT_NEAR(path.points()[7].y, 60.0f, 0.01f);
  ASSERT_EQ(path.verbs()[4], pagx::PathVerb::Line);
  EXPECT_NEAR(path.points()[8].x, 20.0f, 0.01f);
  EXPECT_NEAR(path.points()[8].y, 140.0f, 0.01f);
  ASSERT_EQ(path.verbs()[5], pagx::PathVerb::Cubic);
  EXPECT_NEAR(path.points()[11].x, 50.0f, 0.01f);
  EXPECT_NEAR(path.points()[11].y, 170.0f, 0.01f);
  ASSERT_EQ(path.verbs()[6], pagx::PathVerb::Line);
  EXPECT_NEAR(path.points()[12].x, 190.0f, 0.01f);
  EXPECT_NEAR(path.points()[12].y, 170.0f, 0.01f);
  ASSERT_EQ(path.verbs()[7], pagx::PathVerb::Cubic);
  EXPECT_NEAR(path.points()[15].x, 220.0f, 0.01f);
  EXPECT_NEAR(path.points()[15].y, 140.0f, 0.01f);
  EXPECT_EQ(path.verbs().back(), pagx::PathVerb::Close);
}

// The clockwise contour is unchanged: it leaves the same tangent downwards along the right edge.
CLI_TEST(PAGXHtmlTest, DashedRoundedRectKeepsTheClockwiseContour) {
  auto html = LoadXMLAndConvert(R"(
    <pagx width="240" height="200">
      <Layer width="240" height="200">
        <Rectangle position="120,100" size="200,140" roundness="30"/>
        <Stroke color="#000000" width="4" dashes="10,6"/>
      </Layer>
    </pagx>)");
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "stroke-dasharray");
  ASSERT_FALSE(tag.empty());
  auto d = FindAttribute(tag, "d");
  ASSERT_FALSE(d.empty());
  auto path = pagx::PathDataFromSVGString(d);
  ASSERT_GE(path.verbs().size(), 9u);
  EXPECT_EQ(path.verbs()[0], pagx::PathVerb::Move);
  EXPECT_NEAR(path.points()[0].x, 220.0f, 0.01f);
  EXPECT_NEAR(path.points()[0].y, 60.0f, 0.01f);
  ASSERT_EQ(path.verbs()[1], pagx::PathVerb::Line);
  EXPECT_NEAR(path.points()[1].x, 220.0f, 0.01f);
  EXPECT_NEAR(path.points()[1].y, 140.0f, 0.01f);
  ASSERT_EQ(path.verbs()[2], pagx::PathVerb::Cubic);
  EXPECT_NEAR(path.points()[4].x, 190.0f, 0.01f);
  EXPECT_NEAR(path.points()[4].y, 170.0f, 0.01f);
}

// A zero-roundness reversed rectangle keeps its top-right start and its plain edge order.
CLI_TEST(PAGXHtmlTest, ReversedDashedSquareRectKeepsTheTopRightStart) {
  auto html = LoadXMLAndConvert(R"(
    <pagx width="240" height="200">
      <Layer width="240" height="200">
        <Rectangle position="120,100" size="200,140" reversed="true"/>
        <Stroke color="#000000" width="4" dashes="10,6"/>
      </Layer>
    </pagx>)");
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "stroke-dasharray");
  ASSERT_FALSE(tag.empty());
  auto d = FindAttribute(tag, "d");
  ASSERT_FALSE(d.empty());
  auto path = pagx::PathDataFromSVGString(d);
  ASSERT_GE(path.verbs().size(), 5u);
  ASSERT_GE(path.points().size(), 4u);
  EXPECT_EQ(path.verbs()[0], pagx::PathVerb::Move);
  EXPECT_EQ(path.verbs().back(), pagx::PathVerb::Close);
  EXPECT_NEAR(path.points()[0].x, 220.0f, 0.01f);
  EXPECT_NEAR(path.points()[0].y, 30.0f, 0.01f);
  EXPECT_NEAR(path.points()[1].x, 20.0f, 0.01f);
  EXPECT_NEAR(path.points()[1].y, 30.0f, 0.01f);
  EXPECT_NEAR(path.points()[2].x, 20.0f, 0.01f);
  EXPECT_NEAR(path.points()[2].y, 170.0f, 0.01f);
  EXPECT_NEAR(path.points()[3].x, 220.0f, 0.01f);
  EXPECT_NEAR(path.points()[3].y, 170.0f, 0.01f);
}

CLI_TEST(PAGXHtmlTest, GeometryPolystar) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/geometry_polystar.pagx"));
  ASSERT_FALSE(html.empty());
  // Polystar always uses SVG path
  EXPECT_NE(html.find("<path"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, GeometryPath) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/geometry_path.pagx"));
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("<path"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, MergePathAvoidsDuplicateFillRuleAttributes) {
  auto html = LoadXMLAndConvert(R"(
<pagx width="120" height="120">
  <Layer left="0" right="0" top="0" bottom="0">
    <Path data="M10,10 L50,10 L50,50 L10,50 Z M20,20 L40,20 L40,40 L20,40 Z"/>
    <Fill color="#EC4899" fillRule="evenOdd"/>
  </Layer>
  <Layer left="0" right="0" top="0" bottom="0">
    <Rectangle position="30,80" size="40,40"/>
    <Ellipse position="50,80" size="40,40"/>
    <MergePath mode="append"/>
    <Fill color="#8B5CF6" fillRule="evenOdd"/>
  </Layer>
  <Layer left="0" right="0" top="0" bottom="0">
    <Rectangle position="80,30" size="40,40"/>
    <Ellipse position="100,30" size="40,40"/>
    <MergePath mode="intersect"/>
    <Fill color="#F59E0B" fillRule="evenOdd"/>
  </Layer>
  <Layer left="0" right="0" top="0" bottom="0">
    <Rectangle position="80,80" size="40,40"/>
    <Ellipse position="100,80" size="40,40"/>
    <MergePath mode="xor"/>
    <Fill color="#10B981" fillRule="evenOdd"/>
  </Layer>
</pagx>)");
  ASSERT_FALSE(html.empty());

  auto standaloneTag = FindTagContaining(html, "fill=\"#EC4899\"");
  ASSERT_FALSE(standaloneTag.empty());
  EXPECT_EQ(CountOccurrences(standaloneTag, "fill-rule=\"evenodd\""), static_cast<size_t>(1));

  auto appendTag = FindTagContaining(html, "fill=\"#8B5CF6\"");
  ASSERT_FALSE(appendTag.empty());
  EXPECT_EQ(CountOccurrences(appendTag, "fill-rule=\"evenodd\""), static_cast<size_t>(1));

  auto intersectTag = FindTagContaining(html, "fill=\"#F59E0B\"");
  ASSERT_FALSE(intersectTag.empty());
  EXPECT_EQ(CountOccurrences(intersectTag, "fill-rule=\"evenodd\""), static_cast<size_t>(1));

  auto xorTag = FindTagContaining(html, "fill=\"#10B981\"");
  ASSERT_FALSE(xorTag.empty());
  EXPECT_EQ(CountOccurrences(xorTag, "fill-rule=\"evenodd\""), static_cast<size_t>(1));
}

// =============================================================================
// Color sources
// =============================================================================

CLI_TEST(PAGXHtmlTest, ColorFormats) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/color_formats.pagx"));
  ASSERT_FALSE(html.empty());
  // Should contain hex color values
  EXPECT_NE(html.find("#3B82F6"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, ColorLinearGradient) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/color_linear_gradient.pagx"));
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("linear-gradient"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, ColorRadialGradient) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/color_radial_gradient.pagx"));
  ASSERT_FALSE(html.empty());
  // RadialGradient is emitted as CSS `radial-gradient()` on square geometries and as SVG
  // `<radialGradient>` when fitsToGeometry=true with a non-square bounding box (CSS gradients
  // cannot reproduce tgfx's objectBoundingBox non-uniform scale). Either path is valid — the
  // test only asserts that the gradient is exported, not which form it takes.
  EXPECT_TRUE(html.find("radial-gradient") != std::string::npos ||
              html.find("<radialGradient") != std::string::npos);
}

CLI_TEST(PAGXHtmlTest, ColorConicGradient) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/color_conic_gradient.pagx"));
  ASSERT_FALSE(html.empty());
  // ConicGradient now always rasterizes to a PNG: the new HTMLExporter contract requires a
  // resource directory, so the writer takes the rasterization path that produces stable pixels
  // across browsers (in particular headless Chromium, where SVG pattern + foreignObject
  // delivery of CSS conic-gradient is unreliable). The PNG is referenced via SVG <image>
  // (not HTML <img>) because the gradient lives inside an SVG <foreignObject>-free path that
  // pairs the rasterized image with a clipPath built from the geometry.
  EXPECT_NE(html.find("<image"), std::string::npos);
  EXPECT_NE(html.find("tmp-assets/cgc"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, ColorDiamondGradient) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/color_diamond_gradient.pagx"));
  ASSERT_FALSE(html.empty());
  // DiamondGradient rasterizes to a PNG because CSS has no native diamond shape; the HTML
  // references that PNG through an <img> tag. URL prefix is derived from the resource
  // directory's basename ("tmp-assets/"), and the id follows the "dgc" naming scheme.
  EXPECT_NE(html.find("<img"), std::string::npos);
  EXPECT_NE(html.find("tmp-assets/dgc"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, ColorImagePattern) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/color_image_pattern.pagx"));
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("background-image"), std::string::npos);
}

static std::shared_ptr<pagx::PAGXDocument> MakeImageSourceDocument(const std::string& source,
                                                                   pagx::TileMode tileMode) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = AddEllipseLayer(doc.get(), "imageSource");
  auto* image = doc->makeNode<pagx::Image>();
  image->filePath = source;
  auto* pattern = doc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = tileMode;
  pattern->tileModeY = tileMode;
  pattern->scaleMode = pagx::ScaleMode::None;
  pattern->matrix = pagx::Matrix::Identity();
  auto* fill = static_cast<pagx::Fill*>(layer->contents.back());
  fill->color = pattern;
  return doc;
}

CLI_TEST(PAGXHtmlTest, ImageSourceReadableAbsoluteFileIsCopied) {
  auto source = ProjectPath::Absolute("resources/apitest/test_timestretch.png");
  auto resourceDir = ProjectPath::Absolute("test/out/PAGXHtmlTest/image-source-assets");
  std::error_code ec;
  std::filesystem::remove_all(resourceDir, ec);
  ASSERT_FALSE(ec);
  ASSERT_NE(tgfx::ImageCodec::MakeFrom(source), nullptr);
#ifdef _WIN32
  ASSERT_GE(source.size(), 3u);
  ASSERT_EQ(source[1], ':');
#endif
  for (auto tileMode : {pagx::TileMode::Repeat, pagx::TileMode::Decal}) {
    auto doc = MakeImageSourceDocument(source, tileMode);
    pagx::HTMLExportOptions options;
    options.extractStyleSheet = false;
    auto html =
        pagx::HTMLExporter::ToHTML(*doc, resourceDir, pagx::HTMLOutputMode::Fragment, options);

    ASSERT_FALSE(html.empty());
    EXPECT_NE(html.find("background-image:url(image-source-assets/test_timestretch.png)"),
              std::string::npos);
    EXPECT_EQ(html.find(source), std::string::npos);
    EXPECT_EQ(html.find(pagx::EscapeCSSUrl(source)), std::string::npos);
    ASSERT_TRUE(std::filesystem::exists(resourceDir + "/test_timestretch.png"));
    EXPECT_EQ(std::filesystem::file_size(resourceDir + "/test_timestretch.png"),
              std::filesystem::file_size(source));
  }
}

CLI_TEST(PAGXHtmlTest, ImageSourceMissingAbsoluteFilesAreNotExposed) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  // Missing UNC paths are excluded on purpose: probing them can block on SMB resolution in
  // sandboxed CI. ResourcePath tests cover UNC classification without file I/O.
  for (const std::string& source :
       {"/pagx-missing-image.png", "C:/pagx-missing-image.png", R"(C:\pagx-missing-image.png)",
        "C:pagx-missing-image.png", R"(\pagx-missing-image.png)",
        "C:/pagx-missing-dir/pagx-missing-image.png", R"(\\?\C:\pagx-missing-image.png)"}) {
    for (auto tileMode : {pagx::TileMode::Repeat, pagx::TileMode::Decal}) {
      auto html = ConvertToHTML(MakeImageSourceDocument(source, tileMode), options);

      ASSERT_FALSE(html.empty()) << source;
      EXPECT_NE(html.find("background-image:url()"), std::string::npos) << source;
      EXPECT_EQ(html.find(source), std::string::npos);
      EXPECT_EQ(html.find(pagx::EscapeCSSUrl(source)), std::string::npos);
    }
  }
}

CLI_TEST(PAGXHtmlTest, ImageSourceRelativeFilesAndAllowedUrisArePreserved) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  for (const std::string& source : {"pagx-missing-assets/image.png", "../pagx-missing-image.png",
                                    "http://example.com/image.png", "https://example.com/image.png",
                                    "HTTP://example.com/image.png", "HTTPS://example.com/image.png",
                                    "data:image/png;base64,AAAA"}) {
    for (auto tileMode : {pagx::TileMode::Repeat, pagx::TileMode::Decal}) {
      auto html = ConvertToHTML(MakeImageSourceDocument(source, tileMode), options);

      ASSERT_FALSE(html.empty()) << source;
      EXPECT_NE(html.find("background-image:url(" + source + ")"), std::string::npos) << source;
    }
  }
}

CLI_TEST(PAGXHtmlTest, ImageSourceDisallowedUrisAreNotExposed) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  for (const std::string& source :
       {"ftp://example.com/image.png", "file:///missing/image.png", "mailto:image@example.com",
        "hash:missing-image", "javascript:missingImage", "vbscript:missingImage"}) {
    for (auto tileMode : {pagx::TileMode::Repeat, pagx::TileMode::Decal}) {
      auto html = ConvertToHTML(MakeImageSourceDocument(source, tileMode), options);

      ASSERT_FALSE(html.empty()) << source;
      EXPECT_NE(html.find("background-image:url()"), std::string::npos) << source;
      EXPECT_EQ(html.find(source), std::string::npos);
    }
  }
}

// =============================================================================
// Painters
// =============================================================================

CLI_TEST(PAGXHtmlTest, PainterFill) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/painter_fill.pagx"));
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("background"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, PainterStroke) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/painter_stroke.pagx"));
  ASSERT_FALSE(html.empty());
  // Stroke uses SVG
  EXPECT_NE(html.find("stroke"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, PainterMultiple) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/painter_multiple.pagx"));
  ASSERT_FALSE(html.empty());
  // Multiple painters generate overlay elements
}

CLI_TEST(PAGXHtmlTest, PainterAccumulatedGeometry) {
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/painter_accumulated_geometry.pagx"));
  ASSERT_FALSE(html.empty());
}

// A background Fill in one Group must not leak into a later sibling Group whose foreground
// Stroke is emitted after child layers. Otherwise the final stroke SVG also receives the opaque
// background Fill and covers the child content.
CLI_TEST(PAGXHtmlTest, GroupForegroundStrokeDoesNotReuseSiblingFill) {
  auto html = LoadXMLAndConvert(R"(
<pagx width="200" height="200">
  <Layer id="parent" width="200" height="200">
    <Group>
      <Rectangle position="100,100" size="200,200"/>
      <Fill color="#FFFFFF"/>
    </Group>
    <Group>
      <Rectangle position="100,100" size="200,200"/>
      <Stroke color="#000000" width="2" placement="foreground"/>
    </Group>
    <Layer id="child" width="100" height="100" x="50" y="50">
      <Rectangle position="50,50" size="100,100"/>
      <Fill color="#FF0000"/>
    </Layer>
  </Layer>
</pagx>)");
  ASSERT_FALSE(html.empty());

  auto childPosition = html.find("id=\"child\"");
  ASSERT_NE(childPosition, std::string::npos);
  auto foregroundStrokePosition = html.find("stroke=\"#000000\"", childPosition);
  ASSERT_NE(foregroundStrokePosition, std::string::npos);
  auto foregroundStrokeTag = FindTagContaining(html, "stroke=\"#000000\"");
  ASSERT_FALSE(foregroundStrokeTag.empty());
  EXPECT_NE(foregroundStrokeTag.find("fill=\"none\""), std::string::npos);
  EXPECT_EQ(foregroundStrokeTag.find("fill=\"#FFFFFF\""), std::string::npos);
}

// =============================================================================
// Shape modifiers
// =============================================================================

CLI_TEST(PAGXHtmlTest, ModifierTrimPath) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/modifier_trim_path.pagx"));
  ASSERT_FALSE(html.empty());
  // TrimPath forces SVG rendering
  EXPECT_NE(html.find("<svg"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, ModifierRoundCorner) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/modifier_round_corner.pagx"));
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("<path"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, ModifierMergePath) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/modifier_merge_path.pagx"));
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("<path"), std::string::npos);
}

// =============================================================================
// Text system
// =============================================================================

CLI_TEST(PAGXHtmlTest, TextBasic) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/text_basic.pagx"));
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("Hello World"), std::string::npos);
  EXPECT_NE(html.find("font-family"), std::string::npos);
  EXPECT_NE(html.find("font-size"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, TextBox) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/text_box.pagx"));
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("text-align"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, TextModifier) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/text_modifier.pagx"));
  ASSERT_FALSE(html.empty());
}

CLI_TEST(PAGXHtmlTest, TextPath) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/text_path.pagx"));
  ASSERT_FALSE(html.empty());
  // Verify circular path text renders (text_path_advanced has reversed circular path)
  auto htmlAdv =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/text_path_advanced.pagx"));
  ASSERT_FALSE(htmlAdv.empty());
  // Text path colors should be present in the output
  EXPECT_NE(htmlAdv.find("#3B82F6"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, ShapeGlyphRun) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/shape_glyph_run.pagx"));
  ASSERT_FALSE(html.empty());
  // All embedded font glyphs (vector and bitmap) render via WOFF2 @font-face with PUA characters.
  // No SVG <path> or <image> elements should be present for glyph rendering.
  EXPECT_NE(html.find("@font-face"), std::string::npos);
  EXPECT_NE(html.find("pagx-font-"), std::string::npos);
  EXPECT_EQ(html.find("<path"), std::string::npos);
}

// =============================================================================
// Embedded-font charstring inspection helpers
//
// These decode generated WOFF2 / CFF output so the font tests below can assert on the actual
// bytes instead of only on the presence of an asset file.
// =============================================================================

static uint16_t ReadTestU16(const std::vector<uint8_t>& data, size_t offset) {
  return static_cast<uint16_t>((data[offset] << 8) | data[offset + 1]);
}

static bool FindTestTable(const std::vector<uint8_t>& sfnt, const char* tag, size_t* offset,
                          size_t* length) {
  auto numTables = ReadTestU16(sfnt, 4);
  size_t recordOffset = 12;
  for (uint16_t i = 0; i < numTables; i++) {
    if (recordOffset + 16 > sfnt.size()) {
      return false;
    }
    if (std::memcmp(sfnt.data() + recordOffset, tag, 4) == 0) {
      *offset = (static_cast<size_t>(sfnt[recordOffset + 8]) << 24) |
                (static_cast<size_t>(sfnt[recordOffset + 9]) << 16) |
                (static_cast<size_t>(sfnt[recordOffset + 10]) << 8) |
                static_cast<size_t>(sfnt[recordOffset + 11]);
      *length = (static_cast<size_t>(sfnt[recordOffset + 12]) << 24) |
                (static_cast<size_t>(sfnt[recordOffset + 13]) << 16) |
                (static_cast<size_t>(sfnt[recordOffset + 14]) << 8) |
                static_cast<size_t>(sfnt[recordOffset + 15]);
      return *offset + *length <= sfnt.size();
    }
    recordOffset += 16;
  }
  return false;
}

// Parses the CFF INDEX starting at pos. Appends each item's [start, end) byte range and returns
// the position just past the INDEX, or 0 if the structure is malformed.
static size_t ParseCFFTestIndex(const std::vector<uint8_t>& cff, size_t pos,
                                std::vector<std::pair<size_t, size_t>>* items) {
  if (pos + 2 > cff.size()) {
    return 0;
  }
  auto count = ReadTestU16(cff, pos);
  pos += 2;
  if (count == 0) {
    return pos;
  }
  if (pos >= cff.size()) {
    return 0;
  }
  auto offSize = static_cast<size_t>(cff[pos]);
  pos += 1;
  size_t offsetArraySize = (static_cast<size_t>(count) + 1) * offSize;
  if (offsetArraySize > cff.size() || pos + offsetArraySize > cff.size()) {
    return 0;
  }
  std::vector<uint32_t> offsets(count + 1);
  for (size_t i = 0; i <= count; i++) {
    uint32_t value = 0;
    for (size_t b = 0; b < offSize; b++) {
      value = (value << 8) | cff[pos + i * offSize + b];
    }
    offsets[i] = value;
  }
  size_t dataStart = pos + offsetArraySize;
  for (size_t i = 0; i < count; i++) {
    items->emplace_back(dataStart + offsets[i] - 1, dataStart + offsets[i + 1] - 1);
  }
  return dataStart + offsets[count] - 1;
}

// Scans DICT data for the given operator and returns its preceding integer operand. Only covers
// the operand forms emitted by Woff2FontGenerator (EncodeCFFInt: single/double byte and 29).
static bool FindTestDictOperand(const std::vector<uint8_t>& dict, uint8_t opKey, int32_t* out) {
  size_t i = 0;
  int32_t operand = 0;
  bool hasOperand = false;
  while (i < dict.size()) {
    uint8_t b = dict[i];
    if (b >= 32 && b <= 246) {
      operand = b - 139;
      hasOperand = true;
      i += 1;
    } else if (b >= 247 && b <= 250) {
      if (i + 1 >= dict.size()) {
        return false;
      }
      operand = (b - 247) * 256 + dict[i + 1] + 108;
      hasOperand = true;
      i += 2;
    } else if (b >= 251 && b <= 254) {
      if (i + 1 >= dict.size()) {
        return false;
      }
      operand = -(b - 251) * 256 - dict[i + 1] - 108;
      hasOperand = true;
      i += 2;
    } else if (b == 29) {
      if (i + 4 >= dict.size()) {
        return false;
      }
      operand = (static_cast<int32_t>(dict[i + 1]) << 24) |
                (static_cast<int32_t>(dict[i + 2]) << 16) |
                (static_cast<int32_t>(dict[i + 3]) << 8) | static_cast<int32_t>(dict[i + 4]);
      hasOperand = true;
      i += 5;
    } else {
      i += 1;
      if (b == 12) {
        i += 1;
        continue;
      }
      if (b == opKey && hasOperand) {
        *out = operand;
        return true;
      }
      hasOperand = false;
    }
  }
  return false;
}

// Lexically scans a Type 2 CharString. Fails on callgsubr (29) or callsubr (10) operators: the
// generator never emits subr calls, so a 29 byte here means DICT-only number encoding leaked into
// CharString data and OTS will reject the font. Also reports whether the 28-prefixed shortint
// form (used for values beyond the 2-byte range) appears.
static bool ScanTestCharString(const std::vector<uint8_t>& cff, size_t start, size_t end,
                               bool* usesShortint) {
  size_t i = start;
  while (i < end) {
    uint8_t b = cff[i];
    if (b >= 32 && b <= 246) {
      i += 1;
    } else if (b >= 247 && b <= 254) {
      i += 2;
    } else if (b == 28) {
      *usesShortint = true;
      i += 3;
    } else if (b == 255) {
      i += 5;
    } else if (b == 29 || b == 10) {
      return false;
    } else {
      i += 1;
      if (b == 12) {
        i += 1;
      }
    }
    if (i > end) {
      return false;
    }
  }
  return i == end;
}

// Decodes a WOFF2 blob and returns the raw CFF table plus the byte range of every CharString in
// glyph order (.notdef first). Returns false when the container or any CFF INDEX is malformed.
static bool ExtractWoff2CharStrings(const std::vector<uint8_t>& woff2Data,
                                    std::vector<uint8_t>* cff,
                                    std::vector<std::pair<size_t, size_t>>* charStrings) {
  auto finalSize = woff2::ComputeWOFF2FinalSize(woff2Data.data(), woff2Data.size());
  if (finalSize == 0) {
    return false;
  }
  std::vector<uint8_t> ttf(finalSize);
  if (!woff2::ConvertWOFF2ToTTF(ttf.data(), ttf.size(), woff2Data.data(), woff2Data.size())) {
    return false;
  }
  size_t cffOffset = 0;
  size_t cffLength = 0;
  if (!FindTestTable(ttf, "CFF ", &cffOffset, &cffLength)) {
    return false;
  }
  cff->assign(ttf.begin() + static_cast<long>(cffOffset),
              ttf.begin() + static_cast<long>(cffOffset + cffLength));

  auto headerSize = static_cast<size_t>((*cff)[2]);
  std::vector<std::pair<size_t, size_t>> nameItems;
  if (ParseCFFTestIndex(*cff, headerSize, &nameItems) == 0 || nameItems.size() != 1) {
    return false;
  }
  std::vector<std::pair<size_t, size_t>> topDictItems;
  if (ParseCFFTestIndex(*cff, nameItems[0].second, &topDictItems) == 0 || topDictItems.empty()) {
    return false;
  }
  std::vector<uint8_t> topDict(cff->begin() + static_cast<long>(topDictItems[0].first),
                               cff->begin() + static_cast<long>(topDictItems[0].second));
  int32_t charStringsOffset = 0;
  if (!FindTestDictOperand(topDict, 17, &charStringsOffset) || charStringsOffset <= 0 ||
      static_cast<size_t>(charStringsOffset) >= cff->size()) {
    return false;
  }
  if (ParseCFFTestIndex(*cff, static_cast<size_t>(charStringsOffset), charStrings) == 0) {
    return false;
  }
  return !charStrings->empty();
}

// Reads an exported .woff2 asset from disk and scans every CharString for bytes that would make a
// rasterizer reject the font. Returns false when the file is missing or malformed.
static bool ScanWoff2AssetCharStrings(const std::string& path, bool* usesShortint) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return false;
  }
  std::vector<uint8_t> woff2Data((std::istreambuf_iterator<char>(file)),
                                 std::istreambuf_iterator<char>());
  if (woff2Data.empty()) {
    return false;
  }
  std::vector<uint8_t> cff;
  std::vector<std::pair<size_t, size_t>> charStrings;
  if (!ExtractWoff2CharStrings(woff2Data, &cff, &charStrings)) {
    return false;
  }
  for (auto& range : charStrings) {
    if (!ScanTestCharString(cff, range.first, range.second, usesShortint)) {
      return false;
    }
  }
  return true;
}

CLI_TEST(PAGXHtmlTest, EmbeddedVectorFontNormalizesLowUnitsPerEm) {
  auto doc = pagx::PAGXImporter::FromFile(
      ProjectPath::Absolute("resources/pagx_to_html/unit/low_units_per_em_font.pagx"));
  ASSERT_NE(doc, nullptr);
  const pagx::Font* font = nullptr;
  for (const auto& node : doc->nodes) {
    if (node->nodeType() == pagx::NodeType::Font) {
      font = static_cast<const pagx::Font*>(node.get());
      break;
    }
  }
  ASSERT_NE(font, nullptr);
  auto fontResult = pagx::BuildWoff2FromFont(font, "f0");
  ASSERT_FALSE(fontResult.woff2Data.empty());
  EXPECT_EQ(fontResult.unitsPerEm, static_cast<uint16_t>(16));
  EXPECT_NEAR(fontResult.designScale, 16.0f, 0.001f);

  auto tmpAssets = ProjectPath::Absolute("test/out/PAGXHtmlTest/low-upem-assets");
  auto html = pagx::HTMLExporter::ToHTML(*doc, tmpAssets, pagx::HTMLOutputMode::Fragment);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("@font-face"), std::string::npos);
  EXPECT_NE(html.find("pagx-font-"), std::string::npos);
  EXPECT_NE(html.find("font_f0.woff2"), std::string::npos);
  EXPECT_NE(html.find("\xEE\x80\x80"), std::string::npos);
  auto fontPath = tmpAssets + "/fonts/font_f0.woff2";
  ASSERT_TRUE(std::filesystem::exists(fontPath));
  EXPECT_GT(std::filesystem::file_size(fontPath), static_cast<uintmax_t>(0));
}

CLI_TEST(PAGXHtmlTest, EmbeddedVectorFontSupportsLargeCharstringOperands) {
  auto doc = pagx::PAGXImporter::FromFile(
      ProjectPath::Absolute("resources/pagx_to_html/unit/large_charstring_operands_font.pagx"));
  ASSERT_NE(doc, nullptr);
  const pagx::Font* font = nullptr;
  for (const auto& node : doc->nodes) {
    if (node->nodeType() == pagx::NodeType::Font) {
      font = static_cast<const pagx::Font*>(node.get());
      break;
    }
  }
  ASSERT_NE(font, nullptr);
  auto fontResult = pagx::BuildWoff2FromFont(font, "f0");
  ASSERT_FALSE(fontResult.woff2Data.empty());
  EXPECT_EQ(fontResult.unitsPerEm, static_cast<uint16_t>(2048));
  EXPECT_NEAR(fontResult.designScale, 1.0f, 0.001f);

  // The exported font is read back from disk and every CharString is scanned: coordinate deltas
  // here exceed the 2-byte CFF integer range, which must be encoded with the Type 2 shortint form
  // (28) and never as the DICT-only 29-prefixed form (that byte is callgsubr inside a charstring,
  // where it makes a rasterizer abandon the rest of the glyph).
  auto tmpAssets = ProjectPath::Absolute("test/out/PAGXHtmlTest/large-operand-assets");
  auto html = pagx::HTMLExporter::ToHTML(*doc, tmpAssets, pagx::HTMLOutputMode::Fragment);
  ASSERT_FALSE(html.empty());
  auto fontPath = tmpAssets + "/fonts/font_f0.woff2";
  ASSERT_TRUE(std::filesystem::exists(fontPath));
  EXPECT_GT(std::filesystem::file_size(fontPath), static_cast<uintmax_t>(0));
  bool usesShortint = false;
  EXPECT_TRUE(ScanWoff2AssetCharStrings(fontPath, &usesShortint))
      << "exported charstrings must not contain callgsubr / callsubr operators";
  EXPECT_TRUE(usesShortint) << "deltas beyond the 2-byte range must use the shortint form";
}

CLI_TEST(PAGXHtmlTest, EmbeddedVectorFontSplitsOversizedCharstringMovements) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 2048;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  // Every coordinate is representable by CFF, but each horizontal edge has a 41000-unit delta.
  // Clamping that delta makes the decoder stop at x=12767 while the encoder advances its own
  // current point to x=21000, corrupting the rest of the contour.
  *glyph->path = pagx::PathDataFromSVGString("M-20000 0 L21000 0 L21000 1000 L-20000 1000 Z");
  glyph->advance = 2048;
  font->glyphs.push_back(glyph);

  auto charString = pagx::BuildWoff2GlyphCharString(*glyph->path);
  ASSERT_FALSE(charString.empty());
  auto bounds = DecodeCharStringXBounds(charString);
  ASSERT_TRUE(bounds.valid);
  EXPECT_NEAR(bounds.minX, -20000.0f, 0.01f);
  EXPECT_NEAR(bounds.maxX, 21000.0f, 0.01f);

  auto fontResult = pagx::BuildWoff2FromFont(font, "f0");
  ASSERT_FALSE(fontResult.woff2Data.empty());
}

CLI_TEST(PAGXHtmlTest, EmbeddedVectorFontSupportsCustomCFFCharsetStrings) {
  auto doc = pagx::PAGXImporter::FromFile(
      ProjectPath::Absolute("resources/pagx_to_html/unit/custom_cff_charset_strings.pagx"));
  ASSERT_NE(doc, nullptr);
  const pagx::Font* font = nullptr;
  for (const auto& node : doc->nodes) {
    if (node->nodeType() == pagx::NodeType::Font) {
      font = static_cast<const pagx::Font*>(node.get());
      break;
    }
  }
  ASSERT_NE(font, nullptr);
  auto fontResult = pagx::BuildWoff2FromFont(font, "f0");
  ASSERT_FALSE(fontResult.woff2Data.empty());

  auto tmpAssets = ProjectPath::Absolute("test/out/PAGXHtmlTest/custom-charset-assets");
  auto html = pagx::HTMLExporter::ToHTML(*doc, tmpAssets, pagx::HTMLOutputMode::Fragment);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("@font-face"), std::string::npos);
  EXPECT_NE(html.find("font_f0.woff2"), std::string::npos);
  auto fontPath = tmpAssets + "/fonts/font_f0.woff2";
  ASSERT_TRUE(std::filesystem::exists(fontPath));
  EXPECT_GT(std::filesystem::file_size(fontPath), static_cast<uintmax_t>(0));
}

CLI_TEST(PAGXHtmlTest, EmbeddedVectorFontRemovesOverlappingContours) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  // A plus sign assembled from two same-winding rectangles. Leaving the contours overlapped makes
  // parity-based CFF rasterizers punch a hole through the centre where the two strokes intersect.
  *glyph->path = pagx::PathDataFromSVGString(
      "M400 0L600 0L600 1000L400 1000Z M0 400L1000 400L1000 600L0 600Z");
  glyph->advance = 1000;
  font->glyphs.push_back(glyph);

  auto resolvedPath = pagx::ResolveWoff2GlyphPath(*glyph->path);
  ASSERT_FALSE(resolvedPath.isEmpty());
  auto bounds = resolvedPath.getBounds();
  resolvedPath.setFillType(tgfx::PathFillType::EvenOdd);
  EXPECT_TRUE(resolvedPath.contains(bounds.x() + bounds.width() * 0.5f,
                                    bounds.y() + bounds.height() * 0.5f));

  // The encoded program must consume the normalized outline: the two source contours merge into
  // one, so a single rmoveto starts the glyph. Asserting only on the intermediate tgfx path would
  // keep passing if BuildCharString ever stopped calling ResolveWoff2GlyphPath.
  auto charString = pagx::BuildWoff2GlyphCharString(*glyph->path);
  ASSERT_FALSE(charString.empty());
  auto decoded = DecodeCharStringXBounds(charString);
  ASSERT_TRUE(decoded.valid);
  EXPECT_EQ(decoded.moveToCount, 1) << "overlapping contours must be merged into one";

  auto fontResult = pagx::BuildWoff2FromFont(font, "overlap");
  ASSERT_FALSE(fontResult.woff2Data.empty());
}

CLI_TEST(PAGXHtmlTest, EmbeddedVectorFontSubdividesOversizedCurves) {
  // Control-point deltas of 60000 exceed the operand range, so the cubic has to be subdivided
  // before it is encoded. Clamping the deltas instead would end the contour short of x=40000,
  // and a subdivision that never terminates would hang the export.
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 C0 60000 40000 60000 40000 0 Z");
  glyph->advance = 1000;
  font->glyphs.push_back(glyph);

  auto charString = pagx::BuildWoff2GlyphCharString(*glyph->path);
  ASSERT_FALSE(charString.empty());
  auto decoded = DecodeCharStringXBounds(charString);
  ASSERT_TRUE(decoded.valid);
  EXPECT_NEAR(decoded.minX, 0.0f, 0.5f);
  EXPECT_NEAR(decoded.maxX, 40000.0f, 0.5f);

  auto fontResult = pagx::BuildWoff2FromFont(font, "curves");
  ASSERT_FALSE(fontResult.woff2Data.empty());
}

CLI_TEST(PAGXHtmlTest, EmbeddedVectorFontRejectsUnencodableCoordinates) {
  // Path attributes are parsed with strtof and are not range-checked, so a malformed document can
  // carry non-finite or arbitrarily large coordinates. Both must degrade to a blank glyph
  // (endchar only) instead of overflowing the segment count or recursing forever.
  auto huge = pagx::PathDataFromSVGString("M0 0 L1e9 0 L1e9 1e9 Z");
  auto hugeCharString = pagx::BuildWoff2GlyphCharString(huge);
  ASSERT_EQ(hugeCharString.size(), static_cast<size_t>(1));
  EXPECT_EQ(hugeCharString[0], 14);

  // A numeric literal beyond the float range still parses and overflows to infinity.
  auto infinite = pagx::PathDataFromSVGString("M0 0 L1e999 0 L0 10 Z");
  auto infiniteCharString = pagx::BuildWoff2GlyphCharString(infinite);
  ASSERT_EQ(infiniteCharString.size(), static_cast<size_t>(1));
  EXPECT_EQ(infiniteCharString[0], 14);

  // Non-finite coordinates can also arrive through programmatic construction.
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* nanPath = doc->makeNode<pagx::PathData>();
  nanPath->moveTo(0, 0);
  nanPath->cubicTo(std::nanf(""), std::nanf(""), std::nanf(""), std::nanf(""), 100, 100);
  auto nanCharString = pagx::BuildWoff2GlyphCharString(*nanPath);
  ASSERT_EQ(nanCharString.size(), static_cast<size_t>(1));
  EXPECT_EQ(nanCharString[0], 14);
}

CLI_TEST(PAGXHtmlTest, Woff2LargeCoordinateGlyphsUseCharStringEncoding) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  ASSERT_NE(doc, nullptr);
  auto font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto path = doc->makeNode<pagx::PathData>();
  path->moveTo(0, 0);
  path->lineTo(2000, 0);
  path->lineTo(2000, 1500);
  path->lineTo(0, 1500);
  path->close();
  auto glyph = doc->makeNode<pagx::Glyph>();
  glyph->path = path;
  glyph->advance = 2000;
  font->glyphs.push_back(glyph);
  // A second glyph with fractional cubic control points makes the CharStrings INDEX large
  // enough that the Private DICT offset crosses DICT integer encoding boundaries, which used
  // to desynchronize the Top DICT offsets from the actual serialized layout.
  auto curvePath = doc->makeNode<pagx::PathData>();
  curvePath->moveTo(0, 0);
  curvePath->quadTo(-1500, -900, -2500, 600);
  auto curveGlyph = doc->makeNode<pagx::Glyph>();
  curveGlyph->path = curvePath;
  curveGlyph->advance = 1200;
  font->glyphs.push_back(curveGlyph);
  // More glyphs push the Private DICT offset past the single-byte DICT encoding boundary (246),
  // where a variable-length Top DICT encoding would desynchronize offsets from the layout.
  for (int i = 0; i < 12; i++) {
    auto filler = doc->makeNode<pagx::Glyph>();
    filler->path = curvePath;
    filler->advance = 1200;
    font->glyphs.push_back(filler);
  }

  auto fontResult = pagx::BuildWoff2FromFont(font, "f0");
  ASSERT_FALSE(fontResult.woff2Data.empty());

  std::vector<uint8_t> cff;
  std::vector<std::pair<size_t, size_t>> charStringItems;
  ASSERT_TRUE(ExtractWoff2CharStrings(fontResult.woff2Data, &cff, &charStringItems));

  std::vector<std::pair<size_t, size_t>> nameItems;
  ASSERT_GT(ParseCFFTestIndex(cff, static_cast<size_t>(cff[2]), &nameItems),
            static_cast<size_t>(0));
  ASSERT_EQ(nameItems.size(), static_cast<size_t>(1));
  std::vector<std::pair<size_t, size_t>> topDictItems;
  ASSERT_GT(ParseCFFTestIndex(cff, nameItems[0].second, &topDictItems), static_cast<size_t>(0));
  ASSERT_EQ(topDictItems.size(), static_cast<size_t>(1));
  std::vector<uint8_t> topDict(cff.begin() + static_cast<long>(topDictItems[0].first),
                               cff.begin() + static_cast<long>(topDictItems[0].second));
  int32_t charsetOffset = 0;
  ASSERT_TRUE(FindTestDictOperand(topDict, 15, &charsetOffset));
  ASSERT_GT(static_cast<size_t>(charsetOffset), static_cast<size_t>(0));
  ASSERT_LT(static_cast<size_t>(charsetOffset), cff.size());
  // The generator always writes a format-2 charset; anything else means the offset is stale.
  EXPECT_EQ(cff[static_cast<size_t>(charsetOffset)], 2);
  // .notdef + 2 explicit + 12 filler glyphs
  ASSERT_EQ(charStringItems.size(), static_cast<size_t>(15));

  bool anyShortint = false;
  for (auto& range : charStringItems) {
    ASSERT_TRUE(ScanTestCharString(cff, range.first, range.second, &anyShortint));
  }
  // The 2000/1500 unit deltas exceed the 2-byte operand range (±1131) and must be encoded with
  // the Type 2 shortint form (28) rather than the DICT-only 29 form, which is callgsubr here.
  EXPECT_TRUE(anyShortint);
}

CLI_TEST(PAGXHtmlTest, RealTextWithGlyphRunUsesEmbeddedFont) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/unit/glyph_run_embedded_font.pagx"), options);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("@font-face"), std::string::npos);
  EXPECT_NE(html.find("pagx-font-"), std::string::npos);
  EXPECT_NE(html.find("\xEE\x80\x80"), std::string::npos);
  // The original text is carried only by the round-trip metadata attribute, never as DOM text
  // (the rendered span content stays the PUA glyph characters).
  EXPECT_NE(html.find("data-pagx-text=\"搜索\""), std::string::npos);
  EXPECT_EQ(html.find(">搜索"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, MixedGlyphRunFontsUseTheirOwnEmbeddedFonts) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/unit/mixed_glyph_run_fonts.pagx"), options);
  ASSERT_FALSE(html.empty());
  size_t bulletFontCount = 0;
  for (size_t pos = 0; (pos = html.find("pagx-font-f0", pos)) != std::string::npos; pos++) {
    bulletFontCount++;
  }
  size_t textFontCount = 0;
  for (size_t pos = 0; (pos = html.find("pagx-font-f1", pos)) != std::string::npos; pos++) {
    textFontCount++;
  }
  EXPECT_GT(bulletFontCount, static_cast<size_t>(1));
  EXPECT_GT(textFontCount, static_cast<size_t>(1));
  EXPECT_NE(html.find("\xEE\x80\x81"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, SingleGroupTextBoxUsesTextBoxLayout) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/unit/single_group_text_box.pagx"), options);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("word-wrap:break-word"), std::string::npos);
  EXPECT_NE(html.find("line-height:20px"), std::string::npos);
  EXPECT_EQ(html.find("line-height:1;white-space:pre\">abcdefgh"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, SingleAutoSizeGlyphRunTextKeepsGlyphPosition) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/unit/single_auto_size_glyph_run.pagx"),
      options);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("\xEE\x80\x80"), std::string::npos);
  // Original text only inside the round-trip metadata attribute, never as DOM text.
  EXPECT_NE(html.find("data-pagx-text=\"智能模式\""), std::string::npos);
  EXPECT_EQ(html.find(">智能模式"), std::string::npos);
  EXPECT_NE(html.find("top:2px"), std::string::npos);
  EXPECT_NE(html.find("line-height:1"), std::string::npos);
  EXPECT_EQ(html.find("justify-content:center"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, RichTextNewlineGroupEmitsSingleBreak) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/unit/rich_text_newline_group.pagx"), options);
  ASSERT_FALSE(html.empty());

  auto titlePos = html.find("Title");
  auto optionPos = html.find("Option");
  ASSERT_NE(titlePos, std::string::npos);
  ASSERT_NE(optionPos, std::string::npos);
  ASSERT_LT(titlePos, optionPos);
  auto firstBreak = html.find("<br>", titlePos);
  ASSERT_NE(firstBreak, std::string::npos);
  ASSERT_LT(firstBreak, optionPos);
  auto secondBreak = html.find("<br>", firstBreak + 4);
  EXPECT_TRUE(secondBreak == std::string::npos || secondBreak > optionPos);
}

CLI_TEST(PAGXHtmlTest, UniformGradientTextFallsBackToSolidColor) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/unit/uniform_gradient_text.pagx"), options);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("Done"), std::string::npos);
  EXPECT_NE(html.find("#999999"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, TextRich) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/text_rich.pagx"));
  ASSERT_FALSE(html.empty());
}

// =============================================================================
// Repeater
// =============================================================================

CLI_TEST(PAGXHtmlTest, Repeater) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/repeater.pagx"));
  ASSERT_FALSE(html.empty());
}

// =============================================================================
// Group
// =============================================================================

CLI_TEST(PAGXHtmlTest, Group) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/group.pagx"));
  ASSERT_FALSE(html.empty());
  // Shape-only Groups (no Text child) are flattened: their transform is baked into the SVG
  // path data via TransformPathDataToSVG. Verify expected fill colors are present.
  EXPECT_NE(html.find("#3B82F6"), std::string::npos) << "Rotate+Scale fill color missing";
  // Scope Isolation: outer Fill(green) must only paint the outer Rectangle, not the Group ellipse.
  EXPECT_NE(html.find("#10B981"), std::string::npos) << "Scope Isolation outer fill missing";
  // Propagation: Group geometry propagates upward so the outer Fill can paint it.
  EXPECT_NE(html.find("#F59E0B"), std::string::npos) << "Propagation fill missing";
}

// A shape-only Group propagates geometry to the parent's Fill. Animating its position must not
// isolate that unpainted geometry in a wrapper and leave the parent's Fill with nothing to paint.
CLI_TEST(PAGXHtmlTest, AnimatedGroupPositionKeepsParentFill) {
  const char* xml = R"(<pagx width="240" height="140">
    <Layer width="240" height="140">
      <Rectangle left="0" right="0" top="0" bottom="0"/>
      <Fill color="#F8FAFC"/>
    </Layer>
    <Layer width="240" height="140">
      <Group id="moveGroup" position="40,20">
        <Rectangle position="40,40" size="50,50"/>
      </Group>
      <Fill color="#F59E0B"/>
    </Layer>
    <Animations>
      <Animation id="groupMove" duration="60" frameRate="60" loop="once">
        <Object target="moveGroup">
          <Channel name="position.x" type="float">
            <Key time="0" value="40" interpolation="linear"/>
            <Key time="60" value="120"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto staticHtml = LoadXMLAndConvert(xml, options, false);
  ASSERT_FALSE(staticHtml.empty());
  ASSERT_NE(staticHtml.find("#F59E0B"), std::string::npos);

  auto animatedHtml = LoadXMLAndConvert(xml, options, true);
  ASSERT_FALSE(animatedHtml.empty());
  EXPECT_NE(animatedHtml.find("100% { transform: translate(120px, 20px); }"), std::string::npos);
  auto groupTag = FindTagContaining(animatedHtml, "id=\"moveGroup\"");
  ASSERT_FALSE(groupTag.empty());
  EXPECT_NE(groupTag.find("animation:"), std::string::npos);
  auto groupStart = animatedHtml.find(groupTag);
  auto groupEnd = animatedHtml.find("</div>", groupStart);
  ASSERT_NE(groupEnd, std::string::npos);
  auto paintedShape = animatedHtml.find("background-color:#F59E0B", groupStart);
  EXPECT_NE(paintedShape, std::string::npos)
      << "The parent's Fill must still paint the Group geometry while it moves";
  if (paintedShape != std::string::npos) {
    EXPECT_LT(paintedShape, groupEnd) << "Paint must move inside the animated Group";
  }
}

// =============================================================================
// Clipping and masking
// =============================================================================

CLI_TEST(PAGXHtmlTest, ClipAndMask) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/clip_and_mask.pagx"));
  ASSERT_FALSE(html.empty());
  // scrollRect → clip-path or clip
  // mask → CSS mask or SVG mask/clipPath
  // Mask SVG inside data: URLs must include xmlns — the browser parses it as a standalone SVG
  // document, not as part of the HTML5 DOM where xmlns would be redundant.
  EXPECT_NE(html.find("mask-image"), std::string::npos) << "clip_and_mask should use mask-image";
  EXPECT_NE(html.find("xmlns="), std::string::npos)
      << "mask-image data URL SVG must include xmlns for standalone parsing";
  // Inline SVG elements in HTML5 should NOT have xmlns.
  EXPECT_EQ(html.find("<svg xmlns="), std::string::npos)
      << "Inline SVG elements should not have xmlns in HTML5";
}

// Regression: a mask layer authored as an INVISIBLE CHILD of the layer it masks
// (the pattern the PAGX / HTML importer produces — the mask="@id" target is a
// descendant of the masked layer) must feed only the CSS mask / <clipPath> def,
// never be emitted again as a visible child div. Otherwise the mask's own fill
// (here a solid white rect) paints over the masked content as an opaque patch —
// the "white cover layer" seen in exported website decks.
CLI_TEST(PAGXHtmlTest, MaskAsChildNotEmittedAsContent) {
  // The masked layer references @coverMask; coverMask is its own child Layer with a
  // full-size white fill. Only its clip/mask def should reach the output.
  std::string xml =
      "<pagx width=\"200\" height=\"200\">"
      "  <Layer mask=\"@coverMask\" maskType=\"contour\">"
      "    <Rectangle width=\"180\" height=\"180\"/>"
      "    <Fill color=\"#3399EE\"/>"
      "    <Layer id=\"coverMask\" width=\"100%\" height=\"100%\" includeInLayout=\"false\">"
      "      <Rectangle width=\"100%\" height=\"100%\"/>"
      "      <Fill color=\"#FFFFFF\"/>"
      "    </Layer>"
      "  </Layer>"
      "</pagx>";
  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());
  // The mask must still drive a clip/mask (the def is present).
  EXPECT_TRUE(html.find("clip-path") != std::string::npos ||
              html.find("mask-image") != std::string::npos)
      << "the contour mask must still produce a clip-path / mask-image";
  // The mask layer must NOT be emitted as a visible element in the body.
  EXPECT_EQ(html.find("id=\"coverMask\""), std::string::npos)
      << "the mask layer must not appear as visible content";
}

// Builds a frosted-glass window: an outer Layer paints the translucent window fill, a contour mask
// rounds off its content, and inside that clip a full-cover Layer carries the BackgroundBlurStyle
// that must blur the bar behind it. `withBackgroundBlur=false` drops only the blur style so the
// caller can pin the unaffected clip emission.
static std::string GlassInsideContourMaskXML(bool withBackgroundBlur) {
  std::string blurStyle =
      withBackgroundBlur ? "<BackgroundBlurStyle blurX=\"10\" blurY=\"10\"/>" : "";
  return "<pagx width=\"200\" height=\"160\">"
         "  <Layer id=\"window\" width=\"200\" height=\"160\">"
         "    <Rectangle position=\"100,80\" size=\"200,160\" roundness=\"12\"/>"
         "    <Fill color=\"#FFFFFF\" alpha=\"0.6\"/>"
         "    <Layer id=\"windowMask\" visible=\"false\">"
         "      <Rectangle position=\"100,80\" size=\"200,160\" roundness=\"12\"/>"
         "      <Fill color=\"#FFFFFF\"/>"
         "    </Layer>"
         "    <Layer id=\"windowClip\" width=\"200\" height=\"160\" mask=\"@windowMask\" "
         "maskType=\"contour\">"
         "      <Layer id=\"bar\" width=\"200\" height=\"160\">"
         "        <Rectangle position=\"100,30\" size=\"160,20\"/>"
         "        <Fill color=\"#111111\"/>"
         "      </Layer>"
         "      <Layer id=\"glass\" width=\"200\" height=\"160\">"
         "        <Rectangle position=\"100,80\" size=\"200,160\"/>"
         "        <Fill color=\"#FFFFFF\" alpha=\"0.1\"/>" +
         blurStyle +
         "      </Layer>"
         "    </Layer>"
         "  </Layer>"
         "</pagx>";
}

// A `clip-path` makes its element a CSS Backdrop Root, so a `backdrop-filter` emitted below it can
// only sample pixels painted inside the clip — the window fill is a sibling of the clip and the page
// behind it is outside entirely, leaving the sampled backdrop transparent and the blur a visual
// no-op. When the contour spans exactly the layer's rounded border box, `overflow:hidden` clips
// identically without becoming a Backdrop Root.
CLI_TEST(PAGXHtmlTest, ContourMaskAvoidsClipPathAboveBackgroundBlur) {
  auto html = LoadXMLAndConvert(GlassInsideContourMaskXML(true));
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("backdrop-filter:blur(10px)"), std::string::npos)
      << "the BackgroundBlurStyle must still emit a backdrop-filter";
  EXPECT_EQ(html.find("clip-path:url("), std::string::npos)
      << "no clip-path may sit above the backdrop-filter, or it loses its backdrop";
  auto clipTag = FindTagContaining(html, "id=\"windowClip\"");
  ASSERT_FALSE(clipTag.empty());
  EXPECT_NE(clipTag.find("overflow:hidden"), std::string::npos)
      << "the contour mask must still clip, via overflow instead of clip-path";
  EXPECT_NE(clipTag.find("border-radius:12px"), std::string::npos)
      << "overflow:hidden clips the border box, so it needs the mask's corner radius";
}

// The swap above is deliberately narrow: without a BackgroundBlurStyle underneath there is no
// Backdrop Root to avoid, so contour masks keep using clip-path.
CLI_TEST(PAGXHtmlTest, ContourMaskKeepsClipPathWithoutBackgroundBlur) {
  auto html = LoadXMLAndConvert(GlassInsideContourMaskXML(false));
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(html.find("backdrop-filter"), std::string::npos);
  EXPECT_NE(html.find("clip-path:url("), std::string::npos)
      << "contour masks must still use clip-path when no background blur sits below";
}

// Regression (Frame 2147208032): a contour mask 2px shorter than the layer's border box must
// still swap clip-path for overflow:hidden when a BackgroundBlurStyle lives below. Recent
// Chromium versions degrade a backdrop-filter under a clip-path Backdrop Root to a near no-op,
// so falling back to clip-path for a near-fullbox mask leaves the blur visually missing. The
// overflow box follows the mask bounds via width/height overrides.
CLI_TEST(PAGXHtmlTest, ContourMaskSwapAllowsMaskSmallerThanLayerBox) {
  std::string xml =
      "<pagx width=\"200\" height=\"160\">"
      "  <Layer id=\"window\" width=\"200\" height=\"160\">"
      "    <Rectangle position=\"100,80\" size=\"200,160\" roundness=\"12\"/>"
      "    <Fill color=\"#FFFFFF\" alpha=\"0.6\"/>"
      "    <Layer id=\"windowMask\" visible=\"false\">"
      "      <Rectangle position=\"100,79\" size=\"200,158\" roundness=\"12\"/>"
      "      <Fill color=\"#FFFFFF\"/>"
      "    </Layer>"
      "    <Layer id=\"windowClip\" width=\"200\" height=\"160\" mask=\"@windowMask\" "
      "maskType=\"contour\">"
      "      <Layer id=\"bar\" width=\"200\" height=\"160\">"
      "        <Rectangle position=\"100,30\" size=\"160,20\"/>"
      "        <Fill color=\"#111111\"/>"
      "      </Layer>"
      "      <Layer id=\"glass\" width=\"200\" height=\"160\">"
      "        <Rectangle position=\"100,80\" size=\"200,160\"/>"
      "        <Fill color=\"#FFFFFF\" alpha=\"0.1\"/>"
      "        <BackgroundBlurStyle blurX=\"10\" blurY=\"10\"/>"
      "      </Layer>"
      "    </Layer>"
      "  </Layer>"
      "</pagx>";
  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("backdrop-filter:blur(10px)"), std::string::npos)
      << "the BackgroundBlurStyle must still emit a backdrop-filter";
  EXPECT_EQ(html.find("clip-path:url("), std::string::npos)
      << "a near-fullbox mask must still swap to overflow, not fall back to clip-path";
  auto clipTag = FindTagContaining(html, "id=\"windowClip\"");
  ASSERT_FALSE(clipTag.empty());
  EXPECT_NE(clipTag.find("overflow:hidden"), std::string::npos)
      << "the contour mask must clip via overflow";
  EXPECT_NE(clipTag.find("border-radius:12px"), std::string::npos)
      << "overflow:hidden needs the mask's corner radius";
  // The mask rect spans y 0..158 (center 79), so the clip div's height must follow the mask box
  // instead of the layer's 160px.
  EXPECT_NE(clipTag.find("height:158px"), std::string::npos)
      << "overflow must clip the mask's box, overriding the layer's 160px height";
}

// The mask SVG must enclose geometry contributed by the mask layer's descendants, not just the
// elements sitting directly in its own contents list.
CLI_TEST(PAGXHtmlTest, MaskGeometryRecursesIntoChildLayer) {
  std::string xml =
      "<pagx width=\"200\" height=\"200\">"
      "  <Layer width=\"200\" height=\"200\">"
      "    <Layer id=\"m\" visible=\"false\">"
      "      <Rectangle position=\"150,150\" size=\"80,60\"/>"
      "      <Fill color=\"#FFFFFF\"/>"
      "      <Layer>"
      "        <Rectangle position=\"50,50\" size=\"80,60\"/>"
      "        <Fill color=\"#FFFFFF\"/>"
      "      </Layer>"
      "    </Layer>"
      "    <Layer mask=\"@m\" maskType=\"alpha\">"
      "      <Rectangle position=\"100,100\" size=\"200,200\"/>"
      "      <Fill color=\"#10B981\"/>"
      "    </Layer>"
      "  </Layer>"
      "</pagx>";
  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());
  // Own rect spans x 110..190 / y 120..180, the child's spans x 10..90 / y 20..80, so the union
  // is 180x160 anchored at (10, 20).
  EXPECT_NE(html.find("viewBox=%220 0 180 160%22"), std::string::npos);
  EXPECT_NE(html.find("mask-size:180px 160px"), std::string::npos);
  EXPECT_NE(html.find("mask-position:10px 20px"), std::string::npos);
  // Both rects must be emitted, each carrying the bounds-origin shift.
  EXPECT_NE(html.find("x=%22110%22 y=%22120%22"), std::string::npos)
      << "the mask layer's own rect must reach the mask SVG";
  EXPECT_NE(html.find("x=%2210%22 y=%2220%22"), std::string::npos)
      << "the child layer's rect must reach the mask SVG";
  EXPECT_EQ(CountOccurrences(html, "transform=%22matrix(1,0,0,1,-10,-20)%22"), 4u)
      << "two rects, each repeated across the -webkit- and unprefixed mask-image declarations";
}

// A recursive mask walk must consume the same layout-resolved layer position as normal layer
// rendering. Authored x/y stay zero when left/top constraints place this child at (40, 30).
CLI_TEST(PAGXHtmlTest, MaskGeometryUsesResolvedChildLayerPosition) {
  std::string xml =
      "<pagx width=\"200\" height=\"200\">"
      "  <Layer width=\"200\" height=\"200\">"
      "    <Layer id=\"m\" visible=\"false\" width=\"200\" height=\"200\">"
      "      <Fill color=\"#FFFFFF\"/>"
      "      <Layer left=\"40\" top=\"30\" width=\"50\" height=\"40\">"
      "        <Rectangle position=\"25,20\" size=\"50,40\"/>"
      "        <Fill color=\"#FFFFFF\"/>"
      "      </Layer>"
      "    </Layer>"
      "    <Layer mask=\"@m\" maskType=\"alpha\">"
      "      <Rectangle position=\"100,100\" size=\"200,200\"/>"
      "      <Fill color=\"#10B981\"/>"
      "    </Layer>"
      "  </Layer>"
      "</pagx>";
  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("viewBox=%220 0 50 40%22"), std::string::npos);
  EXPECT_NE(html.find("mask-position:40px 30px"), std::string::npos);
  EXPECT_EQ(html.find("mask-position:0px 0px"), std::string::npos);
}

// CSS measures `mask-position` from the masked element's own (0,0), which is exactly the space the
// mask geometry bounds are resolved in — the mask layer shares the masked layer's origin. A masked
// layer that sits away from the document origin must therefore not shift its mask off the element.
CLI_TEST(PAGXHtmlTest, MaskPositionIgnoresMaskedLayerOrigin) {
  std::string xml =
      "<pagx width=\"400\" height=\"300\">"
      "  <Layer width=\"400\" height=\"300\">"
      "    <Layer id=\"m\" visible=\"false\">"
      "      <Rectangle position=\"50,25\" size=\"100,50\"/>"
      "      <Fill color=\"#FFFFFF\"/>"
      "    </Layer>"
      "    <Layer left=\"100\" top=\"50\" width=\"100\" height=\"50\" mask=\"@m\" "
      "maskType=\"alpha\">"
      "      <Rectangle position=\"50,25\" size=\"100,50\"/>"
      "      <Fill color=\"#10B981\"/>"
      "    </Layer>"
      "  </Layer>"
      "</pagx>";
  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("mask-size:100px 50px"), std::string::npos);
  // The mask is anchored at the masked layer's own origin, so no position is emitted at all.
  EXPECT_EQ(html.find("mask-position"), std::string::npos);
}

// An offset mask geometry states its bounds origin as the position, still measured from the masked
// layer's origin rather than from the document.
CLI_TEST(PAGXHtmlTest, MaskPositionIsBoundsOriginWithinMaskedLayer) {
  std::string xml =
      "<pagx width=\"400\" height=\"300\">"
      "  <Layer width=\"400\" height=\"300\">"
      "    <Layer id=\"m\" visible=\"false\">"
      "      <Rectangle position=\"150,80\" size=\"40,20\"/>"
      "      <Fill color=\"#FFFFFF\"/>"
      "    </Layer>"
      "    <Layer left=\"100\" top=\"50\" width=\"400\" height=\"300\" mask=\"@m\" "
      "maskType=\"alpha\">"
      "      <Rectangle position=\"200,150\" size=\"400,300\"/>"
      "      <Fill color=\"#10B981\"/>"
      "    </Layer>"
      "  </Layer>"
      "</pagx>";
  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());
  // Bounds are x 130..170 / y 70..90 in the masked layer's space.
  EXPECT_NE(html.find("mask-position:130px 70px"), std::string::npos);
}

// The coordinate rounding pass rewrites every `<number>px` in a style attribute, so it has to step
// over `url(...)` payloads: a base64 data URI can contain runs that read as a zero length (`0px`)
// or a zero-prefixed one (`07px`), and rewriting those leaves the browser bytes it cannot decode.
CLI_TEST(PAGXHtmlTest, StyleRoundingSkipsUrlPayloads) {
  // "iVBORw0KGgo" is the PNG signature's base64; the two groups after it spell `0px` and `07px`.
  const std::string payload = "iVBORw0KGgo0pxA07pxAAAAAA==";
  std::string xml =
      "<pagx width=\"100\" height=\"100\">"
      "  <Layer width=\"100\" height=\"100\">"
      "    <Rectangle position=\"50,50\" size=\"100,100\"/>"
      "    <Fill><ImagePattern image=\"@img\"/></Fill>"
      "  </Layer>"
      "  <Resources><Image id=\"img\" source=\"data:image/png;base64," +
      payload +
      "\"/></Resources>"
      "</pagx>";
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find(payload), std::string::npos)
      << "the embedded payload must reach the browser verbatim";
  EXPECT_EQ(html.find("0A7pxAAAAAA=="), std::string::npos)
      << "rounding must not swallow a payload's `px` suffix or a leading zero";
}

// Descendants resolve their own mask painter. Their layer alpha, Fill alpha, and source alpha all
// participate in the emitted SVG opacity instead of reusing the root mask's paint.
CLI_TEST(PAGXHtmlTest, NestedLuminanceMaskPreservesLayerPaintAndAlpha) {
  std::string xml =
      "<pagx width=\"100\" height=\"50\">"
      "  <Layer width=\"100\" height=\"50\">"
      "    <Layer id=\"m\" visible=\"false\">"
      "      <Rectangle position=\"25,25\" size=\"50,50\"/>"
      "      <Fill color=\"#FFFFFF\"/>"
      "      <Layer alpha=\"0.5\">"
      "        <Rectangle position=\"75,25\" size=\"50,50\"/>"
      "        <Fill color=\"#00000080\" alpha=\"0.5\"/>"
      "      </Layer>"
      "    </Layer>"
      "    <Layer mask=\"@m\" maskType=\"luminance\">"
      "      <Rectangle position=\"50,25\" size=\"100,50\"/>"
      "      <Fill color=\"#10B981\"/>"
      "    </Layer>"
      "  </Layer>"
      "</pagx>";
  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("fill=%22%23000000%22 fill-opacity=%220.1255%22"), std::string::npos)
      << "the nested layer must use its own black fill and cumulative alpha";
  EXPECT_NE(html.find("fill=%22%23FFFFFF%22"), std::string::npos)
      << "the root mask geometry must retain its white fill";
}

// The mask layer's own matrix has to be baked into the emitted geometry. A transposing matrix
// used to be dropped entirely, leaving the un-transposed shape as the clip.
CLI_TEST(PAGXHtmlTest, MaskLayerMatrixTransposesGeometry) {
  std::string xml =
      "<pagx width=\"200\" height=\"200\">"
      "  <Layer width=\"200\" height=\"200\">"
      "    <Layer id=\"m\" visible=\"false\" x=\"10\" matrix=\"0,1,1,0,0,0\">"
      "      <Rectangle position=\"20,10\" size=\"40,20\"/>"
      "      <Fill color=\"#FFFFFF\"/>"
      "    </Layer>"
      "    <Layer mask=\"@m\" maskType=\"alpha\">"
      "      <Rectangle position=\"100,100\" size=\"200,200\"/>"
      "      <Fill color=\"#10B981\"/>"
      "    </Layer>"
      "  </Layer>"
      "</pagx>";
  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());
  // The 40x20 rect transposes into a 20x40 box, so the viewBox has to follow the matrix.
  EXPECT_NE(html.find("viewBox=%220 0 20 40%22"), std::string::npos);
  EXPECT_NE(html.find("transform=%22matrix(0,1,1,0,0,0)%22"), std::string::npos);
  EXPECT_NE(html.find("mask-size:20px 40px"), std::string::npos);
}

// Path elements have to contribute to the mask bounds. Without a Path branch the bounds loop
// found nothing and fell back to the whole document, stretching the mask over the full page.
CLI_TEST(PAGXHtmlTest, MaskPathProducesExactViewBox) {
  std::string xml =
      "<pagx width=\"200\" height=\"200\">"
      "  <Layer width=\"200\" height=\"200\">"
      "    <Layer id=\"m\" visible=\"false\">"
      "      <Path data=\"M 10,10 L 90,10 L 50,90 Z\"/>"
      "      <Fill color=\"#FFFFFF\"/>"
      "    </Layer>"
      "    <Layer mask=\"@m\" maskType=\"alpha\">"
      "      <Rectangle position=\"100,100\" size=\"200,200\"/>"
      "      <Fill color=\"#10B981\"/>"
      "    </Layer>"
      "  </Layer>"
      "</pagx>";
  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("viewBox=%220 0 80 80%22"), std::string::npos);
  EXPECT_NE(html.find("mask-size:80px 80px"), std::string::npos);
  EXPECT_NE(html.find("mask-position:10px 10px"), std::string::npos);
  EXPECT_EQ(html.find("mask-size:200px 200px"), std::string::npos)
      << "path bounds must not fall back to the document size";
}

// mask-size must match the SVG's own width/height. It used to emit the bounds' max extent, which
// only agrees with the intrinsic size when the bounds happen to start at the origin.
CLI_TEST(PAGXHtmlTest, MaskSizeMatchesTranslatedBounds) {
  std::string xml =
      "<pagx width=\"200\" height=\"200\">"
      "  <Layer width=\"200\" height=\"200\">"
      "    <Layer id=\"m\" visible=\"false\">"
      "      <Ellipse position=\"100,100\" size=\"80,40\"/>"
      "      <Fill color=\"#FFFFFF\"/>"
      "    </Layer>"
      "    <Layer mask=\"@m\" maskType=\"alpha\">"
      "      <Rectangle position=\"100,100\" size=\"200,200\"/>"
      "      <Fill color=\"#10B981\"/>"
      "    </Layer>"
      "  </Layer>"
      "</pagx>";
  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());
  // Bounds are x 60..140 / y 80..120, so the SVG is 80x40 and the origin shift moves into the
  // element transform while mask-position re-anchors it against the masked layer.
  EXPECT_NE(html.find("viewBox=%220 0 80 40%22"), std::string::npos);
  EXPECT_NE(html.find("mask-size:80px 40px"), std::string::npos);
  EXPECT_NE(html.find("mask-position:60px 80px"), std::string::npos);
  EXPECT_NE(html.find("transform=%22matrix(1,0,0,1,-60,-80)%22"), std::string::npos);
  EXPECT_EQ(html.find("mask-size:140px 120px"), std::string::npos)
      << "mask-size must be the intrinsic size, not the bounds max extent";
}

// Mask shapes are commonly wrapped in a Group. Dropping the Group's contents leaves an empty mask
// SVG, which makes the masked layer fully transparent.
CLI_TEST(PAGXHtmlTest, MaskGeometryIncludesGroupContents) {
  std::string xml =
      "<pagx width=\"200\" height=\"200\">"
      "  <Layer width=\"200\" height=\"200\">"
      "    <Layer id=\"m\" visible=\"false\">"
      "      <Group position=\"20,30\">"
      "        <Rectangle position=\"50,50\" size=\"40,20\"/>"
      "      </Group>"
      "      <Fill color=\"#FFFFFF\"/>"
      "    </Layer>"
      "    <Layer mask=\"@m\" maskType=\"alpha\">"
      "      <Rectangle position=\"100,100\" size=\"200,200\"/>"
      "      <Fill color=\"#10B981\"/>"
      "    </Layer>"
      "  </Layer>"
      "</pagx>";
  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());
  // The rect covers x 30..70 / y 40..60 and the group shifts it by (20,30), so the mask SVG is
  // 40x20 at position (50,70) relative to the un-transformed masked layer.
  EXPECT_NE(html.find("mask-size:40px 20px"), std::string::npos);
  EXPECT_NE(html.find("mask-position:50px 70px"), std::string::npos);
}

// tgfx skips invisible layers together with their subtree when it draws the mask, while the mask
// root itself is forced visible. An invisible child must therefore contribute no mask geometry.
CLI_TEST(PAGXHtmlTest, MaskSkipsInvisibleChildLayers) {
  std::string xml =
      "<pagx width=\"200\" height=\"200\">"
      "  <Layer width=\"200\" height=\"200\">"
      "    <Layer id=\"m\" visible=\"false\">"
      "      <Rectangle position=\"100,100\" size=\"40,40\"/>"
      "      <Fill color=\"#FFFFFF\"/>"
      "      <Layer visible=\"false\">"
      "        <Rectangle position=\"120,120\" size=\"400,400\"/>"
      "        <Fill color=\"#FFFFFF\"/>"
      "      </Layer>"
      "    </Layer>"
      "    <Layer mask=\"@m\" maskType=\"alpha\">"
      "      <Rectangle position=\"100,100\" size=\"200,200\"/>"
      "      <Fill color=\"#10B981\"/>"
      "    </Layer>"
      "  </Layer>"
      "</pagx>";
  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());
  // Only the visible 40x40 rect at (100,100) counts; the invisible 400x400 rect would expand the
  // bounds to include the whole document.
  EXPECT_NE(html.find("mask-size:40px 40px"), std::string::npos);
  EXPECT_NE(html.find("mask-position:80px 80px"), std::string::npos);
  EXPECT_EQ(html.find("mask-size:400px 400px"), std::string::npos)
      << "geometry of an invisible child layer must not reach the mask";
}

// Locates the first layer carrying a mask reference, depth first.
static const pagx::Layer* FindMaskedLayer(const pagx::Layer* layer) {
  if (layer == nullptr) {
    return nullptr;
  }
  if (layer->mask != nullptr) {
    return layer;
  }
  for (auto* child : layer->children) {
    auto* found = FindMaskedLayer(child);
    if (found != nullptr) {
      return found;
    }
  }
  return nullptr;
}

// Locates the first Ellipse under `layer` and reports the transform chain accumulated from
// `layer` down to the layer that owns it.
static const pagx::Ellipse* FindEllipseWithTransform(const pagx::Layer* layer,
                                                     const pagx::Matrix& parent,
                                                     pagx::Matrix* outMatrix) {
  if (layer == nullptr) {
    return nullptr;
  }
  pagx::Matrix lm = layer->matrix;
  if (layer->x != 0 || layer->y != 0) {
    lm = pagx::Matrix::Translate(layer->x, layer->y) * lm;
  }
  pagx::Matrix combined = parent * lm;
  for (auto* e : layer->contents) {
    if (e->nodeType() == pagx::NodeType::Ellipse) {
      *outMatrix = combined;
      return static_cast<const pagx::Ellipse*>(e);
    }
  }
  for (auto* child : layer->children) {
    auto* found = FindEllipseWithTransform(child, combined, outMatrix);
    if (found != nullptr) {
      return found;
    }
  }
  return nullptr;
}

// Re-importing the exported HTML must land the mask geometry back where it started. This pins
// the three pieces that have to agree for that to hold: the viewBox origin stays at zero, the
// origin shift rides along in the element transform, and mask-size equals the SVG's intrinsic
// size so the importer resolves a scale of exactly 1.
CLI_TEST(PAGXHtmlTest, MaskExportRoundTripsTranslatedBounds) {
  std::string xml =
      "<pagx width=\"200\" height=\"200\">"
      "  <Layer width=\"200\" height=\"200\">"
      "    <Layer id=\"m\" visible=\"false\">"
      "      <Ellipse position=\"100,100\" size=\"80,40\"/>"
      "      <Fill color=\"#FFFFFF\"/>"
      "    </Layer>"
      "    <Layer mask=\"@m\" maskType=\"alpha\">"
      "      <Rectangle position=\"100,100\" size=\"200,200\"/>"
      "      <Fill color=\"#10B981\"/>"
      "    </Layer>"
      "  </Layer>"
      "</pagx>";
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());

  // WrapHtmlDocument targets browsers and emits an unclosed <meta>, which the XML-backed
  // importer rejects. Re-import needs a well-formed wrapper instead.
  auto wrapped = "<html><body style=\"width:200px;height:200px\">" + html + "</body></html>";
  auto doc = pagx::HTMLImporter::ParseString(wrapped);
  ASSERT_NE(doc, nullptr);
  const pagx::Layer* masked = nullptr;
  for (auto* layer : doc->layers) {
    masked = FindMaskedLayer(layer);
    if (masked != nullptr) {
      break;
    }
  }
  ASSERT_NE(masked, nullptr);
  EXPECT_EQ(masked->maskType, pagx::MaskType::Alpha);

  pagx::Matrix chain = {};
  auto* ellipse = FindEllipseWithTransform(masked->mask, {}, &chain);
  ASSERT_NE(ellipse, nullptr);
  EXPECT_NEAR(ellipse->size.width, 80.0f, 0.01f);
  EXPECT_NEAR(ellipse->size.height, 40.0f, 0.01f);
  auto center = chain.mapPoint(ellipse->position);
  EXPECT_NEAR(center.x, 100.0f, 0.01f);
  EXPECT_NEAR(center.y, 100.0f, 0.01f);
}

CLI_TEST(PAGXHtmlTest, ScrollRectLayoutKeepsChildrenInFlexFlow) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/unit/scroll_rect_flex_flow.pagx"), options);
  ASSERT_FALSE(html.empty());

  auto offsetStylePos = html.find("style=\"position:relative;left:-5px;top:-7px");
  ASSERT_NE(offsetStylePos, std::string::npos);
  auto offsetStyleEnd = html.find('"', offsetStylePos + 7);
  ASSERT_NE(offsetStyleEnd, std::string::npos);
  auto offsetStyle = html.substr(offsetStylePos, offsetStyleEnd - offsetStylePos);
  EXPECT_NE(offsetStyle.find("display:flex"), std::string::npos);
  EXPECT_NE(offsetStyle.find("flex-direction:row"), std::string::npos);
  EXPECT_NE(offsetStyle.find("gap:12px"), std::string::npos);

  auto firstPos = html.find("id=\"first\"", offsetStyleEnd);
  auto secondPos = html.find("id=\"second\"", offsetStyleEnd);
  ASSERT_NE(firstPos, std::string::npos);
  ASSERT_NE(secondPos, std::string::npos);
  EXPECT_LT(firstPos, secondPos);
}

CLI_TEST(PAGXHtmlTest, FixedFlexItemKeepsDeclaredWidthInScrollRectLayout) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/unit/fixed_flex_item_scroll.pagx"), options);
  ASSERT_FALSE(html.empty());

  auto idPos = html.find("id=\"fixed\"");
  ASSERT_NE(idPos, std::string::npos);
  auto tagStart = html.rfind('<', idPos);
  ASSERT_NE(tagStart, std::string::npos);
  auto tagEnd = html.find('>', idPos);
  ASSERT_NE(tagEnd, std::string::npos);
  auto tag = html.substr(tagStart, tagEnd - tagStart);
  EXPECT_NE(tag.find("width:120px"), std::string::npos);
  EXPECT_NE(tag.find("flex-shrink:0"), std::string::npos);
  EXPECT_EQ(tag.find("flex:1"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, VerticalFlexTextBoxResolvedHeightDoesNotCollapse) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/unit/vertical_text_box_height.pagx"), options);
  ASSERT_FALSE(html.empty());

  auto idPos = html.find("id=\"description\"");
  ASSERT_NE(idPos, std::string::npos);
  auto tagStart = html.rfind('<', idPos);
  ASSERT_NE(tagStart, std::string::npos);
  auto tagEnd = html.find('>', idPos);
  ASSERT_NE(tagEnd, std::string::npos);
  auto tag = html.substr(tagStart, tagEnd - tagStart);
  EXPECT_NE(tag.find("height:48px"), std::string::npos);
  EXPECT_EQ(tag.find("flex:1"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, VerticalFlexScrollRectContainerKeepsResolvedHeight) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/unit/vertical_scroll_rect_height.pagx"),
      options);
  ASSERT_FALSE(html.empty());

  auto idPos = html.find("id=\"scroller\"");
  ASSERT_NE(idPos, std::string::npos);
  auto tagStart = html.rfind('<', idPos);
  ASSERT_NE(tagStart, std::string::npos);
  auto tagEnd = html.find('>', idPos);
  ASSERT_NE(tagEnd, std::string::npos);
  auto tag = html.substr(tagStart, tagEnd - tagStart);
  EXPECT_NE(tag.find("height:40px"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, FlexItemWithChildLayerKeepsMeasuredWidth) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/unit/flex_child_layer_width.pagx"), options);
  ASSERT_FALSE(html.empty());

  auto idPos = html.find("id=\"wrapper\"");
  ASSERT_NE(idPos, std::string::npos);
  auto tagStart = html.rfind('<', idPos);
  ASSERT_NE(tagStart, std::string::npos);
  auto tagEnd = html.find('>', idPos);
  ASSERT_NE(tagEnd, std::string::npos);
  auto tag = html.substr(tagStart, tagEnd - tagStart);
  EXPECT_NE(tag.find("width:40px"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, CompositionLayerWithFilterKeepsDeclaredSize) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/unit/composition_filter_size.pagx"), options);
  ASSERT_FALSE(html.empty());

  auto idPos = html.find("id=\"iconLayer\"");
  ASSERT_NE(idPos, std::string::npos);
  auto tagStart = html.rfind('<', idPos);
  ASSERT_NE(tagStart, std::string::npos);
  auto tagEnd = html.find('>', idPos);
  ASSERT_NE(tagEnd, std::string::npos);
  auto tag = html.substr(tagStart, tagEnd - tagStart);
  EXPECT_NE(tag.find("width:20px"), std::string::npos);
  EXPECT_NE(tag.find("height:20px"), std::string::npos);
}

// =============================================================================
// Layer styles
// =============================================================================

CLI_TEST(PAGXHtmlTest, ShadowSpreadWarnings) {
  for (const auto* spread : {"8", "-8", "0"}) {
    for (const auto* blend : {"normal", "multiply"}) {
      SCOPED_TRACE(std::string(spread) + " " + blend);
      auto xml = std::string(R"(<pagx width="100" height="100"><Layer id="panel">)") +
                 R"(<Rectangle size="80,80"/><Fill color="#FF0000"/>)" +
                 R"(<DropShadowStyle spread=")" + spread + R"(" blendMode=")" + blend + R"("/>)" +
                 R"(<InnerShadowStyle spread=")" + spread + R"(" blendMode=")" + blend +
                 R"("/></Layer></pagx>)";
      std::vector<std::string> warnings;
      auto html = ConvertToHTML(pagx::PAGXImporter::FromXML(xml), {}, &warnings);
      EXPECT_FALSE(html.empty());
      if (std::string(spread) == "0") {
        EXPECT_TRUE(warnings.empty());
      } else {
        ASSERT_EQ(warnings.size(), 2u);
        EXPECT_EQ(warnings[0].rfind("HTMLExporter: warning:", 0), 0u);
        EXPECT_EQ(warnings[1].rfind("HTMLExporter: warning:", 0), 0u);
        EXPECT_NE(warnings[0].find("DropShadowStyle spread"), std::string::npos);
        EXPECT_NE(warnings[1].find("InnerShadowStyle spread"), std::string::npos);
        EXPECT_NE(warnings[0].find("layer 'panel'"), std::string::npos);
        EXPECT_NE(warnings[1].find("layer 'panel'"), std::string::npos);
      }
    }
  }
}

CLI_TEST(PAGXHtmlTest, StyleShadows) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/style_shadows.pagx"));
  ASSERT_FALSE(html.empty());
  // Drop shadow → drop-shadow / box-shadow / SVG filter
  // Inner shadow → box-shadow inset / SVG filter
  // Background blur → backdrop-filter
}

// =============================================================================
// Layer filters
// =============================================================================

CLI_TEST(PAGXHtmlTest, FilterAll) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/filter_all.pagx"));
  ASSERT_FALSE(html.empty());
  // Uniform blur → filter:blur()
  // Asymmetric blur → SVG feGaussianBlur
  // DropShadowFilter → filter:drop-shadow()
  // ColorMatrixFilter → SVG feColorMatrix
}

CLI_TEST(PAGXHtmlTest, TextureFilterRoundTrip) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.rectWidth = 120;
  fixtureOptions.rectHeight = 120;
  fixtureOptions.sizeX = 32;
  fixtureOptions.sizeY = 16;
  fixtureOptions.radius = 12;
  fixtureOptions.seed = 3491;
  fixtureOptions.clipToShape = true;
  auto doc = pag::MakeTextureTestDocument(fixtureOptions).document;

  pagx::HTMLExportOptions options;
  options.bakeUnsupported = false;
  std::vector<std::string> warnings;
  auto html = ConvertToHTML(doc, options, &warnings);
  ASSERT_FALSE(html.empty());
  ASSERT_EQ(warnings.size(), 1u);
  EXPECT_EQ(warnings[0].rfind("HTMLExporter: warning:", 0), 0u);
  EXPECT_NE(warnings[0].find("TextureFilter on layer"), std::string::npos);
  EXPECT_NE(warnings[0].find("feTurbulence approximation"), std::string::npos);
  EXPECT_NE(html.find("<feTurbulence"), std::string::npos);
  EXPECT_NE(html.find("<feDisplacementMap"), std::string::npos);
  EXPECT_EQ(html.find("<feComponentTransfer"), std::string::npos);
  EXPECT_NE(html.find("data-pagx-seed=\"3491\""), std::string::npos);
  EXPECT_EQ(html.find("data-pagx-clip-to-shape"), std::string::npos);

  auto wrapped = "<html><body style=\"width:200px;height:200px\">" + html + "</body></html>";
  auto reimported = pagx::HTMLImporter::ParseString(wrapped);
  ASSERT_NE(reimported, nullptr);
  const auto* imported = pag::FindTextureFilter(*reimported);
  ASSERT_NE(imported, nullptr);
  EXPECT_FLOAT_EQ(imported->sizeX, 32.0f);
  EXPECT_FLOAT_EQ(imported->sizeY, 16.0f);
  EXPECT_FLOAT_EQ(imported->radius, 12.0f);
  EXPECT_EQ(imported->seed, 3491U);
  EXPECT_TRUE(imported->clipToShape);
}

CLI_TEST(PAGXHtmlTest, TextureFilterImportRejectsNonFiniteParameters) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.width = 100;
  fixtureOptions.height = 100;
  fixtureOptions.rectX = 50;
  fixtureOptions.rectY = 50;
  fixtureOptions.sizeX = 8;
  fixtureOptions.sizeY = 8;
  fixtureOptions.color = {1, 0, 0, 1};
  auto doc = pag::MakeTextureTestDocument(fixtureOptions).document;

  pagx::HTMLExportOptions options;
  options.bakeUnsupported = false;
  auto html = ConvertToHTML(doc, options);
  ASSERT_FALSE(html.empty());
  auto replaceOnce = [&](const std::string& from, const std::string& to) {
    auto position = html.find(from);
    ASSERT_NE(position, std::string::npos) << from;
    html.replace(position, from.size(), to);
  };
  replaceOnce("data-pagx-size-x=\"8\"", "data-pagx-size-x=\"nan\"");
  replaceOnce("data-pagx-size-y=\"8\"", "data-pagx-size-y=\"150\"");
  replaceOnce("scale=\"8\"", "scale=\"nan\"");

  auto imported = pagx::HTMLImporter::ParseString(
      "<html><body style=\"width:100px;height:100px\">" + html + "</body></html>");
  ASSERT_NE(imported, nullptr);
  const auto* importedTexture = pag::FindTextureFilter(*imported);
  EXPECT_EQ(importedTexture, nullptr);
  ASSERT_FALSE(imported->layers.empty());
  EXPECT_TRUE(imported->layers.front()->filters.empty());
  EXPECT_TRUE(std::any_of(
      imported->errors.begin(), imported->errors.end(),
      [](const std::string& error) { return error.find("finite") != std::string::npos; }));
}

CLI_TEST(PAGXHtmlTest, TextureFilterClipOff) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.rectWidth = 120;
  fixtureOptions.rectHeight = 120;
  fixtureOptions.sizeX = 32;
  fixtureOptions.sizeY = 16;
  fixtureOptions.radius = 80;
  fixtureOptions.seed = 3491;
  auto doc = pag::MakeTextureTestDocument(fixtureOptions).document;

  pagx::HTMLExportOptions options;
  options.bakeUnsupported = false;
  auto html = ConvertToHTML(doc, options);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("<feDisplacementMap"), std::string::npos);
  EXPECT_EQ(html.find("data-pagx-clip-to-shape"), std::string::npos);
  EXPECT_EQ(html.find("<feComponentTransfer"), std::string::npos);
  EXPECT_EQ(html.find("operator=\"atop\""), std::string::npos);

  auto wrapped = "<html><body style=\"width:200px;height:200px\">" + html + "</body></html>";
  auto reimported = pagx::HTMLImporter::ParseString(wrapped);
  ASSERT_NE(reimported, nullptr);
  const auto* imported = pag::FindTextureFilter(*reimported);
  ASSERT_NE(imported, nullptr);
  EXPECT_FALSE(imported->clipToShape);
}

CLI_TEST(PAGXHtmlTest, TextureFilterSmallBoundsAndPreciseSizes) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* texture = doc->makeNode<pagx::TextureFilter>();
  texture->sizeX = 0.00001f;
  texture->sizeY = 0.00002f;
  texture->radius = 20.f;
  texture->clipToShape = false;
  for (const auto dimension : {20.f, 100.f}) {
    auto* layer = doc->makeNode<pagx::Layer>();
    layer->width = dimension;
    layer->height = dimension;
    auto* rect = doc->makeNode<pagx::Rectangle>();
    rect->size = {dimension, dimension};
    rect->position = {dimension / 2, dimension / 2};
    auto* fill = doc->makeNode<pagx::Fill>();
    auto* color = doc->makeNode<pagx::SolidColor>();
    color->color = {0.2f, 0.4f, 0.8f, 0.5f};
    fill->color = color;
    layer->contents = {rect, fill};
    layer->filters = {texture};
    doc->layers.push_back(layer);
  }
  pagx::HTMLExportOptions options;
  options.bakeUnsupported = false;
  auto html = ConvertToHTML(doc, options);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(CountOccurrences(html, "filterUnits=\"userSpaceOnUse\""), 2u) << html;
  EXPECT_NE(html.find("baseFrequency=\"100000 50000\""), std::string::npos) << html;
  auto imported = pagx::HTMLImporter::ParseString(
      "<html><body style=\"width:200px;height:200px\">" + html + "</body></html>");
  ASSERT_NE(imported, nullptr);
  size_t textures = 0;
  for (const auto& node : imported->nodes) {
    if (node->nodeType() != pagx::NodeType::TextureFilter) continue;
    auto* restored = static_cast<const pagx::TextureFilter*>(node.get());
    EXPECT_FLOAT_EQ(restored->sizeX, texture->sizeX);
    EXPECT_FLOAT_EQ(restored->sizeY, texture->sizeY);
    textures++;
  }
  EXPECT_EQ(textures, 2u);
}

CLI_TEST(PAGXHtmlTest, TextureFilterRegionIncludesSiblingEffects) {
  auto doc = pagx::PAGXDocument::Make(400, 300);
  for (const bool addShadow : {false, true}) {
    auto* layer = doc->makeNode<pagx::Layer>();
    layer->width = 40;
    layer->height = 40;
    layer->x = addShadow ? 240 : 80;
    layer->y = 130;
    auto* rect = doc->makeNode<pagx::Rectangle>();
    rect->position = {20, 20};
    rect->size = {40, 40};
    auto* fill = doc->makeNode<pagx::Fill>();
    auto* color = doc->makeNode<pagx::SolidColor>();
    color->color = {0.1f, 0.1f, 0.1f, 1.0f};
    fill->color = color;
    auto* texture = doc->makeNode<pagx::TextureFilter>();
    texture->sizeX = 10;
    texture->sizeY = 10;
    texture->radius = 1;
    texture->clipToShape = false;
    layer->contents = {rect, fill};
    if (addShadow) {
      auto* shadow = doc->makeNode<pagx::DropShadowFilter>();
      shadow->offsetX = 80;
      shadow->offsetY = 80;
      shadow->blurX = 10;
      shadow->blurY = 10;
      shadow->color = {0.2f, 0.4f, 0.8f, 1.0f};
      layer->filters = {shadow, texture};
    } else {
      auto* blur = doc->makeNode<pagx::BlurFilter>();
      blur->blurX = 100;
      blur->blurY = 100;
      layer->filters = {blur, texture};
    }
    doc->layers.push_back(layer);
  }

  pagx::HTMLExportOptions options;
  options.bakeUnsupported = false;
  auto html = ConvertToHTML(doc, options);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(CountOccurrences(html, "filterUnits=\"userSpaceOnUse\""), 2u) << html;
  EXPECT_EQ(CountOccurrences(html, "<filter "), 2u) << html;
  auto blurFilter = FindEnclosingFilterTag(html, "stdDeviation=\"100\"");
  ASSERT_FALSE(blurFilter.empty()) << html;
  auto blurX = FindFloatAttribute(blurFilter, "x");
  auto blurY = FindFloatAttribute(blurFilter, "y");
  auto blurWidth = FindFloatAttribute(blurFilter, "width");
  auto blurHeight = FindFloatAttribute(blurFilter, "height");
  EXPECT_LE(blurX, -100.0f) << blurFilter;
  EXPECT_LE(blurY, -100.0f) << blurFilter;
  EXPECT_GE(blurX + blurWidth, 140.0f) << blurFilter;
  EXPECT_GE(blurY + blurHeight, 140.0f) << blurFilter;
  auto shadowFilter = FindEnclosingFilterTag(html, "dx=\"80\"");
  ASSERT_FALSE(shadowFilter.empty()) << html;
  auto shadowX = FindFloatAttribute(shadowFilter, "x");
  auto shadowY = FindFloatAttribute(shadowFilter, "y");
  auto shadowWidth = FindFloatAttribute(shadowFilter, "width");
  auto shadowHeight = FindFloatAttribute(shadowFilter, "height");
  EXPECT_LE(shadowX, 0.0f) << shadowFilter;
  EXPECT_LE(shadowY, 0.0f) << shadowFilter;
  EXPECT_GE(shadowX + shadowWidth, 120.0f) << shadowFilter;
  EXPECT_GE(shadowY + shadowHeight, 120.0f) << shadowFilter;
}

CLI_TEST(PAGXHtmlTest, TextureFilterWarningsCoverCachedLayers) {
  auto doc = pagx::PAGXDocument::Make(240, 120);
  auto* texture = doc->makeNode<pagx::TextureFilter>();
  texture->sizeX = 12;
  texture->sizeY = 12;
  texture->radius = 4;
  for (const auto& layerId : {std::string("texture-a"), std::string("texture-b")}) {
    auto* layer = doc->makeNode<pagx::Layer>(layerId);
    layer->width = 100;
    layer->height = 100;
    auto* rect = doc->makeNode<pagx::Rectangle>();
    rect->position = {50, 50};
    rect->size = {80, 80};
    auto* fill = doc->makeNode<pagx::Fill>();
    auto* color = doc->makeNode<pagx::SolidColor>();
    color->color = {0.2f, 0.4f, 0.8f, 1.0f};
    fill->color = color;
    layer->contents = {rect, fill};
    layer->filters = {texture};
    doc->layers.push_back(layer);
  }

  pagx::HTMLExportOptions options;
  options.bakeUnsupported = false;
  std::vector<std::string> warnings;
  auto html = ConvertToHTML(doc, options, &warnings);
  ASSERT_FALSE(html.empty());
  size_t warningCountA = 0;
  size_t warningCountB = 0;
  for (const auto& warning : warnings) {
    warningCountA += warning.find("texture-a") != std::string::npos ? 1 : 0;
    warningCountB += warning.find("texture-b") != std::string::npos ? 1 : 0;
  }
  EXPECT_EQ(warningCountA, 1u);
  EXPECT_EQ(warningCountB, 1u);
  EXPECT_EQ(CountOccurrences(html, "filterUnits=\"userSpaceOnUse\""), 1u)
      << "identical filter chains and bounds should reuse one filter definition";
}

CLI_TEST(PAGXHtmlTest, TextureRendererSkipsBuildWithoutCandidates) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.2f, 0.4f, 0.8f, 1.0f};
  fill->color = color;
  auto* identity = doc->makeNode<pagx::TextureFilter>();
  identity->sizeX = 0;
  layer->contents = {rect, fill};
  layer->filters = {identity};
  doc->layers = {layer};
  doc->applyLayout();

  std::vector<std::string> warnings;
  std::unordered_map<const pagx::Layer*, pagx::BakedTextureLayer> baked;
  pagx::HTMLWriterContext context;
  context.warnings = &warnings;
  pagx::HTMLTextureFilterRenderer::RenderAll(*doc, &context, 1.0f, &baked);
  EXPECT_EQ(context.layerBuildResult, nullptr);
  EXPECT_TRUE(baked.empty());
  EXPECT_TRUE(warnings.empty());
}

CLI_TEST(PAGXHtmlTest, TextureFilterCacheSignatureUsesNormalizedParameters) {
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto addLayer = [&](float sizeX) {
    auto* layer = doc->makeNode<pagx::Layer>();
    layer->width = 100;
    layer->height = 100;
    auto* rect = doc->makeNode<pagx::Rectangle>();
    rect->position = {50, 50};
    rect->size = {80, 80};
    auto* fill = doc->makeNode<pagx::Fill>();
    auto* color = doc->makeNode<pagx::SolidColor>();
    color->color = {0.2f, 0.4f, 0.8f, 1.0f};
    fill->color = color;
    auto* texture = doc->makeNode<pagx::TextureFilter>();
    texture->sizeX = sizeX;
    texture->sizeY = 8;
    texture->radius = 4;
    texture->clipToShape = true;
    layer->contents = {rect, fill};
    layer->filters = {texture};
    doc->layers.push_back(layer);
  };
  addLayer(NAN);
  addLayer(0);

  pagx::HTMLExportOptions options;
  options.bakeUnsupported = false;
  auto html = ConvertToHTML(doc, options);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(CountOccurrences(html, "<filter "), 2u) << html;
  EXPECT_NE(html.find("data-pagx-size-x=\"0.5\""), std::string::npos) << html;
  EXPECT_NE(html.find("data-pagx-size-x=\"0\""), std::string::npos) << html;
}

CLI_TEST(PAGXHtmlTest, NonTextureFilterChainKeepsPercentageRegion) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 200;
  layer->height = 200;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {100, 100};
  rect->size = {120, 80};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.2f, 0.4f, 0.8f, 1.0f};
  fill->color = color;
  auto* blur = doc->makeNode<pagx::BlurFilter>();
  blur->blurX = 20;
  blur->blurY = 5;
  layer->contents = {rect, fill};
  layer->filters = {blur};
  doc->layers = {layer};

  auto html = ConvertToHTML(doc);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(html.find("filterUnits=\"userSpaceOnUse\""), std::string::npos) << html;
  EXPECT_NE(html.find("x=\"-50%\""), std::string::npos) << html;
  EXPECT_NE(html.find("width=\"200%\""), std::string::npos) << html;
}

CLI_TEST(PAGXHtmlTest, TextureFilterRasterizesByDefault) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.rectWidth = 120;
  fixtureOptions.rectHeight = 80;
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;

  std::vector<std::string> warnings;
  auto html = ConvertToHTML(doc, pagx::HTMLExportOptions(), &warnings);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("<img"), std::string::npos) << html;
  EXPECT_NE(html.find("tmp-assets/texture_"), std::string::npos) << html;
  EXPECT_EQ(html.find("<feTurbulence"), std::string::npos) << html;
  ASSERT_EQ(warnings.size(), 1u);
  EXPECT_EQ(warnings[0].rfind("HTMLExporter: warning:", 0), 0u);
  EXPECT_NE(warnings[0].find("was rasterized"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, TextureBakeUsesIntegerCssBounds) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.rectX = 100.125f;
  fixtureOptions.rectY = 100.125f;
  fixtureOptions.rectWidth = 80.25f;
  fixtureOptions.rectHeight = 60.75f;
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;

  auto html = ConvertToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto image = FindTagContaining(html, "texture_");
  ASSERT_FALSE(image.empty()) << html;
  auto styleStart = image.find("style=\"");
  ASSERT_NE(styleStart, std::string::npos) << image;
  styleStart += 7;
  auto styleEnd = image.find('"', styleStart);
  ASSERT_NE(styleEnd, std::string::npos) << image;
  auto style = image.substr(styleStart, styleEnd - styleStart);
  EXPECT_EQ(style.find('.'), std::string::npos) << style;
}

CLI_TEST(PAGXHtmlTest, TextureBakeKeepsOuterBlendAndIsolation) {
  for (const bool passThroughBackground : {true, false}) {
    SCOPED_TRACE(passThroughBackground);
    pag::TextureTestDocumentOptions fixtureOptions;
    fixtureOptions.layerId = "blend-layer";
    fixtureOptions.rectWidth = 120;
    fixtureOptions.rectHeight = 80;
    auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
    auto doc = fixture.document;
    auto* layer = fixture.layer;
    layer->blendMode = pagx::BlendMode::Multiply;
    layer->passThroughBackground = passThroughBackground;

    auto html = ConvertToHTML(doc);
    ASSERT_FALSE(html.empty());
    EXPECT_NE(html.find("<img"), std::string::npos) << html;
    auto layerTag = FindTagContaining(html, "id=\"blend-layer\"");
    ASSERT_FALSE(layerTag.empty()) << html;
    EXPECT_NE(layerTag.find("mix-blend-mode:multiply"), std::string::npos) << layerTag;
    bool hasIsolation = layerTag.find("isolation:isolate") != std::string::npos;
    EXPECT_EQ(hasIsolation, !passThroughBackground) << layerTag;
  }
}

CLI_TEST(PAGXHtmlTest, TextureBakeStaysDisabledForAnimatedContent) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.layerId = "textured";
  fixtureOptions.rectId = "animatedRect";
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;

  auto* animation = AddTestAnimation(doc, "rect-animation");
  auto* object = AddTestAnimationObject(doc, animation, "animatedRect");
  AddTestFloatChannel(doc, object, "size.width", 60);

  std::vector<std::string> warnings;
  auto html = ConvertToHTML(doc, pagx::HTMLExportOptions(), &warnings);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(html.find("<img"), std::string::npos) << html;
  EXPECT_NE(html.find("<feTurbulence"), std::string::npos) << html;
  ASSERT_FALSE(warnings.empty());
  EXPECT_NE(warnings[0].find("animation"), std::string::npos) << warnings[0];
  auto filterTag = FindTagContaining(html, "<filter ");
  ASSERT_FALSE(filterTag.empty()) << html;
  EXPECT_EQ(filterTag.find("filterUnits=\"userSpaceOnUse\""), std::string::npos) << filterTag;
}

CLI_TEST(PAGXHtmlTest, AnimatedTextureFallbackUsesPerLayerRegion) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  for (int index = 0; index < 2; ++index) {
    float dimension = index == 0 ? 20.0f : 100.0f;
    auto* layer = doc->makeNode<pagx::Layer>();
    layer->width = dimension;
    layer->height = dimension;
    auto* rect = doc->makeNode<pagx::Rectangle>(index == 0 ? "smallRect" : "largeRect");
    rect->position = {dimension / 2.0f, dimension / 2.0f};
    rect->size = {dimension, dimension};
    auto* fill = doc->makeNode<pagx::Fill>();
    auto* color = doc->makeNode<pagx::SolidColor>();
    color->color = {0.2f, 0.4f, 0.8f, 1.0f};
    fill->color = color;
    layer->contents = {rect, fill};
    auto* texture = doc->makeNode<pagx::TextureFilter>();
    texture->sizeX = 10;
    texture->sizeY = 10;
    texture->radius = 20;
    layer->filters = {texture};
    doc->layers.push_back(layer);

    auto* animation = AddTestAnimation(doc, index == 0 ? "smallAnimation" : "largeAnimation");
    auto* object = AddTestAnimationObject(doc, animation, rect->id);
    AddTestFloatChannel(doc, object, "size.width", dimension + 10.0f);
  }

  pagx::HTMLExportOptions options;
  options.bakeUnsupported = false;
  auto html = ConvertToHTML(doc, options);
  ASSERT_FALSE(html.empty());
  ASSERT_EQ(CountOccurrences(html, "<filter "), 2u) << html;
  auto firstStart = html.find("<filter ");
  auto firstEnd = html.find('>', firstStart);
  auto secondStart = html.find("<filter ", firstStart + 1);
  auto secondEnd = html.find('>', secondStart);
  ASSERT_NE(firstEnd, std::string::npos);
  ASSERT_NE(secondStart, std::string::npos);
  ASSERT_NE(secondEnd, std::string::npos);
  auto firstTag = html.substr(firstStart, firstEnd - firstStart + 1);
  auto secondTag = html.substr(secondStart, secondEnd - secondStart + 1);
  EXPECT_EQ(firstTag.find("filterUnits=\"userSpaceOnUse\""), std::string::npos) << firstTag;
  EXPECT_EQ(secondTag.find("filterUnits=\"userSpaceOnUse\""), std::string::npos) << secondTag;
  auto firstWidth = FindAttribute(firstTag, "width");
  auto secondWidth = FindAttribute(secondTag, "width");
  EXPECT_FALSE(firstWidth.empty()) << firstTag;
  EXPECT_FALSE(secondWidth.empty()) << secondTag;
  EXPECT_NE(firstWidth, secondWidth) << firstTag << "\n" << secondTag;
}

CLI_TEST(PAGXHtmlTest, TextureBakeStaysDisabledForAnimatedFilter) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.layerId = "textured";
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;
  auto* layer = fixture.layer;
  auto* texture = fixture.texture;
  auto* blur = doc->makeNode<pagx::BlurFilter>("animatedBlur");
  blur->blurX = 6;
  blur->blurY = 6;
  layer->filters = {texture, blur};

  auto* animation = AddTestAnimation(doc, "blur-animation");
  auto* object = AddTestAnimationObject(doc, animation, "animatedBlur");
  AddTestFloatChannel(doc, object, "blurX", 12);

  auto html = ConvertToHTML(doc);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(html.find("<img"), std::string::npos) << html;
  EXPECT_NE(html.find("<feTurbulence"), std::string::npos) << html;
  EXPECT_NE(html.find("@keyframes"), std::string::npos) << html;
  EXPECT_NE(html.find("blur("), std::string::npos) << html;
}

CLI_TEST(PAGXHtmlTest, TextureBakeAllowsOuterLayerAnimation) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.layerId = "animatedLayer";
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;

  auto* animation = AddTestAnimation(doc, "layer-animation");
  auto* object = AddTestAnimationObject(doc, animation, "animatedLayer");
  AddTestFloatChannel(doc, object, "x", 80);

  auto html = ConvertToHTML(doc);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("<img"), std::string::npos) << html;
  EXPECT_EQ(html.find("<feTurbulence"), std::string::npos) << html;
  EXPECT_NE(html.find("@keyframes"), std::string::npos) << html;
}

CLI_TEST(PAGXHtmlTest, TextureBakeAllowsOuterVisibilityAnimation) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.layerId = "animatedVisibility";
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;
  auto* layer = fixture.layer;
  layer->visible = false;

  auto* animation = AddTestAnimation(doc, "visibility-animation");
  auto* object = AddTestAnimationObject(doc, animation, "animatedVisibility");
  auto* visible = doc->makeNode<pagx::TypedChannel<bool>>();
  visible->name = "visible";
  visible->keyframes.push_back({0, false, pagx::KeyframeInterpolationType::Hold, {}, {}});
  visible->keyframes.push_back({30, true, pagx::KeyframeInterpolationType::Hold, {}, {}});
  object->channels.push_back(visible);

  std::vector<std::string> warnings;
  auto html = ConvertToHTML(doc, pagx::HTMLExportOptions(), &warnings);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("<img"), std::string::npos) << html;
  EXPECT_EQ(html.find("<feTurbulence"), std::string::npos) << html;
  EXPECT_NE(html.find("@keyframes"), std::string::npos) << html;
  EXPECT_NE(html.find("visibility:hidden"), std::string::npos) << html;
  EXPECT_NE(html.find("visibility: visible"), std::string::npos) << html;
  ASSERT_EQ(warnings.size(), 1u);
  EXPECT_NE(warnings[0].find("was rasterized"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, UnsupportedTextureAnimationDoesNotDisableBake) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.layerId = "textured";
  fixtureOptions.textureId = "texture";
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;

  auto* animation = AddTestAnimation(doc, "texture-animation");
  auto* object = AddTestAnimationObject(doc, animation, "texture");
  AddTestFloatChannel(doc, object, "sizeX", 16);

  std::vector<std::string> warnings;
  auto html = ConvertToHTML(doc, pagx::HTMLExportOptions(), &warnings);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("<img"), std::string::npos) << html;
  EXPECT_EQ(html.find("<feTurbulence"), std::string::npos) << html;
  EXPECT_TRUE(pag::HasWarningContaining(warnings, "was rasterized"));
  EXPECT_FALSE(pag::HasWarningContaining(warnings, "cannot survive layer rasterization"));
}

CLI_TEST(PAGXHtmlTest, TextureBakeResourceNameDoesNotCollideWithExternalImage) {
  auto root = ProjectPath::Absolute("test/out/PAGXHtmlTest/texture-resource-collision");
  std::error_code ec;
  std::filesystem::remove_all(root, ec);
  ASSERT_FALSE(ec);
  ASSERT_TRUE(std::filesystem::create_directories(root, ec));
  ASSERT_FALSE(ec);
  auto source = root + "/texture_0.png";
  ASSERT_TRUE(
      std::filesystem::copy_file(ProjectPath::Absolute("resources/apitest/test_timestretch.png"),
                                 source, std::filesystem::copy_options::overwrite_existing, ec));
  ASSERT_FALSE(ec);

  auto doc = MakeImageSourceDocument(source, pagx::TileMode::Decal);
  auto* textureLayer = doc->makeNode<pagx::Layer>();
  textureLayer->width = 100;
  textureLayer->height = 100;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {60, 60};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.8f, 0.3f, 0.2f, 1.0f};
  fill->color = color;
  auto* texture = doc->makeNode<pagx::TextureFilter>();
  texture->sizeX = 8;
  texture->sizeY = 8;
  texture->radius = 4;
  textureLayer->contents = {rect, fill};
  textureLayer->filters = {texture};
  doc->layers.push_back(textureLayer);

  auto resourceDir = root + "/assets";
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html =
      pagx::HTMLExporter::ToHTML(*doc, resourceDir, pagx::HTMLOutputMode::Fragment, options);
  ASSERT_FALSE(html.empty());
  bool hasTextureAsset = std::filesystem::exists(resourceDir + "/texture_0.png");
  bool hasExternalAsset = std::filesystem::exists(resourceDir + "/texture_0_1.png");
  std::filesystem::remove_all(root, ec);
  EXPECT_TRUE(hasTextureAsset);
  EXPECT_TRUE(hasExternalAsset);
  EXPECT_NE(html.find("assets/texture_0.png"), std::string::npos) << html;
  EXPECT_NE(html.find("assets/texture_0_1.png"), std::string::npos) << html;
}

CLI_TEST(PAGXHtmlTest, NestedTextureFiltersBakeOnlyTheOutermostLayer) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* parent = doc->makeNode<pagx::Layer>("parent");
  parent->width = 160;
  parent->height = 160;
  auto* parentRect = doc->makeNode<pagx::Rectangle>();
  parentRect->position = {80, 80};
  parentRect->size = {120, 120};
  auto* parentFill = doc->makeNode<pagx::Fill>();
  auto* parentColor = doc->makeNode<pagx::SolidColor>();
  parentColor->color = {0.2f, 0.4f, 0.8f, 1.0f};
  parentFill->color = parentColor;
  auto* parentTexture = doc->makeNode<pagx::TextureFilter>();
  parentTexture->sizeX = 12;
  parentTexture->sizeY = 12;
  parentTexture->radius = 4;
  parent->contents = {parentRect, parentFill};
  parent->filters = {parentTexture};

  auto* child = doc->makeNode<pagx::Layer>("child");
  child->x = 20;
  child->y = 20;
  child->width = 80;
  child->height = 80;
  auto* childRect = doc->makeNode<pagx::Rectangle>();
  childRect->position = {40, 40};
  childRect->size = {60, 60};
  auto* childFill = doc->makeNode<pagx::Fill>();
  auto* childColor = doc->makeNode<pagx::SolidColor>();
  childColor->color = {1.0f, 0.4f, 0.2f, 1.0f};
  childFill->color = childColor;
  auto* childTexture = doc->makeNode<pagx::TextureFilter>();
  childTexture->sizeX = 8;
  childTexture->sizeY = 8;
  childTexture->radius = 3;
  child->contents = {childRect, childFill};
  child->filters = {childTexture};
  parent->children = {child};
  doc->layers = {parent};

  std::vector<std::string> warnings;
  auto html = ConvertToHTML(doc, pagx::HTMLExportOptions(), &warnings);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(CountOccurrences(html, "<img"), 1u) << html;
  EXPECT_EQ(CountOccurrences(html, "texture_"), 1u) << html;
  EXPECT_EQ(warnings.size(), 1u);
}

CLI_TEST(PAGXHtmlTest, TextureBackdropDependenciesUseApproximation) {
  struct TestCase {
    std::string xml;
    bool hasBackdropFilter;
  };
  const std::vector<TestCase> cases = {
      {R"XML(
        <pagx width="100" height="100">
          <Layer width="100" height="100">
            <Rectangle position="50,50" size="80,80"/>
            <Fill color="#3366CC"/>
            <BackgroundBlurStyle blurX="8" blurY="8"/>
            <TextureFilter sizeX="8" sizeY="8" radius="4"/>
          </Layer>
        </pagx>
      )XML",
       true},
      {R"XML(
        <pagx width="100" height="100">
          <Layer width="100" height="100">
            <Rectangle position="50,50" size="80,80"/>
            <Fill color="#3366CC"/>
            <TextureFilter sizeX="8" sizeY="8" radius="4"/>
            <Layer x="10" y="10" width="40" height="40">
              <Rectangle position="20,20" size="30,30"/>
              <Fill color="#CC6633"/>
              <BackgroundBlurStyle blurX="8" blurY="8"/>
            </Layer>
          </Layer>
        </pagx>
      )XML",
       true},
      {R"XML(
        <pagx width="100" height="100">
          <Layer width="100" height="100">
            <Rectangle position="50,50" size="80,80"/>
            <Fill color="#3366CC"/>
            <GlassStyle refraction="70" frost="8"/>
            <TextureFilter sizeX="8" sizeY="8" radius="4"/>
          </Layer>
        </pagx>
      )XML",
       false},
  };
  for (const auto& testCase : cases) {
    auto doc = pagx::PAGXImporter::FromXML(testCase.xml);
    ASSERT_NE(doc, nullptr);
    std::vector<std::string> warnings;
    auto html = ConvertToHTML(doc, pagx::HTMLExportOptions(), &warnings);
    ASSERT_FALSE(html.empty());
    EXPECT_EQ(html.find("<img"), std::string::npos) << html;
    EXPECT_EQ(html.find("backdrop-filter") != std::string::npos, testCase.hasBackdropFilter)
        << html;
    EXPECT_NE(html.find("<feTurbulence"), std::string::npos) << html;
    ASSERT_EQ(warnings.size(), 1u);
    EXPECT_NE(warnings[0].find("backdrop-sampling style"), std::string::npos);
    EXPECT_NE(warnings[0].find("feTurbulence approximation"), std::string::npos);
  }
}

CLI_TEST(PAGXHtmlTest, InvisibleTextureLayerIsNotRasterized) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.width = 100;
  fixtureOptions.height = 100;
  fixtureOptions.layerId = "hidden-texture";
  fixtureOptions.addRect = false;
  fixtureOptions.addFill = false;
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;
  auto* layer = fixture.layer;
  layer->visible = false;

  std::vector<std::string> warnings;
  auto html = ConvertToHTML(doc, pagx::HTMLExportOptions(), &warnings);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(html.find("texture_"), std::string::npos) << html;
  EXPECT_NE(html.find("id=\"hidden-texture\""), std::string::npos) << html;
  EXPECT_TRUE(warnings.empty());
}

CLI_TEST(PAGXHtmlTest, MaskReferenceTextureLayerIsNotRasterized) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* owner = doc->makeNode<pagx::Layer>("owner");
  auto* ownerRect = doc->makeNode<pagx::Rectangle>();
  ownerRect->position = {50, 50};
  ownerRect->size = {80, 80};
  auto* ownerFill = doc->makeNode<pagx::Fill>();
  auto* ownerColor = doc->makeNode<pagx::SolidColor>();
  ownerColor->color = {0.2f, 0.4f, 0.8f, 1.0f};
  ownerFill->color = ownerColor;
  owner->contents = {ownerRect, ownerFill};

  auto* mask = doc->makeNode<pagx::Layer>("mask");
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {50, 50};
  maskRect->size = {40, 40};
  auto* maskTexture = doc->makeNode<pagx::TextureFilter>();
  maskTexture->sizeX = 8;
  maskTexture->sizeY = 8;
  maskTexture->radius = 4;
  auto* maskFill = doc->makeNode<pagx::Fill>();
  auto* maskColor = doc->makeNode<pagx::SolidColor>();
  maskColor->color = {1, 1, 1, 1};
  maskFill->color = maskColor;
  mask->contents = {maskRect, maskFill};
  mask->filters = {maskTexture};
  owner->children = {mask};
  owner->mask = mask;
  owner->maskType = pagx::MaskType::Contour;
  doc->layers = {owner};

  auto root = ProjectPath::Absolute("test/out/PAGXHtmlTest/mask-texture-reference");
  auto resourceDir = root + "/assets";
  std::error_code ec;
  std::filesystem::remove_all(root, ec);
  ASSERT_FALSE(ec);
  pagx::HTMLExportOptions options;
  auto html =
      pagx::HTMLExporter::ToHTML(*doc, resourceDir, pagx::HTMLOutputMode::Fragment, options);
  ASSERT_FALSE(html.empty());
  bool hasTextureAsset = std::filesystem::exists(resourceDir + "/texture_0.png");
  std::filesystem::remove_all(root, ec);
  EXPECT_FALSE(hasTextureAsset);
  EXPECT_EQ(html.find("texture_0.png"), std::string::npos) << html;
}

CLI_TEST(PAGXHtmlTest, AlphaAndLuminanceMaskTextureFiltersAreRasterized) {
  for (const auto maskType : {pagx::MaskType::Alpha, pagx::MaskType::Luminance}) {
    SCOPED_TRACE(static_cast<int>(maskType));
    auto doc = pagx::PAGXDocument::Make(100, 100);
    auto* owner = doc->makeNode<pagx::Layer>("owner");
    auto* ownerRect = doc->makeNode<pagx::Rectangle>();
    ownerRect->position = {50, 50};
    ownerRect->size = {80, 80};
    auto* ownerFill = doc->makeNode<pagx::Fill>();
    auto* ownerColor = doc->makeNode<pagx::SolidColor>();
    ownerColor->color = {0.2f, 0.4f, 0.8f, 1.0f};
    ownerFill->color = ownerColor;
    owner->contents = {ownerRect, ownerFill};

    auto* mask = doc->makeNode<pagx::Layer>("mask");
    auto* maskRect = doc->makeNode<pagx::Rectangle>();
    maskRect->position = {50, 50};
    maskRect->size = {40, 40};
    auto* maskFill = doc->makeNode<pagx::Fill>();
    auto* maskColor = doc->makeNode<pagx::SolidColor>();
    maskColor->color = {1, 1, 1, 1};
    maskFill->color = maskColor;
    auto* texture = doc->makeNode<pagx::TextureFilter>();
    texture->sizeX = 8;
    texture->sizeY = 8;
    texture->radius = 4;
    mask->contents = {maskRect, maskFill};
    mask->filters = {texture};
    owner->children = {mask};
    owner->mask = mask;
    owner->maskType = maskType;
    doc->layers = {owner};

    std::vector<std::string> warnings;
    auto html = ConvertToHTML(doc, pagx::HTMLExportOptions(), &warnings);
    ASSERT_FALSE(html.empty());
    EXPECT_NE(html.find("data:image/png;base64,"), std::string::npos) << html;
    EXPECT_NE(html.find("%3Cimage"), std::string::npos) << html;
    auto opaquePixels = CountOpaquePixelsInFirstInlinePNG(html);
    ASSERT_GT(opaquePixels, 0) << html;
    ASSERT_EQ(warnings.size(), 1u);
    EXPECT_NE(warnings[0].find("mask"), std::string::npos);
    EXPECT_NE(warnings[0].find("was rasterized"), std::string::npos);
    EXPECT_EQ(html, ConvertToHTML(doc, pagx::HTMLExportOptions()));
  }
}

CLI_TEST(PAGXHtmlTest, AnimatedMaskTextureFilterEmitsFallbackWarning) {
  const char* xml = R"PAGX(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Layer id="softMask">
        <Path id="softPath" data="M 40 20 L 300 20 L 300 180 L 40 180 Z"/>
        <Fill color="#FFFFFFFF"/>
        <TextureFilter sizeX="8" sizeY="8" radius="4"/>
      </Layer>
      <Layer mask="@softMask" maskType="alpha">
        <Rectangle position="160,100" size="240,160"/>
        <Fill color="#2563EB"/>
      </Layer>
    </Layer>
    <Animations>
      <Animation id="softSlide" duration="60" frameRate="60" loop="loop">
        <Object target="softPath">
          <Channel name="point1.x" type="float">
            <Key time="0" value="260" interpolation="linear"/>
            <Key time="60" value="40"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)PAGX";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  std::vector<std::string> warnings;
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = ConvertToHTML(doc, options, &warnings);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("<mask "), std::string::npos) << html;
  EXPECT_EQ(html.find("data:image/png;base64,"), std::string::npos) << html;
  EXPECT_TRUE(pag::HasWarningContaining(warnings, "TextureFilter on mask layer 'softMask'"));
  EXPECT_TRUE(pag::HasWarningContaining(warnings, "the mask filter was omitted"));
}

CLI_TEST(PAGXHtmlTest, TextureBakeRepeaterNegativeBoundsIsNotShiftedTwice) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* layer = doc->makeNode<pagx::Layer>("texture-repeater");
  layer->x = 100;
  layer->y = 100;
  layer->width = 40;
  layer->height = 40;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {20, 20};
  rect->size = {40, 40};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.2f, 0.4f, 0.8f, 1.0f};
  fill->color = color;
  auto* repeater = doc->makeNode<pagx::Repeater>();
  repeater->copies = 2;
  repeater->position = {-30, 0};
  auto* texture = doc->makeNode<pagx::TextureFilter>();
  texture->sizeX = 8;
  texture->sizeY = 8;
  texture->radius = 4;
  layer->contents = {rect, fill, repeater};
  layer->filters = {texture};
  doc->layers = {layer};
  doc->applyLayout();

  auto buildResult = pagx::LayerBuilder::BuildWithMap(doc.get());
  auto runtimeLayer = buildResult.getLayer(layer);
  ASSERT_NE(runtimeLayer, nullptr);
  runtimeLayer->setMatrix3D(tgfx::Matrix3D::I());
  runtimeLayer->setAlpha(1.0f);
  runtimeLayer->setBlendMode(tgfx::BlendMode::SrcOver);
  auto bounds = pagx::ComputeRasterizedLayerBoundsInSpace(runtimeLayer, runtimeLayer.get());
  ASSERT_FALSE(bounds.isEmpty());
  bounds.roundOut();

  auto html = ConvertToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto layerTag = FindTagContaining(html, "id=\"texture-repeater\"");
  auto imageTag = FindTagContaining(html, "texture_");
  ASSERT_FALSE(layerTag.empty()) << html;
  ASSERT_FALSE(imageTag.empty()) << html;
  auto layerLeft = FindCssPixelValue(layerTag, "left");
  auto imageLeft = FindCssPixelValue(imageTag, "left");
  ASSERT_TRUE(std::isfinite(layerLeft)) << layerTag;
  ASSERT_TRUE(std::isfinite(imageLeft)) << imageTag;
  EXPECT_FLOAT_EQ(layerLeft + imageLeft, layer->x + bounds.left);
}

CLI_TEST(PAGXHtmlTest, TextureBakeUsesScrollRectViewportOrigin) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.layerId = "texture-scroll";
  fixtureOptions.rectX = 50;
  fixtureOptions.rectY = 50;
  fixtureOptions.rectWidth = 80;
  fixtureOptions.rectHeight = 80;
  auto fixture = pag::MakeTextureTestDocument(fixtureOptions);
  auto doc = fixture.document;
  fixture.layer->hasScrollRect = true;
  fixture.layer->scrollRect = {10, 20, 40, 40};

  auto html = ConvertToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto imageTag = FindTagContaining(html, "texture_");
  ASSERT_FALSE(imageTag.empty()) << html;
  EXPECT_FLOAT_EQ(FindCssPixelValue(imageTag, "left"), 0.0f) << imageTag;
  EXPECT_FLOAT_EQ(FindCssPixelValue(imageTag, "top"), 0.0f) << imageTag;
  EXPECT_FLOAT_EQ(FindCssPixelValue(imageTag, "width"), 40.0f) << imageTag;
  EXPECT_FLOAT_EQ(FindCssPixelValue(imageTag, "height"), 40.0f) << imageTag;
}

CLI_TEST(PAGXHtmlTest, TextureFallbackRegionTracksRepeaterAndScrollRect) {
  {
    auto doc = pagx::PAGXDocument::Make(200, 200);
    auto* layer = doc->makeNode<pagx::Layer>("texture-repeater-filter");
    layer->x = 100;
    layer->y = 100;
    layer->width = 40;
    layer->height = 40;
    auto* rect = doc->makeNode<pagx::Rectangle>();
    rect->position = {20, 20};
    rect->size = {40, 40};
    auto* fill = doc->makeNode<pagx::Fill>();
    auto* color = doc->makeNode<pagx::SolidColor>();
    color->color = {0.2f, 0.4f, 0.8f, 1.0f};
    fill->color = color;
    auto* repeater = doc->makeNode<pagx::Repeater>();
    repeater->copies = 2;
    repeater->position = {-30, 0};
    auto* texture = doc->makeNode<pagx::TextureFilter>();
    texture->sizeX = 8;
    texture->sizeY = 8;
    texture->radius = 4;
    layer->contents = {rect, fill, repeater};
    layer->filters = {texture};
    doc->layers = {layer};
    doc->applyLayout();

    auto build = pagx::LayerBuilder::BuildWithMap(doc.get());
    auto runtimeLayer = build.getLayer(layer);
    ASSERT_NE(runtimeLayer, nullptr);
    auto runtimeBounds = runtimeLayer->getBounds(runtimeLayer.get());

    pagx::HTMLExportOptions options;
    options.bakeUnsupported = false;
    auto html = ConvertToHTML(doc, options);
    auto filterTag = FindEnclosingFilterTag(html, "feTurbulence");
    ASSERT_FALSE(filterTag.empty()) << html;
    EXPECT_NEAR(FindFloatAttribute(filterTag, "x"), runtimeBounds.left + 30.0f, 0.01f) << filterTag;
    EXPECT_NEAR(FindFloatAttribute(filterTag, "y"), runtimeBounds.top, 0.01f) << filterTag;
    EXPECT_NEAR(FindFloatAttribute(filterTag, "width"), runtimeBounds.width(), 0.01f) << filterTag;
    EXPECT_NEAR(FindFloatAttribute(filterTag, "height"), runtimeBounds.height(), 0.01f)
        << filterTag;
  }

  {
    auto doc = pagx::PAGXDocument::Make(200, 200);
    auto* layer = doc->makeNode<pagx::Layer>("texture-scroll-filter");
    layer->width = 80;
    layer->height = 80;
    layer->hasScrollRect = true;
    layer->scrollRect = {10, 20, 40, 40};
    auto* rect = doc->makeNode<pagx::Rectangle>();
    rect->position = {30, 40};
    rect->size = {60, 60};
    auto* fill = doc->makeNode<pagx::Fill>();
    auto* color = doc->makeNode<pagx::SolidColor>();
    color->color = {0.2f, 0.4f, 0.8f, 1.0f};
    fill->color = color;
    auto* texture = doc->makeNode<pagx::TextureFilter>();
    texture->sizeX = 8;
    texture->sizeY = 8;
    texture->radius = 4;
    layer->contents = {rect, fill};
    layer->filters = {texture};
    doc->layers = {layer};
    doc->applyLayout();

    auto build = pagx::LayerBuilder::BuildWithMap(doc.get());
    auto runtimeLayer = build.getLayer(layer);
    ASSERT_NE(runtimeLayer, nullptr);
    auto runtimeBounds = runtimeLayer->getBounds(runtimeLayer.get());

    pagx::HTMLExportOptions options;
    options.bakeUnsupported = false;
    auto html = ConvertToHTML(doc, options);
    auto filterTag = FindEnclosingFilterTag(html, "feTurbulence");
    ASSERT_FALSE(filterTag.empty()) << html;
    EXPECT_NEAR(FindFloatAttribute(filterTag, "x"), runtimeBounds.left - 10.0f, 0.01f) << filterTag;
    EXPECT_NEAR(FindFloatAttribute(filterTag, "y"), runtimeBounds.top - 20.0f, 0.01f) << filterTag;
  }
}

CLI_TEST(PAGXHtmlTest, SharedMaskBlocksTextureBake) {
  auto doc = pagx::PAGXDocument::Make(240, 120);
  auto* mask = doc->makeNode<pagx::Layer>("shared-mask");
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {50, 50};
  maskRect->size = {80, 80};
  auto* maskFill = doc->makeNode<pagx::Fill>();
  auto* maskColor = doc->makeNode<pagx::SolidColor>();
  maskColor->color = {1, 1, 1, 1};
  maskFill->color = maskColor;
  mask->contents = {maskRect, maskFill};

  auto makeOwner = [&](const char* id, float x, bool withTexture) {
    auto* owner = doc->makeNode<pagx::Layer>(id);
    owner->x = x;
    owner->y = 20;
    owner->width = 100;
    owner->height = 100;
    auto* rect = doc->makeNode<pagx::Rectangle>();
    rect->position = {50, 50};
    rect->size = {80, 80};
    auto* fill = doc->makeNode<pagx::Fill>();
    auto* color = doc->makeNode<pagx::SolidColor>();
    color->color = {0.2f, 0.4f, 0.8f, 1.0f};
    fill->color = color;
    owner->contents = {rect, fill};
    owner->mask = mask;
    owner->maskType = pagx::MaskType::Alpha;
    if (withTexture) {
      auto* texture = doc->makeNode<pagx::TextureFilter>();
      texture->sizeX = 8;
      texture->sizeY = 8;
      texture->radius = 4;
      owner->filters = {texture};
    }
    return owner;
  };
  auto* first = makeOwner("first", 20, true);
  auto* second = makeOwner("second", 120, false);
  first->children = {mask};
  doc->layers = {first, second};

  std::vector<std::string> warnings;
  auto html = pagx::HTMLExporter::ToHTML(
      *doc, ProjectPath::Absolute("test/out/PAGXHtmlTest/tmp-assets"),
      pagx::HTMLOutputMode::Fragment, pagx::HTMLExportOptions(), true, nullptr, &warnings);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(html.find("<img"), std::string::npos) << html;
  EXPECT_NE(html.find("<feTurbulence"), std::string::npos) << html;
  EXPECT_TRUE(pag::HasWarningContaining(warnings, "shares a mask layer")) << warnings.size();
}

CLI_TEST(PAGXHtmlTest, MaskTextureBakeIgnoresMaskScrollRect) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* owner = doc->makeNode<pagx::Layer>("owner");
  owner->width = 100;
  owner->height = 100;
  auto* ownerRect = doc->makeNode<pagx::Rectangle>();
  ownerRect->position = {50, 50};
  ownerRect->size = {80, 80};
  auto* ownerFill = doc->makeNode<pagx::Fill>();
  auto* ownerColor = doc->makeNode<pagx::SolidColor>();
  ownerColor->color = {0.2f, 0.4f, 0.8f, 1.0f};
  ownerFill->color = ownerColor;
  owner->contents = {ownerRect, ownerFill};

  auto* mask = doc->makeNode<pagx::Layer>("mask");
  auto* maskRect = doc->makeNode<pagx::Rectangle>();
  maskRect->position = {50, 50};
  maskRect->size = {80, 80};
  auto* maskFill = doc->makeNode<pagx::Fill>();
  auto* maskColor = doc->makeNode<pagx::SolidColor>();
  maskColor->color = {1, 1, 1, 1};
  maskFill->color = maskColor;
  auto* texture = doc->makeNode<pagx::TextureFilter>();
  texture->sizeX = 8;
  texture->sizeY = 8;
  texture->radius = 4;
  mask->contents = {maskRect, maskFill};
  mask->filters = {texture};
  mask->hasScrollRect = true;
  mask->scrollRect = {10, 10, 20, 20};
  owner->children = {mask};
  owner->mask = mask;
  owner->maskType = pagx::MaskType::Alpha;
  doc->layers = {owner};

  auto html = ConvertToHTML(doc);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("%3Cimage"), std::string::npos) << html;
  auto opaquePixels = CountOpaquePixelsInFirstInlinePNG(html);
  EXPECT_GT(opaquePixels, 2000) << html;
}

CLI_TEST(PAGXHtmlTest, BakedTextureImageCarriesAncestorFade) {
  auto doc = pagx::PAGXDocument::Make(200, 200);
  auto* parent = doc->makeNode<pagx::Layer>("fadeParent");
  parent->width = 200;
  parent->height = 200;
  parent->groupOpacity = false;

  auto* child = doc->makeNode<pagx::Layer>("texturedChild");
  child->x = 20;
  child->y = 20;
  child->width = 100;
  child->height = 100;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.2f, 0.4f, 0.8f, 1.0f};
  fill->color = color;
  auto* texture = doc->makeNode<pagx::TextureFilter>();
  texture->sizeX = 8;
  texture->sizeY = 8;
  texture->radius = 4;
  child->contents = {rect, fill};
  child->filters = {texture};
  parent->children = {child};
  doc->layers = {parent};

  auto* animation = AddTestAnimation(doc, "fadeAnimation");
  auto* object = AddTestAnimationObject(doc, animation, "fadeParent");
  AddTestFloatChannel(doc, object, "alpha", 0.0f);

  auto html = ConvertToHTML(doc);
  ASSERT_FALSE(html.empty());
  auto imageTag = FindTagContaining(html, "<img");
  ASSERT_FALSE(imageTag.empty()) << html;
  EXPECT_NE(imageTag.find("opacity:calc(var(--pagx-fade"), std::string::npos) << imageTag;
}

CLI_TEST(PAGXHtmlTest, TextureFilterZeroSizeIsIdentity) {
  auto doc = pagx::PAGXDocument::Make(100, 100);
  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 100;
  layer->height = 100;
  auto* rect = doc->makeNode<pagx::Rectangle>();
  rect->position = {50, 50};
  rect->size = {80, 80};
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* color = doc->makeNode<pagx::SolidColor>();
  color->color = {0.2f, 0.4f, 0.8f, 1.0f};
  fill->color = color;
  auto* texture = doc->makeNode<pagx::TextureFilter>();
  texture->sizeX = 0.0f;
  texture->sizeY = 25.0f;
  texture->radius = 20.0f;
  texture->clipToShape = true;
  layer->contents = {rect, fill};
  layer->filters = {texture};
  doc->layers = {layer};

  std::vector<std::string> defaultWarnings;
  auto defaultHtml = ConvertToHTML(doc, pagx::HTMLExportOptions(), &defaultWarnings);
  ASSERT_FALSE(defaultHtml.empty());
  EXPECT_EQ(defaultHtml.find("<img"), std::string::npos) << defaultHtml;
  EXPECT_NE(defaultHtml.find("<feTurbulence"), std::string::npos) << defaultHtml;
  EXPECT_TRUE(defaultWarnings.empty());

  pagx::HTMLExportOptions options;
  options.bakeUnsupported = false;
  auto html = ConvertToHTML(doc, options);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(html.find("nan"), std::string::npos);
  EXPECT_EQ(html.find("inf"), std::string::npos);
  EXPECT_NE(html.find("baseFrequency=\"0 " + pagx::FloatToString(1.0f / 25.0f) + "\""),
            std::string::npos);
  EXPECT_NE(html.find("data-pagx-size-x=\"0\""), std::string::npos);
  EXPECT_NE(html.find("data-pagx-radius=\"20\""), std::string::npos);
  EXPECT_NE(html.find("scale=\"0\""), std::string::npos);
  EXPECT_EQ(html.find("filterUnits=\"userSpaceOnUse\""), std::string::npos) << html;
  EXPECT_NE(html.find("x=\"-50%\""), std::string::npos) << html;

  auto wrapped = "<html><body style=\"width:100px;height:100px\">" + html + "</body></html>";
  auto reimported = pagx::HTMLImporter::ParseString(wrapped);
  ASSERT_NE(reimported, nullptr);
  const auto* imported = pag::FindTextureFilter(*reimported);
  ASSERT_NE(imported, nullptr);
  EXPECT_FLOAT_EQ(imported->sizeX, 0.0f);
  EXPECT_FLOAT_EQ(imported->sizeY, 25.0f);
  EXPECT_FLOAT_EQ(imported->radius, 20.0f);
}

// =============================================================================
// Edge cases and resources
// =============================================================================

CLI_TEST(PAGXHtmlTest, EdgeDefaults) {
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/edge_defaults.pagx"));
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("data-pagx-version"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, ResourceComposition) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/resource_composition.pagx"));
  ASSERT_FALSE(html.empty());
}

CLI_TEST(PAGXHtmlTest, ResourceForwardRef) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/resource_forward_ref.pagx"));
  ASSERT_FALSE(html.empty());
  // Forward reference resolved: should contain the referenced color
  EXPECT_NE(html.find("#8B5CF6"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, StrokeDashAdaptive) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/stroke_dash_adaptive.pagx"));
  ASSERT_FALSE(html.empty());
}

CLI_TEST(PAGXHtmlTest, LayerPassThrough) {
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/layer_pass_through.pagx"));
  ASSERT_FALSE(html.empty());
}

// =============================================================================
// Export options
// =============================================================================

CLI_TEST(PAGXHtmlTest, FilterDedup_ShowcaseInfographic) {
  // showcase_infographic.pagx has 3 layers with identical DropShadowStyle parameters.
  // The signature-keyed filter cache should emit one <filter> and reuse it.
  auto html =
      LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/showcase_infographic.pagx"));
  ASSERT_FALSE(html.empty());
  size_t count = 0;
  for (size_t pos = 0; (pos = html.find("<filter ", pos)) != std::string::npos; pos++) {
    count++;
  }
  EXPECT_EQ(count, static_cast<size_t>(1))
      << "Expected exactly 1 <filter> node after dedup, got " << count;
}

CLI_TEST(PAGXHtmlTest, ExportOptionsUseDeclaredStructSize) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.width = 100;
  fixtureOptions.height = 100;
  fixtureOptions.rectX = 50;
  fixtureOptions.rectY = 50;
  fixtureOptions.sizeX = 8;
  fixtureOptions.sizeY = 8;
  auto doc = pag::MakeTextureTestDocument(fixtureOptions).document;

  pagx::HTMLExportOptions options;
  EXPECT_EQ(options.structSize, sizeof(options));
  EXPECT_EQ(options.version, pagx::HTMLExportOptions::CURRENT_VERSION);
  options.bakeUnsupported = false;

  options.structSize = offsetof(pagx::HTMLExportOptions, bakeUnsupported);
  auto partial = ConvertToHTML(doc, options);
  ASSERT_FALSE(partial.empty());
  EXPECT_NE(partial.find("<img"), std::string::npos) << partial;

  options.structSize = 0;
  auto legacy = ConvertToHTML(doc, options);
  ASSERT_FALSE(legacy.empty());
  EXPECT_NE(legacy.find("<img"), std::string::npos) << legacy;

  options.structSize = sizeof(options);
  auto complete = ConvertToHTML(doc, options);
  ASSERT_FALSE(complete.empty());
  EXPECT_EQ(complete.find("<img"), std::string::npos) << complete;
  EXPECT_NE(complete.find("<feTurbulence"), std::string::npos) << complete;
}

CLI_TEST(PAGXHtmlTest, ExportToFile) {
  auto doc = pagx::PAGXImporter::FromFile(
      ProjectPath::Absolute("resources/pagx_to_html/root_document.pagx"));
  ASSERT_TRUE(doc != nullptr);

  auto outPath = ProjectPath::Absolute("test/out/PAGXHtmlTest/export_to_file.html");
  auto dirPath = std::filesystem::path(outPath).parent_path();
  if (!std::filesystem::exists(dirPath)) {
    std::filesystem::create_directories(dirPath);
  }
  auto result = pagx::HTMLExporter::ToFile(*doc, outPath);
  EXPECT_TRUE(result);
  EXPECT_TRUE(std::filesystem::exists(outPath));

  std::ifstream file(outPath);
  std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  EXPECT_NE(content.find("data-pagx-version"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, ExportWarningsForwardedThroughAllEntryPoints) {
  pag::TextureTestDocumentOptions fixtureOptions;
  fixtureOptions.width = 100;
  fixtureOptions.height = 100;
  fixtureOptions.rectX = 50;
  fixtureOptions.rectY = 50;
  fixtureOptions.textureId = "texture-warning";
  fixtureOptions.sizeX = 8;
  fixtureOptions.sizeY = 8;
  auto doc = pag::MakeTextureTestDocument(fixtureOptions).document;
  auto* animation = AddTestAnimation(doc, "texture-animation");
  auto* object = AddTestAnimationObject(doc, animation, "texture-warning");
  AddTestFloatChannel(doc, object, "sizeX", 16);

  pagx::HTMLExportOptions options;
  options.bakeUnsupported = false;
  auto root = ProjectPath::Absolute("test/out/PAGXHtmlTest/warning-entry-points");
  std::error_code ec;
  std::filesystem::remove_all(root, ec);
  ASSERT_FALSE(ec);

  std::vector<std::string> htmlWarnings;
  auto html = pagx::HTMLExporter::ToHTML(*doc, root + "/assets", pagx::HTMLOutputMode::Fragment,
                                         options, false, nullptr, &htmlWarnings);
  ASSERT_FALSE(html.empty());
  ASSERT_EQ(htmlWarnings.size(), 1u);
  EXPECT_NE(htmlWarnings[0].find("TextureFilter"), std::string::npos);

  std::vector<std::string> dataWarnings;
  auto data = pagx::HTMLExporter::ToData(*doc, options, false, nullptr, &dataWarnings);
  ASSERT_NE(data, nullptr);
  ASSERT_EQ(dataWarnings.size(), 1u);
  EXPECT_NE(dataWarnings[0].find("TextureFilter"), std::string::npos);

  std::vector<std::string> fileWarnings;
  ASSERT_TRUE(pagx::HTMLExporter::ToFile(*doc, root + "/export.html", options, false, nullptr,
                                         &fileWarnings));
  ASSERT_EQ(fileWarnings.size(), 1u);
  EXPECT_NE(fileWarnings[0].find("TextureFilter"), std::string::npos);

  std::vector<std::string> animatedHtmlWarnings;
  auto animatedHtml =
      pagx::HTMLExporter::ToHTML(*doc, root + "/animated-assets", pagx::HTMLOutputMode::Fragment,
                                 options, true, nullptr, &animatedHtmlWarnings);
  ASSERT_FALSE(animatedHtml.empty());
  ASSERT_EQ(animatedHtmlWarnings.size(), 2u);
  EXPECT_TRUE(pag::HasWarningContaining(animatedHtmlWarnings, "TextureFilter"));
  EXPECT_TRUE(
      pag::HasWarningContaining(animatedHtmlWarnings, "cannot drive target 'texture-warning'"));

  std::vector<std::string> animatedDataWarnings;
  auto animatedData =
      pagx::HTMLExporter::ToData(*doc, options, true, nullptr, &animatedDataWarnings);
  ASSERT_NE(animatedData, nullptr);
  ASSERT_EQ(animatedDataWarnings.size(), 2u);
  EXPECT_TRUE(pag::HasWarningContaining(animatedDataWarnings, "TextureFilter"));
  EXPECT_TRUE(
      pag::HasWarningContaining(animatedDataWarnings, "cannot drive target 'texture-warning'"));

  std::vector<std::string> animatedFileWarnings;
  ASSERT_TRUE(pagx::HTMLExporter::ToFile(*doc, root + "/export-animated.html", options, true,
                                         nullptr, &animatedFileWarnings));
  ASSERT_EQ(animatedFileWarnings.size(), 2u);
  EXPECT_TRUE(pag::HasWarningContaining(animatedFileWarnings, "TextureFilter"));
  EXPECT_TRUE(
      pag::HasWarningContaining(animatedFileWarnings, "cannot drive target 'texture-warning'"));
}

// =============================================================================
// Screenshot comparison: HTML rendering vs PAGX native rendering
// =============================================================================

static bool NodeAvailable() {
  return std::system("node --version > /dev/null 2>&1") == 0;
}

// Emits a tasks.json describing every {html, png, width, height} capture and invokes
// `screenshot.js --batch` so all screenshots share a single Chromium process. macOS
// Chromium becomes unstable across repeated cold-starts (see
// `feedback_puppeteer_screenshot_hang.md`), which fails this test after just a few
// per-sample Puppeteer launches. Reusing one browser sidesteps that entirely.
static bool BatchCaptureHtmlScreenshots(
    const std::vector<std::tuple<std::string, std::string, int, int>>& tasks, int seekMs = -1) {
  if (tasks.empty()) {
    return true;
  }
  auto scriptPath = ProjectPath::Absolute("test/screenshot.js");
  auto outDir = ProjectPath::Absolute("test/out/PAGXHtmlTest");
  auto tasksPath = outDir + "/screenshot_tasks.json";
  {
    std::ofstream tasksFile(tasksPath, std::ios::binary);
    if (!tasksFile.is_open()) {
      return false;
    }
    tasksFile << "[";
    for (size_t i = 0; i < tasks.size(); i++) {
      if (i > 0) {
        tasksFile << ",";
      }
      const auto& [html, png, w, h] = tasks[i];
      tasksFile << "{\"html\":\"" << html << "\",\"png\":\"" << png << "\",\"width\":" << w
                << ",\"height\":" << h << ",\"scale\":1";
      if (seekMs >= 0) {
        tasksFile << ",\"seekMs\":" << seekMs;
      }
      tasksFile << "}";
    }
    tasksFile << "]";
  }
  auto cmd = "node " + scriptPath + " --batch " + tasksPath + " 2>&1";
  int rc = std::system(cmd.c_str());
  std::error_code ec;
  std::filesystem::remove(tasksPath, ec);
  return rc == 0;
}

CLI_TEST(PAGXHtmlTest, HtmlScreenshotCompare) {
  if (!NodeAvailable()) {
    GTEST_SKIP() << "Node.js not available, skipping HTML screenshot comparison";
  }

  auto files = GetHtmlTestFiles();
  ASSERT_FALSE(files.empty()) << "No .pagx files found in resources/pagx_to_html/";

  auto outDir = ProjectPath::Absolute("test/out/PAGXHtmlTest");
  std::filesystem::create_directories(outDir);

  // Phase 1: export every sample's HTML and collect the screenshot task list.
  struct Entry {
    std::string baseName;
    std::string pngPath;
  };
  std::vector<Entry> entries;
  std::vector<std::tuple<std::string, std::string, int, int>> screenshotTasks;
  entries.reserve(files.size());
  screenshotTasks.reserve(files.size());
  for (const auto& filePath : files) {
    auto result = ExportSampleHtmlToFile(filePath, outDir);
    if (!result.success) {
      ADD_FAILURE() << "Failed to export HTML for " << filePath;
      continue;
    }
    if (result.width <= 0 || result.height <= 0) {
      continue;
    }
    auto baseName = std::filesystem::path(filePath).stem().string();
    auto pngPath = outDir + "/" + baseName + ".png";
    screenshotTasks.emplace_back(result.htmlPath, pngPath, result.width, result.height);
    entries.push_back({baseName, pngPath});
  }

  // Phase 2: take all screenshots in a single Chromium session.
  ASSERT_TRUE(BatchCaptureHtmlScreenshots(screenshotTasks)) << "Batch screenshot capture failed";

  // Phase 3: baseline-compare each produced PNG.
  for (const auto& entry : entries) {
    auto codec = tgfx::ImageCodec::MakeFrom(entry.pngPath);
    if (!codec) {
      ADD_FAILURE() << "Failed to load screenshot PNG: " << entry.baseName;
      continue;
    }

    tgfx::Bitmap bitmap(codec->width(), codec->height(), false, false);
    tgfx::Pixmap pixmap(bitmap);
    if (!codec->readPixels(pixmap.info(), pixmap.writablePixels())) {
      ADD_FAILURE() << "Failed to decode screenshot: " << entry.baseName;
      continue;
    }

    EXPECT_TRUE(Baseline::Compare(pixmap, "PAGXTest/html/" + entry.baseName)) << entry.baseName;
  }
}

//==============================================================================
// PAGX text round-trip (data-pagx-* metadata) tests
//==============================================================================

namespace {

// Minimal embedded vector font (two glyphs) shared by the round-trip fixtures. HTMLExporter's
// WOFF2 pre-pass picks it up, which routes Text nodes referencing it through the PUA emission
// paths that carry the data-pagx-* metadata.
const char* RoundTripFontResources() {
  return "<Resources><Font id=\"rtFont\" unitsPerEm=\"1000\">"
         "<Glyph advance=\"500\" path=\"M0 0L500 0L500 700L0 700Z\"/>"
         "<Glyph advance=\"500\" path=\"M0 0L500 0L250 700Z\"/>"
         "</Font></Resources>";
}

void CollectTextsFromElement(pagx::Element* element, std::vector<pagx::Text*>* out) {
  if (element == nullptr) {
    return;
  }
  auto type = element->nodeType();
  if (type == pagx::NodeType::Text) {
    out->push_back(static_cast<pagx::Text*>(element));
  } else if (type == pagx::NodeType::Group) {
    for (auto* child : static_cast<pagx::Group*>(element)->elements) {
      CollectTextsFromElement(child, out);
    }
  } else if (type == pagx::NodeType::TextBox) {
    for (auto* child : static_cast<pagx::TextBox*>(element)->elements) {
      CollectTextsFromElement(child, out);
    }
  }
}

void CollectTextsFromLayer(pagx::Layer* layer, std::vector<pagx::Text*>* out) {
  if (layer == nullptr) {
    return;
  }
  for (auto* element : layer->contents) {
    CollectTextsFromElement(element, out);
  }
  for (auto* child : layer->children) {
    CollectTextsFromLayer(child, out);
  }
}

std::vector<pagx::Text*> CollectAllTexts(const std::shared_ptr<pagx::PAGXDocument>& doc) {
  std::vector<pagx::Text*> texts;
  if (doc == nullptr) {
    return texts;
  }
  for (auto* layer : doc->layers) {
    CollectTextsFromLayer(layer, &texts);
  }
  return texts;
}

// Returns the layer that owns `text`, whose left/top carry the position the round trip restored.
pagx::Layer* FindTextHostLayer(const std::shared_ptr<pagx::PAGXDocument>& doc, pagx::Text* text) {
  if (doc == nullptr || text == nullptr) {
    return nullptr;
  }
  std::vector<pagx::Layer*> stack = {};
  for (auto* layer : doc->layers) {
    stack.push_back(layer);
  }
  while (!stack.empty()) {
    auto* layer = stack.back();
    stack.pop_back();
    for (auto* element : layer->contents) {
      if (element == text) {
        return layer;
      }
    }
    for (auto* child : layer->children) {
      stack.push_back(child);
    }
  }
  return nullptr;
}

// Exports the XML fixture to an HTML fragment and re-imports it as a full document.
// htmlOut (optional) receives the exported fragment for further manipulation.
std::shared_ptr<pagx::PAGXDocument> RoundTripXmlToPAGX(
    const std::string& xml, std::string* htmlOut = nullptr,
    const pagx::HTMLImporter::Options& options = {}) {
  pagx::HTMLExportOptions exportOptions;
  exportOptions.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, exportOptions);
  if (htmlOut != nullptr) {
    *htmlOut = html;
  }
  if (html.empty()) {
    return nullptr;
  }
  auto wrapped = "<html><body style=\"width:200px;height:200px\">" + html + "</body></html>";
  return pagx::HTMLImporter::ParseString(wrapped, options);
}

// Removes every data-pagx-* attribute (name + ="value") from the HTML, simulating an editor
// that strips the round-trip metadata. Attribute values never contain a raw '"' (EscapeAttr
// escapes it), so the open/close quote pair around each value is unambiguous.
std::string StripPagxDataAttributes(const std::string& html) {
  std::string out;
  size_t pos = 0;
  const std::string marker = " data-pagx-";
  while (true) {
    auto found = html.find(marker, pos);
    if (found == std::string::npos) {
      out += html.substr(pos);
      break;
    }
    out += html.substr(pos, found - pos);
    auto quoteOpen = html.find('"', found + marker.size());
    if (quoteOpen == std::string::npos) {
      // Malformed tail: keep the rest verbatim and stop.
      out += html.substr(found);
      break;
    }
    auto quoteClose = html.find('"', quoteOpen + 1);
    if (quoteClose == std::string::npos) {
      out += html.substr(found);
      break;
    }
    pos = quoteClose + 1;
  }
  return out;
}

}  // namespace

CLI_TEST(PAGXHtmlTest, Woff2RoundTripPreservesText) {
  std::string xml =
      "<pagx width=\"200\" height=\"100\">" + std::string(RoundTripFontResources()) +
      "<Layer width=\"200\" height=\"100\">"
      "<Text text=\"Line1&#10;Line2\" fontFamily=\"CustomFont\" fontStyle=\"Bold\" fontSize=\"16\" "
      "letterSpacing=\"2.5\" fauxBold=\"true\" fauxItalic=\"true\" position=\"20,30\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2,1,2,1\"/>"
      "</Text>"
      "<Fill color=\"#3B82F6\"/>"
      "</Layer></pagx>";
  auto doc = RoundTripXmlToPAGX(xml);
  ASSERT_NE(doc, nullptr);
  auto texts = CollectAllTexts(doc);
  ASSERT_EQ(texts.size(), 1u);
  auto* text = texts[0];
  EXPECT_EQ(text->text, "Line1\nLine2");
  EXPECT_EQ(text->fontFamily, "CustomFont");
  EXPECT_EQ(text->fontStyle, "Bold");
  EXPECT_FLOAT_EQ(text->letterSpacing, 2.5f);
  EXPECT_TRUE(text->fauxBold);
  EXPECT_TRUE(text->fauxItalic);
}

CLI_TEST(PAGXHtmlTest, Woff2RoundTripPerGlyphPositioning) {
  // Known-value assertions (hand-computed, not derived from the generated HTML):
  // an unconstrained Text has renderPosition() == position, so the exported container div
  // lands at (20, 30) and the first glyph span (run.x + positions[0] = 10, run.y - fontSize
  // = 24 - 16 = 8) at (10, 8) relative to it. The restored Layer must therefore sit at
  // left = 20 + 10 = 30, top = 30 + 8 = 38.
  std::string xml =
      "<pagx width=\"200\" height=\"100\">" + std::string(RoundTripFontResources()) +
      "<Layer width=\"200\" height=\"100\">"
      "<Text text=\"AB\" fontFamily=\"CustomFont\" fontSize=\"16\" position=\"20,30\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2\" x=\"10\" y=\"24\" "
      "positions=\"0,0;16,0\"/>"
      "</Text>"
      "<Fill color=\"#3B82F6\"/>"
      "</Layer></pagx>";

  // Anchor the assumption independently on the source document (layout must run before
  // renderPosition() is meaningful).
  auto sourceDoc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(sourceDoc, nullptr);
  sourceDoc->applyLayout();
  auto sourceTexts = CollectAllTexts(sourceDoc);
  ASSERT_EQ(sourceTexts.size(), 1u);
  auto renderPos = sourceTexts[0]->renderPosition();
  EXPECT_FLOAT_EQ(renderPos.x, 20.0f);
  EXPECT_FLOAT_EQ(renderPos.y, 30.0f);

  auto doc = RoundTripXmlToPAGX(xml);
  ASSERT_NE(doc, nullptr);
  auto texts = CollectAllTexts(doc);
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text, "AB");
  EXPECT_EQ(texts[0]->fontFamily, "CustomFont");

  // Locate the layer that hosts the restored Text and check its absolute position.
  auto* textLayer = FindTextHostLayer(doc, texts[0]);
  ASSERT_NE(textLayer, nullptr);
  ASSERT_FALSE(std::isnan(textLayer->left));
  ASSERT_FALSE(std::isnan(textLayer->top));
  EXPECT_FLOAT_EQ(textLayer->left, 30.0f);
  EXPECT_FLOAT_EQ(textLayer->top, 38.0f);
}

CLI_TEST(PAGXHtmlTest, Woff2RoundTripPerGlyphTransformKeepsPosition) {
  // Same fixture as Woff2RoundTripPerGlyphPositioning, with a rotation on the first glyph. The
  // glyph transform must not carry the position: the Text host restores its offset from the
  // span's left/top only, so a matrix that also holds the translation loses roughly one font
  // size of it on round-trip.
  std::string xml =
      "<pagx width=\"200\" height=\"100\">" + std::string(RoundTripFontResources()) +
      "<Layer width=\"200\" height=\"100\">"
      "<Text text=\"AB\" fontFamily=\"CustomFont\" fontSize=\"16\" position=\"20,30\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2\" x=\"10\" y=\"24\" "
      "positions=\"0,0;16,0\" rotations=\"45,0\"/>"
      "</Text>"
      "<Fill color=\"#3B82F6\"/>"
      "</Layer></pagx>";
  auto doc = RoundTripXmlToPAGX(xml);
  ASSERT_NE(doc, nullptr);
  auto texts = CollectAllTexts(doc);
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text, "AB");

  auto* textLayer = FindTextHostLayer(doc, texts[0]);
  ASSERT_NE(textLayer, nullptr);
  ASSERT_FALSE(std::isnan(textLayer->left));
  ASSERT_FALSE(std::isnan(textLayer->top));
  EXPECT_FLOAT_EQ(textLayer->left, 30.0f);
  EXPECT_FLOAT_EQ(textLayer->top, 38.0f);
}

CLI_TEST(PAGXHtmlTest, Woff2TextHostEmittedOnceAcrossPlacements) {
  // The Background and Foreground placement passes both paint the Text (its Fill is a background
  // painter, its Stroke a foreground one). Only one data-pagx-text host may survive: the importer
  // restores one Text per host, so a second host duplicates the content on round-trip.
  std::string xml =
      "<pagx width=\"200\" height=\"100\">" + std::string(RoundTripFontResources()) +
      "<Layer width=\"200\" height=\"100\">"
      "<Text text=\"Pair\" fontFamily=\"CustomFont\" fontSize=\"16\" position=\"20,30\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2,1,2\"/>"
      "</Text>"
      "<Fill color=\"#3B82F6\"/>"
      "<Stroke placement=\"foreground\" color=\"#FFFFFF\" width=\"2\"/>"
      "</Layer></pagx>";
  std::string html;
  auto doc = RoundTripXmlToPAGX(xml, &html);
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(CountOccurrences(html, "data-pagx-text="), static_cast<size_t>(1))
      << "a Text painted by both placement passes must be marked as a host once";
  auto texts = CollectAllTexts(doc);
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text, "Pair");
}

CLI_TEST(PAGXHtmlTest, Woff2EmptyHostContainerRestoresText) {
  // The exporter opens the host container before it knows whether any run emits a glyph, so a
  // text whose glyph ids are all blank leaves an empty container that still carries the
  // semantics. It has to be restored from the container's own cascade, not dropped.
  std::string fragment =
      "<div data-pagx-text=\"Kept\" data-pagx-font-family=\"CustomFont\" "
      "data-pagx-font-style=\"\" data-pagx-faux-bold=\"0\" data-pagx-faux-italic=\"0\" "
      "style=\"position:absolute;left:10px;top:20px;font-size:16px\"></div>";
  auto wrapped = "<html><body style=\"width:200px;height:100px\">" + fragment + "</body></html>";
  auto doc = pagx::HTMLImporter::ParseString(wrapped);
  ASSERT_NE(doc, nullptr);
  auto texts = CollectAllTexts(doc);
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text, "Kept");
  EXPECT_EQ(texts[0]->fontFamily, "CustomFont");
  EXPECT_FLOAT_EQ(texts[0]->fontSize, 16.0f);
}

CLI_TEST(PAGXHtmlTest, Woff2HostSpanWithBlockChildKeepsText) {
  // An editor that pastes a block element into a host span must not turn the PUA glyph text into
  // stray content: the host marker stays authoritative.
  std::string fragment =
      "<span data-pagx-text=\"Host\" data-pagx-font-family=\"CustomFont\" "
      "data-pagx-font-style=\"\" data-pagx-faux-bold=\"0\" data-pagx-faux-italic=\"0\" "
      "style=\"position:absolute;left:10px;top:20px;font-size:16px\">"
      "\xEE\x80\x80"
      "<div style=\"position:absolute;left:0;top:0;width:5px;height:5px\"></div>"
      "</span>";
  auto wrapped = "<html><body style=\"width:200px;height:100px\">" + fragment + "</body></html>";
  auto doc = pagx::HTMLImporter::ParseString(wrapped);
  ASSERT_NE(doc, nullptr);
  auto texts = CollectAllTexts(doc);
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text, "Host");
}

CLI_TEST(PAGXHtmlTest, Woff2ControlCharactersStayParseable) {
  // A text carrying a C0 control character (here a vertical tab) must not produce a document the
  // importer rejects: XML 1.0 forbids the character even as a numeric reference, so the exporter
  // replaces it with U+FFFD instead of emitting an unparseable attribute.
  auto doc = pagx::PAGXDocument::Make(200, 100);
  auto* font = doc->makeNode<pagx::Font>();
  font->unitsPerEm = 1000;
  auto* glyph = doc->makeNode<pagx::Glyph>();
  glyph->advance = 500;
  glyph->path = doc->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0L500 0L500 700L0 700Z");
  font->glyphs.push_back(glyph);

  auto* layer = doc->makeNode<pagx::Layer>();
  layer->width = 200;
  layer->height = 100;
  auto* text = doc->makeNode<pagx::Text>();
  // Split the literal so the hex escape cannot swallow the following 'B'.
  text->text = std::string(
      "A\x0B"
      "B");
  text->fontFamily = "CustomFont";
  text->fontSize = 16;
  text->position = {20, 30};
  auto* run = doc->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 16;
  run->glyphs = {1, 1, 1};
  text->glyphRuns.push_back(run);
  auto* fill = doc->makeNode<pagx::Fill>();
  auto* solid = doc->makeNode<pagx::SolidColor>();
  solid->color = {0.23f, 0.51f, 0.96f, 1.0f};
  fill->color = solid;
  layer->contents.push_back(text);
  layer->contents.push_back(fill);
  doc->layers.push_back(layer);

  auto tmpAssets = ProjectPath::Absolute("test/out/PAGXHtmlTest/control-char-assets");
  auto html = pagx::HTMLExporter::ToHTML(*doc, tmpAssets, pagx::HTMLOutputMode::Fragment);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(html.find('\x0B'), std::string::npos)
      << "control characters must not reach the attribute verbatim";
  // Split the literal so the hex escape cannot swallow the following 'B'.
  EXPECT_NE(html.find("A\xEF\xBF\xBD"
                      "B"),
            std::string::npos)
      << "expected the U+FFFD replacement";

  auto wrapped = "<html><body style=\"width:200px;height:100px\">" + html + "</body></html>";
  auto reimported = pagx::HTMLImporter::ParseString(wrapped);
  ASSERT_NE(reimported, nullptr) << "the exported document must still parse";
  auto texts = CollectAllTexts(reimported);
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text,
            "A\xEF\xBF\xBD"
            "B");
}

CLI_TEST(PAGXHtmlTest, Woff2RoundTripMultiRun) {
  // Two runs of the same font at different sizes merge back into a single semantic Text; the
  // style (font size) comes from the first run that actually emitted glyphs.
  std::string xml =
      "<pagx width=\"200\" height=\"100\">" + std::string(RoundTripFontResources()) +
      "<Layer width=\"200\" height=\"100\">"
      "<Text text=\"ABC\" fontFamily=\"CustomFont\" fontSize=\"16\" position=\"10,20\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2\"/>"
      "<GlyphRun font=\"@rtFont\" fontSize=\"20\" glyphs=\"1\"/>"
      "</Text>"
      "<Fill color=\"#3B82F6\"/>"
      "</Layer></pagx>";
  auto doc = RoundTripXmlToPAGX(xml);
  ASSERT_NE(doc, nullptr);
  auto texts = CollectAllTexts(doc);
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text, "ABC");
  EXPECT_EQ(texts[0]->fontFamily, "CustomFont");
  EXPECT_FLOAT_EQ(texts[0]->fontSize, 16.0f);
}

CLI_TEST(PAGXHtmlTest, Woff2TextInsideTextBoxPreservesTextSemantics) {
  std::string xml =
      "<pagx width=\"200\" height=\"100\">" + std::string(RoundTripFontResources()) +
      "<Layer width=\"200\" height=\"100\">"
      "<TextBox left=\"0\" right=\"0\" height=\"40\" textAlign=\"center\">"
      "<Text text=\"In Box\" fontFamily=\"CustomFont\" fontStyle=\"Italic\" fontSize=\"16\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2,1\"/>"
      "</Text>"
      "<Fill color=\"#000000\"/>"
      "</TextBox>"
      "</Layer></pagx>";
  auto doc = RoundTripXmlToPAGX(xml);
  ASSERT_NE(doc, nullptr);
  auto texts = CollectAllTexts(doc);
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text, "In Box");
  EXPECT_EQ(texts[0]->fontFamily, "CustomFont");
  EXPECT_EQ(texts[0]->fontStyle, "Italic");
}

CLI_TEST(PAGXHtmlTest, Woff2TextModifierPreservesTextSemantics) {
  // TextModifier per-character animation is not part of the semantic round trip; the restore
  // path must still recover a plain Text with the original content and font semantics.
  std::string xml =
      "<pagx width=\"200\" height=\"100\">" + std::string(RoundTripFontResources()) +
      "<Layer width=\"200\" height=\"100\">"
      "<Text text=\"MOD\" fontFamily=\"CustomFont\" fontSize=\"16\" position=\"20,30\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2,1\"/>"
      "</Text>"
      "<TextModifier position=\"8,0\" fillColor=\"#EC4899\">"
      "<RangeSelector start=\"0\" end=\"0.5\" offset=\"0.3\" shape=\"triangle\"/>"
      "</TextModifier>"
      "<Fill color=\"#3B82F6\"/>"
      "</Layer></pagx>";
  auto doc = RoundTripXmlToPAGX(xml);
  ASSERT_NE(doc, nullptr);
  auto texts = CollectAllTexts(doc);
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text, "MOD");
  EXPECT_EQ(texts[0]->fontFamily, "CustomFont");
}

CLI_TEST(PAGXHtmlTest, Woff2TextPathPreservesTextSemantics) {
  // TextPath curve-following layout is not part of the semantic round trip; the restore path
  // must still recover a plain Text with the original content and font semantics.
  std::string xml =
      "<pagx width=\"400\" height=\"100\"><Resources><Font id=\"rtFont\" unitsPerEm=\"1000\">"
      "<Glyph advance=\"500\" path=\"M0 0L500 0L500 700L0 700Z\"/>"
      "<Glyph advance=\"500\" path=\"M0 0L500 0L250 700Z\"/>"
      "</Font>"
      "<PathData id=\"wavePath\" data=\"M 0,40 C 60,0 120,80 180,40 C 240,0 300,80 360,40\"/>"
      "</Resources>"
      "<Layer width=\"400\" height=\"100\">"
      "<Text text=\"AB\" fontFamily=\"CustomFont\" fontSize=\"16\" position=\"10,60\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2\"/>"
      "</Text>"
      "<TextPath path=\"@wavePath\" perpendicular=\"true\" forceAlignment=\"true\"/>"
      "<Fill color=\"#3B82F6\"/>"
      "</Layer></pagx>";
  auto doc = RoundTripXmlToPAGX(xml);
  ASSERT_NE(doc, nullptr);
  auto texts = CollectAllTexts(doc);
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text, "AB");
  EXPECT_EQ(texts[0]->fontFamily, "CustomFont");
}

CLI_TEST(PAGXHtmlTest, Woff2RoundTripEmptySemantics) {
  // Case 1: empty fontFamily / fontStyle must round-trip as empty, not as the synthetic
  // pagx-font-f0 family or the "Regular" default.
  std::string xmlWithEmpty = "<pagx width=\"200\" height=\"100\">" +
                             std::string(RoundTripFontResources()) +
                             "<Layer width=\"200\" height=\"100\">"
                             "<Text text=\"X\" fontSize=\"16\" position=\"20,30\">"
                             "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1\"/>"
                             "</Text>"
                             "<Fill color=\"#3B82F6\"/>"
                             "</Layer></pagx>";
  auto doc = RoundTripXmlToPAGX(xmlWithEmpty);
  ASSERT_NE(doc, nullptr);
  auto texts = CollectAllTexts(doc);
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text, "X");
  EXPECT_EQ(texts[0]->fontFamily, "");
  EXPECT_EQ(texts[0]->fontStyle, "");

  // Case 2: an empty original text (glyph runs without text) restores to no text content —
  // no PUA characters may leak into the document.
  std::string xmlEmptyText = "<pagx width=\"200\" height=\"100\">" +
                             std::string(RoundTripFontResources()) +
                             "<Layer width=\"200\" height=\"100\">"
                             "<Text fontSize=\"16\" position=\"20,30\">"
                             "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2\"/>"
                             "</Text>"
                             "<Fill color=\"#3B82F6\"/>"
                             "</Layer></pagx>";
  auto doc2 = RoundTripXmlToPAGX(xmlEmptyText);
  ASSERT_NE(doc2, nullptr);
  for (auto* text : CollectAllTexts(doc2)) {
    for (char c : text->text) {
      auto code = static_cast<unsigned char>(c);
      ASSERT_LT(code, 0xEEu) << "PUA character leaked into restored text: " << text->text;
    }
  }
}

CLI_TEST(PAGXHtmlTest, Woff2RoundTripNewlineAndEscapeEncoding) {
  // Newlines / tabs ride through attribute numeric character references; a literal "&#10;"
  // in the source text must stay distinct from a real newline (its '&' is escaped).
  std::string xml =
      "<pagx width=\"200\" height=\"100\">" + std::string(RoundTripFontResources()) +
      "<Layer width=\"200\" height=\"100\">"
      "<Text text=\"A&#10;B&#9;C&amp;#10;D&quot;E\\F\" fontFamily=\"CustomFont\" fontSize=\"16\" "
      "position=\"20,30\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2,1,2,1,2,1,2,1\"/>"
      "</Text>"
      "<Fill color=\"#3B82F6\"/>"
      "</Layer></pagx>";
  auto doc = RoundTripXmlToPAGX(xml);
  ASSERT_NE(doc, nullptr);
  auto texts = CollectAllTexts(doc);
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text, "A\nB\tC&#10;D\"E\\F");
}

CLI_TEST(PAGXHtmlTest, Woff2RoundTripLetterSpacingPrecision) {
  // Non-integer and negative letter spacing survive the %.9g round trip at full float
  // precision (CssFloatToString's 4 fraction digits would not).
  std::string xml =
      "<pagx width=\"200\" height=\"100\">" + std::string(RoundTripFontResources()) +
      "<Layer width=\"200\" height=\"100\">"
      "<Text text=\"AB\" fontFamily=\"CustomFont\" fontSize=\"16\" letterSpacing=\"0.35\" "
      "position=\"20,30\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2\"/>"
      "</Text>"
      "<Fill color=\"#3B82F6\"/>"
      "</Layer>"
      "<Layer width=\"200\" height=\"100\">"
      "<Text text=\"CD\" fontFamily=\"CustomFont\" fontSize=\"16\" letterSpacing=\"-1.25\" "
      "position=\"20,60\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2\"/>"
      "</Text>"
      "<Fill color=\"#3B82F6\"/>"
      "</Layer></pagx>";
  auto doc = RoundTripXmlToPAGX(xml);
  ASSERT_NE(doc, nullptr);
  auto texts = CollectAllTexts(doc);
  ASSERT_EQ(texts.size(), 2u);
  EXPECT_FLOAT_EQ(texts[0]->letterSpacing, 0.35f);
  EXPECT_FLOAT_EQ(texts[1]->letterSpacing, -1.25f);
}

CLI_TEST(PAGXHtmlTest, Woff2MetadataStaysOutOfCustomData) {
  std::string xml =
      "<pagx width=\"200\" height=\"100\">" + std::string(RoundTripFontResources()) +
      "<Layer width=\"200\" height=\"100\">"
      "<Text text=\"Meta\" fontFamily=\"CustomFont\" fontSize=\"16\" position=\"20,30\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2,1\"/>"
      "</Text>"
      "<Fill color=\"#3B82F6\"/>"
      "</Layer></pagx>";
  std::string html;
  auto doc = RoundTripXmlToPAGX(xml, &html);
  ASSERT_NE(doc, nullptr);

  // The exporter must still emit the document-level marker, and it must survive into
  // customData on the root layer.
  EXPECT_NE(html.find("data-pagx-version=\"1.0\""), std::string::npos);

  std::vector<pagx::Layer*> stack = {};
  for (auto* layer : doc->layers) {
    stack.push_back(layer);
  }
  bool sawPagxVersion = false;
  while (!stack.empty()) {
    auto* layer = stack.back();
    stack.pop_back();
    for (auto* child : layer->children) {
      stack.push_back(child);
    }
    for (const auto& entry : layer->customData) {
      EXPECT_EQ(entry.first.find("pagx-text"), std::string::npos)
          << "round-trip protocol key leaked into customData: " << entry.first;
      EXPECT_EQ(entry.first.find("pagx-font-family"), std::string::npos)
          << "round-trip protocol key leaked into customData: " << entry.first;
      EXPECT_EQ(entry.first.find("pagx-faux"), std::string::npos)
          << "round-trip protocol key leaked into customData: " << entry.first;
      if (entry.first == "pagx-version") {
        sawPagxVersion = true;
      }
    }
  }
  EXPECT_TRUE(sawPagxVersion) << "data-pagx-version must still be forwarded to customData";
}

CLI_TEST(PAGXHtmlTest, Woff2DuplicatedTextGroupProducesTwoTexts) {
  // Duplicating the whole host span (as an AI editor might) must produce two restored texts,
  // not be de-duplicated away.
  std::string xml =
      "<pagx width=\"200\" height=\"100\">" + std::string(RoundTripFontResources()) +
      "<Layer width=\"200\" height=\"100\">"
      "<Text text=\"Dup\" fontFamily=\"CustomFont\" fontSize=\"16\" position=\"20,30\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2,1\"/>"
      "</Text>"
      "<Fill color=\"#3B82F6\"/>"
      "</Layer></pagx>";
  std::string html;
  auto doc = RoundTripXmlToPAGX(xml, &html);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(CollectAllTexts(doc).size(), 1u);

  auto hostMarker = html.find("data-pagx-text=");
  ASSERT_NE(hostMarker, std::string::npos);
  auto tagStart = html.rfind('<', hostMarker);
  auto spanEnd = html.find("</span>", hostMarker);
  ASSERT_NE(tagStart, std::string::npos);
  ASSERT_NE(spanEnd, std::string::npos);
  auto hostTag = html.substr(tagStart, spanEnd + 7 - tagStart);

  auto duplicated = html + hostTag;
  auto wrapped = "<html><body style=\"width:200px;height:200px\">" + duplicated + "</body></html>";
  auto doc2 = pagx::HTMLImporter::ParseString(wrapped);
  ASSERT_NE(doc2, nullptr);
  auto texts = CollectAllTexts(doc2);
  ASSERT_EQ(texts.size(), 2u);
  for (auto* text : texts) {
    EXPECT_EQ(text->text, "Dup");
    EXPECT_EQ(text->fontFamily, "CustomFont");
  }
}

CLI_TEST(PAGXHtmlTest, Woff2RoundTripWithExtractedStyleSheet) {
  std::string xml =
      "<pagx width=\"200\" height=\"100\">" + std::string(RoundTripFontResources()) +
      "<Layer width=\"200\" height=\"100\">"
      "<Text text=\"Styled\" fontFamily=\"CustomFont\" fontSize=\"16\" position=\"20,30\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2,1,2,1\"/>"
      "</Text>"
      "<Fill color=\"#3B82F6\"/>"
      "</Layer></pagx>";

  pagx::HTMLExportOptions exportOptions;
  exportOptions.extractStyleSheet = true;
  auto html = LoadXMLAndConvert(xml, exportOptions);
  ASSERT_FALSE(html.empty());
  // The style extractor rewrites style/class attributes but must keep data-pagx-* verbatim.
  EXPECT_NE(html.find("data-pagx-text=\"Styled\""), std::string::npos);

  // The importer collects <style> rules from <head>; move the extracted block there.
  auto styleStart = html.find("<style");
  auto styleEnd = html.find("</style>");
  ASSERT_NE(styleStart, std::string::npos);
  ASSERT_NE(styleEnd, std::string::npos);
  auto styleBlock = html.substr(styleStart, styleEnd + 8 - styleStart);
  auto rest = html.substr(0, styleStart) + html.substr(styleEnd + 8);
  auto wrapped = "<html><head>" + styleBlock + "</head><body style=\"width:200px;height:200px\">" +
                 rest + "</body></html>";
  auto doc = pagx::HTMLImporter::ParseString(wrapped);
  ASSERT_NE(doc, nullptr);
  auto texts = CollectAllTexts(doc);
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text, "Styled");
  EXPECT_EQ(texts[0]->fontFamily, "CustomFont");
}

CLI_TEST(PAGXHtmlTest, Woff2RoundTripBothNormalizeModes) {
  std::string xml =
      "<pagx width=\"200\" height=\"100\">" + std::string(RoundTripFontResources()) +
      "<Layer width=\"200\" height=\"100\">"
      "<Text text=\"Norm\" fontFamily=\"CustomFont\" fontSize=\"16\" position=\"20,30\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2,1,2\"/>"
      "</Text>"
      "<Fill color=\"#3B82F6\"/>"
      "</Layer></pagx>";

  for (int i = 0; i < 2; i++) {
    pagx::HTMLImporter::Options options;
    options.autoNormalize = (i == 0);
    auto doc = RoundTripXmlToPAGX(xml, nullptr, options);
    ASSERT_NE(doc, nullptr) << "autoNormalize=" << (i == 0);
    auto texts = CollectAllTexts(doc);
    ASSERT_EQ(texts.size(), 1u) << "autoNormalize=" << (i == 0);
    EXPECT_EQ(texts[0]->text, "Norm") << "autoNormalize=" << (i == 0);
    EXPECT_EQ(texts[0]->fontFamily, "CustomFont") << "autoNormalize=" << (i == 0);
  }
}

CLI_TEST(PAGXHtmlTest, Woff2StrippedMetadataFallsBackToPlainHTMLImport) {
  // Removing every data-pagx-* attribute leaves a plain HTML document: the import must not
  // crash and behaves exactly like the pre-roundtrip feature (PUA glyphs imported as text).
  std::string xml =
      "<pagx width=\"200\" height=\"100\">" + std::string(RoundTripFontResources()) +
      "<Layer width=\"200\" height=\"100\">"
      "<Text text=\"Plain\" fontFamily=\"CustomFont\" fontSize=\"16\" position=\"20,30\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2,1,2\"/>"
      "</Text>"
      "<Fill color=\"#3B82F6\"/>"
      "</Layer></pagx>";
  std::string html;
  auto doc = RoundTripXmlToPAGX(xml, &html);
  ASSERT_NE(doc, nullptr);

  auto stripped = StripPagxDataAttributes(html);
  EXPECT_EQ(stripped.find("data-pagx-"), std::string::npos);
  auto wrapped = "<html><body style=\"width:200px;height:200px\">" + stripped + "</body></html>";
  auto doc2 = pagx::HTMLImporter::ParseString(wrapped);
  if (doc2 == nullptr) {
    std::cout << "=== stripped round-trip HTML ===" << std::endl << wrapped << std::endl;
  }
  ASSERT_NE(doc2, nullptr);
  EXPECT_FALSE(CollectAllTexts(doc2).empty());
}

CLI_TEST(PAGXHtmlTest, Woff2MetadataDoesNotPolluteFontFallbacks) {
  // The synthetic pagx-font-* family of a metadata host must NOT be registered as a FontConfig
  // fallback, while a plain HTML span using a pagx-font-* name still registers normally
  // (the availability thunk only treats a family as resolvable once it is registered).
  const char* html =
      "<html><body style=\"width:400px;height:100px\">"
      "<span style=\"position:absolute;left:0;top:0;font-family:pagx-font-f0;line-height:1\" "
      "data-pagx-text=\"A\" data-pagx-font-family=\"RealFont\" data-pagx-font-style=\"\" "
      "data-pagx-faux-bold=\"0\" data-pagx-faux-italic=\"0\">A</span>"
      "<span style=\"position:absolute;left:100px;top:0;"
      "font-family:'ZZMissingTwo','pagx-font-f0'\">B</span>"
      "</body></html>";
  auto doc = pagx::HTMLImporter::ParseString(html);
  ASSERT_NE(doc, nullptr);
  auto texts = CollectAllTexts(doc);
  ASSERT_EQ(texts.size(), 2u);
  EXPECT_EQ(texts[0]->text, "A");
  EXPECT_EQ(texts[0]->fontFamily, "RealFont");
  // If the host's synthetic family had leaked into the fallback registry, the availability
  // thunk would pick pagx-font-f0 over the (unregistered, unavailable) ZZMissingTwo.
  EXPECT_EQ(texts[1]->fontFamily, "ZZMissingTwo");

  // A pagx-font-* family on a plain (non-metadata) span is unaffected by the metadata
  // filtering: pre-register it on an external FontConfig and the availability thunk picks it
  // over an unavailable leader, exactly as before. (Font families recorded during import are
  // only flushed into FontConfig at the end of parseDOM, so same-document observation is not
  // possible; the external registration exercises the same lookup path.)
  const char* htmlPlain =
      "<html><body style=\"width:400px;height:100px\">"
      "<span style=\"position:absolute;left:100px;top:0;"
      "font-family:'ZZMissingOne','pagx-font-custom'\">B</span>"
      "</body></html>";
  pagx::FontConfig fontConfig;
  fontConfig.addFallbackFont(std::string(), 0, "pagx-font-custom", "Regular");
  pagx::HTMLImporter::Options plainOptions;
  plainOptions.fontConfig = &fontConfig;
  auto doc2 = pagx::HTMLImporter::ParseString(htmlPlain, plainOptions);
  ASSERT_NE(doc2, nullptr);
  auto texts2 = CollectAllTexts(doc2);
  ASSERT_EQ(texts2.size(), 1u);
  EXPECT_EQ(texts2[0]->fontFamily, "pagx-font-custom");
}

CLI_TEST(PAGXHtmlTest, Woff2RestoreProducesBareTextNotTextBox) {
  // The WOFF2 span's `line-height:1` is a visual implementation detail; the restored subtree
  // must be a bare <Text>+<Fill> pair, never a TextBox.
  std::string xml =
      "<pagx width=\"200\" height=\"100\">" + std::string(RoundTripFontResources()) +
      "<Layer width=\"200\" height=\"100\">"
      "<Text text=\"Bare\" fontFamily=\"CustomFont\" fontSize=\"16\" position=\"20,30\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2,1,2\"/>"
      "</Text>"
      "<Fill color=\"#3B82F6\"/>"
      "</Layer></pagx>";
  auto doc = RoundTripXmlToPAGX(xml);
  ASSERT_NE(doc, nullptr);
  auto texts = CollectAllTexts(doc);
  ASSERT_EQ(texts.size(), 1u);

  // Walk up from the Text element: the owning layer's contents must be exactly Text + Fill.
  auto* text = texts[0];
  ASSERT_FALSE(doc->layers.empty());
  pagx::Layer* host = nullptr;
  std::vector<pagx::Layer*> stack = {};
  for (auto* layer : doc->layers) {
    stack.push_back(layer);
  }
  while (!stack.empty() && host == nullptr) {
    auto* layer = stack.back();
    stack.pop_back();
    for (auto* element : layer->contents) {
      if (element == text) {
        host = layer;
        break;
      }
    }
    for (auto* child : layer->children) {
      stack.push_back(child);
    }
  }
  ASSERT_NE(host, nullptr);
  ASSERT_EQ(host->contents.size(), 2u);
  EXPECT_EQ(host->contents[0]->nodeType(), pagx::NodeType::Text);
  EXPECT_EQ(host->contents[1]->nodeType(), pagx::NodeType::Fill);
}

CLI_TEST(PAGXHtmlTest, Woff2HostWinsWhenBothMarkersPresent) {
  // An element carrying both markers (e.g. after sloppy editing) must be treated as a host —
  // dropping it would silently lose the semantics it carries.
  std::string xml =
      "<pagx width=\"200\" height=\"100\">" + std::string(RoundTripFontResources()) +
      "<Layer width=\"200\" height=\"100\">"
      "<Text text=\"Both\" fontFamily=\"CustomFont\" fontSize=\"16\" position=\"20,30\">"
      "<GlyphRun font=\"@rtFont\" fontSize=\"16\" glyphs=\"1,2,1,2\"/>"
      "</Text>"
      "<Fill color=\"#3B82F6\"/>"
      "</Layer></pagx>";
  std::string html;
  auto doc = RoundTripXmlToPAGX(xml, &html);
  ASSERT_NE(doc, nullptr);

  auto hostMarker = html.find("data-pagx-text=\"Both\"");
  ASSERT_NE(hostMarker, std::string::npos);
  auto conflict = html;
  conflict.insert(hostMarker, " data-pagx-text-part=\"1\" ");
  auto wrapped = "<html><body style=\"width:200px;height:200px\">" + conflict + "</body></html>";
  auto doc2 = pagx::HTMLImporter::ParseString(wrapped);
  ASSERT_NE(doc2, nullptr);
  auto texts = CollectAllTexts(doc2);
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text, "Both");
  EXPECT_EQ(texts[0]->fontFamily, "CustomFont");
}

// The projection row of a perspective distance d holds -1/d, which four decimals would round to 0
// for d >= 40000 and silently drop the perspective.
PAGX_TEST(PAGXHtmlWriterTest, Matrix3DToCSSKeepsSmallPerspectiveTerms) {
  pagx::Matrix3D matrix = {};
  matrix.values[11] = -2.5e-05f;
  auto css = pagx::Matrix3DToCSS(matrix);
  const std::string prefix = "matrix3d(";
  ASSERT_EQ(css.rfind(prefix, 0), 0u);
  ASSERT_EQ(css.back(), ')');
  auto body = css.substr(prefix.size(), css.size() - prefix.size() - 1);
  std::vector<std::string> parts = {};
  size_t start = 0;
  while (true) {
    auto comma = body.find(',', start);
    parts.push_back(
        body.substr(start, comma == std::string::npos ? std::string::npos : comma - start));
    if (comma == std::string::npos) {
      break;
    }
    start = comma + 1;
  }
  ASSERT_EQ(parts.size(), 16u);
  EXPECT_FLOAT_EQ(std::strtof(parts[0].c_str(), nullptr), 1.0f);
  EXPECT_FLOAT_EQ(std::strtof(parts[11].c_str(), nullptr), -2.5e-05f);
}

// =============================================================================
// Keyframe Animation Export Tests
// =============================================================================

CLI_TEST(PAGXHtmlTest, AnimationSwitchOffIsolation) {
  auto samplePath = ProjectPath::Absolute("spec/samples/animation.pagx");
  auto docWithAnim = pagx::PAGXImporter::FromFile(samplePath);
  ASSERT_NE(docWithAnim, nullptr);
  ASSERT_FALSE(docWithAnim->animations.empty());

  pagx::HTMLExportOptions offOptions;
  auto htmlWithFlagOff = ConvertToHTML(docWithAnim, offOptions, false);
  ASSERT_FALSE(htmlWithFlagOff.empty());
  EXPECT_EQ(htmlWithFlagOff.find("@keyframes"), std::string::npos);
  EXPECT_EQ(htmlWithFlagOff.find("animation:"), std::string::npos);

  auto docWithoutAnim = pagx::PAGXImporter::FromFile(samplePath);
  ASSERT_NE(docWithoutAnim, nullptr);
  docWithoutAnim->animations.clear();
  auto htmlWithoutAnim = ConvertToHTML(docWithoutAnim);
  EXPECT_EQ(htmlWithFlagOff, htmlWithoutAnim);
}

CLI_TEST(PAGXHtmlTest, AnimationLayerAlphaLinearAndLoop) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="box" width="100" height="100">
      <Rectangle width="100" height="100"/>
      <Fill color="#FF0000"/>
    </Layer>
    <Animations>
      <Animation id="fade" duration="120" frameRate="60" loop="loop">
        <Object target="box">
          <Channel name="alpha" type="float">
            <Key time="0" value="0.2" interpolation="linear"/>
            <Key time="60" value="1" interpolation="linear"/>
            <Key time="120" value="0.2"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("@keyframes pagx_box_0"), std::string::npos);
  auto fade0 = KeyframeStopOf(html, "id=\"box\"", "0%");
  ASSERT_FALSE(fade0.empty()) << html;
  EXPECT_NE(fade0.find("opacity: 0.2; }"), std::string::npos) << fade0;
  auto fade50 = KeyframeStopOf(html, "id=\"box\"", "50%");
  ASSERT_FALSE(fade50.empty()) << html;
  EXPECT_NE(fade50.find("opacity: 1; }"), std::string::npos) << fade50;
  auto fade100 = KeyframeStopOf(html, "id=\"box\"", "100%");
  ASSERT_FALSE(fade100.empty()) << html;
  EXPECT_NE(fade100.find("opacity: 0.2; }"), std::string::npos) << fade100;

  auto boxTag = FindTagContaining(html, "id=\"box\"");
  ASSERT_FALSE(boxTag.empty());
  EXPECT_NE(boxTag.find("animation:pagx_box_0 2s linear infinite"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, AnimationInterpolationBezierAndHold) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="holdDot" width="20" height="20">
      <Ellipse width="20" height="20"/>
      <Fill color="#00FF00"/>
    </Layer>
    <Layer id="bezierDot" left="50" width="20" height="20">
      <Ellipse width="20" height="20"/>
      <Fill color="#0000FF"/>
    </Layer>
    <Animations>
      <Animation id="easeAnim" duration="120" frameRate="60" loop="loop">
        <Object target="holdDot">
          <Channel name="alpha" type="float">
            <Key time="0" value="1" interpolation="hold"/>
            <Key time="60" value="0.2" interpolation="hold"/>
            <Key time="120" value="1"/>
          </Channel>
        </Object>
        <Object target="bezierDot">
          <Channel name="alpha" type="float">
            <Key time="0" value="0.1" interpolation="bezier" bezierOut="0.42,0"/>
            <Key time="60" value="1" interpolation="bezier" bezierIn="0.58,1" bezierOut="0.42,0"/>
            <Key time="120" value="0.1" bezierIn="0.58,1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("animation-timing-function: steps(1, end)"), std::string::npos);
  EXPECT_NE(html.find("animation-timing-function: cubic-bezier(0.42, 0, 0.58, 1)"),
            std::string::npos);
}

CLI_TEST(PAGXHtmlTest, LateKeysKeepDelayPlusDurationEqualTheAuthoredSpan) {
  // The printed contract: `delay + duration` must equal the authored span, so the CSS stops
  // interpolating exactly where the runtime clamps. A window that ran longer would keep animating
  // past `duration` - invisible to the 8-frame sampler, but wrong for anyone watching longer.
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="lateBox" left="40" top="70" width="80" height="60">
      <Rectangle left="0" right="0" top="0" bottom="0"/>
      <Fill color="#BE123C"/>
    </Layer>
    <Animations>
      <Animation id="late" duration="60" frameRate="60" loop="once">
        <Object target="lateBox">
          <Channel name="alpha" type="float">
            <Key time="30" value="0" interpolation="linear"/>
            <Key time="90" value="1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"lateBox\"");
  ASSERT_FALSE(tag.empty()) << html;
  // 0.5s delay + 0.5s duration = the authored 1s timeline.
  EXPECT_NE(tag.find("0.5s linear 0.5s"), std::string::npos) << tag;
}

CLI_TEST(PAGXHtmlTest, AnimationLoopModesAndDelay) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="onceBox" width="40" height="40">
      <Rectangle width="40" height="40"/>
      <Fill color="#FF0000"/>
      <Timelines>
        <Animation ref="@onceAnim" evaluationOffset="30"/>
      </Timelines>
    </Layer>
    <Layer id="pongBox" left="60" width="40" height="40">
      <Rectangle width="40" height="40"/>
      <Fill color="#00FF00"/>
    </Layer>
    <Animations>
      <Animation id="onceAnim" duration="120" frameRate="60" loop="once">
        <Object target="onceBox">
          <Channel name="alpha" type="float">
            <Key time="30" value="0.2" interpolation="linear"/>
            <Key time="120" value="1"/>
          </Channel>
        </Object>
      </Animation>
      <Animation id="pongAnim" duration="60" frameRate="60" loop="pingPong">
        <Object target="pongBox">
          <Channel name="alpha" type="float">
            <Key time="0" value="0.3" interpolation="linear"/>
            <Key time="60" value="1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());

  // A root-level layer mounting a root animation ignores evaluationOffset (measured: the same
  // picture at offset 0, 15 and 30), so only the key window shifts: key 30 lands at 0.5s, the
  // 30..120 span becomes the 1.5s duration, and the 0% stop holds the first key's value.
  EXPECT_NE(html.find("@keyframes pagx_onceBox_0 {\n"
                      "  0% { opacity: 0.2; }\n"
                      "  100% { opacity: 1; }\n"
                      "}"),
            std::string::npos)
      << html;

  auto onceTag = FindTagContaining(html, "id=\"onceBox\"");
  ASSERT_FALSE(onceTag.empty());
  EXPECT_NE(onceTag.find("1.5s linear 0.5s 1 both"), std::string::npos) << onceTag;

  auto pongTag = FindTagContaining(html, "id=\"pongBox\"");
  ASSERT_FALSE(pongTag.empty());
  EXPECT_NE(pongTag.find("1s linear infinite alternate"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, AnimationKeyframeBoundaryHold) {
  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/boundary/03_offset_once_hold.pagx"),
      opts);
  ASSERT_FALSE(html.empty());

  auto sliderTag = FindTagContaining(html, "id=\"slider\"");
  ASSERT_FALSE(sliderTag.empty());
  // In the source PAGX, left=20 is the layout slot, while the animated x keys are 100 and 300.
  // Their rendered x positions are therefore 120 and 320, not 100 and 300. The 0%/100% stops
  // extend the first/last key values; they do not subtract the layout slot from either value.
  EXPECT_NE(sliderTag.find("left:20px"), std::string::npos) << sliderTag;
  EXPECT_NE(html.find("@keyframes pagx_slider_1 {\n"
                      "  0% { --pagx_slider_1-x: 100px; }\n"
                      "  25% { --pagx_slider_1-x: 100px; }\n"
                      "  75% { --pagx_slider_1-x: 300px; }\n"
                      "  100% { --pagx_slider_1-x: 300px; }\n"
                      "}"),
            std::string::npos);
  EXPECT_NE(sliderTag.find("2s linear infinite"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, AnimationLayerTranslationXY) {
  const char* xml = R"(<pagx width="400" height="200">
    <Layer id="slider" left="20" top="50" width="24" height="24">
      <Rectangle width="24" height="24"/>
      <Fill color="#22D3EE"/>
    </Layer>
    <Animations>
      <Animation id="slideAnim" duration="120" frameRate="60" loop="loop">
        <Object target="slider">
          <Channel name="x" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="60" value="360" interpolation="linear"/>
            <Key time="120" value="20"/>
          </Channel>
          <Channel name="y" type="float">
            <Key time="0" value="50" interpolation="linear"/>
            <Key time="30" value="80" interpolation="linear"/>
            <Key time="60" value="50" interpolation="linear"/>
            <Key time="120" value="50"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());

  auto sliderTag = FindTagContaining(html, "id=\"slider\"");
  ASSERT_FALSE(sliderTag.empty());
  EXPECT_NE(sliderTag.find("left:20px"), std::string::npos);
  EXPECT_NE(sliderTag.find("top:50px"), std::string::npos);

  // Each axis keeps its own keys: x turns at 50%, y bumps at 25%, and the element's one transform
  // composes the two registered properties.
  EXPECT_NE(html.find("@keyframes pagx_slider_0 {\n"
                      "  0% { --pagx_slider_0-x: 20px; }\n"
                      "  50% { --pagx_slider_0-x: 360px; }\n"
                      "  100% { --pagx_slider_0-x: 20px; }\n"
                      "}"),
            std::string::npos)
      << html;
  EXPECT_NE(html.find("@keyframes pagx_slider_1 {\n"
                      "  0% { --pagx_slider_1-y: 50px; }\n"
                      "  25% { --pagx_slider_1-y: 80px; }\n"
                      "  50% { --pagx_slider_1-y: 50px; }\n"
                      "  100% { --pagx_slider_1-y: 50px; }\n"
                      "}"),
            std::string::npos)
      << html;
  EXPECT_NE(sliderTag.find("transform:translate(var(--pagx_slider_0-x, 0), "
                           "var(--pagx_slider_1-y, 0))"),
            std::string::npos)
      << sliderTag;
  EXPECT_NE(sliderTag.find("animation:pagx_slider_0 2s linear infinite, "
                           "pagx_slider_1 2s linear infinite"),
            std::string::npos)
      << sliderTag;
}

// With a layout constraint, CSS left is the generated layout slot. Keyframe translation must
// carry the complete authored x value, not subtract the resolved layout position.
CLI_TEST(PAGXHtmlTest, AnimationLayerXWithLayoutConstraintKeepsAuthoredPosition) {
  const char* xml = R"(<pagx width="320" height="160">
    <Layer id="constrained" left="100" top="40" x="20" width="40" height="40">
      <Rectangle position="20,20" size="40,40"/>
      <Fill color="#2563EB"/>
    </Layer>
    <Animations>
      <Animation id="slide" duration="60" frameRate="60" loop="once">
        <Object target="constrained">
          <Channel name="x" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="60" value="60"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"constrained\"");
  ASSERT_FALSE(tag.empty());
  EXPECT_NE(tag.find("left:100px"), std::string::npos) << tag;
  auto constrained0 = KeyframeStopOf(html, "id=\"constrained\"", "0%");
  ASSERT_FALSE(constrained0.empty()) << html;
  EXPECT_NE(constrained0.find("translate(0px, 0px) translate(20px,0px); }"), std::string::npos)
      << constrained0;
  EXPECT_NE(html.find("100% { transform: translate(40px, 0px) translate(20px,0px); }"),
            std::string::npos)
      << html;
}

// The runtime applies Group/TextBox position channels to the rendered transform even when the
// static layout resolved a left constraint; exported keyframes must preserve that movement.
CLI_TEST(PAGXHtmlTest, AnimationConstrainedGroupAndTextBoxPositionKeepsMovement) {
  const char* xml = R"(<pagx width="320" height="160">
    <Layer width="320" height="160">
      <Group id="fixedGroup" left="100" position="20,30">
        <Rectangle size="40,40"/>
        <Fill color="#2563EB"/>
      </Group>
      <TextBox id="fixedTextBox" left="180" position="20,60" width="100" height="30">
        <Text text="T" fontFamily="Arial" fontSize="20"/>
        <Fill color="#F97316"/>
      </TextBox>
    </Layer>
    <Animations>
      <Animation id="slide" duration="60" frameRate="60" loop="once">
        <Object target="fixedGroup">
          <Channel name="position.x" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="60" value="70"/>
          </Channel>
          <Channel name="position.y" type="float">
            <Key time="0" value="30" interpolation="linear"/>
            <Key time="60" value="50"/>
          </Channel>
        </Object>
        <Object target="fixedTextBox">
          <Channel name="position.x" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="60" value="70"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto group = FindTagContaining(html, "id=\"fixedGroup\"");
  auto textBox = FindTagContaining(html, "id=\"fixedTextBox\"");
  ASSERT_FALSE(group.empty());
  ASSERT_FALSE(textBox.empty());
  EXPECT_NE(html.find("100% { transform: translate(70px, 50px); }"), std::string::npos) << html;
  EXPECT_NE(textBox.find("left:180px"), std::string::npos) << textBox;
  EXPECT_NE(html.find("100% { transform: translate(-110px, 0px); }"), std::string::npos) << html;
}

CLI_TEST(PAGXHtmlTest, AnimationLayerMatrixAndRotationScale) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="matLayer" width="50" height="50">
      <Rectangle width="50" height="50"/>
      <Fill color="#FF8800"/>
    </Layer>
    <Layer id="hostLayer" left="100" width="60" height="60">
      <Group id="rotGrp">
        <Rectangle width="60" height="60"/>
        <Fill color="#8800FF"/>
      </Group>
    </Layer>
    <Animations>
      <Animation id="tfAnim" duration="60" frameRate="60" loop="loop">
        <Object target="matLayer">
          <Channel name="matrix" type="matrix">
            <Key time="0" value="1,0,0,1,0,0" interpolation="linear"/>
            <Key time="60" value="2,0,0,2,10,20"/>
          </Channel>
        </Object>
        <Object target="rotGrp">
          <Channel name="rotation" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="180"/>
          </Channel>
          <Channel name="scale.x" type="float">
            <Key time="0" value="1" interpolation="linear"/>
            <Key time="60" value="1.5"/>
          </Channel>
          <Channel name="scale.y" type="float">
            <Key time="0" value="1" interpolation="linear"/>
            <Key time="60" value="1.5"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());

  auto mat0 = KeyframeStopOf(html, "id=\"matLayer\"", "0%");
  ASSERT_FALSE(mat0.empty()) << html;
  EXPECT_NE(mat0.find("translate(0px, 0px) rotate(0deg)"), std::string::npos) << mat0;
  auto mat100 = KeyframeStopOf(html, "id=\"matLayer\"", "100%");
  ASSERT_FALSE(mat100.empty()) << html;
  EXPECT_NE(mat100.find("translate(10px, 20px) rotate(0deg)"), std::string::npos) << mat100;
  auto grp0 = KeyframeStopOf(html, "id=\"rotGrp\"", "0%");
  ASSERT_FALSE(grp0.empty()) << html;
  EXPECT_NE(grp0.find("rotate(0deg) scale(1); }"), std::string::npos) << grp0;
  auto grp100 = KeyframeStopOf(html, "id=\"rotGrp\"", "100%");
  ASSERT_FALSE(grp100.empty()) << html;
  EXPECT_NE(grp100.find("rotate(180deg) scale(1.5); }"), std::string::npos) << grp100;

  auto matTag = FindTagContaining(html, "id=\"matLayer\"");
  ASSERT_FALSE(matTag.empty());
  EXPECT_NE(matTag.find("transform-origin:0 0"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, AnimationLayerTranslationKeepsStaticTransform) {
  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html =
      LoadAndConvert(ProjectPath::Absolute(
                         "resources/pagx_to_html/animations/layer/05_x_with_static_rotation.pagx"),
                     opts);
  ASSERT_FALSE(html.empty());

  auto tag = FindTagContaining(html, "id=\"tiltBox\"");
  ASSERT_FALSE(tag.empty());
  // The static transform keeps whatever form the writer chose (rotate or matrix3d); the animated
  // translate has to sit in front of it unchanged.
  auto transformPos = tag.find("transform:");
  ASSERT_NE(transformPos, std::string::npos) << tag;
  auto transformStart = transformPos + std::string("transform:").size();
  auto transformEnd = tag.find(';', transformStart);
  ASSERT_NE(transformEnd, std::string::npos) << tag;
  auto staticTransform = tag.substr(transformStart, transformEnd - transformStart);
  ASSERT_FALSE(staticTransform.empty()) << tag;
  auto tilt0 = KeyframeStopOf(html, "id=\"tiltBox\"", "0%");
  ASSERT_FALSE(tilt0.empty()) << html;
  EXPECT_NE(tilt0.find("translate(0px, 0px) " + staticTransform + "; }"), std::string::npos)
      << tilt0;
  auto tilt100 = KeyframeStopOf(html, "id=\"tiltBox\"", "100%");
  ASSERT_FALSE(tilt100.empty()) << html;
  EXPECT_NE(tilt100.find("translate(120px, 0px) " + staticTransform + "; }"), std::string::npos)
      << tilt100;
}

// A matrix channel owns the layer translation in the runtime: the keyframe matrix carries the
// position. Writing the layer's x/y onto the tag as well shifts the whole layer by that offset.
CLI_TEST(PAGXHtmlTest, AnimationMatrixChannelOwnsLayerTranslation) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="movedBox" x="120" y="60" width="40" height="40">
      <Rectangle position="20,20" size="40,40"/>
      <Fill color="#0EA5E9"/>
    </Layer>
    <Animations>
      <Animation id="slide" duration="60" frameRate="60" loop="loop">
        <Object target="movedBox">
          <Channel name="matrix" type="matrix">
            <Key time="0" value="1,0,0,1,120,60" interpolation="linear"/>
            <Key time="60" value="1,0,0,1,200,60"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());

  auto tag = FindTagContaining(html, "id=\"movedBox\"");
  ASSERT_FALSE(tag.empty());
  EXPECT_EQ(tag.find("left:"), std::string::npos) << tag;
  EXPECT_EQ(tag.find("top:"), std::string::npos) << tag;
  // The channel carries the translation, and it is emitted as a decomposed function list.
  EXPECT_NE(html.find("translate(120px, 60px)"), std::string::npos) << html;
  EXPECT_NE(html.find("translate(200px, 60px)"), std::string::npos) << html;
}

CLI_TEST(PAGXHtmlTest, AnimationLayerTranslationWithMatrixChannel) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="mixLayer" width="50" height="50" matrix="0,1,-1,0,0,0">
      <Rectangle width="50" height="50"/>
      <Fill color="#FF8800"/>
    </Layer>
    <Animations>
      <Animation id="mixAnim" duration="60" frameRate="60" loop="loop">
        <Object target="mixLayer">
          <Channel name="x" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="40"/>
          </Channel>
          <Channel name="matrix" type="matrix">
            <Key time="0" value="1,0,0,1,0,0" interpolation="linear"/>
            <Key time="60" value="2,0,0,2,0,0"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());

  // A matrix channel is the layer's whole transform, translation included: measured against the
  // renderer, the animated x is not added on top of the matrix (t=0.9 sits at the matrix's 83,65,
  // not at 120+83). So the frame emits the matrix alone, decomposed into its functions.
  auto mix0 = KeyframeStopOf(html, "id=\"mixLayer\"", "0%");
  ASSERT_FALSE(mix0.empty()) << html;
  EXPECT_NE(mix0.find("translate(0px, 0px) rotate(0deg)"), std::string::npos) << mix0;
  auto mix100 = KeyframeStopOf(html, "id=\"mixLayer\"", "100%");
  ASSERT_FALSE(mix100.empty()) << html;
  EXPECT_NE(mix100.find("translate(0px, 0px) rotate(0deg)"), std::string::npos) << mix100;
  EXPECT_NE(html.find("scale(2, 2)"), std::string::npos) << html;
  EXPECT_EQ(html.find("translate(40px"), std::string::npos) << html;
  EXPECT_EQ(html.find("matrix("), std::string::npos) << html;
}

CLI_TEST(PAGXHtmlTest, AnimationFillInRepeaterAnimatesEveryCopy) {
  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute(
          "resources/pagx_to_html/animations/sharing/02_animated_fill_in_repeater.pagx"),
      opts);
  ASSERT_FALSE(html.empty());

  EXPECT_EQ(CountOccurrences(html, "id=\"repeatedFill\""), static_cast<size_t>(1));
  const char* copyIds[] = {"repeatedFill", "repeatedFill__1", "repeatedFill__2", "repeatedFill__3"};
  for (const char* id : copyIds) {
    auto tag = FindTagContaining(html, std::string("id=\"") + id + "\"");
    ASSERT_FALSE(tag.empty()) << id;
    EXPECT_NE(tag.find("animation:pagx_repeatedFill_0 "), std::string::npos) << id;
  }
  EXPECT_EQ(CountOccurrences(html, "@keyframes "), static_cast<size_t>(1));
}

static std::string AnimationNameOfTag(const std::string& tag) {
  auto pos = tag.find("animation:");
  if (pos == std::string::npos) {
    return "";
  }
  pos += 10;
  auto end = tag.find(' ', pos);
  return end == std::string::npos ? "" : tag.substr(pos, end - pos);
}

static std::string KeyframesRuleNamed(const std::string& html, const std::string& name) {
  auto start = html.find("@keyframes " + name + " {\n");
  if (start == std::string::npos) {
    return "";
  }
  auto end = html.find("\n}", start);
  return end == std::string::npos ? "" : html.substr(start, end - start + 2);
}

CLI_TEST(PAGXHtmlTest, AnimationFillSharedByRectAndTextUsesPerTagKeyframes) {
  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html =
      LoadAndConvert(ProjectPath::Absolute(
                         "resources/pagx_to_html/animations/sharing/03_fill_on_rect_and_text.pagx"),
                     opts);
  ASSERT_FALSE(html.empty());

  auto rectTag = FindTagContaining(html, "id=\"sharedPainter\"");
  auto textTag = FindTagContaining(html, "id=\"sharedPainter__1\"");
  ASSERT_FALSE(rectTag.empty());
  ASSERT_FALSE(textTag.empty());
  EXPECT_EQ(CountOccurrences(html, "id=\"sharedPainter\""), static_cast<size_t>(1));
  EXPECT_EQ(rectTag.rfind("<div", 0), static_cast<size_t>(0));
  EXPECT_EQ(textTag.rfind("<span", 0), static_cast<size_t>(0));

  // A box paints the Fill as its background, while text paints it as the glyph color, so the two
  // tags need different keyframes even though they share one animated Fill.
  auto rectName = AnimationNameOfTag(rectTag);
  auto textName = AnimationNameOfTag(textTag);
  ASSERT_FALSE(rectName.empty());
  ASSERT_FALSE(textName.empty());
  EXPECT_NE(rectName, textName);
  auto rectRule = KeyframesRuleNamed(html, rectName);
  auto textRule = KeyframesRuleNamed(html, textName);
  EXPECT_NE(RuleStopAt(rectRule, "0%").find("background-color: #9A3412; }"), std::string::npos)
      << rectRule;
  EXPECT_NE(RuleStopAt(rectRule, "100%").find("background-color: #F97316; }"), std::string::npos)
      << rectRule;
  EXPECT_NE(RuleStopAt(textRule, "0%").find("color: #9A3412; }"), std::string::npos) << textRule;
  EXPECT_NE(textRule.find("100% { color: #F97316; }"), std::string::npos) << textRule;
  EXPECT_EQ(textRule.find("background-color"), std::string::npos) << textRule;
}

// Returns the keyframe stop line ("  <percent> { ...; }") of the animation attached to the tag that
// contains `idMarker`, or an empty string when the tag, its animation or the stop is missing.
// First whole `@keyframes` rule whose body mentions `needle`. Used where the tag carries a generated
// id: the rule is identified by what it says, not by a name the exporter is free to renumber.
static std::string FindRuleContaining(const std::string& html, const std::string& needle) {
  size_t pos = html.find("@keyframes ");
  while (pos != std::string::npos) {
    auto end = html.find("\n}\n", pos);
    if (end == std::string::npos) {
      break;
    }
    auto rule = html.substr(pos, end - pos);
    if (rule.find(needle) != std::string::npos) {
      return rule;
    }
    pos = html.find("@keyframes ", end);
  }
  return "";
}

// The stop at `percent` inside one rule, anchored at the line start: a `100% { ... }` line also
// contains the text `0% { ... }`, so a raw substring search can be satisfied by the wrong stop.
static std::string RuleStopAt(const std::string& rule, const std::string& percent) {
  auto start = rule.find("\n  " + percent + " { ");
  if (start == std::string::npos) {
    return "";
  }
  auto end = rule.find('\n', start + 1);
  return end == std::string::npos ? "" : rule.substr(start + 1, end - start - 1);
}

static std::string KeyframeStopOf(const std::string& html, const std::string& idMarker,
                                  const std::string& percent) {
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(FindTagContaining(html, idMarker)));
  auto start = rule.find("\n  " + percent + " { ");
  if (start == std::string::npos) {
    return "";
  }
  auto end = rule.find('\n', start + 1);
  return end == std::string::npos ? "" : rule.substr(start + 1, end - start - 1);
}

CLI_TEST(PAGXHtmlTest, RectangleCornerMaskAnimation) {
  for (const std::string type : {"alpha", "luminance", "contour"}) {
    SCOPED_TRACE(type);
    auto html = LoadXMLAndConvert(R"(<pagx width="100" height="100">
      <Layer id="m" width="100" height="100" visible="false">
        <Rectangle id="box" width="100" height="100"/>
        <Fill color="#FFFFFF" alpha="0.5"/>
      </Layer>
      <Layer width="100" height="100" mask="@m" maskType=")" +
                                  type + R"(">
        <Rectangle width="100" height="100"/><Fill color="#FF0000"/>
      </Layer>
      <Animations><Animation id="a" duration="60"><Object target="box">
        <Channel name="topLeftRadius" type="float">
          <Key time="0" value="0"/><Key time="60" value="30"/>
        </Channel>
      </Object></Animation></Animations>
    </pagx>)");
    const bool contour = type == "contour";
    auto begin = html.find(contour ? "<clipPath " : "<mask ");
    ASSERT_NE(begin, std::string::npos) << html;
    auto end = html.find(contour ? "</clipPath>" : "</mask>", begin);
    ASSERT_NE(end, std::string::npos);
    auto path = FindTagContaining(html.substr(begin, end - begin), "id=\"box\"");
    EXPECT_NE(path.find("<path"), std::string::npos) << html;
    EXPECT_FALSE(AnimationNameOfTag(path).empty());
    if (!contour) {
      EXPECT_NE(path.find("fill-opacity=\"0.5\""), std::string::npos) << path;
    }
    EXPECT_NE(KeyframeStopOf(html, "id=\"box\"", "0%").find("L0 0C0 0"), std::string::npos);
    EXPECT_NE(KeyframeStopOf(html, "id=\"box\"", "100%").find("L0 30C"), std::string::npos);
    EXPECT_EQ(html.find("Mnan"), std::string::npos);
  }
}

CLI_TEST(PAGXHtmlTest, RectangleCornerContourUsesLayoutBounds) {
  auto html = LoadXMLAndConvert(R"(<pagx width="100" height="100">
    <Layer id="m" width="100" height="100" visible="false">
      <Rectangle width="100" height="100" topLeftRadius="20"/><Fill color="#FFFFFF"/>
    </Layer>
    <Layer width="100" height="100" mask="@m" maskType="contour">
      <Rectangle width="100" height="100"/><Fill color="#FF0000"/>
    </Layer>
  </pagx>)",
                                {}, false);
  EXPECT_NE(html.find("M100 0L100 100L0 100L0 20C"), std::string::npos) << html;
  EXPECT_EQ(html.find("Mnan"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, ContourMaskUniformRoundnessUsesNativeScale) {
  auto html = LoadXMLAndConvert(R"(<pagx width="160" height="80">
    <Layer id="m" width="160" height="80" visible="false">
      <Rectangle width="160" height="80" roundness="100"/><Fill color="#FFFFFF"/>
    </Layer>
    <Layer width="160" height="80" mask="@m" maskType="contour">
      <Rectangle width="160" height="80"/><Fill color="#FF0000"/>
    </Layer>
  </pagx>)",
                                {}, false);
  EXPECT_NE(html.find("rx=\"40\""), std::string::npos) << html;
  EXPECT_EQ(html.find("rx=\"100\""), std::string::npos) << html;
}

CLI_TEST(PAGXHtmlTest, RectangleCornerStrokeClampsAfterInterpolation) {
  auto html = LoadXMLAndConvert(R"(<pagx width="100" height="100">
    <Layer width="100" height="100">
      <Rectangle id="box" position="50,50" size="100,100"/><Stroke color="#000000" width="4"/>
    </Layer>
    <Animations><Animation id="a" duration="120"><Object target="box">
      <Channel name="topLeftRadius" type="float">
        <Key time="0" value="0" interpolation="linear"/>
        <Key time="60" value="200" interpolation="linear"/><Key time="120" value="0"/>
      </Channel>
    </Object></Animation></Animations>
  </pagx>)");
  for (auto percent : {"25%", "50%", "75%"}) {
    auto stop = KeyframeStopOf(html, "id=\"box\"", percent);
    EXPECT_NE(stop.find("L0 100C0 44.7715"), std::string::npos) << html;
  }
  EXPECT_EQ(KeyframeStopOf(html, "id=\"box\"", "12.5%"), "");
}

CLI_TEST(PAGXHtmlTest, RectangleCornerMaskEasingAndHold) {
  auto html = LoadXMLAndConvert(R"(<pagx width="120" height="120">
    <Layer id="m" visible="false">
      <Group position="10,10">
        <Rectangle id="box" position="50,50" size="100,100"/>
      </Group>
      <Fill color="#FFFFFF"/>
    </Layer>
    <Layer width="120" height="120" mask="@m" maskType="contour">
      <Rectangle width="120" height="120"/><Fill color="#FF0000"/>
    </Layer>
    <Animations><Animation id="a" duration="120"><Object target="box">
      <Channel name="topLeftRadius" type="float">
        <Key time="0" value="0" interpolation="bezier" bezierOut="0.42,0"/>
        <Key time="60" value="240" bezierIn="0.58,1" interpolation="hold"/>
        <Key time="120" value="0"/>
      </Channel>
    </Object></Animation></Animations>
  </pagx>)");
  auto box = FindTagContaining(html, "id=\"box\"");
  EXPECT_NE(box.find("transform="), std::string::npos) << html;
  EXPECT_EQ(KeyframeStopOf(html, "id=\"box\"", "0%").find("cubic-bezier"), std::string::npos);
  EXPECT_NE(KeyframeStopOf(html, "id=\"box\"", "25%").find("L0 100C0 44.7715"), std::string::npos);
  EXPECT_NE(KeyframeStopOf(html, "id=\"box\"", "50%").find("steps(1, end)"), std::string::npos);
  EXPECT_TRUE(KeyframeStopOf(html, "id=\"box\"", "75%").empty());
  EXPECT_NE(KeyframeStopOf(html, "id=\"box\"", "100%").find("L0 0C0 0"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, RectangleCornerGrowsWithAnimatedHeight) {
  auto html = LoadXMLAndConvert(R"(<pagx width="100" height="200">
    <Layer width="100" height="200">
      <Rectangle id="box" position="50,100" size="100,20" topLeftRadius="80"/>
      <Fill color="#000000"/>
    </Layer>
    <Animations><Animation id="a" duration="60"><Object target="box">
      <Channel name="size.height" type="float">
        <Key time="0" value="20"/><Key time="60" value="200"/>
      </Channel>
    </Object></Animation></Animations>
  </pagx>)");
  auto box = FindTagContaining(html, "id=\"box\"");
  EXPECT_NE(box.find("border-radius:80px 0 0 0"), std::string::npos) << html;
  EXPECT_NE(KeyframeStopOf(html, "id=\"box\"", "100%").find("height: 200px"), std::string::npos);
}

// miterLimit only affects the outline of a sharp join, and CSS exposes it as an animatable
// presentation property, so the frame can carry it directly.
CLI_TEST(PAGXHtmlTest, AnimationStrokeMiterLimitIsEmitted) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Polystar position="160,100" type="star" pointCount="5" outerRadius="60" innerRadius="24"
                rotation="-90"/>
      <Stroke id="miterStroke" color="#0E7490" width="14" join="miter" miterLimit="1"/>
    </Layer>
    <Animations>
      <Animation id="miterGrow" duration="60" frameRate="60" loop="once">
        <Object target="miterStroke">
          <Channel name="miterLimit" type="float">
            <Key time="0" value="1" interpolation="linear"/>
            <Key time="60" value="20" interpolation="linear"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto rule =
      KeyframesRuleNamed(html, AnimationNameOfTag(FindTagContaining(html, "id=\"miterStroke\"")));
  ASSERT_FALSE(rule.empty()) << html;
  EXPECT_NE(rule.find("stroke-miterlimit: 1;"), std::string::npos) << rule;
  EXPECT_NE(rule.find("stroke-miterlimit: 20;"), std::string::npos) << rule;
}

// A DropShadowStyle on a box shape is painted by its own blurred div, so offsetX/offsetY/spread/color
// are plain CSS on that div; an InnerShadowStyle is an SVG filter, where only the feFlood colour can
// animate.
CLI_TEST(PAGXHtmlTest, AnimationShadowStyleKeyframes) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle position="90,100" size="110,90" roundness="14"/>
      <Fill color="#FFFFFF"/>
      <DropShadowStyle id="shadowA" offsetX="0" offsetY="16" blurX="12" blurY="12" color="#1E1B4B80"
                       spread="0"/>
    </Layer>
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle position="230,100" size="110,90" roundness="14"/>
      <Fill color="#E0E7FF"/>
      <InnerShadowStyle id="innerB" offsetX="0" offsetY="6" blurX="10" blurY="10" color="#1E1B4B"/>
    </Layer>
    <Animations>
      <Animation id="styleMix" duration="60" frameRate="60" loop="once">
        <Object target="shadowA">
          <Channel name="spread" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="18"/>
          </Channel>
          <Channel name="offsetX" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="26"/>
          </Channel>
          <Channel name="color" type="color">
            <Key time="0" value="#1E1B4B80" interpolation="linear"/>
            <Key time="60" value="#B4530980"/>
          </Channel>
        </Object>
        <Object target="innerB">
          <Channel name="color" type="color">
            <Key time="0" value="#1E1B4B" interpolation="linear"/>
            <Key time="60" value="#F59E0B"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // The drop shadow div carries the box channels: offset moves it, spread grows it on every side.
  // Its id is generated per export, so the rule is found by the values it carries instead.
  auto shadowRule = FindRuleContaining(html, "left: 35px");
  ASSERT_FALSE(shadowRule.empty()) << html;
  EXPECT_NE(shadowRule.find("left: 35px"), std::string::npos) << shadowRule;
  EXPECT_NE(shadowRule.find("width: 146px"), std::string::npos) << shadowRule;
  EXPECT_NE(shadowRule.find("background-color:"), std::string::npos) << shadowRule;
  // The inner shadow's colour is a CSS property on its feFlood element.
  auto floodTag = FindTagContaining(html, "<feFlood");
  ASSERT_FALSE(floodTag.empty()) << html;
  auto floodRule = KeyframesRuleNamed(html, AnimationNameOfTag(floodTag));
  ASSERT_FALSE(floodRule.empty()) << html;
  EXPECT_NE(floodRule.find("flood-color:"), std::string::npos) << floodRule;
}

CLI_TEST(PAGXHtmlTest, AnimationShadowStyleKeepsPerCornerRadii) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="L" width="200" height="200">
      <Rectangle position="100,100" size="110,90" topLeftRadius="4" topRightRadius="20"
                 bottomRightRadius="10" bottomLeftRadius="0"/>
      <Fill color="#FFFFFF"/>
      <DropShadowStyle id="shadowA" offsetX="0" offsetY="16" blurX="12" blurY="12"
                       color="#1E1B4B80" spread="0"/>
    </Layer>
    <Animations>
      <Animation id="a" duration="60" frameRate="60" loop="once">
        <Object target="shadowA">
          <Channel name="spread" type="float">
            <Key time="0" value="0" interpolation="linear"/><Key time="60" value="18"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("border-radius: 4px 20px 10px 0px;"), std::string::npos) << html;
  EXPECT_NE(html.find("border-radius: 22px 38px 28px 18px;"), std::string::npos) << html;
}

// A TextModifier channel moves every glyph it reaches, so each glyph gets its own rule - the same
// fan-out an animated RangeSelector uses - with the modifier value scaled by that glyph's factor.
CLI_TEST(PAGXHtmlTest, AnimationTextModifierStroke) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Text text="AB" fontFamily="Arial" fontStyle="Bold" fontSize="48" position="60,120"/>
      <TextModifier id="strokeMod" strokeColor="#0E7490" strokeWidth="1.5">
        <RangeSelector id="strokeSel" start="0" end="1" offset="0" unit="percentage"
                       shape="rampUp" easeIn="0" easeOut="0" weight="1"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Animations>
      <Animation id="strokeMix" duration="60" frameRate="60" loop="once">
        <Object target="strokeMod">
          <Channel name="rotation" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="8"/>
          </Channel>
          <Channel name="strokeWidth" type="float">
            <Key time="0" value="1.5" interpolation="linear"/>
            <Key time="60" value="3"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // One rule per glyph, each carrying the modified pose.
  EXPECT_EQ(CountOccurrences(html, "@keyframes "), 2u) << html;
  EXPECT_NE(html.find("id=\"strokeMod_g0\""), std::string::npos) << html;
  EXPECT_NE(html.find("id=\"strokeMod_g1\""), std::string::npos) << html;
  EXPECT_NE(html.find("rotate("), std::string::npos) << html;
  // A modifier only modulates a stroke the text already has: this document declares no <Stroke>,
  // and the runtime paints nothing for these two channels, so the export must stay inert. It used
  // to emit `stroke`/`stroke-width` from the modifier alone - an outline the reference does not
  // have (composite/15 measured 0.9559 until this was fixed).
  EXPECT_EQ(html.find("stroke:"), std::string::npos) << html;
  EXPECT_EQ(html.find("stroke-width:"), std::string::npos) << html;
  EXPECT_EQ(html.find("-webkit-text-stroke"), std::string::npos) << html;
}

CLI_TEST(PAGXHtmlTest, AnimationTextModifierStrokeNeedsTheTextStroke) {
  // Same document plus the painter the runtime needs: now the modifier's colour and width must
  // reach the glyphs, mixed against the text's own stroke by the selector factor.
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Text text="AB" fontFamily="Arial" fontStyle="Bold" fontSize="48" position="60,120"/>
      <TextModifier id="strokeMod" strokeColor="#0E7490" strokeWidth="1.5">
        <RangeSelector id="strokeSel" start="0" end="1" offset="0" unit="percentage"
                       shape="rampUp" easeIn="0" easeOut="0" weight="1"/>
      </TextModifier>
      <Fill color="#BE123C"/>
      <Stroke color="#1E1B4B" width="2"/>
    </Layer>
    <Animations>
      <Animation id="strokeMix" duration="60" frameRate="60" loop="once">
        <Object target="strokeMod">
          <Channel name="strokeWidth" type="float">
            <Key time="0" value="1.5" interpolation="linear"/>
            <Key time="60" value="3"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"strokeMod_g0\"");
  ASSERT_FALSE(tag.empty()) << html;
  // Both the colour and the width mix towards the modifier by the glyph factor (0.25 for the first
  // glyph): #1E1B4B towards the modifier's stroke colour is #1A315C, and the 2px painter becomes
  // 1.875px, then reaches 3px at the end. The SVG route used to keep the painter's colour, which
  // made a fully covered selector draw the authored outline instead of the modifier's.
  EXPECT_NE(tag.find("stroke=\"#1A315C\""), std::string::npos) << tag;
  auto first = KeyframeStopOf(html, "id=\"strokeMod_g0\"", "0%");
  ASSERT_FALSE(first.empty()) << html;
  EXPECT_NE(first.find("stroke-width: 1.875px"), std::string::npos) << first;
}

// One CSS stop carries one timing function for every property in its rule, so a bezier-eased
// opacity and a linear translation cannot share a rule. They are emitted as two rules with disjoint
// properties and one comma-separated animation list, which keeps both curves exact - no sampling.
CLI_TEST(PAGXHtmlTest, AnimationMixedEasingSplitsTheRule) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="splitBox" x="40" y="60" width="80" height="80">
      <Polystar type="polygon" pointCount="8" outerRadius="42" position="40,40"/>
      <Fill color="#475569"/>
    </Layer>
    <Animations>
      <Animation id="splitChannels" duration="60" frameRate="60" loop="once">
        <Object target="splitBox">
          <Channel name="alpha" type="float">
            <Key time="0" value="0.2" interpolation="bezier" bezierOut="0.42,0"/>
            <Key time="60" value="1" bezierIn="0.58,1"/>
          </Channel>
          <Channel name="x" type="float">
            <Key time="0" value="40" interpolation="linear"/>
            <Key time="30" value="160" interpolation="linear"/>
            <Key time="60" value="240" interpolation="linear"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"splitBox\"");
  ASSERT_FALSE(tag.empty()) << html;
  // Two rules, one per property group.
  EXPECT_EQ(CountOccurrences(html, "@keyframes "), 2u) << html;
  auto declPos = tag.find("animation:");
  ASSERT_NE(declPos, std::string::npos) << tag;
  auto declEnd = tag.find_first_of(";\"", declPos);
  std::string decl =
      tag.substr(declPos, declEnd == std::string::npos ? std::string::npos : declEnd - declPos);
  // One comma-separated list of linear shorthands: each rule declares the curve of its own segments
  // on the stops, so the two groups need not agree on one rule-wide easing.
  EXPECT_EQ(CountOccurrences(decl, ", pagx_"), 1u) << decl;
  EXPECT_EQ(decl.find("cubic-bezier"), std::string::npos) << decl;
  EXPECT_EQ(CountOccurrences(decl, "linear"), 2u) << decl;
  // The alpha rule keeps its curve on the stop that starts the eased segment.
  auto alphaStop = KeyframeStopOf(html, "id=\"splitBox\"", "0%");
  ASSERT_FALSE(alphaStop.empty()) << html;
  EXPECT_NE(alphaStop.find("animation-timing-function: cubic-bezier(0.42, 0, 0.58, 1)"),
            std::string::npos)
      << alphaStop;
  // The opacity rule needs only the alpha keys, and the transform rule keeps x's own three keys:
  // nothing is sampled.
  EXPECT_EQ(CountOccurrences(html, "opacity:"), 2u) << html;
  EXPECT_EQ(CountOccurrences(html, "translate(120px, 0px)"), 1u) << html;
}

// A RangeSelector `start` channel moves which glyphs the TextModifier reaches, so every glyph gets
// its own rule. With linear keys the rampUp factor of a glyph is a rational function of time, so
// each monotonic piece is one stop pair with a fitted cubic-bezier instead of per-frame stops.
CLI_TEST(PAGXHtmlTest, AnimationRangeSelectorStartFansOutToGlyphs) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Text text="WAVE" fontFamily="Arial" fontStyle="Bold" fontSize="56" position="70,120"
            letterSpacing="0"/>
      <TextModifier id="waveModifier" position="0,-18">
        <RangeSelector id="waveSelector" start="0" end="1" offset="0" unit="percentage"
                       shape="rampUp"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Animations>
      <Animation id="waveSpread" duration="60" frameRate="60" loop="once">
        <Object target="waveSelector">
          <Channel name="start" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(CountOccurrences(html, "@keyframes "), 4u) << html;
  // Glyphs are drawn at the shaper's positions; outline rasterization keeps them on PAGX's pixels.
  EXPECT_NE(html.find("text-rendering:geometricPrecision"), std::string::npos) << html;
  for (int i = 0; i < 4; ++i) {
    auto tag = FindTagContaining(html, "id=\"waveSelector_g" + std::to_string(i) + "\"");
    ASSERT_FALSE(tag.empty()) << i << html;
    EXPECT_EQ(tag.rfind("<text", 0), static_cast<size_t>(0)) << tag;
    // The <text> has no style of its own, so weaving adds a new attribute after the last one; it
    // must not land inside the transform attribute's quotes.
    EXPECT_NE(tag.find("\" style=\"animation:"), std::string::npos) << tag;
  }
  // E (center 0.875) starts at the full modifier offset times its factor and reaches the baseline
  // when start passes its center, at 87.5% of the timeline.
  auto rule = KeyframesRuleNamed(
      html, AnimationNameOfTag(FindTagContaining(html, "id=\"waveSelector_g3\"")));
  ASSERT_FALSE(rule.empty()) << html;
  EXPECT_NE(RuleStopAt(rule, "0%")
                .find("transform: translate(123.4023px, 50px) translate(0px, -15.75px)"),
            std::string::npos)
      << rule;
  EXPECT_NE(rule.find("cubic-bezier("), std::string::npos) << rule;
  EXPECT_NE(rule.find("87.5% { transform: translate(123.4023px, 50px) translate(0px, 0px)"),
            std::string::npos)
      << rule;
  // Far fewer stops than frames: the curve is encoded by the easing, not sampled.
  EXPECT_LE(CountOccurrences(rule, "transform:"), 5u) << rule;
}

CLI_TEST(PAGXHtmlTest, AnimatedFontFamilyIsEscapedLikeTheStaticPath) {
  // A font name may contain a quote, and an untrusted one may try to close the CSS string or the
  // `<style>` raw-text element. The static path escapes both; the animated path used to splice the
  // value in raw.
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Text id="txt" text="AB" fontFamily="Arial" fontStyle="Bold" fontSize="64"
            position="60,130"/>
      <Fill color="#BE123C"/>
    </Layer>
    <Animations>
      <Animation id="face" duration="60" frameRate="60" loop="once">
        <Object target="txt">
          <Channel name="fontFamily" type="string">
            <Key time="0" value="Arial" interpolation="linear"/>
            <Key time="60" value="O'Brien&lt;/style&gt;&lt;script&gt;"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // The quote is escaped, and the characters that could leave the CSS string or the style element
  // are stripped rather than emitted.
  EXPECT_NE(html.find("O\\'Brien"), std::string::npos) << html;
  // The payload closes <style> itself, so a check confined to the first style body would pass while
  // the script sits right after it. The whole document has to stay script-free.
  EXPECT_EQ(html.find("<script"), std::string::npos) << html;
  EXPECT_EQ(CountOccurrences(html, "<style>"), CountOccurrences(html, "</style>")) << html;
}

// An authored id reaches the markup escaped, so the weaver has to unescape what it reads back: an
// id containing `&` used to look like it belonged to no element and the animation detached from it.
CLI_TEST(PAGXHtmlTest, AnimationTargetIdIsUnescapedWhenReadBack) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="rock&amp;roll" left="0" top="0" width="120" height="80">
      <Rectangle position="60,40" size="120,80"/>
      <Fill color="#BE123C"/>
    </Layer>
    <Animations>
      <Animation id="slide" duration="60" frameRate="60" loop="once">
        <Object target="rock&amp;roll">
          <Channel name="x" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="80"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // The attribute keeps the escaped spelling; the rule has to reach it anyway.
  EXPECT_NE(html.find("id=\"rock&amp;roll\""), std::string::npos) << html;
  EXPECT_NE(html.find("@keyframes"), std::string::npos) << html;
  auto tag = FindTagContaining(html, "id=\"rock&amp;roll\"");
  ASSERT_FALSE(tag.empty()) << html;
  EXPECT_FALSE(AnimationNameOfTag(tag).empty()) << tag;
}

// The mask geometry used to be targeted by a `#<id>` selector built from the authored Path id, so a
// crafted id could close the <style> element. The tag carries a generated id and the declaration is
// inline now, which keeps every character of the authored id out of the stylesheet.
CLI_TEST(PAGXHtmlTest, AnimatedMaskPathIdNeverReachesTheStylesheet) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Layer id="softMask" visible="false">
        <Path id="x&lt;/style&gt;&lt;script&gt;alert(1)&lt;/script&gt;"
              data="M 40 20 L 280 20 L 280 180 L 40 180 Z"/>
        <Fill>
          <LinearGradient startPoint="0.6,0.5" endPoint="1,0.5">
            <ColorStop offset="0" color="#FFFFFFFF"/>
            <ColorStop offset="1" color="#FFFFFF00"/>
          </LinearGradient>
        </Fill>
      </Layer>
      <Layer mask="@softMask" maskType="alpha">
        <Rectangle position="160,100" size="240,160"/>
        <Fill color="#2563EB"/>
      </Layer>
    </Layer>
    <Animations>
      <Animation id="softSlide" duration="60" frameRate="60" loop="loop">
        <Object target="x&lt;/style&gt;&lt;script&gt;alert(1)&lt;/script&gt;">
          <Channel name="point1.x" type="float">
            <Key time="0" value="260" interpolation="linear"/>
            <Key time="60" value="40"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("mask-type:alpha"), std::string::npos) << html;
  EXPECT_EQ(html.find("alert(1)"), std::string::npos) << html;
  EXPECT_EQ(html.find("<script"), std::string::npos) << html;
  EXPECT_EQ(CountOccurrences(html, "<style>"), CountOccurrences(html, "</style>")) << html;
  // The mask path still animates, so the id is unused rather than merely dropped.
  auto maskPathTag = FindTagContaining(html, "d=\"M40 20L280 20L280 180L40 180Z\"");
  ASSERT_FALSE(maskPathTag.empty()) << html;
  EXPECT_FALSE(AnimationNameOfTag(maskPathTag).empty()) << maskPathTag;
}

CLI_TEST(PAGXHtmlTest, UnreachableTailKeyDoesNotDriveTheSampling) {
  // A tail key far beyond the animation's duration is legal and only acts as an interpolation
  // target, but the roundness sampling used to walk from the first key to the last one: this
  // document asked for 250 million stops before the playable window was applied.
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Polystar id="star" position="160,100" pointCount="5" outerRadius="60" innerRadius="30"
                outerRoundness="0"/>
      <Fill color="#BE123C"/>
    </Layer>
    <Animations>
      <Animation id="bend" duration="60" frameRate="60" loop="once">
        <Object target="star">
          <Channel name="outerRoundness" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="1000000000" value="1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // Sampling is bounded by the 60-frame window (every 4 frames) plus the key stops.
  auto stopCount = CountOccurrences(html, "% { transform:");
  EXPECT_GT(stopCount, 0u) << html;
  EXPECT_LT(stopCount, 32u) << html;
}

// A Polystar's channels all rewrite the outline, and the runtime floors pointCount (5.1 and 5.9 draw
// the same polygon). The frame rebuilds `d` from the evaluated values instead of animating a
// transform, and the bundle is sampled every few frames because CSS walks the two path() strings
// point by point rather than rotating them.
CLI_TEST(PAGXHtmlTest, AnimationPolystarRebuildsOutlinePerFrame) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Polystar id="star" position="160,100" type="polygon" pointCount="5" outerRadius="80"
                rotation="-90"/>
      <Fill color="#B45309"/>
    </Layer>
    <Animations>
      <Animation id="grow" duration="60" frameRate="60" loop="once">
        <Object target="star">
          <Channel name="pointCount" type="float">
            <Key time="0" value="5" interpolation="linear"/>
            <Key time="60" value="9"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"star\"");
  ASSERT_FALSE(tag.empty()) << html;
  // The outline moves, so it has to be an inline <path> the keyframes can rewrite.
  EXPECT_EQ(tag.rfind("<path", 0), static_cast<size_t>(0)) << tag;
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(tag));
  ASSERT_FALSE(rule.empty()) << html;
  auto first = KeyframeStopOf(html, "id=\"star\"", "0%");
  auto last = KeyframeStopOf(html, "id=\"star\"", "100%");
  ASSERT_FALSE(first.empty()) << rule;
  ASSERT_FALSE(last.empty()) << rule;
  EXPECT_NE(first.find("d: path("), std::string::npos) << first;
  EXPECT_NE(last.find("d: path("), std::string::npos) << last;
  // Nine points instead of five: the command list itself grows.
  size_t firstSegments =
      std::count(first.begin(), first.end(), 'L') + std::count(first.begin(), first.end(), 'C');
  size_t lastSegments =
      std::count(last.begin(), last.end(), 'L') + std::count(last.begin(), last.end(), 'C');
  EXPECT_LT(firstSegments, lastSegments) << first << last;
}

// A Layer position channel and a pose channel share one transform list: the frame folds the authored
// x/y into the chain and drops left/top, so emitting only the position delta would lose both the base
// position and the rotation.
CLI_TEST(PAGXHtmlTest, AnimationLayerPositionAndPoseShareOneTransform) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="bar" x="120" y="80" width="90" height="40" anchor="45,20">
      <Rectangle position="45,20" size="90,40"/>
      <Fill color="#0E7490"/>
    </Layer>
    <Animations>
      <Animation id="a" duration="60" frameRate="60" loop="once">
        <Object target="bar">
          <Channel name="x" type="float">
            <Key time="0" value="120" interpolation="linear"/>
            <Key time="60" value="200"/>
          </Channel>
          <Channel name="rotation.z" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="40"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"bar\"");
  ASSERT_FALSE(tag.empty()) << html;
  // left/top would double-count the translation once the chain carries it.
  EXPECT_EQ(tag.find("left:"), std::string::npos) << tag;
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(tag));
  ASSERT_FALSE(rule.empty()) << html;
  auto first = KeyframeStopOf(html, "id=\"bar\"", "0%");
  auto last = KeyframeStopOf(html, "id=\"bar\"", "100%");
  ASSERT_FALSE(first.empty()) << rule;
  ASSERT_FALSE(last.empty()) << rule;
  // Absolute position from the channel, not a delta.
  EXPECT_NE(first.find("translate(120px, 80px)"), std::string::npos) << first;
  EXPECT_NE(last.find("translate(200px, 80px)"), std::string::npos) << last;
  EXPECT_NE(last.find("rotate(40deg)"), std::string::npos) << last;
}

// A Rectangle's geometry channel and a RoundCorner radius land on the same div: the radius is CSS
// border-radius, so neither channel has to take the tag over from the other.
CLI_TEST(PAGXHtmlTest, AnimationShapeGeometryAndRoundCornerShareOneTag) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle id="card" position="160,100" size="120,80" roundness="0"/>
      <RoundCorner id="corner" radius="0"/>
      <Fill color="#9333EA"/>
    </Layer>
    <Animations>
      <Animation id="a" duration="60" frameRate="60" loop="once">
        <Object target="card">
          <Channel name="size.width" type="float">
            <Key time="0" value="120" interpolation="linear"/>
            <Key time="60" value="200"/>
          </Channel>
        </Object>
        <Object target="corner">
          <Channel name="radius" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="24"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"corner\"");
  ASSERT_FALSE(tag.empty()) << html;
  // A div with border-radius, not an inline <path> the width channel cannot join.
  EXPECT_EQ(tag.rfind("<path", 0), std::string::npos) << tag;
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(tag));
  ASSERT_FALSE(rule.empty()) << html;
  auto last = KeyframeStopOf(html, "id=\"corner\"", "100%");
  ASSERT_FALSE(last.empty()) << rule;
  // Both channels appear in the end stop: the width grew and the corner rounded.
  EXPECT_NE(last.find("width: 200px"), std::string::npos) << last;
  EXPECT_NE(last.find("border-radius: 24px"), std::string::npos) << last;
}

// Two static forms are frozen behind the single animation gate: a TextBox container carries its group
// matrix only for the animated export, and a TrimPath written after the painter only trims there.
// Both are corrections the animation frames build on, so they wait for a static baseline of their own.
static std::string TextBoxShapeXml(bool animated) {
  return std::string(R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle left="0" right="0" top="0" bottom="0"/>
      <Fill color="#F8FAFC"/>
    </Layer>
    <Layer left="0" right="0" top="0" bottom="0">
      <TextBox id="box" left="40" top="40" width="120" height="40" rotation="20">
        <Text text="AB" fontFamily="Arial" fontSize="20"/>
        <Fill color="#1D4ED8"/>
      </TextBox>
    </Layer>)") +
         (animated ? R"(
    <Animations>
      <Animation id="move" duration="60" frameRate="60" loop="once">
        <Object target="box">
          <Channel name="position.x" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="40"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>)"
                   : "") +
         "\n  </pagx>";
}

static std::string TrimPathAfterPainterXml(bool animated) {
  return std::string(R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle position="160,100" size="200,120"/>
      <Stroke id="outline" color="#0E7490" width="6"/>
      <TrimPath start="0" end="0.5"/>
    </Layer>)") +
         (animated ? R"(
    <Animations>
      <Animation id="tint" duration="60" frameRate="60" loop="once">
        <Object target="outline">
          <Channel name="color" type="color">
            <Key time="0" value="#0E7490" interpolation="linear"/>
            <Key time="60" value="#B91C1C"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>)"
                   : "") +
         "\n  </pagx>";
}

CLI_TEST(PAGXHtmlTest, StaticFormsStayFrozenWhileTheAnimationGateIsOpen) {

  pagx::HTMLExportOptions staticOptions;
  staticOptions.extractStyleSheet = false;
  auto staticHtml = LoadXMLAndConvert(TextBoxShapeXml(false), staticOptions);
  ASSERT_FALSE(staticHtml.empty());
  auto staticTag = FindTagContaining(staticHtml, "width:120px;height:40px");
  ASSERT_FALSE(staticTag.empty()) << staticHtml;
  EXPECT_EQ(staticTag.find("transform:"), std::string::npos) << staticTag;

  pagx::HTMLExportOptions animatedOptions;
  animatedOptions.extractStyleSheet = false;
  auto animatedHtml = LoadXMLAndConvert(TextBoxShapeXml(true), animatedOptions);
  ASSERT_FALSE(animatedHtml.empty());
  auto animatedTag = FindTagContaining(animatedHtml, "width:120px;height:40px");
  ASSERT_FALSE(animatedTag.empty()) << animatedHtml;
  EXPECT_NE(animatedTag.find("rotate(20deg)"), std::string::npos) << animatedTag;

  // A static trim keeps its positional rule when only the stroke color is animated.
  auto staticTrim = LoadXMLAndConvert(TrimPathAfterPainterXml(false), staticOptions);
  ASSERT_FALSE(staticTrim.empty());
  EXPECT_EQ(staticTrim.find("stroke-dasharray"), std::string::npos) << staticTrim;
  auto animatedTrim = LoadXMLAndConvert(TrimPathAfterPainterXml(true), animatedOptions);
  ASSERT_FALSE(animatedTrim.empty());
  EXPECT_EQ(animatedTrim.find("stroke-dasharray"), std::string::npos) << animatedTrim;
}

// A non-zero authored radius bakes a rounded outline into the static path, so the tag is a <path>
// and `border-radius` has no effect on it: the radius animation has to keep rewriting `d`.
CLI_TEST(PAGXHtmlTest, AnimationRoundCornerOnBakedPathKeepsRebuildingD) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle id="card" position="160,100" size="120,80"/>
      <RoundCorner id="corner" radius="8"/>
      <Fill color="#9333EA"/>
    </Layer>
    <Animations>
      <Animation id="a" duration="60" frameRate="60" loop="once">
        <Object target="corner">
          <Channel name="radius" type="float">
            <Key time="0" value="8" interpolation="linear"/>
            <Key time="60" value="30"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"corner\"");
  ASSERT_FALSE(tag.empty()) << html;
  ASSERT_NE(tag.rfind("<path", 0), std::string::npos) << tag;
  auto first = KeyframeStopOf(html, "id=\"corner\"", "0%");
  auto last = KeyframeStopOf(html, "id=\"corner\"", "100%");
  ASSERT_FALSE(first.empty()) << html;
  ASSERT_FALSE(last.empty()) << html;
  EXPECT_NE(first.find("d: path("), std::string::npos) << first;
  EXPECT_NE(last.find("d: path("), std::string::npos) << last;
  EXPECT_NE(first, last) << first << last;
}

// The runtime's corner effect only rounds sharp joins, so a box that already carries an authored
// roundness keeps that radius instead of adding the animated one on top.
CLI_TEST(PAGXHtmlTest, AnimationRoundCornerDoesNotAddToAnAuthoredRoundness) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle id="card" position="160,100" size="120,80" roundness="10"/>
      <RoundCorner id="corner" radius="0"/>
      <Fill color="#9333EA"/>
    </Layer>
    <Animations>
      <Animation id="a" duration="60" frameRate="60" loop="once">
        <Object target="corner">
          <Channel name="radius" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="16"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto last = KeyframeStopOf(html, "id=\"corner\"", "100%");
  ASSERT_FALSE(last.empty()) << html;
  EXPECT_NE(last.find("border-radius: 10px"), std::string::npos) << last;
}

// A matrix channel is emitted as a function list rather than matrix(): the browser's own
// decomposition disagrees with the runtime for a reflection, and it refuses to interpolate at all
// when an endpoint is singular.
CLI_TEST(PAGXHtmlTest, AnimationMatrixChannelEmitsDecomposedFunctions) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/layer/04e_matrix_reflection.pagx"),
      options);
  ASSERT_FALSE(html.empty());
  // The mirror decomposes to a half turn plus a negative Y scale, which is what the runtime mixes.
  EXPECT_NE(html.find("rotate(180deg)"), std::string::npos) << html;
  EXPECT_NE(html.find("scale(1, -1)"), std::string::npos) << html;
  EXPECT_EQ(html.find("matrix("), std::string::npos) << html;
}

// Stops carry one continuous angle: a turn past +/-180 degrees keeps accumulating instead of
// unwinding between stops.
CLI_TEST(PAGXHtmlTest, AnimationMatrixAnglesAccumulateAcrossStops) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/layer/04f_matrix_multi_turn.pagx"),
      options);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("rotate(170deg)"), std::string::npos) << html;
  EXPECT_NE(html.find("rotate(340deg)"), std::string::npos) << html;
  EXPECT_NE(html.find("rotate(510deg)"), std::string::npos) << html;
  EXPECT_EQ(html.find("rotate(-20deg)"), std::string::npos) << html;
}

// A fixed-point channel spells the pivot into every stop, so the rotation happens in place instead
// of the translation being interpolated along a chord.
CLI_TEST(PAGXHtmlTest, AnimationMatrixPivotChannelKeepsItsPivot) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/animations/layer/"
                                                   "04d_matrix_pivot_interpolation.pagx"),
                             options);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("translate(160px, 100px) rotate(0deg)"), std::string::npos) << html;
  EXPECT_NE(html.find("translate(-160px, -100px)"), std::string::npos) << html;
}

// A key that merely has no fixed point is not the identity pose: a pure translation still has to
// reach the last stop, or the pivot chain would spell it as the identity and drop the movement.
CLI_TEST(PAGXHtmlTest, AnimationMatrixPivotDoesNotSwallowATranslation) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/animations/layer/"
                                                   "04g_matrix_pivot_then_translate.pagx"),
                             options);
  ASSERT_FALSE(html.empty());
  // The segment has no shared fixed point, so both stops carry their own decomposed translation.
  EXPECT_NE(html.find("translate(60px, 0px)"), std::string::npos) << html;
  EXPECT_EQ(html.find("translate(-100px, -100px)"), std::string::npos) << html;
}

// An anchor channel is the pivot of a matrix pose, not a second pose: keeping it beside the matrix
// has to conjugate the matrix by the animated anchor instead of replacing the whole transform.
CLI_TEST(PAGXHtmlTest, AnimationMatrixChannelKeepsItsAnimatedAnchor) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/animations/layer/"
                                                   "18_matrix_with_anchor_channel.pagx"),
                             options);
  ASSERT_FALSE(html.empty());
  auto last = KeyframeStopOf(html, "id=\"anchorPivot\"", "100%");
  ASSERT_FALSE(last.empty()) << html;
  // Quarter turn about the box centre, which is where the anchor channel moved the pivot to.
  EXPECT_NE(last.find("rotate(90deg)"), std::string::npos) << last;
  EXPECT_NE(last.find("translate(45px, 30px)"), std::string::npos) << last;
  EXPECT_NE(last.find("translate(-45px, -30px)"), std::string::npos) << last;
}

// The layer anchor is a conjugation of the interpolated matrix, so it has to stay outside the
// body: baking it into the endpoint translations drags a rotation's centre along a chord.
CLI_TEST(PAGXHtmlTest, AnimationMatrixAnchorStaysOutsideTheInterpolation) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/animations/layer/"
                                                   "04i_matrix_rotation_with_anchor.pagx"),
                             options);
  ASSERT_FALSE(html.empty());
  auto last = KeyframeStopOf(html, "id=\"anchorSpin\"", "100%");
  ASSERT_FALSE(last.empty()) << html;
  // Anchor (100, 100) around a quarter turn about the origin: the chain keeps the anchor explicit.
  EXPECT_NE(last.find("rotate(90deg)"), std::string::npos) << last;
  EXPECT_NE(last.find("translate(100px, 100px)"), std::string::npos) << last;
  EXPECT_NE(last.find("translate(-100px, -100px)"), std::string::npos) << last;
}

// An exact half turn keeps the sign the raw pair gives it: the direction comes from the raw angles,
// and only then accumulates, so the emitted stops run 180 / 270 / 450 instead of unwinding.
CLI_TEST(PAGXHtmlTest, AnimationMatrixHalfTurnKeepsTheRuntimeDirection) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/animations/layer/"
                                                   "04j_matrix_half_turn_direction.pagx"),
                             options);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("rotate(180deg)"), std::string::npos) << html;
  EXPECT_NE(html.find("rotate(270deg)"), std::string::npos) << html;
  EXPECT_NE(html.find("rotate(450deg)"), std::string::npos) << html;
}

// The runtime picks the pivot per key pair, but one CSS rule carries one chain. When two segments
// turn about different centres the rule keeps the linear translation and the stops stay exact; the
// per-segment case is a documented support boundary, not something to fix with extra stops.
CLI_TEST(PAGXHtmlTest, AnimationMatrixMixedPivotSegmentsFallBackToLinear) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="twoPivots" x="0" y="0" width="320" height="200">
      <Rectangle position="160,100" size="100,36"/>
      <Fill color="#1D4ED8"/>
    </Layer>
    <Animations>
      <Animation id="twoCentreTurn" duration="90" frameRate="60" loop="once">
        <Object target="twoPivots">
          <Channel name="matrix" type="matrix" pivotInterpolation="true">
            <Key time="0" value="0,1,-1,0,200,0" interpolation="linear"/>
            <Key time="45" value="1,0,0,1,0,0" interpolation="linear"/>
            <Key time="90" value="0,1,-1,0,320,-120"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // No chain: every stop ends with a zero tail and carries its own decomposed translation.
  EXPECT_EQ(html.find("translate(-100px, -100px)"), std::string::npos) << html;
  EXPECT_EQ(html.find("translate(-220px, -100px)"), std::string::npos) << html;
  EXPECT_NE(html.find("translate(200px, 0px)"), std::string::npos) << html;
  EXPECT_NE(html.find("translate(320px, -120px)"), std::string::npos) << html;
}

// A point-count step lands where the channel's own evaluator passes the integer, not where a linear
// reading of the segment would put it: with an ease-in the outline has to switch later than the
// midpoint of the segment, and pinning it at the linear estimate switched it too early.
static std::string EasedPointCountXml(bool eased) {
  std::string keys = eased ? R"(<Key time="0" value="3" interpolation="bezier" bezierOut="0.9,0"/>
            <Key time="60" value="9" bezierIn="0.1,1"/>)"
                           : R"(<Key time="0" value="3" interpolation="linear"/>
            <Key time="60" value="9"/>)";
  std::string xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle left="0" right="0" top="0" bottom="0"/>
      <Fill color="#F8FAFC"/>
    </Layer>
    <Layer left="0" right="0" top="0" bottom="0">
      <Polystar id="star" position="160,100" type="star" pointCount="3" outerRadius="70"
                innerRadius="30" rotation="-90"/>
      <Fill color="#B91C1C"/>
    </Layer>
    <Animations>
      <Animation id="grow" duration="60" frameRate="60" loop="once">
        <Object target="star">
          <Channel name="pointCount" type="float">)" +
                    keys + R"(
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  return LoadXMLAndConvert(xml, options);
}

CLI_TEST(PAGXHtmlTest, AnimationPointCountStepFollowsTheEasedValue) {

  auto linear = EasedPointCountXml(false);
  auto eased = EasedPointCountXml(true);
  ASSERT_FALSE(linear.empty());
  ASSERT_FALSE(eased.empty());
  // 3 -> 9 over 60 frames: the first integer sits at one sixth of the segment, so the step pair is
  // pinned around frame 10 (15% and 18.33%).
  EXPECT_NE(linear.find("15%"), std::string::npos) << linear;
  // The ease-in keeps the value near 3 for most of the segment, so that pair must be gone.
  EXPECT_EQ(eased.find("15%"), std::string::npos) << eased;
}

// A flex item is laid out by its parent, so wrapping it would add a box the layout did not ask for.
// The residual stage therefore stays inline - and still arrives exactly once.
CLI_TEST(PAGXHtmlTest, ResidualStageStaysInlineOnAFlexItem) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html =
      LoadAndConvert(ProjectPath::Absolute(
                         "resources/pagx_to_html/animations/filter/12_blend_on_a_flex_item.pagx"),
                     options);
  ASSERT_FALSE(html.empty());
  // The host really is a flex item, so the wrapper must not appear.
  EXPECT_NE(html.find("display:flex"), std::string::npos) << html;
  EXPECT_EQ(html.find("inset:0;filter:url(#"), std::string::npos) << html;
  EXPECT_EQ(CountOccurrences(html, "url(#"), 1u) << html;
}

// When the host cannot take a wrapper the reference must still reach it: an SVG shape gains no parent
// box, so the stage stays in the shape's own filter list - and only there.
CLI_TEST(PAGXHtmlTest, ResidualStageStaysInlineOnAShapeHost) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/filter/09_blend_filter_color.pagx"),
      options);
  ASSERT_FALSE(html.empty());
  // No wrapper: a shape host never gets one.
  EXPECT_EQ(html.find("inset:0;filter:url(#"), std::string::npos) << html;
  // The reference is still applied, exactly once.
  EXPECT_EQ(CountOccurrences(html, "url(#"), 1u) << html;
}

// A faux-bold key that stands down must restore the span's own outline, not zero it: the base width
// comes from the tag's record, so a Text whose Stroke is static keeps it through the animation.
CLI_TEST(PAGXHtmlTest, FauxBoldStandsDownOntoTheAuthoredStroke) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle left="0" right="0" top="0" bottom="0"/>
      <Fill color="#F8FAFC"/>
    </Layer>
    <Layer left="0" right="0" top="0" bottom="0">
      <Text id="label" text="AB" fontFamily="Arial" fontSize="64" position="60,120"/>
      <Fill color="#0F172A"/>
      <Stroke id="outline" color="#BE123C" width="2"/>
    </Layer>
    <Animations>
      <Animation id="boldPulse" duration="60" frameRate="60" loop="once">
        <Object target="label">
          <Channel name="fauxBold" type="bool">
            <Key time="0" value="false" interpolation="hold"/>
            <Key time="30" value="true" interpolation="hold"/>
            <Key time="60" value="false"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // The rule has to exist: without keyframes the width assertions below would hold vacuously.
  ASSERT_NE(html.find("@keyframes"), std::string::npos) << html;
  // The authored outline is 2px; the stood-down key must keep it and never write 0.
  EXPECT_NE(html.find("stroke-width: 2px"), std::string::npos) << html;
  EXPECT_EQ(html.find("text-stroke:0px"), std::string::npos) << html;
  EXPECT_EQ(html.find("stroke-width: 0px"), std::string::npos) << html;
}

// A TextBox renders its own CSS spans, which emit the outline themselves. Those spans need the same
// base-width record as a plain Text, or a faux-bold key that stands down zeroes the authored outline.
CLI_TEST(PAGXHtmlTest, FauxBoldStandsDownOntoATextBoxSpanStroke) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle left="0" right="0" top="0" bottom="0"/>
      <Fill color="#F8FAFC"/>
    </Layer>
    <Layer left="0" right="0" top="0" bottom="0">
      <TextBox id="box" left="40" top="40" width="220" height="80">
        <Text id="label" text="AB" fontFamily="Arial" fontSize="40"/>
        <Fill color="#0F172A"/>
        <Stroke id="outline" color="#BE123C" width="3" align="center"/>
      </TextBox>
    </Layer>
    <Animations>
      <Animation id="boldPulse" duration="60" frameRate="60" loop="once">
        <Object target="label">
          <Channel name="fauxBold" type="bool">
            <Key time="0" value="false" interpolation="hold"/>
            <Key time="30" value="true" interpolation="hold"/>
            <Key time="60" value="false"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  ASSERT_NE(html.find("@keyframes"), std::string::npos) << html;
  // The authored outline is 3px and must survive the stood-down key.
  EXPECT_NE(html.find("stroke-width: 3px"), std::string::npos) << html;
  EXPECT_EQ(html.find("stroke-width: 0px"), std::string::npos) << html;
}

// A Composition mounted twice gives each instance its own host tag, so each carries the residual stage
// exactly once - not two references on one instance, and not a shared one.
CLI_TEST(PAGXHtmlTest, ResidualStageIsPerInstanceInsideAComposition) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/animations/composite/"
                                                   "40_residual_inside_composition.pagx"),
                             options);
  ASSERT_FALSE(html.empty());
  // One rule per mount: the two instances keep their own timing.
  EXPECT_EQ(CountOccurrences(html, "@keyframes "), 2u) << html;
  // One wrapper per mount, so each instance carries the stage exactly once.
  EXPECT_EQ(CountOccurrences(html, "inset:0;filter:url(#"), 2u) << html;
  // ... and no keyframe stop repeats it: the stage lives on the wrapper only.
  for (size_t pos = html.find("@keyframes "); pos != std::string::npos;
       pos = html.find("@keyframes ", pos + 1)) {
    auto end = html.find("\n}\n", pos);
    ASSERT_NE(end, std::string::npos) << html;
    EXPECT_EQ(html.substr(pos, end - pos).find("url(#"), std::string::npos)
        << html.substr(pos, end - pos);
  }
}

// Two spans of one Text carry different authored outlines, so their stops differ even though the tag
// name and rule index match. The rule name has to come from the stops, or the second span would reuse
// the first one's keyframes and paint the wrong width.
CLI_TEST(PAGXHtmlTest, TwoTextStrokesKeepTheirOwnStops) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle left="0" right="0" top="0" bottom="0"/>
      <Fill color="#F8FAFC"/>
    </Layer>
    <Layer left="0" right="0" top="0" bottom="0">
      <Text id="label" text="AB" fontFamily="Arial" fontSize="64" position="60,120"/>
      <Fill color="#0F172A"/>
      <Stroke id="thin" color="#BE123C" width="2" align="center"/>
      <Stroke id="thick" color="#1D4ED8" width="5" align="center"/>
    </Layer>
    <Animations>
      <Animation id="boldPulse" duration="60" frameRate="60" loop="once">
        <Object target="label">
          <Channel name="fauxBold" type="bool">
            <Key time="0" value="false" interpolation="hold"/>
            <Key time="30" value="true" interpolation="hold"/>
            <Key time="60" value="false"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // Both spans animate, and each keeps its own base - checked per rule, not just per document: one
  // rule has to carry the 2px outline and the other the 5px one, never both.
  EXPECT_EQ(CountOccurrences(html, "@keyframes"), 2u) << html;
  int thinRules = 0;
  int thickRules = 0;
  for (size_t pos = html.find("@keyframes "); pos != std::string::npos;
       pos = html.find("@keyframes ", pos + 1)) {
    auto end = html.find("\n}\n", pos);
    ASSERT_NE(end, std::string::npos) << html;
    auto rule = html.substr(pos, end - pos);
    const bool thin = rule.find("stroke-width: 2px") != std::string::npos;
    const bool thick = rule.find("stroke-width: 5px") != std::string::npos;
    EXPECT_FALSE(thin && thick) << rule;
    thinRules += thin ? 1 : 0;
    thickRules += thick ? 1 : 0;
  }
  EXPECT_EQ(thinRules, 1) << html;
  EXPECT_EQ(thickRules, 1) << html;
}

// The residual stage has exactly one route: either a wrapper around the host or the host's own filter
// list. Emitting it in both places doubled the effect, and emitting it in neither lost it.
CLI_TEST(PAGXHtmlTest, ResidualStageIsAppliedExactlyOnce) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/composite/08_filter_chain.pagx"),
      options);
  ASSERT_FALSE(html.empty());
  // One residual stage in the whole document: the wrapper carries `inset:0` and the reference.
  EXPECT_EQ(CountOccurrences(html, "inset:0;filter:url(#"), 1u) << html;
  // The host itself is absolutely positioned, so the wrapper is the route that is taken.
  auto host = FindTagContaining(html, "id=\"animF0\"");
  ASSERT_FALSE(host.empty()) << html;
  EXPECT_NE(host.find("position:absolute"), std::string::npos) << host;
  // ... and the frame that rewrites the host's own filter must not carry the same reference again.
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(host));
  if (!rule.empty()) {
    EXPECT_EQ(rule.find("url(#"), std::string::npos) << rule;
  }
}

// A mask path can sit inside a Group, and a Group bakes its own matrix into everything it paints.
// The lookup used to scan only the mask layer's own contents, so such a path came back as "not
// found" and its rebuilt `d` was emitted without the Group's offset.
static std::string MaskPathInGroupXml(int offset) {
  std::string xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle left="0" right="0" top="0" bottom="0"/>
      <Fill color="#F8FAFC"/>
    </Layer>
    <Layer left="0" right="0" top="0" bottom="0">
      <Layer id="maskSrc" visible="false">
        <Group position=")" +
                    std::to_string(offset) + R"(,0">)";
  xml += R"(
          <Path id="maskPath" data="M 40 20 L 280 20 L 280 180 L 40 180 Z"/>
          <Fill>
            <LinearGradient startPoint="0.6,0.5" endPoint="1,0.5">
              <ColorStop offset="0" color="#FFFFFFFF"/>
              <ColorStop offset="1" color="#FFFFFF00"/>
            </LinearGradient>
          </Fill>
        </Group>
      </Layer>
      <Layer mask="@maskSrc" maskType="alpha">
        <Rectangle position="160,100" size="240,160"/>
        <Fill color="#2563EB"/>
      </Layer>
    </Layer>
    <Animations>
      <Animation id="slideMask" duration="60" frameRate="60" loop="once">
        <Object target="maskPath">
          <Channel name="point1.x" type="float">
            <Key time="0" value="40" interpolation="linear"/>
            <Key time="60" value="280"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  return LoadXMLAndConvert(xml, options);
}

CLI_TEST(PAGXHtmlTest, AnimationMaskPathInsideGroupKeepsTheGroupMatrix) {

  auto atOrigin = MaskPathInGroupXml(0);
  auto shifted = MaskPathInGroupXml(40);
  ASSERT_FALSE(atOrigin.empty());
  ASSERT_FALSE(shifted.empty());
  // The animated `d` stays in the path's own frame in both cases. The Group's offset is on the tag's
  // `transform`, so a `d` that carried it too would draw the mask twice as far: 40 (d) + 40
  // (transform) = 120 instead of the intended 80.
  EXPECT_NE(atOrigin.find("d: path(\"M40 20"), std::string::npos) << atOrigin;
  EXPECT_NE(shifted.find("d: path(\"M40 20"), std::string::npos) << shifted;
  // ... and the Group still takes effect, which is what the tag's own transform carries.
  EXPECT_NE(shifted.find("transform=\"matrix(1,0,0,1,40,0)\""), std::string::npos) << shifted;
}

// A RoundCorner rewrites the tag of the shape it rounds, so its object and the shape's own geometry
// object have to land in one bundle whichever of them is authored first. Keyed by two ids the tag
// keeps only one of them, and the other rule drives an element that does not exist.
static std::string RoundCornerAndShapeOrderXml(bool modifierFirst) {
  std::string modifierObject = R"(<Object target="corner">
          <Channel name="radius" type="float">
            <Key time="0" value="8" interpolation="linear"/>
            <Key time="60" value="30"/>
          </Channel>
        </Object>)";
  std::string shapeObject = R"(<Object target="card">
          <Channel name="size.width" type="float">
            <Key time="0" value="120" interpolation="linear"/>
            <Key time="60" value="160"/>
          </Channel>
        </Object>)";
  return std::string(R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle id="card" position="160,100" size="120,80"/>
      <RoundCorner id="corner" radius="8"/>
      <Fill color="#9333EA"/>
    </Layer>
    <Animations>
      <Animation id="a" duration="60" frameRate="60" loop="once">)") +
         (modifierFirst ? modifierObject + shapeObject : shapeObject + modifierObject) + R"(
      </Animation>
    </Animations>
  </pagx>)";
}

CLI_TEST(PAGXHtmlTest, AnimationRoundCornerSharesOneRuleWhateverTheObjectOrder) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  std::string stops[2];
  for (int order = 0; order < 2; ++order) {
    auto html = LoadXMLAndConvert(RoundCornerAndShapeOrderXml(order == 0), options);
    ASSERT_FALSE(html.empty());
    EXPECT_EQ(CountOccurrences(html, "@keyframes "), static_cast<size_t>(1)) << html;
    auto tag = FindTagContaining(html, "id=\"corner\"");
    ASSERT_FALSE(tag.empty()) << html;
    auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(tag));
    ASSERT_FALSE(rule.empty()) << html;
    // The rule name follows the id the tag ended up with, so only the stops are comparable.
    stops[order] = rule.substr(rule.find('\n'));
    EXPECT_NE(stops[order].find("d: path("), std::string::npos) << stops[order];
  }
  EXPECT_EQ(stops[0], stops[1]);
}

// A painted Path's point channels move the shape itself, so the frame rewrites `d`. Clipping the
// static outline to the new geometry would leave only their intersection painted.
CLI_TEST(PAGXHtmlTest, AnimationPathPointsRewriteDInsteadOfClipping) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Path id="bentPath" data="M 80 100 L 160 40 L 240 100 L 160 160 Z"/>
      <Fill color="#7C3AED"/>
    </Layer>
    <Animations>
      <Animation id="bend" duration="60" frameRate="60" loop="once">
        <Object target="bentPath">
          <Channel name="point1.x" type="float">
            <Key time="0" value="160" interpolation="linear"/>
            <Key time="60" value="240"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"bentPath\"");
  ASSERT_FALSE(tag.empty()) << html;
  ASSERT_NE(tag.rfind("<path", 0), std::string::npos) << tag;
  auto first = KeyframeStopOf(html, "id=\"bentPath\"", "0%");
  auto last = KeyframeStopOf(html, "id=\"bentPath\"", "100%");
  ASSERT_FALSE(first.empty()) << html;
  ASSERT_FALSE(last.empty()) << html;
  EXPECT_NE(first.find("d: path("), std::string::npos) << first;
  EXPECT_NE(last.find("d: path("), std::string::npos) << last;
  EXPECT_NE(first, last) << first << last;
  EXPECT_EQ(html.find("clip-path: path("), std::string::npos) << html;
}

// A shadow-only drop shadow has no CSS equivalent, so that stage rides on a residual def. The frame
// may rewrite the blur next to it, but painting the shadow as `drop-shadow()` too would draw it
// twice - and would paint the source the runtime removed.
CLI_TEST(PAGXHtmlTest, AnimationNonCssFilterStageStaysOutOfTheKeyframes) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer x="60" y="60" width="140" height="100">
      <Polystar type="polygon" pointCount="6" outerRadius="50" position="70,50"/>
      <Fill color="#15803D"/>
      <BlurFilter id="soften" blurX="0" blurY="0"/>
      <DropShadowFilter id="shadowOnly" offsetX="10" offsetY="10" blurX="0" blurY="0"
                        color="#1E3A8A" shadowOnly="true"/>
    </Layer>
    <Animations>
      <Animation id="a" duration="60" frameRate="60" loop="once">
        <Object target="soften">
          <Channel name="blurX" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="6"/>
          </Channel>
          <Channel name="blurY" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="6"/>
          </Channel>
        </Object>
        <Object target="shadowOnly">
          <Channel name="offsetX" type="float">
            <Key time="0" value="10" interpolation="linear"/>
            <Key time="60" value="60"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"animF0\"");
  ASSERT_FALSE(tag.empty()) << html;
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(tag));
  ASSERT_FALSE(rule.empty()) << html;
  // The blur is rewritten per frame, the shadow-only stage is not.
  EXPECT_NE(rule.find("blur("), std::string::npos) << rule;
  EXPECT_EQ(rule.find("drop-shadow("), std::string::npos) << rule;
  // The residual def still carries it.
  EXPECT_NE(html.find("<filter"), std::string::npos) << html;
}

// A rule that was sampled between its keys plays linearly: the curve lives on the sub-stops. Letting
// the shorthand keep the common curve eased every sample a second time.
CLI_TEST(PAGXHtmlTest, SampledRuleKeepsALinearShorthand) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle left="0" right="0" top="0" bottom="0"/>
      <Fill color="#F8FAFC"/>
    </Layer>
    <Layer id="slide" left="40" top="70" width="80" height="60">
      <Rectangle position="40,30" size="80,60"/>
      <Fill color="#1D4ED8"/>
    </Layer>
    <Animations>
      <Animation id="mixedCurves" duration="60" frameRate="60" loop="once">
        <Object target="slide">
          <Channel name="x" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="160"/>
          </Channel>
          <Channel name="rotation.z" type="float">
            <Key time="0" value="0" interpolation="bezier" bezierOut="0.9,0"/>
            <Key time="60" value="45" bezierIn="0.1,1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"slide\"");
  ASSERT_FALSE(tag.empty()) << html;
  auto declStart = tag.find("animation:");
  ASSERT_NE(declStart, std::string::npos) << tag;
  auto decl = tag.substr(declStart);
  EXPECT_NE(decl.find("linear"), std::string::npos) << decl;
  // The sampled stops carry no curve of their own, so nothing may be left of the authored beziers in
  // this rule. Asserting it per rule keeps an eased segment that is *not* sampled legal.
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(tag));
  ASSERT_FALSE(rule.empty()) << html;
  EXPECT_EQ(rule.find("cubic-bezier"), std::string::npos) << rule;
  EXPECT_EQ(rule.find("animation-timing-function"), std::string::npos) << rule;
}

// Sampling one segment of a rule must not flatten the segment beside it: only the stops inside a
// sampled span fall back to linear, every other stop declares its own curve. The two channels are a
// pose and a skew, which stay on the shared `transform` rule (the per-axis tracks cover x/y only).
CLI_TEST(PAGXHtmlTest, SampledSegmentKeepsTheCurveOfItsNeighbour) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="twoLegs" x="120" y="100" width="80" height="60" anchor="40,30">
      <Rectangle position="40,30" size="80,60"/>
      <Fill color="#1D4ED8"/>
    </Layer>
    <Animations>
      <Animation id="legs" duration="60" frameRate="60" loop="once">
        <Object target="twoLegs">
          <Channel name="rotation.z" type="float">
            <Key time="0" value="0" interpolation="bezier" bezierOut="0.42,0"/>
            <Key time="30" value="60" interpolation="bezier" bezierIn="0.58,1" bezierOut="0.42,0"/>
            <Key time="60" value="120" bezierIn="0.58,1"/>
          </Channel>
          <Channel name="skew.x" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="30" value="10"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto start = KeyframeStopOf(html, "id=\"twoLegs\"", "0%");
  auto middle = KeyframeStopOf(html, "id=\"twoLegs\"", "50%");
  ASSERT_FALSE(start.empty()) << html;
  ASSERT_FALSE(middle.empty()) << html;
  // The first segment is sampled (y is linear there), so its stop stays linear.
  EXPECT_EQ(start.find("animation-timing-function"), std::string::npos) << start;
  // Nothing samples the second segment, so it keeps the authored curve.
  EXPECT_NE(middle.find("animation-timing-function: cubic-bezier(0.42, 0, 0.58, 1)"),
            std::string::npos)
      << middle;
}

// Two axes of one translation may ease differently: a single `transform` stop cannot carry both
// curves, so each axis gets its own registered property and the element composes them. The keys and
// the per-segment easing stay the authored ones - nothing is sampled onto shared stops.
CLI_TEST(PAGXHtmlTest, AnimationPoseAxesKeepTheirOwnEasing) {
  const char* xml = R"(<pagx width="380" height="240">
    <Layer id="asyncBox" x="30" y="50" width="50" height="40">
      <Rectangle position="25,20" size="50,40"/>
      <Fill color="#1D4ED8"/>
    </Layer>
    <Animations>
      <Animation id="asyncPose" duration="60" frameRate="60" loop="once">
        <Object target="asyncBox">
          <Channel name="x" type="float">
            <Key time="0" value="0" interpolation="bezier" bezierOut="0.42,0"/>
            <Key time="60" value="250" bezierIn="0.58,1"/>
          </Channel>
          <Channel name="y" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="10" value="10" interpolation="linear"/>
            <Key time="60" value="60"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // x keeps its two keys and its bezier; y keeps its three keys and stays linear.
  auto xRule = KeyframesRuleNamed(html, "pagx_asyncBox_0");
  auto yRule = KeyframesRuleNamed(html, "pagx_asyncBox_1");
  ASSERT_FALSE(xRule.empty()) << html;
  ASSERT_FALSE(yRule.empty()) << html;
  EXPECT_EQ(CountOccurrences(xRule, "-x:"), 2u) << xRule;
  EXPECT_NE(xRule.find("animation-timing-function: cubic-bezier(0.42, 0, 0.58, 1)"),
            std::string::npos)
      << xRule;
  EXPECT_EQ(CountOccurrences(yRule, "-y:"), 3u) << yRule;
  EXPECT_EQ(yRule.find("animation-timing-function"), std::string::npos) << yRule;
  // Nothing is written per stop: the transform only composes the two properties.
  EXPECT_EQ(html.find("transform: translate("), std::string::npos) << html;
  auto tag = FindTagContaining(html, "id=\"asyncBox\"");
  ASSERT_FALSE(tag.empty()) << html;
  EXPECT_NE(tag.find("transform:translate(var(--pagx_asyncBox_0-x, 0), "
                     "var(--pagx_asyncBox_1-y, 0))"),
            std::string::npos)
      << tag;
  EXPECT_NE(tag.find("animation:pagx_asyncBox_0 1s linear 1 both, "
                     "pagx_asyncBox_1 1s linear 1 both"),
            std::string::npos)
      << tag;
}

// A paused mount holds one pose: the track model would keep advancing, so the frozen per-stop rule
// stays and every stop carries the same value.
CLI_TEST(PAGXHtmlTest, AnimationPausedMountKeepsOneFrozenPose) {
  const char* xml = R"(<pagx width="200" height="200">
    <Resources><Composition id="card" width="60" height="40">
      <Layer id="slide" x="20" y="20" width="30" height="20">
        <Rectangle position="15,10" size="30,20"/>
        <Fill color="#1D4ED8"/>
      </Layer>
      <Animations>
        <Animation id="slideX" duration="60" frameRate="60" loop="once">
          <Object target="slide">
            <Channel name="x" type="float">
              <Key time="0" value="20" interpolation="linear"/>
              <Key time="60" value="120"/>
            </Channel>
          </Object>
        </Animation>
      </Animations>
    </Composition></Resources>
    <Layer x="0" y="0" width="60" height="40" composition="@card">
      <Timelines><Animation ref="@slideX" playing="false"/></Timelines>
    </Layer>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // Frozen: no axis track, and the single rule repeats the held pose.
  EXPECT_EQ(html.find("-x:"), std::string::npos) << html;
  auto rule = html.find("@keyframes pagx_slide_0 {");
  ASSERT_NE(rule, std::string::npos) << html;
  auto ruleEnd = html.find("\n}\n", rule);
  auto body = html.substr(rule, ruleEnd - rule);
  // Both stops carry the held pose, so nothing advances when an editor seeks the timeline.
  EXPECT_EQ(CountOccurrences(body, "translate(0px, 0px)"), 2u) << body;
}

// CSS rejects a cubic-bezier whose x handle leaves [0, 1], so that segment approximates its curve
// with `linear()`. The legal segment next to it still declares its own bezier.
CLI_TEST(PAGXHtmlTest, OutOfRangeBezierKeepsTheLegalSegmentEasing) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="bentBox" left="40" top="70" width="80" height="60">
      <Rectangle position="40,30" size="80,60"/>
      <Fill color="#1D4ED8"/>
    </Layer>
    <Animations>
      <Animation id="bent" duration="60" frameRate="60" loop="once">
        <Object target="bentBox">
          <Channel name="x" type="float">
            <Key time="0" value="0" interpolation="bezier" bezierOut="1.6,0"/>
            <Key time="30" value="60" interpolation="bezier" bezierIn="0.2,1" bezierOut="0.42,0"/>
            <Key time="60" value="120" bezierIn="0.58,1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto start = KeyframeStopOf(html, "id=\"bentBox\"", "0%");
  auto middle = KeyframeStopOf(html, "id=\"bentBox\"", "50%");
  ASSERT_FALSE(start.empty()) << html;
  ASSERT_FALSE(middle.empty()) << html;
  // The out-of-range segment approximates its curve; the legal one declares its own bezier, and the
  // track keeps the authored three keys.
  EXPECT_NE(start.find("animation-timing-function: linear("), std::string::npos) << start;
  EXPECT_NE(middle.find("animation-timing-function: cubic-bezier(0.42, 0, 0.58, 1)"),
            std::string::npos)
      << middle;
  auto rule =
      KeyframesRuleNamed(html, AnimationNameOfTag(FindTagContaining(html, "id=\"bentBox\"")));
  ASSERT_FALSE(rule.empty()) << html;
  EXPECT_EQ(CountOccurrences(rule, "-x:"), 3u) << rule;
}

// A 2D matrix channel is the layer's whole transform and its anchor conjugates the affine part, so
// the frame's translation is not the authored one: a layer anchored at its centre grows in place.
CLI_TEST(PAGXHtmlTest, AnimationMatrixChannelMathsTheAnchor) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/layer/04c_matrix_with_anchor.pagx"),
      options);
  ASSERT_FALSE(html.empty());
  // Scale 2 about (40, 40). The anchor stays an explicit conjugation around the body, so the stop
  // reads translate(120 + 40) ... scale(2, 2) ... translate(-40), which composes to tx = 80, ty = 20.
  auto last = KeyframeStopOf(html, "id=\"anchoredMatrix\"", "100%");
  ASSERT_FALSE(last.empty()) << html;
  EXPECT_NE(last.find("translate(160px, 100px)"), std::string::npos) << last;
  EXPECT_NE(last.find("translate(-40px, -40px)"), std::string::npos) << last;
  EXPECT_NE(last.find("scale(2, 2)"), std::string::npos) << last;
  // The authored translation alone would mean the anchor was dropped.
  EXPECT_EQ(last.find("translate(120px, 60px)"), std::string::npos) << last;
}

// CSS rejects a cubic-bezier whose x handle leaves [0, 1] and drops the whole declaration with it,
// while the runtime plays the curve: such a segment has to be sampled rather than emitted as-is.
// CSS rejects a cubic-bezier whose x handles leave [0, 1] and drops the whole animation, while the
// runtime plays the curve. The segment keeps its two keys and the curve moves into a `linear()`
// timing function, so the stop count no longer grows with the sampling.
CLI_TEST(PAGXHtmlTest, OutOfRangeBezierKeepsItsTwoKeys) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="overshoot" left="40" top="70" width="80" height="60">
      <Rectangle position="40,30" size="80,60"/>
      <Fill color="#1D4ED8"/>
    </Layer>
    <Animations>
      <Animation id="overshootAnim" duration="60" frameRate="60" loop="once">
        <Object target="overshoot">
          <Channel name="x" type="float">
            <Key time="0" value="0" interpolation="bezier" bezierOut="1.6,0"/>
            <Key time="60" value="160" bezierIn="1.4,1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"overshoot\"");
  ASSERT_FALSE(tag.empty()) << html;
  auto declStart = tag.find("animation:");
  ASSERT_NE(declStart, std::string::npos) << tag;
  auto decl = tag.substr(declStart);
  EXPECT_EQ(decl.find("cubic-bezier"), std::string::npos) << decl;
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(tag));
  ASSERT_FALSE(rule.empty()) << html;
  // The curve is played through the timing function, not through sampled stops: the track keeps the
  // authored two keys.
  EXPECT_NE(rule.find("animation-timing-function: linear("), std::string::npos) << rule;
  EXPECT_EQ(CountOccurrences(rule, "-x:"), 2u) << rule;
}

// Two draws of one layer share a single viewport when the layer does not fade per paint, and an
// outside stroke keeps its own clip def. That def compares a padded extent against the shape, so an
// unpadded box would make it clip the whole stroke away.
CLI_TEST(PAGXHtmlTest, AnimationCoalescedOutsideStrokeKeepsItsPaddedClip) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/animations/composite/"
                                                   "38_coalesced_draws_with_outside_stroke.pagx"),
                             options);
  ASSERT_FALSE(html.empty());
  // One content viewport for both draws (the hidden <defs> holder is not a draw).
  EXPECT_EQ(CountOccurrences(html, "<svg"), 2u) << html;
  // The stroke is 12 wide and outside-aligned, so the clip's outer rect is the bbox grown by 24.
  EXPECT_NE(html.find("M21,21H289V179H21Z"), std::string::npos) << html;
  EXPECT_NE(html.find(R"(clip-rule="evenodd")"), std::string::npos) << html;
}

// A coalesced viewport holds several draws, and `groupOpacity=false` multiplies the layer's alpha
// into each of them. Fading the shared viewport instead would composite the draws first, so their
// overlap would lose the extra opacity the second paint adds.
CLI_TEST(PAGXHtmlTest, AnimationCoalescedDrawsFadeOneByOne) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="fadeHost" left="0" right="0" top="0" bottom="0" groupOpacity="false" alpha="0.5">
      <Group id="halo" position="160,100">
        <Path data="M -70 -40 L -10 -40 L -10 40 L -70 40 Z"/>
        <Fill color="#FDE68A"/>
        <Polystar position="40,0" type="polygon" pointCount="6" outerRadius="50"/>
        <Fill color="#0E7490"/>
      </Group>
    </Layer>
    <Animations>
      <Animation id="spinFade" duration="60" frameRate="60" loop="once">
        <Object target="halo">
          <Channel name="rotation" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="30"/>
          </Channel>
        </Object>
        <Object target="fadeHost">
          <Channel name="alpha" type="float">
            <Key time="0" value="0.5" interpolation="linear"/>
            <Key time="60" value="1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // One hidden defs holder plus the viewport both draws share.
  ASSERT_EQ(CountOccurrences(html, "<svg"), static_cast<size_t>(2)) << html;
  // Each draw carries the fade itself, so the overlap keeps the opacity its second paint adds.
  EXPECT_EQ(CountOccurrences(html, "<g style=\"opacity:calc(var(--pagx-fade1, 1) * 1)\">"),
            static_cast<size_t>(2))
      << html;
  size_t svgPos = 0;
  while ((svgPos = html.find("<svg", svgPos)) != std::string::npos) {
    auto tagEnd = html.find('>', svgPos);
    ASSERT_NE(tagEnd, std::string::npos) << html;
    auto svgTag = html.substr(svgPos, tagEnd - svgPos);
    EXPECT_EQ(svgTag.find("--pagx-fade"), std::string::npos) << svgTag;
    svgPos = tagEnd;
  }
}

// When every stage of the chain is residual there is no CSS property left to animate, so no
// keyframes rule is emitted at all instead of an empty one that only attaches a no-op animation.
CLI_TEST(PAGXHtmlTest, AnimationAllResidualFilterEmitsNoEmptyKeyframes) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer x="60" y="60" width="140" height="100">
      <Polystar type="polygon" pointCount="6" outerRadius="50" position="70,50"/>
      <Fill color="#15803D"/>
      <DropShadowFilter id="shadowOnly" offsetX="10" offsetY="10" blurX="0" blurY="0"
                        color="#1E3A8A" shadowOnly="true"/>
    </Layer>
    <Animations>
      <Animation id="a" duration="60" frameRate="60" loop="once">
        <Object target="shadowOnly">
          <Channel name="offsetX" type="float">
            <Key time="0" value="10" interpolation="linear"/>
            <Key time="60" value="60"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(html.find("@keyframes"), std::string::npos) << html;
  EXPECT_EQ(html.find("drop-shadow("), std::string::npos) << html;
  // The authored chain keeps drawing the shadow without its source.
  EXPECT_NE(html.find("filter:url(#"), std::string::npos) << html;
}

// `copies` changes how many copies exist, so the export emits every copy the channel can reach and
// lets each one decide per frame whether it is visible; the index shift at each integer crossing is
// kept as a step instead of a slide.
CLI_TEST(PAGXHtmlTest, AnimationRepeaterCopiesGrowsTheRow) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle position="40,100" size="60,60" roundness="10"/>
      <Fill color="#9333EA"/>
      <Repeater id="copyCount" copies="1" offset="0" anchor="0,0" position="60,0" scale="1,1"
                startAlpha="1" endAlpha="1"/>
    </Layer>
    <Animations>
      <Animation id="copyGrow" duration="60" frameRate="60" loop="once">
        <Object target="copyCount">
          <Channel name="copies" type="float">
            <Key time="0" value="1" interpolation="linear"/>
            <Key time="60" value="5"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // Every copy the channel reaches is emitted, even though the document starts with one.
  for (int i = 0; i < 5; ++i) {
    auto tag = FindTagContaining(html, "id=\"copyCount_copy" + std::to_string(i) + "\"");
    ASSERT_FALSE(tag.empty()) << i << html;
    EXPECT_NE(tag.find("animation:"), std::string::npos) << tag;
  }
  EXPECT_EQ(CountOccurrences(html, "@keyframes "), 5u) << html;
  // The last copy only exists at the end of the timeline.
  auto lastRule = KeyframesRuleNamed(
      html, AnimationNameOfTag(FindTagContaining(html, "id=\"copyCount_copy4\"")));
  ASSERT_FALSE(lastRule.empty()) << html;
  EXPECT_NE(RuleStopAt(lastRule, "0%").find("opacity: 0;"), std::string::npos) << lastRule;
  EXPECT_NE(RuleStopAt(lastRule, "100%").find("opacity: 1;"), std::string::npos) << lastRule;
  // Each integer crossing gets stops on both sides so the row grows in steps, not by sliding.
  EXPECT_NE(lastRule.find("25%"), std::string::npos) << lastRule;
}

// A Repeater paints one copy per repetition, so its rotation channel cannot ride on a single tag:
// each copy recomposes the per-copy matrix (rotation * copy index) and needs its own rule.
CLI_TEST(PAGXHtmlTest, AnimationRepeaterRotationFansOutToCopies) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle position="150,90" size="50,50" roundness="10"/>
      <Fill color="#9333EA"/>
      <Repeater id="copyFan" copies="3" offset="0" anchor="0,0" position="0,0" rotation="0"
                scale="1,1" startAlpha="1" endAlpha="1"/>
    </Layer>
    <Animations>
      <Animation id="fanOut" duration="60" frameRate="60" loop="once">
        <Object target="copyFan">
          <Channel name="rotation" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="20"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // Three copy rules plus the registered rotation track they all raise to their own index.
  EXPECT_EQ(CountOccurrences(html, "@keyframes "), 4u) << html;
  for (int i = 0; i < 3; ++i) {
    auto tag = FindTagContaining(html, "id=\"copyFan_copy" + std::to_string(i) + "\"");
    ASSERT_FALSE(tag.empty()) << i << html;
    EXPECT_NE(tag.find("animation:"), std::string::npos) << tag;
  }
  // Copy i carries the repeater rotation multiplied by its own index, so the fan opens for real.
  // The tag now lists the rotation track first and the copy's own rule second, so the copy rule is
  // addressed by name instead of by "the tag's first animation".
  auto rule0 = KeyframesRuleNamed(html, "pagx_copyFan_copy0_0");
  auto rule1 = KeyframesRuleNamed(html, "pagx_copyFan_copy1_1");
  auto rule2 = KeyframesRuleNamed(html, "pagx_copyFan_copy2_2");
  // The angle is `rotation(t) * index`, so a full turn stays a real rotation instead of collapsing
  // through a matrix decomposition that reads 0 degrees at both ends.
  EXPECT_NE(rule0.find("rotate(calc(var(--pagx_rep_copyFan-rot) * 2deg))"), std::string::npos)
      << rule0;
  EXPECT_NE(rule1.find("rotate(calc(var(--pagx_rep_copyFan-rot) * 1deg))"), std::string::npos)
      << rule1;
  // The outer copy takes index 0, so its matrix stays identity and the stop prints `none`.
  EXPECT_NE(rule2.find("transform: none"), std::string::npos) << rule2;
}

// A Layer's anchor is the pivot of its own pose: the runtime composes
// T(x, y) * T(anchor) * R * S * T(-anchor), so an animated anchor has to be part of the per-frame
// transform list instead of being read once from the authored value.
CLI_TEST(PAGXHtmlTest, AnimationLayerAnchorXSlidesPivot) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="handSlide" x="150" y="100" width="120" height="16" anchor="0,8" rotationZ="20">
      <Rectangle position="60,8" size="120,16" roundness="8"/>
      <Fill color="#C2410C"/>
    </Layer>
    <Animations>
      <Animation id="pivotSlide" duration="60" frameRate="60" loop="once">
        <Object target="handSlide">
          <Channel name="anchor.x" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="120"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"handSlide\"");
  ASSERT_FALSE(tag.empty()) << html;
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(tag));
  ASSERT_FALSE(rule.empty()) << html;
  // The static rotation stays in the list, and the pivot travels with the channel value.
  auto first = KeyframeStopOf(html, "id=\"handSlide\"", "0%");
  auto last = KeyframeStopOf(html, "id=\"handSlide\"", "100%");
  ASSERT_FALSE(first.empty()) << rule;
  ASSERT_FALSE(last.empty()) << rule;
  EXPECT_NE(first.find("translate(0px, 8px)"), std::string::npos) << first;
  EXPECT_NE(last.find("translate(120px, 8px)"), std::string::npos) << last;
  EXPECT_NE(first.find("rotate(20deg)"), std::string::npos) << first;
  EXPECT_NE(last.find("rotate(20deg)"), std::string::npos) << last;
  EXPECT_NE(first, last);
}

// anchor.z moves the pivot along the depth axis, so under a static rotationX the projected size
// changes: the pivot translation has to carry the animated z as well.
CLI_TEST(PAGXHtmlTest, AnimationLayerAnchorZChangesDepth) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="cardDepth" x="100" y="60" width="120" height="80" anchor="0,80,0" rotationX="30"
           perspective="600">
      <Rectangle position="60,40" size="120,80" roundness="12"/>
      <Fill color="#C2410C"/>
    </Layer>
    <Animations>
      <Animation id="pivotDepth" duration="60" frameRate="60" loop="once">
        <Object target="cardDepth">
          <Channel name="anchor.z" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="40"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"cardDepth\"");
  ASSERT_FALSE(tag.empty()) << html;
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(tag));
  ASSERT_FALSE(rule.empty()) << html;
  auto first = KeyframeStopOf(html, "id=\"cardDepth\"", "0%");
  auto last = KeyframeStopOf(html, "id=\"cardDepth\"", "100%");
  ASSERT_FALSE(first.empty()) << rule;
  ASSERT_FALSE(last.empty()) << rule;
  EXPECT_NE(first.find("translate3d(0px, 80px, 0px)"), std::string::npos) << first;
  EXPECT_NE(last.find("translate3d(0px, 80px, 40px)"), std::string::npos) << last;
  EXPECT_NE(first, last);
}

CLI_TEST(PAGXHtmlTest, AnimationLayer3DChannelsEmitMatrix3D) {
  const char* xml = R"(<pagx width="400" height="200">
    <Layer id="tipX" x="60" y="60" width="80" height="80" perspective="500">
      <Path data="M 8,12 L 72,34 L 24,72 Z"/>
      <Fill color="#4F46E5"/>
    </Layer>
    <Layer id="spinY" x="160" y="60" width="80" height="80" perspective="500">
      <Path data="M 8,12 L 72,34 L 24,72 Z"/>
      <Fill color="#0EA5E9"/>
    </Layer>
    <Layer id="depthBox" x="260" y="60" width="80" height="80" perspective="400">
      <Path data="M 8,12 L 72,34 L 24,72 Z"/>
      <Fill color="#22C55E"/>
    </Layer>
    <Layer id="perspBox" x="340" y="60" width="80" height="80" rotationY="45">
      <Path data="M 8,12 L 72,34 L 24,72 Z"/>
      <Fill color="#F97316"/>
    </Layer>
    <Animations>
      <Animation id="spin3d" duration="60" frameRate="60" loop="once">
        <Object target="tipX">
          <Channel name="rotation.x" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="50"/>
          </Channel>
        </Object>
        <Object target="spinY">
          <Channel name="rotation.y" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="60"/>
          </Channel>
        </Object>
        <Object target="depthBox">
          <Channel name="z" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="200"/>
          </Channel>
        </Object>
        <Object target="perspBox">
          <Channel name="perspective" type="float">
            <Key time="0" value="1000" interpolation="linear"/>
            <Key time="60" value="200"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  const char* ids[] = {"tipX", "spinY", "depthBox", "perspBox"};
  for (const auto* id : ids) {
    auto tag = FindTagContaining(html, std::string("id=\"") + id + "\"");
    ASSERT_FALSE(tag.empty()) << id;
    auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(tag));
    ASSERT_FALSE(rule.empty()) << id << html;
    // The frame is a function list so the browser interpolates the parameters, not a decomposed
    // matrix; a projected channel keeps perspective() as the outermost function.
    EXPECT_EQ(rule.find("matrix3d("), std::string::npos) << id << rule;
    bool has3DFunction = rule.find("rotateX(") != std::string::npos ||
                         rule.find("rotateY(") != std::string::npos ||
                         rule.find("translate3d(") != std::string::npos ||
                         rule.find("perspective(") != std::string::npos;
    EXPECT_TRUE(has3DFunction) << id << rule;
    auto first = KeyframeStopOf(html, std::string("id=\"") + id + "\"", "0%");
    auto last = KeyframeStopOf(html, std::string("id=\"") + id + "\"", "100%");
    ASSERT_FALSE(first.empty()) << id;
    ASSERT_FALSE(last.empty()) << id;
    EXPECT_NE(first, last) << id;
  }
}

// A matrix3D channel supplies the whole matrix per key; CSS takes the same column-major values.
CLI_TEST(PAGXHtmlTest, AnimationLayerMatrix3DChannelValue) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="matrix3DBox" x="120" y="60" width="80" height="80" perspective="400">
      <Path data="M 8,12 L 72,34 L 24,72 Z"/>
      <Fill color="#4F46E5"/>
    </Layer>
    <Animations>
      <Animation id="spin3d" duration="60" frameRate="60" loop="once">
        <Object target="matrix3DBox">
          <Channel name="matrix3D" type="matrix3D">
            <Key time="0" value="1,0,0,0,0,1,0,0,0,0,1,0,120,60,0,1" interpolation="linear"/>
            <Key time="60" value="0.5,0,-0.866,0,0,1,0,0,0.866,0,0.5,0,120,60,0,1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"matrix3DBox\"");
  ASSERT_FALSE(tag.empty());
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(tag));
  ASSERT_FALSE(rule.empty()) << html;
  EXPECT_NE(rule.find("matrix3d("), std::string::npos) << rule;
  auto first = KeyframeStopOf(html, "id=\"matrix3DBox\"", "0%");
  auto last = KeyframeStopOf(html, "id=\"matrix3DBox\"", "100%");
  ASSERT_FALSE(first.empty());
  ASSERT_FALSE(last.empty());
  EXPECT_NE(first, last);
}

// RoundCorner radius rounds the geometry in place, so a CSS equivalent has to rebuild the path:
// every stop carries a `d` with that frame's radius applied.
CLI_TEST(PAGXHtmlTest, AnimationRoundCornerRadiusRebuildsPath) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Polystar position="160,100" type="polygon" pointCount="5" outerRadius="80" rotation="-90"/>
      <RoundCorner id="cornerRadius" radius="0"/>
      <Fill color="#9333EA"/>
    </Layer>
    <Animations>
      <Animation id="cornerRound" duration="60" frameRate="60" loop="once">
        <Object target="cornerRadius">
          <Channel name="radius" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="24"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto pathTag = FindTagContaining(html, "id=\"cornerRadius\"");
  ASSERT_FALSE(pathTag.empty()) << html;
  EXPECT_EQ(pathTag.rfind("<path", 0), static_cast<size_t>(0)) << pathTag;
  EXPECT_NE(pathTag.find("animation:"), std::string::npos) << pathTag;
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(pathTag));
  ASSERT_FALSE(rule.empty()) << html;
  auto first = KeyframeStopOf(html, "id=\"cornerRadius\"", "0%");
  auto last = KeyframeStopOf(html, "id=\"cornerRadius\"", "100%");
  ASSERT_FALSE(first.empty()) << rule;
  ASSERT_FALSE(last.empty()) << rule;
  EXPECT_NE(first.find("d: path("), std::string::npos) << first;
  EXPECT_NE(last.find("d: path("), std::string::npos) << last;
  // A larger radius must produce a different outline.
  EXPECT_NE(first, last);
}

// A Layer rotation.z channel is the 2D spin around the layer's own origin; the runtime applies it
// per frame and CSS expresses it as a plain rotate(). PAGX names the channel "rotation.z", so the
// binding has to accept that spelling instead of only "rotation".
CLI_TEST(PAGXHtmlTest, AnimationLayerRotationZChannel) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="spinBoxZ" x="120" y="60" width="80" height="80">
      <Path data="M 8,12 L 72,34 L 24,72 Z"/>
      <Fill color="#4F46E5"/>
    </Layer>
    <Animations>
      <Animation id="spinZ" duration="60" frameRate="60" loop="once">
        <Object target="spinBoxZ">
          <Channel name="rotation.z" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="40"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"spinBoxZ\"");
  ASSERT_FALSE(tag.empty());
  EXPECT_NE(tag.find("animation:"), std::string::npos) << tag;
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(tag));
  ASSERT_FALSE(rule.empty()) << html;
  EXPECT_NE(rule.find("rotate(0deg)"), std::string::npos) << rule;
  EXPECT_NE(rule.find("rotate(40deg)"), std::string::npos) << rule;
}

// Layer skew.x / skew.y shear the layer, the same way the Group channels do. The runtime applies the
// shear with the opposite sign to the CSS skew function, so the emitted functions carry the negation.
CLI_TEST(PAGXHtmlTest, AnimationLayerSkewChannels) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="shearBoxX" x="60" y="60" width="80" height="80">
      <Path data="M 8,12 L 72,34 L 24,72 Z"/>
      <Fill color="#4F46E5"/>
    </Layer>
    <Layer id="shearBoxY" x="200" y="60" width="80" height="80">
      <Path data="M 8,12 L 72,34 L 24,72 Z"/>
      <Fill color="#0EA5E9"/>
    </Layer>
    <Animations>
      <Animation id="shear" duration="60" frameRate="60" loop="once">
        <Object target="shearBoxX">
          <Channel name="skew.x" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="30"/>
          </Channel>
        </Object>
        <Object target="shearBoxY">
          <Channel name="skew.y" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="20"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tagX = FindTagContaining(html, "id=\"shearBoxX\"");
  auto tagY = FindTagContaining(html, "id=\"shearBoxY\"");
  ASSERT_FALSE(tagX.empty());
  ASSERT_FALSE(tagY.empty());
  auto ruleX = KeyframesRuleNamed(html, AnimationNameOfTag(tagX));
  auto ruleY = KeyframesRuleNamed(html, AnimationNameOfTag(tagY));
  ASSERT_FALSE(ruleX.empty()) << html;
  ASSERT_FALSE(ruleY.empty()) << html;
  // Layer skew values are the CSS angles themselves, so they keep their sign.
  EXPECT_NE(ruleX.find("skewX(30deg)"), std::string::npos) << ruleX;
  EXPECT_NE(ruleY.find("skewY(20deg)"), std::string::npos) << ruleY;
}

// TrimPath start eats the stroke from its beginning while end stays put: the visible run is
// [start, end], so the dasharray is the visible length and the dashoffset shifts it by -start.
CLI_TEST(PAGXHtmlTest, AnimationTrimPathStartCutsFromBeginning) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Polystar position="160,100" type="star" pointCount="5" outerRadius="80" innerRadius="34"
                rotation="-90"/>
      <TrimPath id="trimStart" type="separate" start="0" end="1"/>
      <Stroke color="#9333EA" width="14" cap="round"/>
    </Layer>
    <Animations>
      <Animation id="trimIn" duration="60" frameRate="60" loop="once">
        <Object target="trimStart">
          <Channel name="start" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="0.5"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto pathTag = FindTagContaining(html, "stroke=\"#9333EA\"");
  ASSERT_FALSE(pathTag.empty()) << html;
  EXPECT_NE(pathTag.find("animation:"), std::string::npos) << pathTag;
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(pathTag));
  ASSERT_FALSE(rule.empty()) << html;
  EXPECT_NE(rule.find("stroke-dasharray: 1 0"), std::string::npos) << rule;
  EXPECT_NE(rule.find("stroke-dasharray: 0.5 0.5"), std::string::npos) << rule;
  EXPECT_NE(rule.find("stroke-dashoffset: -0.5"), std::string::npos) << rule;
}

// Multiplies two 2D affine matrices stored as [a b c d e f], matching the CSS matrix() order.
static std::array<double, 6> MultiplyCssMatrix(const std::array<double, 6>& m,
                                               const std::array<double, 6>& n) {
  return {m[0] * n[0] + m[2] * n[1],        m[1] * n[0] + m[3] * n[1],
          m[0] * n[2] + m[2] * n[3],        m[1] * n[2] + m[3] * n[3],
          m[0] * n[4] + m[2] * n[5] + m[4], m[1] * n[4] + m[3] * n[5] + m[5]};
}

// Parses a CSS transform function list into [a b c d e f]. Functions apply left to right, so each
// one multiplies the accumulated matrix from the right.
static std::array<double, 6> ParseCssTransformMatrix(const std::string& value) {
  std::array<double, 6> matrix = {1.0, 0.0, 0.0, 1.0, 0.0, 0.0};
  size_t pos = 0;
  while (true) {
    auto open = value.find('(', pos);
    if (open == std::string::npos) {
      break;
    }
    auto close = value.find(')', open);
    if (close == std::string::npos) {
      break;
    }
    std::string name = value.substr(pos, open - pos);
    auto nameStart = name.find_first_not_of(" ,");
    name = nameStart == std::string::npos ? std::string() : name.substr(nameStart);

    std::vector<double> args = {};
    std::string argText = value.substr(open + 1, close - open - 1);
    size_t cursor = 0;
    while (cursor < argText.size()) {
      auto next = argText.find_first_of(", ", cursor);
      std::string piece =
          argText.substr(cursor, next == std::string::npos ? std::string::npos : next - cursor);
      if (!piece.empty()) {
        args.push_back(std::atof(piece.c_str()));
      }
      if (next == std::string::npos) {
        break;
      }
      cursor = next + 1;
    }

    std::array<double, 6> factor = {1.0, 0.0, 0.0, 1.0, 0.0, 0.0};
    const double kDegToRad = 3.14159265358979323846 / 180.0;
    if (name == "translate" && !args.empty()) {
      factor[4] = args[0];
      factor[5] = args.size() > 1 ? args[1] : 0.0;
    } else if (name == "translateX" && !args.empty()) {
      factor[4] = args[0];
    } else if (name == "translateY" && !args.empty()) {
      factor[5] = args[0];
    } else if (name == "rotate" && !args.empty()) {
      double r = args[0] * kDegToRad;
      factor = {std::cos(r), std::sin(r), -std::sin(r), std::cos(r), 0.0, 0.0};
    } else if (name == "skewX" && !args.empty()) {
      factor[2] = std::tan(args[0] * kDegToRad);
    } else if (name == "skewY" && !args.empty()) {
      factor[1] = std::tan(args[0] * kDegToRad);
    } else if (name == "scale" && !args.empty()) {
      factor[0] = args[0];
      factor[3] = args.size() > 1 ? args[1] : args[0];
    } else if (name == "scaleX" && !args.empty()) {
      factor[0] = args[0];
    } else if (name == "scaleY" && !args.empty()) {
      factor[3] = args[0];
    } else if (name == "matrix" && args.size() == 6) {
      factor = {args[0], args[1], args[2], args[3], args[4], args[5]};
    }
    matrix = MultiplyCssMatrix(matrix, factor);
    pos = close + 1;
  }
  return matrix;
}

// Returns the value of `property` in a style attribute or keyframe stop body.
static std::string CssValueOf(const std::string& text, const std::string& property) {
  auto start = text.find(property + ":");
  if (start == std::string::npos) {
    return "";
  }
  start += property.size() + 1;
  auto end = text.find_first_of(";}\"", start);
  return text.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

// The animated transform is emitted as one function per factor so the browser interpolates each
// one, while the static transform is a single matrix produced by BuildGroupMatrix. The two agree
// only as long as the factor order and sign conventions stay in sync, so compare the matrices a
// frame that holds the authored values produces in both paths.
// Merging several draws into one SVG must not move their gradients. The merged path computes each
// draw's box without stroke padding while the single-draw path pads it, so a gradient that consumed
// that box would land differently depending on whether the export carries animations at all.
CLI_TEST(PAGXHtmlTest, MergedSvgKeepsGradientGeometryOfEachDraw) {
  const char* xml = R"(<pagx width="260" height="160">
    <Layer left="0" right="0" top="0" bottom="0">
      <Group>
        <Rectangle position="70,60" size="60,40"/>
        <Fill>
          <LinearGradient startPoint="0,0" endPoint="1,1">
            <ColorStop offset="0" color="#FF0000"/>
            <ColorStop offset="1" color="#0000FF"/>
          </LinearGradient>
        </Fill>
        <Stroke id="sA" color="#111111" width="16"/>
      </Group>
      <Group>
        <Ellipse position="190,110" size="40,30"/>
        <Fill>
          <LinearGradient startPoint="0,1" endPoint="1,0">
            <ColorStop offset="0" color="#00FF00"/>
            <ColorStop offset="1" color="#FFFF00"/>
          </LinearGradient>
        </Fill>
        <Stroke color="#111111" width="16"/>
      </Group>
    </Layer>
    <Animations>
      <Animation id="pulse" duration="60" frameRate="60" loop="loop">
        <Object target="sA">
          <Channel name="width" type="float">
            <Key time="0" value="8" interpolation="linear"/>
            <Key time="60" value="8"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions staticOptions;
  staticOptions.extractStyleSheet = false;
  auto singleHtml = LoadXMLAndConvert(xml, staticOptions, false);
  ASSERT_FALSE(singleHtml.empty());

  pagx::HTMLExportOptions animatedOptions;
  animatedOptions.extractStyleSheet = false;
  auto mergedHtml = LoadXMLAndConvert(xml, animatedOptions);
  ASSERT_FALSE(mergedHtml.empty());

  // Coalescing is what the animated export does; it has to keep the gradients of every draw.
  EXPECT_LT(CountOccurrences(mergedHtml, "viewBox="), CountOccurrences(singleHtml, "viewBox="))
      << mergedHtml;
  EXPECT_EQ(CountOccurrences(mergedHtml, "<linearGradient "),
            CountOccurrences(singleHtml, "<linearGradient "));
  EXPECT_NE(mergedHtml.find("x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\""), std::string::npos)
      << mergedHtml;
  EXPECT_NE(mergedHtml.find("x1=\"0\" y1=\"1\" x2=\"1\" y2=\"0\""), std::string::npos)
      << mergedHtml;
  // The shapes themselves keep their geometry.
  EXPECT_NE(mergedHtml.find("d=\"M100 40L100 80L40 80L40 40Z\""), std::string::npos) << mergedHtml;
  EXPECT_NE(singleHtml.find("d=\"M100 40L100 80L40 80L40 40Z\""), std::string::npos) << singleHtml;
}

CLI_TEST(PAGXHtmlTest, GroupAnimatedTransformMatchesStaticMatrix) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Group id="grp" position="30,40" rotation="20" scale="1.5,0.8" skew="12" skewAxis="35"
             anchor="10,5">
        <Text text="AB" fontFamily="Arial" fontSize="16" position="0,0"/>
        <Fill color="#2563EB"/>
      </Group>
    </Layer>
    <Animations>
      <Animation id="spin" duration="60" frameRate="60" loop="loop">
        <Object target="grp">
          <Channel name="rotation" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="60" value="80"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions staticOptions;
  staticOptions.extractStyleSheet = false;
  auto staticHtml = LoadXMLAndConvert(xml, staticOptions, false);
  ASSERT_FALSE(staticHtml.empty());
  auto staticTag = FindTagContaining(staticHtml, "transform:");
  ASSERT_FALSE(staticTag.empty()) << staticHtml;
  auto staticMatrix = ParseCssTransformMatrix(CssValueOf(staticTag, "transform"));
  // The static path bakes the group transform into a matrix whose translation is non-zero.
  EXPECT_GT(std::abs(staticMatrix[4]) + std::abs(staticMatrix[5]), 1.0);

  pagx::HTMLExportOptions animatedOptions;
  animatedOptions.extractStyleSheet = false;
  auto animatedHtml = LoadXMLAndConvert(xml, animatedOptions);
  ASSERT_FALSE(animatedHtml.empty());
  auto stop = KeyframeStopOf(animatedHtml, "id=\"grp\"", "0%");
  ASSERT_FALSE(stop.empty()) << animatedHtml;
  auto animatedMatrix = ParseCssTransformMatrix(CssValueOf(stop, "transform"));
  for (int i = 0; i < 6; ++i) {
    EXPECT_NEAR(staticMatrix[i], animatedMatrix[i], 2e-3) << "component " << i;
  }
}

// Repeated timestamps encode an instantaneous jump: the first key is the value just before the
// boundary, and the last one is the value from that frame onward. The preceding ramp must still
// reach the first key instead of fading across the entire previous interval.
// A zero horizontal scale makes matrix(0,0,0,1,...) singular. Browsers cannot interpolate
// between that matrix and an invertible one, while PAGX interpolates decomposed components.
CLI_TEST(PAGXHtmlTest, AnimationSingularMatrixProgressBarInterpolates) {
  const char* xml = R"(<pagx width="320" height="100">
    <Layer id="progress" x="0" y="10" width="280" height="8">
      <Rectangle position="140,4" size="280,8"/>
      <Fill color="#2563EB"/>
    </Layer>
    <Animations>
      <Animation id="grow" duration="120" frameRate="60" loop="once">
        <Object target="progress">
          <Channel name="matrix" type="matrix">
            <Key time="0" value="0,0,0,1,280,0" interpolation="linear"/>
            <Key time="120" value="1,0,0,1,0,0"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto rule =
      KeyframesRuleNamed(html, AnimationNameOfTag(FindTagContaining(html, "id=\"progress\"")));
  EXPECT_NE(rule.find("translate(280px, 0px)"), std::string::npos) << rule;
  EXPECT_NE(rule.find("scale(0, 1)"), std::string::npos) << rule;
  EXPECT_NE(rule.find("scale(1, 1)"), std::string::npos) << rule;
  EXPECT_EQ(rule.find("matrix(0,0,0,1,280,0)"), std::string::npos) << rule;
}

// Only a Contour mask is a pure outline. An Alpha or Luminance mask paints partial coverage, so an
// animated one is emitted as an inline SVG <mask> whose path data is animated by CSS: the soft mask
// survives, and the masked element itself carries no clip-path.
CLI_TEST(PAGXHtmlTest, AnimationAlphaMaskKeepsSoftMaskInsteadOfClipPath) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/mask/02_alpha_soft_path.pagx"),
      options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"maskedBox\"");
  ASSERT_FALSE(tag.empty());
  // The element references the inline mask instead of baking a frozen mask image.
  EXPECT_NE(tag.find("mask-image:url(#"), std::string::npos) << tag;
  EXPECT_EQ(tag.find("url('data:image/svg+xml"), std::string::npos) << tag;
  EXPECT_EQ(tag.find("clip-path"), std::string::npos) << tag;
  // The mask keeps its paint and its own animatable geometry.
  EXPECT_NE(html.find("mask-type:alpha"), std::string::npos) << html;
  EXPECT_NE(html.find("maskContentUnits=\"userSpaceOnUse\""), std::string::npos) << html;
  // The mask path is the animation target and carries an inline declaration like every other one:
  // the id stays out of the CSS, so an authored id can neither break the rule nor close <style>.
  auto maskPathTag = FindTagContaining(html, "d=\"M40 20L300 20L300 180L40 180Z\"");
  ASSERT_FALSE(maskPathTag.empty()) << html;
  auto maskPathName = AnimationNameOfTag(maskPathTag);
  ASSERT_FALSE(maskPathName.empty()) << maskPathTag;
  auto rule = KeyframesRuleNamed(html, maskPathName);
  ASSERT_FALSE(rule.empty());
  EXPECT_NE(rule.find("d: path(\"M40 20L260 20L260 180L40 180Z\")"), std::string::npos) << rule;
  EXPECT_EQ(html.find("#softPath"), std::string::npos) << html;
}

// The weaver resolves a target by scanning the emitted body for `id="..."`. Text content that
// happens to contain the same literal must not capture the declaration: the scan has to stay inside
// opening tags, otherwise the animation lands on the text span and the real element stays static.
// Font size and letter spacing are the only Text shaping channels CSS reproduces faithfully: both
// interpolate while the browser re-lays out the text, which is what the runtime does when it
// reshapes. They are emitted on the span that carries the text.
CLI_TEST(PAGXHtmlTest, AnimationTextFontSizeAndLetterSpacingAreExported) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Text id="label" text="AB" fontFamily="Arial" fontSize="20" position="40,100"/>
      <Fill color="#1D4ED8"/>
    </Layer>
    <Animations>
      <Animation id="grow" duration="60" frameRate="60" loop="loop">
        <Object target="label">
          <Channel name="fontSize" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="60" value="80"/>
          </Channel>
          <Channel name="letterSpacing" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="6"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto spanTag = FindTagContaining(html, "<span");
  ASSERT_FALSE(spanTag.empty());
  EXPECT_NE(spanTag.find("animation:"), std::string::npos) << spanTag;
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(spanTag));
  ASSERT_FALSE(rule.empty());
  EXPECT_NE(rule.find("font-size: 20px"), std::string::npos) << rule;
  EXPECT_NE(rule.find("font-size: 80px"), std::string::npos) << rule;
  EXPECT_NE(rule.find("letter-spacing: 0px"), std::string::npos) << rule;
  EXPECT_NE(rule.find("letter-spacing: 6px"), std::string::npos) << rule;
}

static std::string MixedTextXML(bool reversed = false, bool hold = false,
                                const std::string& text = "AB", int duration = 60) {
  std::string body =
      "<Layer><Text id=\"mixed\" text=\"" + text +
      "\" fontFamily=\"Arial\" fontStyle=\"Bold\" fontSize=\"20\" position=\"40,100\"/>"
      "<TextModifier id=\"mod\" position=\"0,-12\" fillColor=\"#9333EA\">"
      "<RangeSelector id=\"sel\" shape=\"rampUp\" start=\"0\" end=\"1\"/>"
      "</TextModifier><Fill color=\"#BE123C\"/></Layer>";
  std::string size =
      "<Object target=\"mixed\"><Channel name=\"fontSize\" type=\"float\">"
      "<Key time=\"0\" value=\"20\" interpolation=\"" +
      std::string(hold ? "hold" : "linear") +
      "\"/><Key time=\"30\" value=\"40\"/></Channel>"
      "<Channel name=\"letterSpacing\" type=\"float\">"
      "<Key time=\"0\" value=\"0\" interpolation=\"linear\"/>"
      "<Key time=\"60\" value=\"6\"/></Channel></Object>";
  std::string selector =
      "<Object target=\"sel\"><Channel name=\"start\" type=\"float\">"
      "<Key time=\"0\" value=\"0\" interpolation=\"linear\"/>"
      "<Key time=\"60\" value=\"0.5\"/></Channel></Object>";
  std::string modifier =
      "<Object target=\"mod\"><Channel name=\"fillColor\" type=\"color\">"
      "<Key time=\"0\" value=\"#9333EA\" interpolation=\"linear\"/>"
      "<Key time=\"60\" value=\"#0891B2\"/></Channel></Object>";
  return "<pagx width=\"320\" height=\"200\">" + body +
         "<Animations><Animation id=\"mix\" duration=\"" + std::to_string(duration) +
         "\" frameRate=\"60\" loop=\"once\">" +
         (reversed ? modifier + selector + size : size + selector + modifier) +
         "</Animation></Animations></pagx>";
}

CLI_TEST(PAGXHtmlTest, AnimationMixedTextCombinesLayoutSelectorAndPaint) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(MixedTextXML(), options);
  ASSERT_FALSE(html.empty());
  std::vector<std::string> ids;
  size_t position = 0;
  while ((position = html.find("id=\"mixedGlyph", position)) != std::string::npos) {
    auto end = html.find('"', position + 4);
    ids.push_back(html.substr(position, end - position + 1));
    position = end + 1;
  }
  ASSERT_EQ(ids.size(), 2u) << html;
  auto first = KeyframeStopOf(html, ids[0], "0%");
  auto last = KeyframeStopOf(html, ids[0], "100%");
  EXPECT_NE(first.find("font-size: 20px"), std::string::npos) << first;
  EXPECT_NE(last.find("font-size: 40px"), std::string::npos) << last;
  EXPECT_NE(last.find("color: #BE123C"), std::string::npos) << last;
  EXPECT_NE(last.find("transform: translate(0px, 0px)"), std::string::npos) << last;
  auto startB = KeyframeStopOf(html, ids[1], "0%");
  auto endB = KeyframeStopOf(html, ids[1], "100%");
  ASSERT_FALSE(startB.empty());
  ASSERT_FALSE(endB.empty());
  EXPECT_NE(startB, endB);
  EXPECT_NE(endB.find("translate(0px, -6px)"), std::string::npos) << endB;
  EXPECT_NE(endB.find("left:"), std::string::npos) << endB;
  EXPECT_EQ(html.find("<script"), std::string::npos);
  EXPECT_EQ(html.find("steps("), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, AnimationMixedTextObjectOrderDoesNotChangeOutput) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto forward = LoadXMLAndConvert(MixedTextXML(), options);
  auto backward = LoadXMLAndConvert(MixedTextXML(true), options);
  ASSERT_FALSE(forward.empty());
  EXPECT_EQ(forward, backward);
}

CLI_TEST(PAGXHtmlTest, AnimationMixedTextHoldDoesNotFreezeContinuousLayout) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(MixedTextXML(false, true), options);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(html.find("steps("), std::string::npos);
  EXPECT_NE(html.find("50% { transform:"), std::string::npos);
  EXPECT_NE(html.find("font-size: 40px"), std::string::npos);
  auto marker = html.find("id=\"mixedGlyph");
  ASSERT_NE(marker, std::string::npos);
  marker = html.find("id=\"mixedGlyph", marker + 1);
  ASSERT_NE(marker, std::string::npos);
  auto end = html.find('"', marker + 4);
  auto id = html.substr(marker, end - marker + 1);
  auto before = KeyframeStopOf(html, id, "48.3333%");
  ASSERT_NE(before.find("left:"), std::string::npos) << before;
  // The stop the emitter pins just before the hold: identified as "the one before 50%" instead of by
  // its exact offset, which is an emitter detail (one frame minus a small delta).
  auto glyphRule = KeyframesRuleNamed(html, AnimationNameOfTag(FindTagContaining(html, id)));
  ASSERT_FALSE(glyphRule.empty()) << html;
  auto fifty = glyphRule.find("\n  50% { ");
  ASSERT_NE(fifty, std::string::npos) << glyphRule;
  auto prevStart = glyphRule.rfind("\n  ", fifty - 1);
  ASSERT_NE(prevStart, std::string::npos) << glyphRule;
  auto left = glyphRule.substr(prevStart + 1, fifty - prevStart - 1);
  ASSERT_NE(left.find("left:"), std::string::npos) << left;
  double leftPercent = std::strtod(left.c_str(), nullptr);
  EXPECT_GT(leftPercent, 49.0) << left;
  EXPECT_LT(leftPercent, 50.0) << left;
  float beforeX = std::strtof(before.c_str() + before.find("left:") + 5, nullptr);
  float leftX = std::strtof(left.c_str() + left.find("left:") + 5, nullptr);
  EXPECT_GT(leftX, beforeX) << before << '\n' << left;
  EXPECT_NEAR(leftX - beforeX, 0.1f, 0.002f) << before << '\n' << left;
  EXPECT_NE(left.find("font-size: 20px"), std::string::npos) << left;
}

CLI_TEST(PAGXHtmlTest, AnimationMixedTextKeepsDocumentAndStaticExportUnchanged) {
  auto doc = pagx::PAGXImporter::FromXML(MixedTextXML());
  ASSERT_NE(doc, nullptr);
  pagx::HTMLExportOptions options;
  auto before = ConvertToHTML(doc, options, false);
  auto animated = ConvertToHTML(doc, options, true);
  ASSERT_FALSE(animated.empty());
  EXPECT_EQ(before, ConvertToHTML(doc, options, false));
}

// An animation the exporter cannot express is skipped for that target only: the call still
// succeeds, the target keeps its static picture, and no rule or declaration refers to it.
CLI_TEST(PAGXHtmlTest, AnimationMixedTextSkipsUnsupportedInputAndKeepsExportsSucceeding) {
  for (const auto& xml :
       {MixedTextXML(false, false, "A&#10;B"), MixedTextXML(false, false, "AB", 5000)}) {
    auto doc = pagx::PAGXImporter::FromXML(xml);
    ASSERT_NE(doc, nullptr);
    std::string error;
    auto html =
        pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/PAGXHtmlTest/tmp-assets"),
                                   pagx::HTMLOutputMode::Fragment, {}, true, &error);
    ASSERT_FALSE(html.empty());
    EXPECT_TRUE(error.empty()) << error;
    EXPECT_EQ(html.find("@keyframes"), std::string::npos) << html;
    EXPECT_EQ(html.find("animation:"), std::string::npos) << html;
    error.clear();
    EXPECT_NE(pagx::HTMLExporter::ToData(*doc, {}, true, &error), nullptr);
    EXPECT_TRUE(error.empty()) << error;
  }
}

// A random order permutes which glyphs a window value lands on; the composed path evaluates the
// selector by glyph index, so it skips the target rather than silently linearising the window.
CLI_TEST(PAGXHtmlTest, AnimationMixedTextSkipsRandomOrderSelector) {
  auto xml = MixedTextXML();
  auto at = xml.find("shape=\"rampUp\"");
  ASSERT_NE(at, std::string::npos);
  xml.insert(at + std::string("shape=\"rampUp\"").size(), " randomOrder=\"true\"");
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  std::string error;
  auto html =
      pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/PAGXHtmlTest/tmp-assets"),
                                 pagx::HTMLOutputMode::Fragment, {}, true, &error);
  ASSERT_FALSE(html.empty());
  EXPECT_TRUE(error.empty()) << error;
  EXPECT_EQ(html.find("@keyframes"), std::string::npos) << html;
  EXPECT_EQ(html.find("animation:"), std::string::npos) << html;
}

// One skipped target must not cost its neighbours their animation, and it must leave nothing
// behind that would point at it: no rule name, no declaration, no per-glyph span.
CLI_TEST(PAGXHtmlTest, SkippedTargetKeepsNeighbourAnimationAndLeavesNoTrace) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer>
      <Text id="mixed" text="A&#10;B" fontFamily="Arial" fontStyle="Bold" fontSize="20"
            position="40,100"/>
      <TextModifier id="mod" position="0,-12" fillColor="#9333EA">
        <RangeSelector id="sel" shape="rampUp" start="0" end="1"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Layer id="box" left="200" top="100" width="40" height="40">
      <Rectangle width="40" height="40"/>
      <Fill color="#0891B2"/>
    </Layer>
    <Animations>
      <Animation id="skip" duration="60" frameRate="60" loop="once">
        <Object target="mixed">
          <Channel name="fontSize" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="60" value="40"/>
          </Channel>
        </Object>
      </Animation>
      <Animation id="keep" duration="60" frameRate="60" loop="once">
        <Object target="box">
          <Channel name="x" type="float">
            <Key time="0" value="200" interpolation="linear"/>
            <Key time="60" value="240"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options, true);
  ASSERT_FALSE(html.empty());

  auto boxTag = FindTagContaining(html, "id=\"box\"");
  ASSERT_FALSE(boxTag.empty()) << html;
  EXPECT_NE(boxTag.find("animation:"), std::string::npos) << boxTag;
  EXPECT_NE(html.find("@keyframes"), std::string::npos) << html;

  // The skipped text keeps its static picture: no per-glyph span, and no rule keyed by it.
  EXPECT_EQ(html.find("mixedGlyph"), std::string::npos) << html;
  EXPECT_EQ(html.find("@keyframes mixed"), std::string::npos) << html;
}

CLI_TEST(PAGXHtmlTest, AnimationMixedTextCompositionSlotsKeepIndependentPhases) {
  auto xml = MixedTextXML();
  auto start = xml.find("<Layer>");
  auto end = xml.find("</pagx>");
  auto contents = xml.substr(start, end - start);
  auto slots =
      "<pagx width=\"320\" height=\"200\"><Resources>"
      "<Composition id=\"textCard\" width=\"150\" height=\"150\">" +
      contents +
      "</Composition></Resources>"
      "<Layer width=\"150\" height=\"150\" composition=\"@textCard\">"
      "<Timelines><Animation ref=\"@mix\" evaluationOffset=\"0\"/></Timelines></Layer>"
      "<Layer x=\"160\" width=\"150\" height=\"150\" composition=\"@textCard\">"
      "<Timelines><Animation ref=\"@mix\" evaluationOffset=\"30\"/></Timelines></Layer>"
      "</pagx>";
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(slots, options);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(CountOccurrences(html, "id=\"mixedGlyph"), 4u);
  EXPECT_NE(html.find("1s linear 1 both"), std::string::npos);
  EXPECT_NE(html.find("1s linear 0.5s 1 both"), std::string::npos);
}

// Text content and font family can only switch values, not interpolate, so a channel that owns them
// stays out of the keyframes instead of producing a rule that would replay empty stops.
CLI_TEST(PAGXHtmlTest, AnimationTextContentChannelIsNotExported) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Text id="label" text="AB" fontFamily="Arial" fontSize="20" position="40,100"/>
      <Fill color="#1D4ED8"/>
    </Layer>
    <Animations>
      <Animation id="swap" duration="60" frameRate="60" loop="once">
        <Object target="label">
          <Channel name="text" type="string">
            <Key time="0" value="AB" interpolation="hold"/>
            <Key time="30" value="CD" interpolation="hold"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(html.find("@keyframes"), std::string::npos) << html;
  auto spanTag = FindTagContaining(html, "<span");
  ASSERT_FALSE(spanTag.empty());
  EXPECT_EQ(spanTag.find("animation:"), std::string::npos) << spanTag;
  EXPECT_NE(html.find(">AB<"), std::string::npos) << html;
}

CLI_TEST(PAGXHtmlTest, AnimationTargetIdMentionedInTextIsNotWoven) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Text text='Set id="box1" here' fontFamily="Arial" fontSize="14" position="160,30"/>
      <Fill color="#111111"/>
    </Layer>
    <Layer id="box1" left="100" top="90" width="120" height="60">
      <Rectangle position="60,30" size="120,60"/>
      <Fill color="#2563EB"/>
    </Layer>
    <Animations>
      <Animation id="fade" duration="60" frameRate="60" loop="loop">
        <Object target="box1">
          <Channel name="alpha" type="float">
            <Key time="0" value="1" interpolation="linear"/>
            <Key time="60" value="0.2"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto spanTag = FindTagContaining(html, "<span");
  ASSERT_FALSE(spanTag.empty());
  EXPECT_EQ(spanTag.find("animation:"), std::string::npos) << spanTag;
  // The declaration must land on the animated div, not on the span whose text mentions its id.
  auto animPos = html.find("animation:pagx_box1_");
  ASSERT_NE(animPos, std::string::npos) << html;
  auto tagStart = html.rfind('<', animPos);
  auto tagEnd = html.find('>', animPos);
  ASSERT_NE(tagStart, std::string::npos);
  ASSERT_NE(tagEnd, std::string::npos);
  auto animatedTag = html.substr(tagStart, tagEnd - tagStart);
  EXPECT_EQ(animatedTag.find("<div"), 0u) << animatedTag;
  EXPECT_NE(animatedTag.find("id=\"box1\""), std::string::npos) << animatedTag;
}

// An animated mask path resolves its bundle through the masked layer's id: that id is the tag the
// bundle is routed to. A masked layer that is not animated itself therefore still gets one, and the
// mask keyframes are emitted. Without that id the bundle resolves to no tag and is dropped.
CLI_TEST(PAGXHtmlTest, AnimationMaskPathOnUnnamedLayerKeepsKeyframes) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Layer id="softMask">
        <Path id="softPath" data="M 40 20 L 300 20 L 300 180 L 40 180 Z"/>
        <Fill>
          <LinearGradient startPoint="0.6,0.5" endPoint="1,0.5">
            <ColorStop offset="0" color="#FFFFFFFF"/>
            <ColorStop offset="1" color="#FFFFFF00"/>
          </LinearGradient>
        </Fill>
      </Layer>
      <Layer mask="@softMask" maskType="alpha">
        <Rectangle position="160,100" size="240,160"/>
        <Fill color="#2563EB"/>
      </Layer>
    </Layer>
    <Animations>
      <Animation id="softSlide" duration="60" frameRate="60" loop="loop">
        <Object target="softPath">
          <Channel name="point1.x" type="float">
            <Key time="0" value="260" interpolation="linear"/>
            <Key time="60" value="40"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // The mask geometry is the animation target, so the masked layer needs no id of its own and the
  // authored path id never reaches the CSS.
  EXPECT_NE(html.find("mask-image:url(#"), std::string::npos) << html;
  auto maskPathTag = FindTagContaining(html, "d=\"M40 20L300 20L300 180L40 180Z\"");
  ASSERT_FALSE(maskPathTag.empty()) << html;
  EXPECT_FALSE(AnimationNameOfTag(maskPathTag).empty()) << maskPathTag;
  EXPECT_EQ(html.find("#softPath"), std::string::npos) << html;
}

// The clip has to follow the mask layer's own transform: its position offsets every masked pixel,
// so an animated clip-path built from the raw path coordinates would sit in the wrong place.
CLI_TEST(PAGXHtmlTest, AnimationContourMaskKeepsMaskLayerOffset) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/mask/03_contour_offset_path.pagx"),
      options);
  ASSERT_FALSE(html.empty());
  auto first = KeyframeStopOf(html, "id=\"maskedBox\"", "0%");
  EXPECT_NE(first.find("M120 40"), std::string::npos) << first;
  EXPECT_EQ(first.find("M0 0"), std::string::npos) << first;
}

// A key past the duration is only an interpolation target. The playback window keeps the PAGX
// duration, and its final stop carries the value the runtime shows at that boundary, so the ramp
// neither slows down nor wraps on a longer period.
CLI_TEST(PAGXHtmlTest, AnimationKeysBeyondDurationKeepPlaybackWindow) {
  struct OverKeyCase {
    const char* file;
    const char* target;
    const char* shorthand;
    const char* lastStop;
  };
  const OverKeyCase cases[] = {
      {"05_keys_beyond_duration.pagx", "overKeyBox", " 2s linear 1 both", "opacity: 0.7333;"},
      {"06_keys_beyond_duration_loop.pagx", "loopOverKeyBox", " 1s linear infinite",
       "opacity: 0.3333;"},
  };
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  for (const auto& overKey : cases) {
    std::string path = "resources/pagx_to_html/animations/boundary/";
    path += overKey.file;
    auto html = LoadAndConvert(ProjectPath::Absolute(path), options);
    ASSERT_FALSE(html.empty()) << overKey.file;
    std::string marker = std::string("id=\"") + overKey.target + "\"";
    auto tag = FindTagContaining(html, marker);
    ASSERT_FALSE(tag.empty()) << overKey.file;
    EXPECT_NE(tag.find(overKey.shorthand), std::string::npos) << tag;
    auto last = KeyframeStopOf(html, marker, "100%");
    EXPECT_NE(last.find(overKey.lastStop), std::string::npos) << last;
    // A stop past 100% is invalid CSS and used to appear when the duration covered the key.
    EXPECT_EQ(html.find("150%"), std::string::npos) << overKey.file;
  }
}

CLI_TEST(PAGXHtmlTest, AnimationDuplicateAlphaKeysPreserveInstantSceneSwitches) {
  const char* xml = R"(<pagx width="100" height="100">
    <Layer id="scene" width="100" height="100">
      <Rectangle width="100" height="100"/>
      <Fill color="#050507"/>
    </Layer>
    <Animations>
      <Animation id="switch" duration="1260" frameRate="60" loop="loop">
        <Object target="scene">
          <Channel name="alpha" type="float">
            <Key time="0" value="1"/>
            <Key time="236" value="1"/>
            <Key time="236" value="0"/>
            <Key time="1235" value="0"/>
            <Key time="1235" value="1"/>
            <Key time="1260" value="1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(FindTagContaining(html, "id=\"scene\"")));
  ASSERT_FALSE(rule.empty());
  EXPECT_NE(rule.find("18.7302% { opacity: 0;"), std::string::npos) << rule;
  EXPECT_NE(rule.find("98.0159% { opacity: 1;"), std::string::npos) << rule;
  // Both pre-jump stops must retain the outgoing value instead of interpolating toward the
  // post-jump value over hundreds of frames.
  EXPECT_NE(rule.find("opacity: 1; animation-timing-function: steps(1, end);"), std::string::npos)
      << rule;
  EXPECT_NE(rule.find("opacity: 0; animation-timing-function: steps(1, end);"), std::string::npos)
      << rule;
}

CLI_TEST(PAGXHtmlTest, AnimationDuplicateAlphaKeysKeepPrecedingRamp) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html =
      LoadAndConvert(ProjectPath::Absolute(
                         "resources/pagx_to_html/animations/boundary/04_duplicate_key_time.pagx"),
                     options);
  ASSERT_FALSE(html.empty());
  auto rule =
      KeyframesRuleNamed(html, AnimationNameOfTag(FindTagContaining(html, "id=\"dupKeyBox\"")));
  ASSERT_FALSE(rule.empty());
  EXPECT_NE(rule.find("opacity: 0.8; animation-timing-function: steps(1, end);"), std::string::npos)
      << rule;
  EXPECT_NE(rule.find("50% { opacity: 1;"), std::string::npos) << rule;
}

// The effective painter opacity in PAGX is the color alpha multiplied by the painter alpha. Each
// keyframe stop replaces the element's static paint, so it must carry that product, taking the
// static value for whichever factor is not animated.
CLI_TEST(PAGXHtmlTest, AnimationFillColorKeepsStaticPainterAlphaOnBox) {
  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/fill/03_color_with_alpha.pagx"),
      opts);
  ASSERT_FALSE(html.empty());

  auto first = KeyframeStopOf(html, "id=\"tintedFill\"", "0%");
  auto last = KeyframeStopOf(html, "id=\"tintedFill\"", "100%");
  EXPECT_NE(first.find("background-color: rgba(219,39,119,0.251)"), std::string::npos) << first;
  EXPECT_NE(last.find("background-color: rgba(249,115,22,0.251)"), std::string::npos) << last;
}

CLI_TEST(PAGXHtmlTest, AnimationFillAlphaMultipliesColorAlphaOnBox) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer width="200" height="200">
      <Rectangle position="50,50" size="80,80"/>
      <Fill id="boxFill" color="#2563EB80"/>
    </Layer>
    <Animations>
      <Animation id="boxFade" duration="60" frameRate="60" loop="once">
        <Object target="boxFill">
          <Channel name="alpha" type="float">
            <Key time="0" value="1" interpolation="linear"/>
            <Key time="60" value="0.5"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());

  auto first = KeyframeStopOf(html, "id=\"boxFill\"", "0%");
  auto last = KeyframeStopOf(html, "id=\"boxFill\"", "100%");
  EXPECT_NE(first.find("background-color: rgba(37,99,235,0.502)"), std::string::npos) << first;
  EXPECT_NE(last.find("background-color: rgba(37,99,235,0.251)"), std::string::npos) << last;
  // Element opacity would also fade the box's children and stack with an animated Layer alpha.
  EXPECT_EQ(first.find(" opacity:"), std::string::npos) << first;
  EXPECT_EQ(last.find(" opacity:"), std::string::npos) << last;
}

// A gradient or image painter has no solid color, so a keyframe that re-emits a solid color
// replaces the paint: an SVG path turns opaque black and a CSS box gets a black background behind
// its gradient. Only the alpha channel may be written; the paint itself must stay untouched.
CLI_TEST(PAGXHtmlTest, AnimationGradientFillAlphaKeepsGradientOnSvg) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/fill/05_gradient_alpha_svg.pagx"),
      options);
  ASSERT_FALSE(html.empty());
  auto pathTag = FindTagContaining(html, "id=\"gradPathFill\"");
  ASSERT_FALSE(pathTag.empty());
  EXPECT_NE(pathTag.find("fill=\"url(#grad"), std::string::npos) << pathTag;
  auto first = KeyframeStopOf(html, "id=\"gradPathFill\"", "0%");
  auto middle = KeyframeStopOf(html, "id=\"gradPathFill\"", "50%");
  auto last = KeyframeStopOf(html, "id=\"gradPathFill\"", "100%");
  // The gradient survives; only its opacity fades.
  EXPECT_NE(first.find("fill-opacity: 0.35"), std::string::npos) << first;
  EXPECT_NE(middle.find("fill-opacity: 1"), std::string::npos) << middle;
  EXPECT_NE(last.find("fill-opacity: 0.35"), std::string::npos) << last;
  EXPECT_EQ(first.find("fill: #"), std::string::npos) << first;
  EXPECT_EQ(middle.find("fill: #"), std::string::npos) << middle;
  EXPECT_EQ(last.find("fill: #"), std::string::npos) << last;
}

CLI_TEST(PAGXHtmlTest, AnimationGradientFillAlphaKeepsGradientOnDiv) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/fill/06_gradient_alpha_div.pagx"),
      options);
  ASSERT_FALSE(html.empty());
  auto divTag = FindTagContaining(html, "id=\"gradBoxFill\"");
  ASSERT_FALSE(divTag.empty());
  EXPECT_NE(divTag.find("background:linear-gradient("), std::string::npos) << divTag;
  auto first = KeyframeStopOf(html, "id=\"gradBoxFill\"", "0%");
  auto middle = KeyframeStopOf(html, "id=\"gradBoxFill\"", "50%");
  auto last = KeyframeStopOf(html, "id=\"gradBoxFill\"", "100%");
  // A black background-color would paint behind the gradient; the box must fade as a whole instead.
  EXPECT_EQ(first.find("background-color"), std::string::npos) << first;
  EXPECT_EQ(middle.find("background-color"), std::string::npos) << middle;
  EXPECT_EQ(last.find("background-color"), std::string::npos) << last;
  EXPECT_NE(first.find("opacity: 1"), std::string::npos) << first;
  EXPECT_NE(middle.find("opacity: 0.1"), std::string::npos) << middle;
  EXPECT_NE(last.find("opacity: 1"), std::string::npos) << last;
}

CLI_TEST(PAGXHtmlTest, AnimationFillColorAndAlphaCompositeOnText) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer width="200" height="100">
      <Text text="AB" fontFamily="Arial" fontSize="32" position="20,60"/>
      <Fill id="tintText" color="#2563EB80" alpha="0.5"/>
    </Layer>
    <Layer y="100" width="200" height="100">
      <Text text="AB" fontFamily="Arial" fontSize="32" position="20,60"/>
      <Fill id="fadeText" color="#2563EB80"/>
    </Layer>
    <Animations>
      <Animation id="textPaint" duration="60" frameRate="60" loop="once">
        <Object target="tintText">
          <Channel name="color" type="color">
            <Key time="0" value="#2563EB80" interpolation="linear"/>
            <Key time="60" value="#F9731680"/>
          </Channel>
        </Object>
        <Object target="fadeText">
          <Channel name="alpha" type="float">
            <Key time="0" value="1" interpolation="linear"/>
            <Key time="60" value="0.5"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());
  ASSERT_EQ(FindTagContaining(html, "id=\"tintText\"").rfind("<span", 0), static_cast<size_t>(0));
  ASSERT_EQ(FindTagContaining(html, "id=\"fadeText\"").rfind("<span", 0), static_cast<size_t>(0));

  auto tintFirst = KeyframeStopOf(html, "id=\"tintText\"", "0%");
  auto tintLast = KeyframeStopOf(html, "id=\"tintText\"", "100%");
  EXPECT_NE(tintFirst.find("color: rgba(37,99,235,0.251)"), std::string::npos) << tintFirst;
  EXPECT_NE(tintLast.find("color: rgba(249,115,22,0.251)"), std::string::npos) << tintLast;

  auto fadeFirst = KeyframeStopOf(html, "id=\"fadeText\"", "0%");
  auto fadeLast = KeyframeStopOf(html, "id=\"fadeText\"", "100%");
  EXPECT_NE(fadeFirst.find("color: rgba(37,99,235,0.502)"), std::string::npos) << fadeFirst;
  EXPECT_NE(fadeLast.find("color: rgba(37,99,235,0.251)"), std::string::npos) << fadeLast;
  // Element opacity on a span would also fade its text stroke.
  EXPECT_EQ(fadeFirst.find(" opacity:"), std::string::npos) << fadeFirst;
  EXPECT_EQ(fadeLast.find(" opacity:"), std::string::npos) << fadeLast;
}

CLI_TEST(PAGXHtmlTest, AnimationFillColorAndAlphaCompositeOnSvg) {
  const char* xml = R"(<pagx width="400" height="200">
    <Layer width="200" height="200">
      <Path data="M 20 20 L 180 20 L 100 180 Z"/>
      <Fill id="tintPath" color="#2563EB80" alpha="0.5"/>
    </Layer>
    <Layer x="200" width="200" height="200">
      <Path data="M 20 20 L 180 20 L 100 180 Z"/>
      <Fill id="fadePath" color="#2563EB80"/>
    </Layer>
    <Animations>
      <Animation id="pathPaint" duration="60" frameRate="60" loop="once">
        <Object target="tintPath">
          <Channel name="color" type="color">
            <Key time="0" value="#2563EB80" interpolation="linear"/>
            <Key time="60" value="#F97316FF"/>
          </Channel>
        </Object>
        <Object target="fadePath">
          <Channel name="alpha" type="float">
            <Key time="0" value="1" interpolation="linear"/>
            <Key time="60" value="0.5"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());
  ASSERT_EQ(FindTagContaining(html, "id=\"tintPath\"").rfind("<path", 0), static_cast<size_t>(0));
  ASSERT_EQ(FindTagContaining(html, "id=\"fadePath\"").rfind("<path", 0), static_cast<size_t>(0));

  // The color key's own alpha changes from 0x80 to 0xFF, so fill-opacity must follow it.
  auto tintFirst = KeyframeStopOf(html, "id=\"tintPath\"", "0%");
  auto tintLast = KeyframeStopOf(html, "id=\"tintPath\"", "100%");
  EXPECT_NE(tintFirst.find("fill: #2563EB"), std::string::npos) << tintFirst;
  EXPECT_NE(tintFirst.find("fill-opacity: 0.251"), std::string::npos) << tintFirst;
  EXPECT_NE(tintLast.find("fill: #F97316"), std::string::npos) << tintLast;
  EXPECT_NE(tintLast.find("fill-opacity: 0.5;"), std::string::npos) << tintLast;

  auto fadeFirst = KeyframeStopOf(html, "id=\"fadePath\"", "0%");
  auto fadeLast = KeyframeStopOf(html, "id=\"fadePath\"", "100%");
  EXPECT_NE(fadeFirst.find("fill-opacity: 0.502"), std::string::npos) << fadeFirst;
  EXPECT_NE(fadeLast.find("fill-opacity: 0.251"), std::string::npos) << fadeLast;
}

CLI_TEST(PAGXHtmlTest, AnimationStrokeColorAndAlphaCompositeOnSvg) {
  const char* xml = R"(<pagx width="400" height="200">
    <Layer width="200" height="200">
      <Path data="M 20 20 L 180 20 L 100 180 Z"/>
      <Stroke id="tintStroke" color="#2563EB80" alpha="0.5" width="8"/>
    </Layer>
    <Layer x="200" width="200" height="200">
      <Path data="M 20 20 L 180 20 L 100 180 Z"/>
      <Stroke id="fadeStroke" color="#2563EB80" width="8"/>
    </Layer>
    <Animations>
      <Animation id="strokePaint" duration="60" frameRate="60" loop="once">
        <Object target="tintStroke">
          <Channel name="color" type="color">
            <Key time="0" value="#2563EB80" interpolation="linear"/>
            <Key time="60" value="#F97316FF"/>
          </Channel>
        </Object>
        <Object target="fadeStroke">
          <Channel name="alpha" type="float">
            <Key time="0" value="1" interpolation="linear"/>
            <Key time="60" value="0.5"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());

  auto tintFirst = KeyframeStopOf(html, "id=\"tintStroke\"", "0%");
  auto tintLast = KeyframeStopOf(html, "id=\"tintStroke\"", "100%");
  EXPECT_NE(tintFirst.find("stroke: #2563EB"), std::string::npos) << tintFirst;
  EXPECT_NE(tintFirst.find("stroke-opacity: 0.251"), std::string::npos) << tintFirst;
  EXPECT_NE(tintLast.find("stroke: #F97316"), std::string::npos) << tintLast;
  EXPECT_NE(tintLast.find("stroke-opacity: 0.5;"), std::string::npos) << tintLast;

  auto fadeFirst = KeyframeStopOf(html, "id=\"fadeStroke\"", "0%");
  auto fadeLast = KeyframeStopOf(html, "id=\"fadeStroke\"", "100%");
  EXPECT_NE(fadeFirst.find("stroke-opacity: 0.502"), std::string::npos) << fadeFirst;
  EXPECT_NE(fadeLast.find("stroke-opacity: 0.251"), std::string::npos) << fadeLast;
}

// Returns the opening tag of the innermost <svg> that encloses the tag containing `idMarker`, or an
// empty string when that tag is not inside an <svg>.
static std::string EnclosingSvgTag(const std::string& html, const std::string& idMarker) {
  auto idPos = html.find(idMarker);
  if (idPos == std::string::npos) {
    return "";
  }
  auto svgStart = html.rfind("<svg", idPos);
  if (svgStart == std::string::npos) {
    return "";
  }
  auto closePos = html.find("</svg>", svgStart);
  if (closePos == std::string::npos || closePos < idPos) {
    return "";
  }
  auto svgEnd = html.find('>', svgStart);
  return svgEnd == std::string::npos ? "" : html.substr(svgStart, svgEnd - svgStart + 1);
}

// The SVG viewport is sized for the static paint, so a stroke animated wider than its static width
// would be clipped by the viewport. Only a stroke-width animation changes the painted extent of an
// SVG shape, so only the <svg> hosting one lifts its clipping; SVGs animating paint that keeps the
// extent (such as stroke color) and static SVGs keep their viewport clipping.
CLI_TEST(PAGXHtmlTest, AnimationSvgHostingAnimatedShapeDoesNotClip) {
  const char* xml = R"(<pagx width="480" height="200">
    <Layer width="160" height="200">
      <Rectangle position="80,100" size="100,100"/>
      <Stroke id="growStroke" color="#2563EB" width="4"/>
    </Layer>
    <Layer x="160" width="160" height="200">
      <Rectangle position="80,100" size="100,100"/>
      <Stroke id="staticStroke" color="#F97316" width="4"/>
    </Layer>
    <Layer x="320" width="160" height="200">
      <Rectangle position="80,100" size="100,100"/>
      <Stroke id="tintStroke" color="#16A34A" width="4"/>
    </Layer>
    <Layer x="480" width="160" height="200">
      <Polystar type="polygon" pointCount="5" outerRadius="40" position="80,100"/>
      <Fill color="#FDE68A"/>
    </Layer>
    <Animations>
      <Animation id="strokeGrow" duration="60" frameRate="60" loop="once">
        <Object target="growStroke">
          <Channel name="width" type="float">
            <Key time="0" value="4" interpolation="linear"/>
            <Key time="60" value="24"/>
          </Channel>
        </Object>
        <Object target="tintStroke">
          <Channel name="color" type="color">
            <Key time="0" value="#16A34A" interpolation="linear"/>
            <Key time="60" value="#DC2626"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());

  auto widthSvg = EnclosingSvgTag(html, "id=\"growStroke\"");
  ASSERT_FALSE(widthSvg.empty());
  EXPECT_NE(widthSvg.find("overflow:visible"), std::string::npos) << widthSvg;

  // A colour channel does not widen the paint, so the viewport keeps its static clipping: only a
  // shape whose stroke can grow gets the clip lifted.
  auto colorSvg = EnclosingSvgTag(html, "id=\"tintStroke\"");
  ASSERT_FALSE(colorSvg.empty());
  EXPECT_EQ(colorSvg.find("overflow:visible"), std::string::npos) << colorSvg;

  // A stroke that nothing animates keeps the static clipping the exporter has always applied.
  auto staticSvg = EnclosingSvgTag(html, "stroke=\"#F97316\"");
  ASSERT_FALSE(staticSvg.empty());
  EXPECT_EQ(staticSvg.find("overflow:visible"), std::string::npos) << staticSvg;

  // A fill-only shape paints inside its bbox, so its clip stays as it is.
  auto fillSvg = EnclosingSvgTag(html, "fill=\"#FDE68A\"");
  ASSERT_FALSE(fillSvg.empty());
  EXPECT_EQ(fillSvg.find("overflow:visible"), std::string::npos) << fillSvg;
}

CLI_TEST(PAGXHtmlTest, AnimationStrokeWidthCorpusSvgDoesNotClip) {
  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/stroke/03_width.pagx"), opts);
  ASSERT_FALSE(html.empty());

  auto svgTag = EnclosingSvgTag(html, "id=\"widthStroke\"");
  ASSERT_FALSE(svgTag.empty());
  EXPECT_NE(svgTag.find("overflow:visible"), std::string::npos) << svgTag;
  // The viewport keeps the padding the exporter has always used for a centered stroke.
  EXPECT_NE(svgTag.find("viewBox=\"56 26 208 148\""), std::string::npos) << svgTag;
}

// Each mount maps its timeline offset onto the full CSS shorthand: the duration has to stay the
// animation's own length, and the offset has to show up as the delay (positive once, negative once,
// and as a wrapped negative delay for looping) with the iteration and direction that the loop mode
// asks for. Asserting only that an animation exists would pass even if the offset were dropped.
CLI_TEST(PAGXHtmlTest, AnimationCompositionMountedTimelines) {
  struct TimingCase {
    const char* file;
    const char* tagId;
    const char* shorthand;  // duration, easing, delay, iteration count, fill mode
  };
  // The easing column is always `linear`: a held channel declares `steps(1, end)` on its stops, so
  // the shorthand no longer has to carry one rule-wide curve.
  const TimingCase cases[] = {
      {"timing/04_offset_positive_once.pagx", "cardColor", "0.3333s linear 0.0833s 1 both"},
      {"timing/05_offset_positive_loop.pagx", "cardChild", "1s linear -0.75s infinite"},
      {"timing/06_offset_negative_once.pagx", "cardColor", "0.3333s linear -0.1667s 1 both"},
      {"timing/07_offset_ping_pong.pagx", "cardChild", "1s linear -1.75s infinite alternate"},
  };
  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  for (const auto& timingCase : cases) {
    auto html = LoadAndConvert(
        ProjectPath::Absolute(std::string("resources/pagx_to_html/animations/") + timingCase.file),
        opts);
    ASSERT_FALSE(html.empty()) << timingCase.file;
    auto tag = FindTagContaining(html, std::string("id=\"") + timingCase.tagId + "\"");
    ASSERT_FALSE(tag.empty()) << timingCase.file;
    EXPECT_NE(tag.find(timingCase.shorthand), std::string::npos)
        << timingCase.file << " -> " << tag;
  }
  // A negative once offset starts past the first key, so the first stop still has to be reached by
  // the wrapped window rather than by a shortened ramp.
  auto negative =
      LoadAndConvert(ProjectPath::Absolute(
                         "resources/pagx_to_html/animations/timing/06_offset_negative_once.pagx"),
                     opts);
  auto negativeRule = KeyframesRuleNamed(
      negative, AnimationNameOfTag(FindTagContaining(negative, "id=\"cardColor\"")));
  EXPECT_NE(negativeRule.find("75% { background-color: #0000FF;"), std::string::npos)
      << negativeRule;
  // The hold still steps: it is declared on the stops the shorthand no longer covers.
  EXPECT_NE(negativeRule.find("animation-timing-function: steps(1, end)"), std::string::npos)
      << negativeRule;
}

CLI_TEST(PAGXHtmlTest, AnimationCompositionSharedSlotsHaveIndependentPhases) {
  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute(
          "resources/pagx_to_html/animations/timing/08_offset_shared_animation.pagx"),
      opts);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("@keyframes"), std::string::npos);
  auto slotA = FindTagContaining(html, "id=\"cardChild\"");
  auto slotB = FindTagContaining(html, "id=\"cardChild__1\"");
  ASSERT_FALSE(slotA.empty());
  ASSERT_FALSE(slotB.empty());
  // Both slots run the same source animation but from different offsets, so the whole shorthand has
  // to differ: matching a bare "0.5s" would also hit a 0.5s duration and prove nothing.
  EXPECT_NE(slotA.find("1s linear 1 both"), std::string::npos) << slotA;
  EXPECT_EQ(slotA.find("0.5s"), std::string::npos) << slotA;
  EXPECT_NE(slotB.find("1s linear 0.5s 1 both"), std::string::npos) << slotB;
  // Separate keyframes, so each slot keeps its own phase instead of sharing one rule.
  EXPECT_NE(AnimationNameOfTag(slotA), AnimationNameOfTag(slotB)) << slotA << slotB;
}

CLI_TEST(PAGXHtmlTest, AnimationCompositionLayerVisibleWindow) {
  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/layer/06_visible.pagx"), opts);
  ASSERT_FALSE(html.empty());

  auto tag = FindTagContaining(html, "id=\"visChild\"");
  ASSERT_FALSE(tag.empty());
  EXPECT_NE(tag.find("animation:"), std::string::npos) << tag;
  EXPECT_EQ(KeyframeStopOf(html, "id=\"visChild\"", "0%"),
            "  0% { visibility: hidden; animation-timing-function: steps(1, end); }");
  EXPECT_EQ(KeyframeStopOf(html, "id=\"visChild\"", "50%"),
            "  50% { visibility: visible; animation-timing-function: steps(1, end); }");
  EXPECT_EQ(KeyframeStopOf(html, "id=\"visChild\"", "100%"), "  100% { visibility: hidden; }");
}

CLI_TEST(PAGXHtmlTest, AnimationVisibleRetainsInitiallyHiddenLayerContents) {
  const char* xml = R"(<pagx width="200" height="120">
    <Layer id="hiddenBox" visible="false" width="80" height="80">
      <Rectangle position="40,40" size="80,80"/>
      <Fill color="#2563EB"/>
    </Layer>
    <Animations>
      <Animation id="reveal" duration="60" frameRate="60" loop="once">
        <Object target="hiddenBox">
          <Channel name="visible" type="bool">
            <Key time="0" value="false" interpolation="hold"/>
            <Key time="30" value="true" interpolation="hold"/>
            <Key time="60" value="true" interpolation="hold"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"hiddenBox\"");
  ASSERT_FALSE(tag.empty());
  EXPECT_NE(tag.find("visibility:hidden"), std::string::npos) << tag;
  EXPECT_EQ(tag.find("display:none"), std::string::npos) << tag;
  EXPECT_NE(tag.find("animation:"), std::string::npos) << tag;
  EXPECT_NE(html.find("background-color:#2563EB"), std::string::npos);
  EXPECT_NE(KeyframeStopOf(html, "id=\"hiddenBox\"", "50%").find("visibility: visible"),
            std::string::npos);

  auto staticHtml = LoadXMLAndConvert(xml, opts, false);
  ASSERT_FALSE(staticHtml.empty());
  auto staticTag = FindTagContaining(staticHtml, "id=\"hiddenBox\"");
  EXPECT_NE(staticTag.find("display:none"), std::string::npos);
  EXPECT_EQ(staticHtml.find("background-color:#2563EB"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, AnimationGeometryCorpus) {
  struct GeometryCase {
    const char* file;
    const char* target;
    std::vector<const char*> first;
    std::vector<const char*> last;
  };
  const GeometryCase cases[] = {
      {"01_rectangle_size_width",
       "growRect",
       {"left: 120px", "width: 80px"},
       {"left: 40px", "width: 240px"}},
      {"02_rectangle_roundness", "roundRect", {"border-radius: 0px"}, {"border-radius: 60px"}},
      {"03_ellipse_size_width",
       "growEllipse",
       {"left: 120px", "width: 80px"},
       {"left: 40px", "width: 240px"}},
  };
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  for (const auto& geometry : cases) {
    std::string path = "resources/pagx_to_html/animations/geometry/";
    path += geometry.file;
    path += ".pagx";
    auto html = LoadAndConvert(ProjectPath::Absolute(path), options);
    ASSERT_FALSE(html.empty()) << geometry.file;
    std::string marker = std::string("id=\"") + geometry.target + "\"";
    auto tag = FindTagContaining(html, marker);
    ASSERT_FALSE(tag.empty()) << geometry.file;
    EXPECT_EQ(tag.rfind("<div", 0), 0u) << geometry.file;
    EXPECT_NE(tag.find("animation:"), std::string::npos) << geometry.file;
    // The frame emits left/top/width/height together, so assert each property on its own instead of
    // a contiguous snippet whose order is incidental.
    auto firstStop = KeyframeStopOf(html, marker, "0%");
    auto lastStop = KeyframeStopOf(html, marker, "100%");
    for (const char* expected : geometry.first) {
      EXPECT_NE(firstStop.find(expected), std::string::npos) << geometry.file << ' ' << expected;
    }
    for (const char* expected : geometry.last) {
      EXPECT_NE(lastStop.find(expected), std::string::npos) << geometry.file << ' ' << expected;
    }

    auto withoutAnimation = LoadAndConvert(ProjectPath::Absolute(path), options, false);
    EXPECT_EQ(withoutAnimation.find("@keyframes"), std::string::npos) << geometry.file;
    EXPECT_EQ(withoutAnimation.find("animation:"), std::string::npos) << geometry.file;
  }
}

CLI_TEST(PAGXHtmlTest, AnimationGeometryWidthSvgDoesNotClip) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer width="320" height="200">
      <Rectangle id="outlinedRect" position="160,100" size="80,120"/>
      <Stroke color="#2563EB" width="4"/>
    </Layer>
    <Animations>
      <Animation id="grow" duration="60" frameRate="60" loop="once">
        <Object target="outlinedRect">
          <Channel name="size.width" type="float">
            <Key time="0" value="80" interpolation="linear"/>
            <Key time="60" value="240"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"outlinedRect\"");
  ASSERT_FALSE(tag.empty());
  EXPECT_EQ(tag.rfind("<rect", 0), 0u);
  EXPECT_NE(tag.find("animation:"), std::string::npos);
  EXPECT_NE(EnclosingSvgTag(html, "id=\"outlinedRect\"").find("overflow:visible"),
            std::string::npos);
  // The frame emits x/y/width/height together, so check each property rather than one snippet.
  auto widthStop = KeyframeStopOf(html, "id=\"outlinedRect\"", "100%");
  EXPECT_NE(widthStop.find("x: 40px"), std::string::npos) << widthStop;
  EXPECT_NE(widthStop.find("width: 240px"), std::string::npos) << widthStop;
}

CLI_TEST(PAGXHtmlTest, AnimationTrimPathEndCorpus) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/geometry/04_trim_path_end.pagx"),
      options);
  ASSERT_FALSE(html.empty());
  auto pathTag = FindTagContaining(html, "id=\"trimPath\"");
  ASSERT_FALSE(pathTag.empty());
  EXPECT_EQ(pathTag.rfind("<path", 0), 0u);
  EXPECT_NE(pathTag.find("pathLength=\"1\""), std::string::npos);
  EXPECT_NE(pathTag.find("animation:"), std::string::npos);
  EXPECT_NE(KeyframeStopOf(html, "id=\"trimPath\"", "0%").find("stroke-dasharray: 1 0"),
            std::string::npos);
  auto last = KeyframeStopOf(html, "id=\"trimPath\"", "100%");
  EXPECT_NE(last.find("stroke-dasharray: 0 1"), std::string::npos) << last;
  EXPECT_NE(last.find("visibility: hidden"), std::string::npos) << last;
  auto withoutAnimation = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/geometry/04_trim_path_end.pagx"),
      options, false);
  EXPECT_EQ(withoutAnimation.find("@keyframes"), std::string::npos);
  EXPECT_EQ(withoutAnimation.find("pathLength=\"1\""), std::string::npos);
}

// One HTML/SVG tag can only carry one id, but it may be the rendering of several animated nodes:
// the Fill, the Stroke, a TrimPath and the shape itself all resolve to the same tag. Every animated
// node on it must keep its own keyframe rule, otherwise the later ones silently lose their animation.
CLI_TEST(PAGXHtmlTest, AnimationSharedSvgTagKeepsTrimAndStrokeWidth) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/stroke/06_trim_end_with_width.pagx"),
      options);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(CountOccurrences(html, "@keyframes "), 2u) << html;
  // The trim keyframes must still drive the dash pattern, and the width keyframes the stroke.
  EXPECT_NE(html.find("stroke-dasharray: 0 1"), std::string::npos) << html;
  EXPECT_NE(html.find("stroke-width: 24px"), std::string::npos) << html;
  // Both rules must be attached to the same <path>, which is the tag they both paint.
  auto pathTag = FindTagContaining(html, "id=\"strokeBoth\"");
  ASSERT_FALSE(pathTag.empty());
  EXPECT_EQ(CountOccurrences(pathTag, "animation:"), 1u) << pathTag;
  EXPECT_NE(pathTag.find("pagx_trimBoth_"), std::string::npos) << pathTag;
  EXPECT_NE(pathTag.find("pagx_strokeBoth_"), std::string::npos) << pathTag;
}

CLI_TEST(PAGXHtmlTest, AnimationSharedDivKeepsGeometryAndFill) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/animations/geometry/"
                                                   "05_size_width_with_fill.pagx"),
                             options);
  ASSERT_FALSE(html.empty());
  EXPECT_EQ(CountOccurrences(html, "@keyframes "), 2u) << html;
  // Geometry widens the box, the fill recolors it; both must survive on the single div.
  EXPECT_NE(html.find("width: 240px"), std::string::npos) << html;
  EXPECT_NE(html.find("background-color: #F97316"), std::string::npos) << html;
  // Both rules must be attached to the single div, which is the tag they both paint.
  auto divTag = FindTagContaining(html, "id=\"growRectFill\"");
  ASSERT_FALSE(divTag.empty());
  EXPECT_EQ(CountOccurrences(divTag, "animation:"), 1u) << divTag;
  EXPECT_NE(divTag.find("pagx_growRect_"), std::string::npos) << divTag;
  EXPECT_NE(divTag.find("pagx_growRectFill_"), std::string::npos) << divTag;
}

// A channel the runtime animates but the exporter has no CSS mapping for contributes nothing to the
// keyframes, so an object animating only such channels must not emit a @keyframes rule or attach
// an animation that would play empty stops.
CLI_TEST(PAGXHtmlTest, AnimationOnlyUnsupportedChannelsEmitsNoKeyframes) {
  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  // `scale.z` is the one Layer channel with no mapping (see the exemption in anim_coverage.py).
  const char* depthXml = R"(<pagx width="320" height="200">
    <Layer id="deepBox" x="60" y="40" width="90" height="90">
      <Rectangle position="45,45" size="90,90"/>
      <Fill color="#2563EB"/>
    </Layer>
    <Animations>
      <Animation id="depth" duration="60" frameRate="60" loop="once">
        <Object target="deepBox">
          <Channel name="scale.z" type="float">
            <Key time="0" value="1" interpolation="linear"/>
            <Key time="60" value="3"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  auto depthHtml = LoadXMLAndConvert(depthXml, opts);
  ASSERT_FALSE(depthHtml.empty());
  EXPECT_EQ(depthHtml.find("@keyframes"), std::string::npos) << depthHtml;
  EXPECT_EQ(depthHtml.find("animation:"), std::string::npos) << depthHtml;
  // NoiseStyle has no static export at all (the writer never references it), so its channels have no
  // CSS mapping and stay unexported. Built inline so the test does not depend on a corpus case.
  const char* noiseXml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle left="0" right="0" top="0" bottom="0"/>
      <Fill color="#F8FAFC"/>
      <NoiseStyle id="grain" density="0.5" size="2" seed="7"/>
    </Layer>
    <Animations>
      <Animation id="grainShift" duration="60" frameRate="60" loop="once">
        <Object target="grain">
          <Channel name="density" type="float">
            <Key time="0" value="0.2" interpolation="linear"/>
            <Key time="60" value="0.8"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  auto noiseHtml = LoadXMLAndConvert(noiseXml, opts);
  ASSERT_FALSE(noiseHtml.empty());
  EXPECT_EQ(noiseHtml.find("@keyframes"), std::string::npos) << noiseHtml;
  EXPECT_EQ(noiseHtml.find("animation:"), std::string::npos) << noiseHtml;
}

// Returns the `animation:` declaration value on the tag containing `idMarker`.
static std::string AnimationDeclOfTag(const std::string& html, const std::string& idMarker) {
  auto tag = FindTagContaining(html, idMarker);
  auto pos = tag.find("animation:");
  if (pos == std::string::npos) {
    return "";
  }
  auto end = tag.find_first_of(";\"", pos);
  return end == std::string::npos ? "" : tag.substr(pos, end - pos);
}

// Exports `animatedXml` twice: as is, and with `unsupportedChannelXml` removed. The supported
// channels must produce identical keyframes and animation timing in both, so an unsupported channel
// on the same object neither splits the supported keyframes nor overrides their easing.
static void ExpectUnsupportedChannelIgnored(const std::string& animatedXml,
                                            const std::string& unsupportedChannelXml,
                                            const std::string& idMarker) {
  auto pos = animatedXml.find(unsupportedChannelXml);
  ASSERT_NE(pos, std::string::npos);
  std::string supportedOnlyXml = animatedXml;
  supportedOnlyXml.erase(pos, unsupportedChannelXml.size());

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto mixedHtml = LoadXMLAndConvert(animatedXml, opts);
  auto supportedHtml = LoadXMLAndConvert(supportedOnlyXml, opts);
  ASSERT_FALSE(mixedHtml.empty());
  ASSERT_FALSE(supportedHtml.empty());

  auto supportedDecl = AnimationDeclOfTag(supportedHtml, idMarker);
  ASSERT_FALSE(supportedDecl.empty());
  EXPECT_EQ(AnimationDeclOfTag(mixedHtml, idMarker), supportedDecl);
  auto supportedRule = KeyframesRuleNamed(
      supportedHtml, AnimationNameOfTag(FindTagContaining(supportedHtml, idMarker)));
  ASSERT_FALSE(supportedRule.empty());
  EXPECT_EQ(
      KeyframesRuleNamed(mixedHtml, AnimationNameOfTag(FindTagContaining(mixedHtml, idMarker))),
      supportedRule);
}

CLI_TEST(PAGXHtmlTest, AnimationUnsupportedChannelKeepsLayerAlphaLinear) {
  // `scale.z` still has no mapping: it scales the z=0 plane before the rotation, so it cannot change
  // a rendered pixel.
  const char* depthChannel = R"(
        <Channel name="scale.z" type="float">
          <Key time="0" value="1" interpolation="linear"/>
          <Key time="30" value="2" interpolation="linear"/>
          <Key time="60" value="2"/>
        </Channel>)";
  std::string xml = std::string(R"(<pagx width="320" height="200">
    <Layer id="mixLayer" x="40" y="40" width="80" height="80">
      <Rectangle position="40,40" size="80,80"/>
      <Fill color="#2563EB"/>
    </Layer>
    <Animations>
      <Animation id="layerMix" duration="60" frameRate="60" loop="once">
        <Object target="mixLayer">
          <Channel name="alpha" type="float">
            <Key time="0" value="0.2" interpolation="linear"/>
            <Key time="60" value="1" interpolation="linear"/>
          </Channel>)") +
                    depthChannel + R"(
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  ExpectUnsupportedChannelIgnored(xml, depthChannel, "id=\"mixLayer\"");
}

CLI_TEST(PAGXHtmlTest, AnimationUnsupportedChannelKeepsLayerXBezier) {
  const char* depthChannel = R"(
        <Channel name="scale.z" type="float">
          <Key time="0" value="1" interpolation="linear"/>
          <Key time="20" value="2" interpolation="linear"/>
          <Key time="40" value="1" interpolation="linear"/>
          <Key time="60" value="1"/>
        </Channel>)";
  std::string xml = std::string(R"(<pagx width="320" height="200">
    <Layer id="mixSlide" x="40" y="60" width="80" height="80">
      <Rectangle position="40,40" size="80,80"/>
      <Fill color="#2563EB"/>
    </Layer>
    <Animations>
      <Animation id="slideMix" duration="60" frameRate="60" loop="once">
        <Object target="mixSlide">
          <Channel name="x" type="float">
            <Key time="0" value="40" interpolation="bezier" bezierOut="0.42,0" bezierIn="0.58,1"/>
            <Key time="60" value="200"/>
          </Channel>)") +
                    depthChannel + R"(
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  ExpectUnsupportedChannelIgnored(xml, depthChannel, "id=\"mixSlide\"");
}

CLI_TEST(PAGXHtmlTest, AnimationUnsupportedChannelKeepsStrokeWidthLinear) {
  // miterLimit is exported now, so the sample unsupported channel is the stroke cap (an enum the
  // exporter has no CSS mapping for).
  const char* unsupportedChannel = R"(
        <Channel name="cap" type="int">
          <Key time="0" value="1" interpolation="hold"/>
          <Key time="45" value="2" interpolation="hold"/>
          <Key time="60" value="2"/>
        </Channel>)";
  std::string xml = std::string(R"(<pagx width="320" height="200">
    <Layer width="320" height="200">
      <Path data="M 40 160 L 160 40 L 280 160"/>
      <Stroke id="mixStroke" color="#2563EB" width="8" join="miter"/>
    </Layer>
    <Animations>
      <Animation id="strokeMix" duration="60" frameRate="60" loop="once">
        <Object target="mixStroke">
          <Channel name="width" type="float">
            <Key time="0" value="8" interpolation="linear"/>
            <Key time="60" value="16"/>
          </Channel>)") +
                    unsupportedChannel + R"(
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  ExpectUnsupportedChannelIgnored(xml, unsupportedChannel, "id=\"mixStroke\"");
}

// PAGX composes a Group transform as
//   T(position) * R(rotation) * R(-skewAxis) * Shear(tan(-skew)) * R(skewAxis) * S(scale) * T(-anchor)
// (see BuildGroupMatrix). Each animated factor maps to its own CSS transform function in the same
// order, so the browser interpolates every factor independently, as the runtime does.
CLI_TEST(PAGXHtmlTest, AnimationGroupAnchorCorpus) {
  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/group/08_anchor_x.pagx"), opts);
  ASSERT_FALSE(html.empty());

  auto first = KeyframeStopOf(html, "id=\"anchorGroupX\"", "0%");
  auto last = KeyframeStopOf(html, "id=\"anchorGroupX\"", "100%");
  EXPECT_EQ(first, "  0% { transform: translate(180px, 60px) translate(0px, 0px); }");
  EXPECT_EQ(last, "  100% { transform: translate(180px, 60px) translate(-80px, 0px); }");
}

CLI_TEST(PAGXHtmlTest, AnimationGroupSkewCorpus) {
  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/group/09_skew.pagx"), opts);
  ASSERT_FALSE(html.empty());

  auto first = KeyframeStopOf(html, "id=\"skewGroup\"", "0%");
  auto last = KeyframeStopOf(html, "id=\"skewGroup\"", "100%");
  EXPECT_EQ(first, "  0% { transform: translate(120px, 60px) skewX(0deg); }");
  EXPECT_EQ(last, "  100% { transform: translate(120px, 60px) skewX(-45deg); }");
}

CLI_TEST(PAGXHtmlTest, AnimationGroupSkewAxisCorpus) {
  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/group/10_skew_axis.pagx"), opts);
  ASSERT_FALSE(html.empty());

  auto first = KeyframeStopOf(html, "id=\"skewAxisGroup\"", "0%");
  auto last = KeyframeStopOf(html, "id=\"skewAxisGroup\"", "100%");
  EXPECT_EQ(first,
            "  0% { transform: translate(120px, 40px) rotate(0deg) skewX(-30deg) rotate(0deg); }");
  EXPECT_EQ(
      last,
      "  100% { transform: translate(120px, 40px) rotate(-90deg) skewX(-30deg) rotate(90deg); }");
}

// The anchor is the pivot for rotation and scale, so an animated anchor under a static rotation
// must stay inside the rotated frame rather than becoming a plain screen-space translation.
CLI_TEST(PAGXHtmlTest, AnimationGroupAnchorKeepsRotationPivot) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer width="320" height="200">
      <Group id="pivotGroup" position="160,100" rotation="90">
        <Rectangle size="80,80"/>
        <Fill color="#2563EB"/>
      </Group>
    </Layer>
    <Animations>
      <Animation id="pivotShift" duration="60" frameRate="60" loop="once">
        <Object target="pivotGroup">
          <Channel name="anchor.x" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="40"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());

  EXPECT_EQ(KeyframeStopOf(html, "id=\"pivotGroup\"", "0%"),
            "  0% { transform: translate(160px, 100px) rotate(90deg) translate(0px, 0px); }");
  EXPECT_EQ(KeyframeStopOf(html, "id=\"pivotGroup\"", "100%"),
            "  100% { transform: translate(160px, 100px) rotate(90deg) translate(-40px, 0px); }");
}

// Every static factor stays in its slot while skew and anchor.y animate, which pins the full
// function order against BuildGroupMatrix.
CLI_TEST(PAGXHtmlTest, AnimationGroupSkewKeepsTransformOrder) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer width="320" height="200">
      <Group id="orderGroup" position="100,100" rotation="30" skewAxis="15" scale="2,2"
             anchor="10,20">
        <Rectangle size="40,40"/>
        <Fill color="#2563EB"/>
      </Group>
    </Layer>
    <Animations>
      <Animation id="orderShift" duration="60" frameRate="60" loop="once">
        <Object target="orderGroup">
          <Channel name="skew" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="20"/>
          </Channel>
          <Channel name="anchor.y" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="60" value="0"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());

  EXPECT_EQ(KeyframeStopOf(html, "id=\"orderGroup\"", "0%"),
            "  0% { transform: translate(100px, 100px) rotate(30deg) rotate(-15deg) skewX(0deg) "
            "rotate(15deg) scale(2) translate(-10px, -20px); }");
  EXPECT_EQ(
      KeyframeStopOf(html, "id=\"orderGroup\"", "100%"),
      "  100% { transform: translate(100px, 100px) rotate(30deg) rotate(-15deg) skewX(-20deg) "
      "rotate(15deg) scale(2) translate(-10px, 0px); }");
}

CLI_TEST(PAGXHtmlTest, AnimationSolidColorFillAndText) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="rectLayer" width="80" height="80">
      <Rectangle width="80" height="80"/>
      <Fill>
        <SolidColor id="bgCol" color="#FF0000"/>
      </Fill>
    </Layer>
    <Layer id="txtLayer" top="100" width="200" height="40">
      <TextBox width="200" height="40">
        <Text text="ColorText" fontFamily="Arial" fontSize="20"/>
        <Fill>
          <SolidColor id="txtCol" color="#00FF00"/>
        </Fill>
      </TextBox>
    </Layer>
    <Animations>
      <Animation id="colAnim" duration="60" frameRate="60" loop="loop">
        <Object target="bgCol">
          <Channel name="color" type="color">
            <Key time="0" value="#FF0000" interpolation="linear"/>
            <Key time="60" value="#0000FF"/>
          </Channel>
        </Object>
        <Object target="txtCol">
          <Channel name="color" type="color">
            <Key time="0" value="#00FF00" interpolation="linear"/>
            <Key time="60" value="#FFFF00"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());

  auto bg0 = KeyframeStopOf(html, "id=\"bgCol\"", "0%");
  ASSERT_FALSE(bg0.empty()) << html;
  EXPECT_NE(bg0.find("background-color: #FF0000; }"), std::string::npos) << bg0;
  auto bg100 = KeyframeStopOf(html, "id=\"bgCol\"", "100%");
  ASSERT_FALSE(bg100.empty()) << html;
  EXPECT_NE(bg100.find("background-color: #0000FF; }"), std::string::npos) << bg100;
  auto txt0 = KeyframeStopOf(html, "id=\"txtCol\"", "0%");
  ASSERT_FALSE(txt0.empty()) << html;
  EXPECT_NE(txt0.find("color: #00FF00; }"), std::string::npos) << txt0;
  auto txt100 = KeyframeStopOf(html, "id=\"txtCol\"", "100%");
  ASSERT_FALSE(txt100.empty()) << html;
  EXPECT_NE(txt100.find("color: #FFFF00; }"), std::string::npos) << txt100;

  auto bgTag = FindTagContaining(html, "id=\"bgCol\"");
  ASSERT_FALSE(bgTag.empty());
  EXPECT_NE(bgTag.find("animation:"), std::string::npos);

  auto txtTag = FindTagContaining(html, "id=\"txtCol\"");
  ASSERT_FALSE(txtTag.empty());
  EXPECT_NE(txtTag.find("animation:"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, AnimationSVGStrokeAndDashOffset) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="strokeLayer" width="200" height="200">
      <Path data="M 10 10 L 190 10 L 190 190"/>
      <Stroke id="st" color="#00FF00" width="4" dashes="10,5"/>
    </Layer>
    <Animations>
      <Animation id="dashAnim" duration="60" frameRate="60" loop="loop">
        <Object target="st">
          <Channel name="dashOffset" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="30"/>
          </Channel>
          <Channel name="color" type="color">
            <Key time="0" value="#00FF00" interpolation="linear"/>
            <Key time="60" value="#FF00FF"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());

  auto pathTag = FindTagContaining(html, "id=\"st\"");
  ASSERT_FALSE(pathTag.empty());
  EXPECT_EQ(pathTag.rfind("<path", 0), 0u);
  EXPECT_NE(pathTag.find("animation:"), std::string::npos);

  auto stroke0 = KeyframeStopOf(html, "id=\"st\"", "0%");
  ASSERT_FALSE(stroke0.empty()) << html;
  EXPECT_NE(stroke0.find("stroke: #00FF00; stroke-opacity: 1; stroke-dashoffset: 0; }"),
            std::string::npos)
      << stroke0;
  EXPECT_NE(html.find("100% { stroke: #FF00FF; stroke-opacity: 1; stroke-dashoffset: 30; }"),
            std::string::npos);
}

CLI_TEST(PAGXHtmlTest, AnimationGroupPreservation) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="parentLayer" width="200" height="200">
      <Group id="grp">
        <Rectangle width="60" height="60"/>
        <Fill color="#FF0000"/>
      </Group>
    </Layer>
    <Animations>
      <Animation id="grpAnim" duration="60" frameRate="60" loop="loop">
        <Object target="grp">
          <Channel name="alpha" type="float">
            <Key time="0" value="0.2" interpolation="linear"/>
            <Key time="60" value="1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());

  auto grpTag = FindTagContaining(html, "id=\"grp\"");
  ASSERT_FALSE(grpTag.empty());
  EXPECT_NE(grpTag.find("pagx-group"), std::string::npos);
  EXPECT_NE(grpTag.find("animation:pagx_grp_0 1s linear infinite"), std::string::npos);
}

// An id may contain `0px`; the coordinate rounding must not touch it, or the inline `animation` name
// stops matching the `@keyframes` rule it refers to and nothing animates.
CLI_TEST(PAGXHtmlTest, AnIdContainingPxIsNotRenamedByRounding) {
  const char* xml = R"(<pagx width="200" height="120">
    <Layer id="border0px" left="20" top="20" width="80" height="60">
      <Rectangle position="40,30" size="80,60"/><Fill color="#1D4ED8"/>
    </Layer>
    <Animations>
      <Animation id="slide" duration="60" frameRate="60" loop="once">
        <Object target="border0px">
          <Channel name="x" type="float">
            <Key time="0" value="0" interpolation="linear"/><Key time="60" value="40"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"border0px\"");
  ASSERT_FALSE(tag.empty()) << html;
  const auto name = AnimationNameOfTag(tag);
  ASSERT_FALSE(name.empty()) << tag;
  // The rule and the declaration have to agree, whatever the id spells.
  EXPECT_NE(html.find("@keyframes " + name), std::string::npos) << html;
}

// A real dash retains the static writer's priority; the unsupported trim is reported, not fatal.
CLI_TEST(PAGXHtmlTest, TrimOnADashedStrokeKeepsDashesAndWarns) {
  const char* xml = R"(<pagx width="200" height="120">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle left="0" right="0" top="0" bottom="0"/><Fill color="#FFFFFF"/>
    </Layer>
    <Layer left="0" right="0" top="0" bottom="0">
      <Path data="M 20 60 L 180 60"/>
      <Stroke id="s" color="#1D4ED8" width="6" dashes="6 4"/>
      <TrimPath id="t" start="0" end="0.6" offset="0" type="separate"/>
    </Layer>
    <Animations>
      <Animation id="grow" duration="60" frameRate="60" loop="once">
        <Object target="t">
          <Channel name="offset" type="float">
            <Key time="0" value="0" interpolation="linear"/><Key time="60" value="90"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  std::string error = {};
  testing::internal::CaptureStderr();
  auto html = pagx::HTMLExporter::ToHTML(*doc, TempDir(), pagx::HTMLOutputMode::Fragment, options,
                                         true, &error);
  const auto warning = testing::internal::GetCapturedStderr();
  EXPECT_FALSE(html.empty()) << error;
  EXPECT_TRUE(error.empty()) << error;
  EXPECT_NE(warning.find("trim was ignored on dashed stroke"), std::string::npos) << warning;
  const auto tag = FindTagContaining(html, "stroke-dasharray=\"6,4\"");
  ASSERT_FALSE(tag.empty()) << html;
  EXPECT_EQ(tag.find("pathLength="), std::string::npos) << tag;
  EXPECT_EQ(tag.find("stroke-dashoffset="), std::string::npos) << tag;
  EXPECT_EQ(html.find("@keyframes"), std::string::npos) << html;
}

static std::string TrimPaintInput(const std::string& contents) {
  return std::string(R"(<pagx width="200" height="120">
    <Layer left="0" right="0" top="0" bottom="0">)") +
         contents + R"(
    </Layer>
    <Animations>
      <Animation id="trimMotion" duration="60" frameRate="60" loop="once">
        <Object target="trim">
          <Channel name="end" type="float">
            <Key time="0" value="1" interpolation="linear"/>
            <Key time="60" value="0.5"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
}

CLI_TEST(PAGXHtmlTest, TrimDashFactsStayWithEachPaint) {
  const std::vector<std::string> paints = {
      R"(<Path data="M20 60L180 60"/>
        <Stroke color="#2563EB" width="6" dashes="6 4"/>
        <Stroke color="#BE123C" width="3"/>
        <TrimPath id="trim" start="0" end="1" type="separate"/>)",
      R"(<Path data="M20 60L180 60"/>
        <Stroke color="#2563EB" width="6" dashes="6 4"/>
        <Rectangle position="100,60" size="100,50"/>
        <Stroke color="#BE123C" width="3"/>
        <TrimPath id="trim" start="0" end="1" type="separate"/>)"};
  for (const auto& paint : paints) {
    auto doc = pagx::PAGXImporter::FromXML(TrimPaintInput(paint));
    ASSERT_TRUE(doc != nullptr);
    pagx::HTMLExportOptions options = {};
    options.extractStyleSheet = false;
    std::string error = {};
    testing::internal::CaptureStderr();
    const auto html = pagx::HTMLExporter::ToHTML(*doc, TempDir(), pagx::HTMLOutputMode::Fragment,
                                                 options, true, &error);
    const auto warning = testing::internal::GetCapturedStderr();
    EXPECT_FALSE(html.empty()) << error;
    EXPECT_TRUE(error.empty()) << error;
    EXPECT_NE(warning.find("trim was ignored on dashed stroke"), std::string::npos) << warning;
    const auto dashedTag = FindTagContaining(html, "stroke-dasharray=\"6,4\"");
    ASSERT_FALSE(dashedTag.empty()) << html;
    EXPECT_EQ(dashedTag.find("pathLength="), std::string::npos) << dashedTag;
    EXPECT_EQ(dashedTag.find("animation:"), std::string::npos) << dashedTag;
    const auto solidTag = FindTagContaining(html, "stroke=\"#BE123C\"");
    ASSERT_FALSE(solidTag.empty()) << html;
    EXPECT_NE(solidTag.find("pathLength=\"1\""), std::string::npos) << solidTag;
    EXPECT_FALSE(AnimationNameOfTag(solidTag).empty()) << solidTag;
  }
}

CLI_TEST(PAGXHtmlTest, TrimDoesNotRejectAnUnrelatedDashedPaint) {
  const auto xml = TrimPaintInput(R"(
    <Group>
      <Path data="M20 20L180 20"/>
      <Stroke color="#2563EB" width="6" dashes="6 4"/>
    </Group>
    <Group>
      <Path data="M20 60L180 60"/>
      <TrimPath id="trim" start="0" end="1" type="separate"/>
      <Stroke color="#BE123C" width="3"/>
    </Group>)");
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(doc != nullptr);
  std::string error = {};
  testing::internal::CaptureStderr();
  const auto html =
      pagx::HTMLExporter::ToHTML(*doc, TempDir(), pagx::HTMLOutputMode::Fragment, {}, true, &error);
  const auto warning = testing::internal::GetCapturedStderr();
  EXPECT_FALSE(html.empty()) << error;
  EXPECT_TRUE(error.empty()) << error;
  EXPECT_NE(html.find("@keyframes"), std::string::npos);
  EXPECT_EQ(warning.find("was ignored"), std::string::npos) << warning;
}

CLI_TEST(PAGXHtmlTest, DashTrimFallbackMatchesStaticAndKeepsOtherChannels) {
  for (const auto& pattern : std::vector<std::string>{"", "dashes=\"6 4\""}) {
    const auto xml = std::string(R"(<pagx width="200" height="120">
      <Layer left="0" right="0" top="0" bottom="0">
        <Path data="M20 60L180 60"/>
        <TrimPath id="window" start="0.25" end="0.75" type="separate"/>
        <Stroke id="outline" color="#2563EB" width="6" dashOffset="1" )") +
                     pattern + R"(/>
      </Layer>
      <Animations>
        <Animation id="paint" duration="120" frameRate="60" loop="once">
          <Object target="outline">
            <Channel name="dashOffset" type="float">
              <Key time="0" value="1" interpolation="linear"/><Key time="120" value="7"/>
            </Channel>
            <Channel name="width" type="float">
              <Key time="0" value="6" interpolation="linear"/><Key time="120" value="10"/>
            </Channel>
          </Object>
        </Animation>
        <Animation id="trim" duration="60" frameRate="60" loop="once">
          <Object target="window">
            <Channel name="offset" type="float">
              <Key time="0" value="0" interpolation="linear"/><Key time="60" value="90"/>
            </Channel>
          </Object>
        </Animation>
      </Animations>
    </pagx>)";
    for (bool animated : {false, true}) {
      auto doc = pagx::PAGXImporter::FromXML(xml);
      ASSERT_TRUE(doc != nullptr);
      pagx::HTMLExportOptions options = {};
      options.extractStyleSheet = false;
      std::string error = {};
      testing::internal::CaptureStderr();
      const auto html = pagx::HTMLExporter::ToHTML(*doc, TempDir(), pagx::HTMLOutputMode::Fragment,
                                                   options, animated, &error);
      const auto warning = testing::internal::GetCapturedStderr();
      ASSERT_FALSE(html.empty()) << error;
      EXPECT_TRUE(error.empty()) << error;
      const auto tag = FindTagContaining(html, "stroke=\"#2563EB\"");
      ASSERT_FALSE(tag.empty()) << html;
      if (!pattern.empty()) {
        EXPECT_NE(tag.find("stroke-dasharray=\"6,4\""), std::string::npos) << tag;
        EXPECT_EQ(tag.find("pathLength="), std::string::npos) << tag;
        EXPECT_NE(tag.find("stroke-dashoffset=\"1\""), std::string::npos) << tag;
        EXPECT_NE(warning.find("trim was ignored"), std::string::npos) << warning;
      } else {
        EXPECT_NE(tag.find("pathLength=\"1\""), std::string::npos) << tag;
        EXPECT_NE(tag.find("stroke-dashoffset=\"-0.25\""), std::string::npos) << tag;
        if (animated) {
          EXPECT_NE(warning.find("stroke dashOffset was ignored"), std::string::npos) << warning;
        }
      }
      if (animated) {
        EXPECT_NE(html.find("stroke-width: 10px"), std::string::npos) << html;
        EXPECT_NE(html.find(pattern.empty() ? "stroke-dashoffset: -0.5" : "stroke-dashoffset: 7"),
                  std::string::npos)
            << html;
      }
    }
  }
}

// An animated mask lives in the host's local space, where a host placed away from the origin paints
// at negative coordinates. Its region has to cover that space instead of starting at zero.
CLI_TEST(PAGXHtmlTest, AnimatedMaskRegionCoversNegativeLocalCoordinates) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/composite/19_mask_group_path.pagx"),
      options);
  ASSERT_FALSE(html.empty());
  auto maskAt = html.find("maskContentUnits=\"userSpaceOnUse\"");
  ASSERT_NE(maskAt, std::string::npos) << html;
  auto tagStart = html.rfind("<mask", maskAt);
  ASSERT_NE(tagStart, std::string::npos) << html;
  auto tag = html.substr(tagStart, maskAt - tagStart);
  // The region is the mask content's own bounds, so it may sit at a negative local coordinate and it
  // is never the document-sized rectangle a widened fallback would produce.
  EXPECT_EQ(tag.find("width=\"960\""), std::string::npos) << tag;
  EXPECT_NE(tag.find("x=\"38\""), std::string::npos) << tag;
}

// A segment can run past the window, and an eased one has already passed integers the linear
// reading of the window never reaches. Those crossings are real events and must be enumerated.
static std::string WindowPastPointCountXml(bool eased) {
  std::string keys = eased ? R"(<Key time="0" value="3" interpolation="bezier" bezierOut="0,1"/>
            <Key time="120" value="9" bezierIn="1,1"/>)"
                           : R"(<Key time="0" value="3" interpolation="linear"/>
            <Key time="120" value="9"/>)";
  std::string xml = R"(<pagx width="200" height="120">
      <Layer left="0" right="0" top="0" bottom="0">
        <Rectangle left="0" right="0" top="0" bottom="0"/><Fill color="#FFFFFF"/>
      </Layer>
      <Layer left="0" right="0" top="0" bottom="0">
        <Polystar id="st" type="star" pointCount="3" outerRadius="50" innerRadius="25"
                  position="100,60"/>
        <Fill color="#B91C1C"/>
      </Layer>
      <Animations>
        <Animation id="grow" duration="60" frameRate="60" loop="once">
          <Object target="st">
            <Channel name="pointCount" type="float">)" +
                    keys + R"(
            </Channel>
          </Object>
        </Animation>
      </Animations>
    </pagx>)";
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  return LoadXMLAndConvert(xml, options);
}

static size_t StarRuleStopCount(const std::string& html) {
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(FindTagContaining(html, "id=\"st\"")));
  size_t count = 0;
  for (size_t pos = rule.find("% {"); pos != std::string::npos; pos = rule.find("% {", pos + 1)) {
    ++count;
  }
  return count;
}

CLI_TEST(PAGXHtmlTest, PointCountCrossingsUseTheEasedValueAtTheWindowEnd) {

  auto linear = WindowPastPointCountXml(false);
  auto eased = WindowPastPointCountXml(true);
  ASSERT_FALSE(linear.empty());
  ASSERT_FALSE(eased.empty());
  // The window ends at frame 60 of a 0..120 segment: linear reaches 6, the ease-out reaches ~8.25, so
  // the eased rule has to pin the extra steps instead of stopping at 6.
  EXPECT_GT(StarRuleStopCount(eased), StarRuleStopCount(linear)) << eased;
}

// A layer pinned by `left` keeps that slot in the transform once a 3D channel drives it, and its own
// x rides on top: 100 + 20 at the start, 100 + 120 at the end.
CLI_TEST(PAGXHtmlTest, Animation3DPoseKeepsTheLayoutSlot) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(ProjectPath::Absolute("resources/pagx_to_html/animations/layer/"
                                                   "19_3d_pose_with_layout_slot.pagx"),
                             options);
  ASSERT_FALSE(html.empty());
  auto first = KeyframeStopOf(html, "id=\"slotBox\"", "0%");
  ASSERT_FALSE(first.empty()) << html;
  EXPECT_NE(first.find("translate3d(120px, 40px"), std::string::npos) << first;
  auto last = KeyframeStopOf(html, "id=\"slotBox\"", "100%");
  ASSERT_FALSE(last.empty()) << html;
  EXPECT_NE(last.find("translate3d(220px, 40px"), std::string::npos) << last;
}

// A host that lays out its own children cannot take the inner wrapper: the extra box would become the
// children's parent and replace the flex layout with normal flow. It keeps the outer route.
CLI_TEST(PAGXHtmlTest, InnerResidualWrapperAvoidsAFlexContainerHost) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle left="0" right="0" top="0" bottom="0"/><Fill color="#FFFFFF"/>
    </Layer>
    <Layer id="row" left="0" right="0" top="0" bottom="0" layout="horizontal">
      <InnerShadowFilter id="ring" offsetX="0" offsetY="0" blurX="0" blurY="0" color="#FF4D00"/>
      <BlurFilter id="soft" blurX="4" blurY="4"/>
      <Layer id="a" width="20" height="20"><Rectangle position="10,10" size="20,20"/><Fill color="#111827"/></Layer>
      <Layer id="b" width="20" height="20"><Rectangle position="10,10" size="20,20"/><Fill color="#1D4ED8"/></Layer>
    </Layer>
    <Animations>
      <Animation id="soften" duration="60" frameRate="60" loop="once">
        <Object target="soft">
          <Channel name="blurX" type="float">
            <Key time="0" value="4" interpolation="linear"/><Key time="60" value="10"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  ASSERT_NE(html.find("display:flex"), std::string::npos) << html;
  auto wrapperAt = html.find("inset:0;filter:url(#");
  ASSERT_NE(wrapperAt, std::string::npos) << html;
  // Outer route: the wrapper opens before the flex container, never inside it.
  EXPECT_LT(wrapperAt, html.find("display:flex")) << html;
  // The two children stay siblings of the container, so no extra box sits between them.
  EXPECT_EQ(CountOccurrences(html, "inset:0;filter:url(#"), static_cast<size_t>(1)) << html;
}

// The resource directory outlives one export: files the caller keeps beside the assets are not this
// export's to delete, so only the entries it regenerates are replaced.
CLI_TEST(PAGXHtmlTest, ExportToFileKeepsForeignFilesInTheResourceDirectory) {
  auto doc = pagx::PAGXImporter::FromFile(
      ProjectPath::Absolute("resources/pagx_to_html/unit/embedded_font_with_animation.pagx"));
  ASSERT_TRUE(doc != nullptr);
  auto base = TempDir() + "/ResourceMerge";
  std::filesystem::remove_all(base);
  std::filesystem::create_directories(base);
  auto htmlPath = base + "/card.html";
  pagx::HTMLExportOptions options;
  std::string error;
  ASSERT_TRUE(pagx::HTMLExporter::ToFile(*doc, htmlPath, options, &error)) << error;
  ASSERT_TRUE(std::filesystem::exists(base + "/card"));

  {
    std::ofstream keep(base + "/card/keep.txt", std::ios::binary);
    keep << "keep";
    std::ofstream nested(base + "/card/fonts/keep.txt", std::ios::binary);
    nested << "nested";
  }
  ASSERT_TRUE(pagx::HTMLExporter::ToFile(*doc, htmlPath, options, &error)) << error;
  EXPECT_TRUE(std::filesystem::exists(base + "/card/keep.txt"));
  EXPECT_EQ(ReadTextFile(base + "/card/keep.txt"), std::string("keep"));
  EXPECT_EQ(ReadTextFile(base + "/card/fonts/keep.txt"), std::string("nested"));
}

CLI_TEST(PAGXHtmlTest, FailedPublishKeepsForeignResourceEntries) {
  auto doc = pagx::PAGXImporter::FromFile(
      ProjectPath::Absolute("resources/pagx_to_html/unit/embedded_font_with_animation.pagx"));
  ASSERT_TRUE(doc != nullptr);
  const auto base = TempDir() + "/ForeignResourcesPublishFailure";
  std::filesystem::remove_all(base);
  std::filesystem::create_directories(base + "/card/fonts");
  std::filesystem::create_directories(base + "/card.html");
  {
    std::ofstream keep(base + "/card/keep.txt", std::ios::binary);
    keep << "previous";
    std::ofstream nested(base + "/card/fonts/keep.txt", std::ios::binary);
    nested << "nested";
    std::ofstream htmlMarker(base + "/card.html/keep.txt", std::ios::binary);
    htmlMarker << "html";
  }
  std::string error = {};
  EXPECT_FALSE(pagx::HTMLExporter::ToFile(*doc, base + "/card.html", {}, &error));
  EXPECT_NE(error.find("html into place"), std::string::npos) << error;
  EXPECT_EQ(ReadTextFile(base + "/card/keep.txt"), std::string("previous"));
  EXPECT_EQ(ReadTextFile(base + "/card/fonts/keep.txt"), std::string("nested"));
  EXPECT_EQ(ReadTextFile(base + "/card.html/keep.txt"), std::string("html"));
  EXPECT_FALSE(std::filesystem::exists(base + "/card.tmp"));
  EXPECT_FALSE(std::filesystem::exists(base + "/card.bak"));
  EXPECT_FALSE(std::filesystem::exists(base + "/card.html.tmp"));
}

// The staging names belong to the export only while it runs. A file that happens to sit there was not
// produced by it, so the export refuses instead of deleting it - and leaves the previous html alone.
CLI_TEST(PAGXHtmlTest, ExportToFileNeverDeletesAForeignStagingPath) {
  auto samplePath = ProjectPath::Absolute("spec/samples/animation.pagx");
  auto doc = pagx::PAGXImporter::FromFile(samplePath);
  ASSERT_TRUE(doc != nullptr);
  auto base = TempDir() + "/ForeignStaging";
  std::filesystem::remove_all(base);
  std::filesystem::create_directories(base);
  auto htmlPath = base + "/card.html";
  pagx::HTMLExportOptions options;
  std::string error;
  ASSERT_TRUE(pagx::HTMLExporter::ToFile(*doc, htmlPath, options, &error)) << error;
  const auto firstHtml = ReadTextFile(htmlPath);

  // Someone else's directory under the staging name.
  ASSERT_TRUE(std::filesystem::create_directories(base + "/card.tmp"));
  {
    std::ofstream keep(base + "/card.tmp/keep.txt", std::ios::binary);
    keep << "keep";
  }
  error.clear();
  EXPECT_FALSE(pagx::HTMLExporter::ToFile(*doc, htmlPath, options, &error));
  EXPECT_NE(error.find("refusing"), std::string::npos) << error;
  EXPECT_TRUE(std::filesystem::exists(base + "/card.tmp/keep.txt"));
  EXPECT_EQ(ReadTextFile(htmlPath), firstHtml);
}

// Exports the same sample through ToFile, which is the path callers use: the markup has to survive
// the write, and the assets must end up beside the html instead of in a staging directory.
CLI_TEST(PAGXHtmlTest, AnimationSampleFileExport) {
  auto samplePath = ProjectPath::Absolute("spec/samples/animation.pagx");
  auto doc = pagx::PAGXImporter::FromFile(samplePath);
  ASSERT_TRUE(doc != nullptr);
  auto base = TempDir() + "/AnimationSampleExport";
  std::filesystem::remove_all(base);
  std::filesystem::create_directories(base);
  auto htmlPath = base + "/sample.html";
  pagx::HTMLExportOptions options;
  std::string error;
  ASSERT_TRUE(pagx::HTMLExporter::ToFile(*doc, htmlPath, options, true, &error)) << error;
  ASSERT_TRUE(std::filesystem::exists(htmlPath));
  EXPECT_FALSE(std::filesystem::exists(base + "/sample.tmp"));
  auto html = ReadTextFile(htmlPath);
  ASSERT_FALSE(html.empty());

  EXPECT_EQ(CountOccurrences(html, "@keyframes "), 6u);
  EXPECT_NE(html.find("@keyframes pagx_pulseCircle_"), std::string::npos);
  EXPECT_NE(html.find("@keyframes pagx_dot1_"), std::string::npos);
  EXPECT_NE(html.find("@keyframes pagx_dot2_"), std::string::npos);
  EXPECT_NE(html.find("@keyframes pagx_dot3_"), std::string::npos);
  EXPECT_NE(html.find("@keyframes pagx_slidingBar_"), std::string::npos);
  EXPECT_NE(html.find("@keyframes pagx_labelText_"), std::string::npos);

  for (const char* id : {"pulseCircle", "dot1", "dot2", "dot3", "slidingBar", "labelText"}) {
    auto tag = FindTagContaining(html, std::string("id=\"") + id + "\"");
    EXPECT_FALSE(tag.empty()) << "Missing element id=" << id;
  }
}

CLI_TEST(PAGXHtmlTest, AnimationSVGMultiGeometryPainterUniqueIds) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="multiGeoLayer" width="200" height="200">
      <Rectangle position="40,40" size="40,40"/>
      <Ellipse position="120,120" size="40,40"/>
      <Stroke id="sharedStroke" color="#00FF00" width="4"/>
    </Layer>
    <Animations>
      <Animation id="strokeAnim" duration="60" frameRate="60" loop="loop">
        <Object target="sharedStroke">
          <Channel name="width" type="float">
            <Key time="0" value="2" interpolation="linear"/>
            <Key time="60" value="8"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());

  // No duplicate id="sharedStroke" in DOM; the second shape receives id="sharedStroke__1".
  EXPECT_EQ(CountOccurrences(html, "id=\"sharedStroke\""), 1u);
  EXPECT_EQ(CountOccurrences(html, "id=\"sharedStroke__1\""), 1u);

  auto firstTag = FindTagContaining(html, "id=\"sharedStroke\"");
  auto secondTag = FindTagContaining(html, "id=\"sharedStroke__1\"");
  ASSERT_FALSE(firstTag.empty());
  ASSERT_FALSE(secondTag.empty());
  EXPECT_NE(firstTag.find("animation:pagx_sharedStroke_0 1s linear infinite"), std::string::npos);
  EXPECT_NE(secondTag.find("animation:pagx_sharedStroke_0 1s linear infinite"), std::string::npos);
}

CLI_TEST(PAGXHtmlTest, AnimationPrecompTimelineEvaluationOffset) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="rootLayer" composition="@comp1" width="200" height="200"/>
    <Resources>
      <Composition id="comp1" width="200" height="200">
        <Layer id="innerLayer" width="100" height="100">
          <Rectangle width="100" height="100"/>
          <Fill color="#FF0000"/>
          <Timelines>
            <Animation ref="@innerAnim" evaluationOffset="18"/>
          </Timelines>
        </Layer>
      </Composition>
    </Resources>
    <Animations>
      <Animation id="innerAnim" duration="60" frameRate="60" loop="loop">
        <Object target="innerLayer">
          <Channel name="alpha" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());

  auto innerTag = FindTagContaining(html, "id=\"innerLayer\"");
  ASSERT_FALSE(innerTag.empty());
  // evaluationOffset="18" at 60fps -> 0.3s delay
  EXPECT_NE(innerTag.find("animation:pagx_innerLayer_0 1s linear 0.3s infinite"),
            std::string::npos);
}

CLI_TEST(PAGXHtmlTest, AnimationTextBoxContainerProps) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="txtLayer" width="200" height="200">
      <TextBox id="tb1" left="20" top="30" width="120" height="40">
        <Text text="Hello" fontFamily="Arial" fontSize="16"/>
        <Fill color="#112233"/>
      </TextBox>
    </Layer>
    <Animations>
      <Animation id="tbAnim" duration="60" frameRate="60" loop="loop">
        <Object target="tb1">
          <Channel name="alpha" type="float">
            <Key time="0" value="0.2" interpolation="linear"/>
            <Key time="60" value="1"/>
          </Channel>
          <Channel name="position.x" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="60" value="70"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());

  auto tbTag = FindTagContaining(html, "id=\"tb1\"");
  ASSERT_FALSE(tbTag.empty());
  EXPECT_NE(tbTag.find("animation:pagx_tb1_0 1s linear infinite"), std::string::npos);
  auto tb0 = KeyframeStopOf(html, "id=\"tb1\"", "0%");
  ASSERT_FALSE(tb0.empty()) << html;
  EXPECT_NE(tb0.find("opacity: 0.2; transform: translate(0px, 0px); }"), std::string::npos) << tb0;
  auto tb100 = KeyframeStopOf(html, "id=\"tb1\"", "100%");
  ASSERT_FALSE(tb100.empty()) << html;
  EXPECT_NE(tb100.find("opacity: 1; transform: translate(50px, 0px); }"), std::string::npos)
      << tb100;
}

// Repeater copy transforms and alpha live on per-copy divs. When SVG draws are coalesced for
// animation export, each copy's SVG must be emitted before its own wrapper closes.
CLI_TEST(PAGXHtmlTest, AnimatedRepeaterStrokeStaysInsideEachCopy) {
  const char* xml = R"(<pagx width="240" height="100">
    <Layer width="240" height="100">
      <Ellipse position="30,50" size="36,36"/>
      <Stroke id="repeatedStroke" color="#2563EB" width="4"/>
      <Repeater copies="3" position="70,0" startAlpha="0.8" endAlpha="0.2"/>
    </Layer>
    <Animations>
      <Animation id="strokeGrow" duration="60" frameRate="60" loop="once">
        <Object target="repeatedStroke">
          <Channel name="width" type="float">
            <Key time="0" value="4" interpolation="linear"/>
            <Key time="60" value="8"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  for (const char* id : {"repeatedStroke", "repeatedStroke__1", "repeatedStroke__2"}) {
    auto path = html.find(std::string("id=\"") + id + "\"");
    ASSERT_NE(path, std::string::npos) << id;
    auto wrapper = html.rfind("<div style=\"position:absolute", path);
    ASSERT_NE(wrapper, std::string::npos) << id;
    auto wrapperEnd = html.find("</div>", wrapper);
    ASSERT_NE(wrapperEnd, std::string::npos) << id;
    EXPECT_LT(path, wrapperEnd) << id;
    auto wrapperTagEnd = html.find('>', wrapper);
    ASSERT_NE(wrapperTagEnd, std::string::npos) << id;
    auto wrapperTag = html.substr(wrapper, wrapperTagEnd - wrapper + 1);
    EXPECT_NE(wrapperTag.find("opacity:"), std::string::npos) << id << wrapperTag;
  }
}

// Weaving used to look each target up by rescanning the whole body and rewriting it in place, so a
// document with many animated elements degraded badly. Every target must still receive its own
// declaration once the edits are batched into a single rebuild.
CLI_TEST(PAGXHtmlTest, ManyAnimationTargetsEachGetTheirDeclaration) {
  constexpr int kTargets = 40;
  std::string xml = "<pagx width=\"400\" height=\"400\">\n";
  for (int i = 0; i < kTargets; ++i) {
    xml += "  <Layer id=\"box" + std::to_string(i) + "\" left=\"" + std::to_string((i % 8) * 50) +
           "\" top=\"" + std::to_string((i / 8) * 50) +
           "\" width=\"40\" height=\"40\">\n"
           "    <Rectangle position=\"20,20\" size=\"40,40\"/>\n"
           "    <Fill color=\"#2563EB\"/>\n"
           "  </Layer>\n";
  }
  xml +=
      "  <Animations>\n    <Animation id=\"loop\" duration=\"60\" frameRate=\"60\" "
      "loop=\"loop\">\n";
  for (int i = 0; i < kTargets; ++i) {
    xml += "      <Object target=\"box" + std::to_string(i) +
           "\"><Channel name=\"alpha\" type=\"float\">"
           "<Key time=\"0\" value=\"1\" interpolation=\"linear\"/>"
           "<Key time=\"60\" value=\"0.2\"/></Channel></Object>\n";
  }
  xml += "    </Animation>\n  </Animations>\n</pagx>";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // Every target still gets its own declaration, but identical stops share one rule: 40 layers with
  // the same alpha animation must not emit 40 copies of the same @keyframes.
  EXPECT_EQ(CountOccurrences(html, "@keyframes "), 1u) << html;
  for (int i = 0; i < kTargets; ++i) {
    auto tag = FindTagContaining(html, "id=\"box" + std::to_string(i) + "\"");
    ASSERT_FALSE(tag.empty()) << i;
    EXPECT_EQ(CountOccurrences(tag, "animation:"), 1u) << i << tag;
  }
}

// A MergePath draw collapses its shapes into one <path>. That path is the only tag that can carry
// the painter's animation, so it needs the animated id or the keyframes have nowhere to attach.
CLI_TEST(PAGXHtmlTest, AnimationPainterOnMergedPathKeepsKeyframes) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="host" width="200" height="200">
      <Group>
        <Rectangle position="80,100" size="80,60"/>
        <Ellipse position="120,100" size="60,60"/>
        <MergePath mode="union"/>
        <Fill id="mergeFill" color="#2563EB"/>
      </Group>
    </Layer>
    <Animations>
      <Animation id="tint" duration="60" frameRate="60" loop="loop">
        <Object target="mergeFill">
          <Channel name="color" type="color">
            <Key time="0" value="#2563EB" interpolation="linear"/>
            <Key time="60" value="#F97316"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());
  auto rule = KeyframesRuleNamed(html, "pagx_mergeFill_0");
  ASSERT_FALSE(rule.empty()) << html;
  EXPECT_NE(rule.find("fill: #2563EB"), std::string::npos) << rule;
  EXPECT_NE(rule.find("fill: #F97316"), std::string::npos) << rule;
  EXPECT_NE(html.find("id=\"mergeFill\""), std::string::npos) << html;
  EXPECT_NE(html.find("animation:pagx_mergeFill_0"), std::string::npos) << html;
}

// An animated Group that holds only geometry is forced into its own DOM wrapper, so its geometry no
// longer propagates to the painter its parent would have used. That painter has to be forwarded,
// including when the Group sits inside a flattened Group rather than directly in the Layer.
CLI_TEST(PAGXHtmlTest, AnimationGroupNestedInGroupKeepsParentPainters) {
  const char* xml = R"(<pagx width="200" height="200">
    <Layer id="host" width="200" height="200">
      <Group>
        <Group id="innerBox">
          <Rectangle position="100,100" size="80,60"/>
        </Group>
      </Group>
      <Fill color="#DC2626"/>
    </Layer>
    <Animations>
      <Animation id="fade" duration="60" frameRate="60" loop="loop">
        <Object target="innerBox">
          <Channel name="alpha" type="float">
            <Key time="0" value="1" interpolation="linear"/>
            <Key time="60" value="0.4"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions opts;
  opts.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, opts);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"innerBox\"");
  ASSERT_FALSE(tag.empty()) << html;
  // The wrapper the animation needs must still carry the parent's paint.
  EXPECT_NE(tag.find("animation:"), std::string::npos) << tag;
  EXPECT_NE(html.find("#DC2626"), std::string::npos) << html;
}

// Animation CSS and @font-face rules are independent outputs. Emitting them from one buffer makes
// the animation depend on the font path staying intact: any change that skips or moves the font
// rules silently drops every keyframe.
CLI_TEST(PAGXHtmlTest, AnimationCssIsEmittedSeparatelyFromFontFace) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/unit/embedded_font_with_animation.pagx"),
      options);
  ASSERT_FALSE(html.empty());
  // The document really does produce both kinds of rules.
  ASSERT_NE(html.find("@font-face"), std::string::npos) << html;
  ASSERT_NE(html.find("@keyframes"), std::string::npos) << html;
  size_t styleStart = 0;
  bool sawFontBlock = false;
  bool sawAnimationBlock = false;
  while ((styleStart = html.find("<style>", styleStart)) != std::string::npos) {
    auto styleEnd = html.find("</style>", styleStart);
    ASSERT_NE(styleEnd, std::string::npos);
    auto block = html.substr(styleStart, styleEnd - styleStart);
    if (block.find("@font-face") != std::string::npos) {
      sawFontBlock = true;
      EXPECT_EQ(block.find("@keyframes"), std::string::npos)
          << "Keyframes must not ride along with the font rules";
    }
    if (block.find("@keyframes") != std::string::npos) {
      sawAnimationBlock = true;
    }
    styleStart = styleEnd;
  }
  EXPECT_TRUE(sawFontBlock);
  EXPECT_TRUE(sawAnimationBlock);

  // The animation must not depend on fonts being present at all: a document without embedded fonts
  // still has to emit its keyframes.
  auto textHtml = LoadAndConvert(
      ProjectPath::Absolute("resources/pagx_to_html/animations/fill/04_alpha_on_text.pagx"),
      options);
  ASSERT_FALSE(textHtml.empty());
  EXPECT_NE(textHtml.find("@keyframes"), std::string::npos) << textHtml;
  EXPECT_EQ(textHtml.find("@font-face"), std::string::npos) << textHtml;
}

CLI_TEST(PAGXHtmlTest, MultiGroupSVGDrawsCoalesceAndExpandStrokeBounds) {
  const char* xml = R"(<pagx width="200" height="160">
    <Layer matrix="2.66667,0,0,2.66667,0,0">
      <Group>
        <Path data="M2 8.5C7.66601 3.43217 16.334 3.43217 22 8.5"/>
        <Path data="M5.5 12.5C9.22606 9.31296 14.7739 9.31296 18.5 12.5"/>
        <Path data="M9 16.5C10.7726 15.1705 13.2274 15.1705 15 16.5"/>
        <Stroke id="wavesStroke" color="#60A5FA" width="2" cap="round"/>
      </Group>
      <Group>
        <Ellipse position="12,20" size="3.2,3.2"/>
        <Fill color="#60A5FA"/>
      </Group>
    </Layer>
    <Animations>
      <Animation id="strokeGrow" duration="60" frameRate="60" loop="once">
        <Object target="wavesStroke">
          <Channel name="width" type="float">
            <Key time="0" value="2" interpolation="linear"/>
            <Key time="60" value="3"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto html = LoadXMLAndConvert(xml);
  ASSERT_FALSE(html.empty());

  // Un-authored non-flex Layer width must expand from path control bounds (22) by the centered
  // stroke's own half width (1), not by the full stroke width.
  EXPECT_NE(html.find("width:24px;height:21.6px"), std::string::npos);

  // Both Groups render via SVG and should coalesce into a single <svg> element with an
  // integer-snapped viewBox so round-trip flex inference does not split them into stacked flex
  // children.
  size_t firstSvg = html.find("<svg");
  ASSERT_NE(firstSvg, std::string::npos);
  EXPECT_EQ(html.find("<svg", firstSvg + 4), std::string::npos);
  EXPECT_NE(html.find("viewBox=\"0 1 24 21\""), std::string::npos);

  pagx::HTMLExportOptions staticOptions;
  auto staticHtml = LoadXMLAndConvert(xml, staticOptions, false);
  EXPECT_EQ(CountOccurrences(staticHtml, "<svg"), 2u);
  EXPECT_EQ(staticHtml.find("@keyframes"), std::string::npos);
}

// A matrix3D channel is the layer's whole transform and the frame applies the layer's own anchor to
// it, so a layer that carries an anchor is not a reason to drop the channel.
CLI_TEST(PAGXHtmlTest, AnimationMatrix3DOnAnchoredLayerIsExported) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle left="0" right="0" top="0" bottom="0"/>
      <Fill color="#F8FAFC"/>
    </Layer>
    <Layer id="anchored3DBox" x="120" y="60" width="80" height="80" perspective="400"
           anchor="40,40,0">
      <Polystar type="polygon" pointCount="4" outerRadius="44" position="40,40"/>
      <Fill color="#4F46E5"/>
    </Layer>
    <Animations>
      <Animation id="anchoredTurn" duration="60" frameRate="60" loop="once">
        <Object target="anchored3DBox">
          <Channel name="matrix3D" type="matrix3D">
            <Key time="0" value="1,0,0,0,0,1,0,0,0,0,1,0,120,60,0,1" interpolation="linear"/>
            <Key time="60" value="0.5,0,-0.866,0,0,1,0,0,0.866,0,0.5,0,120,60,0,1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"anchored3DBox\"");
  ASSERT_FALSE(tag.empty()) << html;
  auto name = AnimationNameOfTag(tag);
  ASSERT_FALSE(name.empty()) << tag;
  auto rule = KeyframesRuleNamed(html, name);
  ASSERT_FALSE(rule.empty()) << html;
  EXPECT_NE(rule.find("matrix3d("), std::string::npos) << rule;
  // At 100% the affine part is a 60 degree turn about Y, and the anchor conjugates its translation:
  // the authored (120,60,0) becomes (140,60,34.641). Asserting the authored value instead would pass
  // with or without the anchor, since the identity linear part leaves the translation untouched.
  auto endStop = rule.find("100% {");
  ASSERT_NE(endStop, std::string::npos) << rule;
  auto endStopDecls = rule.substr(endStop, rule.find('}', endStop) - endStop);
  EXPECT_NE(endStopDecls.find("140,60"), std::string::npos) << endStopDecls;
}

// `none` means "hold", exactly like `hold`, so a `none` key must not force its own stepped rule onto
// the linear channel it shares a stop with.
CLI_TEST(PAGXHtmlTest, InterpolationNoneDoesNotStepTheLinearChannel) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadAndConvert(
      ProjectPath::Absolute(
          "resources/pagx_to_html/animations/boundary/07_interpolation_none_next_to_linear.pagx"),
      options);
  ASSERT_FALSE(html.empty());
  auto tag = FindTagContaining(html, "id=\"holdAlphaSlide\"");
  ASSERT_FALSE(tag.empty()) << html;
  // The held alpha keeps its step, the slide keeps a linear rule.
  auto alphaStop = html.find("100% { opacity: 1; }");
  ASSERT_NE(alphaStop, std::string::npos) << html;
  auto alphaStart = html.rfind("@keyframes ", alphaStop);
  ASSERT_NE(alphaStart, std::string::npos) << html;
  auto alphaEnd = html.find("\n}\n", alphaStop);
  ASSERT_NE(alphaEnd, std::string::npos) << html;
  auto alphaRule = html.substr(alphaStart, alphaEnd - alphaStart);
  EXPECT_NE(alphaRule.find("steps(1, end)"), std::string::npos) << alphaRule;
  auto slideStop = html.find("100% { transform: translate(160px, 0px); }");
  ASSERT_NE(slideStop, std::string::npos) << html;
  auto slideStart = html.rfind("@keyframes ", slideStop);
  ASSERT_NE(slideStart, std::string::npos) << html;
  auto slideEnd = html.find("\n}\n", slideStop);
  ASSERT_NE(slideEnd, std::string::npos) << html;
  auto slideRule = html.substr(slideStart, slideEnd - slideStart);
  EXPECT_EQ(slideRule.find("steps(1, end)"), std::string::npos) << slideRule;
}

// ToFile stages the assets under "<stem>.tmp" and only moves them next to the html once the whole
// document rendered. The markup therefore has to reference the final folder, and nothing staged may
// survive a successful export.
CLI_TEST(PAGXHtmlTest, ExportToFileStagesResourcesBesideTheHtml) {
  auto base = TempDir() + "/StagedExport";
  std::filesystem::remove_all(base);
  std::filesystem::create_directories(base);
  auto htmlPath = base + "/card.html";
  auto resourceDir = base + "/card";
  auto doc = pagx::PAGXImporter::FromFile(
      ProjectPath::Absolute("resources/pagx_to_html/unit/embedded_font_with_animation.pagx"));
  ASSERT_TRUE(doc != nullptr);
  pagx::HTMLExportOptions options;
  std::string error;
  ASSERT_TRUE(pagx::HTMLExporter::ToFile(*doc, htmlPath, options, &error)) << error;
  EXPECT_TRUE(std::filesystem::exists(htmlPath));
  EXPECT_TRUE(std::filesystem::exists(resourceDir + "/fonts"));
  EXPECT_FALSE(std::filesystem::exists(base + "/card.tmp"));
  EXPECT_FALSE(std::filesystem::exists(base + "/card.bak"));
  auto html = ReadTextFile(htmlPath);
  EXPECT_NE(html.find("card/fonts/"), std::string::npos) << html;
  EXPECT_EQ(html.find(".tmp"), std::string::npos) << html;
}

// A failed export must not leave the staged assets behind, and must not touch the folder the
// previous successful export produced.
CLI_TEST(PAGXHtmlTest, ExportToFileKeepsPreviousResourcesWhenItFails) {
  auto base = TempDir() + "/StagedFailure";
  std::filesystem::remove_all(base);
  auto resourceDir = base + "/card";
  std::filesystem::create_directories(resourceDir + "/fonts");
  {
    std::ofstream marker(resourceDir + "/fonts/marker.txt");
    marker << "previous";
  }
  // Point the html path at a directory: the write fails after the assets were staged.
  std::filesystem::create_directories(base + "/card.html");
  auto doc = pagx::PAGXImporter::FromFile(
      ProjectPath::Absolute("resources/pagx_to_html/unit/embedded_font_with_animation.pagx"));
  ASSERT_TRUE(doc != nullptr);
  pagx::HTMLExportOptions options;
  std::string error;
  EXPECT_FALSE(pagx::HTMLExporter::ToFile(*doc, base + "/card.html", options, &error));
  EXPECT_FALSE(error.empty());
  EXPECT_FALSE(std::filesystem::exists(base + "/card.tmp"));
  EXPECT_FALSE(std::filesystem::exists(base + "/card.bak"));
  EXPECT_TRUE(std::filesystem::exists(resourceDir + "/fonts/marker.txt"));
}

// The declaration body of every stop in a `@keyframes` rule, in document order.
static std::vector<std::string> KeyframeStopBodies(const std::string& rule) {
  std::vector<std::string> bodies = {};
  size_t pos = 0;
  while ((pos = rule.find("{ ", pos)) != std::string::npos) {
    size_t end = rule.find(" }", pos);
    if (end == std::string::npos) {
      break;
    }
    bodies.push_back(rule.substr(pos + 2, end - pos - 2));
    pos = end + 2;
  }
  return bodies;
}

// A paused mount holds every visible property, not just the play state: a capture that drives the
// timeline must not reflow the line, retint a glyph or shift a position.
CLI_TEST(PAGXHtmlTest, AnimationPausedCompositionKeepsMixedTextStill) {
  const char* xml = R"(<pagx width="320" height="200">
    <Resources>
      <Composition id="card" width="320" height="200">
        <Layer left="0" right="0" top="0" bottom="0">
          <Text id="mixedBody" text="MIXED" fontFamily="Arial" fontStyle="Bold" fontSize="34"
                letterSpacing="0" position="40,110"/>
          <TextModifier id="mixedMod" position="0,-12" fillColor="#9333EA">
            <RangeSelector id="mixedSel" start="0" end="1" offset="0" unit="percentage"
                           shape="rampUp"/>
          </TextModifier>
          <Fill color="#BE123C"/>
        </Layer>
        <Animations>
          <Animation id="mixedText" duration="60" frameRate="60" loop="once">
            <Object target="mixedBody">
              <Channel name="fontSize" type="float">
                <Key time="0" value="34" interpolation="linear"/>
                <Key time="60" value="46"/>
              </Channel>
            </Object>
            <Object target="mixedSel">
              <Channel name="start" type="float">
                <Key time="0" value="0" interpolation="linear"/>
                <Key time="60" value="0.3"/>
              </Channel>
              <Channel name="end" type="float">
                <Key time="0" value="1" interpolation="linear"/>
                <Key time="60" value="0.85"/>
              </Channel>
            </Object>
            <Object target="mixedMod">
              <Channel name="fillColor" type="color">
                <Key time="0" value="#9333EA" interpolation="linear"/>
                <Key time="60" value="#0891B2"/>
              </Channel>
            </Object>
          </Animation>
        </Animations>
      </Composition>
    </Resources>
    <Layer x="0" y="0" width="320" height="200" composition="@card">
      <Timelines><Animation ref="@mixedText" playing="false"/></Timelines>
    </Layer>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // The per-glyph rule is the one that rewrites `font-size` and the glyph's offset.
  size_t ruleStart = html.find("@keyframes");
  ASSERT_NE(ruleStart, std::string::npos) << html;
  std::string glyphRule = {};
  while (ruleStart != std::string::npos) {
    size_t ruleEnd = html.find("\n}\n", ruleStart);
    if (ruleEnd == std::string::npos) {
      break;
    }
    auto body = html.substr(ruleStart, ruleEnd - ruleStart);
    if (body.find("font-size") != std::string::npos) {
      glyphRule = body;
      break;
    }
    ruleStart = html.find("@keyframes", ruleStart + 1);
  }
  ASSERT_FALSE(glyphRule.empty()) << html;
  auto bodies = KeyframeStopBodies(glyphRule);
  ASSERT_GE(bodies.size(), static_cast<size_t>(2)) << glyphRule;
  // Every stop is the same state: font size, glyph offset and colour all come from the held frame.
  for (const auto& body : bodies) {
    EXPECT_EQ(body, bodies.front()) << glyphRule;
  }
}

// A paused mount holds one alpha even where the original timeline had duplicate keys: the boundary
// jump those keys describe must not be published, or a seek to it changes the held pose.
CLI_TEST(PAGXHtmlTest, AnimationPausedMountIgnoresDuplicateAlphaKeys) {
  const char* xml = R"(<pagx width="200" height="200">
    <Resources>
      <Composition id="card" width="80" height="80">
        <Layer id="held" left="0" right="0" top="0" bottom="0" groupOpacity="false">
          <Rectangle position="40,40" size="80,80"/>
          <Fill color="#1D4ED8"/>
        </Layer>
        <Animations>
          <Animation id="jump" duration="60" frameRate="60" loop="once">
            <Object target="held">
              <Channel name="alpha" type="float">
                <Key time="0" value="0.2" interpolation="linear"/>
                <Key time="30" value="0.5" interpolation="linear"/>
                <Key time="30" value="1" interpolation="linear"/>
                <Key time="60" value="1"/>
              </Channel>
            </Object>
          </Animation>
        </Animations>
      </Composition>
    </Resources>
    <Layer x="0" y="0" width="80" height="80" composition="@card">
      <Timelines><Animation ref="@jump" playing="false"/></Timelines>
    </Layer>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto ruleStart = html.find("@keyframes");
  ASSERT_NE(ruleStart, std::string::npos) << html;
  auto ruleEnd = html.find("\n}\n", ruleStart);
  ASSERT_NE(ruleEnd, std::string::npos) << html;
  auto rule = html.substr(ruleStart, ruleEnd - ruleStart);
  // No boundary jump: a duplicate key on the original timeline has nothing to jump to here.
  EXPECT_EQ(rule.find("steps(1, end)"), std::string::npos) << rule;
  auto bodies = KeyframeStopBodies(rule);
  ASSERT_GE(bodies.size(), static_cast<size_t>(2)) << rule;
  for (const auto& body : bodies) {
    EXPECT_EQ(body, bodies.front()) << rule;
  }
}

// Roundness only moves a polystar's bezier handles, and every handle is affine in it: with a fixed
// point count the outline interpolates straight between two keys. The exporter used to sample a
// 4-frame grid here (a 2-key animation became 16 stops); a count change is the only thing that
// alters the command structure and still needs those stops.
CLI_TEST(PAGXHtmlTest, AnimationPolystarRoundnessKeepsItsTwoKeys) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Polystar id="starRound" position="160,100" type="star" pointCount="5" outerRadius="85"
                innerRadius="22" rotation="-90"/>
      <Fill color="#B45309"/>
    </Layer>
    <Animations>
      <Animation id="geoAnim" duration="60" frameRate="60" loop="once">
        <Object target="starRound">
          <Channel name="innerRoundness" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto rule =
      KeyframesRuleNamed(html, AnimationNameOfTag(FindTagContaining(html, "id=\"starRound\"")));
  ASSERT_FALSE(rule.empty()) << html;
  // Two keys, no grid between them.
  EXPECT_EQ(CountOccurrences(rule, "d: path("), 2u) << rule;
  auto bodies = KeyframeStopBodies(rule);
  ASSERT_EQ(bodies.size(), 2u) << rule;
  // Both stops are curves: a zero roundness collapsing to straight `L` segments would be a
  // different command structure, which CSS cannot interpolate.
  EXPECT_NE(bodies.front().find("C"), std::string::npos) << bodies.front();
  EXPECT_EQ(bodies.front().find("L"), std::string::npos) << bodies.front();
  EXPECT_NE(bodies.back().find("C"), std::string::npos) << bodies.back();
}

// The alpha decay clamps its normalized index. With the offset animating, that bend moves with it, so
// the expression has to carry the clamp instead of letting two stops interpolate across it: at
// offset 0 the first copy is still fully opaque, while a straight interpolation of the endpoints
// would have reduced it to 5/6.
static float RepeaterAlphaAt(float offset) {
  const float normalized = std::clamp((0.0f + offset) / 3.0f, 0.0f, 1.0f);
  return 1.0f + (0.0f - 1.0f) * normalized;
}

CLI_TEST(PAGXHtmlTest, AnimationRepeaterAlphaClampFollowsTheOffset) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle id="repShape" position="40,100" size="40,40"/>
      <Fill color="#1D4ED8"/>
      <Repeater id="repFade" copies="3" offset="-1" anchor="0,0" position="56,0"
                rotation="0" scale="1,1" startAlpha="1" endAlpha="0"/>
    </Layer>
    <Animations>
      <Animation id="fadeAnim" duration="60" frameRate="60" loop="once">
        <Object target="repFade">
          <Channel name="offset" type="float">
            <Key time="0" value="-1" interpolation="linear"/>
            <Key time="60" value="1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // The lowest copy has index 0, so its normalized position is `offset / 3` and it is the one the
  // clamp protects.
  auto firstCopy = KeyframesRuleNamed(html, "pagx_repFade_copy2_2");
  ASSERT_FALSE(firstCopy.empty()) << html;
  EXPECT_NE(firstCopy.find("clamp(0, calc((var(--pagx_rep_repFade-off) + 0) / 3), 1)"),
            std::string::npos)
      << firstCopy;
  // No stop carries a baked opacity: the whole curve is the expression.
  EXPECT_EQ(firstCopy.find("opacity: 0."), std::string::npos) << firstCopy;
  // The slope prints as a subtraction, so the start value and the step stay distinguishable
  // (`1 - 1 * clamp(...)` rather than `1 + (-1) * clamp(...)`); both evaluate to the same number.
  EXPECT_EQ(firstCopy.find("+ (-"), std::string::npos) << firstCopy;
  EXPECT_NE(firstCopy.find("1 - 1 * clamp(0,"), std::string::npos) << firstCopy;
  // What the browser computes across the window: clamped at 0 below the edge, then a ramp.
  EXPECT_NEAR(RepeaterAlphaAt(-1.0f), 1.0f, 1e-6f);
  EXPECT_NEAR(RepeaterAlphaAt(0.0f), 1.0f, 1e-6f);
  EXPECT_NEAR(RepeaterAlphaAt(1.0f), 2.0f / 3.0f, 1e-6f);
}

// `n = ceil(copies)` only changes where the count crosses an integer, and the runtime keeps drawing
// the same copies between two crossings. Every stop therefore has to sit on a real crossing: the
// eight-frame grid this rule used to carry added stops no source event ever pointed at, and only a
// structural assertion can catch that - the rendered frames are identical either way.
CLI_TEST(PAGXHtmlTest, AnimationRepeaterCopiesKeepOnlyTheirCrossings) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle id="repShape" position="40,100" size="40,40"/>
      <Fill color="#1D4ED8"/>
      <Repeater id="copyCount" copies="1" offset="0" anchor="0,0" position="60,0"
                rotation="0" scale="1,1" startAlpha="1" endAlpha="1"/>
    </Layer>
    <Animations>
      <Animation id="countAnim" duration="60" frameRate="60" loop="once">
        <Object target="copyCount">
          <Channel name="copies" type="float">
            <Key time="0" value="1" interpolation="linear"/>
            <Key time="60" value="5"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  auto firstCopy = FindTagContaining(html, "id=\"copyCount_copy0\"");
  ASSERT_FALSE(firstCopy.empty()) << html;
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(firstCopy));
  ASSERT_FALSE(rule.empty()) << html;
  // The authored two keys plus one stop before and after each integer crossing (2 -> 5 at frames
  // 15/30/45): nine stops, and nothing between them.
  EXPECT_EQ(KeyframeStopBodies(rule).size(), static_cast<size_t>(9)) << rule;
  // A leading newline and two spaces pin the whole stop, so `100%` cannot satisfy `0%` and
  // `26.6667%` cannot satisfy `6.6667%`.
  for (const char* percent :
       {"0%", "1.6667%", "25%", "26.6667%", "50%", "51.6667%", "75%", "76.6667%", "100%"}) {
    EXPECT_NE(rule.find(std::string("\n  ") + percent + " {"), std::string::npos)
        << percent << rule;
  }
  // A four-frame grid would land here, and no crossing is at those times.
  for (const char* grid : {"6.6667%", "13.3333%", "40%", "90%"}) {
    EXPECT_EQ(rule.find(std::string("\n  ") + grid + " {"), std::string::npos) << grid << rule;
  }
}

// A sliding offset moves each copy's exponent with it: `prog = index + offset(t)`, so the exponent
// is `calc(var(--off) + index)` and the rigid part is a `calc()` over the same variable. Both
// variables keep their own authored keys and their own curves - the offset eases, the scale does not.
CLI_TEST(PAGXHtmlTest, AnimationRepeaterOffsetMovesTheExponent) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle id="repShape" position="40,100" size="40,40"/>
      <Fill color="#1D4ED8"/>
      <Repeater id="rep" copies="4" offset="0" anchor="0,0" position="56,0"
                rotation="0" scale="1,1" startAlpha="1" endAlpha="1"/>
    </Layer>
    <Animations>
      <Animation id="repAnim" duration="60" frameRate="60" loop="once">
        <Object target="rep">
          <Channel name="offset" type="float">
            <Key time="0" value="0" interpolation="bezier" bezierOut="0.42,0"/>
            <Key time="60" value="1" bezierIn="0.58,1"/>
          </Channel>
          <Channel name="scale.x" type="float">
            <Key time="0" value="1" interpolation="linear"/>
            <Key time="60" value="1.5"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // Both variables are registered numbers, and each keeps its own curve.
  EXPECT_NE(html.find("@property --pagx_rep_rep-off {\n  syntax: '<number>';"), std::string::npos)
      << html;
  auto offsetRule = KeyframesRuleNamed(html, "pagx_rep_rep-off_kf");
  auto scaleRule = KeyframesRuleNamed(html, "pagx_rep_rep-sx_kf");
  ASSERT_FALSE(offsetRule.empty()) << html;
  ASSERT_FALSE(scaleRule.empty()) << html;
  EXPECT_NE(offsetRule.find("animation-timing-function: cubic-bezier(0.42, 0, 0.58, 1)"),
            std::string::npos)
      << offsetRule;
  EXPECT_EQ(scaleRule.find("animation-timing-function"), std::string::npos) << scaleRule;
  // The copy raises the scale to a moving exponent and slides along the same variable.
  auto copyRule = KeyframesRuleNamed(html, "pagx_rep_copy0_0");
  ASSERT_FALSE(copyRule.empty()) << html;
  EXPECT_NE(copyRule.find("translate(calc(168px + var(--pagx_rep_rep-off) * 56px)"),
            std::string::npos)
      << copyRule;
  EXPECT_NE(
      copyRule.find("scale(pow(var(--pagx_rep_rep-sx), calc(var(--pagx_rep_rep-off) + 3)), 1)"),
      std::string::npos)
      << copyRule;
  // Nothing varies inside the copy rule, so it needs no curve of its own.
  EXPECT_EQ(copyRule.find("animation-timing-function"), std::string::npos) << copyRule;
  EXPECT_EQ(KeyframeStopBodies(copyRule).size(), static_cast<size_t>(2)) << copyRule;
  // Midpoint: the offset eases to 0.5, so the exponent is 3.5 and the scale reaches 1.25^3.5.
  constexpr float kMidScale = 1.25f;
  constexpr float kMidExponent = 3.5f;
  EXPECT_NEAR(std::pow(kMidScale, kMidExponent), 2.1837f, 1e-3f);
  // A frozen exponent would give 1.9531 and a linear scale 1.875; neither is what the shape does.
  EXPECT_NEAR(std::pow(kMidScale, 3.0f), 1.953125f, 1e-5f);
}

// A copy's scale compounds as `pow(scale, index)`, which linear interpolation cannot express - but a
// browser can: a registered `<number>` carries the authored keys and the copy raises it to its own
// constant exponent. Keys 1 -> 2 with exponent 2 therefore reach 2.25 at the midpoint (a linear
// interpolation of the endpoints would give 2.5) while the exported stops stay the authored two.
CLI_TEST(PAGXHtmlTest, AnimationRepeaterScaleKeepsItsTwoKeys) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle id="repShape" position="40,100" size="40,40"/>
      <Fill color="#1D4ED8"/>
      <Repeater id="rep" copies="3" offset="0" anchor="0,0" position="56,0"
                rotation="0" scale="1,1" startAlpha="1" endAlpha="1"/>
    </Layer>
    <Animations>
      <Animation id="repAnim" duration="60" frameRate="60" loop="once">
        <Object target="rep">
          <Channel name="scale.x" type="float">
            <Key time="0" value="1" interpolation="linear"/>
            <Key time="60" value="2"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // The variable is a registered number, so `pow()` has a real base to work with.
  EXPECT_NE(html.find("@property --pagx_rep_rep-sx {\n  syntax: '<number>';"), std::string::npos)
      << html;
  // The authored two keys drive it; nothing is sampled onto a grid.
  auto varRule = KeyframesRuleNamed(html, "pagx_rep_rep-sx_kf");
  ASSERT_FALSE(varRule.empty()) << html;
  auto varStops = KeyframeStopBodies(varRule);
  ASSERT_EQ(varStops.size(), static_cast<size_t>(2)) << varRule;
  EXPECT_NE(varStops.front().find("1"), std::string::npos) << varStops.front();
  EXPECT_NE(varStops.back().find("2"), std::string::npos) << varStops.back();
  // Every copy raises that one variable to its own constant exponent.
  auto firstCopy = KeyframesRuleNamed(html, "pagx_rep_copy0_0");
  ASSERT_FALSE(firstCopy.empty()) << html;
  EXPECT_NE(firstCopy.find("scale(pow(var(--pagx_rep_rep-sx), 2), 1)"), std::string::npos)
      << firstCopy;
  // No numeric scale survives in the copy rule: a baked factor would be the sampling this replaces.
  EXPECT_EQ(firstCopy.find("scale(1.5"), std::string::npos) << firstCopy;
  // What the browser evaluates at the midpoint, and what a two-endpoint interpolation would give.
  constexpr float kMidScale = 1.5f;
  EXPECT_NEAR(std::pow(kMidScale, 2.0f), 2.25f, 1e-5f);
  EXPECT_NEAR(1.0f + 0.5f * (2.0f - 1.0f), 1.5f, 1e-6f);
}

// A repeater copy's pose is a translate / rotate / scale of `index + offset`. With unit scale every
// emitted number is affine in the offset, so the authored keys describe the slide exactly and the
// per-copy sampled grid is pure waste. A copy that compounds a scale still needs its grid: the
// outline follows `pow(scale, index)`, which linear interpolation cannot express.
CLI_TEST(PAGXHtmlTest, AnimationRepeaterOffsetKeepsItsTwoKeys) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle id="repShape" position="40,100" size="40,40"/>
      <Fill color="#1D4ED8"/>
      <Repeater id="rep" copies="3.4" offset="0" anchor="0,0" position="56,0"
                rotation="0" scale="1,1" startAlpha="1" endAlpha="0.3"/>
    </Layer>
    <Animations>
      <Animation id="repAnim" duration="60" frameRate="60" loop="once">
        <Object target="rep">
          <Channel name="offset" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  // One rule per copy, each with the two authored keys and nothing in between.
  size_t rules = 0;
  size_t pos = 0;
  while ((pos = html.find("@keyframes", pos)) != std::string::npos) {
    auto end = html.find("\n}\n", pos);
    if (end == std::string::npos) {
      break;
    }
    auto rule = html.substr(pos, end - pos);
    if (rule.find("opacity") != std::string::npos && rule.find("transform") != std::string::npos) {
      EXPECT_EQ(KeyframeStopBodies(rule).size(), static_cast<size_t>(2)) << rule;
      ++rules;
    }
    pos = end;
  }
  EXPECT_EQ(rules, static_cast<size_t>(4)) << html;
}

// An approximation has to be visible. When two parameters multiply inside one emitted value
// (`rotation(t) * offset(t)`), the stops come from a sampling grid; the output says so instead of
// leaving a reader to infer it from a stop count.
CLI_TEST(PAGXHtmlTest, AnimationSampledRepeaterDeclaresItsApproximation) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle id="repShape" position="40,100" size="40,40"/>
      <Fill color="#1D4ED8"/>
      <Repeater id="repMix" copies="3" offset="0" anchor="0,0" position="56,0"
                rotation="0" scale="1,1" startAlpha="1" endAlpha="1"/>
    </Layer>
    <Animations>
      <Animation id="mixAnim" duration="60" frameRate="60" loop="once">
        <Object target="repMix">
          <Channel name="rotation" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="90"/>
          </Channel>
          <Channel name="offset" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  auto html = LoadXMLAndConvert(xml, options);
  ASSERT_FALSE(html.empty());
  EXPECT_NE(html.find("/* approximated: sampled every 4 frames (step=4), not a source event */"),
            std::string::npos)
      << html;
  // And the grid really is there: more than the two authored keys.
  auto copy = FindTagContaining(html, "id=\"repMix_copy0\"");
  ASSERT_FALSE(copy.empty()) << html;
  auto rule = KeyframesRuleNamed(html, AnimationNameOfTag(copy));
  ASSERT_FALSE(rule.empty()) << html;
  EXPECT_GT(KeyframeStopBodies(rule).size(), static_cast<size_t>(4)) << rule;
}

// =============================================================================
// Static export boundary
// The animation export needed three changes that also reach documents without animation: a fading
// layer's per-paint alpha, a TrimPath written after its painter, and a mask shape's layout box. Each
// is limited to its animated case, so a static export keeps the output it has always had. The static
// fixes themselves are separate work; when they land, these three cases flip with them.
// =============================================================================

CLI_TEST(PAGXHtmlTest, StaticGroupKeepsTheContainerAlpha) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0" groupOpacity="false" alpha="0.5">
      <Group rotation="10" alpha="0.8" position="160,100">
        <Rectangle position="0,0" size="120,80"/>
        <Fill color="#1D4ED8"/>
        <Text text="AC" position="0,0" fontSize="24"/>
        <Fill color="#FFFFFF"/>
      </Group>
    </Layer>
  </pagx>)";

  pagx::HTMLExportOptions options;
  auto html = LoadXMLAndConvert(xml, options, false);
  ASSERT_FALSE(html.empty());
  auto wrapper = FindTagContaining(html, "class=\"pagx-group\"");
  ASSERT_FALSE(wrapper.empty()) << html;
  // The whole alpha stays on the container: the group's 0.8 times the layer's 0.5.
  EXPECT_NE(wrapper.find("opacity:0.4"), std::string::npos) << wrapper;
  // Nothing inside reads a fade variable: distributing is for an animated layer only.
  EXPECT_EQ(CountOccurrences(html, "opacity:calc("), 0u) << html;
}

CLI_TEST(PAGXHtmlTest, StaticTrimPathAfterThePainterKeepsItsPosition) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer left="0" right="0" top="0" bottom="0">
      <Rectangle position="160,100" size="120,80"/>
      <Stroke color="#0F172A" width="8"/>
      <TrimPath start="0" end="0.5"/>
    </Layer>
  </pagx>)";

  pagx::HTMLExportOptions options;
  auto html = LoadXMLAndConvert(xml, options, false);
  ASSERT_FALSE(html.empty());
  // The painter flushed before the modifier reached it, so this draw is not trimmed. An animated
  // TrimPath is the exception the exporter resolves up front.
  EXPECT_EQ(html.find("stroke-dasharray"), std::string::npos) << html;
}

CLI_TEST(PAGXHtmlTest, StaticContourMaskKeepsTheAuthoredBox) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer id="maskSrc" visible="false">
      <Rectangle position="160,100" size="40,40" left="20" right="20" top="20" bottom="20"/>
      <Fill color="#FFFFFF"/>
    </Layer>
    <Layer id="host" left="0" right="0" top="0" bottom="0" mask="@maskSrc" maskType="contour">
      <Rectangle left="0" right="0" top="0" bottom="0"/>
      <Fill color="#1D4ED8"/>
    </Layer>
  </pagx>)";

  pagx::HTMLExportOptions options;
  auto html = LoadXMLAndConvert(xml, options, false);
  ASSERT_FALSE(html.empty());
  // The clip traces the authored box, not the layout-resolved one the constraints would give it.
  EXPECT_NE(html.find("<rect x=\"140\" y=\"80\" width=\"40\" height=\"40\"/>"), std::string::npos)
      << html;
}

// ConicGradient.startAngle has no CSS form: the node is rasterized as an image, so its animation is
// simply not exported. The export must still succeed and match the static output byte for byte.
CLI_TEST(PAGXHtmlTest, ConicGradientStartAngleAnimationIsNotExported) {
  const char* xml = R"(<pagx width="120" height="120">
    <Layer width="120" height="120">
      <Rectangle position="60,60" size="120,120"/>
      <Fill>
        <ConicGradient id="cone" center="0.5,0.5" startAngle="0" endAngle="360">
          <ColorStop offset="0" color="#EF4444"/>
          <ColorStop offset="1" color="#3B82F6"/>
        </ConicGradient>
      </Fill>
    </Layer>
    <Animations>
      <Animation id="spin" duration="60" frameRate="60" loop="loop">
        <Object target="cone">
          <Channel name="startAngle" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="360"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  pagx::HTMLExportOptions options;
  testing::internal::CaptureStderr();
  auto animated = ConvertToHTML(doc, options, true);
  const auto warning = testing::internal::GetCapturedStderr();
  ASSERT_FALSE(animated.empty());
  auto still = ConvertToHTML(doc, options, false);
  ASSERT_FALSE(still.empty());
  EXPECT_EQ(animated.find("@keyframes"), std::string::npos) << animated;
  EXPECT_EQ(animated.find("animation:"), std::string::npos) << animated;
  EXPECT_EQ(animated, still);

  // A channel with no CSS mapping is reported instead of vanishing without a word.
  EXPECT_NE(warning.find("animation 'spin'"), std::string::npos) << warning;
  EXPECT_NE(warning.find("target 'cone'"), std::string::npos) << warning;
  EXPECT_NE(warning.find("no channel of this animation can be expressed"), std::string::npos)
      << warning;

  std::string error;
  EXPECT_NE(pagx::HTMLExporter::ToData(*doc, options, true, &error), nullptr);
  EXPECT_TRUE(error.empty()) << error;
}

CLI_TEST(PAGXHtmlTest, ConicStrokeLinecapMatchesUniformAndPerCornerRectangles) {
  for (const bool uniform : {true, false}) {
    SCOPED_TRACE(uniform ? "uniform" : "per-corner");
    const std::string xml =
        "<pagx width=\"120\" height=\"120\"><Layer width=\"120\" height=\"120\">"
        "<Rectangle position=\"60,60\" size=\"100,80\" " +
        std::string(uniform ? "roundness=\"10\""
                            : "topLeftRadius=\"0\" topRightRadius=\"20\" bottomRightRadius=\"0\" "
                              "bottomLeftRadius=\"0\"") +
        "/><Stroke width=\"6\" cap=\"round\"><ConicGradient center=\"0.5,0.5\" "
        "startAngle=\"0\" endAngle=\"360\"><ColorStop offset=\"0\" color=\"#EF4444\"/>"
        "<ColorStop offset=\"1\" color=\"#3B82F6\"/></ConicGradient></Stroke>"
        "</Layer></pagx>";
    auto html = LoadXMLAndConvert(xml, {}, false);
    ASSERT_FALSE(html.empty());
    EXPECT_NE(html.find("stroke-linecap=\"round\""), std::string::npos) << html;
    if (uniform) {
      EXPECT_NE(html.find("<rect x=\"10\""), std::string::npos) << html;
    } else {
      EXPECT_NE(html.find("<path d=\"M"), std::string::npos) << html;
    }
  }
}

// The same support boundary covers DiamondGradient: its geometry has no CSS form either, so its
// channel is warned about rather than dropped without a word.
CLI_TEST(PAGXHtmlTest, DiamondGradientChannelAnimationIsNotExported) {
  const char* xml = R"(<pagx width="120" height="120">
    <Layer width="120" height="120">
      <Rectangle position="60,60" size="120,120"/>
      <Fill>
        <DiamondGradient id="diamond" center="0.5,0.5" radius="1">
          <ColorStop offset="0" color="#F59E0B"/>
          <ColorStop offset="1" color="#8B5CF6"/>
        </DiamondGradient>
      </Fill>
    </Layer>
    <Animations>
      <Animation id="moveDiamond" duration="60" frameRate="60" loop="loop">
        <Object target="diamond">
          <Channel name="center.x" type="float">
            <Key time="0" value="0.5" interpolation="linear"/>
            <Key time="60" value="0.8"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  pagx::HTMLExportOptions options;
  testing::internal::CaptureStderr();
  auto animated = ConvertToHTML(doc, options, true);
  const auto warning = testing::internal::GetCapturedStderr();
  ASSERT_FALSE(animated.empty());
  auto still = ConvertToHTML(doc, options, false);
  ASSERT_FALSE(still.empty());
  EXPECT_EQ(animated.find("@keyframes"), std::string::npos) << animated;
  EXPECT_EQ(animated.find("animation:"), std::string::npos) << animated;
  EXPECT_EQ(animated, still);

  EXPECT_NE(warning.find("animation 'moveDiamond'"), std::string::npos) << warning;
  EXPECT_NE(warning.find("target 'diamond'"), std::string::npos) << warning;
  EXPECT_NE(warning.find("no channel of this animation can be expressed"), std::string::npos)
      << warning;

  std::string error;
  EXPECT_NE(pagx::HTMLExporter::ToData(*doc, options, true, &error), nullptr);
  EXPECT_TRUE(error.empty()) << error;
}

// Derives a "reference" document from the one under test by removing one animation, so the two
// fixtures cannot drift apart as the inline markup evolves.
static std::string RemoveAnimation(const std::string& xml, const std::string& animationId) {
  const auto marker = "<Animation id=\"" + animationId + "\"";
  auto start = xml.find(marker);
  if (start == std::string::npos) {
    return xml;
  }
  auto end = xml.find("</Animation>", start);
  if (end == std::string::npos) {
    return xml;
  }
  end += std::string("</Animation>").size();
  while (start > 0 && (xml[start - 1] == ' ' || xml[start - 1] == '\t')) {
    --start;
  }
  if (end < xml.size() && xml[end] == '\n') {
    ++end;
  }
  return xml.substr(0, start) + xml.substr(end);
}

// One node per NodeType the binding table can name. Rows whose binder requires state get it here: a
// separate trim at its default window, and a SolidColor wired to a Fill. Every other row binds from
// the node type alone.
static pagx::Node* ChannelBindingNodeFor(pagx::PAGXDocument& doc, pagx::NodeType type,
                                         pagx::TrimPath* trim, pagx::SolidColor* solid) {
  switch (type) {
    case pagx::NodeType::Layer:
      return doc.makeNode<pagx::Layer>();
    case pagx::NodeType::Group:
      return doc.makeNode<pagx::Group>();
    case pagx::NodeType::TextBox:
      return doc.makeNode<pagx::TextBox>();
    case pagx::NodeType::Text:
      return doc.makeNode<pagx::Text>();
    case pagx::NodeType::Rectangle:
      return doc.makeNode<pagx::Rectangle>();
    case pagx::NodeType::Ellipse:
      return doc.makeNode<pagx::Ellipse>();
    case pagx::NodeType::Polystar:
      return doc.makeNode<pagx::Polystar>();
    case pagx::NodeType::TrimPath:
      return trim;
    case pagx::NodeType::Fill:
      return doc.makeNode<pagx::Fill>();
    case pagx::NodeType::Stroke:
      return doc.makeNode<pagx::Stroke>();
    case pagx::NodeType::SolidColor:
      return solid;
    case pagx::NodeType::ColorStop:
      return doc.makeNode<pagx::ColorStop>();
    case pagx::NodeType::LinearGradient:
      return doc.makeNode<pagx::LinearGradient>();
    case pagx::NodeType::RadialGradient:
      return doc.makeNode<pagx::RadialGradient>();
    case pagx::NodeType::TextModifier:
      return doc.makeNode<pagx::TextModifier>();
    case pagx::NodeType::DropShadowStyle:
      return doc.makeNode<pagx::DropShadowStyle>();
    case pagx::NodeType::InnerShadowStyle:
      return doc.makeNode<pagx::InnerShadowStyle>();
    case pagx::NodeType::Repeater:
      return doc.makeNode<pagx::Repeater>();
    case pagx::NodeType::RangeSelector:
      return doc.makeNode<pagx::RangeSelector>();
    case pagx::NodeType::RoundCorner:
      return doc.makeNode<pagx::RoundCorner>();
    case pagx::NodeType::BlurFilter:
      return doc.makeNode<pagx::BlurFilter>();
    case pagx::NodeType::DropShadowFilter:
      return doc.makeNode<pagx::DropShadowFilter>();
    case pagx::NodeType::InnerShadowFilter:
      return doc.makeNode<pagx::InnerShadowFilter>();
    case pagx::NodeType::BlendFilter:
      return doc.makeNode<pagx::BlendFilter>();
    default:
      return nullptr;
  }
}

// The table is the single source of truth for both the role and the route, so a row can never name
// a family that does not exist, repeat a role, or be registered for a binder that rejects it.
CLI_TEST(PAGXHtmlTest, ChannelBindingTableRoutesEveryRowToItsFamilyBinder) {
  size_t count = 0;
  const auto* rules = pagx::html_animation::ChannelBindingRules(&count);
  ASSERT_NE(rules, nullptr);
  ASSERT_GT(count, 0u);

  // One role can be shared by several node types (a Layer, Group and TextBox all carry `alpha`), so
  // the uniqueness a table can promise is per node type + channel name.
  std::set<std::pair<int, std::string>> registered;
  for (size_t index = 0; index < count; ++index) {
    EXPECT_NE(rules[index].family, pagx::html_animation::ChannelFamily::Unknown)
        << rules[index].channelName;
    EXPECT_TRUE(registered
                    .insert({static_cast<int>(rules[index].nodeType),
                             std::string(rules[index].channelName)})
                    .second)
        << "row registered more than once: " << rules[index].channelName;
  }

  auto doc = pagx::PAGXImporter::FromXML("<pagx width=\"10\" height=\"10\"/>");
  ASSERT_NE(doc, nullptr);
  auto* trim = doc->makeNode<pagx::TrimPath>();
  trim->type = pagx::TrimType::Separate;
  trim->start = 0.0f;
  trim->offset = 0.0f;
  auto* solid = doc->makeNode<pagx::SolidColor>();
  std::unordered_map<const pagx::SolidColor*, const pagx::Node*> solidToPainter = {};
  solidToPainter[solid] = doc->makeNode<pagx::Fill>();

  for (size_t index = 0; index < count; ++index) {
    const auto& rule = rules[index];
    auto* node = ChannelBindingNodeFor(*doc, rule.nodeType, trim, solid);
    ASSERT_NE(node, nullptr) << "no fixture for channel: " << rule.channelName;
    const pagx::Channel* ch = nullptr;
    if (rule.role == pagx::html_animation::TargetChannelRole::LayerVisibility) {
      auto* booleanChannel = doc->makeNode<pagx::TypedChannel<bool>>();
      booleanChannel->name = rule.channelName;
      ch = booleanChannel;
    } else {
      auto* floatChannel = doc->makeNode<pagx::TypedChannel<float>>();
      floatChannel->name = rule.channelName;
      ch = floatChannel;
    }
    pagx::html_animation::BundleChannelSet out = {};
    EXPECT_TRUE(pagx::html_animation::BindChannelToBundleSet(node, ch, solidToPainter, out))
        << rule.channelName << " was not accepted by its registered family";
  }
}

CLI_TEST(PAGXHtmlTest, ChannelBindingLookupReturnsTheWholeRule) {
  const auto* rule = pagx::html_animation::LookupChannelBinding(pagx::NodeType::Layer, "alpha");
  ASSERT_NE(rule, nullptr);
  EXPECT_EQ(rule->role, pagx::html_animation::TargetChannelRole::Opacity);
  EXPECT_EQ(rule->family, pagx::html_animation::ChannelFamily::Transform);
  EXPECT_EQ(pagx::html_animation::LookupChannelBinding(pagx::NodeType::Layer, "noSuchChannel"),
            nullptr);

  // Reverse coverage: a channel the table does not register binds nothing, while a Path point
  // channel still binds through the dynamic route even though it has no table row.
  auto doc = pagx::PAGXImporter::FromXML("<pagx width=\"10\" height=\"10\"/>");
  ASSERT_NE(doc, nullptr);
  std::unordered_map<const pagx::SolidColor*, const pagx::Node*> painters = {};
  auto* layer = doc->makeNode<pagx::Layer>();
  auto* unknown = doc->makeNode<pagx::TypedChannel<float>>();
  unknown->name = "noSuchChannel";
  pagx::html_animation::BundleChannelSet unbound = {};
  EXPECT_FALSE(pagx::html_animation::BindChannelToBundleSet(layer, unknown, painters, unbound));

  auto* path = doc->makeNode<pagx::Path>();
  auto* point = doc->makeNode<pagx::TypedChannel<float>>();
  point->name = "point3.y";
  pagx::html_animation::BundleChannelSet pointSet = {};
  EXPECT_TRUE(pagx::html_animation::BindChannelToBundleSet(path, point, painters, pointSet));
  EXPECT_EQ(pointSet.pointPath, path);
  EXPECT_EQ(pointSet.pointY.count(3), 1u);
}

// Two animations driving one Text cannot share a single composed glyph mount. The first one keeps
// its animation, only the conflicting second one is dropped, and an unrelated target keeps its own.
CLI_TEST(PAGXHtmlTest, ConflictingMixedTextAnimationIsSkippedOnItsOwn) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer>
      <Text id="mixed" text="AB" fontFamily="Arial" fontStyle="Bold" fontSize="20"
            position="40,100"/>
      <TextModifier id="mod" position="0,-12" fillColor="#9333EA">
        <RangeSelector id="sel" shape="rampUp" start="0" end="1"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Layer id="box" left="200" top="100" width="40" height="40">
      <Rectangle width="40" height="40"/>
      <Fill color="#0891B2"/>
    </Layer>
    <Animations>
      <Animation id="firstMove" duration="60" frameRate="60" loop="once">
        <Object target="mixed">
          <Channel name="fontSize" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="30" value="40"/>
          </Channel>
        </Object>
      </Animation>
      <Animation id="secondMove" duration="60" frameRate="30" loop="once">
        <Object target="mixed">
          <Channel name="letterSpacing" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="6"/>
          </Channel>
        </Object>
      </Animation>
      <Animation id="boxMove" duration="60" frameRate="24" loop="once">
        <Object target="box">
          <Channel name="x" type="float">
            <Key time="0" value="200" interpolation="linear"/>
            <Key time="60" value="240"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  testing::internal::CaptureStderr();
  auto html = LoadXMLAndConvert(xml, options);
  const auto warning = testing::internal::GetCapturedStderr();
  ASSERT_FALSE(html.empty());

  // The first animation keeps the glyph rules it built.
  EXPECT_NE(html.find("@keyframes"), std::string::npos) << html;
  auto glyphTag = FindTagContaining(html, "id=\"mixedGlyph0\"");
  ASSERT_FALSE(glyphTag.empty()) << html;
  EXPECT_NE(glyphTag.find("animation:"), std::string::npos) << glyphTag;

  // The unrelated target keeps its own animation.
  auto boxTag = FindTagContaining(html, "id=\"box\"");
  ASSERT_FALSE(boxTag.empty()) << html;
  EXPECT_NE(boxTag.find("animation:"), std::string::npos) << boxTag;

  // Only the conflicting animation is reported, and the message names both of them.
  EXPECT_NE(warning.find("animation 'secondMove'"), std::string::npos) << warning;
  EXPECT_NE(warning.find("target 'mixed'"), std::string::npos) << warning;
  // The conflict is between mounts, so every animation sharing this mount loses the target: the
  // message must not claim the others stay.
  EXPECT_NE(warning.find("The animations sharing this mount are skipped together"),
            std::string::npos)
      << warning;
  EXPECT_EQ(warning.find("Other animations on that target are kept"), std::string::npos) << warning;
  EXPECT_EQ(warning.find("animation 'firstMove'"), std::string::npos) << warning;
}

// A merged mount shares one rule, but a failure belongs to the animation that caused it: only that
// animation's objects are dropped and the surviving ones still compile, so the output matches the
// same document with the failing animation removed.
CLI_TEST(PAGXHtmlTest, MergedMountDropsOnlyTheFailingAnimation) {
  const char* withBadFont = R"(<pagx width="320" height="200">
    <Layer>
      <Text id="mixed" text="AB" fontFamily="Arial" fontStyle="Bold" fontSize="20"
            position="40,100"/>
      <TextModifier id="mod" position="0,-12" fillColor="#9333EA">
        <RangeSelector id="sel" shape="rampUp" start="0" end="1"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Layer id="box" left="200" top="100" width="40" height="40">
      <Rectangle width="40" height="40"/>
      <Fill color="#0891B2"/>
    </Layer>
    <Animations>
      <Animation id="firstMove" duration="60" frameRate="60" loop="once">
        <Object target="mixed">
          <Channel name="fontSize" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="30" value="40"/>
          </Channel>
        </Object>
      </Animation>
      <Animation id="secondBadFont" duration="60" frameRate="60" loop="once">
        <Object target="mixed">
          <Channel name="fontFamily" type="string">
            <Key time="0" value="Arial" interpolation="hold"/>
            <Key time="60" value="Courier"/>
          </Channel>
        </Object>
      </Animation>
      <Animation id="boxMove" duration="60" frameRate="24" loop="once">
        <Object target="box">
          <Channel name="x" type="float">
            <Key time="0" value="200" interpolation="linear"/>
            <Key time="60" value="240"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  const std::string withoutBadFont = RemoveAnimation(withBadFont, "secondBadFont");

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  testing::internal::CaptureStderr();
  auto skipped = LoadXMLAndConvert(withBadFont, options);
  const auto warning = testing::internal::GetCapturedStderr();
  auto reference = LoadXMLAndConvert(withoutBadFont, options);
  ASSERT_FALSE(skipped.empty());
  ASSERT_FALSE(reference.empty());
  EXPECT_EQ(skipped, reference);

  // Both surviving animations are still there.
  EXPECT_NE(reference.find("@keyframes"), std::string::npos) << reference;
  auto glyphTag = FindTagContaining(reference, "id=\"mixedGlyph0\"");
  ASSERT_FALSE(glyphTag.empty()) << reference;
  EXPECT_NE(glyphTag.find("animation:"), std::string::npos) << glyphTag;
  auto boxTag = FindTagContaining(reference, "id=\"box\"");
  ASSERT_FALSE(boxTag.empty()) << reference;
  EXPECT_NE(boxTag.find("animation:"), std::string::npos) << boxTag;

  // The warning names the animation that failed, not the one that shares its rule.
  EXPECT_NE(warning.find("animation 'secondBadFont'"), std::string::npos) << warning;
  EXPECT_NE(warning.find("target 'mixed'"), std::string::npos) << warning;
  EXPECT_EQ(warning.find("firstMove"), std::string::npos) << warning;
  EXPECT_EQ(CountOccurrences(warning, "HTMLExporter: warning:"), 1u) << warning;
}

// The failing animation can list an expressible object before the failing one. Its whole
// contribution still has to disappear together, so the judgement runs before any object of that
// contribution reaches a bundle: the output matches the document without that animation.
CLI_TEST(PAGXHtmlTest, FailingAnimationDropsItsEarlierExpressibleObjectToo) {
  const char* withBadFont = R"(<pagx width="320" height="200">
    <Layer>
      <Text id="mixed" text="AB" fontFamily="Arial" fontStyle="Bold" fontSize="20"
            position="40,100"/>
      <TextModifier id="mod" position="0,-12" fillColor="#9333EA">
        <RangeSelector id="sel" shape="rampUp" start="0" end="1"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Layer id="box" left="200" top="100" width="40" height="40">
      <Rectangle width="40" height="40"/>
      <Fill color="#0891B2"/>
    </Layer>
    <Animations>
      <Animation id="firstMove" duration="60" frameRate="60" loop="once">
        <Object target="mixed">
          <Channel name="fontSize" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="30" value="40"/>
          </Channel>
        </Object>
      </Animation>
      <Animation id="secondBadFont" duration="60" frameRate="60" loop="once">
        <Object target="sel">
          <Channel name="start" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="0.5"/>
          </Channel>
        </Object>
        <Object target="mixed">
          <Channel name="fontFamily" type="string">
            <Key time="0" value="Arial" interpolation="hold"/>
            <Key time="60" value="Courier"/>
          </Channel>
        </Object>
      </Animation>
      <Animation id="boxMove" duration="60" frameRate="24" loop="once">
        <Object target="box">
          <Channel name="x" type="float">
            <Key time="0" value="200" interpolation="linear"/>
            <Key time="60" value="240"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  const std::string withoutBadFont = RemoveAnimation(withBadFont, "secondBadFont");

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  testing::internal::CaptureStderr();
  auto skipped = LoadXMLAndConvert(withBadFont, options);
  const auto warning = testing::internal::GetCapturedStderr();
  auto reference = LoadXMLAndConvert(withoutBadFont, options);
  ASSERT_FALSE(skipped.empty());
  ASSERT_FALSE(reference.empty());
  EXPECT_EQ(skipped, reference);

  auto glyphTag = FindTagContaining(reference, "id=\"mixedGlyph0\"");
  ASSERT_FALSE(glyphTag.empty()) << reference;
  EXPECT_NE(glyphTag.find("animation:"), std::string::npos) << glyphTag;
  auto boxTag = FindTagContaining(reference, "id=\"box\"");
  ASSERT_FALSE(boxTag.empty()) << reference;
  EXPECT_NE(boxTag.find("animation:"), std::string::npos) << boxTag;

  EXPECT_NE(warning.find("animation 'secondBadFont'"), std::string::npos) << warning;
  EXPECT_NE(warning.find("target 'mixed'"), std::string::npos) << warning;
  EXPECT_EQ(CountOccurrences(warning, "HTMLExporter: warning:"), 1u) << warning;
}

// A skipped animation with a longer timeline must not stretch the window of the animation that
// survives beside it: the playback window is re-derived from the animations that still emit.
CLI_TEST(PAGXHtmlTest, SkippedLongerAnimationDoesNotStretchTheWindow) {
  const char* withBadFont = R"(<pagx width="320" height="200">
    <Layer>
      <Text id="mixed" text="AB" fontFamily="Arial" fontStyle="Bold" fontSize="20"
            position="40,100"/>
      <TextModifier id="mod" position="0,-12" fillColor="#9333EA">
        <RangeSelector id="sel" shape="rampUp" start="0" end="1"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Layer id="box" left="200" top="100" width="40" height="40">
      <Rectangle width="40" height="40"/>
      <Fill color="#0891B2"/>
    </Layer>
    <Animations>
      <Animation id="firstMove" duration="60" frameRate="60" loop="once">
        <Object target="mixed">
          <Channel name="fontSize" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="30" value="40"/>
          </Channel>
        </Object>
      </Animation>
      <Animation id="secondBadFont" duration="120" frameRate="60" loop="once">
        <Object target="mixed">
          <Channel name="fontFamily" type="string">
            <Key time="0" value="Arial" interpolation="hold"/>
            <Key time="60" value="Courier"/>
          </Channel>
        </Object>
      </Animation>
      <Animation id="boxMove" duration="60" frameRate="24" loop="once">
        <Object target="box">
          <Channel name="x" type="float">
            <Key time="0" value="200" interpolation="linear"/>
            <Key time="60" value="240"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  const std::string withoutBadFont = RemoveAnimation(withBadFont, "secondBadFont");

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  testing::internal::CaptureStderr();
  auto skipped = LoadXMLAndConvert(withBadFont, options);
  const auto warning = testing::internal::GetCapturedStderr();
  auto reference = LoadXMLAndConvert(withoutBadFont, options);
  ASSERT_FALSE(skipped.empty());
  ASSERT_FALSE(reference.empty());
  EXPECT_EQ(skipped, reference);

  // The surviving animation keeps its own one-second window, not the skipped one's two seconds.
  auto glyphTag = FindTagContaining(reference, "id=\"mixedGlyph0\"");
  ASSERT_FALSE(glyphTag.empty()) << reference;
  EXPECT_NE(glyphTag.find(" 1s "), std::string::npos) << glyphTag;
  EXPECT_EQ(glyphTag.find(" 2s "), std::string::npos) << glyphTag;

  EXPECT_NE(warning.find("animation 'secondBadFont'"), std::string::npos) << warning;
  EXPECT_EQ(CountOccurrences(warning, "HTMLExporter: warning:"), 1u) << warning;
}

// A skipped animation also loses its claim on the rule order: it used to keep the merge group's
// last mount index, which pushed that group's rules behind a later mount. The filtered group is
// re-ordered before anything is emitted, so the output matches the document without it.
CLI_TEST(PAGXHtmlTest, SkippedAnimationDoesNotReorderTheSurvivingRules) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer>
      <Text id="mixed" text="AB" fontFamily="Arial" fontStyle="Bold" fontSize="20"
            position="40,100"/>
      <TextModifier id="mod" position="0,-12" fillColor="#9333EA">
        <RangeSelector id="sel" shape="rampUp" start="0" end="1"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Layer id="box" left="200" top="100" width="40" height="40">
      <Rectangle width="40" height="40"/>
      <Fill color="#0891B2"/>
    </Layer>
    <Animations>
      <Animation id="firstMove" duration="60" frameRate="60" loop="once">
        <Object target="mixed">
          <Channel name="fontSize" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="30" value="40"/>
          </Channel>
        </Object>
      </Animation>
      <Animation id="boxMove" duration="60" frameRate="24" loop="once">
        <Object target="box">
          <Channel name="x" type="float">
            <Key time="0" value="200" interpolation="linear"/>
            <Key time="60" value="240"/>
          </Channel>
        </Object>
      </Animation>
      <Animation id="secondBadFont" duration="60" frameRate="60" loop="once">
        <Object target="mixed">
          <Channel name="fontFamily" type="string">
            <Key time="0" value="Arial" interpolation="hold"/>
            <Key time="60" value="Courier"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  const std::string withoutBadFont = RemoveAnimation(xml, "secondBadFont");

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  testing::internal::CaptureStderr();
  auto skipped = LoadXMLAndConvert(xml, options);
  const auto warning = testing::internal::GetCapturedStderr();
  auto reference = LoadXMLAndConvert(withoutBadFont, options);
  ASSERT_FALSE(skipped.empty());
  ASSERT_FALSE(reference.empty());
  EXPECT_EQ(skipped, reference);

  // The skipped animation was the last mount of its group; the surviving rule must still come
  // before the later Box mount's rule.
  auto textRule = skipped.find("@keyframes pagx_mixedGlyph0");
  auto boxRule = skipped.find("@keyframes pagx_box");
  ASSERT_NE(textRule, std::string::npos) << skipped;
  ASSERT_NE(boxRule, std::string::npos) << skipped;
  EXPECT_LT(textRule, boxRule) << skipped;

  EXPECT_NE(warning.find("animation 'secondBadFont'"), std::string::npos) << warning;
}

// Every role the enum declares must be reachable from a table row, and a role shared by several
// node types must keep one family. A role with a binder but no row is exactly the dead
// GradientStartAngle case this test exists to catch.
CLI_TEST(PAGXHtmlTest, ChannelBindingTableCoversEveryRole) {
  size_t count = 0;
  const auto* rules = pagx::html_animation::ChannelBindingRules(&count);
  ASSERT_NE(rules, nullptr);
  ASSERT_GT(count, 0u);

  std::unordered_map<int, pagx::html_animation::ChannelFamily> familyByRole = {};
  for (size_t index = 0; index < count; ++index) {
    const auto role = static_cast<int>(rules[index].role);
    auto existing = familyByRole.find(role);
    if (existing == familyByRole.end()) {
      familyByRole.emplace(role, rules[index].family);
    } else {
      EXPECT_EQ(existing->second, rules[index].family)
          << "role registered under two families: " << rules[index].channelName;
    }
  }

  const int lastRole = static_cast<int>(pagx::html_animation::TargetChannelRole::Count);
  for (int role = static_cast<int>(pagx::html_animation::TargetChannelRole::Unknown) + 1;
       role < lastRole; ++role) {
    EXPECT_EQ(familyByRole.count(role), 1u) << "role " << role << " has no table row";
  }
}

// An unsupported composed layout must not take another animation's selector with it: the selector
// animation still exports its per-glyph rules and the warning names only the layout animation.
CLI_TEST(PAGXHtmlTest, UnsupportedLayoutKeepsAnotherAnimationsSelector) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer>
      <Text id="mixed" text="A&#10;B" fontFamily="Arial" fontStyle="Bold" fontSize="20"
            position="40,100"/>
      <TextModifier id="mod" position="0,-12" fillColor="#9333EA">
        <RangeSelector id="sel" shape="rampUp" start="0" end="1"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Animations>
      <Animation id="badLayout" duration="60" frameRate="60" loop="once">
        <Object target="mixed">
          <Channel name="fontSize" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="30" value="40"/>
          </Channel>
        </Object>
      </Animation>
      <Animation id="goodAnim" duration="60" frameRate="30" loop="once">
        <Object target="mod">
          <Channel name="position.x" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="6"/>
          </Channel>
        </Object>
        <Object target="sel">
          <Channel name="start" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="0.5"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  testing::internal::CaptureStderr();
  auto html = LoadXMLAndConvert(xml, options);
  const auto warning = testing::internal::GetCapturedStderr();
  ASSERT_FALSE(html.empty());

  // The other animation keeps both its modifier rule and its selector rule (one per glyph).
  EXPECT_NE(html.find("@keyframes"), std::string::npos) << html;
  EXPECT_NE(html.find("animation:"), std::string::npos) << html;
  // Keeping `spanSelector` is what makes the glyphs absolute-positioned; dropping it silently
  // fell back to inline flow and lost the selector's per-glyph pose.
  auto glyphTag = FindTagContaining(html, "id=\"mod_g0\"");
  ASSERT_FALSE(glyphTag.empty()) << html;
  EXPECT_NE(glyphTag.find("position:absolute"), std::string::npos) << glyphTag;

  EXPECT_NE(warning.find("animation 'badLayout'"), std::string::npos) << warning;
  EXPECT_EQ(warning.find("goodAnim"), std::string::npos) << warning;
}

// Inside one shared mount, a layout failure belongs to the animation that drives the layout
// channel: the warning names it, and the other animation of that group keeps its rules.
CLI_TEST(PAGXHtmlTest, MergedMountLayoutFailureNamesItsOwnAnimation) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer>
      <Text id="mixed" text="AB" fontFamily="Arial" fontStyle="Bold" fontSize="20"
            position="40,100"/>
      <TextModifier id="mod" position="0,-12" fillColor="#9333EA">
        <RangeSelector id="sel" shape="rampUp" start="0" end="1"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Layer id="box" left="200" top="100" width="40" height="40">
      <Rectangle width="40" height="40"/>
      <Fill color="#0891B2"/>
    </Layer>
    <Animations>
      <Animation id="badLayout" duration="5000" frameRate="60" loop="once">
        <Object target="mixed">
          <Channel name="fontSize" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="30" value="40"/>
          </Channel>
        </Object>
      </Animation>
      <Animation id="goodAnim" duration="5000" frameRate="60" loop="once">
        <Object target="box">
          <Channel name="x" type="float">
            <Key time="0" value="200" interpolation="linear"/>
            <Key time="60" value="240"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  testing::internal::CaptureStderr();
  auto html = LoadXMLAndConvert(xml, options);
  const auto warning = testing::internal::GetCapturedStderr();
  ASSERT_FALSE(html.empty());

  auto boxTag = FindTagContaining(html, "id=\"box\"");
  ASSERT_FALSE(boxTag.empty()) << html;
  EXPECT_NE(boxTag.find("animation:"), std::string::npos) << boxTag;

  // A single source failed, so the message names it and may promise the rest stay.
  EXPECT_NE(warning.find("animation 'badLayout'"), std::string::npos) << warning;
  EXPECT_EQ(warning.find("goodAnim"), std::string::npos) << warning;
  EXPECT_NE(warning.find("Other animations on that target are kept"), std::string::npos) << warning;
  EXPECT_EQ(warning.find("sharing this mount"), std::string::npos) << warning;
}

// The failing layout animation and the surviving selector animation share one Text, so their
// objects land in the same composed bundle. The failing source is isolated and the remaining
// objects are re-bundled: the selector keeps its per-glyph rules and the warning names the other
// animation only.
CLI_TEST(PAGXHtmlTest, MergedTextLayoutFailureKeepsTheOtherAnimationsSelector) {
  const char* xml = R"(<pagx width="320" height="200">
    <Layer>
      <Text id="mixed" text="AB" fontFamily="Arial" fontStyle="Bold" fontSize="20"
            position="40,100"/>
      <TextModifier id="mod" position="0,-12" fillColor="#9333EA">
        <RangeSelector id="sel" shape="rampUp" start="0" end="1"/>
      </TextModifier>
      <Fill color="#BE123C"/>
    </Layer>
    <Animations>
      <Animation id="badLayout" duration="5000" frameRate="60" loop="once">
        <Object target="mixed">
          <Channel name="fontSize" type="float">
            <Key time="0" value="20" interpolation="linear"/>
            <Key time="30" value="40"/>
          </Channel>
        </Object>
      </Animation>
      <Animation id="goodAnim" duration="5000" frameRate="60" loop="once">
        <Object target="mod">
          <Channel name="position.x" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="6"/>
          </Channel>
        </Object>
        <Object target="sel">
          <Channel name="start" type="float">
            <Key time="0" value="0" interpolation="linear"/>
            <Key time="60" value="0.5"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  testing::internal::CaptureStderr();
  auto html = LoadXMLAndConvert(xml, options);
  const auto warning = testing::internal::GetCapturedStderr();
  ASSERT_FALSE(html.empty());

  // The surviving animation still exports its per-glyph rules, on its own 83.33s window.
  EXPECT_NE(html.find("@keyframes"), std::string::npos) << html;
  EXPECT_NE(html.find("animation:"), std::string::npos) << html;
  EXPECT_NE(html.find("83.3333s"), std::string::npos) << html;

  EXPECT_NE(warning.find("animation 'badLayout'"), std::string::npos) << warning;
  EXPECT_EQ(warning.find("goodAnim"), std::string::npos) << warning;
  EXPECT_EQ(warning.find("sharing this mount"), std::string::npos) << warning;
}

CLI_TEST(PAGXHtmlTest, RectangleSmoothnessExportStructure) {
  pagx::HTMLExportOptions options;
  options.extractStyleSheet = false;
  const std::string staticXml = R"(<pagx width="200" height="100">
    <Layer id="L" width="200" height="100">
      <Rectangle id="R" position="100,50" size="120,80" roundness="16" smoothness="1"/>
      <Fill color="#2758EB"/>
    </Layer>
  </pagx>)";
  auto staticHtml = LoadXMLAndConvert(staticXml, options, false);
  ASSERT_FALSE(staticHtml.empty());
  EXPECT_NE(staticHtml.find("<path"), std::string::npos) << staticHtml;
  EXPECT_EQ(staticHtml.find("border-radius"), std::string::npos) << staticHtml;
  EXPECT_NE(staticHtml.find("d=\"M160 42"), std::string::npos) << staticHtml;

  const std::string insideStrokeXml = R"(<pagx width="200" height="100">
    <Layer id="L" width="200" height="100">
      <Rectangle id="R" position="100,50" size="120,80" roundness="16" smoothness="1"/>
      <Stroke color="#000000" width="4" align="inside"/>
    </Layer>
  </pagx>)";
  auto insideStrokeHtml = LoadXMLAndConvert(insideStrokeXml, options, false);
  ASSERT_FALSE(insideStrokeHtml.empty());
  auto clipPos = insideStrokeHtml.find("<clipPath");
  ASSERT_NE(clipPos, std::string::npos) << insideStrokeHtml;
  auto clipEnd = insideStrokeHtml.find("</clipPath>", clipPos);
  ASSERT_NE(clipEnd, std::string::npos) << insideStrokeHtml;
  auto clipTag = insideStrokeHtml.substr(clipPos, clipEnd - clipPos);
  EXPECT_NE(clipTag.find("<path"), std::string::npos) << clipTag;
  EXPECT_EQ(clipTag.find("<rect"), std::string::npos) << clipTag;
  EXPECT_EQ(clipTag.find("rx=\""), std::string::npos) << clipTag;

  const std::string zeroRadiusXml = R"(<pagx width="200" height="100">
    <Layer id="L" width="200" height="100">
      <Rectangle id="R" position="100,50" size="120,80" roundness="0" smoothness="1"/>
      <Fill color="#2758EB"/>
    </Layer>
  </pagx>)";
  auto zeroRadiusHtml = LoadXMLAndConvert(zeroRadiusXml, options, false);
  ASSERT_FALSE(zeroRadiusHtml.empty());
  EXPECT_NE(zeroRadiusHtml.find("<div"), std::string::npos) << zeroRadiusHtml;
  EXPECT_EQ(zeroRadiusHtml.find("border-radius"), std::string::npos) << zeroRadiusHtml;
  EXPECT_EQ(zeroRadiusHtml.find("<path"), std::string::npos) << zeroRadiusHtml;

  const std::vector<std::string> radiusAnimations = {
      R"(<pagx width="100" height="60"><Layer id="L" width="100" height="60">
      <Rectangle id="R" position="50,30" size="100,60" roundness="0" smoothness="1"/>
      <Fill color="#2758EB"/></Layer>
      <Animations><Animation id="a" duration="60"><Object target="R">
        <Channel name="roundness" type="float"><Key time="0" value="0"/><Key time="60" value="20"/></Channel>
      </Object></Animation></Animations></pagx>)",
      R"(<pagx width="100" height="60"><Layer id="L" width="100" height="60">
      <Rectangle id="R" position="50,30" size="100,60" roundness="0" topLeftRadius="0" smoothness="1"/>
      <Fill color="#2758EB"/></Layer>
      <Animations><Animation id="a" duration="60"><Object target="R">
        <Channel name="topLeftRadius" type="float"><Key time="0" value="0"/><Key time="60" value="20"/></Channel>
      </Object></Animation></Animations></pagx>)"};
  for (const auto& radiusXml : radiusAnimations) {
    auto radiusHtml = LoadXMLAndConvert(radiusXml, options, true);
    ASSERT_FALSE(radiusHtml.empty());
    auto radiusTag = FindTagContaining(radiusHtml, "id=\"R\"");
    ASSERT_FALSE(radiusTag.empty()) << radiusHtml;
    EXPECT_NE(radiusTag.find("<path"), std::string::npos) << radiusTag;
    EXPECT_NE(radiusTag.find("animation:"), std::string::npos) << radiusTag;
    auto rule = KeyframesRuleNamed(radiusHtml, AnimationNameOfTag(radiusTag));
    ASSERT_FALSE(rule.empty()) << radiusHtml;
    EXPECT_NE(rule.find("d: path("), std::string::npos) << rule;
    EXPECT_EQ(rule.find("border-radius"), std::string::npos) << rule;
  }

  const std::string heightXml = R"(<pagx width="200" height="100">
    <Layer id="L" width="200" height="100">
      <Rectangle id="R" position="100,50" size="200,100" roundness="20" smoothness="1"/>
      <Fill color="#2758EB"/>
    </Layer>
    <Animations>
      <Animation id="heightAnim" duration="120" frameRate="60" loop="once">
        <Object target="R">
          <Channel name="size.height" type="float">
            <Key time="0" value="100"/>
            <Key time="60" value="40"/>
            <Key time="120" value="100"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  auto heightHtml = LoadXMLAndConvert(heightXml, options, true);
  ASSERT_FALSE(heightHtml.empty());
  auto heightTag = FindTagContaining(heightHtml, "id=\"R\"");
  ASSERT_FALSE(heightTag.empty()) << heightHtml;
  EXPECT_NE(heightTag.find("<path"), std::string::npos) << heightTag;
  auto heightRule = KeyframesRuleNamed(heightHtml, AnimationNameOfTag(heightTag));
  ASSERT_FALSE(heightRule.empty()) << heightHtml;
  EXPECT_NE(heightRule.find("d: path("), std::string::npos) << heightRule;
  EXPECT_EQ(heightRule.find("border-radius"), std::string::npos) << heightRule;
  EXPECT_TRUE(RuleStopAt(heightRule, "16.6667%").find("d: path(") != std::string::npos)
      << heightRule;
  EXPECT_TRUE(RuleStopAt(heightRule, "25%").find("d: path(") != std::string::npos) << heightRule;
  EXPECT_TRUE(RuleStopAt(heightRule, "50%").find("d: path(") != std::string::npos) << heightRule;
  EXPECT_GT(CountOccurrences(heightRule, "d: path("), static_cast<size_t>(4));

  const std::string holdXml = R"(<pagx width="200" height="100">
    <Layer id="L" width="200" height="100">
      <Rectangle id="R" position="100,50" size="200,100" roundness="20" smoothness="1"/>
      <Fill color="#2758EB"/>
    </Layer>
    <Animations>
      <Animation id="holdAnim" duration="60" frameRate="60" loop="once">
        <Object target="R">
          <Channel name="size.height" type="float">
            <Key time="0" value="100" interpolation="hold"/>
            <Key time="60" value="40"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  auto holdHtml = LoadXMLAndConvert(holdXml, options, true);
  ASSERT_FALSE(holdHtml.empty());
  auto holdTag = FindTagContaining(holdHtml, "id=\"R\"");
  ASSERT_FALSE(holdTag.empty()) << holdHtml;
  auto holdRule = KeyframesRuleNamed(holdHtml, AnimationNameOfTag(holdTag));
  ASSERT_FALSE(holdRule.empty()) << holdHtml;
  EXPECT_NE(holdRule.find("steps(1"), std::string::npos) << holdRule;
  EXPECT_EQ(holdRule.find("25%"), std::string::npos) << holdRule;

  const std::string bezierXml = R"(<pagx width="200" height="100">
    <Layer id="L" width="200" height="100">
      <Rectangle id="R" position="100,50" size="200,100" roundness="20" smoothness="1"/>
      <Fill color="#2758EB"/>
    </Layer>
    <Animations>
      <Animation id="bezierAnim" duration="60" frameRate="60" loop="once">
        <Object target="R">
          <Channel name="size.height" type="float">
            <Key time="0" value="100" interpolation="bezier" bezierOut="0.42,0"/>
            <Key time="60" value="40" bezierIn="0.58,1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  auto bezierHtml = LoadXMLAndConvert(bezierXml, options, true);
  ASSERT_FALSE(bezierHtml.empty());
  auto bezierTag = FindTagContaining(bezierHtml, "id=\"R\"");
  ASSERT_FALSE(bezierTag.empty()) << bezierHtml;
  auto bezierRule = KeyframesRuleNamed(bezierHtml, AnimationNameOfTag(bezierTag));
  ASSERT_FALSE(bezierRule.empty()) << bezierHtml;
  EXPECT_NE(bezierRule.find("d: path("), std::string::npos) << bezierRule;
  EXPECT_TRUE(RuleStopAt(bezierRule, "25%").find("d: path(") != std::string::npos) << bezierRule;
  EXPECT_GT(CountOccurrences(bezierRule, "d: path("), static_cast<size_t>(10)) << bezierRule;

  auto imageDoc = pagx::PAGXDocument::Make(300, 200);
  auto* imageLayer = imageDoc->makeNode<pagx::Layer>("L");
  imageLayer->width = 300;
  imageLayer->height = 200;
  auto* imageShape = imageDoc->makeNode<pagx::Rectangle>("R");
  imageShape->position = {150, 100};
  imageShape->size = {200, 120};
  imageShape->roundness = 30;
  imageShape->smoothness = 0.6f;
  auto* image = imageDoc->makeNode<pagx::Image>();
  image->filePath = ProjectPath::Absolute("resources/apitest/imageReplacement.png");
  auto* pattern = imageDoc->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->tileModeX = pagx::TileMode::Decal;
  pattern->tileModeY = pagx::TileMode::Decal;
  pattern->scaleMode = pagx::ScaleMode::Stretch;
  auto* imageFill = imageDoc->makeNode<pagx::Fill>();
  imageFill->color = pattern;
  imageLayer->contents = {imageShape, imageFill};
  imageDoc->layers = {imageLayer};
  auto imageOutDir = ProjectPath::Absolute("test/out/PAGXHtmlTest/smoothness_image");
  std::error_code imageEc;
  std::filesystem::remove_all(imageOutDir, imageEc);
  std::string imageError;
  auto imageHtml = pagx::HTMLExporter::ToHTML(
      *imageDoc, imageOutDir, pagx::HTMLOutputMode::Fragment, options, false, &imageError);
  ASSERT_FALSE(imageHtml.empty()) << imageError;
  EXPECT_NE(imageHtml.find("<img"), std::string::npos) << imageHtml;
  EXPECT_EQ(imageHtml.find("border-radius"), std::string::npos) << imageHtml;
  std::string generatedPng;
  for (const auto& entry : std::filesystem::directory_iterator(imageOutDir)) {
    if (entry.path().extension() == ".png") {
      generatedPng = entry.path().string();
      break;
    }
  }
  ASSERT_FALSE(generatedPng.empty());
  auto generatedCodec = tgfx::ImageCodec::MakeFrom(generatedPng);
  ASSERT_NE(generatedCodec, nullptr);
  const int generatedWidth = generatedCodec->width();
  const int generatedHeight = generatedCodec->height();
  ASSERT_GT(generatedWidth, 4);
  ASSERT_GT(generatedHeight, 4);
  auto generatedInfo = tgfx::ImageInfo::Make(
      generatedWidth, generatedHeight, tgfx::ColorType::RGBA_8888, tgfx::AlphaType::Premultiplied,
      static_cast<size_t>(generatedWidth) * 4);
  std::vector<uint8_t> generatedPixels(static_cast<size_t>(generatedWidth) *
                                       static_cast<size_t>(generatedHeight) * 4);
  ASSERT_TRUE(generatedCodec->readPixels(generatedInfo, generatedPixels.data()));
  EXPECT_EQ(generatedPixels[3], 0);
  const size_t centerOffset =
      (static_cast<size_t>(generatedHeight / 2) * static_cast<size_t>(generatedWidth) +
       static_cast<size_t>(generatedWidth / 2)) *
      4;
  EXPECT_GT(generatedPixels[centerOffset + 3], 200);

  const std::string blurXml = R"(<pagx width="200" height="160">
    <Layer id="glass" width="200" height="160">
      <Rectangle position="100,80" size="200,160" roundness="20" smoothness="1"/>
      <Fill color="#FFFFFF" alpha="0.2"/>
      <BackgroundBlurStyle blurX="10" blurY="10"/>
    </Layer>
  </pagx>)";
  auto blurHtml = LoadXMLAndConvert(blurXml, options, false);
  ASSERT_FALSE(blurHtml.empty());
  EXPECT_NE(blurHtml.find("backdrop-filter:blur(10px)"), std::string::npos) << blurHtml;
  EXPECT_NE(blurHtml.find("clip-path:path("), std::string::npos) << blurHtml;
  EXPECT_EQ(blurHtml.find("clip-path:inset("), std::string::npos) << blurHtml;
}

static std::vector<uint8_t> ReadSmoothnessSurfacePixels(
    const std::shared_ptr<pagx::PAGSurface>& surface) {
  std::vector<uint8_t> pixels = {};
  if (surface == nullptr) {
    return pixels;
  }
  const size_t rowBytes = static_cast<size_t>(surface->width()) * 4;
  pixels.resize(rowBytes * static_cast<size_t>(surface->height()));
  if (!surface->readPixels(pixels.data(), rowBytes)) {
    pixels.clear();
  }
  return pixels;
}

static std::vector<uint8_t> RenderSmoothnessNativeFrame(
    const std::shared_ptr<pagx::PAGScene>& scene, const std::shared_ptr<pagx::PAGSurface>& surface,
    const std::string& animationId, int64_t timeUs) {
  if (scene == nullptr || surface == nullptr) {
    return {};
  }
  auto timeline = scene->getAnimation(animationId);
  if (timeline != nullptr) {
    timeline->setCurrentTime(timeUs);
    timeline->apply(1.0f);
  }
  if (!scene->draw(surface)) {
    return {};
  }
  return ReadSmoothnessSurfacePixels(surface);
}

static std::vector<uint8_t> DecodeSmoothnessPng(const std::string& path, int width, int height) {
  auto codec = tgfx::ImageCodec::MakeFrom(path);
  if (codec == nullptr || codec->width() != width || codec->height() != height) {
    return {};
  }
  auto info = tgfx::ImageInfo::Make(width, height, tgfx::ColorType::RGBA_8888,
                                    tgfx::AlphaType::Premultiplied, static_cast<size_t>(width) * 4);
  std::vector<uint8_t> pixels(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
  if (!codec->readPixels(info, pixels.data())) {
    return {};
  }
  return pixels;
}

static double SmoothnessPixelError(const std::vector<uint8_t>& first,
                                   const std::vector<uint8_t>& second) {
  if (first.empty() || first.size() != second.size()) {
    return 1e30;
  }
  double sum = 0.0;
  for (size_t index = 0; index < first.size(); index++) {
    sum += std::abs(static_cast<int>(first[index]) - static_cast<int>(second[index]));
  }
  return sum / static_cast<double>(first.size());
}

static int SmoothnessLargePixelDiffs(const std::vector<uint8_t>& first,
                                     const std::vector<uint8_t>& second, int threshold) {
  if (first.empty() || first.size() != second.size()) {
    return -1;
  }
  int count = 0;
  for (size_t index = 0; index + 3 < first.size(); index += 4) {
    int maxDelta = 0;
    for (size_t channel = 0; channel < 4; channel++) {
      int delta = std::abs(static_cast<int>(first[index + channel]) -
                           static_cast<int>(second[index + channel]));
      maxDelta = std::max(maxDelta, delta);
    }
    if (maxDelta > threshold) {
      count++;
    }
  }
  return count;
}

static bool WriteSmoothnessHtmlFile(pagx::PAGXDocument& doc, const std::string& htmlPath,
                                    const std::string& resourceDir, std::string* error) {
  pagx::HTMLExportOptions options;
  auto fragment = pagx::HTMLExporter::ToHTML(doc, resourceDir, pagx::HTMLOutputMode::Fragment,
                                             options, true, error);
  if (fragment.empty()) {
    return false;
  }
  auto fullHtml =
      WrapHtmlDocument(fragment, static_cast<int>(doc.width), static_cast<int>(doc.height));
  std::ofstream file(htmlPath, std::ios::binary);
  if (!file) {
    return false;
  }
  file.write(fullHtml.data(), static_cast<std::streamsize>(fullHtml.size()));
  return true;
}

CLI_TEST(PAGXHtmlTest, RectangleSmoothnessHeightAnimationBrowserSeek) {
  if (!NodeAvailable()) {
    GTEST_SKIP() << "Node.js not available, skipping HTML smoothness browser seek";
  }
  auto outDir = ProjectPath::Absolute("test/out/PAGXHtmlTest/smoothness_seek");
  std::filesystem::create_directories(outDir);

  const std::string linearXml = R"(<pagx width="200" height="100">
    <Layer id="L" width="200" height="100">
      <Rectangle id="R" position="100,50" size="200,100" roundness="20" smoothness="1"/>
      <Fill color="#2758EB"/>
    </Layer>
    <Animations>
      <Animation id="heightAnim" duration="120" frameRate="60" loop="once">
        <Object target="R">
          <Channel name="size.height" type="float">
            <Key time="0" value="100"/>
            <Key time="60" value="40"/>
            <Key time="120" value="100"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  const std::string holdXml = R"(<pagx width="200" height="100">
    <Layer id="L" width="200" height="100">
      <Rectangle id="R" position="100,50" size="200,100" roundness="20" smoothness="1"/>
      <Fill color="#2758EB"/>
    </Layer>
    <Animations>
      <Animation id="holdAnim" duration="60" frameRate="60" loop="once">
        <Object target="R">
          <Channel name="size.height" type="float">
            <Key time="0" value="100" interpolation="hold"/>
            <Key time="60" value="40"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";
  const std::string bezierXml = R"(<pagx width="200" height="100">
    <Layer id="L" width="200" height="100">
      <Rectangle id="R" position="100,50" size="200,100" roundness="20" smoothness="1"/>
      <Fill color="#2758EB"/>
    </Layer>
    <Animations>
      <Animation id="bezierAnim" duration="60" frameRate="60" loop="once">
        <Object target="R">
          <Channel name="size.height" type="float">
            <Key time="0" value="100" interpolation="bezier" bezierOut="0.42,0"/>
            <Key time="60" value="40" bezierIn="0.58,1"/>
          </Channel>
        </Object>
      </Animation>
    </Animations>
  </pagx>)";

  auto linearExportDoc = pagx::PAGXImporter::FromXML(linearXml);
  auto holdExportDoc = pagx::PAGXImporter::FromXML(holdXml);
  auto bezierExportDoc = pagx::PAGXImporter::FromXML(bezierXml);
  ASSERT_NE(linearExportDoc, nullptr);
  ASSERT_NE(holdExportDoc, nullptr);
  ASSERT_NE(bezierExportDoc, nullptr);
  ASSERT_TRUE(linearExportDoc->errors.empty());
  ASSERT_TRUE(holdExportDoc->errors.empty());
  ASSERT_TRUE(bezierExportDoc->errors.empty());

  auto linearHtmlPath = outDir + "/linear_smooth.html";
  auto holdHtmlPath = outDir + "/hold_smooth.html";
  auto bezierHtmlPath = outDir + "/bezier_smooth.html";
  std::string error;
  ASSERT_TRUE(
      WriteSmoothnessHtmlFile(*linearExportDoc, linearHtmlPath, outDir + "/linear_smooth", &error))
      << error;
  ASSERT_TRUE(
      WriteSmoothnessHtmlFile(*holdExportDoc, holdHtmlPath, outDir + "/hold_smooth", &error))
      << error;
  ASSERT_TRUE(
      WriteSmoothnessHtmlFile(*bezierExportDoc, bezierHtmlPath, outDir + "/bezier_smooth", &error))
      << error;

  struct SeekTask {
    std::string html;
    std::string png;
    double seekMs = 0;
  };
  std::vector<SeekTask> tasks = {};
  const std::vector<int> linearFrames = {0, 20, 30, 40, 60, 80, 90, 100, 120};
  for (int frame : linearFrames) {
    tasks.push_back({linearHtmlPath, outDir + "/linear_" + std::to_string(frame) + ".png",
                     static_cast<double>(frame) * 1000.0 / 60.0});
  }
  const std::vector<int> shortFrames = {0, 15, 30, 45, 60};
  for (int frame : shortFrames) {
    tasks.push_back({holdHtmlPath, outDir + "/hold_" + std::to_string(frame) + ".png",
                     static_cast<double>(frame) * 1000.0 / 60.0});
    tasks.push_back({bezierHtmlPath, outDir + "/bezier_" + std::to_string(frame) + ".png",
                     static_cast<double>(frame) * 1000.0 / 60.0});
  }
  auto tasksPath = outDir + "/tasks.json";
  {
    std::ofstream tasksFile(tasksPath, std::ios::binary);
    ASSERT_TRUE(tasksFile.is_open());
    tasksFile << "[";
    for (size_t index = 0; index < tasks.size(); index++) {
      if (index > 0) {
        tasksFile << ",";
      }
      tasksFile << "{\"html\":\"" << tasks[index].html << "\",\"png\":\"" << tasks[index].png
                << "\",\"width\":200,\"height\":100,\"scale\":1,\"seekMs\":" << tasks[index].seekMs
                << "}";
    }
    tasksFile << "]";
  }
  auto scriptPath = ProjectPath::Absolute("test/screenshot.js");
  auto cmd = "node " + scriptPath + " --batch " + tasksPath + " 2>&1";
  auto rc = std::system(cmd.c_str());
  ASSERT_EQ(rc, 0) << "Chromium batch seek capture failed";
  std::error_code ec;
  std::filesystem::remove(tasksPath, ec);

  auto linearNativeDoc = pagx::PAGXImporter::FromXML(linearXml);
  auto holdNativeDoc = pagx::PAGXImporter::FromXML(holdXml);
  auto bezierNativeDoc = pagx::PAGXImporter::FromXML(bezierXml);
  auto linearSharpDoc = pagx::PAGXImporter::FromXML(linearXml);
  ASSERT_NE(linearNativeDoc, nullptr);
  ASSERT_NE(holdNativeDoc, nullptr);
  ASSERT_NE(bezierNativeDoc, nullptr);
  ASSERT_NE(linearSharpDoc, nullptr);
  auto linearNativeScene = pagx::PAGScene::Make(linearNativeDoc);
  auto holdNativeScene = pagx::PAGScene::Make(holdNativeDoc);
  auto bezierNativeScene = pagx::PAGScene::Make(bezierNativeDoc);
  auto* sharpRect = linearSharpDoc->findNode<pagx::Rectangle>("R");
  ASSERT_NE(sharpRect, nullptr);
  sharpRect->smoothness = 0.0f;
  auto linearSharpScene = pagx::PAGScene::Make(linearSharpDoc);
  ASSERT_NE(linearNativeScene, nullptr);
  ASSERT_NE(holdNativeScene, nullptr);
  ASSERT_NE(bezierNativeScene, nullptr);
  ASSERT_NE(linearSharpScene, nullptr);
  auto linearSurface = pagx::PAGSurface::MakeOffscreen(200, 100);
  auto holdSurface = pagx::PAGSurface::MakeOffscreen(200, 100);
  auto bezierSurface = pagx::PAGSurface::MakeOffscreen(200, 100);
  auto sharpSurface = pagx::PAGSurface::MakeOffscreen(200, 100);
  ASSERT_NE(linearSurface, nullptr);
  ASSERT_NE(holdSurface, nullptr);
  ASSERT_NE(bezierSurface, nullptr);
  ASSERT_NE(sharpSurface, nullptr);

  for (int frame : linearFrames) {
    const int64_t timeUs = static_cast<int64_t>(std::llround(frame * 1000000.0 / 60.0));
    auto browser =
        DecodeSmoothnessPng(outDir + "/linear_" + std::to_string(frame) + ".png", 200, 100);
    ASSERT_FALSE(browser.empty()) << "frame " << frame;
    auto native =
        RenderSmoothnessNativeFrame(linearNativeScene, linearSurface, "heightAnim", timeUs);
    ASSERT_FALSE(native.empty()) << "frame " << frame;
    const double error = SmoothnessPixelError(browser, native);
    const int largeDiffs = SmoothnessLargePixelDiffs(browser, native, 48);
    EXPECT_LT(error, 0.6) << "frame " << frame << " error=" << error;
    EXPECT_LT(largeDiffs, 120) << "frame " << frame << " largeDiffs=" << largeDiffs;
    if (frame == 20 || frame == 30 || frame == 40) {
      auto sharp =
          RenderSmoothnessNativeFrame(linearSharpScene, sharpSurface, "heightAnim", timeUs);
      ASSERT_FALSE(sharp.empty()) << "frame " << frame;
      EXPECT_LT(error, SmoothnessPixelError(browser, sharp))
          << "frame " << frame << " smooth=" << error
          << " sharp=" << SmoothnessPixelError(browser, sharp);
      EXPECT_LT(SmoothnessLargePixelDiffs(browser, native, 48),
                SmoothnessLargePixelDiffs(browser, sharp, 48))
          << "frame " << frame;
    }
  }

  for (int frame : shortFrames) {
    const int64_t timeUs = static_cast<int64_t>(std::llround(frame * 1000000.0 / 60.0));
    auto holdBrowser =
        DecodeSmoothnessPng(outDir + "/hold_" + std::to_string(frame) + ".png", 200, 100);
    ASSERT_FALSE(holdBrowser.empty()) << "hold frame " << frame;
    auto holdNative = RenderSmoothnessNativeFrame(holdNativeScene, holdSurface, "holdAnim", timeUs);
    ASSERT_FALSE(holdNative.empty()) << "hold frame " << frame;
    EXPECT_LT(SmoothnessPixelError(holdBrowser, holdNative), 0.6) << "hold frame " << frame;
    EXPECT_LT(SmoothnessLargePixelDiffs(holdBrowser, holdNative, 48), 120)
        << "hold frame " << frame;

    auto bezierBrowser =
        DecodeSmoothnessPng(outDir + "/bezier_" + std::to_string(frame) + ".png", 200, 100);
    ASSERT_FALSE(bezierBrowser.empty()) << "bezier frame " << frame;
    auto bezierNative =
        RenderSmoothnessNativeFrame(bezierNativeScene, bezierSurface, "bezierAnim", timeUs);
    ASSERT_FALSE(bezierNative.empty()) << "bezier frame " << frame;
    EXPECT_LT(SmoothnessPixelError(bezierBrowser, bezierNative), 0.6) << "bezier frame " << frame;
    EXPECT_LT(SmoothnessLargePixelDiffs(bezierBrowser, bezierNative, 48), 120)
        << "bezier frame " << frame;
  }
  auto holdStart = DecodeSmoothnessPng(outDir + "/hold_0.png", 200, 100);
  auto holdMid = DecodeSmoothnessPng(outDir + "/hold_30.png", 200, 100);
  auto holdEnd = DecodeSmoothnessPng(outDir + "/hold_60.png", 200, 100);
  ASSERT_FALSE(holdStart.empty());
  ASSERT_FALSE(holdMid.empty());
  ASSERT_FALSE(holdEnd.empty());
  EXPECT_LT(SmoothnessPixelError(holdStart, holdMid), 0.01);
  EXPECT_GT(SmoothnessLargePixelDiffs(holdStart, holdEnd, 48), 100);
  auto bezierEarly = DecodeSmoothnessPng(outDir + "/bezier_15.png", 200, 100);
  ASSERT_FALSE(bezierEarly.empty());
  const int64_t earlyTimeUs = static_cast<int64_t>(std::llround(15 * 1000000.0 / 60.0));
  auto linearEarlyNative =
      RenderSmoothnessNativeFrame(linearNativeScene, linearSurface, "heightAnim", earlyTimeUs);
  ASSERT_FALSE(linearEarlyNative.empty());
  EXPECT_GT(SmoothnessLargePixelDiffs(bezierEarly, linearEarlyNative, 16), 100);
}

CLI_TEST(PAGXHtmlTest, RectangleSmoothnessGeometryBrowserSeek) {
  if (!NodeAvailable()) {
    GTEST_SKIP() << "Node.js not available";
  }
  const auto dir = ProjectPath::Absolute("test/out/PAGXHtmlTest/smoothness_geometry");
  std::filesystem::create_directories(dir);
  // A 64x64 image with distinct left/right halves and a stripe in the upper left.
  const std::string image =
      "iVBORw0KGgoAAAANSUhEUgAAAEAAAABACAIAAAAlC+aJAAAAWElEQVR4nO3PsQkAMAwEMY/"
      "m0bK5kxkCDy4E1x+"
      "qOR2terIBAAAAAAAAAAAAAHxX7xENAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGAL4AJiIfcAfufPvQA"
      "AAABJRU5ErkJggg==";
  struct Case {
    std::string name;
    std::string mode;
    std::string channel;
    int from;
    int to;
    std::string size = "120,80";
  };
  const std::vector<Case> cases = {
      {"resize", "stretch", "size.height", 80, 40},
      {"move", "stretch", "position.x", 100, 140},
      {"stretch", "stretch", "roundness", 16, 32},
      {"zoom", "zoom", "roundness", 16, 32},
      {"fit", "letterBox", "roundness", 16, 32},
      {"expand", "", "size.height", 0, 80, "120,0"},
      {"collapse", "", "size.height", 80, 0},
      {"expandWidth", "", "size.width", 0, 120, "0,80"},
      {"collapseWidth", "", "size.width", 120, 0},
  };
  constexpr int SeekMs = 750;
  std::vector<std::tuple<std::string, std::string, int, int>> tasks;
  std::vector<std::vector<uint8_t>> expected;
  for (const auto& c : cases) {
    SCOPED_TRACE(c.name);
    const auto path = dir + "/" + c.name;
    std::string fill = c.mode.empty() ? R"(<Fill color="#2758EB"/>)"
                                      : R"(<Fill><ImagePattern image="@img" scaleMode=")" + c.mode +
                                            R"("/></Fill>)";
    std::string xml =
        R"(<pagx width="200" height="100"><Layer width="200" height="100">
      <Rectangle id="R" position="100,50" size=")" +
        c.size + R"(" reversed=")" + (c.channel == "size.width" ? "true" : "false") +
        R"(" roundness="16" smoothness="1"/>)" + fill +
        R"(</Layer><Resources><Image id="img" source="data:image/png;base64,)" + image +
        R"("/></Resources><Animations><Animation id="anim" duration="60" frameRate="60" loop="once">
      <Object target="R"><Channel name=")" +
        c.channel + R"(" type="float"><Key time="0" value=")" + std::to_string(c.from) +
        R"("/><Key time="60" value=")" + std::to_string(c.to) +
        R"("/></Channel></Object></Animation></Animations></pagx>)";
    auto doc = pagx::PAGXImporter::FromXML(xml);
    ASSERT_NE(doc, nullptr);
    ASSERT_TRUE(doc->errors.empty());
    std::string error;
    ASSERT_TRUE(WriteSmoothnessHtmlFile(*doc, path + ".html", path, &error)) << error;
    if (c.mode.empty()) {
      std::ifstream input(path + ".html");
      std::string html((std::istreambuf_iterator<char>(input)), {});
      auto start = html.find(": path(");
      EXPECT_NE(start, std::string::npos);
      while (start != std::string::npos) {
        auto end = html.find(')', start);
        ASSERT_NE(end, std::string::npos);
        EXPECT_EQ(std::count(html.begin() + start, html.begin() + end, 'C'), 12);
        start = html.find(": path(", end);
      }
    }
    tasks.emplace_back(path + ".html", path + ".png", 200, 100);
    auto scene = pagx::PAGScene::Make(pagx::PAGXImporter::FromXML(xml));
    auto surface = pagx::PAGSurface::MakeOffscreen(200, 100);
    ASSERT_NE(scene, nullptr);
    ASSERT_NE(scene->getAnimation("anim"), nullptr);
    expected.push_back(RenderSmoothnessNativeFrame(scene, surface, "anim", SeekMs * 1000));
    ASSERT_FALSE(expected.back().empty());
  }
  ASSERT_TRUE(BatchCaptureHtmlScreenshots(tasks, SeekMs));
  for (size_t i = 0; i < cases.size(); i++) {
    SCOPED_TRACE(cases[i].name);
    auto browser = DecodeSmoothnessPng(dir + "/" + cases[i].name + ".png", 200, 100);
    ASSERT_FALSE(browser.empty());
    EXPECT_LT(SmoothnessPixelError(browser, expected[i]), 1.0);
    EXPECT_LT(SmoothnessLargePixelDiffs(browser, expected[i], 48), 120);
  }
}

CLI_TEST(PAGXHtmlTest, RectangleSmoothnessImagePatternFillAlphaBrowserSeek) {
  if (!NodeAvailable()) {
    GTEST_SKIP() << "Node.js not available";
  }
  const auto dir = ProjectPath::Absolute("test/out/PAGXHtmlTest/smoothness_image_alpha");
  std::filesystem::create_directories(dir);
  const std::string image =
      "iVBORw0KGgoAAAANSUhEUgAAAEAAAABACAIAAAAlC+aJAAAAWElEQVR4nO3PsQkAMAwEMY/"
      "m0bK5kxkCDy4E1x+"
      "qOR2terIBAAAAAAAAAAAAAHxX7xENAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAGAL4AJiIfcAfufPvQA"
      "AAABJRU5ErkJggg==";
  const std::string xml =
      R"(<pagx width="200" height="100"><Layer width="200" height="100">
      <Rectangle id="R" position="100,50" size="120,80" roundness="16" smoothness="1"/>
      <Fill alpha="0.5"><ImagePattern image="@img" scaleMode="stretch"/></Fill>
    </Layer><Resources><Image id="img" source="data:image/png;base64,)" +
      image + R"("/></Resources></pagx>)";
  auto doc = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(doc, nullptr);
  ASSERT_TRUE(doc->errors.empty());
  std::string error;
  const auto htmlPath = dir + "/static.html";
  ASSERT_TRUE(WriteSmoothnessHtmlFile(*doc, htmlPath, dir + "/static", &error)) << error;
  {
    std::ifstream input(htmlPath);
    std::string html((std::istreambuf_iterator<char>(input)), {});
    auto imgTag = FindTagContaining(html, "<img");
    ASSERT_FALSE(imgTag.empty()) << html;
    EXPECT_NE(imgTag.find("opacity:0.5"), std::string::npos) << imgTag;
  }
  const auto pngPath = dir + "/static.png";
  ASSERT_TRUE(BatchCaptureHtmlScreenshots({{htmlPath, pngPath, 200, 100}}));
  auto browser = DecodeSmoothnessPng(pngPath, 200, 100);
  ASSERT_FALSE(browser.empty());
  // The lower-left of the stretched image is an opaque green (0, 128, 64); a 0.5 Fill alpha has to
  // leave the output at half alpha instead of drawing the rasterized pattern at full opacity.
  const size_t offset = (70 * 200 + 60) * 4;
  EXPECT_NEAR(static_cast<int>(browser[offset + 3]), 128, 4);
  EXPECT_NEAR(static_cast<int>(browser[offset]), 0, 4);
  EXPECT_NEAR(static_cast<int>(browser[offset + 1]), 64, 4);
  EXPECT_NEAR(static_cast<int>(browser[offset + 2]), 32, 4);

  auto scene = pagx::PAGScene::Make(pagx::PAGXImporter::FromXML(xml));
  auto surface = pagx::PAGSurface::MakeOffscreen(200, 100);
  ASSERT_NE(scene, nullptr);
  ASSERT_NE(surface, nullptr);
  auto expected = RenderSmoothnessNativeFrame(scene, surface, "", 0);
  ASSERT_FALSE(expected.empty());
  EXPECT_LT(SmoothnessPixelError(browser, expected), 1.0);
  EXPECT_LT(SmoothnessLargePixelDiffs(browser, expected, 48), 120);
}

CLI_TEST(PAGXHtmlTest, RectangleSmoothnessStrokeClipBrowserSeek) {
  if (!NodeAvailable()) {
    GTEST_SKIP() << "Node.js not available";
  }
  const auto dir = ProjectPath::Absolute("test/out/PAGXHtmlTest/smoothness_stroke_clip");
  std::filesystem::create_directories(dir);
  struct Case {
    std::string name;
    std::string align;
    std::string channel;
    int from;
    int to;
  };
  const std::vector<Case> cases = {
      {"inside_width", "inside", "size.width", 120, 200},
      {"outside_width", "outside", "size.width", 120, 200},
      {"inside_height", "inside", "size.height", 80, 40},
      {"outside_height", "outside", "size.height", 80, 40},
      {"inside_roundness", "inside", "roundness", 16, 32},
      {"outside_roundness", "outside", "roundness", 16, 32},
      {"inside_position", "inside", "position.x", 120, 160},
      {"outside_position", "outside", "position.x", 120, 160},
  };
  constexpr int SeekMs = 500;
  std::vector<std::tuple<std::string, std::string, int, int>> tasks;
  std::vector<std::vector<uint8_t>> expected;
  for (const auto& c : cases) {
    SCOPED_TRACE(c.name);
    const auto path = dir + "/" + c.name;
    const std::string xml =
        R"(<pagx width="240" height="120"><Layer width="240" height="120">
      <Rectangle id="R" position="120,60" size="120,80" roundness="16" smoothness="1"/>
      <Stroke color="#111827" width="8" align=")" +
        c.align +
        R"("/></Layer><Animations><Animation id="anim" duration="60" frameRate="60" loop="once">
      <Object target="R"><Channel name=")" +
        c.channel + R"(" type="float"><Key time="0" value=")" + std::to_string(c.from) +
        R"("/><Key time="60" value=")" + std::to_string(c.to) +
        R"("/></Channel></Object></Animation></Animations></pagx>)";
    auto doc = pagx::PAGXImporter::FromXML(xml);
    ASSERT_NE(doc, nullptr);
    ASSERT_TRUE(doc->errors.empty());
    std::string error;
    ASSERT_TRUE(WriteSmoothnessHtmlFile(*doc, path + ".html", path, &error)) << error;
    {
      std::ifstream input(path + ".html");
      std::string html((std::istreambuf_iterator<char>(input)), {});
      auto clipPos = html.find("<clipPath");
      ASSERT_NE(clipPos, std::string::npos) << html;
      auto clipEnd = html.find("</clipPath>", clipPos);
      ASSERT_NE(clipEnd, std::string::npos) << html;
      auto clipBody = html.substr(clipPos, clipEnd - clipPos);
      auto clipShapeTag = FindTagContaining(clipBody, "<path");
      ASSERT_FALSE(clipShapeTag.empty()) << clipBody;
      EXPECT_NE(clipShapeTag.find("id=\""), std::string::npos) << clipShapeTag;
      // The clip outline is animated either by an inline shorthand or by a shared stylesheet class.
      const bool hasInlineAnimation = clipShapeTag.find("animation:") != std::string::npos;
      const bool hasClassAnimation = clipShapeTag.find("class=\"div") != std::string::npos &&
                                     html.find("animation:") != std::string::npos;
      EXPECT_TRUE(hasInlineAnimation || hasClassAnimation) << clipShapeTag << "\n" << html;
    }
    tasks.emplace_back(path + ".html", path + ".png", 240, 120);
    auto scene = pagx::PAGScene::Make(pagx::PAGXImporter::FromXML(xml));
    auto surface = pagx::PAGSurface::MakeOffscreen(240, 120);
    ASSERT_NE(scene, nullptr);
    ASSERT_NE(scene->getAnimation("anim"), nullptr);
    expected.push_back(RenderSmoothnessNativeFrame(scene, surface, "anim", SeekMs * 1000));
    ASSERT_FALSE(expected.back().empty());
  }
  ASSERT_TRUE(BatchCaptureHtmlScreenshots(tasks, SeekMs));
  for (size_t i = 0; i < cases.size(); i++) {
    SCOPED_TRACE(cases[i].name);
    auto browser = DecodeSmoothnessPng(dir + "/" + cases[i].name + ".png", 240, 120);
    ASSERT_FALSE(browser.empty());
    EXPECT_LT(SmoothnessPixelError(browser, expected[i]), 1.0);
    EXPECT_LT(SmoothnessLargePixelDiffs(browser, expected[i], 48), 120);
  }
}

}  // namespace pag
