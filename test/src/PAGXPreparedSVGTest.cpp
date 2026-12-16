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
//  License is distributed on an "as is" basis, without warranties or conditions of any kind,
//  either express or implied. See the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <cstring>
#include <limits>
#include <unordered_set>
#include "pagx/PAGImage.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextModifier.h"
#include "pagx/svg/SVGExportSession.h"
#include "pagx/svg/SVGPathParser.h"
#include "pagx/svg/SVGPreparedEmitter.h"
#include "pagx/tgfx.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/ImageFormatUtils.h"
#include "pagx/utils/RasterUtils.h"
#include "pagx/utils/Woff2FontGenerator.h"
#include "pagx/xml/XMLBuilder.h"
#include "tgfx/core/Bitmap.h"
#include "tgfx/core/Canvas.h"
#include "tgfx/core/CustomTypeface.h"
#include "tgfx/core/Data.h"
#include "tgfx/core/ImageCodec.h"
#include "tgfx/core/PathEffect.h"
#include "tgfx/core/Pixmap.h"
#include "tgfx/core/Surface.h"
#include "tgfx/core/TextBlobBuilder.h"
#include "utils/PAGXImageTestUtils.h"
#include "utils/TestUtils.h"

namespace pag {

class PreparedSVGTestData {
 public:
  static tgfx::VectorDrawOp ShapeDraw() {
    tgfx::VectorDrawOp op = {};
    tgfx::Path path = {};
    path.addRect(0, 0, 20, 20);
    op.shape = tgfx::Shape::MakeFrom(path);
    op.paints.emplace_back();
    op.paintSnapshots.emplace_back();
    op.paintSnapshots[0].colorSource.color = {1, 0, 0, 1};
    op.paintSnapshots[0].fitBounds = path.getBounds();
    return op;
  }

  static tgfx::Font PathFont() {
    tgfx::Path path = {};
    path.addRect(0, 0, 10, 20);
    tgfx::PathTypefaceBuilder builder;
    builder.addGlyph(path, 12);
    builder.addGlyph(tgfx::Path(), 8);
    return tgfx::Font(builder.detach(), 1);
  }

  static pagx::Font* AuthorFont(pagx::PAGXDocument* document) {
    auto* font = document->makeNode<pagx::Font>("font");
    font->unitsPerEm = 1000;
    auto* glyph = document->makeNode<pagx::Glyph>();
    glyph->path = document->makeNode<pagx::PathData>();
    glyph->path->moveTo(0, 0);
    glyph->path->lineTo(400, 0);
    glyph->path->lineTo(400, 800);
    glyph->path->lineTo(0, 800);
    glyph->path->close();
    glyph->advance = 500;
    font->glyphs = {glyph};
    return font;
  }

  static pagx::Text* AuthorText(pagx::PAGXDocument* document, pagx::Font* font) {
    auto* text = document->makeNode<pagx::Text>("text");
    text->baseline = pagx::TextBaseline::Alphabetic;
    auto* run = document->makeNode<pagx::GlyphRun>();
    run->font = font;
    run->fontSize = 40;
    run->glyphs = {1, 1};
    run->positions = {{20, 30}, {40, 30}};
    text->glyphRuns = {run};
    return text;
  }

  static std::string Attribute(const std::string& xml, const std::string& name, size_t start = 0) {
    auto prefix = " " + name + "=\"";
    auto position = xml.find(prefix, start);
    if (position == std::string::npos) {
      return {};
    }
    position += prefix.size();
    auto end = xml.find('"', position);
    return end == std::string::npos ? std::string() : xml.substr(position, end - position);
  }
};

PAGX_TEST(PAGXPreparedSVGTest, OwnedSolidPaintsKeepBaseAndOverlayAlphaIndependent) {
  auto op = PreparedSVGTestData::ShapeDraw();
  int sourceIdentity = 0;
  int painterIdentity = 0;
  op.sourceTag = &sourceIdentity;
  op.painterTag = &painterIdentity;
  op.drawOrdinal = 3;
  op.geometryOrdinal = 4;
  op.runOrdinal = 5;
  op.sourceProvenance = {{&sourceIdentity, {}}, {&sourceIdentity, {}}};
  op.copyProvenance = {{&sourceIdentity, 2, 2, tgfx::Matrix::MakeTrans(10, 0), 1}};
  op.paintSnapshots[0].colorSource.color.alpha = 0.5f;
  op.paintSnapshots[0].scopePainterAlpha = 0.5f;
  op.paintSnapshots[0].glyphAlpha = 0.25f;
  op.paints.push_back(op.paints.front());
  auto overlay = op.paintSnapshots.front();
  overlay.role = tgfx::VectorPaintSnapshot::Role::Overlay;
  overlay.colorSource.color = {0, 0, 1, 0.75f};
  overlay.overrideWeight = 0.75f;
  op.paintSnapshots.push_back(overlay);
  pagx::SVGExportOptions options = {};
  options.staticPolicy = pagx::SVGStaticExportPolicy::VectorOnly;
  options.includeProvenance = true;
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, options, nullptr, nullptr, nullptr, nullptr);
  ASSERT_TRUE(emitter.Emit(out, op, 0.5f, pagx::LayerPlacement::Background));
  ASSERT_EQ(emitter.emittedLeaves().size(), 2u);
  EXPECT_NE(emitter.emittedLeaves()[0].id, emitter.emittedLeaves()[1].id);
  EXPECT_EQ(emitter.emittedLeaves()[0].sourceTag, &sourceIdentity);
  EXPECT_EQ(emitter.emittedLeaves()[1].paintOrdinal, 1u);
  auto xml = out.release();
  auto overlayPosition = xml.find("data-role=\"overlay\"");
  ASSERT_NE(overlayPosition, std::string::npos);
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "fill-opacity"), "0.03125");
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "fill-opacity", overlayPosition), "0.046875");
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "data-origins"), "2");
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "data-copies"), "2");
  EXPECT_EQ(xml.find(" opacity="), std::string::npos);
}

PAGX_TEST(PAGXPreparedSVGTest, OwnedRGBAKeepsNonByteAlignedAndExtendedColorComponents) {
  auto op = PreparedSVGTestData::ShapeDraw();
  op.paintSnapshots[0].colorSource.color = {0.5f, 0.25f, 1, 0.5f};
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, {}, nullptr, nullptr, nullptr, nullptr);
  ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  auto xml = out.release();
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "fill"), "rgb(50%,25%,100%)");
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "fill-opacity"), "0.5");
  op.paintSnapshots[0].colorSource.color = {2, -1, 0, 1};
  pagx::XMLBuilder extended;
  ASSERT_TRUE(emitter.Emit(extended, op, 1, pagx::LayerPlacement::Background));
  EXPECT_EQ(PreparedSVGTestData::Attribute(extended.release(), "fill"), "color(srgb 2 -1 0)");
}

PAGX_TEST(PAGXPreparedSVGTest, GradientFitUsesOwnedSourceThenFitMatrixWithoutStrokeInset) {
  auto op = PreparedSVGTestData::ShapeDraw();
  op.paints[0].style = tgfx::PaintStyle::Stroke;
  op.paints[0].stroke = tgfx::Stroke(4);
  op.paints[0].strokeAlign = tgfx::StrokeAlign::Outside;
  auto& snapshot = op.paintSnapshots[0];
  snapshot.colorSource.kind = tgfx::VectorColorSnapshot::Kind::Linear;
  snapshot.colorSource.start = {0, 0};
  snapshot.colorSource.end = {1, 1};
  snapshot.colorSource.colors = {{1, 0, 0, 1}, {0, 0, 1, 0.5f}};
  snapshot.colorSource.positions = {0, 1};
  snapshot.colorSource.matrix = tgfx::Matrix::MakeTrans(2, 3);
  snapshot.colorSource.fitsToGeometry = true;
  snapshot.fitMatrix = tgfx::Matrix::MakeScale(20, 20);
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, {}, nullptr, nullptr, nullptr, nullptr);
  ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  auto definitions = defs.release();
  EXPECT_EQ(PreparedSVGTestData::Attribute(definitions, "gradientUnits"), "userSpaceOnUse");
  EXPECT_EQ(PreparedSVGTestData::Attribute(definitions, "gradientTransform"),
            "matrix(20 0 0 20 40 60)");
  auto xml = out.release();
  EXPECT_EQ(xml.find("stroke-width="), std::string::npos);
  auto d = PreparedSVGTestData::Attribute(xml, "d");
  auto path = pagx::PathDataFromSVGString(d);
  auto bounds = path.getBounds();
  EXPECT_FLOAT_EQ(bounds.x, -4);
  EXPECT_FLOAT_EQ(bounds.y, -4);
  EXPECT_FLOAT_EQ(bounds.width, 28);
  EXPECT_FLOAT_EQ(bounds.height, 28);
}

PAGX_TEST(PAGXPreparedSVGTest, StrokeAlignmentAndPathEffectMatchSourceGeometry) {
  auto op = PreparedSVGTestData::ShapeDraw();
  auto& paint = op.paints[0];
  paint.style = tgfx::PaintStyle::Stroke;
  paint.stroke = tgfx::Stroke(4, tgfx::LineCap::Round, tgfx::LineJoin::Bevel);
  const float intervals[] = {6, 4};
  paint.pathEffect = tgfx::PathEffect::MakeDash(intervals, 2, 0);
  paint.strokeAlign = tgfx::StrokeAlign::Inside;
  auto expected = op.shape->getPath();
  paint.pathEffect->filterPath(&expected);
  auto stroke = paint.stroke;
  stroke.width *= 2;
  ASSERT_TRUE(stroke.applyToPath(&expected));
  expected.addPath(op.shape->getPath(), tgfx::PathOp::Intersect);
  std::string expectedString = {};
  ASSERT_TRUE(pagx::TGFXPathToSVGString(expected, &expectedString, 200000, 0.01f));
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, {}, nullptr, nullptr, nullptr, nullptr);
  ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  auto xml = out.release();
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "d"), expectedString);
  EXPECT_EQ(xml.find("stroke-dasharray="), std::string::npos);
  EXPECT_EQ(xml.find("stroke-width="), std::string::npos);
}

PAGX_TEST(PAGXPreparedSVGTest, UnexpandedHairlineAlignmentNeverFillsTheOriginalShape) {
  auto op = PreparedSVGTestData::ShapeDraw();
  op.paints[0].style = tgfx::PaintStyle::Stroke;
  op.paints[0].stroke.width = std::numeric_limits<float>::epsilon();
  pagx::SVGExportOptions options = {};
  options.staticPolicy = pagx::SVGStaticExportPolicy::VectorOnly;
  for (auto alignment : {tgfx::StrokeAlign::Inside, tgfx::StrokeAlign::Outside}) {
    op.paints[0].strokeAlign = alignment;
    pagx::XMLBuilder defs;
    pagx::XMLBuilder out;
    pagx::SVGPreparedEmitter emitter(&defs, options, nullptr, nullptr, nullptr, nullptr);
    ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
    auto xml = out.release();
    EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "fill"), "none");
    EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "stroke-width"),
              pagx::FloatToString(op.paints[0].stroke.width * 2));
    EXPECT_FALSE(PreparedSVGTestData::Attribute(xml, "clip-path").empty());
    EXPECT_NE(defs.release().find("<clipPath"), std::string::npos);
  }
}

PAGX_TEST(PAGXPreparedSVGTest, GradientDegeneracyUsesSourcePredicatesAndValidEmpty) {
  auto op = PreparedSVGTestData::ShapeDraw();
  auto& source = op.paintSnapshots[0].colorSource;
  source.kind = tgfx::VectorColorSnapshot::Kind::Linear;
  source.start = {10, 10};
  source.end = source.start;
  source.colors = {{1, 0, 0, 1}, {0, 0, 1, 1}};
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, {}, nullptr, nullptr, nullptr, nullptr);
  ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  EXPECT_EQ(PreparedSVGTestData::Attribute(out.release(), "fill"), "#FF0000");
  source.kind = tgfx::VectorColorSnapshot::Kind::Radial;
  source.radius = 0;
  pagx::XMLBuilder radial;
  ASSERT_TRUE(emitter.Emit(radial, op, 1, pagx::LayerPlacement::Background));
  EXPECT_EQ(PreparedSVGTestData::Attribute(radial.release(), "fill"), "#0000FF");
  source.colors.resize(1);
  source.radius = -1;
  pagx::XMLBuilder negative;
  ASSERT_TRUE(emitter.Emit(negative, op, 1, pagx::LayerPlacement::Background));
  EXPECT_TRUE(emitter.validEmpty());
  EXPECT_TRUE(negative.release().empty());
  source.colors.clear();
  source.radius = 10;
  pagx::XMLBuilder noStops;
  ASSERT_TRUE(emitter.Emit(noStops, op, 1, pagx::LayerPlacement::Background));
  EXPECT_TRUE(emitter.validEmpty());
}

PAGX_TEST(PAGXPreparedSVGTest, GlyphPositioningUsesActualPathsForEveryOwnedPositioningMode) {
  auto font = PreparedSVGTestData::PathFont();
  tgfx::TextBlobBuilder builder = {};
  const auto& horizontal = builder.allocRunPosH(font, 1, 30);
  horizontal.glyphs[0] = 1;
  horizontal.positions[0] = 20;
  const auto& point = builder.allocRunPos(font, 1);
  point.glyphs[0] = 1;
  point.positions[0] = 40;
  point.positions[1] = 50;
  const auto& rotated = builder.allocRunRSXform(font, 1);
  rotated.glyphs[0] = 1;
  rotated.positions[0] = 0;
  rotated.positions[1] = 1;
  rotated.positions[2] = 60;
  rotated.positions[3] = 70;
  const auto& transformed = builder.allocRunMatrix(font, 1);
  transformed.glyphs[0] = 1;
  transformed.positions[0] = 2;
  transformed.positions[1] = 1;
  transformed.positions[2] = 80;
  transformed.positions[3] = 0;
  transformed.positions[4] = 3;
  transformed.positions[5] = 90;
  auto op = PreparedSVGTestData::ShapeDraw();
  op.shape = nullptr;
  op.textBlob = builder.build();
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGExportOptions options = {};
  options.includeProvenance = true;
  pagx::SVGPreparedEmitter emitter(&defs, options, nullptr, nullptr, nullptr, nullptr);
  ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  ASSERT_EQ(emitter.emittedLeaves().size(), 4u);
  auto xml = out.release();
  auto first = pagx::PathDataFromSVGString(PreparedSVGTestData::Attribute(xml, "d")).getBounds();
  EXPECT_FLOAT_EQ(first.x, 20);
  EXPECT_FLOAT_EQ(first.y, 30);
  auto lastStart = xml.find("data-glyph=\"3\"");
  ASSERT_NE(lastStart, std::string::npos);
  auto last =
      pagx::PathDataFromSVGString(PreparedSVGTestData::Attribute(xml, "d", lastStart)).getBounds();
  EXPECT_FLOAT_EQ(last.x, 80);
  EXPECT_FLOAT_EQ(last.y, 90);
  EXPECT_FLOAT_EQ(last.width, 40);
  EXPECT_FLOAT_EQ(last.height, 60);
}

PAGX_TEST(PAGXPreparedSVGTest, ConicToleranceAccountsForActualLeafPlacementScale) {
  auto op = PreparedSVGTestData::ShapeDraw();
  tgfx::Path original = {};
  original.addOval(tgfx::Rect::MakeWH(20, 20));
  op.shape = tgfx::Shape::MakeFrom(original);
  op.matrix = tgfx::Matrix::MakeScale(100, 100);
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, {}, nullptr, nullptr, nullptr, nullptr);
  ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  std::string expected = {};
  ASSERT_TRUE(pagx::TGFXPathToSVGString(original, &expected, 200000, 0.01f / 100));
  EXPECT_EQ(PreparedSVGTestData::Attribute(out.release(), "d"), expected);
}

PAGX_TEST(PAGXPreparedSVGTest, EmptyGlyphIsValidEmptyWithoutNativeTextSubstitution) {
  const tgfx::GlyphID glyphs[] = {0, 2};
  const tgfx::Point positions[] = {{0, 0}, {20, 0}};
  auto op = PreparedSVGTestData::ShapeDraw();
  op.shape = nullptr;
  op.textBlob = tgfx::TextBlob::MakeFrom(glyphs, positions, 2, PreparedSVGTestData::PathFont());
  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Native;
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  options.diagnostics = &diagnostics;
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, options, nullptr, nullptr, nullptr, nullptr);
  ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  EXPECT_TRUE(emitter.validEmpty());
  EXPECT_TRUE(out.release().empty());
  ASSERT_FALSE(diagnostics.empty());
  bool reportedNativeFallback = false;
  for (const auto& diagnostic : diagnostics) {
    if (diagnostic.reasonCode == "prepared-native-layout-unproven") {
      reportedNativeFallback = true;
    }
  }
  EXPECT_TRUE(reportedNativeFallback);
  const tgfx::GlyphID emptyGlyphs[] = {2};
  const tgfx::Point emptyPositions[] = {{0, 0}};
  // Glyph 2 has an empty outline, the only zero-coverage blob tgfx can build.
  op.textBlob =
      tgfx::TextBlob::MakeFrom(emptyGlyphs, emptyPositions, 1, PreparedSVGTestData::PathFont());
  ASSERT_NE(op.textBlob, nullptr);
  pagx::XMLBuilder emptyGlyph;
  ASSERT_TRUE(emitter.Emit(emptyGlyph, op, 1, pagx::LayerPlacement::Background));
  EXPECT_TRUE(emitter.validEmpty());
  EXPECT_TRUE(emptyGlyph.release().empty());
}

PAGX_TEST(PAGXPreparedSVGTest, PainterBeforeTextModifierConsumesFinalGlyphState) {
  auto document = pagx::PAGXDocument::Make(200, 200);
  auto* font = PreparedSVGTestData::AuthorFont(document.get());
  auto* text = PreparedSVGTestData::AuthorText(document.get(), font);
  auto* color = document->makeNode<pagx::SolidColor>();
  color->color = {1, 0, 0, 1};
  auto* fill = document->makeNode<pagx::Fill>();
  fill->color = color;
  auto* modifier = document->makeNode<pagx::TextModifier>();
  modifier->fillColor = pagx::Color{0, 0, 1, 0.5f};
  modifier->position = {20, 10};
  modifier->alpha = 0.5f;
  auto* layer = document->makeNode<pagx::Layer>("layer");
  layer->contents = {text, fill, modifier};
  document->layers = {layer};
  document->applyLayout();
  pagx::SVGExportOptions options = {};
  options.exportAnimation = false;
  options.embedFontsAsWoff2 = false;
  options.includeProvenance = true;
  auto session = pagx::SVGExportSession::Make(document.get(), options);
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(0);
  ASSERT_NE(frame, nullptr);
  const auto* snapshot = frame->LookupLayer("root", layer);
  ASSERT_NE(snapshot, nullptr);
  ASSERT_FALSE(snapshot->draws.empty());
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, options, session->sharedBudget(), frame.get(), nullptr,
                                   nullptr);
  for (const auto& op : snapshot->draws) {
    ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  }
  auto xml = out.release();
  EXPECT_NE(xml.find("data-role=\"base\""), std::string::npos);
  EXPECT_NE(xml.find("data-role=\"overlay\""), std::string::npos);
  EXPECT_NE(xml.find("fill-opacity=\"0.5\""), std::string::npos);
  EXPECT_NE(xml.find("fill-opacity=\"0.25\""), std::string::npos);
}

PAGX_TEST(PAGXPreparedSVGTest, Woff2UsesActorFontIdentityAndActualDesignUnitsAndOffsets) {
  auto document = pagx::PAGXDocument::Make(200, 200);
  auto* font = PreparedSVGTestData::AuthorFont(document.get());
  font->glyphs[0]->offset = {100, 200};
  auto* text = PreparedSVGTestData::AuthorText(document.get(), font);
  text->text = "AA";
  auto* color = document->makeNode<pagx::SolidColor>();
  color->color = {1, 0, 0, 1};
  auto* fill = document->makeNode<pagx::Fill>();
  fill->color = color;
  auto* layer = document->makeNode<pagx::Layer>("layer");
  layer->contents = {text, fill};
  document->layers = {layer};
  document->applyLayout();
  auto session = pagx::SVGExportSession::Make(document.get());
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(0);
  ASSERT_NE(frame, nullptr);
  const auto* snapshot = frame->LookupLayer("root", layer);
  ASSERT_NE(snapshot, nullptr);
  pagx::Woff2UnicodeMap unicodeMapping = {{static_cast<uint32_t>('A'), 1}};
  std::unordered_map<const pagx::Font*, pagx::Woff2FontResult> fonts = {};
  fonts.emplace(font, pagx::BuildWoff2FromFont(font, "actual", &unicodeMapping));
  ASSERT_FALSE(fonts.at(font).woff2Data.empty());
  pagx::SVGExportOptions options = {};
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, options, session->sharedBudget(), frame.get(), nullptr,
                                   nullptr);
  emitter.setWoff2Fonts(&fonts);
  for (const auto& op : snapshot->draws) {
    ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  }
  auto xml = out.release();
  EXPECT_NE(xml.find("<text"), std::string::npos) << xml;
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "font-family"), fonts.at(font).familyName);
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "font-size"), "40");
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "x"), "24 44");
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "y"), "38 38");
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "font-weight"), "");
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "font-style"), "");
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "text-anchor"), "");
  EXPECT_NE(xml.find(">AA</text>"), std::string::npos) << xml;
  EXPECT_EQ(xml.find("data-pagx"), std::string::npos) << xml;
}

PAGX_TEST(PAGXPreparedSVGTest, OuterPainterDoesNotInheritInnerGroupAlphaAndCopiesStayDistinct) {
  auto document = pagx::PAGXDocument::Make(200, 200);
  auto* rectangle = document->makeNode<pagx::Rectangle>("geometry");
  rectangle->size = {20, 20};
  auto* innerColor = document->makeNode<pagx::SolidColor>();
  innerColor->color = {1, 0, 0, 1};
  auto* innerFill = document->makeNode<pagx::Fill>();
  innerFill->color = innerColor;
  auto* group = document->makeNode<pagx::Group>();
  group->alpha = 0.25f;
  group->elements = {rectangle, innerFill};
  auto* gradient = document->makeNode<pagx::LinearGradient>();
  gradient->startPoint = {0, 0};
  gradient->endPoint = {1, 0};
  gradient->fitsToGeometry = true;
  auto* first = document->makeNode<pagx::ColorStop>();
  first->color = {0, 0, 1, 1};
  first->offset = 0;
  auto* last = document->makeNode<pagx::ColorStop>();
  last->color = {0, 1, 0, 1};
  last->offset = 1;
  gradient->colorStops = {first, last};
  auto* outerFill = document->makeNode<pagx::Fill>();
  outerFill->color = gradient;
  auto* repeater = document->makeNode<pagx::Repeater>();
  repeater->copies = 2;
  repeater->position = {30, 0};
  repeater->startAlpha = 1;
  repeater->endAlpha = 0.5f;
  auto* layer = document->makeNode<pagx::Layer>("layer");
  layer->contents = {group, outerFill, repeater};
  document->layers = {layer};
  document->applyLayout();
  pagx::SVGExportOptions options = {};
  options.exportAnimation = false;
  options.includeProvenance = true;
  auto session = pagx::SVGExportSession::Make(document.get(), options);
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(0);
  ASSERT_NE(frame, nullptr);
  const auto* snapshot = frame->LookupLayer("root", layer);
  ASSERT_NE(snapshot, nullptr);
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, options, session->sharedBudget(), frame.get(), nullptr,
                                   nullptr);
  size_t gradientPaints = 0;
  size_t solidPaints = 0;
  std::vector<std::string> ids = {};
  for (const auto& op : snapshot->draws) {
    if (op.paintSnapshots.empty()) {
      continue;
    }
    const auto& paint = op.paintSnapshots[0];
    if (paint.colorSource.kind == tgfx::VectorColorSnapshot::Kind::Linear) {
      gradientPaints++;
      ASSERT_FALSE(op.copyProvenance.empty());
      EXPECT_FLOAT_EQ(paint.scopePainterAlpha, op.copyProvenance.back().alpha);
      EXPECT_EQ(paint.fitBounds.width(), 20);
    } else {
      solidPaints++;
    }
    ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
    for (const auto& leaf : emitter.emittedLeaves()) {
      EXPECT_EQ(std::find(ids.begin(), ids.end(), leaf.id), ids.end());
      ids.push_back(leaf.id);
    }
  }
  EXPECT_EQ(gradientPaints, 2u);
  EXPECT_EQ(solidPaints, 2u);
  EXPECT_EQ(ids.size(), 4u);
  auto xml = out.release();
  EXPECT_NE(xml.find("data-copies=\"0\""), std::string::npos);
  EXPECT_NE(xml.find("data-copies=\"1\""), std::string::npos);
  EXPECT_NE(xml.find("fill-opacity=\"1\""), std::string::npos);
  // tgfx steps copy alpha by progress / copies, so two copies from 1 to 0.5 are 1 and 0.75.
  EXPECT_NE(xml.find("fill-opacity=\"0.75\""), std::string::npos);
}

PAGX_TEST(PAGXPreparedSVGTest, BitmapGlyphKeepsOriginalResourceAndExactImageOffsetUnderVectorOnly) {
  tgfx::Bitmap bitmap(4, 6);
  auto* pixels = bitmap.lockPixels();
  ASSERT_NE(pixels, nullptr);
  std::memset(pixels, 255, bitmap.byteSize());
  bitmap.unlockPixels();
  auto encoded = tgfx::ImageCodec::Encode(tgfx::Pixmap(bitmap), tgfx::EncodedFormat::PNG, 100);
  ASSERT_NE(encoded, nullptr);
  auto codec = tgfx::ImageCodec::MakeFrom(encoded);
  ASSERT_NE(codec, nullptr);
  tgfx::ImageTypefaceBuilder builder;
  builder.addGlyph(codec, {3, 5}, 8);
  tgfx::Font font(builder.detach(), 2);
  font.setFauxBold(true);
  const tgfx::GlyphID glyphs[] = {1};
  const tgfx::Point positions[] = {{20, 30}};
  auto op = PreparedSVGTestData::ShapeDraw();
  op.shape = nullptr;
  op.textBlob = tgfx::TextBlob::MakeFrom(glyphs, positions, 1, font);
  op.paints[0].shader = nullptr;
  pagx::SVGExportOptions options = {};
  options.staticPolicy = pagx::SVGStaticExportPolicy::VectorOnly;
  pagx::GPUContext gpu;
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, options, nullptr, nullptr, &gpu, nullptr);
  ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  auto xml = out.release();
  EXPECT_NE(xml.find("<image"), std::string::npos);
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "transform"), "matrix(2 0 0 2 26 40)");
  auto uri = PreparedSVGTestData::Attribute(xml, "href");
  auto bytes = pagx::DecodeBase64DataURI(uri);
  ASSERT_NE(bytes, nullptr);
  int width = 0;
  int height = 0;
  ASSERT_TRUE(pagx::GetPNGDimensions(bytes->bytes(), bytes->size(), &width, &height));
  EXPECT_EQ(width, 4);
  EXPECT_EQ(height, 6);
}

PAGX_TEST(PAGXPreparedSVGTest, BitmapSolidShaderFoldingPreservesIntrinsicColorAndSeparateAlpha) {
  tgfx::Bitmap bitmap(4, 6);
  auto* pixels = bitmap.lockPixels();
  ASSERT_NE(pixels, nullptr);
  std::memset(pixels, 255, bitmap.byteSize());
  bitmap.unlockPixels();
  auto codec = tgfx::ImageCodec::MakeFrom(bitmap.encode());
  ASSERT_NE(codec, nullptr);
  tgfx::ImageTypefaceBuilder builder;
  builder.addGlyph(codec, {3, 5}, 8);
  const tgfx::GlyphID glyphs[] = {1};
  const tgfx::Point positions[] = {{20, 30}};
  auto op = PreparedSVGTestData::ShapeDraw();
  op.shape = nullptr;
  op.textBlob = tgfx::TextBlob::MakeFrom(glyphs, positions, 1, tgfx::Font(builder.detach(), 2));
  pagx::SVGExportOptions options = {};
  options.staticPolicy = pagx::SVGStaticExportPolicy::VectorOnly;
  pagx::GPUContext gpu;
  for (auto kind : {tgfx::VectorColorSnapshot::Kind::Solid, tgfx::VectorColorSnapshot::Kind::Linear,
                    tgfx::VectorColorSnapshot::Kind::Radial, tgfx::VectorColorSnapshot::Kind::Conic,
                    tgfx::VectorColorSnapshot::Kind::Diamond}) {
    auto& snapshot = op.paintSnapshots[0];
    snapshot.colorSource.kind = kind;
    snapshot.colorSource.color = {0, 0, 1, 0.75f};
    snapshot.colorSource.start = {0, 0};
    snapshot.colorSource.end = {0, 0};
    snapshot.colorSource.radius = 0;
    snapshot.colorSource.colors = {{0, 0, 1, 0.5f}, {0, 0, 1, 0.5f}};
    snapshot.scopePainterAlpha = 0.5f;
    snapshot.glyphAlpha = 0.5f;
    snapshot.shaderIsSolid = true;
    snapshot.shaderSolidColor = {0, 0, 1, 0.5f};
    op.paints[0].shader = tgfx::Shader::MakeColorShader(snapshot.shaderSolidColor)
                              ->makeWithMatrix(tgfx::Matrix::MakeTrans(10, 20));
    pagx::XMLBuilder defs;
    pagx::XMLBuilder out;
    pagx::SVGPreparedEmitter emitter(&defs, options, nullptr, nullptr, &gpu, nullptr);
    ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
    auto xml = out.release();
    EXPECT_NE(xml.find("<image"), std::string::npos);
    EXPECT_EQ(xml.find("<rect"), std::string::npos);
    EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "opacity"), "0.125");
    EXPECT_TRUE(defs.release().empty());
    auto bytes = pagx::DecodeBase64DataURI(PreparedSVGTestData::Attribute(xml, "href"));
    ASSERT_NE(bytes, nullptr);
    auto retainedCodec =
        tgfx::ImageCodec::MakeFrom(tgfx::Data::MakeWithCopy(bytes->bytes(), bytes->size()));
    ASSERT_NE(retainedCodec, nullptr);
    tgfx::Bitmap retainedPixels(retainedCodec->width(), retainedCodec->height());
    {
      // A Pixmap over a Bitmap holds its pixel lock for its lifetime.
      tgfx::Pixmap retainedPixmap(retainedPixels);
      ASSERT_TRUE(
          retainedCodec->readPixels(retainedPixmap.info(), retainedPixmap.writablePixels()));
    }
    const auto intrinsicColor = retainedPixels.getColor(1, 1);
    EXPECT_FLOAT_EQ(intrinsicColor.red, 1);
    EXPECT_FLOAT_EQ(intrinsicColor.green, 1);
    EXPECT_FLOAT_EQ(intrinsicColor.blue, 1);
    snapshot.role = tgfx::VectorPaintSnapshot::Role::Overlay;
    snapshot.overrideWeight = 0.5f;
    pagx::XMLBuilder overlay;
    ASSERT_TRUE(emitter.Emit(overlay, op, 1, pagx::LayerPlacement::Background));
    EXPECT_EQ(PreparedSVGTestData::Attribute(overlay.release(), "opacity"), "0.125");
    snapshot.role = tgfx::VectorPaintSnapshot::Role::Base;
  }
}

PAGX_TEST(PAGXPreparedSVGTest, BitmapGlyphShaderKeepsOriginalResourceAlphaAndOwnedPaint) {
  tgfx::Bitmap bitmap(4, 6);
  auto* pixels = bitmap.lockPixels();
  ASSERT_NE(pixels, nullptr);
  std::memset(pixels, 255, bitmap.byteSize());
  bitmap.unlockPixels();
  auto codec = tgfx::ImageCodec::MakeFrom(bitmap.encode());
  ASSERT_NE(codec, nullptr);
  tgfx::ImageTypefaceBuilder builder;
  builder.addGlyph(codec, {3, 5}, 8);
  const tgfx::GlyphID glyphs[] = {1};
  const tgfx::Point positions[] = {{20, 30}};
  auto op = PreparedSVGTestData::ShapeDraw();
  op.shape = nullptr;
  op.textBlob = tgfx::TextBlob::MakeFrom(glyphs, positions, 1, tgfx::Font(builder.detach(), 2));
  auto& snapshot = op.paintSnapshots[0];
  snapshot.colorSource.kind = tgfx::VectorColorSnapshot::Kind::Linear;
  snapshot.colorSource.start = {20, 30};
  snapshot.colorSource.end = {40, 30};
  snapshot.colorSource.colors = {{0, 0, 1, 0.5f}, {0, 1, 1, 0.5f}};
  snapshot.scopePainterAlpha = 0.5f;
  snapshot.glyphAlpha = 0.5f;
  op.paints[0].shader = tgfx::Shader::MakeLinearGradient(
      snapshot.colorSource.start, snapshot.colorSource.end, snapshot.colorSource.colors);
  pagx::SVGExportOptions options = {};
  options.staticPolicy = pagx::SVGStaticExportPolicy::VectorOnly;
  pagx::GPUContext gpu;
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, options, nullptr, nullptr, &gpu, nullptr);
  ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  auto xml = out.release();
  EXPECT_NE(xml.find("<rect"), std::string::npos);
  EXPECT_NE(PreparedSVGTestData::Attribute(xml, "fill").find("url(#"), std::string::npos);
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "fill-opacity"), "0.25");
  auto definitions = defs.release();
  EXPECT_NE(definitions.find("<mask"), std::string::npos);
  EXPECT_EQ(PreparedSVGTestData::Attribute(definitions, "mask-type"), "alpha");
  EXPECT_EQ(PreparedSVGTestData::Attribute(definitions, "stop-opacity"), "0.5");
  EXPECT_EQ(PreparedSVGTestData::Attribute(definitions, "transform"), "matrix(2 0 0 2 26 40)");
}

PAGX_TEST(PAGXPreparedSVGTest, BakeConsumesRetainedShaderInsteadOfRebuildingOwnedParameters) {
  auto op = PreparedSVGTestData::ShapeDraw();
  auto& source = op.paintSnapshots[0].colorSource;
  source.kind = tgfx::VectorColorSnapshot::Kind::Conic;
  source.colors = {{1, 0, 0, 1}, {0, 0, 1, 1}};
  source.endAngle = 360;
  const std::vector<tgfx::Color> retainedColors = {tgfx::Color::Green(), tgfx::Color::Green()};
  op.paints[0].shader = tgfx::Shader::MakeConicGradient(source.center, 0, 360, retainedColors);
  pagx::GPUContext gpu;
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, {}, nullptr, nullptr, &gpu, nullptr);
  ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  auto xml = out.release();
  auto bytes = pagx::DecodeBase64DataURI(PreparedSVGTestData::Attribute(xml, "href"));
  ASSERT_NE(bytes, nullptr);
  auto data = tgfx::Data::MakeWithCopy(bytes->bytes(), bytes->size());
  auto codec = tgfx::ImageCodec::MakeFrom(data);
  ASSERT_NE(codec, nullptr);
  tgfx::Bitmap bitmap(codec->width(), codec->height());
  {
    // A Pixmap over a Bitmap holds its pixel lock for its lifetime.
    tgfx::Pixmap pixmap(bitmap);
    ASSERT_TRUE(codec->readPixels(pixmap.info(), pixmap.writablePixels()));
  }
  auto color = bitmap.getColor(bitmap.width() / 2, bitmap.height() / 2);
  EXPECT_FLOAT_EQ(color.red, 0);
  EXPECT_FLOAT_EQ(color.green, 1);
  EXPECT_FLOAT_EQ(color.blue, 0);
  EXPECT_FLOAT_EQ(color.alpha, 1);
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "width"), "20");
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "height"), "20");
  EXPECT_EQ(codec->width(), 40);
  EXPECT_EQ(codec->height(), 40);
}

PAGX_TEST(PAGXPreparedSVGTest, OwnedImagePatternRetainsSamplingAndSharedResourceBudget) {
  tgfx::Bitmap bitmap(4, 6);
  auto* pixels = bitmap.lockPixels();
  ASSERT_NE(pixels, nullptr);
  std::memset(pixels, 255, bitmap.byteSize());
  bitmap.unlockPixels();
  auto image = tgfx::Image::MakeFrom(bitmap);
  ASSERT_NE(image, nullptr);
  auto op = PreparedSVGTestData::ShapeDraw();
  auto& snapshot = op.paintSnapshots[0];
  auto& source = snapshot.colorSource;
  source.kind = tgfx::VectorColorSnapshot::Kind::ImagePattern;
  source.image = image;
  source.tileModeX = tgfx::TileMode::Repeat;
  source.tileModeY = tgfx::TileMode::Decal;
  source.sampling = tgfx::SamplingOptions(tgfx::FilterMode::Nearest, tgfx::MipmapMode::None);
  source.matrix = tgfx::Matrix::MakeTrans(3, 5);
  snapshot.fitMatrix = tgfx::Matrix::MakeScale(2, 2);
  op.paints[0].shader =
      tgfx::Shader::MakeImageShader(image, source.tileModeX, source.tileModeY, source.sampling);
  pagx::SVGExportOptions options = {};
  options.staticPolicy = pagx::SVGStaticExportPolicy::VectorOnly;
  pagx::GPUContext gpu;
  auto budget = std::make_shared<pagx::SVGExportBudget>(options.budget);
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, options, budget, nullptr, &gpu, nullptr);
  ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  auto pixelsAfterFirst = budget->remaining(pagx::SVGBudgetKind::RasterPixels);
  ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  EXPECT_EQ(budget->remaining(pagx::SVGBudgetKind::RasterPixels), pixelsAfterFirst);
  auto definitions = defs.release();
  EXPECT_EQ(PreparedSVGTestData::Attribute(definitions, "patternTransform"),
            "matrix(2 0 0 2 6 10)");
  EXPECT_EQ(PreparedSVGTestData::Attribute(definitions, "image-rendering"), "pixelated");
  auto uri = PreparedSVGTestData::Attribute(definitions, "href");
  auto bytes = pagx::DecodeBase64DataURI(uri);
  ASSERT_NE(bytes, nullptr);
  int width = 0;
  int height = 0;
  ASSERT_TRUE(pagx::GetPNGDimensions(bytes->bytes(), bytes->size(), &width, &height));
  EXPECT_EQ(width, 4);
  EXPECT_EQ(height, 6);
  options.budget.maxEncodedBytes = 1;
  auto smallBudget = std::make_shared<pagx::SVGExportBudget>(options.budget);
  pagx::XMLBuilder smallDefs;
  pagx::XMLBuilder smallOut;
  pagx::SVGPreparedEmitter smallEmitter(&smallDefs, options, smallBudget, nullptr, nullptr,
                                        nullptr);
  EXPECT_FALSE(smallEmitter.Emit(smallOut, op, 1, pagx::LayerPlacement::Background));
  EXPECT_TRUE(smallBudget->failed());
  EXPECT_TRUE(smallOut.release().empty());
  source.tileModeX = tgfx::TileMode::Mirror;
  pagx::XMLBuilder mirrorDefs;
  pagx::XMLBuilder mirrorOut;
  pagx::SVGPreparedEmitter mirrorEmitter(&mirrorDefs, {}, nullptr, nullptr, nullptr, nullptr);
  EXPECT_FALSE(mirrorEmitter.Emit(mirrorOut, op, 1, pagx::LayerPlacement::Background));
  EXPECT_TRUE(mirrorEmitter.failed());
}

// A prepared image pattern whose decoded image is gone is a policy decision: BestEffort drops only
// that paint and keeps the rest of the draw alive, while PreserveAppearance rejects it instead of
// emitting an image reference that can never resolve.
PAGX_TEST(PAGXPreparedSVGTest, MissingImagePatternPaintDropsOnlyUnderBestEffort) {
  auto op = PreparedSVGTestData::ShapeDraw();
  op.paintSnapshots[0].colorSource.kind = tgfx::VectorColorSnapshot::Kind::ImagePattern;
  op.paintSnapshots[0].colorSource.image = nullptr;

  pagx::SVGExportOptions bestEffort = {};
  bestEffort.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  bestEffort.diagnostics = &diagnostics;
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, bestEffort, nullptr, nullptr, nullptr, nullptr);
  EXPECT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  EXPECT_TRUE(out.release().empty());
  EXPECT_FALSE(emitter.failed());
  bool dropped = false;
  bool rejected = false;
  for (const auto& diagnostic : diagnostics) {
    dropped = dropped || (diagnostic.reasonCode == "prepared-pattern-missing" &&
                          diagnostic.action == pagx::SVGDiagnosticAction::Dropped);
    rejected = rejected || diagnostic.action == pagx::SVGDiagnosticAction::Rejected;
  }
  EXPECT_TRUE(dropped);
  EXPECT_FALSE(rejected);

  pagx::SVGExportOptions preserve = {};
  preserve.staticPolicy = pagx::SVGStaticExportPolicy::PreserveAppearance;
  std::vector<pagx::SVGDiagnostic> preserveDiagnostics = {};
  preserve.diagnostics = &preserveDiagnostics;
  pagx::XMLBuilder preserveDefs;
  pagx::XMLBuilder preserveOut;
  pagx::SVGPreparedEmitter preserveEmitter(&preserveDefs, preserve, nullptr, nullptr, nullptr,
                                           nullptr);
  EXPECT_FALSE(preserveEmitter.Emit(preserveOut, op, 1, pagx::LayerPlacement::Background));
  EXPECT_TRUE(preserveEmitter.failed());
  bool preserveRejected = false;
  for (const auto& diagnostic : preserveDiagnostics) {
    preserveRejected =
        preserveRejected || (diagnostic.reasonCode == "prepared-pattern-missing" &&
                             diagnostic.action == pagx::SVGDiagnosticAction::Rejected);
  }
  EXPECT_TRUE(preserveRejected);
}

// Authored Image.data already carries the encoded stream an SVG embed must reproduce. A runtime
// wrapper that cannot be snapshotted without a GPU context must not hide those bytes.
PAGX_TEST_PRIVATE(PAGXPreparedSVGTest, AuthoredImageBytesEmitWithoutGpuContext) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* image = MakeTestPNGImage(document.get());
  ASSERT_NE(image->data, nullptr);
  image->filePath = "hash:authored-image";
  image->runtimeImage = pagx::PAGImage::MakeFromData(image->data);
  ASSERT_NE(image->runtimeImage, nullptr);
  auto* pattern = document->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->scaleMode = pagx::ScaleMode::Stretch;
  pattern->mipmapMode = pagx::MipmapMode::None;
  auto* fill = document->makeNode<pagx::Fill>();
  fill->color = pattern;
  auto* rect = document->makeNode<pagx::Rectangle>();
  rect->size = {20, 20};
  auto* layer = document->makeNode<pagx::Layer>("image");
  layer->contents = {rect, fill};
  document->layers = {layer};
  document->applyLayout();

  pagx::SVGExportOptions options = {};
  options.exportAnimation = false;
  options.embedFontsAsWoff2 = false;
  options.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  options.diagnostics = &diagnostics;
  auto session = pagx::SVGExportSession::Make(document.get(), options);
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(0);
  ASSERT_NE(frame, nullptr);
  ASSERT_FALSE(frame->layers.empty());

  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, options, session->sharedBudget(), frame.get(), nullptr,
                                   session.get(), nullptr);
  bool emitted = false;
  for (const auto& frameLayer : frame->layers) {
    for (const auto& op : frameLayer.draws) {
      emitted = emitter.Emit(out, op, 1, pagx::LayerPlacement::Background) || emitted;
    }
  }
  EXPECT_TRUE(emitted);
  EXPECT_FALSE(emitter.failed());
  auto definitions = defs.release();
  auto xml = out.release();
  EXPECT_NE(definitions.find("data:image/png;base64,"), std::string::npos) << definitions;
  EXPECT_FALSE(xml.empty()) << xml;
  for (const auto& diagnostic : diagnostics) {
    EXPECT_NE(diagnostic.reasonCode, "prepared-image-failed") << diagnostic.message;
    EXPECT_NE(diagnostic.reasonCode, "budget-exceeded") << diagnostic.message;
    EXPECT_NE(diagnostic.action, pagx::SVGDiagnosticAction::Rejected) << diagnostic.message;
  }

  pagx::ImageResourceCache cache(nullptr);
  pagx::ImageResourceLimits limits = {};
  auto resource = cache.resolve(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  ASSERT_EQ(resource->state, pagx::ResourceState::Ready);
  EXPECT_EQ(resource->mimeType, "image/png");
  EXPECT_EQ(resource->width, 2);
  EXPECT_EQ(resource->height, 2);
  ASSERT_NE(resource->encodedData, nullptr);
  EXPECT_EQ(resource->encodedData->size(), image->data->size());
  EXPECT_EQ(std::memcmp(resource->encodedData->bytes(), image->data->bytes(),
                        image->data->size()),
            0);
      // clang-format on
  )
}

// A runtime image with no authored bytes can only be reproduced by a GPU snapshot. BestEffort must
// lose just that paint while the sibling layer keeps exporting and nothing is rejected.
PAGX_TEST_PRIVATE(PAGXPreparedSVGTest, RuntimeImageWithoutContextDropsOnlyUnderBestEffort) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto emitAll = [](pagx::PAGXDocument* document, const pagx::SVGExportOptions& options,
                    std::string* xml, bool* emitterFailed) {
    auto session = pagx::SVGExportSession::Make(document, options);
    if (session == nullptr) {
      return false;
    }
    auto frame = session->PrepareFrame(0);
    if (frame == nullptr) {
      return false;
    }
    pagx::XMLBuilder defs;
    pagx::XMLBuilder out;
    pagx::SVGPreparedEmitter emitter(&defs, options, session->sharedBudget(), frame.get(), nullptr,
                                     session.get(), nullptr);
    bool ok = true;
    for (const auto& frameLayer : frame->layers) {
      for (const auto& op : frameLayer.draws) {
        ok = emitter.Emit(out, op, 1, pagx::LayerPlacement::Background) && ok;
      }
    }
    *emitterFailed = emitter.failed();
    *xml = out.release();
    return ok;
  };
  auto makeDocument = []() {
    auto document = pagx::PAGXDocument::Make(200, 100);
    auto* image = document->makeNode<pagx::Image>();
    image->filePath = "hash:runtime-only";
    image->runtimeImage = pagx::PAGImage::MakeFromDataURI(
        "data:image/png;base64,"
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg==");
    auto* pattern = document->makeNode<pagx::ImagePattern>();
    pattern->image = image;
    pattern->scaleMode = pagx::ScaleMode::Stretch;
    pattern->mipmapMode = pagx::MipmapMode::None;
    auto* imageFill = document->makeNode<pagx::Fill>();
    imageFill->color = pattern;
    auto* imageRect = document->makeNode<pagx::Rectangle>();
    imageRect->size = {40, 40};
    auto* imageLayer = document->makeNode<pagx::Layer>("image");
    imageLayer->contents = {imageRect, imageFill};
    auto* solidRect = document->makeNode<pagx::Rectangle>();
    solidRect->position = {60, 0};
    solidRect->size = {40, 40};
    auto* solidColor = document->makeNode<pagx::SolidColor>();
    solidColor->color = {0.2f, 0.6f, 0.9f, 1};
    auto* solidFill = document->makeNode<pagx::Fill>();
    solidFill->color = solidColor;
    auto* solidLayer = document->makeNode<pagx::Layer>("solid");
    solidLayer->contents = {solidRect, solidFill};
    document->layers = {imageLayer, solidLayer};
    document->applyLayout();
    return document;
  };

  auto bestEffortDocument = makeDocument();
  pagx::SVGExportOptions bestEffort = {};
  bestEffort.exportAnimation = false;
  bestEffort.embedFontsAsWoff2 = false;
  bestEffort.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  std::vector<pagx::SVGDiagnostic> bestEffortDiagnostics = {};
  bestEffort.diagnostics = &bestEffortDiagnostics;
  std::string bestEffortXml;
  bool bestEffortFailed = true;
  EXPECT_TRUE(emitAll(bestEffortDocument.get(), bestEffort, &bestEffortXml, &bestEffortFailed));
  EXPECT_FALSE(bestEffortFailed);
  EXPECT_FALSE(bestEffortXml.empty());
  EXPECT_NE(bestEffortXml.find("<rect"), std::string::npos) << bestEffortXml;
  bool dropped = false;
  bool rejected = false;
  for (const auto& diagnostic : bestEffortDiagnostics) {
    dropped = dropped || (diagnostic.action == pagx::SVGDiagnosticAction::Dropped &&
                          diagnostic.reasonCode == "prepared-image-failed");
    rejected = rejected || diagnostic.action == pagx::SVGDiagnosticAction::Rejected;
    EXPECT_NE(diagnostic.reasonCode, "budget-exceeded") << diagnostic.message;
  }
  EXPECT_TRUE(dropped);
  EXPECT_FALSE(rejected);

  auto preserveDocument = makeDocument();
  pagx::SVGExportOptions preserve = {};
  preserve.exportAnimation = false;
  preserve.embedFontsAsWoff2 = false;
  preserve.staticPolicy = pagx::SVGStaticExportPolicy::PreserveAppearance;
  std::vector<pagx::SVGDiagnostic> preserveDiagnostics = {};
  preserve.diagnostics = &preserveDiagnostics;
  std::string preserveXml;
  bool preserveFailed = false;
  EXPECT_FALSE(emitAll(preserveDocument.get(), preserve, &preserveXml, &preserveFailed));
  EXPECT_TRUE(preserveFailed);
  bool preserveRejected = false;
  for (const auto& diagnostic : preserveDiagnostics) {
    preserveRejected = preserveRejected ||
                       (diagnostic.action == pagx::SVGDiagnosticAction::Rejected &&
                        diagnostic.reasonCode == "prepared-image-failed");
    EXPECT_NE(diagnostic.reasonCode, "budget-exceeded") << diagnostic.message;
  }
  EXPECT_TRUE(preserveRejected);
      // clang-format on
  )
}

// Authored Image.data is the embed's real source. On the web target the runtime image is the
// editor's texture-backed canvas cache and no GPU context is available to snapshot it, so the
// authored bytes must win over that runtime image and be emitted unchanged.
PAGX_TEST(PAGXPreparedSVGTest, AuthoredImageBytesBeatTextureBackedRuntime) {
  pag::DeviceLockScope lock;
  if (!static_cast<bool>(lock)) {
    GTEST_SKIP() << "no GPU device available on this platform";
  }
  auto surface = tgfx::Surface::Make(lock.context(), 2, 2);
  ASSERT_NE(surface, nullptr);
  surface->getCanvas()->clear(tgfx::Color::Red());
  auto textureImage = surface->makeImageSnapshot();
  ASSERT_NE(textureImage, nullptr);
  if (!textureImage->isTextureBacked()) {
    GTEST_SKIP() << "the backend did not hand back a texture backed snapshot";
  }
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* image = MakeTestPNGImage(document.get());
  ASSERT_NE(image->data, nullptr);
  auto authoredBytes = image->data;
  image->filePath = "hash:authored-image";
  auto runtimeImage = pagx::MakeFrom(textureImage);
  ASSERT_NE(runtimeImage, nullptr);
  pagx::ImageRuntimePayload payload = {};
  payload.owner = document.get();
  payload.image = image;
  payload.runtimeImage = runtimeImage;
  ASSERT_TRUE(document->loadImages({payload}));
  auto* pattern = document->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->scaleMode = pagx::ScaleMode::Stretch;
  pattern->mipmapMode = pagx::MipmapMode::None;
  auto* fill = document->makeNode<pagx::Fill>();
  fill->color = pattern;
  auto* rect = document->makeNode<pagx::Rectangle>();
  rect->size = {20, 20};
  auto* layer = document->makeNode<pagx::Layer>("image");
  layer->contents = {rect, fill};
  document->layers = {layer};
  document->applyLayout();

  // A texture-backed runtime image must not require a locked context when authored bytes exist.
  pagx::ImageResourceCache cache(nullptr);
  pagx::ImageResourceLimits limits = {};
  auto resource = cache.resolve(image, pagx::ImageConsumer::ImagePattern, limits, nullptr);
  ASSERT_EQ(resource->state, pagx::ResourceState::Ready) << resource->reason;
  EXPECT_EQ(resource->mimeType, "image/png");
  ASSERT_NE(resource->encodedData, nullptr);
  EXPECT_EQ(resource->encodedData->size(), authoredBytes->size());
  EXPECT_EQ(
      std::memcmp(resource->encodedData->bytes(), authoredBytes->bytes(), authoredBytes->size()),
      0);

  pagx::SVGExportOptions options = {};
  options.exportAnimation = false;
  options.embedFontsAsWoff2 = false;
  options.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  options.diagnostics = &diagnostics;
  auto session = pagx::SVGExportSession::Make(document.get(), options);
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(0);
  ASSERT_NE(frame, nullptr);
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  // The web emitter has no GPU context; the authored stream is all the embed needs.
  pagx::SVGPreparedEmitter emitter(&defs, options, session->sharedBudget(), frame.get(), nullptr,
                                   session.get(), nullptr);
  bool emitted = false;
  for (const auto& frameLayer : frame->layers) {
    for (const auto& op : frameLayer.draws) {
      emitted = emitter.Emit(out, op, 1, pagx::LayerPlacement::Background) || emitted;
    }
  }
  EXPECT_TRUE(emitted);
  EXPECT_FALSE(emitter.failed());
  auto definitions = defs.release();
  auto xml = out.release();
  EXPECT_NE(definitions.find("data:image/png;base64,"), std::string::npos) << definitions;
  EXPECT_FALSE(xml.empty()) << xml;
  for (const auto& diagnostic : diagnostics) {
    EXPECT_NE(diagnostic.reasonCode, "prepared-image-failed") << diagnostic.message;
    EXPECT_NE(diagnostic.action, pagx::SVGDiagnosticAction::Rejected) << diagnostic.message;
  }
}

// Builds an image-pattern layer plus a solid sibling. The Image keeps an independent runtime
// wrapper so the prepared draw exists even when the authored bytes are removed, while callers can
// clear the actor correlation map to force the emitter's authored fallback paths.
static std::shared_ptr<pagx::PAGXDocument> MakePreparedPatternFallbackDocument(bool withData) {
  auto document = pagx::PAGXDocument::Make(120, 100);
  auto* image = MakeTestPNGImage(document.get());
  auto authoredBytes = image->data;
  image->filePath = "hash:prepared-pattern-fallback";
  pagx::ImageRuntimePayload payload = {};
  payload.owner = document.get();
  payload.image = image;
  payload.runtimeImage = pagx::PAGImage::MakeFromData(authoredBytes);
  if (payload.runtimeImage == nullptr || !document->loadImages({payload})) {
    return nullptr;
  }
  if (!withData) {
    image->data = nullptr;
  }
  auto* pattern = document->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->scaleMode = pagx::ScaleMode::Stretch;
  pattern->mipmapMode = pagx::MipmapMode::None;
  auto* imageFill = document->makeNode<pagx::Fill>();
  imageFill->color = pattern;
  auto* imageRect = document->makeNode<pagx::Rectangle>();
  imageRect->size = {40, 40};
  auto* imageLayer = document->makeNode<pagx::Layer>("image");
  imageLayer->contents = {imageRect, imageFill};
  auto* solidRect = document->makeNode<pagx::Rectangle>();
  solidRect->position = {60, 0};
  solidRect->size = {40, 40};
  auto* solidColor = document->makeNode<pagx::SolidColor>();
  solidColor->color = {0.2f, 0.6f, 0.9f, 1};
  auto* solidFill = document->makeNode<pagx::Fill>();
  solidFill->color = solidColor;
  auto* solidLayer = document->makeNode<pagx::Layer>("solid");
  solidLayer->contents = {solidRect, solidFill};
  document->layers = {imageLayer, solidLayer};
  document->applyLayout();
  return document;
}

// Prepares one frame, detaches every actor's runtime image correlation, and emits the owned draws
// with no GPU context. Only the authored Image bytes can keep the image paint alive in this state.
static bool EmitPreparedFrameWithoutImageSources(pagx::PAGXDocument* document,
                                                 const pagx::SVGExportOptions& options,
                                                 std::string* definitions, std::string* xml,
                                                 bool* emitterFailed,
                                                 bool withAuthoredSources = true) {
  auto session = pagx::SVGExportSession::Make(document, options);
  if (session == nullptr) {
    return false;
  }
  auto frame = session->PrepareFrame(0);
  if (frame == nullptr) {
    return false;
  }
  auto ownedFrame = std::const_pointer_cast<pagx::SVGFrameSnapshot>(frame);
  for (auto& instance : ownedFrame->instances) {
    instance->actors.imageSources.clear();
  }
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  std::unordered_set<const pagx::Node*> authoredSources = {};
  if (withAuthoredSources) {
    for (const auto& node : document->nodes) {
      authoredSources.insert(node.get());
    }
  }
  pagx::SVGPreparedEmitter emitter(&defs, options, session->sharedBudget(), ownedFrame.get(),
                                   nullptr, session.get(), nullptr);
  if (withAuthoredSources) {
    emitter.setAuthoredSources(&authoredSources);
  }
  bool ok = true;
  for (const auto& frameLayer : frame->layers) {
    emitter.setInstancePath(frameLayer.instancePath);
    emitter.setLayerPath(frameLayer.layerPath);
    for (const auto& op : frameLayer.draws) {
      ok = emitter.Emit(out, op, 1, pagx::LayerPlacement::Background) && ok;
    }
  }
  *emitterFailed = emitter.failed();
  *definitions = defs.release();
  *xml = out.release();
  return ok;
}

// The prepared draw's runtime wrapper does not have to be present in the actor image map: the
// authored Image behind the current painter still carries the exact encoded stream the embed needs.
PAGX_TEST(PAGXPreparedSVGTest, ImagePatternAuthoredBytesFallBackWhenImageSourcesMiss) {
  auto document = MakePreparedPatternFallbackDocument(true);
  ASSERT_NE(document, nullptr);
  std::shared_ptr<pagx::Data> authoredBytes = nullptr;
  for (const auto& node : document->nodes) {
    if (node->nodeType() != pagx::NodeType::Image) {
      continue;
    }
    const auto* image = static_cast<const pagx::Image*>(node.get());
    if (image->data != nullptr) {
      authoredBytes = image->data;
    }
  }
  ASSERT_NE(authoredBytes, nullptr);
  pagx::SVGExportOptions options = {};
  options.exportAnimation = false;
  options.embedFontsAsWoff2 = false;
  options.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  options.diagnostics = &diagnostics;
  std::string definitions;
  std::string xml;
  bool emitterFailed = true;
  ASSERT_TRUE(EmitPreparedFrameWithoutImageSources(document.get(), options, &definitions, &xml,
                                                   &emitterFailed));
  EXPECT_FALSE(emitterFailed);
  EXPECT_FALSE(xml.empty()) << xml;
  EXPECT_NE(definitions.find("data:image/png;base64,"), std::string::npos) << definitions;
  // Falling back to authored bytes must keep the original stream instead of snapshotting the
  // runtime wrapper, which would re-encode it.
  auto expected = pagx::Base64Encode(authoredBytes->bytes(), authoredBytes->size());
  EXPECT_NE(definitions.find(expected), std::string::npos) << definitions;
  for (const auto& diagnostic : diagnostics) {
    EXPECT_NE(diagnostic.reasonCode, "prepared-image-failed") << diagnostic.message;
    EXPECT_NE(diagnostic.reasonCode, "budget-exceeded") << diagnostic.message;
    EXPECT_NE(diagnostic.action, pagx::SVGDiagnosticAction::Rejected) << diagnostic.message;
  }
}

// Without a dereferenceable painter tag, the frozen actor resource endpoints still correlate the
// runtime wrapper with the authored Image that owns the embed bytes.
PAGX_TEST(PAGXPreparedSVGTest, ImagePatternAuthoredBytesFallBackThroughInstanceEndpoints) {
  auto document = MakePreparedPatternFallbackDocument(true);
  ASSERT_NE(document, nullptr);
  pagx::SVGExportOptions options = {};
  options.exportAnimation = false;
  options.embedFontsAsWoff2 = false;
  options.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  options.diagnostics = &diagnostics;
  std::string definitions;
  std::string xml;
  bool emitterFailed = true;
  ASSERT_TRUE(EmitPreparedFrameWithoutImageSources(document.get(), options, &definitions, &xml,
                                                   &emitterFailed, false));
  EXPECT_FALSE(emitterFailed);
  EXPECT_FALSE(xml.empty()) << xml;
  EXPECT_NE(definitions.find("data:image/png;base64,"), std::string::npos) << definitions;
  for (const auto& diagnostic : diagnostics) {
    EXPECT_NE(diagnostic.reasonCode, "prepared-image-failed") << diagnostic.message;
    EXPECT_NE(diagnostic.action, pagx::SVGDiagnosticAction::Rejected) << diagnostic.message;
  }
}

// The same detached actor map without authored bytes has no context-free source: BestEffort drops
// only the image paint, while PreserveAppearance rejects the document.
PAGX_TEST(PAGXPreparedSVGTest, ImagePatternAuthoredFallbackWithoutDataDropsOrRejects) {
  {
    auto document = MakePreparedPatternFallbackDocument(false);
    ASSERT_NE(document, nullptr);
    pagx::SVGExportOptions options = {};
    options.exportAnimation = false;
    options.embedFontsAsWoff2 = false;
    options.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
    std::vector<pagx::SVGDiagnostic> diagnostics = {};
    options.diagnostics = &diagnostics;
    std::string definitions;
    std::string xml;
    bool emitterFailed = true;
    EXPECT_TRUE(EmitPreparedFrameWithoutImageSources(document.get(), options, &definitions, &xml,
                                                     &emitterFailed));
    EXPECT_FALSE(emitterFailed);
    EXPECT_FALSE(xml.empty()) << xml;
    EXPECT_EQ(definitions.find("data:image"), std::string::npos) << definitions;
    bool dropped = false;
    for (const auto& diagnostic : diagnostics) {
      dropped = dropped || (diagnostic.action == pagx::SVGDiagnosticAction::Dropped &&
                            diagnostic.reasonCode == "prepared-image-failed");
      EXPECT_NE(diagnostic.reasonCode, "budget-exceeded") << diagnostic.message;
      EXPECT_NE(diagnostic.action, pagx::SVGDiagnosticAction::Rejected) << diagnostic.message;
    }
    EXPECT_TRUE(dropped);
  }
  {
    auto document = MakePreparedPatternFallbackDocument(false);
    ASSERT_NE(document, nullptr);
    pagx::SVGExportOptions options = {};
    options.exportAnimation = false;
    options.embedFontsAsWoff2 = false;
    options.staticPolicy = pagx::SVGStaticExportPolicy::PreserveAppearance;
    std::vector<pagx::SVGDiagnostic> diagnostics = {};
    options.diagnostics = &diagnostics;
    std::string definitions;
    std::string xml;
    bool emitterFailed = false;
    EXPECT_FALSE(EmitPreparedFrameWithoutImageSources(document.get(), options, &definitions, &xml,
                                                      &emitterFailed));
    EXPECT_TRUE(emitterFailed);
    bool rejected = false;
    for (const auto& diagnostic : diagnostics) {
      rejected = rejected || (diagnostic.action == pagx::SVGDiagnosticAction::Rejected &&
                              diagnostic.reasonCode == "prepared-image-failed");
    }
    EXPECT_TRUE(rejected);
  }
}

// Builds a document whose image paint cannot resolve at emission: the authored bytes are a
// truncated PNG while the runtime image is valid, so the prepared draw exists and the failure is
// reported by the image resolver rather than by the runtime layer builder.
static std::shared_ptr<pagx::PAGXDocument> MakeUnresolvableImagePaintDocument() {
  auto document = pagx::PAGXDocument::Make(300, 200);
  auto* imageLayer = document->makeNode<pagx::Layer>("image");
  auto* rect = document->makeNode<pagx::Rectangle>();
  rect->position = {20, 20};
  rect->size = {120, 80};
  auto* image = document->makeNode<pagx::Image>();
  static const uint8_t kTruncatedPNG[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
  image->data = pagx::Data::MakeWithCopy(kTruncatedPNG, sizeof(kTruncatedPNG));
  auto runtimeImage = pagx::PAGImage::MakeFromDataURI(
      "data:image/png;base64,"
      "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJg"
      "gg==");
  pagx::ImageRuntimePayload payload = {};
  payload.owner = document.get();
  payload.image = image;
  payload.runtimeImage = runtimeImage;
  if (runtimeImage == nullptr || !document->loadImages({payload})) {
    return nullptr;
  }
  auto* pattern = document->makeNode<pagx::ImagePattern>();
  pattern->image = image;
  pattern->scaleMode = pagx::ScaleMode::Stretch;
  pattern->mipmapMode = pagx::MipmapMode::None;
  auto* fill = document->makeNode<pagx::Fill>();
  fill->color = pattern;
  imageLayer->contents = {rect, fill};
  auto* solidLayer = document->makeNode<pagx::Layer>("solid");
  auto* solidRect = document->makeNode<pagx::Rectangle>();
  solidRect->position = {180, 20};
  solidRect->size = {80, 60};
  auto* solidColor = document->makeNode<pagx::SolidColor>();
  solidColor->color = {0.2f, 0.6f, 0.9f, 1};
  auto* solidFill = document->makeNode<pagx::Fill>();
  solidFill->color = solidColor;
  solidLayer->contents = {solidRect, solidFill};
  document->layers = {imageLayer, solidLayer};
  document->applyLayout();
  return document;
}

// A paint whose image cannot be resolved must lose only that paint under BestEffort: the prepared
// draw still exists, so the writer must not mark the layer prepared-draw-failed or reject the
// document.
PAGX_TEST(PAGXPreparedSVGTest, BestEffortDropsUnresolvableImagePaintWithoutRejectingLayer) {
  auto document = MakeUnresolvableImagePaintDocument();
  ASSERT_NE(document, nullptr);
  pagx::SVGExportOptions options = {};
  options.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  EXPECT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<rect"), std::string::npos) << svg;
  EXPECT_EQ(svg.find("data:image"), std::string::npos) << svg;
  bool dropped = false;
  for (const auto& diagnostic : diagnostics) {
    EXPECT_NE(diagnostic.reasonCode, "prepared-draw-failed") << diagnostic.message;
    EXPECT_NE(diagnostic.action, pagx::SVGDiagnosticAction::Rejected) << diagnostic.message;
    dropped = dropped || diagnostic.action == pagx::SVGDiagnosticAction::Dropped;
  }
  EXPECT_TRUE(dropped);
}

// PreserveAppearance must keep rejecting the same prepared image paint: the default policy cannot
// silently lose an image whose authored bytes are broken.
PAGX_TEST(PAGXPreparedSVGTest, PreserveAppearanceRejectsUnresolvableImagePaint) {
  auto document = MakeUnresolvableImagePaintDocument();
  ASSERT_NE(document, nullptr);
  pagx::SVGExportOptions options = {};
  options.staticPolicy = pagx::SVGStaticExportPolicy::PreserveAppearance;
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  options.diagnostics = &diagnostics;
  EXPECT_TRUE(pagx::SVGExporter::ToSVG(*document, options).empty());
  bool rejected = false;
  for (const auto& diagnostic : diagnostics) {
    rejected = rejected || (diagnostic.action == pagx::SVGDiagnosticAction::Rejected &&
                            diagnostic.reasonCode == "prepared-image-failed");
  }
  EXPECT_TRUE(rejected);
}

// A paint that needs a GPU bake cannot be hosted without a locked context. BestEffort drops that
// paint instead of failing the draw; PreserveAppearance still rejects it.
PAGX_TEST(PAGXPreparedSVGTest, BakeWithoutContextDropsPaintOnlyUnderBestEffort) {
  tgfx::Bitmap bitmap(2, 2);
  auto* pixels = bitmap.lockPixels();
  ASSERT_NE(pixels, nullptr);
  std::memset(pixels, 255, bitmap.byteSize());
  bitmap.unlockPixels();
  auto codec = tgfx::ImageCodec::MakeFrom(bitmap.encode());
  ASSERT_NE(codec, nullptr);
  auto image = tgfx::Image::MakeFrom(codec);
  ASSERT_NE(image, nullptr);

  auto makeOp = [&image]() {
    auto op = PreparedSVGTestData::ShapeDraw();
    auto& source = op.paintSnapshots[0].colorSource;
    source.kind = tgfx::VectorColorSnapshot::Kind::ImagePattern;
    source.image = image;
    // A linear mipmap cannot be hosted natively, so this paint requires a bake.
    source.sampling = tgfx::SamplingOptions(tgfx::FilterMode::Linear, tgfx::MipmapMode::Linear);
    source.fitMatrix = tgfx::Matrix::I();
    op.paints[0].shader = tgfx::Shader::MakeColorShader(tgfx::Color::Red());
    return op;
  };

  pagx::SVGExportOptions bestEffort = {};
  bestEffort.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  std::vector<pagx::SVGDiagnostic> bestEffortDiagnostics = {};
  bestEffort.diagnostics = &bestEffortDiagnostics;
  {
    auto op = makeOp();
    pagx::XMLBuilder defs;
    pagx::XMLBuilder out;
    // No GPU context: a bake cannot run on the web target.
    pagx::SVGPreparedEmitter emitter(&defs, bestEffort, nullptr, nullptr, nullptr, nullptr);
    EXPECT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
    EXPECT_FALSE(emitter.failed());
    EXPECT_TRUE(out.release().empty());
    bool dropped = false;
    for (const auto& diagnostic : bestEffortDiagnostics) {
      dropped = dropped || (diagnostic.action == pagx::SVGDiagnosticAction::Dropped &&
                            diagnostic.reasonCode == "prepared-bake-context");
      EXPECT_NE(diagnostic.action, pagx::SVGDiagnosticAction::Rejected) << diagnostic.message;
    }
    EXPECT_TRUE(dropped);
  }

  pagx::SVGExportOptions preserve = {};
  preserve.staticPolicy = pagx::SVGStaticExportPolicy::PreserveAppearance;
  std::vector<pagx::SVGDiagnostic> preserveDiagnostics = {};
  preserve.diagnostics = &preserveDiagnostics;
  {
    auto op = makeOp();
    pagx::XMLBuilder defs;
    pagx::XMLBuilder out;
    pagx::SVGPreparedEmitter emitter(&defs, preserve, nullptr, nullptr, nullptr, nullptr);
    EXPECT_FALSE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
    EXPECT_TRUE(emitter.failed());
    bool rejected = false;
    for (const auto& diagnostic : preserveDiagnostics) {
      rejected = rejected || (diagnostic.action == pagx::SVGDiagnosticAction::Rejected &&
                              diagnostic.reasonCode == "prepared-bake-context");
    }
    EXPECT_TRUE(rejected);
  }
}

PAGX_TEST(PAGXPreparedSVGTest, BitmapGlyphExportsWithoutGpuContext) {
  tgfx::Bitmap bitmap(4, 6);
  auto* pixels = bitmap.lockPixels();
  ASSERT_NE(pixels, nullptr);
  std::memset(pixels, 255, bitmap.byteSize());
  bitmap.unlockPixels();
  auto codec = tgfx::ImageCodec::MakeFrom(bitmap.encode());
  ASSERT_NE(codec, nullptr);
  tgfx::ImageTypefaceBuilder builder;
  builder.addGlyph(codec, {3, 5}, 8);
  const tgfx::GlyphID glyphs[] = {1};
  const tgfx::Point positions[] = {{20, 30}};
  auto op = PreparedSVGTestData::ShapeDraw();
  op.shape = nullptr;
  op.textBlob = tgfx::TextBlob::MakeFrom(glyphs, positions, 1, tgfx::Font(builder.detach(), 2));
  op.paints[0].shader = nullptr;
  pagx::SVGExportOptions options = {};
  options.staticPolicy = pagx::SVGStaticExportPolicy::PreserveAppearance;
  options.textMode = pagx::SVGTextExportMode::Fidelity;
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  options.diagnostics = &diagnostics;
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, options, nullptr, nullptr, nullptr, nullptr);
  ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  EXPECT_FALSE(emitter.failed());
  auto xml = out.release();
  EXPECT_NE(xml.find("<image"), std::string::npos);
  EXPECT_EQ(PreparedSVGTestData::Attribute(xml, "transform"), "matrix(2 0 0 2 26 40)");
  auto bytes = pagx::DecodeBase64DataURI(PreparedSVGTestData::Attribute(xml, "href"));
  ASSERT_NE(bytes, nullptr);
  int width = 0;
  int height = 0;
  ASSERT_TRUE(pagx::GetPNGDimensions(bytes->bytes(), bytes->size(), &width, &height));
  EXPECT_EQ(width, 4);
  EXPECT_EQ(height, 6);
  auto exportedCodec =
      tgfx::ImageCodec::MakeFrom(tgfx::Data::MakeWithCopy(bytes->bytes(), bytes->size()));
  ASSERT_NE(exportedCodec, nullptr);
  tgfx::Bitmap exportedBitmap(width, height);
  {
    tgfx::Pixmap pixmap(exportedBitmap);
    ASSERT_NE(pixmap.writablePixels(), nullptr);
    ASSERT_TRUE(exportedCodec->readPixels(pixmap.info(), pixmap.writablePixels()));
  }
  EXPECT_FLOAT_EQ(exportedBitmap.getColor(1, 1).alpha, 1.0f);
  EXPECT_TRUE(diagnostics.empty());
}

PAGX_TEST(PAGXPreparedSVGTest, FailedBakeDoesNotFallBackToNativeSolidOrReleaseSuccessfulLeaves) {
  auto op = PreparedSVGTestData::ShapeDraw();
  auto& source = op.paintSnapshots[0].colorSource;
  source.kind = tgfx::VectorColorSnapshot::Kind::Diamond;
  source.colors = {{1, 0, 0, 1}, {0, 0, 1, 1}};
  source.radius = 10;
  op.paints[0].shader = tgfx::Shader::MakeDiamondGradient(source.center, 10, source.colors);
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  auto budget = std::make_shared<pagx::SVGExportBudget>(pagx::SVGBudget{});
  pagx::SVGPreparedEmitter emitter(&defs, {}, budget, nullptr, nullptr, nullptr);
  EXPECT_FALSE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  EXPECT_TRUE(emitter.failed());
  EXPECT_TRUE(budget->failed());
  EXPECT_TRUE(emitter.emittedLeaves().empty());
  EXPECT_TRUE(out.release().empty());
  op = PreparedSVGTestData::ShapeDraw();
  EXPECT_FALSE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
}

PAGX_TEST(PAGXPreparedSVGTest, PlacementFilteringAndFailureAreLatched) {
  auto op = PreparedSVGTestData::ShapeDraw();
  op.paints[0].placement = tgfx::LayerPlacement::Foreground;
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, {}, nullptr, nullptr, nullptr, nullptr);
  ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  EXPECT_TRUE(emitter.validEmpty());
  ASSERT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Foreground));
  EXPECT_FALSE(emitter.validEmpty());
  op.paintSnapshots.clear();
  EXPECT_FALSE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Foreground));
  EXPECT_TRUE(emitter.failed());
  op.paintSnapshots.emplace_back();
  EXPECT_FALSE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Foreground));
}

PAGX_TEST(PAGXPreparedSVGTest, LocalXMLFailureLatchesTheSharedPreparedExportFailure) {
  auto op = PreparedSVGTestData::ShapeDraw();
  auto xmlBudget = std::make_shared<pagx::XMLBuilder::Budget>();
  xmlBudget->maxOutputBytes = 10;
  auto budget = std::make_shared<pagx::SVGExportBudget>(pagx::SVGBudget{});
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out(false, 2, 0, 0, xmlBudget);
  pagx::SVGPreparedEmitter emitter(&defs, {}, budget, nullptr, nullptr, nullptr);
  EXPECT_FALSE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  EXPECT_TRUE(emitter.failed());
  EXPECT_TRUE(budget->failed());
  pagx::XMLBuilder another;
  EXPECT_FALSE(emitter.Emit(another, op, 1, pagx::LayerPlacement::Background));
  EXPECT_TRUE(another.release().empty());
}

PAGX_TEST(PAGXPreparedSVGTest, GeometryGlyphAndBakeBudgetsRejectBeforeOutput) {
  auto op = PreparedSVGTestData::ShapeDraw();
  pagx::SVGExportOptions options = {};
  options.budget.maxGeometryPoints = 1;
  auto budget = std::make_shared<pagx::SVGExportBudget>(options.budget);
  pagx::XMLBuilder defs;
  pagx::XMLBuilder out;
  pagx::SVGPreparedEmitter emitter(&defs, options, budget, nullptr, nullptr, nullptr);
  EXPECT_FALSE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
  EXPECT_TRUE(budget->failed());
  EXPECT_TRUE(out.release().empty());
  options = {};
  options.budget.maxGlyphs = 1;
  auto glyphBudget = std::make_shared<pagx::SVGExportBudget>(options.budget);
  op.shape = nullptr;
  const tgfx::GlyphID glyphs[] = {1, 1};
  const tgfx::Point positions[] = {{0, 0}, {20, 0}};
  op.textBlob = tgfx::TextBlob::MakeFrom(glyphs, positions, 2, PreparedSVGTestData::PathFont());
  pagx::XMLBuilder glyphDefs;
  pagx::XMLBuilder glyphOut;
  pagx::SVGPreparedEmitter glyphEmitter(&glyphDefs, options, glyphBudget, nullptr, nullptr,
                                        nullptr);
  EXPECT_FALSE(glyphEmitter.Emit(glyphOut, op, 1, pagx::LayerPlacement::Background));
  EXPECT_TRUE(glyphOut.release().empty());
  options = {};
  options.staticPolicy = pagx::SVGStaticExportPolicy::VectorOnly;
  op = PreparedSVGTestData::ShapeDraw();
  auto& source = op.paintSnapshots[0].colorSource;
  source.kind = tgfx::VectorColorSnapshot::Kind::Conic;
  source.colors = {{1, 0, 0, 1}, {0, 0, 1, 1}};
  source.startAngle = 0;
  source.endAngle = 360;
  op.paints[0].shader = tgfx::Shader::MakeConicGradient(source.center, 0, 360, source.colors);
  pagx::XMLBuilder bakeDefs;
  pagx::XMLBuilder bakeOut;
  pagx::SVGPreparedEmitter bakeEmitter(&bakeDefs, options, nullptr, nullptr, nullptr, nullptr);
  EXPECT_FALSE(bakeEmitter.Emit(bakeOut, op, 1, pagx::LayerPlacement::Background));
  EXPECT_TRUE(bakeEmitter.failed());
  EXPECT_TRUE(bakeOut.release().empty());
}

PAGX_TEST(PAGXPreparedSVGTest, GlyphRangesBelongToTheActualPainterAndNotItsPaintRoles) {
  const tgfx::GlyphID glyphs[] = {1, 1};
  const tgfx::Point positions[] = {{0, 0}, {20, 0}};
  auto op = PreparedSVGTestData::ShapeDraw();
  op.shape = nullptr;
  op.textBlob = tgfx::TextBlob::MakeFrom(glyphs, positions, 2, PreparedSVGTestData::PathFont());
  ASSERT_NE(op.textBlob, nullptr);
  int firstPainter = 0;
  int secondPainter = 0;
  op.geometryOrdinal = 7;
  op.painterEndpoint = &firstPainter;
  auto overlay = op.paintSnapshots.front();
  overlay.role = tgfx::VectorPaintSnapshot::Role::Overlay;
  overlay.colorSource.color = {0, 0, 1, 1};
  op.paintSnapshots.push_back(overlay);
  op.paints.push_back(op.paints.front());
  pagx::SVGPreparedGlyphCursors cursors = {};
  EXPECT_EQ(pagx::SVGPreparedEmitter::TakeGlyphOrdinal(op, &cursors), 0u);
  op.painterEndpoint = &secondPainter;
  EXPECT_EQ(pagx::SVGPreparedEmitter::TakeGlyphOrdinal(op, &cursors), 0u);
  op.painterEndpoint = &firstPainter;
  EXPECT_EQ(pagx::SVGPreparedEmitter::TakeGlyphOrdinal(op, &cursors), 2u);
  pagx::XMLBuilder defs;
  pagx::XMLBuilder output;
  pagx::SVGExportOptions options = {};
  options.includeProvenance = true;
  pagx::SVGPreparedEmitter emitter(&defs, options, nullptr, nullptr, nullptr, nullptr);
  EXPECT_NE(emitter.EmitDraw(output, op, 1, pagx::LayerPlacement::Background),
            pagx::SVGPreparedEmitResult::Failed);
  const auto xml = output.release();
  EXPECT_NE(xml.find("data-glyph=\"0\""), std::string::npos);
  EXPECT_NE(xml.find("data-glyph=\"1\""), std::string::npos);
  EXPECT_EQ(xml.find("data-glyph=\"2\""), std::string::npos);
}

PAGX_TEST(PAGXPreparedSVGTest, StableLeafIdentitySurvivesAnAbsentBaseAndChangingGeometryOrdinals) {
  int source = 0;
  int painter = 0;
  int firstSourceEndpoint = 0;
  int secondSourceEndpoint = 0;
  int firstPainterEndpoint = 0;
  int secondPainterEndpoint = 0;
  pagx::SVGInstanceLayerSnapshot first = {};
  first.layerPath = "root/layer[0]/composition/layer[1]";
  first.elementPaths[&firstSourceEndpoint] = "/element[0]";
  first.elementPaths[&firstPainterEndpoint] = "/element[1]";
  pagx::SVGInstanceLayerSnapshot second = {};
  second.layerPath = first.layerPath;
  second.elementPaths[&secondSourceEndpoint] = "/element[0]";
  second.elementPaths[&secondPainterEndpoint] = "/element[1]";
  auto op = PreparedSVGTestData::ShapeDraw();
  op.sourceTag = &source;
  op.painterTag = &painter;
  op.sourceEndpoint = &firstSourceEndpoint;
  op.painterEndpoint = &firstPainterEndpoint;
  op.geometryOrdinal = 2;
  const auto role = tgfx::VectorPaintSnapshot::Role::Overlay;
  const auto key = pagx::SVGPreparedEmitter::LeafKey(op, 3, role, &first);
  const auto id = pagx::SVGPreparedDrawIdentity(first, op, 3, role);
  op.sourceEndpoint = &secondSourceEndpoint;
  op.painterEndpoint = &secondPainterEndpoint;
  op.geometryOrdinal = 9;
  const auto later = pagx::SVGPreparedEmitter::LeafKey(op, 3, role, &second);
  EXPECT_EQ(key, later);
  EXPECT_EQ(pagx::SVGPreparedLeafKeyHash{}(key), pagx::SVGPreparedLeafKeyHash{}(later));
  EXPECT_EQ(id, pagx::SVGPreparedDrawIdentity(second, op, 3, role));
  EXPECT_FALSE(key == pagx::SVGPreparedEmitter::LeafKey(
                          op, 3, tgfx::VectorPaintSnapshot::Role::Base, &second));
  second.elementPaths[&secondPainterEndpoint] = "/element[2]";
  EXPECT_FALSE(key == pagx::SVGPreparedEmitter::LeafKey(op, 3, role, &second));
}

PAGX_TEST(PAGXPreparedSVGTest, FoldedLayerIdNormalizesIllegalIdAndKeepsLegalId) {
  auto emitWithFoldedId = [](const std::string& layerId) {
    auto op = PreparedSVGTestData::ShapeDraw();
    pagx::XMLBuilder defs;
    pagx::XMLBuilder out;
    pagx::SVGPreparedEmitter emitter(&defs, {}, nullptr, nullptr, nullptr, nullptr);
    emitter.setFoldedLayerId(layerId);
    EXPECT_TRUE(emitter.Emit(out, op, 1, pagx::LayerPlacement::Background));
    return out.release();
  };
  auto illegal = emitWithFoldedId("2:86");
  ASSERT_FALSE(illegal.empty());
  EXPECT_NE(illegal.find("id=\"pagx_id_323a3836\""), std::string::npos) << illegal;
  EXPECT_EQ(illegal.find("id=\"2:86\""), std::string::npos) << illegal;
  auto legal = emitWithFoldedId("abc");
  ASSERT_FALSE(legal.empty());
  EXPECT_NE(legal.find("id=\"abc\""), std::string::npos) << legal;
}

}  // namespace pag
