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
#include "base/PAGTest.h"
#include "cli/CommandExport.h"
#include "pagx/HTMLD2CPage.h"
#include "pagx/HTMLExporter.h"
#include "pagx/HTMLImporter.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/html/d2c/D2CConverter.h"
#include "pagx/nodes/BackgroundBlurStyle.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/ViewModel.h"
#include "pagx/utils/Base64.h"
#include "pagx/utils/StringParser.h"
#include "pagx/xml/XMLDOM.h"
#include "tgfx/core/ImageCodec.h"
#include "utils/CliTestUtils.h"
#include "utils/PAGXImageTestUtils.h"
#include "utils/PAGXTestUtils.h"
#include "utils/ProjectPath.h"
#include "utils/ZipTestUtils.h"

namespace pag {
using namespace pagx::d2c;

CLI_TEST(PAGXHTMLD2CTest, SelectSceneFramesInOrder) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="2000" height="1200">
    <Resources><Composition id="unused"><Layer name="resource" data-node-type="15"/></Composition></Resources>
    <Layer><Layer name="__layout" layout="vertical"><Layer name="Board/A" width="375" height="500" data-node-type="15"/>
    <Layer name="Board:A" width="900" height="600" data-node-type="4"/>
    <Layer name="hidden" width="800" height="600" visible="false" data-node-type="15"/></Layer></Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  auto frames = converter.frames(nullptr);
  ASSERT_EQ(frames.size(), 2u);
  EXPECT_EQ(frames[0].name, "Board/A");
  EXPECT_EQ(frames[0].bounds.width, 375);
  EXPECT_EQ(frames[1].index, 2u);
  options.frameIndex = 2;
  EXPECT_EQ(converter.frames(nullptr).front().name, "Board:A");
}

CLI_TEST(PAGXHTMLD2CTest, RenderOneArtboardAtItsLocalOrigin) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="1200" height="900">
    <Layer id="board" name="Board" data-node-type="15" width="100" height="60"
           matrix="1,0,0,1,900,700">
      <Rectangle size="100,60" position="50,30"/><Fill color="#123456"/>
      <Layer name="Inside"><Text text="One"/></Layer>
    </Layer>
    <Layer id="other" name="Other" data-node-type="15" width="120" height="90"/>
    </pagx>)");
  ASSERT_TRUE(doc);
  pagx::HTMLExportRequest request;
  request.frameName = "Board";
  request.rendering.extractStyleSheet = false;
  pagx::HTMLD2CReport report;
  std::string error;
  auto html = pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/HTMLBoard"),
      pagx::HTMLOutputMode::Fragment, request, &report, &error);
  ASSERT_FALSE(html.empty()) << error;
  ASSERT_EQ(report.frames.size(), 1u);
  EXPECT_EQ(report.frames.front().sourceId, "board");
  EXPECT_EQ(report.frames.front().width, 100);
  EXPECT_NE(html.find("width:100px;height:60px"), std::string::npos);
  EXPECT_NE(html.find("data-name=\"Inside\""), std::string::npos);
  EXPECT_NE(html.find("#123456"), std::string::npos);
  EXPECT_EQ(html.find("900px"), std::string::npos);
  EXPECT_EQ(html.find("data-name=\"Other\""), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, OverlappingArtboardsCullOnlyInsideTheSelectedPage) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="100"><Layer>
    <Layer name="A" data-node-type="15" width="100" height="100">
      <Rectangle size="100,100"/><Fill color="#FF0000"/>
      <Layer><Rectangle size="10,10"/><Fill color="#FF0000"/></Layer>
      <Layer><Rectangle size="20,20"/><Fill color="#000000"/></Layer>
    </Layer>
    <Layer name="B" data-node-type="15" width="100" height="100">
      <Rectangle size="100,100"/><Fill color="#00FF00"/></Layer></Layer></pagx>)");
  ASSERT_TRUE(doc);
  auto path = ProjectPath::Absolute("test/out/OverlappingBoards/page.html");
  pagx::HTMLExportRequest options = pagx::HTMLExportRequest::D2C();
  options.fit = pagx::HTMLD2CFit::None;
  pagx::HTMLD2CReport report;
  std::vector<std::string> files;
  std::string error;
  for (bool cull : {false, true}) {
    options.cullOccluded = cull;
    options.frameName.clear();
    options.frameIndex = 0;
    ASSERT_TRUE(pagx::HTMLExporter::ToFiles(*doc, path, options, &files, &report, &error)) << error;
    ASSERT_EQ(report.frames.size(), 2u);
    EXPECT_EQ(report.frames[0].name, "A");
    EXPECT_EQ(report.frames[1].name, "B");
    EXPECT_EQ(report.occluded, cull ? 1u : 0u);
    options.frameName = "A";
    ASSERT_TRUE(pagx::HTMLExporter::ToFile(*doc, path, options, &report, &error)) << error;
    EXPECT_EQ(report.frames.front().name, "A");
    options.frameName.clear();
    options.frameIndex = 2;
    ASSERT_TRUE(pagx::HTMLExporter::ToFile(*doc, path, options, &report, &error)) << error;
    EXPECT_EQ(report.frames.front().name, "B");
    EXPECT_EQ(report.occluded, 0u);
  }
}

CLI_TEST(PAGXHTMLD2CTest, CoverageDependsOnThePageAndAncestorPixelGrid) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="1920" height="460">
    <Resources><Composition id="shared" width="32" height="32">
      <Layer id="inInstance"><Rectangle size="32,32" position="16,16"/><Fill color="#FF0000"/></Layer>
      <Layer><Rectangle size="32,32" position="16,16"/><Fill color="#000000"/></Layer>
    </Composition></Resources>
    <Layer id="equal"><Rectangle size="1920,200" position="960,100"/><Fill color="#FF0000"/></Layer>
    <Layer><Rectangle size="1920,200" position="960,100"/><Fill color="#000000"/></Layer>
    <Layer y="210.25">
      <Layer id="inset"><Rectangle size="30,30" position="20,20"/><Fill color="#FF0000"/></Layer>
      <Layer id="fraction"><Rectangle size="40,40" position="20,20"/><Fill color="#FF0000"/></Layer>
      <Layer><Rectangle size="40,40" position="20,20"/><Fill color="#000000"/></Layer>
    </Layer>
    <Layer matrix="0.5,0,0,0.5,0,260">
      <Layer id="scaled"><Rectangle size="38,38" position="20,20"/><Fill color="#FF0000"/></Layer>
      <Layer><Rectangle size="40,40" position="20,20"/><Fill color="#000000"/></Layer>
    </Layer>
    <Layer composition="@shared" y="300"/><Layer composition="@shared" y="340.25"/>
    <Layer y="390" scrollRect="0,0,40,40">
      <Layer id="clipped"><Text text="Check"/></Layer>
      <Layer><Rectangle size="40,40" position="20,20"/><Fill color="#000000"/></Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  for (auto fit : {pagx::HTMLD2CFit::None, pagx::HTMLD2CFit::Auto, pagx::HTMLD2CFit::Scale,
                   pagx::HTMLD2CFit::Zoom, pagx::HTMLD2CFit::Rem, pagx::HTMLD2CFit::Vw}) {
    pagx::HTMLD2COptions options;
    options.fit = fit;
    Converter converter(*doc, options);
    converter.selectPage(nullptr);
    for (auto id : {"equal", "clipped", "inset"})
      EXPECT_EQ(converter.visible(doc->findNode<pagx::Layer>(id)), fit != pagx::HTMLD2CFit::None)
          << id << " fit " << static_cast<int>(fit);
    for (auto id : {"fraction", "scaled", "inInstance"})
      EXPECT_TRUE(converter.visible(doc->findNode<pagx::Layer>(id))) << id;
  }
}

CLI_TEST(PAGXHTMLD2CTest, BoundedScaleCullsOnlyIndependentFinalPaints) {
  auto doc = pagx::PAGXImporter::FromXML(R"xml(<pagx width="1000" height="300">
    <Layer id="panel" width="1000" height="300" layout="horizontal" data-node-type="15">
      <Layer id="inset" x="8" y="8" includeInLayout="false">
        <Rectangle size="24,24" position="12,12"/><Fill color="#ff0000"/></Layer>
      <Layer id="opaque" includeInLayout="false">
        <Rectangle size="40,40" position="20,20"/><Fill color="#000000"/></Layer>
      <Layer id="action" x="108" y="8" includeInLayout="false" data-action="open">
        <Rectangle size="24,24" position="12,12"/><Fill color="#ff0000"/></Layer>
      <Layer x="100" includeInLayout="false">
        <Rectangle size="40,40" position="20,20"/><Fill color="#000000"/></Layer>
      <Layer id="themed" x="208" y="8" includeInLayout="false">
        <Rectangle size="24,24" position="12,12"/><Fill color="#ff0000"/></Layer>
      <Layer x="200" includeInLayout="false">
        <Rectangle size="40,40" position="20,20"/>
        <Fill color="#000000" data-css-color="var(--theme, #000000)"/></Layer>
    </Layer></pagx>)xml");
  ASSERT_TRUE(doc);
  auto request = pagx::HTMLExportRequest::D2C();
  pagx::HTMLD2CReport report;
  std::string error;
  auto render = [&](float scale) {
    return pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/CullInsets"),
        pagx::HTMLOutputMode::Fragment, request, {scale}, &report, &error);
  };
  EXPECT_TRUE(render(-1).empty());
  EXPECT_FALSE(error.empty());
  EXPECT_TRUE(render(NAN).empty());
  for (auto fit : {pagx::HTMLD2CFit::Auto, pagx::HTMLD2CFit::Scale, pagx::HTMLD2CFit::Rem,
                   pagx::HTMLD2CFit::Vw, pagx::HTMLD2CFit::Zoom}) {
    request.fit = fit;
    for (float scale : {0.f, 0.24f, 0.25f}) {
      auto html = render(scale);
      ASSERT_FALSE(html.empty()) << error;
      auto start = html.find("<template data-pagx-source-map");
      ASSERT_NE(start, std::string::npos);
      auto live = html.substr(0, start);
      bool covered = PageFit(fit, 1000) == pagx::HTMLD2CFit::Scale && scale == 0.25f;
      EXPECT_EQ(report.occluded, covered ? 1u : 0u);
      EXPECT_EQ(live.find("data-node-id=\"inset\"") == std::string::npos, covered);
      EXPECT_EQ(html.find("data-pagx-omitted=\"covered\"", start) != std::string::npos, covered);
      EXPECT_NE(live.find("data-node-id=\"action\""), std::string::npos);
      EXPECT_NE(live.find("data-node-id=\"themed\""), std::string::npos);
    }
  }
  request.fit = pagx::HTMLD2CFit::Scale;
  request.cullOccluded = false;
  EXPECT_FALSE(render(1).empty());
  EXPECT_EQ(report.occluded, 0u);
}

CLI_TEST(PAGXHTMLD2CTest, OcclusionUsesResolvedPaintInsetsOnBothLayers) {
  auto compare = [](const std::string& lower, const std::string& upper, size_t expected) {
    auto doc = pagx::PAGXImporter::FromXML("<pagx width=\"100\" height=\"100\"><Layer " + lower +
        "><Rectangle size=\"10,10\"/><Fill color=\"#FF0000\"/></Layer><Layer " + upper +
        "><Rectangle size=\"25,25\"/><Fill color=\"#00FF00\"/></Layer></pagx>");
    ASSERT_TRUE(doc);
    pagx::HTMLExportRequest options;
    options.cullOccluded = true;
    pagx::HTMLD2CReport report;
    auto html = pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/CullInsets"),
        pagx::HTMLOutputMode::Fragment, options, &report, nullptr);
    ASSERT_FALSE(html.empty());
    EXPECT_EQ(report.occluded, expected) << lower << " / " << upper;
  };
  const std::string size = "width=\"100\" height=\"100\"";
  compare(size, size + " padding=\"30\"", 0);
  compare(size + " padding=\"30\"", size, 0);
  compare(size + " padding=\"30\"", size + " contentsPadding=\"30\"", 1);
  compare(size, size + " padding=\"30\" contentsPadding=\"0\"", 1);
}
CLI_TEST(PAGXHTMLD2CTest, PlainDocumentUsesWholeCanvas) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="840" height="400">
    <Layer><Text text="hello"/></Layer><Layer><Rectangle size="8,4"/><Fill color="#123456"/></Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  auto frames = converter.frames(nullptr);
  ASSERT_EQ(frames.size(), 1u);
  EXPECT_EQ(frames[0].layer, nullptr);
  EXPECT_EQ(frames[0].bounds.height, 400);
}

CLI_TEST(PAGXHTMLD2CTest, OcclusionRequiresActualOpaqueGeometry) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="100"><Layer>
    <Layer id="covered"><Rectangle size="10,10" position="10,10"/><Fill color="#FF0000"/></Layer>
    <Layer id="outside" x="65"><Rectangle size="5,5" position="5,5"/><Fill color="#00FF00"/></Layer>
    <Layer width="100" height="100"><Rectangle size="20,20" position="10,10"/><Fill color="#000000"/></Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  options.fit = pagx::HTMLD2CFit::None;
  Converter converter(*doc, options);
  converter.selectPage(nullptr);
  EXPECT_FALSE(converter.visible(doc->findNode<pagx::Layer>("covered")));
  EXPECT_TRUE(converter.visible(doc->findNode<pagx::Layer>("outside")));
  doc->viewModel = doc->makeNode<pagx::ViewModel>();
  Converter bound(*doc, options);
  bound.selectPage(nullptr);
  EXPECT_TRUE(bound.visible(doc->findNode<pagx::Layer>("covered")));
}

CLI_TEST(PAGXHTMLD2CTest, InferredRowsAndSemanticHeading) {
  D2CNode page;
  page.box = {0, 0, 240, 150};
  for (auto r :
       {pagx::Rect{10, 10, 50, 40}, pagx::Rect{70, 10, 50, 40}, pagx::Rect{10, 70, 160, 25}}) {
    D2CNode text;
    text.kind = Kind::Text;
    text.box = r;
    text.runs.emplace_back();
    text.runs[0].size = r.height;
    text.runs[0].text = "readable";
    page.children.push_back(std::move(text));
  }
  pagx::HTMLD2CFrameReport report;
  Flowify(page, true, report);
  Annotate(page);
  ASSERT_TRUE(page.layout);
  ASSERT_EQ(page.children.size(), 1u);
  auto& inset = page.children[0];
  ASSERT_EQ(inset.name, "__content");
  ASSERT_EQ(inset.children.size(), 2u);
  auto& row = inset.children[0];
  ASSERT_TRUE(row.layout && row.layout->row);
  ASSERT_EQ(row.children.size(), 2u);
  EXPECT_EQ(row.children[0].tag, "h1");
  EXPECT_EQ(row.children[1].tag, "h2");
  EXPECT_EQ(row.children[1].marginLeft, 10);
  EXPECT_EQ(inset.children[1].marginTop, 20);
}

CLI_TEST(PAGXHTMLD2CTest, LocalFlowRetainsInterleavedPaintOrder) {
  D2CNode panel;
  panel.box = {0, 0, 120, 100};
  for (auto box :
       {pagx::Rect{8, 60, 20, 16}, pagx::Rect{-10, 0, 160, 40}, pagx::Rect{6, 4, 22, 12},
        pagx::Rect{88, 7, 8, 6}, pagx::Rect{102, 6, 12, 8}, pagx::Rect{16, 70, 80, 28}}) {
    D2CNode item;
    item.kind = Kind::Placeholder;
    item.box = box;
    panel.children.push_back(std::move(item));
  }
  auto& label = panel.children[2];
  label.kind = Kind::Text;
  label.runs.emplace_back();
  label.runs.front().text = "Time";
  pagx::HTMLD2CFrameReport report;
  // An unrelated transformed decoration cannot force the status row out of flow.
  for (bool intersects : {false, true}) {
    auto transformed = panel;
    auto& decoration = transformed.children.front();
    decoration.transform = "matrix(-1,0,0,-1,28,76)";
    decoration.transformedBounds = intersects ? pagx::Rect{4, 0, 10, 10} : decoration.box;
    Flowify(transformed, false, report);
    EXPECT_EQ(transformed.children.size(), intersects ? 6u : 4u);
  }
  Flowify(panel, false, report);
  ASSERT_EQ(panel.children.size(), 4u);
  EXPECT_EQ(panel.children[1].box.x, -10);
  auto& row = panel.children[2];
  ASSERT_TRUE(row.layout && row.layout->row);
  EXPECT_EQ(row.box.x, 6);
  EXPECT_EQ(row.box.y, 4);
  EXPECT_EQ(row.children.size(), 3u);
  EXPECT_EQ(panel.children.back().box.y, 70);
}

CLI_TEST(PAGXHTMLD2CTest, ClippedOverlapPreservesSourceOrderAndHeight) {
  D2CNode box;
  box.box = {0, 0, 100, 50};
  box.clip = true;
  D2CNode a;
  a.kind = Kind::Text;
  a.name = "one";
  a.box = {0, 0, 90, 70};
  D2CNode b = a;
  b.name = "two";
  b.box.x = 10;
  box.children = {a, b};
  pagx::HTMLD2CFrameReport report;
  Flowify(box, false, report);
  EXPECT_FALSE(box.layout);
  EXPECT_FALSE(box.paddingTop);
  EXPECT_EQ(box.children[0].name, "one");
  EXPECT_EQ(box.children[1].name, "two");
  EXPECT_FALSE(report.diagnostics.empty());
}

CLI_TEST(PAGXHTMLD2CTest, SharedCompositionRetainsBothTextInstances) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="320" height="160"><Resources>
    <Composition id="card" width="130" height="50"><Layer width="130" height="50"><Text text="Hello 世界" fontSize="30"/><Fill color="#432100"/></Layer></Composition></Resources>
    <Layer composition="@card" width="130" height="50"/><Layer composition="@card" x="150" width="130" height="50"/></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions opts;
  Converter cv(*doc, opts);
  pagx::HTMLD2CFrameReport report;
  auto page = cv.buildPage(cv.frames(nullptr).front(), report);
  size_t matches = 0;
  std::function<void(const D2CNode&)> visit = [&](auto& n) {
    if (n.plainText() == "Hello 世界") ++matches;
    for (auto& c : n.children) visit(c);
  };
  visit(page);
  EXPECT_EQ(matches, 2u);
}
CLI_TEST(PAGXHTMLD2CTest, DesignIdentitySurvivesFoldingAndSharedDefinitions) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="320" height="100"><Resources>
    <Composition id="shared" width="80" height="20"><Layer id="label" name="Label">
      <Text text="Brand"/><Fill id="ink" color="#334455"/></Layer></Composition></Resources>
    <Layer id="instanceA" name="First" composition="@shared" width="80" height="20"
      data-component-id="master" data-component-name="Original" data-component-properties=""/>
    <Layer id="instanceB" x="100" width="80" height="20" composition="@shared"/>
    <Layer id="invisible" visible="false" composition="@shared"/></pagx>)");
  ASSERT_TRUE(doc);
  std::string error;
  auto html = pagx::HTMLExporter::ToD2CHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"), pagx::HTMLOutputMode::Fragment, {}, nullptr, &error);
  ASSERT_FALSE(html.empty()) << error;
  auto at = html.find("<template data-pagx-source-map");
  ASSERT_NE(at, std::string::npos);
  auto live = html.substr(0, at);
  auto graph = html.substr(at);
  EXPECT_NE(live.find("data-node-id=\"label\""), std::string::npos);
  EXPECT_NE(live.find("data-comp-name=\"Original\""), std::string::npos);
  EXPECT_NE(live.find("data-component-properties=\"\""), std::string::npos);
  EXPECT_EQ(live.find("data-node-id=\"invisible\""), std::string::npos);
  EXPECT_NE(graph.find("data-node-id=\"invisible\""), std::string::npos);
  EXPECT_NE(graph.find("data-node-id=\"ink\""), std::string::npos);
  auto shared = graph.find("data-node-id=\"shared\"");
  ASSERT_NE(shared, std::string::npos);
  EXPECT_EQ(graph.find("data-node-id=\"shared\"", shared + 1), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, MissingMasterNameDoesNotInheritInstanceName) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="300" height="80">
    <Layer name="Board instance" data-node-type="15" data-component-id="board" width="300" height="80">
      <Layer name="First instance" data-component-id="a" data-layer-name="First original"
        data-component-properties="{&quot;state&quot;:&quot;on&quot;}"><Text text="One"/></Layer>
      <Layer x="100" name="Second instance" data-component-id="b" data-component-name=""
        data-component-properties=""><Text text="Two"/></Layer>
      <Layer x="200" name="Third instance" data-component-id="c" data-component-name="Master">
        <Text text="Three"/></Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  auto html = pagx::HTMLExporter::ToD2CHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
                                           pagx::HTMLOutputMode::FullDocument);
  auto at = html.find("<template data-pagx-source-map");
  ASSERT_NE(at, std::string::npos);
  auto live = html.substr(0, at);
  EXPECT_EQ(live.find("data-comp-name=\"Board instance\""), std::string::npos);
  EXPECT_EQ(live.find("data-comp-name=\"First instance\""), std::string::npos);
  EXPECT_NE(live.find("data-comp-name=\"Master\""), std::string::npos);
  for (const auto& section : {live, html.substr(at)}) {
    EXPECT_NE(section.find("data-component-properties=\"{&quot;state&quot;:&quot;on&quot;}\""),
              std::string::npos);
    EXPECT_NE(section.find("data-component-name=\"\""), std::string::npos);
    EXPECT_NE(section.find("data-component-properties=\"\""), std::string::npos);
    EXPECT_NE(section.find("data-component-name=\"Master\""), std::string::npos);
  }
}

CLI_TEST(PAGXHTMLD2CTest, ClipSelectionRetainsDesignOwnerWithoutChangingTheViewport) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="800" height="600">
    <Layer id="owner" name="Panel" data-node-id="design" data-node-type="4" x="80" y="30"
           width="440" height="360" data-component-id="panel" data-component-properties="">
      <Rectangle size="440,360" position="220,180"/><Fill color="#AC3456"/>
      <Layer id="outerMask" visible="false"><Rectangle size="440,360"/><Fill/></Layer>
      <Layer id="outer" name="__clip" mask="@outerMask" width="440" height="360">
        <Layer id="innerMask" visible="false"><Rectangle size="420,340"/><Fill/></Layer>
        <Layer id="inner" name="__clip" mask="@innerMask" width="420" height="340">
          <Layer id="title" data-node-type="13"><Text text="Heading"/></Layer>
        </Layer>
      </Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  auto dir = ProjectPath::Absolute("test/out/ClipSource");
  auto render = pagx::HTMLExportRequest{};
  render.frameIndex = 1;
  render.sourceMap = true;
  auto handoff = render;
  handoff.graphics = pagx::HTMLGraphicsMode::Handoff;
  for (auto request : {render, handoff, pagx::HTMLExportRequest::D2C()}) {
    pagx::HTMLD2CReport report;
    std::string error;
    auto html = pagx::HTMLExporter::ToHTML(*doc, dir, pagx::HTMLOutputMode::Fragment, request,
                                           &report, &error);
    ASSERT_FALSE(html.empty()) << error;
    ASSERT_EQ(report.frames.size(), 1u);
    EXPECT_EQ(report.frames[0].sourceId, "inner");
    EXPECT_EQ(report.frames[0].width, 420);
    EXPECT_EQ(report.frames[0].height, 340);
    auto start = html.find("<template data-pagx-source-map");
    ASSERT_NE(start, std::string::npos);
    auto graph = html.substr(start, html.find("</template>", start) - start);
    EXPECT_NE(graph.find("data-node-id=\"design\""), std::string::npos);
    EXPECT_NE(graph.find("data-component-properties=\"\""), std::string::npos);
    EXPECT_NE(graph.find("data-node-id=\"outer\""), std::string::npos);
    EXPECT_NE(graph.find("data-node-id=\"inner\""), std::string::npos);
    EXPECT_NE(graph.find("data-node-id=\"title\""), std::string::npos);
    EXPECT_EQ(html.substr(0, start).find("#AC3456"), std::string::npos);
    auto zip = pagx::HTMLExporter::ToData(*doc, request, &report, &error);
    ASSERT_TRUE(zip) << error;
    std::unordered_map<std::string, std::string> entries;
    ASSERT_TRUE(ExtractZipEntries(zip.get(), &entries, &error)) << error;
    EXPECT_NE(entries.at("index.html").find(graph), std::string::npos);
  }
}

CLI_TEST(PAGXHTMLD2CTest, NamedBoardAndSiblingBoardsKeepIndependentSources) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="800" height="600">
    <Layer id="owner" data-node-type="4">
      <Layer id="mask" visible="false"><Rectangle size="400,400"/><Fill/></Layer>
      <Layer id="first" name="__clip" mask="@mask" data-node-type="15" width="400" height="400"/>
      <Layer id="other" name="Second" data-node-type="15" width="400" height="400"/>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  auto request = pagx::HTMLExportRequest::D2C();
  request.frameIndex = 1;
  for (bool hideSibling : {false, true}) {
    doc->findNode<pagx::Layer>("other")->visible = !hideSibling;
    for (auto graphics : {pagx::HTMLGraphicsMode::Handoff, pagx::HTMLGraphicsMode::Render}) {
      request.graphics = graphics;
      auto html =
          pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/ClipSource"),
                                     pagx::HTMLOutputMode::FullDocument, request, nullptr, nullptr);
      ASSERT_NE(html.find("data-node-id=\"first\""), std::string::npos);
      EXPECT_NE(html.find("data-node-id=\"mask\""), std::string::npos);
      EXPECT_EQ(html.find("data-node-id=\"other\""), std::string::npos);
      EXPECT_EQ(html.find("data-node-id=\"owner\""), std::string::npos);
    }
  }
}

CLI_TEST(PAGXHTMLD2CTest, TextPaintersOnlyCapturePrecedingGeometryInScope) {
  auto doc = pagx::PAGXImporter::FromXML(R"xml(<pagx width="420" height="200">
    <Layer id="opaque"><Group><Text text="Editable"/><Fill color="#FFFFFF"/>
      <Fill color="#EC7101"/><Fill color="#000000" alpha="0"/>
      <Stroke width="2" placement="foreground" color="#AA5544"/></Group></Layer>
    <Layer id="mixed" y="50"><TextBox width="300"><Text text="First"/>
      <Fill color="#FF0000"/><Group><Text text="B"/></Group>
      <Fill alpha="0.5" color="#0000FF"/></TextBox></Layer>
    <Layer id="nested" y="100"><Group alpha="0.5"><Text text="Left"/>
      <Fill color="#00FF00"/></Group><Group><Text text="Right"/><Fill color="#CC0000"/></Group>
      <Fill color="#112233" data-css-color="var(--ink)"/></Layer>
    <Layer id="phases" y="150"><Text text="Front"/>
      <Fill color="#123456" placement="foreground"/><Fill color="#556677"/></Layer>
    </pagx>)xml");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 4u);
  const auto& opaque = page.children[0];
  EXPECT_EQ(opaque.textStyle.at("color"), "#EC7101");
  EXPECT_EQ(opaque.textStyle.at("-webkit-text-stroke"), "2px #AA5544");
  EXPECT_FALSE(opaque.textStyle.count("background"));
  const auto& mixed = page.children[1];
  ASSERT_EQ(mixed.runs.size(), 2u);
  EXPECT_FALSE(mixed.textStyle.count("background"));
  ASSERT_TRUE(mixed.runs[0].decoration.count("background"));
  const auto& bg = mixed.runs[0].decoration.at("background");
  EXPECT_LT(bg.find("rgba(0,0,255,0.5)"), bg.find("#FF0000"));
  EXPECT_NE(bg.find("#FF0000"), std::string::npos);
  EXPECT_EQ(mixed.runs[1].color, "rgba(0,0,255,0.5)");
  EXPECT_FALSE(mixed.runs[1].decoration.count("background"));
  const auto& nested = page.children[2].runs;
  ASSERT_EQ(nested.size(), 2u);
  for (size_t i = 0; i < 2; i++) {
    ASSERT_TRUE(nested[i].decoration.count("background"));
    const auto& paint = nested[i].decoration.at("background");
    EXPECT_NE(paint.find("var(--ink, #112233)"), std::string::npos);
    EXPECT_NE(paint.find(i ? "#CC0000" : "rgba(0,255,0,0.5)"), std::string::npos);
    EXPECT_EQ(paint.find(i ? "rgba(0,255,0,0.5)" : "#CC0000"), std::string::npos);
  }
  EXPECT_EQ(page.children[3].textStyle.at("color"), "#123456");
}

CLI_TEST(PAGXHTMLD2CTest, TextGradientLayersKeepOneEditableCopy) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="300" height="60">
    <Layer width="200" height="40"><Text text="SingleCopy"/><Fill color="#AB1234"/>
      <Fill alpha="0.5"><LinearGradient startPoint="0,0" endPoint="1,0">
        <ColorStop offset="0" color="#0000FF"/><ColorStop offset="1" color="#00FF00"/>
      </LinearGradient></Fill></Layer></pagx>)");
  ASSERT_TRUE(doc);
  auto html = pagx::HTMLExporter::ToD2CHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
                                           pagx::HTMLOutputMode::FullDocument);
  auto live = html.substr(0, html.find("<template"));
  EXPECT_NE(live.find("background-clip:text"), std::string::npos);
  EXPECT_NE(live.find("rgba(0,0,255,0.5)"), std::string::npos);
  EXPECT_NE(live.find("#AB1234"), std::string::npos);
  auto start = live.find(">SingleCopy<");
  ASSERT_NE(start, std::string::npos);
  EXPECT_EQ(live.find(">SingleCopy<", start + 1), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, MissingWebFallbackUsesEachPaintAndPreservesDeclarations) {
  auto doc = pagx::PAGXImporter::FromXML(R"xml(<pagx width="400" height="100">
    <Layer><Rectangle size="20,20" position="10,10"/>
      <Fill color="#FFFFFF" data-css-color="var(--surface)"/></Layer>
    <Layer x="40"><Text text="Nested"/><Fill><SolidColor color="#123456"
      data-css-color="color :  var(--theme, var(--surface));"/></Fill></Layer>
    <Layer x="140"><Text text="Tint"/><Fill alpha="0.5" color="#445566"
      data-css-color="var(--surface)"/></Layer>
    <Layer x="220"><Path data="M0 0L20 0L10 20Z"/>
      <Fill color="#456789" data-css-color="fill: var(--icon)"/>
      <Stroke width="2" color="#112233" data-css-color="stroke: var(--outline)"/></Layer>
    <Layer x="280"><Path data="M0 0L20 0L10 20Z"/>
      <Fill><LinearGradient startPoint="0,0" endPoint="1,1">
        <ColorStop offset="0" color="#778899" data-css-color="stop-color: var(--start)"/>
        <ColorStop offset="1" color="#000000" data-css-color="var(--end, #ABCDEF)"/>
      </LinearGradient></Fill>
      <Stroke width="1" color="#152637"/></Layer>
  </pagx>)xml");
  ASSERT_TRUE(doc);
  auto html = pagx::HTMLExporter::ToD2CHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
                                            pagx::HTMLOutputMode::FullDocument);
  auto live = html.substr(0, html.find("<template"));
  EXPECT_NE(live.find("var(--surface, #FFFFFF)"), std::string::npos);
  EXPECT_NE(live.find("color :  var(--theme, var(--surface, #123456))"), std::string::npos);
  EXPECT_NE(live.find("color-mix(in srgb, var(--surface, #445566) 50%, transparent)"),
            std::string::npos);
  EXPECT_NE(live.find("fill: var(--icon, #456789)"), std::string::npos);
  EXPECT_NE(live.find("stroke: var(--outline, #112233)"), std::string::npos);
  EXPECT_NE(live.find("stop-color: var(--start, #778899)"), std::string::npos);
  EXPECT_NE(live.find("var(--end, #ABCDEF)"), std::string::npos);
  EXPECT_EQ(live.find("--surface:"), std::string::npos);
  EXPECT_NE(pagx::PAGXExporter::ToXML(*doc).find("var(--theme, var(--surface))"),
            std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, StackedRegionPlacesDisjointColumnsInPaintOrder) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="320" height="100">
    <Layer data-node-type="15" width="320" height="100">
      <Layer width="320" height="64">
        <Rectangle position="160,32" size="320,64"/><Fill color="#FFFFFF"/>
      </Layer>
      <Layer id="button" x="280" width="40" height="64">
        <Rectangle position="20,32" size="40,64"/><Fill color="#DDEEFF"/>
      </Layer>
      <Layer id="rule" y="63" width="320" height="1">
        <Rectangle position="160,0.5" size="320,1"/><Fill color="#667788"/>
      </Layer>
      <Layer id="last" x="190" y="20" width="56" height="24"><Text text="Last"/></Layer>
      <Layer id="label" x="98" y="20" width="42" height="24"><Text text="App"/></Layer>
      <Layer id="line" x="164.578" y="21.2" width="1.2" height="21.6">
        <Rectangle position="0.6,10.8" size="1.2,21.6"/><Fill color="#999999"/>
      </Layer>
      <Layer id="icon" x="66" y="20" width="24" height="24">
        <Rectangle position="12,12" size="24,24"/><Fill color="#558899"/>
      </Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  options.fit = pagx::HTMLD2CFit::None;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 1u);
  ASSERT_EQ(page.children.front().children.size(), 1u);
  auto& stack = page.children.front().children.front();
  ASSERT_TRUE(stack.stacked);
  ASSERT_EQ(stack.children.size(), 3u);
  EXPECT_EQ(stack.children[0].sourceId, "button");
  EXPECT_EQ(stack.children[1].sourceId, "rule");
  auto& row = stack.children.back();
  ASSERT_TRUE(!row.flow && row.passThrough && row.layout && row.layout->row);
  EXPECT_EQ(row.box, pagx::Rect::MakeXYWH(66, 20, 180, 24));
  ASSERT_EQ(row.children.size(), 4u);
  ASSERT_EQ(row.layout->gridColumns.size(), 4u);
  const char* ids[] = {"last", "label", "line", "icon"};
  const size_t columns[] = {4, 2, 3, 1};
  const float offsets[] = {190, 98, 164.58f, 66};
  for (size_t i = 0; i < 4; ++i) {
    auto& item = row.children[i];
    EXPECT_TRUE(item.flow && !item.passThrough);
    EXPECT_EQ(item.sourceId, ids[i]);
    EXPECT_EQ(item.gridColumn, columns[i]);
    float left = row.box.x + item.marginLeft;
    for (size_t j = 0; j + 1 < columns[i]; ++j) left += row.layout->gridColumns[j];
    EXPECT_NEAR(left, offsets[i], 0.001f);
  }
  EXPECT_NEAR(row.children[2].marginTop, 1.2f, 0.001f);
  auto html = pagx::HTMLExporter::ToD2CHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
                                            pagx::HTMLOutputMode::FullDocument, options);
  EXPECT_NE(html.find("grid-template-columns:minmax(24px,max-content) minmax(50px,max-content) "
                      "minmax(25.78px,max-content) minmax(80.22px,max-content)"), std::string::npos);
  EXPECT_NE(html.find("grid-column:4;grid-row:1"), std::string::npos);
  EXPECT_NE(html.find("right:74px"), std::string::npos);
  EXPECT_NE(html.find("pointer-events:auto"), std::string::npos);
  EXPECT_NE(html.find("pointer-events:none"), std::string::npos);
  EXPECT_LT(html.find(">Last<"), html.find(">App<"));
}

CLI_TEST(PAGXHTMLD2CTest, LocalColumnsRejectOverlapsAndSeparateScopes) {
  D2CNode panel;
  panel.box = {0, 0, 200, 64};
  for (auto rect : {pagx::Rect{170, 0, 30, 64}, pagx::Rect{0, 63, 200, 1},
                    pagx::Rect{90, 20, 40, 24}, pagx::Rect{30, 20, 40, 24}}) {
    auto& item = panel.children.emplace_back();
    item.kind = panel.children.size() <= 2 ? Kind::Shape : Kind::Text;
    item.box = rect;
  }
  pagx::HTMLD2CFrameReport report;
  auto unchanged = [&](D2CNode copy) {
    auto count = copy.children.size();
    Flowify(copy, false, report);
    ASSERT_EQ(copy.children.size(), count);
    EXPECT_FALSE(copy.children[2].layout || copy.children[3].layout);
  };
  auto overlap = panel;
  overlap.children.back().box.x = 50.01f;
  unchanged(overlap);
  auto covered = panel;
  auto& overlay = covered.children.emplace_back();
  overlay.kind = Kind::Box;
  overlay.box = {28, 18, 110, 28};
  unchanged(covered);
  for (auto x : {69.f, 89.f}) {
    auto middle = panel;
    auto& line = middle.children.emplace_back();
    line.kind = Kind::Shape;
    line.box = {x, 22, 2, 20};
    unchanged(middle);
  }
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="64">
    <Layer id="leaf" data-stack-positioning="absolute"/><Layer id="other"/></pagx>)");
  ASSERT_TRUE(doc);
  auto* leaf = doc->findNode<pagx::Layer>("leaf");
  auto* other = doc->findNode<pagx::Layer>("other");
  ASSERT_TRUE(leaf && other);
  panel.children.back().source = leaf;
  unchanged(panel);
  leaf->customData.clear();
  leaf->mask = other;
  unchanged(panel);
  leaf->mask = nullptr;
  panel.children.back().instances.push_back(other);
  unchanged(panel);
  panel.children.back().instances.clear();
  panel.children.back().sourceParent = other;
  unchanged(panel);
}
CLI_TEST(PAGXHTMLD2CTest, DividerInkKeepsTheFlowSlotAndStrokeOffset) {
  auto doc = pagx::PAGXImporter::FromXML(R"xml(<pagx width="528" height="120">
    <Resources>
      <PathData id="rule" data="M0 -0.5L528 -0.5"/>
      <Composition id="line" width="0" height="0"><Layer>
        <Path data="@rule"/><Stroke color="#EBEBEB" data-css-color="var(--rule, #EBEBEB)"/>
      </Layer></Composition>
    </Resources>
    <Layer data-node-type="15" width="528" height="120" layout="vertical" gap="8">
      <Layer width="42" height="20"><Text text="Before"/></Layer>
      <Layer composition="@line" width="528" height="0" data-cocraft-width-size-type="fill"/>
      <Layer composition="@line" width="528" height="0" data-stack-child-align-self="stretch"/>
      <Layer width="42" height="20"><Text text="After"/></Layer>
      <Layer width="0" height="23"><Path data="M0 23V0" position="0.5,0"/>
        <Stroke width="0.5" color="#113355"/></Layer>
      <Layer width="50" height="0.5"><Path data="M3 0.25H41"/>
        <Stroke width="0.5" color="#113355"/></Layer>
    </Layer></pagx>)xml");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  options.fit = pagx::HTMLD2CFit::None;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 6u);
  ASSERT_TRUE(page.layout);
  EXPECT_EQ(page.layout->gap, 8);
  for (auto i : {1, 2}) {
    const auto& rule = page.children[i];
    EXPECT_TRUE(rule.flow);
    EXPECT_EQ(rule.box.height, 0);
    ASSERT_TRUE(rule.inkBounds);
    EXPECT_EQ(*rule.inkBounds, (pagx::Rect{0, -1, 528, 1}));
    EXPECT_EQ(rule.inkSpan, InkSpan::Width);
    EXPECT_EQ(rule.paint.at("background"), "var(--rule, #EBEBEB)");
  }
  const auto& vertical = page.children[4];
  EXPECT_EQ(vertical.box.width, 0);
  ASSERT_TRUE(vertical.inkBounds);
  EXPECT_EQ(*vertical.inkBounds, (pagx::Rect{0.25f, 0, 0.5f, 23}));
  EXPECT_EQ(vertical.inkSpan, InkSpan::Height);
  EXPECT_EQ(vertical.paint.at("clip-path"), "inset(0)");
  EXPECT_TRUE(vertical.paint.count("border-image"));
  const auto& inset = page.children[5];
  EXPECT_EQ(inset.box.height, 0.5f);
  ASSERT_TRUE(inset.inkBounds);
  EXPECT_EQ(*inset.inkBounds, (pagx::Rect{3, 0, 38, 0.5f}));
  EXPECT_EQ(inset.inkSpan, InkSpan::None);
  EXPECT_EQ(inset.paint.at("clip-path"), "inset(0)");
  EXPECT_TRUE(inset.paint.count("border-image"));
  auto html = pagx::HTMLExporter::ToD2CHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
                                           pagx::HTMLOutputMode::FullDocument, options);
  auto css = html.substr(0, html.find("</style>"));
  EXPECT_NE(css.find("align-self:stretch;height:0;position:relative"), std::string::npos);
  EXPECT_NE(css.find("::before{background:var(--rule, #EBEBEB)"), std::string::npos);
  EXPECT_NE(css.find("pointer-events:none;position:absolute;top:-1px;width:100%"),
            std::string::npos);
  EXPECT_NE(css.find("height:100%;left:0.25px"), std::string::npos);
  EXPECT_NE(css.find("width:0.5px"), std::string::npos);
  EXPECT_NE(css.find("height:0.5px;left:3px"), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, ThinShapesDoNotBecomeSimpleDividers) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="100">
    <Layer data-node-type="15" width="100" height="100" layout="vertical">
      <Layer width="60" height="1"><Rectangle size="60,1"/><Fill color="#123456"/></Layer>
      <Layer width="60" height="1"><Path data="M0 0L60 1"/><Stroke color="#123456"/></Layer>
      <Layer width="60" height="1"><Path data="M0 0.5H60"/>
        <Stroke color="#123456" dashes="4,4"/></Layer>
      <Layer width="60" height="1"><Path data="M0 0.5H60"/>
        <Stroke color="#123456" cap="round"/></Layer>
      <Layer width="60" height="1"><Path data="M0 0.5H60"/>
        <Stroke color="#123456"/><Stroke color="#ABCDEF" width="0.5"/></Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  options.svgIcons = true;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 5u);
  EXPECT_EQ(page.children.front().paint.at("background"), "#123456");
  for (const auto& item : page.children) {
    EXPECT_FALSE(item.inkBounds);
    EXPECT_EQ(item.box.height, 1);
  }
  for (size_t i = 1; i < page.children.size(); ++i) EXPECT_TRUE(page.children[i].svg);
}

CLI_TEST(PAGXHTMLD2CTest, SmoothedStrokeUsesTheHuggingHostOutline) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="240" height="120">
    <Layer data-node-type="15" width="240" height="120" layout="vertical" alignment="start">
      <Layer id="cta" height="32" data-cocraft-width-size-type="hug">
        <Path data-size="82,32" data-corner-smoothing="1" data-corner-radius="8"
          data="M0 16C0 8.49 -0.0234 4.71 2.34 2.34C4.71 -0.0234 8.49 0 16 0H66
          C73.51 0 77.29 -0.0234 79.66 2.34C82.0234 4.71 82 8.49 82 16
          C82 23.51 82.0234 27.29 79.66 29.66C77.29 32.0234 73.51 32 66 32H16
          C8.49 32 4.71 32.0234 2.34 29.66C-0.0234 27.29 0 23.51 0 16Z"/>
        <Stroke color="#DEDEDE" align="inside"/>
        <Layer name="__layout" layout="horizontal" padding="0,20" alignment="center"
               arrangement="center" left="0" right="0" top="0" bottom="0">
          <Layer width="42" height="22"><Text text="Action"/></Layer>
        </Layer>
      </Layer>
      <Layer width="82" height="32">
        <Path data-size="82,32" data-corner-radius="8" data-corner-smoothing="1"
              data="M0 16L41 0L82 16L41 32Z"/>
        <Stroke color="#DEDEDE" align="inside"/><Layer><Text text="Diamond"/></Layer>
      </Layer>
      <Layer width="96" height="32">
        <Path data-size="82,32" data-corner-radius="8"
              data="M0 8Q0 0 8 0H74Q82 0 82 8V24Q82 32 74 32H8Q0 32 0 24Z"/>
        <Stroke color="#DEDEDE" align="inside"/><Layer><Text text="Inset"/></Layer>
      </Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 3u);
  const auto& button = page.children.front();
  ASSERT_TRUE(button.layout);
  EXPECT_EQ(button.layout->padding.left, 20);
  EXPECT_EQ(button.widthType, Sizing::Hug);
  EXPECT_FALSE(button.clip);
  ASSERT_TRUE(button.paint.count("border-radius"));
  EXPECT_EQ(button.paint.at("border-radius"), "8px");
  EXPECT_EQ(button.paint.at("box-shadow"), "inset 0 0 0 1px #DEDEDE");
  EXPECT_FALSE(button.paint.count("background"));
  EXPECT_FALSE(page.children[1].paint.count("border-radius"));
  EXPECT_FALSE(page.children[2].paint.count("border-radius"));
  EXPECT_NE(std::find(report.diagnostics.begin(), report.diagnostics.end(),
                      "smoothed corners approximated by border-radius: cta"),
            report.diagnostics.end());
}

CLI_TEST(PAGXHTMLD2CTest, DashedLineUsesAVectorInsideItsZeroHeightSlot) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="100">
    <Layer data-node-type="15" width="100" height="100" layout="vertical" gap="8">
      <Layer width="60" height="0"><Path data="M0 -0.5H60"/>
        <Stroke color="#123456" dashes="4,4"/></Layer>
      <Layer width="60" height="0.5"><Path data="M0 0.25H60"/>
        <Stroke color="#123456" width="0.5" cap="round"/></Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  options.svgIcons = true;
  options.fit = pagx::HTMLD2CFit::None;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 2u);
  const auto& slot = page.children.front();
  EXPECT_TRUE(slot.flow);
  EXPECT_EQ(slot.box.height, 0);
  ASSERT_EQ(slot.children.size(), 1u);
  const auto& drawing = slot.children.front();
  ASSERT_TRUE(drawing.svg);
  EXPECT_FALSE(drawing.flow);
  EXPECT_EQ(drawing.box, (pagx::Rect{0, 0, 60, 1}));
  EXPECT_EQ(drawing.svg->bounds, drawing.box);
  EXPECT_NE(drawing.svg->body.find("stroke-dasharray"), std::string::npos);
  ASSERT_TRUE(page.children.back().svg);
  EXPECT_EQ(page.children.back().box.height, 0.5f);
  auto html = pagx::HTMLExporter::ToD2CHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
                                           pagx::HTMLOutputMode::FullDocument, options);
  EXPECT_NE(html.substr(0, html.find("</style>")).find("height:0.5px"), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, BoundedScalePropagatesOpaquePaintIntoFixedGroups) {
  auto doc = pagx::PAGXImporter::FromXML(R"xml(<pagx width="1000" height="300">
    <Layer id="board" data-node-type="15" width="1000" height="300" layout="horizontal">
      <Layer id="behind" layout="horizontal" x="40" includeInLayout="false" width="100" height="90">
        <Rectangle size="100,90" position="50,45"/><Fill color="#334455"/>
        <Layer id="inside" includeInLayout="false" x="16" y="8"><Rectangle size="16,16" position="8,8"/>
          <Fill color="#FF0000"/></Layer>
        <Layer id="edge" includeInLayout="false" x="8" y="40"><Rectangle size="12,12" position="6,6"/>
          <Fill color="#00FF00"/></Layer>
        <Layer id="outside" includeInLayout="false" x="80" y="30"><Rectangle size="10,10" position="5,5"/>
          <Fill color="#123456"/></Layer>
        <Layer id="bound" includeInLayout="false" x="34" y="12"><Rectangle size="10,10" position="5,5"/>
          <Fill color="#334455" data-css-color="var(--dynamic)"/></Layer>
        <Layer id="button" includeInLayout="false" x="36" y="32" data-action="open"><Rectangle size="10,10"
          position="5,5"/><Fill color="#555555"/></Layer>
      </Layer>
      <Layer id="front" width="64" height="64" x="48" includeInLayout="false">
        <Rectangle id="cover" size="64,64" position="32,32"/>
        <Fill><LinearGradient startPoint="0,0" endPoint="1,1">
          <ColorStop offset="0" color="#778899"/><ColorStop id="stop" offset="1" color="#000000"/>
        </LinearGradient></Fill>
      </Layer>
    </Layer></pagx>)xml");
  ASSERT_TRUE(doc);
  auto request = pagx::HTMLExportRequest::D2C();
  auto check = [&](float scale, bool removed) {
    // Each case edits the authoring fields. HTML export reuses an already resolved layout.
    doc->applyLayout();
    pagx::HTMLD2CReport report;
    auto html = pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/CullInsets"),
        pagx::HTMLOutputMode::Fragment, request, {scale}, &report, nullptr);
    auto split = html.find("<template data-pagx-source-map");
    ASSERT_NE(split, std::string::npos);
    auto live = html.substr(0, split);
    EXPECT_EQ(report.occluded, removed ? 1u : 0u);
    EXPECT_EQ(live.find("data-node-id=\"inside\"") == std::string::npos, removed);
    EXPECT_EQ(html.find("data-pagx-omitted=\"covered\"", split) != std::string::npos, removed);
    for (auto id : {"edge", "outside", "bound", "button", "behind", "front"})
      EXPECT_NE(live.find(std::string("data-node-id=\"") + id + "\""), std::string::npos) << id;
  };
  check(0, false);
  check(0.24f, false);
  check(0.25f, true);
  auto* inside = doc->findNode<pagx::Layer>("inside");
  ASSERT_TRUE(inside);
  inside->includeInLayout = true;
  check(1, false);
  inside->includeInLayout = false;
  auto* cover = doc->findNode<pagx::Rectangle>("cover");
  ASSERT_TRUE(cover);
  cover->size.width = 8;
  check(1, false);
  cover->size.width = 64;
  check(1, true);
  auto* stop = doc->findNode<pagx::ColorStop>("stop");
  ASSERT_TRUE(stop);
  stop->customData["css-color"] = "var(--cover)";
  check(1, false);
  stop->customData.clear();
  stop->color.alpha = 0.5f;
  check(1, false);
  stop->color.alpha = 1;
  auto* front = doc->findNode<pagx::Layer>("front");
  ASSERT_TRUE(front);
  front->styles.push_back(doc->makeNode<pagx::BackgroundBlurStyle>());
  check(1, false);
}

CLI_TEST(PAGXHTMLD2CTest, TextStrokeOverlayDoesNotDuplicateEditableSpans) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="240" height="60">
    <Layer><Group><Text text="One"/><Fill color="#FF0000"/></Group>
      <Group><Text text="🌟" data-emoji="true"/><Fill color="#FFFFFF"/></Group>
      <Group><Text text="Two"/><Fill color="#0000FF"/></Group>
      <Group data-text-stroke-overlay="true"><Text text="One"/><Text text="Two"/>
        <Stroke width="1" color="#345678"/></Group></Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 1u);
  const auto& label = page.children.front();
  EXPECT_EQ(label.plainText(), "One🌟Two");
  ASSERT_EQ(label.runs.size(), 3u);
  EXPECT_EQ(label.runs[0].decoration.at("-webkit-text-stroke"), "1px #345678");
  EXPECT_FALSE(label.runs[1].decoration.count("-webkit-text-stroke"));
  EXPECT_EQ(label.runs[2].decoration.at("-webkit-text-stroke"), "1px #345678");
}

CLI_TEST(PAGXHTMLD2CTest, BoundPaintSurvivesRoundTripAndStyleOptimization) {
  auto doc = pagx::PAGXImporter::FromXML(R"xml(<pagx width="220" height="80">
    <Layer><Text text="Brand"/><Fill><SolidColor color="#334455" data-css-color="color :  var(--c1, var(--brand-2px, #ABCDEF))"/></Fill></Layer>
    <Layer x="40"><Text text="Muted"/><Fill alpha="0.5" data-css-color="var(--u, #ABCDEF)"/></Layer>
    <Layer x="80"><Rectangle size="20,20" position="10,10"/><Fill color="#334455" data-css-color="background-color: var(--bg, #ABCDEF)"/></Layer>
    <Layer x="120"><Text text="Literal"/><Fill color="#334455" data-css-color="color: var(--bad); display: none"/></Layer>
    <Layer x="160"><Text text="Token"/><Fill color="#334455" data-css-color="color: var(--xxx, #ff)"/></Layer>
    </pagx>)xml");
  ASSERT_TRUE(doc);
  doc = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*doc));
  ASSERT_TRUE(doc);
  pagx::HTMLD2COptions opts;
  opts.fit = pagx::HTMLD2CFit::Vw;
  auto html = pagx::HTMLExporter::ToD2CHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
                                          pagx::HTMLOutputMode::FullDocument, opts);
  auto css = html.substr(0, html.find("</style>"));
  EXPECT_NE(css.find("color :  var(--c1, var(--brand-2px, #ABCDEF))"), std::string::npos);
  EXPECT_NE(css.find("color-mix(in srgb, var(--u, #ABCDEF) 50%, transparent)"), std::string::npos);
  EXPECT_NE(css.find("background-color: var(--bg, #ABCDEF)"), std::string::npos);
  // A custom property fallback is a token sequence. Keep the original spelling even when
  // the fallback alone would not resolve to a CSS color.
  EXPECT_NE(css.find("color: var(--xxx, #ff)"), std::string::npos);
  EXPECT_EQ(css.find("--u:"), std::string::npos);
  EXPECT_EQ(css.find("--bad"), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, ColorFallbackFollowsGraphicsIntentAcrossWriters) {
  auto doc = pagx::PAGXImporter::FromXML(R"xml(<pagx width="400" height="100">
    <Layer id="brand"><Text text="Brand"/><Fill color="#374A40"
      data-css-color="color :  var(--brand, var(--light, #123456))"/></Layer>
    <Layer x="100"><Text text="Literal"/><Fill color="#374A40"
      data-css-color="color: var(--xxx, #ff)"/></Layer>
    <Layer x="200"><Text text="Muted"/><Fill alpha="0.5" color="#334455"
      data-css-color="var(--tint, #ABCDEF)"/></Layer>
    <Layer x="300"><Text text="Invalid"/><Fill id="invalid" color="#112233"
      data-css-color="color: var(--bad); display: none"/></Layer>
    <Layer y="50"><Text text="Unresolved"/><Fill id="lost" color="#556677"
      data-css-color-unresolved="variable"/></Layer>
  </pagx>)xml");
  ASSERT_TRUE(doc);
  for (bool handoff : {false, true}) {
    for (bool extract : {false, true}) {
      pagx::HTMLExportRequest request;
      if (handoff) request.graphics = pagx::HTMLGraphicsMode::Handoff;
      request.text = pagx::HTMLTextMode::Editable;
      request.colorBindings = true;
      request.rendering.extractStyleSheet = extract;
      pagx::HTMLD2CReport report;
      std::string error;
      auto html = pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
          pagx::HTMLOutputMode::FullDocument, request, &report, &error);
      ASSERT_FALSE(html.empty()) << error;
      // Source records also contain the original strings. Check the actual declarations.
      auto live = html.substr(0, html.find("<template"));
      EXPECT_EQ(live.find("--bad"), std::string::npos);
      EXPECT_NE(live.find("#112233"), std::string::npos);
      EXPECT_NE(live.find("#556677"), std::string::npos);
      if (handoff) {
        EXPECT_NE(live.find("color :  var(--brand, var(--light, #123456))"), std::string::npos);
        EXPECT_NE(live.find("color: var(--xxx, #ff)"), std::string::npos);
        EXPECT_NE(live.find("color-mix(in srgb, var(--tint, #ABCDEF) 50%, transparent)"),
                  std::string::npos);
      } else {
        EXPECT_NE(live.find("var(--brand,var(--light,#374A40))"), std::string::npos);
        EXPECT_NE(live.find("var(--xxx,#374A40)"), std::string::npos);
      }
      auto& notes = report.frames.front().diagnostics;
      EXPECT_TRUE(std::any_of(notes.begin(), notes.end(), [](const std::string& s) {
        return s.find("invalid data-css-color") != std::string::npos;
      }));
      EXPECT_EQ(std::count(notes.begin(), notes.end(),
                           "unresolved data-css-color (variable) on document node lost"),
                1);
    }
  }
}

CLI_TEST(PAGXHTMLD2CTest, VisibilityKeepsLayoutAndBackdropDependencies) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="240" height="100"><Layer
    data-node-type="15" width="240" height="100" layout="vertical">
    <Layer width="80" height="20" data-node-type="13"><Text text="First"/></Layer>
    <Layer id="space" width="20" height="32" alpha="0"/>
    <Layer visible="false" includeInLayout="false" width="12" height="10"/>
    <Layer id="last" width="80" height="20" data-node-type="13" alpha="0.00001"><Text text="Last"/></Layer>
  </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions opts;
  opts.fit = pagx::HTMLD2CFit::None;
  Converter cv(*doc, opts);
  pagx::HTMLD2CFrameReport report;
  auto page = cv.buildPage(cv.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 3u);
  EXPECT_TRUE(page.children[1].flow);
  EXPECT_EQ(page.children[1].box.height, 32);
  EXPECT_EQ(page.children[2].plainText(), "Last");

  doc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="80"><Layer>
    <Layer id="bottom"><Rectangle position="10,10" size="10,10"/><Fill color="#FF0000"/></Layer>
    <Layer><Rectangle position="12,12" size="20,20"/><Fill color="#EEEEEE"/><BackgroundBlurStyle blurX="8" blurY="8"/></Layer>
    <Layer><Rectangle position="10,10" size="20,20"/><Fill color="#334455"/></Layer>
    <Layer id="fractional" x="40.25"><Rectangle position="10,10" size="20,20"/><Fill color="#FF0000"/></Layer>
    <Layer x="40.25"><Rectangle position="10,10" size="20,20"/><Fill color="#EEEEEE"/></Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  Converter proof(*doc, opts);
  proof.selectPage(nullptr);
  EXPECT_TRUE(proof.visible(doc->findNode<pagx::Layer>("bottom")));
  EXPECT_TRUE(proof.visible(doc->findNode<pagx::Layer>("fractional")));
}

CLI_TEST(PAGXHTMLD2CTest, FileNamesAndSingleFrameSelection) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="800" height="400">
    <Layer name="Board/A" data-node-type="15" width="750" height="400"/>
    <Layer name="Board:A" data-node-type="15" width="751" height="400"/></pagx>)");
  ASSERT_TRUE(doc);
  const auto dir = ProjectPath::Absolute("test/out/D2CSelection");
  pagx::HTMLD2COptions opts;
  pagx::HTMLD2CReport report;
  std::string error;
  auto fragment = [&]() {
    return pagx::HTMLExporter::ToD2CHTML(*doc, dir, pagx::HTMLOutputMode::Fragment, opts, &report,
                                         &error);
  };
  EXPECT_TRUE(fragment().empty());
  EXPECT_NE(error.find("2='Board:A'"), std::string::npos);
  std::vector<std::string> paths;
  ASSERT_TRUE(pagx::HTMLExporter::ToD2CFiles(*doc, dir + "/p.html", opts, &paths, &report, &error))
      << error;
  ASSERT_EQ(paths.size(), 2u);
  ASSERT_EQ(report.frames.size(), 2u);
  EXPECT_NE(paths[0], paths[1]);
  EXPECT_TRUE(std::filesystem::is_regular_file(paths[1]));
  EXPECT_EQ(report.frames[0].fit, pagx::HTMLD2CFit::Rem);
  EXPECT_EQ(report.frames[1].fit, pagx::HTMLD2CFit::Scale);
  opts.frameIndex = 1;
  opts.scopeId = "widgetA";
  auto html = fragment();
  ASSERT_FALSE(html.empty()) << error;
  EXPECT_NE(html.find("[data-pagx-d2c=\"widgetA\"] .page"), std::string::npos);
  EXPECT_NE(html.find("100cqw"), std::string::npos);
  EXPECT_EQ(html.find("html{"), std::string::npos);
  EXPECT_EQ(fragment(), html);
  opts.frameName = "missing";
  EXPECT_TRUE(fragment().empty());
  EXPECT_FALSE(error.empty());
}
CLI_TEST(PAGXHTMLD2CTest, PreparedSnapshotRastersAndOutsets) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="300" height="150" data-from="ardot">
    <Resources><Image id="pic" source="hash:abcdef12"/></Resources>
    <Layer id="one" name="same" width="32" height="32" data-node-type="15" data-node-id="1:2">
      <Rectangle size="32,32" position="16,16"/><Fill><ImagePattern image="@pic"/></Fill>
      <Fill color="#00000080"/></Layer>
    <Layer id="two" name="same" x="50" width="32" height="32" data-node-type="15" data-node-id="1:3">
      <Rectangle size="32,32" position="16,16"/><Fill><ImagePattern image="@pic"/></Fill>
      <Fill color="#00000080"/></Layer></pagx>)");
  ASSERT_TRUE(doc);
  auto png = MakeTestPNGImage(doc.get())->data;
  ASSERT_TRUE(doc->loadFileData("hash:abcdef12", png));
  std::string error;
  pagx::HTMLD2CReport report;
  auto page = pagx::HTMLD2CPage::Prepare(*doc, {}, &error);
  ASSERT_TRUE(page) << error;
  auto& assets = page->assets();
  ASSERT_EQ(assets.size(), 2u);
  EXPECT_EQ(assets[0].source, doc->layers.front());
  EXPECT_EQ(assets[1].source, doc->layers.back());
  EXPECT_EQ(assets[0].bounds.width, 32);
  EXPECT_FALSE(page->toData({}, &report, &error));
  EXPECT_FALSE(error.empty());
  std::vector<pagx::HTMLD2CPage::Raster> rasters = {{png, {-4, -2, 40, 40}},
                                                    {nullptr, assets[1].bounds}};
  EXPECT_FALSE(page->toData(rasters, &report, &error));
  EXPECT_FALSE(error.empty());
  // Each host readback owns its own allocation, even for repeated graphics.
  rasters[1].png = pagx::Data::MakeWithCopy(png->bytes(), png->size());
  ASSERT_NE(rasters[1].png.get(), png.get());
  auto data = page->toData(rasters, &report, &error);
  ASSERT_TRUE(data) << error;
  ASSERT_TRUE(error.empty());
  ASSERT_EQ(report.frames.size(), 1u);
  EXPECT_EQ(report.frames[0].width, 300);
  EXPECT_EQ(report.frames[0].placeholders, 0u);
  std::unordered_map<std::string, std::string> entries;
  ASSERT_TRUE(ExtractZipEntries(data.get(), &entries, &error));
  EXPECT_EQ(entries.size(), 2u);
  const auto& html = entries.at("index.html");
  EXPECT_NE(html.find("left:-12.5%"), std::string::npos);
  EXPECT_NE(html.find("top:-6.25%"), std::string::npos);
  EXPECT_NE(html.find("width:125%"), std::string::npos);
  EXPECT_NE(html.find("src=\"assets/art"), std::string::npos);
  EXPECT_NE(html.find("data-node-id=\"1:3\""), std::string::npos);
  EXPECT_EQ(html.find("data-ph="), std::string::npos);
  EXPECT_EQ(html.find("data-export="), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, PreparedCurvedForegroundKeepsItsPaintBounds) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="320" height="200" data-from="ardot">
    <Layer id="frame" width="120" height="60" data-node-type="4">
      <Path data="M8 4H98Q108 4 108 14V44H8Z"/><Fill color="#FFFFFF"/>
      <Stroke width="1" placement="foreground"><ConicGradient center="50,20">
        <ColorStop offset="0" color="#000000"/><ColorStop offset="1" color="#FFFFFF"/>
      </ConicGradient></Stroke>
      <Layer id="label" data-node-type="13"><Text text="editable"/></Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  std::string error;
  auto page = pagx::HTMLD2CPage::Prepare(*doc, {}, &error);
  ASSERT_TRUE(page) << error;
  ASSERT_FALSE(page->assets().empty());
  const auto& stroke = page->assets().back();
  EXPECT_EQ(stroke.source, doc->layers.front());
  EXPECT_NE(stroke.source, stroke.layer);
  EXPECT_EQ(stroke.bounds.x, 8);
  EXPECT_EQ(stroke.bounds.y, 4);
  EXPECT_EQ(stroke.bounds.width, 100);
  EXPECT_EQ(stroke.bounds.height, 40);
}

CLI_TEST(PAGXHTMLD2CTest, PreparedSnapshotRetainsEmbeddedPhotos) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="80"><Resources>
    <Image id="photo" source="hash:abcd1234"/></Resources><Layer id="photoLayer" width="80" height="64">
    <Rectangle size="80,64" position="40,32"/><Fill><ImagePattern image="@photo"/></Fill></Layer></pagx>)");
  ASSERT_TRUE(doc);
  std::string error;
  auto missing = pagx::HTMLD2CPage::Prepare(*doc, {}, &error);
  ASSERT_TRUE(missing) << error;
  EXPECT_EQ(missing->assets().size(), 1u);
  EXPECT_FALSE(missing->toData({}, nullptr, &error));
  missing.reset();
  auto png = MakeTestPNGImage(doc.get())->data;
  ASSERT_TRUE(doc->loadFileData("hash:abcd1234", png));
  auto page = pagx::HTMLD2CPage::Prepare(*doc, {}, &error);
  ASSERT_TRUE(page) << error;
  EXPECT_TRUE(page->assets().empty());
  auto data = page->toData({}, nullptr, &error);
  ASSERT_TRUE(data) << error;
  std::unordered_map<std::string, std::string> entries;
  ASSERT_TRUE(ExtractZipEntries(data.get(), &entries, &error));
  EXPECT_EQ(entries.size(), 2u);
  EXPECT_NE(entries.at("index.html").find("<img "), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, MissingHashAndEmbeddedZipResource) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="300" height="150"><Resources>
    <Image id="pic" source="hash:abcdef12"/></Resources><Layer id="2:3" name="photo" width="32" height="32" data-component-id="cover">
    <Rectangle size="32,32" position="16,16"/><Fill><ImagePattern image="@pic"/></Fill></Layer></pagx>)");
  ASSERT_TRUE(doc);
  pagx::HTMLD2CReport report;
  std::string error;
  std::unordered_map<std::string, std::string> entries;
  auto archive = [&]() {
    entries.clear();
    auto data = pagx::HTMLExporter::ToD2CData(*doc, {}, &report, &error);
    return data && ExtractZipEntries(data.get(), &entries, &error);
  };
  ASSERT_TRUE(archive()) << error;
  auto html = entries.at("index.html");
  EXPECT_NE(html.find("data-node-id=\"2:3\""), std::string::npos);
  EXPECT_NE(html.find("data-src=\"hash:abcdef12\""), std::string::npos);
  EXPECT_NE(html.find("data-comp-id=\"cover\""), std::string::npos);
  EXPECT_EQ(entries.size(), 1u);
  auto* input = MakeTestPNGImage(doc.get());
  ASSERT_TRUE(doc->loadFileData("hash:abcdef12", input->data));
  ASSERT_TRUE(archive()) << error;
  ASSERT_EQ(entries.size(), 2u);
  for (auto& kv : entries)
    if (kv.first != "index.html") {
      EXPECT_EQ(kv.first.find("assets/"), 0u);
      EXPECT_NE(entries.at("index.html").find("src=\"" + kv.first + "\""), std::string::npos);
      EXPECT_EQ(kv.second.size(), input->data->size());
    }
  EXPECT_EQ(report.frames.front().placeholders, 0u);
}

CLI_TEST(PAGXHTMLD2CTest, ColorCorrectionReportsOnlyImagesDeliveredAsBytes) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="150" height="50"><Resources>
    <Image id="photo" source="hash:abcdef12" data-color-correction="1:0.5,0,0,0,0,0,0"/>
    <Image id="other" source="hash:abcdef12" data-color-correction="1:1,0,0,0,0,0,0"/>
    </Resources>
    <Layer name="A" data-node-type="15" width="100" height="50">
      <Layer width="40" height="40"><Rectangle size="40,40" position="20,20"/>
        <Fill><ImagePattern image="@photo"/></Fill></Layer>
      <Layer x="50" width="40" height="40"><Rectangle size="40,40" position="20,20"/>
        <Fill><ImagePattern image="@photo"/></Fill></Layer>
    </Layer>
    <Layer name="B" data-node-type="15" x="100" width="50" height="50">
      <Layer width="40" height="40"><Rectangle size="40,40" position="20,20"/>
        <Fill><ImagePattern image="@other"/></Fill></Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  pagx::HTMLD2COptions options;
  options.frameName = "A";
  pagx::HTMLD2CReport report;
  std::string error;
  auto diagnostics = [&]() {
    EXPECT_TRUE(pagx::HTMLExporter::ToD2CData(*doc, options, &report, &error)) << error;
    std::vector<std::string> messages;
    for (const auto& frame : report.frames)
      for (const auto& message : frame.diagnostics)
        if (message.find("data-color-correction") != std::string::npos) messages.push_back(message);
    return messages;
  };
  EXPECT_TRUE(diagnostics().empty());  // No bytes: the host still has to render the placeholders.
  ASSERT_TRUE(doc->loadFileData("hash:abcdef12", MakeTestPNGImage(doc.get())->data));
  auto messages = diagnostics();
  ASSERT_EQ(messages.size(), 1u);
  EXPECT_NE(messages[0].find("data-color-correction on image 'photo'"), std::string::npos);
  EXPECT_NE(messages[0].find("assets/"), std::string::npos);
  auto html =
      pagx::HTMLExporter::ToD2CHTML(*doc, ProjectPath::Absolute("test/out/D2CCorrection"),
                                    pagx::HTMLOutputMode::FullDocument, options, &report, &error);
  ASSERT_NE(html.find("data:image/png;base64,"), std::string::npos) << error;
  ASSERT_EQ(report.frames.size(), 1u);
  bool found = false;
  for (const auto& message : report.frames.front().diagnostics) {
    if (message.find("data-color-correction") == std::string::npos) continue;
    found = true;
    EXPECT_EQ(message.find("data:image"), std::string::npos);
    EXPECT_NE(message.find("Inline image"), std::string::npos);
  }
  EXPECT_TRUE(found);
  auto* image = doc->findNode<pagx::Image>("photo");
  ASSERT_TRUE(image);
  image->customData.erase("color-correction");
  EXPECT_TRUE(diagnostics().empty());
}

CLI_TEST(PAGXHTMLD2CTest, KeepsBakedVariantsOfTheSameSourceSeparate) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="50"><Resources>
    <Image id="a" source="hash:abcdef12"/><Image id="b" source="hash:abcdef12"/>
    </Resources><Layer data-node-type="15" width="100" height="50">
      <Layer width="40" height="40"><Rectangle size="40,40" position="20,20"/>
        <Fill><ImagePattern image="@a"/></Fill></Layer>
      <Layer x="50" width="40" height="40"><Rectangle size="40,40" position="20,20"/>
        <Fill><ImagePattern image="@b"/></Fill></Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  // A host can supply two corrected byte streams while retaining the same original path.
  auto first = MakeTestPNGImage(doc.get())->data;
  auto second = pagx::Base64Decode(
      "iVBORw0KGgoAAAANSUhEUgAAAAQAAAACCAYAAAB/qH1j"
      "AAAAE0lEQVR42mP8z8DwnwEJMDGgAQA/JwICXm3wVAAAAABJRU5ErkJggg==");
  ASSERT_TRUE(second);
  doc->findNode<pagx::Image>("a")->data = first;
  doc->findNode<pagx::Image>("b")->data = second;
  pagx::HTMLD2CReport report;
  std::string error;
  auto zip = pagx::HTMLExporter::ToD2CData(*doc, {}, &report, &error);
  ASSERT_TRUE(zip) << error;
  std::unordered_map<std::string, std::string> entries;
  ASSERT_TRUE(ExtractZipEntries(zip.get(), &entries, &error));
  ASSERT_EQ(entries.size(), 3u);
  const auto& html = entries.at("index.html");
  size_t position = 0;
  for (const auto& bytes : {first, second}) {
    std::string expected(reinterpret_cast<const char*>(bytes->bytes()), bytes->size());
    auto entry = std::find_if(entries.begin(), entries.end(),
                              [&](const auto& item) { return item.second == expected; });
    ASSERT_NE(entry, entries.end());
    position = html.find("src=\"" + entry->first + "\"", position);
    ASSERT_NE(position, std::string::npos);
  }
  ASSERT_EQ(report.frames.size(), 1u);
  for (const auto& message : report.frames.front().diagnostics)
    EXPECT_EQ(message.find("data-color-correction"), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, RenderUsesExactHashVariantAndRestoresSource) {
  namespace fs = std::filesystem;
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="40" height="20"><Resources>
    <Image id="base" source="hash:ab1234"/><Image id="variant" source="hash:ab1234#cc=Blue"/>
    <Image id="missing" source="hash:ab1234#cc=Other"/></Resources>
    <Layer><Rectangle size="12,12"/><Fill><ImagePattern image="@base"/></Fill></Layer>
    <Layer x="12"><Rectangle size="12,12"/><Fill><ImagePattern image="@variant"/></Fill></Layer>
    <Layer x="24"><Rectangle size="12,12"/><Fill><ImagePattern image="@missing"/></Fill></Layer></pagx>)");
  ASSERT_TRUE(doc);
  auto dir = fs::path(ProjectPath::Absolute("test/out/HTMLHashVariants"));
  fs::create_directories(dir);
  auto bytes = MakeTestPNGImage(doc.get())->data;
  for (auto* filename : {"AB1234.png", "Ab1234#cc=Blue.png"}) {
    std::ofstream image(dir / filename, std::ios::binary);
    image.write(reinterpret_cast<const char*>(bytes->bytes()), bytes->size());
  }
  pagx::HTMLExportRequest options;
  options.assetsDirectory = dir.string();
  std::string error;
  auto zip = pagx::HTMLExporter::ToData(*doc, options, nullptr, &error);
  ASSERT_TRUE(zip) << error;
  std::unordered_map<std::string, std::string> entries;
  ASSERT_TRUE(ExtractZipEntries(zip.get(), &entries, &error));
  size_t assets = 0;
  for (const auto& [name, data] : entries) {
    if (name == "index.html") continue;
    EXPECT_EQ(data.size(), bytes->size());
    EXPECT_NE(entries.at("index.html").find(name), std::string::npos);
    ++assets;
  }
  EXPECT_EQ(assets, 2u);
  auto* variant = doc->findNode<pagx::Image>("variant");
  EXPECT_EQ(variant->filePath, "hash:ab1234#cc=Blue");
  EXPECT_FALSE(variant->data);
  EXPECT_TRUE(doc->isLayoutApplied());
}

CLI_TEST(PAGXHTMLD2CTest, RenderSourceMapIdentifiesCompositionOccurrences) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="20"><Resources>
    <Composition id="shared"><Layer id="text"><Text text="a"/><Fill color="#123456"/></Layer></Composition>
    </Resources><Layer id="first" composition="@shared"/><Layer id="second" x="30" composition="@shared"/></pagx>)");
  ASSERT_TRUE(doc);
  pagx::HTMLExportRequest options;
  options.sourceMap = true;
  auto html = pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/HTMLSource"),
      pagx::HTMLOutputMode::Fragment, options, nullptr, nullptr);
  auto start = html.find("<template");
  auto end = html.find("</template>", start);
  ASSERT_NE(start, std::string::npos);
  ASSERT_NE(end, std::string::npos);
  auto source = pagx::XMLDOM::Make(reinterpret_cast<const uint8_t*>(html.data() + start),
                                  end + std::string("</template>").size() - start);
  ASSERT_TRUE(source);
  ASSERT_NE(source->getRootNode()->findAttribute("data-pagx-source-map"), nullptr);
  EXPECT_NE(html.find("data-pagx-instance-path=\"1\""), std::string::npos);
  EXPECT_NE(html.find("data-pagx-instance-path=\"2\""), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, LocalAssetAndFailedPublication) {
  namespace fs = std::filesystem;
  auto doc = pagx::PAGXImporter::FromXML(
      R"(<pagx width="400" height="300"><Resources><Image id="file" source="hash:abcd1234"/>
    </Resources><Layer width="80" height="64"><Rectangle size="80,64"/><Fill><ImagePattern image="@file"/></Fill></Layer></pagx>)");
  ASSERT_TRUE(doc);
  fs::path dir = ProjectPath::Absolute("test/out/D2CAssets");
  fs::create_directories(dir / "original");
  auto bytes = MakeTestPNGImage(doc.get())->data;
  std::ofstream image(dir / "original" / "ABCD1234.png", std::ios::binary);
  image.write(reinterpret_cast<const char*>(bytes->bytes()), bytes->size());
  image.close();
  pagx::HTMLD2COptions opts;
  opts.assetsDirectory = (dir / "original").string();
  std::string error;
  pagx::HTMLD2CReport report;
  auto exportTo = [&](fs::path path) {
    return pagx::HTMLExporter::ToD2CHTML(*doc, path.string(), pagx::HTMLOutputMode::FullDocument,
                                         opts, &report, &error);
  };
  auto html = exportTo(dir / "page #");
  ASSERT_NE(html.find("<img "), std::string::npos) << error;
  EXPECT_NE(html.find("src=\"page%20%23/"), std::string::npos);
  doc->findNode<pagx::Image>("file")->filePath = "ABCD1234.png";
  opts.sourceDirectory = opts.assetsDirectory;
  EXPECT_EQ(exportTo(dir / "page #"), html);
  doc->layers.front()->contents.push_back(doc->layers.front()->contents.back());
  auto composited = exportTo(dir / "composited");
  EXPECT_EQ(composited.find("data-src=\"ABCD1234.png\""), std::string::npos);
  EXPECT_EQ(composited.find("<img "), std::string::npos);
  std::ofstream(dir / "occupied") << "existing";
  EXPECT_TRUE(exportTo(dir / "occupied").empty());
  EXPECT_FALSE(error.empty());
  EXPECT_TRUE(report.frames.empty());
}
CLI_TEST(PAGXHTMLD2CTest, HandoffUsesTheSameLocalImageOnDiskAndInZip) {
  namespace fs = std::filesystem;
  fs::path dir = ProjectPath::Absolute("test/out/LocalHandoff");
  fs::create_directories(dir / "source");
  const std::string xml = R"(<pagx width="100" height="80"><Resources>
    <Image id="photo" source="photo.png"/></Resources><Layer id="photoLayer" width="80" height="64">
    <Rectangle size="80,64"/><Fill><ImagePattern image="@photo"/></Fill></Layer></pagx>)";
  auto memory = pagx::PAGXImporter::FromXML(xml);
  ASSERT_TRUE(memory);
  auto png = MakeTestPNGImage(memory.get())->data;
  const std::string bytes(reinterpret_cast<const char*>(png->bytes()), png->size());
  std::ofstream(dir / "source/photo.png", std::ios::binary).write(bytes.data(), bytes.size());
  auto input = dir / "source/page.pagx";
  std::ofstream(input) << xml;
  auto file = pagx::PAGXImporter::FromFile(fs::relative(input).string());
  ASSERT_TRUE(file);
  for (auto* document : {file.get(), memory.get()}) {
    for (bool preset : {false, true}) {
      auto options = preset ? pagx::HTMLExportRequest::D2C() : pagx::HTMLExportRequest{};
      options.graphics = pagx::HTMLGraphicsMode::Handoff;
      // FromFile already qualified the source path. In-memory inputs need their base directory.
      if (document == memory.get() || preset) options.sourceDirectory = (dir / "source").string();
      pagx::HTMLD2CReport report;
      std::string error;
      auto html = pagx::HTMLExporter::ToHTML(*document, (dir / "assets").string(),
          pagx::HTMLOutputMode::FullDocument, options, &report, &error);
      ASSERT_FALSE(html.empty()) << error;
      ASSERT_EQ(report.frames.front().placeholders, 0u);
      auto at = html.find("assets/");
      ASSERT_NE(at, std::string::npos);
      auto end = html.find_first_of("\")", at);
      ASSERT_NE(end, std::string::npos);
      std::ifstream asset(dir / html.substr(at, end - at), std::ios::binary);
      EXPECT_EQ(std::string(std::istreambuf_iterator<char>(asset), {}), bytes);
      auto zip = pagx::HTMLExporter::ToData(*document, options, &report, &error);
      ASSERT_TRUE(zip) << error;
      std::unordered_map<std::string, std::string> entries;
      ASSERT_TRUE(ExtractZipEntries(zip.get(), &entries, &error));
      ASSERT_EQ(entries.size(), 2u);
      for (const auto& [name, contents] : entries) {
        if (name == "index.html") continue;
        EXPECT_EQ(contents, bytes);
        EXPECT_NE(entries.at("index.html").find(name), std::string::npos);
      }
      EXPECT_FALSE(document->findNode<pagx::Image>("photo")->data);
    }
  }
}

CLI_TEST(PAGXHTMLD2CTest, ArtworkComplexityCannotAbsorbEditableContent) {
  std::string artwork = R"(<Layer id="art" name="Backdrop" width="230" height="100">
    <Layer><Rectangle size="230,100"/><Fill><ImagePattern image="@pic"/></Fill></Layer>)";
  for (int i = 0; i < 24; ++i)
    artwork += R"(<Layer><Ellipse size="8,8"/><Fill color="#FFFFFF"/></Layer>)";
  artwork += R"(</Layer>)";
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="600" height="200"><Resources>
    <Image id="pic" source="hash:abcdef12"/>
    <Composition id="shared" width="250" height="100">
    <Layer id="panel" data-node-type="4" width="250" height="100">)" + artwork +
    R"(<Layer id="label" data-node-type="13" width="70" height="40">
        <Text text="A&#160;B" fontSize="10"/><Fill color="#123456"/>
      </Layer></Layer></Composition></Resources>
    <Layer data-node-type="15" width="600" height="200">
    <Layer id="left" composition="@shared" width="250" height="100"/>
    <Layer id="right" x="300" composition="@shared" width="250" height="100"/></Layer></pagx>)");
  ASSERT_TRUE(doc);
  for (bool preset : {false, true}) {
    auto request = preset ? pagx::HTMLExportRequest::D2C() : pagx::HTMLExportRequest{};
    request.graphics = pagx::HTMLGraphicsMode::Handoff;
    if (!preset) request.text = pagx::HTMLTextMode::Editable;
    for (bool svg : {false, true}) {
      request.svgIcons = svg;
      pagx::HTMLD2CReport report;
      std::string error;
      auto html = pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
          pagx::HTMLOutputMode::Fragment, request, &report, &error);
      ASSERT_FALSE(html.empty()) << error;
      auto live = html.substr(0, html.find("<template"));
      EXPECT_EQ(report.frames.front().placeholders, 2u);
      size_t start = 0;
      for (int i = 0; i < 2; ++i) {
        auto at = live.find("data-export=\"png\"", start);
        ASSERT_NE(at, std::string::npos) << preset << " " << svg;
        auto slot = live.substr(live.rfind('<', at), live.find('>', at) - live.rfind('<', at));
        EXPECT_NE(slot.find("data-node-id=\"art\""), std::string::npos);
        EXPECT_EQ(slot.find("data-src="), std::string::npos);
        auto text = live.find("A\xC2\xA0" "B", at);
        ASSERT_NE(text, std::string::npos) << preset << " " << svg;
        start = text + 1;
      }
    }
  }
}

CLI_TEST(PAGXHTMLD2CTest, HandoffNeverRequestsAPartialOrAmbiguousLayer) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="500" height="150"><Resources>
    <Image id="img" source="hash:abcdef12"/></Resources>
    <Layer id="host" width="100" height="100"><Rectangle size="100,100"/>
      <Fill><ImagePattern image="@img"/></Fill>
      <Layer><Text text="Live"/><Fill color="#123456"/></Layer></Layer>
    <Layer id="a__slot" x="120" width="100" height="100">
      <Layer id="2:7"><Rectangle size="40,40"/><Fill><ImagePattern image="@img"/></Fill></Layer>
    </Layer>
    <Layer id="b__slot" x="250" width="100" height="100">
      <Layer id="3:1"><Rectangle size="40,40"/><Fill><ImagePattern image="@img"/></Fill></Layer>
      <Layer id="3:2"><Rectangle size="40,40"/><Fill><ImagePattern image="@img"/></Fill></Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  for (bool preset : {false, true}) {
    auto request = preset ? pagx::HTMLExportRequest::D2C() : pagx::HTMLExportRequest{};
    request.graphics = pagx::HTMLGraphicsMode::Handoff;
    auto html = pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
        pagx::HTMLOutputMode::FullDocument, request, nullptr, nullptr);
    ASSERT_FALSE(html.empty());
    auto live = html.substr(0, html.find("<template"));
    EXPECT_NE(live.find("Live"), std::string::npos);
    for (size_t pos = 0; (pos = live.find("data-export=", pos)) != std::string::npos; ++pos) {
      auto start = live.rfind('<', pos);
      auto tag = live.substr(start, live.find('>', pos) - start);
      EXPECT_EQ(tag.find("__slot"), std::string::npos);
      EXPECT_EQ(tag.find("data-node-id=\"host\""), std::string::npos);
    }
    for (auto id : {"2:7", "3:1", "3:2"})
      EXPECT_NE(live.find(std::string("data-node-id=\"") + id + "\""), std::string::npos);
  }
}

CLI_TEST(PAGXHTMLD2CTest, ArtworkKeepsIndependentControlsAndThemedPaint) {
  auto doc = pagx::PAGXImporter::FromXML(R"xml(<pagx width="320" height="140">
    <Layer data-node-type="15" width="320" height="140">
      <Layer id="controls" width="100" height="60">
        <Layer id="control" data-role="button"><Ellipse size="40,40"/><Fill color="#123456"/></Layer>
        <Layer x="50"><Ellipse size="40,40"/><Fill color="#123456"/></Layer>
      </Layer>
      <Layer id="theme" x="140" width="100" height="60">
        <Layer id="swatch"><Rectangle size="40,40" position="20,20"/>
          <Fill color="#112233" data-css-color="var(--brand, #112233)"/></Layer>
        <Layer x="50"><Ellipse size="40,40"/><Fill color="#123456"/></Layer>
      </Layer>
    </Layer></pagx>)xml");
  ASSERT_TRUE(doc);
  auto html = pagx::HTMLExporter::ToD2CHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
                                           pagx::HTMLOutputMode::Fragment);
  auto live = html.substr(0, html.find("<template"));
  EXPECT_NE(live.find("data-node-id=\"control\""), std::string::npos);
  EXPECT_NE(live.find("data-node-id=\"swatch\""), std::string::npos);
  EXPECT_NE(live.find("var(--brand, #112233)"), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, HandoffKeepsSlotsForMissingInvalidAndCompositedImages) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="40"><Resources>
    <Image id="good"/><Image id="bad"/><Image id="missing" source="hash:abcdef"/></Resources>
    <Layer id="plain"><Rectangle size="20,20"/><Fill><ImagePattern image="@good"/></Fill></Layer>
    <Layer id="effect" x="20"><Rectangle size="20,20"/><Fill><ImagePattern image="@good"/></Fill>
      <BlurFilter blurX="2" blurY="2"/></Layer>
    <Layer id="invalid" x="40"><Rectangle size="20,20"/><Fill><ImagePattern image="@bad"/></Fill></Layer>
    <Layer id="absent" x="60"><Rectangle size="20,20"/><Fill><ImagePattern image="@missing"/></Fill></Layer></pagx>)");
  ASSERT_TRUE(doc);
  auto png = MakeTestPNGImage(doc.get())->data;
  auto* good = doc->findNode<pagx::Image>("good");
  good->filePath = "data:image/png;base64," + pagx::Base64Encode(png->bytes(), png->size());
  doc->findNode<pagx::Image>("bad")->data = pagx::Data::MakeWithCopy("bad", 3);
  for (bool preset : {false, true}) {
    auto options = preset ? pagx::HTMLExportRequest::D2C() : pagx::HTMLExportRequest{};
    options.graphics = pagx::HTMLGraphicsMode::Handoff;
    pagx::HTMLD2CReport report;
    std::string error;
    auto zip = pagx::HTMLExporter::ToData(*doc, options, &report, &error);
    ASSERT_TRUE(zip) << error;
    ASSERT_EQ(report.frames.front().placeholders, 3u);
    std::unordered_map<std::string, std::string> entries;
    ASSERT_TRUE(ExtractZipEntries(zip.get(), &entries, &error));
    ASSERT_EQ(entries.size(), 2u);
    for (const auto& [name, contents] : entries)
      if (name != "index.html")
        EXPECT_EQ(contents, std::string(reinterpret_cast<const char*>(png->bytes()), png->size()));
    EXPECT_FALSE(good->data);
  }
}

CLI_TEST(PAGXHTMLD2CTest, ExportCommandDispatchAndValidation) {
  namespace fs = std::filesystem;
  fs::path dir = ProjectPath::Absolute("test/out/D2CCli");
  fs::create_directories(dir);
  auto src = (dir / "design.pagx").string();
  auto dst = (dir / "page.html").string();
  std::ofstream(src)
      << R"(<pagx width="375" height="160"><Layer><Text text="Design"/></Layer></pagx>)";
  auto run = [&](std::vector<std::string> flags) {
    std::vector<std::string> args = {"export", "--input", src, "--output", dst};
    args.insert(args.end(), flags.begin(), flags.end());
    return CallRun(pagx::cli::RunExport, std::move(args));
  };
  ASSERT_EQ(run({"--html-profile", "d2c", "--html-fit", "vw", "--html-names", "--html-report"}), 0);
  EXPECT_NE(ReadTextFile(dst).find("var(--u)"), std::string::npos);
  EXPECT_EQ(run({"--html-fit", "rem"}), 0);
  EXPECT_NE(run({"--format", "svg", "--html-profile", "d2c"}), 0);
  EXPECT_NE(run({"--html-profile", "d2c", "--html-frame-index", "0"}), 0);
  EXPECT_NE(run({"--html-profile", "d2c", "--html-fit", "missing"}), 0);
  EXPECT_NE(run({"--html-profile", "d2c", "--html-frame", "unmatched"}), 0);
}
CLI_TEST(PAGXHTMLD2CTest, ComposeOptionsInEitherOrderAndKeepNativeGraphics) {
  namespace fs = std::filesystem;
  fs::path dir = ProjectPath::Absolute("test/out/HTMLCompose");
  fs::create_directories(dir);
  auto src = (dir / "design.pagx").string(), dst = (dir / "page.html").string();
  std::ofstream(src) << R"(<pagx width="220" height="60">
    <Layer name="Board" data-node-type="15" width="220" height="60">
      <Layer id="a" width="60" height="20"><Text text="Text"/><Fill color="#002244"/></Layer>
      <Layer id="icon" width="20" height="20" matrix="1,0,0,1,80,0">
        <Path data="M1 0L12 8L0 12Z"/><Fill color="#abcdef"/></Layer>
    </Layer></pagx>)";
  auto run = [&](const std::vector<std::string>& flags) {
    std::vector<std::string> args = {"export", "--input", src, "--output", dst};
    args.insert(args.end(), flags.begin(), flags.end());
    return CallRun(pagx::cli::RunExport, std::move(args));
  };
  ASSERT_EQ(run({"--html-profile", "d2c", "--html-graphics", "render", "--html-text", "editable",
                 "--html-fit", "none"}),
            0);
  auto html = ReadTextFile(dst);
  EXPECT_NE(html.find("data-pagx-source-map"), std::string::npos);
  EXPECT_NE(html.find("data-pagx-editable="), std::string::npos);
  EXPECT_NE(html.find("data-pagx-layout=\"row\""), std::string::npos);
  EXPECT_NE(html.find("<path"), std::string::npos);
  EXPECT_EQ(html.find("data-ph="), std::string::npos);
  ASSERT_EQ(run({"--html-text", "editable", "--html-graphics", "render", "--html-fit", "none",
                 "--html-profile", "d2c"}),
            0);
  EXPECT_EQ(ReadTextFile(dst), html);
  ASSERT_EQ(run({"--html-layout", "source", "--html-text", "preserve", "--html-frame-index", "1"}),
            0);
  EXPECT_EQ(ReadTextFile(dst).find("data-pagx-editable="), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, EditableRoundTripReadsCurrentUnicodeOnce) {
  auto html = R"(<html><body style="width:200px;height:100px"><p data-pagx-editable="200"
    data-pagx-font-family="Demo" data-pagx-text="old" style="font-size:16px"><span>新</span><span>文</span>字</p></body></html>)";
  auto doc = pagx::HTMLImporter::ParseString(html);
  ASSERT_TRUE(doc);
  std::vector<std::string> texts;
  for (const auto& node : doc->nodes)
    if (node->nodeType() == pagx::NodeType::Text) {
      auto* t = static_cast<pagx::Text*>(node.get());
      texts.push_back(t->text);
      EXPECT_EQ(t->fontFamily, "Demo");
    }
  EXPECT_EQ(texts, (std::vector<std::string>{"新文字"}));
}

CLI_TEST(PAGXHTMLD2CTest, EditableInputsRestoreVisibleTextAndEmptyLayer) {
  const auto html = R"(<html><body style="width:300px;height:120px">
    <input id="name" data-pagx-editable="100" placeholder="姓名 &amp; 地址"/>
    <input id="email" data-pagx-editable="100" type="EMAIL" value="new@example.org"
      placeholder="Email" data-pagx-text="old" data-pagx-font-family="Demo"/>
    <input id="cleared" data-pagx-editable="100" type="text" value="" placeholder="Hint"/>
    <input id="empty" data-pagx-editable="100" type="text" aria-label="Label"
      data-pagx-text="stale" style="position:absolute;left:12px;top:8px;width:100px;height:20px"/>
    </body></html>)";
  auto imported = pagx::HTMLImporter::ParseString(html);
  ASSERT_TRUE(imported);
  auto doc = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*imported));
  ASSERT_TRUE(doc);
  const std::map<std::string, std::string> expected = {
      {"name", "姓名 & 地址"}, {"email", "new@example.org"}, {"cleared", "Hint"}};
  for (const auto& [id, value] : expected) {
    auto* layer = doc->findNode<pagx::Layer>(id);
    ASSERT_NE(layer, nullptr) << id;
    ASSERT_EQ(layer->contents.size(), 2u);
    ASSERT_EQ(layer->contents.front()->nodeType(), pagx::NodeType::Text);
    const auto* text = static_cast<const pagx::Text*>(layer->contents.front());
    EXPECT_EQ(text->text, value);
    if (id == "email") EXPECT_EQ(text->fontFamily, "Demo");
  }
  auto* empty = doc->findNode<pagx::Layer>("empty");
  ASSERT_NE(empty, nullptr);
  EXPECT_TRUE(empty->contents.empty());
  EXPECT_EQ(empty->width, 100);
  EXPECT_EQ(empty->height, 20);
  EXPECT_EQ(empty->left, 12);
  EXPECT_EQ(empty->top, 8);
}

CLI_TEST(PAGXHTMLD2CTest, FullRenderedPageImportsEditableTextWithFontLinks) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="100">
    <Layer id="copy" width="150" height="30"><Text text="Page content" fontFamily="Page Test Font"/>
      <Fill color="#123456"/></Layer></pagx>)");
  ASSERT_TRUE(doc);
  pagx::HTMLExportRequest request;
  request.text = pagx::HTMLTextMode::Editable;
  request.googleFonts = true;
  request.fontCSS = "https://fonts.example.test/a.css?first=1&second=2";
  auto html =
      pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/HTMLFullPage"),
                                 pagx::HTMLOutputMode::FullDocument, request, nullptr, nullptr);
  ASSERT_NE(html.find("data-pagx-editable="), std::string::npos);
  ASSERT_NE(html.find("a.css?first=1&amp;second=2"), std::string::npos);
  auto restored = pagx::HTMLImporter::ParseString(html);
  ASSERT_TRUE(restored);
  std::vector<std::string> texts;
  for (const auto& node : restored->nodes)
    if (node->nodeType() == pagx::NodeType::Text)
      texts.push_back(static_cast<const pagx::Text*>(node.get())->text);
  EXPECT_EQ(texts, (std::vector<std::string>{"Page content"}));
}

CLI_TEST(PAGXHTMLD2CTest, FullPageRoundTripPreservesSharedStylesAndVisibleText) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="240" height="160">
    <Layer id="one" width="140" height="30" x="20" y="5"><Text text="First" fontSize="24"/>
      <Fill color="#123456"/></Layer>
    <Layer id="two" width="140" height="30" x="20" y="55"><Text text="Second" fontSize="24"/>
      <Fill color="#123456"/></Layer></pagx>)");
  ASSERT_TRUE(doc);
  for (const std::string scope : {"", "widget"}) {
    for (bool sourceMap : {false, true}) {
      pagx::HTMLExportRequest request;
      request.scopeId = scope;
      request.sourceMap = sourceMap;
      request.text = pagx::HTMLTextMode::Editable;
      pagx::HTMLD2CReport report;
      auto html = pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/StyledRoundTrip"),
          pagx::HTMLOutputMode::FullDocument, request, &report, nullptr);
      ASSERT_FALSE(html.empty());
      ASSERT_GT(report.frames.front().cssClasses, 0u);
      EXPECT_EQ(html.find("<style>", html.find("<body>")), std::string::npos);
      auto imported = pagx::HTMLImporter::ParseString(html);
      ASSERT_TRUE(imported) << scope << " sourceMap=" << sourceMap;
      auto restored = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*imported));
      ASSERT_TRUE(restored);
      EXPECT_EQ(std::count_if(restored->nodes.begin(), restored->nodes.end(), [](const auto& node) {
        return node->nodeType() == pagx::NodeType::Text;
      }), 2);
      for (const std::string id : {"one", "two"}) {
        auto* layer = restored->findNode<pagx::Layer>(scope.empty() ? id : scope + "-" + id);
        ASSERT_TRUE(layer);
        EXPECT_EQ(layer->left, 20.f);
        EXPECT_EQ(layer->top, id == "one" ? 5.f : 55.f);
        EXPECT_EQ(layer->width, 140.f);
        EXPECT_EQ(layer->height, 30.f);
        ASSERT_EQ(layer->contents.size(), 2u);
        ASSERT_EQ(layer->contents[0]->nodeType(), pagx::NodeType::Text);
        auto* text = static_cast<const pagx::Text*>(layer->contents[0]);
        EXPECT_EQ(text->text, id == "one" ? "First" : "Second");
        EXPECT_EQ(text->fontSize, 24.f);
        ASSERT_EQ(layer->contents[1]->nodeType(), pagx::NodeType::Fill);
        auto* color = static_cast<const pagx::Fill*>(layer->contents[1])->color;
        ASSERT_TRUE(color);
        ASSERT_EQ(color->nodeType(), pagx::NodeType::SolidColor);
        EXPECT_EQ(static_cast<const pagx::SolidColor*>(color)->color, pagx::ParseColor("#123456"));
      }
    }
  }
}

CLI_TEST(PAGXHTMLD2CTest, EditableTextBoxRoundTripPreservesItsOwnLayout) {
  const auto source = R"(<pagx width="300" height="200"><Layer id="owner" width="250" height="120">
    <TextBox id="inner" width="50%" left="10" top="7" height="100" padding="3,4,5,6"
      lineHeight="22" textAlign="center"><Text text="Original copy" fontSize="16"/>
      <Fill color="#002244"/></TextBox></Layer></pagx>)";
  auto original = pagx::PAGXImporter::FromXML(source);
  ASSERT_TRUE(original);
  for (bool extractStyles : {false, true}) {
    pagx::HTMLExportRequest options;
    options.scopeId = "box";
    options.text = pagx::HTMLTextMode::Editable;
    options.semantics = true;
    options.rendering.extractStyleSheet = extractStyles;
    auto html =
        pagx::HTMLExporter::ToHTML(*original, ProjectPath::Absolute("test/out/EditableBox"),
                                   pagx::HTMLOutputMode::Fragment, options, nullptr, nullptr);
    auto at = html.find(">Original copy<");
    ASSERT_NE(at, std::string::npos);
    html.replace(at + 1, std::string("Original copy").size(), "Edited &amp; longer");
    auto imported = pagx::HTMLImporter::ParseString(
        "<html><body style=\"width:300px;height:200px\">" + html + "</body></html>");
    ASSERT_TRUE(imported);
    auto restored = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*imported));
    ASSERT_TRUE(restored);
    auto* layer = restored->findNode<pagx::Layer>("box-owner");
    ASSERT_NE(layer, nullptr);
    EXPECT_EQ(layer->width, 250);
    EXPECT_TRUE(layer->children.empty());
    ASSERT_EQ(layer->contents.size(), 1u);
    ASSERT_EQ(layer->contents[0]->nodeType(), pagx::NodeType::TextBox);
    auto* box = static_cast<const pagx::TextBox*>(layer->contents[0]);
    EXPECT_EQ(box->id, "box-inner");
    EXPECT_EQ(box->percentWidth, 50);
    EXPECT_EQ(box->height, 100);
    EXPECT_EQ(box->left, 10);
    EXPECT_EQ(box->top, 7);
    const auto& padding = original->findNode<pagx::TextBox>("inner")->padding;
    EXPECT_EQ(box->padding.top, padding.top);
    EXPECT_EQ(box->padding.right, padding.right);
    EXPECT_EQ(box->padding.bottom, padding.bottom);
    EXPECT_EQ(box->padding.left, padding.left);
    EXPECT_EQ(box->textAlign, pagx::TextAlign::Center);
    EXPECT_EQ(box->lineHeight, 22);
    ASSERT_EQ(box->elements.size(), 2u);
    ASSERT_EQ(box->elements[0]->nodeType(), pagx::NodeType::Text);
    EXPECT_EQ(static_cast<const pagx::Text*>(box->elements[0])->text, "Edited & longer");
  }
}

CLI_TEST(PAGXHTMLD2CTest, EmptyTextBoxDescriptorMatchesAllocatedPixelExtent) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="300" height="100">
    <Layer width="55" height="30" layout="horizontal">
      <Layer id="rounded" flex="1"><Group><Text text="Title"/><Fill color="#123456"/></Group>
        <TextBox width="54.42" lineHeight="22"/></Layer></Layer>
    <Layer id="distinct" width="250" height="30"><Group><Text text="Other"/><Fill color="#123456"/>
      </Group><TextBox width="75" lineHeight="22"/></Layer></pagx>)");
  ASSERT_TRUE(doc);
  pagx::HTMLExportRequest request;
  request.scopeId = "fraction";
  request.text = pagx::HTMLTextMode::Editable;
  auto html = pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/HTMLBoxExtent"),
                                         pagx::HTMLOutputMode::Fragment, request, nullptr, nullptr);
  for (const auto& id : {std::string("rounded"), std::string("distinct")}) {
    auto pos = html.find("id=\"fraction-" + id + "\"");
    ASSERT_NE(pos, std::string::npos) << id;
    auto host = html.substr(pos, html.find('>', pos) - pos);
    EXPECT_EQ(host.find("data-pagx-editable=") != std::string::npos, id == "rounded") << id;
  }
}

CLI_TEST(PAGXHTMLD2CTest, ExplicitLayoutKeepsHiddenChildrenAndNegativeGap) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="30">
    <Layer layout="horizontal" gap="-4" width="100" height="30">
      <Layer width="20" height="12"/><Layer id="hidden" visible="false" width="30" height="15"/>
      <Layer id="flow" width="40" height="10"/>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  for (bool semantic : {false, true}) {
    pagx::HTMLExportRequest options;
    options.rendering.extractStyleSheet = false;
    options.semantics = semantic;
    options.scopeId = "board";
    auto html =
        pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/HTMLFlow"),
                                   pagx::HTMLOutputMode::Fragment, options, nullptr, nullptr);
    EXPECT_NE(html.find("visibility:hidden;pointer-events:none;flex-shrink:0;width:30px;height:"
                        "15px;margin-left:-4px"),
              std::string::npos);
    EXPECT_NE(html.find("id=\"board-hidden\""), std::string::npos);
    auto item = html.find("id=\"board-flow\"");
    ASSERT_NE(item, std::string::npos);
    EXPECT_NE(html.substr(item, html.find('>', item) - item).find("margin-left:-4px"),
              std::string::npos);
  }
}

CLI_TEST(PAGXHTMLD2CTest, BackdropUsesOnlyPrecedingPaintInEachInstance) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="40"><Resources>
    <Composition id="component" width="12" height="12">
      <Layer id="blend" width="12" height="12" blendMode="plusDarker">
        <Rectangle position="6,6" size="12,12"/><Fill color="#777777"/></Layer>
    </Composition></Resources><Layer id="board" name="Artboard" width="50" height="20" data-node-type="15">
      <Layer><Rectangle position="6,6" size="12,12"/><Fill color="#ff0000"/></Layer>
      <Layer composition="@component" width="12" height="12"/>
      <Layer><Rectangle position="30,6" size="12,12"/><Fill color="#0000ff"/></Layer>
      <Layer composition="@component" width="12" height="12" matrix="1,0,0,1,24,0"/>
      <Layer><Rectangle position="25,10" size="50,20"/><Fill color="#00ff00"/></Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  auto* blend = doc->findNode<pagx::Layer>("blend");
  ASSERT_TRUE(blend);
  ASSERT_EQ(blend->blendMode, pagx::BlendMode::PlusDarker);
  auto dir = ProjectPath::Absolute("test/out/HTMLInstanceBackdrop");
  pagx::HTMLExportRequest request;
  request.frameIndex = 1;
  request.rendering.rasterScale = 1;
  auto html = pagx::HTMLExporter::ToHTML(*doc, dir, pagx::HTMLOutputMode::Fragment, request,
                                         nullptr, nullptr);
  ASSERT_NE(html.find("pagx_pd_1"), std::string::npos);
  for (size_t i = 0; i < 2; ++i) {
    auto img = tgfx::ImageCodec::MakeFrom(dir + "/pd_" + std::to_string(i) + ".png");
    ASSERT_TRUE(img);
    auto info = tgfx::ImageInfo::Make(img->width(), img->height(), tgfx::ColorType::RGBA_8888,
                                      tgfx::AlphaType::Unpremultiplied);
    std::vector<uint8_t> pixels(info.byteSize());
    ASSERT_TRUE(img->readPixels(info, pixels.data()));
    auto center = (info.height() / 2 * info.width() + info.width() / 2) * 4;
    EXPECT_EQ(pixels[center], i == 0 ? 255 : 0);
    EXPECT_EQ(pixels[center + 1], 0);
    EXPECT_EQ(pixels[center + 2], i == 1 ? 255 : 0);
  }
}

CLI_TEST(PAGXHTMLD2CTest, IndependentScopedRenderedFragments) {
  auto doc = pagx::PAGXImporter::FromXML(R"xml(<pagx width="375" height="100"><Resources>
    <Composition id="card"><Layer id="ink" width="20" height="20">
      <Path data="M0 0L20 0L10 20Z"/><Fill color="#123456" data-css-color="var(--brand,var(--theme,#ff00ff))"/></Layer></Composition>
    </Resources><Layer id="one" data-component-id="card" width="20" height="20" composition="@card"/>
    <Layer id="two" data-component-id="card" width="20" height="20" x="40" composition="@card"/>
    <Layer id="text" width="110" height="20" x="70"><Text text="Hello"/><Fill color="#334455"/></Layer>
    </pagx>)xml");
  ASSERT_TRUE(doc);
  auto dir = ProjectPath::Absolute("test/out/HTMLRenderedFragments");
  std::filesystem::create_directories(dir);
  std::string pair = "<html><body style=\"margin:0;font-size:19px\">";
  for (auto* id : {"first", "second"}) {
    pagx::HTMLExportRequest request;
    request.scopeId = id;
    request.fit = pagx::HTMLD2CFit::Auto;
    request.colorBindings = request.svgIcons = request.templates = request.sourceMap = true;
    request.text = pagx::HTMLTextMode::Editable;
    pagx::HTMLD2CReport report;
    std::string error;
    auto html = pagx::HTMLExporter::ToHTML(*doc, dir + "/assets", pagx::HTMLOutputMode::Fragment,
                                           request, &report, &error);
    ASSERT_FALSE(html.empty()) << error;
    ASSERT_EQ(report.frames.size(), 1u);
    EXPECT_EQ(report.frames.front().templates, 1u);
    EXPECT_EQ(report.frames.front().svgSymbols, 1u);
    EXPECT_NE(html.find("var(--brand,var(--theme,#123456))"), std::string::npos);
    pair += "<div style=\"width:" + std::string(id == std::string("first") ? "240" : "375") +
            "px\">" + html + "</div>";
  }
  std::ofstream(dir + "/pair.html") << pair + "</body></html>";
}

CLI_TEST(PAGXHTMLD2CTest, ImagePaintStackSurvivesEmptyMaskedChild) {
  auto doc = pagx::PAGXImporter::FromXML(R"xml(<pagx width="320" height="200">
    <Resources><Image id="pic" source="hash:abcd1234"/></Resources>
    <Layer data-node-type="15" width="320" height="200">
      <Layer id="card" data-node-type="4" width="158" height="158" x="12" y="16">
        <Path data="M0 6Q0 0 6 0H156Q158 0 158 2V158H0Z"/>
        <Fill color="#F7F7F7" data-css-color="var(--base, #F7F7F7)"/>
        <Fill><ImagePattern image="@pic" scaleMode="none" matrix="0.3,0,0,0.3,0,0"/></Fill>
        <Fill><ImagePattern image="@pic" scaleMode="zoom"/></Fill>
        <Layer id="mask" visible="false">
          <Path data="M0 6Q0 0 6 0H156Q158 0 158 2V158H0Z"/><Fill/>
        </Layer>
        <Layer name="__clip" mask="@mask" maskType="contour" layout="vertical"
               left="0" top="0" right="0" bottom="0" scrollRect="0,0,158,158"/>
      </Layer>
    </Layer></pagx>)xml");
  ASSERT_TRUE(doc);
  auto png = MakeTestPNGImage(doc.get())->data;
  ASSERT_TRUE(doc->loadFileData("hash:abcd1234", png));
  std::string error;
  auto page = pagx::HTMLD2CPage::Prepare(*doc, {}, &error);
  ASSERT_TRUE(page) << error;
  ASSERT_EQ(page->assets().size(), 1u);
  const auto& asset = page->assets().front();
  EXPECT_EQ(asset.source, doc->findNode<pagx::Layer>("card"));
  ASSERT_NE(asset.layer, asset.source);
  EXPECT_TRUE(asset.layer->children.empty());
  EXPECT_EQ(asset.layer->contents.size(), 4u);
  EXPECT_EQ(asset.bounds, pagx::Rect::MakeXYWH(0, 0, 158, 158));
  auto zip = page->toData({{png, asset.bounds}}, nullptr, &error);
  ASSERT_TRUE(zip) << error;
  std::unordered_map<std::string, std::string> files;
  ASSERT_TRUE(ExtractZipEntries(zip.get(), &files, &error));
  const auto& html = files.at("index.html");
  auto img = html.find("<img ");
  ASSERT_NE(img, std::string::npos);
  EXPECT_EQ(html.find("<img ", img + 1), std::string::npos);
  EXPECT_EQ(html.find("data-ph="), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, ImageBackgroundKeepsMaskedTextAndOnlySplitsOwnPaint) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="320" height="200">
    <Resources><Image id="photo" source="hash:abcd1234"/></Resources>
    <Layer data-node-type="15" width="320" height="200" layout="horizontal">
      <Layer id="card" width="140" height="80" alpha="0.5">
        <Rectangle size="140,80" position="70,40" roundness="8"/>
        <Fill><ImagePattern image="@photo" scaleMode="zoom"/></Fill>
        <Layer id="mask" visible="false" width="100" height="60">
          <Rectangle size="100,60" position="50,30"/><Fill alpha="0.5" color="#EEEEEE"/>
        </Layer>
        <Layer name="__clip" width="140" height="80" mask="@mask">
          <Layer width="100" height="20" data-role="button"><Text text="Action"/></Layer>
        </Layer>
      </Layer>
      <Layer id="plain" width="140" height="80" layout="horizontal">
        <Rectangle size="140,80" position="70,40"/><Fill color="#AABBCC"/>
        <Layer width="40" height="40"><Rectangle size="40,40" position="20,20"/>
          <Fill><ImagePattern image="@photo"/></Fill></Layer>
      </Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto root = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(root.children.size(), 2u);
  const auto& card = root.children.front();
  ASSERT_EQ(card.children.size(), 2u);
  EXPECT_TRUE(card.flow);
  EXPECT_EQ(card.opacity, 0.5f);
  const auto& bg = card.children.front();
  EXPECT_TRUE(bg.useImageAsset && bg.partialLayerPaint && bg.backgroundLayer);
  EXPECT_TRUE(bg.passThrough);
  EXPECT_FALSE(bg.flow || bg.canExport());
  EXPECT_EQ(bg.opacity, 1);
  const auto& group = card.children.back();
  EXPECT_TRUE(group.paint.count("mask-image"));
  ASSERT_EQ(group.children.size(), 1u);
  EXPECT_EQ(group.children.front().plainText(), "Action");
  EXPECT_FALSE(group.children.front().passThrough);
  const auto& plain = root.children.back();
  ASSERT_TRUE(plain.paint.count("background"));
  EXPECT_EQ(plain.paint.at("background"), "#AABBCC");
  ASSERT_EQ(plain.children.size(), 1u);
  EXPECT_TRUE(plain.children.front().useImageAsset);
  EXPECT_FALSE(plain.children.front().partialLayerPaint);
}

CLI_TEST(PAGXHTMLD2CTest, FullImageBackgroundAllowsContentLayoutInference) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="320" height="200">
    <Resources><Image id="photo" source="hash:abcd1234"/></Resources>
    <Layer data-node-type="15" width="320" height="200">
      <Layer id="card" width="160" height="80">
        <Rectangle size="160,80" position="80,40"/>
        <Fill><ImagePattern image="@photo"/></Fill>
        <Layer x="8" y="10"><TextBox width="120" height="20" overflow="hidden">
          <Text text="First"/></TextBox></Layer>
        <Layer x="8" y="42"><TextBox width="120" height="20" overflow="hidden">
          <Text text="Second"/></TextBox></Layer>
      </Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto root = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(root.children.size(), 1u);
  const auto& card = root.children.front();
  ASSERT_TRUE(card.layout && !card.layout->row);
  ASSERT_EQ(card.children.size(), 3u);
  EXPECT_TRUE(card.children[0].backgroundLayer && !card.children[0].flow);
  EXPECT_TRUE(card.children[1].flow && card.children[2].flow);
  EXPECT_EQ(card.children[1].marginTop, 10);
  EXPECT_EQ(card.children[2].marginTop, 12);
}

CLI_TEST(PAGXHTMLD2CTest, ImagePhasesRetainThemeAndPatternStroke) {
  auto doc = pagx::PAGXImporter::FromXML(R"xml(<pagx width="100" height="80">
    <Resources><Image id="photo" source="hash:abcd1234"/></Resources>
    <Layer data-node-type="15" width="100" height="80">
      <Layer width="80" height="60">
        <Rectangle size="80,60" position="40,30" roundness="6"/>
        <Fill color="#F7F7F7" data-css-color="var(--surface, #F7F7F7)"/>
        <Fill><ImagePattern image="@photo" scaleMode="zoom"/></Fill>
        <Stroke width="0.5" placement="foreground"><ImagePattern image="@photo"/></Stroke>
        <Layer width="40" height="20"><Text text="Button"/></Layer>
      </Layer>
    </Layer></pagx>)xml");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto root = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(root.children.size(), 1u);
  const auto& card = root.children.front();
  ASSERT_TRUE(card.paint.count("background-color"));
  EXPECT_NE(card.paint.at("background-color").find("var(--surface"), std::string::npos);
  EXPECT_EQ(card.paint.at("border-radius"), "6px");
  ASSERT_EQ(card.children.size(), 3u);
  EXPECT_TRUE(card.children[0].useImageAsset && card.children[0].backgroundLayer);
  EXPECT_EQ(card.children[1].plainText(), "Button");
  const auto& border = card.children[2];
  EXPECT_TRUE(border.image && border.passThrough && border.partialLayerPaint);
  EXPECT_FALSE(border.useImageAsset || border.canExport());
  ASSERT_NE(border.paintLayer, nullptr);
  EXPECT_EQ(border.paintLayer->contents.size(), 2u);
}

CLI_TEST(PAGXHTMLD2CTest, ImplicitSvgBoundsFollowNestedPaintAndLayerPlacement) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="160" height="90">
    <Layer width="160" height="90" data-node-type="15">
      <Layer id="icon" x="30" y="20">
        <Group position="-6,2">
          <Group position="1,-4"><Path data="M0 0H8V6H0Z"/><Fill color="#123456"/></Group>
        </Group>
        <Group position="10,4"><Path data="M0 0H5V8H0Z"/><Fill color="#FF0000"/></Group>
      </Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  options.svgIcons = true;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto root = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(root.children.size(), 1u);
  const auto& icon = root.children.front();
  ASSERT_TRUE(icon.svg);
  EXPECT_EQ(icon.svg->bounds, (pagx::Rect{-5, -2, 20, 14}));
  EXPECT_EQ(icon.box, (pagx::Rect{25, 18, 20, 14}));
}

CLI_TEST(PAGXHTMLD2CTest, ImplicitMaskAndConstrainedViewportHaveIndependentBounds) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="100">
    <Layer width="200" height="100" data-node-type="15">
      <Layer id="mask" visible="false" x="12" y="3">
        <Path data="M-2 4H78Q88 4 88 14V54H-2Z"/><Fill color="#FFFFFF"/>
      </Layer>
      <Layer id="window" mask="@mask" maskType="contour" left="0" right="0" height="60"
             layout="horizontal" scrollRect="0,0,200,60">
        <Layer width="70" height="20"><Text text="Visible"/></Layer>
      </Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto root = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(root.children.size(), 1u);
  const auto& window = root.children.front();
  ASSERT_TRUE(window.paint.count("mask-image"));
  EXPECT_EQ(window.paint.at("mask-position"), "10px 7px");
  EXPECT_EQ(window.paint.at("mask-size"), "90px 50px");
  EXPECT_EQ(window.box, (pagx::Rect{0, 0, 200, 60}));
  EXPECT_TRUE(window.clip);
  ASSERT_EQ(window.children.size(), 1u);
  EXPECT_EQ(window.children.front().plainText(), "Visible");
}

CLI_TEST(PAGXHTMLD2CTest, StrokedSvgKeepsItsEmptyFlowSlot) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="100">
    <Layer width="200" height="100" data-node-type="15" layout="vertical">
      <Layer id="icon">
        <Group position="3,5">
          <Path data="M0 0Q5 8 10 0"/><Stroke color="#FF0000" width="2" join="round"/>
        </Group>
      </Layer>
      <Layer width="70" height="20"><Text text="Next"/></Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  options.svgIcons = true;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto root = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(root.children.size(), 2u);
  const auto& slot = root.children.front();
  EXPECT_TRUE(slot.flow);
  EXPECT_LE(slot.box.height, 1);
  ASSERT_EQ(slot.children.size(), 1u);
  const auto& vector = slot.children.front();
  ASSERT_TRUE(vector.svg);
  EXPECT_FALSE(vector.flow);
  EXPECT_EQ(vector.svg->bounds, (pagx::Rect{2, 4, 12, 10}));
  EXPECT_EQ(vector.box, vector.svg->bounds);
  EXPECT_EQ(root.children.back().plainText(), "Next");
}

CLI_TEST(PAGXHTMLD2CTest, TransformedImplicitVectorAppliesSoftMaskOnce) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="120" height="80">
    <Layer width="120" height="80" data-node-type="15" layout="horizontal">
      <Layer id="mask" visible="false" includeInLayout="false" width="20" height="20">
        <Rectangle size="20,20" position="10,10"/><Fill alpha="0.5" color="#FFFFFF"/>
      </Layer>
      <Layer id="icon" matrix="0.5,0,0,0.5,0,0" mask="@mask">
        <Group><Path data="M0 0H40V40H0Z"/><Fill color="#224466"/></Group>
      </Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  options.svgIcons = true;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 1u);
  const auto& slot = page.children.front();
  EXPECT_TRUE(slot.flow);
  EXPECT_FALSE(slot.paint.count("mask-image"));
  ASSERT_EQ(slot.children.size(), 1u);
  const auto& icon = slot.children.front();
  ASSERT_TRUE(icon.svg);
  EXPECT_EQ(icon.box, (pagx::Rect{0, 0, 20, 20}));
  EXPECT_NE(icon.svg->body.find("fill-opacity=\"0.5\""), std::string::npos);
  EXPECT_NE(icon.svg->body.find("<mask "), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, ClippedViewportAndSubpixelCurve) {
  auto doc = pagx::PAGXImporter::FromXML(
      R"(<pagx width="360" height="200"><Layer data-node-type="15" name="Page" width="360" height="200" layout="vertical">
    <Layer id="window" width="60" height="20" scrollRect="0,0,60,20">
      <Layer id="old"><Text text="covered"/></Layer>
      <Layer id="cover" scrollRect="0,0,60,20"><Rectangle size="60,20" position="30,10"/><Fill color="#112233"/></Layer>
    </Layer><Layer id="line" data-node-type="6"><Path data="M0 0L0 90Q0.5 91 1 90L1 0Z"/><Fill color="#112233"/></Layer>
    <Layer id="label" data-node-type="13"><Text text="Visible"/></Layer></Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter cv(*doc, options);
  cv.selectPage(cv.frames(nullptr).front().layer);
  // The layout and responsive fit can move the shared edge off the pixel grid.
  EXPECT_TRUE(cv.visible(doc->findNode<pagx::Layer>("old")));
  EXPECT_TRUE(cv.visible(doc->findNode<pagx::Layer>("cover")));
  pagx::HTMLD2CFrameReport report;
  auto page = cv.buildPage(cv.frames(nullptr).front(), report);
  ASSERT_TRUE(page.layout);
  ASSERT_GE(page.children.size(), 2u);
  auto line = std::find_if(page.children.begin(), page.children.end(),
                           [](auto& n) { return n.sourceId == "line"; });
  ASSERT_NE(line, page.children.end());
  ASSERT_TRUE(line->inkBounds);
  EXPECT_LE(line->box.height, 1);
  EXPECT_GE(line->inkBounds->height, 90);
  EXPECT_EQ(page.children.back().plainText(), "Visible");
}

CLI_TEST(PAGXHTMLD2CTest, OffsetScrollWindowAndAbsoluteChild) {
  auto doc = pagx::PAGXImporter::FromXML(
      R"(<pagx width="250" height="150"><Layer width="250" height="150" layout="vertical" data-node-type="15">
    <Layer width="100" height="40" scrollRect="-4,-4,108,48" layout="vertical" data-component-id="window">
    <Layer width="50" height="15" x="8" y="10" includeInLayout="false" data-node-type="13"><Text text="clipped"/></Layer>
    </Layer></Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter cv(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = cv.buildPage(cv.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 1u);
  auto& window = page.children.front();
  EXPECT_TRUE(window.clip);
  EXPECT_EQ(window.box.width, 108);
  EXPECT_EQ(window.box.height, 48);
  ASSERT_EQ(window.children.size(), 1u);
  EXPECT_EQ(window.children.front().box.x, 12);
  EXPECT_EQ(window.children.front().box.y, 14);
}

CLI_TEST(PAGXHTMLD2CTest, CyclicReferenceStopsAtTheInstance) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="100"><Resources>
    <Composition id="c" width="20" height="20"><Layer id="loop" width="20" height="20"/></Composition></Resources>
    <Layer composition="@c" width="20" height="20"/><Layer><Text text="outside"/></Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  doc->findNode<pagx::Layer>("loop")->composition = doc->findNode<pagx::Composition>("c");
  pagx::HTMLD2COptions opts;
  Converter cv(*doc, opts);
  pagx::HTMLD2CFrameReport report;
  auto page = cv.buildPage(cv.frames(nullptr).front(), report);
  EXPECT_FALSE(page.children.empty());
  EXPECT_TRUE(std::any_of(report.diagnostics.begin(), report.diagnostics.end(),
                          [](auto& s) { return s.find("cyclic") != std::string::npos; }));
}

CLI_TEST(PAGXHTMLD2CTest, LinearGradientUsesLocalPixelNormal) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="900" height="500"><Layer>
    <Fill><LinearGradient fitsToGeometry="false"
      matrix="-644.580688,357.220459,-528.278137,-338.177246,627.0979,-45.4579811">
      <ColorStop color="#111111" offset="0"/><ColorStop color="#222222" offset="0.313116044"/>
      <ColorStop color="#333333" offset="0.614583313"/><ColorStop color="#444444" offset="1"/>
    </LinearGradient></Fill></Layer></pagx>)");
  ASSERT_TRUE(doc);
  auto* fill = First<pagx::Fill>(doc->layers.front()->contents, pagx::NodeType::Fill);
  ASSERT_TRUE(fill);
  EXPECT_EQ(PaintValue(fill, fill->color, 1, {0, 0, 814.190125f, 469.334839f}),
            "linear-gradient(212.6253deg, #111111 7.5019%, #222222 31.8373%, "
            "#333333 55.2674%, #444444 85.2221%)");
}

CLI_TEST(PAGXHTMLD2CTest, LinearGradientOriginsReflectionsAndHardStops) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="400" height="100"><Layer>
    <Fill><LinearGradient startPoint="0,0" endPoint="1,1">
      <ColorStop offset="0" color="#112233"/><ColorStop offset="0.5" color="#111111"/>
      <ColorStop offset="0.5" color="#222222"/><ColorStop offset="1" color="#334455"/>
    </LinearGradient></Fill>
    <Fill><LinearGradient fitsToGeometry="false" matrix="-200,0,0,1,250,0">
      <ColorStop offset="0" color="#112233"/><ColorStop offset="1" color="#334455"/>
    </LinearGradient></Fill>
    <Fill><LinearGradient matrix="1,1,1,1,0,0">
      <ColorStop offset="0" color="#112233"/><ColorStop offset="1" color="#334455"/>
    </LinearGradient></Fill>
  </Layer></pagx>)");
  ASSERT_TRUE(doc);
  const auto& elements = doc->layers.front()->contents;
  ASSERT_EQ(elements.size(), 3u);
  auto value = [&](size_t index, pagx::Rect box) {
    auto* fill = static_cast<const pagx::Fill*>(elements[index]);
    return PaintValue(fill, fill->color, 1, box);
  };
  EXPECT_EQ(value(0, {10, 50, 200, 100}),
            "linear-gradient(153.4349deg, #112233 0%, #111111 50%, #222222 50%, #334455 100%)");
  EXPECT_EQ(value(1, {100, 0, 100, 40}), "linear-gradient(270deg, #112233 -50%, #334455 150%)");
  EXPECT_EQ(value(1, {0, 0, 100, 40}), "linear-gradient(270deg, #112233 -150%, #334455 50%)");
  EXPECT_EQ(value(2, {0, 0, 80, 80}), "#112233");
}

CLI_TEST(PAGXHTMLD2CTest, FractionalCenterStrokeKeepsTheAuthoredWidthAndBox) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="80">
    <Layer width="200" height="80" data-node-type="15">
      <Layer width="40" height="30" x="5" y="10">
        <Rectangle size="40,30" position="20,15"/><Fill color="#EEEEEE"/><Stroke color="#113355"/>
      </Layer>
      <Layer width="40" height="30" x="60" y="10">
        <Ellipse size="40,30" position="20,15"/><Stroke color="#113355" width="0.5"/>
      </Layer>
      <Layer width="40" height="30" x="115" y="10">
        <Rectangle size="40,30" position="20,15"/><Fill color="#EEEEEE"/>
        <Stroke color="#113355" width="0"/>
      </Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  options.svgIcons = true;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  const auto& shapes = page.children.size() == 1 ? page.children.front().children : page.children;
  ASSERT_EQ(shapes.size(), 3u);
  const auto& rect = shapes[0];
  ASSERT_TRUE(rect.svg);
  EXPECT_NE(rect.svg->body.find("stroke-width=\"1\""), std::string::npos);
  EXPECT_EQ(rect.box.width, 40);
  EXPECT_EQ(rect.box.height, 30);
  ASSERT_TRUE(shapes[1].svg);
  EXPECT_NE(shapes[1].svg->body.find("stroke-width=\"0.5\""), std::string::npos);
  EXPECT_FALSE(shapes[2].svg);
  EXPECT_FALSE(shapes[2].paint.count("box-shadow"));
}

CLI_TEST(PAGXHTMLD2CTest, CenterStrokeAndShadowSpread) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="320" height="160">
    <Layer width="80" height="40"><Rectangle size="80,40" position="40,20"/>
      <Fill color="#123456"/><Stroke color="#ABCDEF"/>
      <DropShadowStyle offsetY="2" blurX="2" blurY="2" spread="3" color="#010203"/>
      <InnerShadowStyle blurX="4" blurY="4" spread="-1" color="#040506"/>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto root = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(root.children.size(), 1u);
  const auto& style = root.children.front().paint;
  ASSERT_TRUE(style.count("box-shadow"));
  EXPECT_EQ(style.at("box-shadow"),
            "inset 0 0 0 0.5px #ABCDEF, 0 0 0 0.5px #ABCDEF, "
            "0 2px 4px 3px #010203, inset 0 0 8px -1px #040506");
}

CLI_TEST(PAGXHTMLD2CTest, IndependentCornerMetadataDoesNotRequireUniformRadius) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="240" height="200">
    <Layer data-node-type="15" width="240" height="200">
      <Layer id="card" width="80" height="40" data-node-type="4">
        <Group><Path data="M0 4Q0 0 4 0H72Q80 0 80 8V40H0Z" data-size="80,40"
          data-corner-radius="0" data-rectangle-corner-radii-independent="true"
          data-rectangle-top-left-corner-radius="4" data-rectangle-top-right-corner-radius="8"
          data-rectangle-bottom-left-corner-radius="0" data-rectangle-bottom-right-corner-radius="0"/>
          <Fill color="#123456"/></Group>
        <Layer><Text text="Inside"/></Layer>
      </Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto root = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(root.children.size(), 1u);
  const auto& style = root.children.front().paint;
  ASSERT_TRUE(style.count("border-radius"));
  EXPECT_EQ(style.at("border-radius"), "4px 8px 0 0");
}

CLI_TEST(PAGXHTMLD2CTest, AlignedPathStrokesUseTheirActualContour) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="100">
    <Layer width="80" height="60">
      <Path data="M40 0L80 30L40 60L0 30Z"/>
      <Fill color="#123456"/>
      <Stroke color="#102030" width="0.5" align="inside"/>
      <Stroke color="#908070" width="2" align="outside"/>
      <Stroke color="#AABBCC"/>
    </Layer>
  </pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  options.svgIcons = true;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto root = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(root.children.size(), 1u);
  ASSERT_TRUE(root.children.front().svg);
  const auto& body = root.children.front().svg->body;
  EXPECT_NE(body.find("<clipPath"), std::string::npos);
  EXPECT_NE(body.find("clip-path=\"url(#"), std::string::npos);
  EXPECT_NE(body.find("stroke=\"#102030\" stroke-width=\"1\""), std::string::npos);
  EXPECT_NE(body.find("mask-type=\"luminance\""), std::string::npos);
  EXPECT_NE(body.find("mask=\"url(#"), std::string::npos);
  EXPECT_NE(body.find("stroke=\"#908070\" stroke-width=\"4\""), std::string::npos);
  EXPECT_NE(body.find("stroke=\"#AABBCC\" stroke-width=\"1\""), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, ImageCropUsesTheNativeTransformOnlyOnce) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="360" height="110"><Resources>
    <Image id="photo" source="images/photo.png"/></Resources>
    <Layer data-node-type="15" width="360" height="110" layout="horizontal" gap="20">
    <Layer width="80" height="100">
      <Rectangle size="80,100" position="40,50"/>
      <Fill><ImagePattern image="@photo" scaleMode="zoom"
        data-image-transform="0.8,0,0.1,0,1,0"/></Fill></Layer>
    <Layer width="80" height="100" x="100">
      <Rectangle size="80,100" position="40,50"/>
      <Fill><ImagePattern image="@photo" scaleMode="zoom"
        matrix="-1,0,0,1,76,0" data-image-transform="-0.8,0,0.86,0,1,0"/></Fill></Layer>
    <Layer width="80" height="100" matrix="0,1,-1,0,100,0">
      <Rectangle size="80,100" position="40,50"/>
      <Fill><ImagePattern image="@photo" scaleMode="zoom"/></Fill></Layer></Layer>
    </pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto root = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(root.children.size(), 3u);
  EXPECT_TRUE(root.children[0].useImageAsset);
  EXPECT_FALSE(root.children[1].useImageAsset);
  EXPECT_EQ(root.children[1].paintLayer, doc->layers.front()->children[1]);
  const auto& slot = root.children[2];
  ASSERT_EQ(slot.children.size(), 1u);
  EXPECT_EQ(slot.box.width, 100);
  EXPECT_EQ(slot.box.height, 80);
  const auto& rotated = slot.children.front();
  EXPECT_TRUE(rotated.useImageAsset);
  EXPECT_EQ(rotated.box.width, 80);
  EXPECT_EQ(rotated.box.height, 100);
  EXPECT_EQ(rotated.transform, "matrix(0,1,-1,0,0,0)");
}

CLI_TEST(PAGXHTMLD2CTest, BareTextReservesExplicitLayerHeightWithAutoLineHeight) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="320" height="160">
    <Layer data-node-type="15" width="320" height="160" layout="vertical">
      <Layer width="120" height="25"><Text text="Label"/></Layer>
      <Layer width="120" height="32" data-text-auto-resize="height"><Text text="Auto"/></Layer>
      <Layer width="100" height="1"><Rectangle size="100,1"/><Fill color="#112233"/></Layer>
    </Layer>
  </pagx>)");
  ASSERT_TRUE(doc);
  pagx::HTMLD2COptions options;
  options.fit = pagx::HTMLD2CFit::None;
  auto html = pagx::HTMLExporter::ToD2CHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
                                            pagx::HTMLOutputMode::FullDocument, options);
  EXPECT_NE(html.find("min-height:25px"), std::string::npos);
  EXPECT_EQ(html.find("min-height:32px"), std::string::npos);
  EXPECT_EQ(html.find("line-height:25px"), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, TextEnumsAndLineLimitsPreserveEditableContent) {
  auto render = [](const std::string& box, const std::string& text, const std::string& layer = "") {
    auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="100"><Layer )" + layer +
                                           R"(><TextBox width="84" lineHeight="20" )" + box +
                                           R"(><Text text="Use Cases and More" )" + text +
                                           R"(/></TextBox></Layer></pagx>)");
    EXPECT_TRUE(doc);
    if (!doc) return std::string{};
    pagx::HTMLD2COptions opts;
    opts.fit = pagx::HTMLD2CFit::None;
    auto html = pagx::HTMLExporter::ToD2CHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
                                              pagx::HTMLOutputMode::FullDocument, opts);
    return html.substr(0, html.find("<template"));
  };
  auto legacy = render(R"(data-text-truncation="1" data-max-lines="1")",
                       R"(data-text-case="1" data-text-decoration="1")");
  auto named = render(R"(data-text-truncation="ending")",
                      R"(data-text-case="upper" data-text-decoration="underline")");
  for (const auto& html : {legacy, named}) {
    EXPECT_NE(html.find("Use Cases and More"), std::string::npos);
    EXPECT_NE(html.find("text-transform:uppercase"), std::string::npos);
    EXPECT_NE(html.find("text-decoration:underline"), std::string::npos);
    EXPECT_NE(html.find("text-overflow:ellipsis"), std::string::npos);
    EXPECT_NE(html.find("white-space:nowrap"), std::string::npos);
    EXPECT_NE(html.find("width:84px"), std::string::npos);
    EXPECT_EQ(html.find("-webkit-line-clamp"), std::string::npos);
  }
  auto multi = render(R"(data-text-truncation="ending" data-max-lines="2")",
                      R"(data-text-case="small-caps-forced" data-text-decoration="strikethrough")");
  EXPECT_NE(multi.find("Use Cases and More"), std::string::npos);
  EXPECT_NE(multi.find("font-variant:all-small-caps"), std::string::npos);
  EXPECT_NE(multi.find("text-decoration:line-through"), std::string::npos);
  EXPECT_NE(multi.find("-webkit-line-clamp:2"), std::string::npos);
  EXPECT_NE(multi.find("-webkit-box-orient:vertical"), std::string::npos);
  EXPECT_NE(multi.find("display:-webkit-box"), std::string::npos);
  EXPECT_EQ(multi.find("text-overflow:ellipsis"), std::string::npos);
  auto fixed = render(R"(height="45" overflow="hidden" data-text-truncation="ending")", "",
                      R"(data-text-auto-resize="none")");
  EXPECT_NE(fixed.find("-webkit-line-clamp:2"), std::string::npos);
  for (auto box : {R"(data-max-lines="1")", R"(data-text-truncation="0" data-max-lines="2")",
                   R"(data-text-truncation="1" data-max-lines="0")",
                   R"(data-text-truncation="ending" data-max-lines="-1")",
                   R"(data-text-truncation="ending" data-max-lines="2px")",
                   R"(data-text-truncation="ending" data-max-lines="99999999999999")",
                   R"(data-text-truncation="unexpected" data-max-lines="1")"}) {
    auto html = render(box, R"(data-text-case="unknown" data-text-decoration="9")");
    EXPECT_NE(html.find("Use Cases and More"), std::string::npos);
    EXPECT_EQ(html.find("text-overflow:ellipsis"), std::string::npos) << box;
    EXPECT_EQ(html.find("-webkit-line-clamp"), std::string::npos) << box;
    EXPECT_EQ(html.find("text-transform:unknown"), std::string::npos);
  }
}

CLI_TEST(PAGXHTMLD2CTest, MixedTextDecorationStaysOnItsOwnRun) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="300" height="60"><Layer>
    <TextBox width="260"><Text text="Underlined" data-text-decoration="underline"/>
      <Text text="Plain" data-text-case="lower"/></TextBox>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  auto html = pagx::HTMLExporter::ToD2CHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
                                            pagx::HTMLOutputMode::FullDocument);
  auto live = html.substr(0, html.find("<template"));
  EXPECT_NE(live.find("text-decoration:underline"), std::string::npos);
  EXPECT_NE(live.find("text-transform:lowercase"), std::string::npos);
  EXPECT_NE(live.find(">Underlined</span>"), std::string::npos);
  EXPECT_NE(live.find("Plain"), std::string::npos);
  EXPECT_EQ(live.find("text-decoration:none"), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, ColorMetadataUsesPaintFallbackAndIndependentOpacity) {
  auto doc = pagx::PAGXImporter::FromXML(R"xml(<pagx width="650" height="80">
    <Layer><Text text="Modern"/><Fill color="#123456" data-css-color="var(--current, #ABCDEF)"
      data-color-var-web="var(--obsolete)" data-color-var-name="wrong"/></Layer>
    <Layer x="100"><Text text="Web"/><Fill alpha="0.5" color="#112233"
      data-color-var-web="color: var(--web, var(--inner))" data-color-var-name="ignored"/></Layer>
    <Layer x="200"><Text text="Name"/><Fill><SolidColor color="#445566"
      data-color-var-name="wb/color/text primary"/></Fill></Layer>
    <Layer x="300"><Text text="Unsafe"/><Fill color="#778899"
      data-color-var-web="var(--bad); display:none" data-color-var-name="bad;display:none"/></Layer>
    <Layer x="400"><Text text="First"/><Fill color="#112233"
      data-color-var-name="same" data-color-var-ref="$0:42"/></Layer>
    <Layer x="500"><Text text="Second"/><Fill color="#445566"
      data-color-var-name="same" data-color-var-ref="$0:43"/></Layer>
    </pagx>)xml");
  ASSERT_TRUE(doc);
  auto html = pagx::HTMLExporter::ToD2CHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
                                            pagx::HTMLOutputMode::FullDocument);
  auto css = html.substr(0, html.find("</style>"));
  EXPECT_NE(css.find("var(--current, #ABCDEF)"), std::string::npos);
  EXPECT_EQ(css.find("--obsolete"), std::string::npos);
  EXPECT_EQ(css.find("--wrong"), std::string::npos);
  EXPECT_NE(css.find("color-mix(in srgb, var(--web, var(--inner, #112233)) 50%, transparent)"),
            std::string::npos);
  EXPECT_EQ(css.find("--ignored"), std::string::npos);
  EXPECT_NE(css.find("var(--wb-color-text-primary, #445566)"), std::string::npos);
  EXPECT_EQ(css.find("--bad"), std::string::npos);
  EXPECT_NE(css.find("#778899"), std::string::npos);
  EXPECT_NE(css.find("var(--same, #112233)"), std::string::npos);
  EXPECT_NE(css.find("var(--same, #445566)"), std::string::npos);
  auto first = css.find("var(--pagx-");
  ASSERT_NE(first, std::string::npos);
  auto second = css.find("var(--pagx-", first + 1);
  ASSERT_NE(second, std::string::npos);
  EXPECT_NE(css.substr(first, css.find(',', first) - first),
            css.substr(second, css.find(',', second) - second));
}

CLI_TEST(PAGXHTMLD2CTest, NamedColorReferencesStayDistinctWithoutRewritingWebSyntax) {
  auto doc = pagx::PAGXImporter::FromXML(R"xml(<pagx width="650" height="80">
    <Layer><Text text="Local"/><Fill color="#112233" data-css-color-source="name"
      data-css-color="var(--Brand-Accent, #112233)" data-color-var-ref="$0:42"/></Layer>
    <Layer x="110"><Text text="Library"/><Fill color="#112233" data-css-color-source="name"
      data-css-color="var(--Brand-Accent, #112233)" data-color-var-ref="$lib:42:100:1:200:2"/></Layer>
    <Layer x="220"><Text text="Web"/><Fill color="#AABBCC" data-css-color-source="web"
      data-css-color="color :  var(--web, #ABCDEF)" data-color-var-ref="$0:42"/></Layer>
    <Layer x="330"><Text text="Legacy"/><Fill color="#334455"
      data-color-var-name="浅色/Brand/Accent 01"/></Layer>
    <Layer x="440"><Text text="Literal"/><Fill color="#556677" data-color-var-name="Palette/主色"/></Layer>
    </pagx>)xml");
  ASSERT_TRUE(doc);
  auto html = pagx::HTMLExporter::ToD2CHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
                                            pagx::HTMLOutputMode::FullDocument);
  auto css = html.substr(0, html.find("</style>"));
  auto first = css.find("var(--pagx-");
  ASSERT_NE(first, std::string::npos);
  auto second = css.find("var(--pagx-", first + 1);
  ASSERT_NE(second, std::string::npos);
  EXPECT_NE(css.substr(first, css.find(',', first) - first),
            css.substr(second, css.find(',', second) - second));
  EXPECT_NE(css.find(", var(--Brand-Accent, #112233))"), std::string::npos);
  EXPECT_EQ(css.find("$lib:"), std::string::npos);
  EXPECT_NE(css.find("color :  var(--web, #ABCDEF)"), std::string::npos);
  EXPECT_NE(css.find("var(--Brand-Accent-01, #334455)"), std::string::npos);
  EXPECT_NE(css.find("#556677"), std::string::npos);
  EXPECT_EQ(css.find("var(--Palette"), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, ReconcilesOnlyVerifiedLayoutFrames) {
  struct Sample {
    std::string title;
    std::string icon;
    bool compact;
  };
  for (const auto& sample : std::vector<Sample>{
           {R"(includeInLayout="false" left="0" top="0")",
            R"(includeInLayout="false" left="103" top="5")", true},
           {R"(includeInLayout="false" left="0" top="0")",
            R"(includeInLayout="false" left="376" top="5")", false},
           {R"(data-layout-frame="0,0,100,30")", R"(data-layout-frame="103,5,20,20")", true},
           {R"(data-layout-frame="0,0,100,30")", R"(data-layout-frame="103,5,20,20bad")", false},
           {R"(data-layout-frame="0,0,100,30")", R"(data-layout-frame="103,5,50,20")", false},
           {"", "", false}}) {
    auto doc = pagx::PAGXImporter::FromXML(
        R"(<pagx width="396" height="30"><Layer id="row" data-node-type="15" width="396"
            height="30" layout="horizontal" arrangement="spaceBetween">
          <Layer id="title" width="100" height="30" data-stack-positioning="auto" )" +
        sample.title + R"(><Text text="Title"/></Layer>
          <Layer id="arrow" width="20" height="20" data-stack-positioning="auto" )" +
        sample.icon + R"(><Rectangle size="20,20" position="10,10"/><Fill color="#123456"/>
          </Layer></Layer></pagx>)");
    ASSERT_TRUE(doc);
    doc->applyLayout();
    pagx::HTMLD2COptions options;
    Converter converter(*doc, options);
    pagx::HTMLD2CFrameReport report;
    auto page = converter.buildPage(converter.frames(nullptr).front(), report);
    ASSERT_TRUE(page.layout);
    ASSERT_EQ(page.children.size(), 2u);
    EXPECT_TRUE(page.children[0].flow);
    EXPECT_TRUE(page.children[1].flow);
    EXPECT_EQ(page.layout->justify,
              sample.compact ? pagx::Arrangement::Start : pagx::Arrangement::SpaceBetween);
    if (sample.compact) {
      EXPECT_EQ(page.layout->gap, 3);
      EXPECT_EQ(page.children[0].fixedWidth, 100);
      EXPECT_EQ(page.children[1].alignSelf, pagx::Alignment::Center);
      EXPECT_EQ(page.children[1].box.x, 103);
    }
  }
}

CLI_TEST(PAGXHTMLD2CTest, FrozenLayoutUsesResolvedConstraintOrigins) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="180" height="40">
    <Layer id="bar" data-node-type="15" width="180" height="40" layout="horizontal"
           padding="4,12" arrangement="spaceBetween" alignment="center">
      <Layer width="80" height="20" includeInLayout="false" data-stack-positioning="auto"
             left="0" top="6"><Text text="Name"/></Layer>
      <Layer width="30" height="20" includeInLayout="false" data-stack-positioning="auto"
             left="126" top="6"><Text text="Tag"/></Layer>
      <Layer width="8" height="8" left="-12" top="-4" includeInLayout="false"
             matrix="1,0,0,1,0.25,0.5" data-stack-positioning="absolute"><Text text="A"/></Layer>
      <Layer width="8" height="8" left="1" top="2" referencePadding="0" includeInLayout="false"
             data-stack-positioning="absolute"><Text text="B"/></Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 4u);
  EXPECT_TRUE(page.children[0].flow);
  EXPECT_TRUE(page.children[1].flow);
  EXPECT_EQ(page.children[0].box.x, 12);
  EXPECT_EQ(page.children[1].box.x, 138);
  EXPECT_FALSE(page.children[2].flow);
  EXPECT_EQ(page.children[2].box.x, 0.25f);
  EXPECT_EQ(page.children[2].box.y, 0.5f);
  EXPECT_EQ(page.children[3].box.x, 1);
  EXPECT_EQ(page.children[3].box.y, 2);
}

CLI_TEST(PAGXHTMLD2CTest, FrozenColumnPreservesPaintOrderAndFlexibleBody) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="300" height="200">
    <Layer id="shell" data-node-type="15" width="300" height="200" layout="vertical">
      <Layer id="body" width="300" height="160" data-stack-positioning="auto"
             includeInLayout="false" left="0" top="40" data-stack-child-primary-grow="1"
             data-cocraft-height-size-type="fill" data-stack-child-align-self="stretch">
        <Rectangle size="300,160" position="150,80"/><Fill color="#FFFF00"/>
      </Layer>
      <Layer id="rule" width="20" height="2" includeInLayout="false" left="10" top="40"
             data-stack-positioning="absolute"><Text text="Rule"/></Layer>
      <Layer id="bar" width="300" height="40" data-stack-positioning="auto"
             includeInLayout="false" left="0" top="0" data-cocraft-width-size-type="fill">
        <Rectangle size="300,40" position="150,20"/><Fill color="#FF00FF"/>
      </Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  std::string error;
  auto html = pagx::HTMLExporter::ToD2CHTML(*doc, ProjectPath::Absolute("test/out/D2CAssets"),
                                            pagx::HTMLOutputMode::Fragment, {}, nullptr, &error);
  ASSERT_FALSE(html.empty()) << error;
  auto live = html.substr(0, html.find("<template"));
  EXPECT_NE(live.find("flex-direction:column-reverse"), std::string::npos);
  EXPECT_NE(live.find("justify-content:flex-end"), std::string::npos);
  EXPECT_NE(live.find("flex:1 1 0"), std::string::npos);
  auto body = live.find("data-node-id=\"body\"");
  auto rule = live.find("data-node-id=\"rule\"");
  auto bar = live.find("data-node-id=\"bar\"");
  EXPECT_LT(body, rule);
  EXPECT_LT(rule, bar);
  EXPECT_NE(bar, std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, FrozenFillCanExtendIntoParentPadding) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="40">
    <Layer data-node-type="15" width="200" height="40" layout="horizontal" padding="4,12"
           arrangement="spaceBetween">
      <Layer width="200" height="40" data-stack-positioning="auto" data-stack-child-primary-grow="1"
             includeInLayout="false" left="-12" top="-4">
        <Rectangle size="200,40" position="100,20"/><Fill color="#ABCDEF"/>
      </Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 1u);
  EXPECT_FALSE(page.children[0].flow);
  EXPECT_EQ(page.children[0].box, (pagx::Rect{0, 0, 200, 40}));
}

CLI_TEST(PAGXHTMLD2CTest, OnlyReversesVerifiedDisjointRows) {
  struct Sample {
    int first;
    int second;
    int width;
    bool reverse;
    bool flow;
  };
  for (auto sample : {Sample{60, 0, 40, true, true}, Sample{0, 60, 40, false, true},
                      Sample{60, 0, 60, false, false}, Sample{30, 0, 40, false, false}}) {
    auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="20">
      <Layer data-node-type="15" width="100" height="20" layout="horizontal"
             arrangement="spaceBetween">
        <Layer top="0" height="20" data-stack-positioning="auto" includeInLayout="false">
          <Text text="First"/></Layer>
        <Layer top="0" height="20" data-stack-positioning="auto" includeInLayout="false">
          <Text text="Second"/></Layer>
      </Layer></pagx>)");
    ASSERT_TRUE(doc);
    auto& children = doc->layers.front()->children;
    children[0]->left = sample.first;
    children[1]->left = sample.second;
    children[0]->width = children[1]->width = sample.width;
    doc->applyLayout();
    pagx::HTMLD2COptions options;
    Converter converter(*doc, options);
    pagx::HTMLD2CFrameReport report;
    auto page = converter.buildPage(converter.frames(nullptr).front(), report);
    ASSERT_TRUE(page.layout);
    ASSERT_EQ(page.children.size(), 2u);
    EXPECT_EQ(page.layout->reverse, sample.reverse);
    for (auto& child : page.children) EXPECT_EQ(child.flow, sample.flow);
    EXPECT_EQ(page.children.front().box.x, sample.first);
    EXPECT_EQ(page.children.back().box.x, sample.second);
  }
}

CLI_TEST(PAGXHTMLD2CTest, KeepsIrregularMeasuredItemsLocal) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="160">
    <Layer id="column" data-node-type="15" width="200" height="160" layout="vertical"
           arrangement="spaceBetween">
      <Layer width="40" height="20" data-layout-frame="0,0,40,20"><Text text="A"/></Layer>
      <Layer width="40" height="20" data-layout-frame="0,26,40,20"><Text text="B"/></Layer>
      <Layer width="40" height="20" data-layout-frame="0,60,40,20"><Text text="C"/></Layer>
      <Layer width="30" height="20" includeInLayout="false" data-stack-positioning="unknown"
             left="88" top="10"><Text text="Extra"/></Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 4u);
  EXPECT_FALSE(page.children[1].flow);
  EXPECT_EQ(page.children[1].box.y, 26);
  EXPECT_EQ(page.children[2].box.y, 60);
  EXPECT_FALSE(page.children[3].flow);
  EXPECT_EQ(page.children[3].box.x, 88);
  EXPECT_FALSE(report.diagnostics.empty());
}

CLI_TEST(PAGXHTMLD2CTest, InstanceMatrixScalesEditableContentOnce) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="320" height="120">
    <Layer data-node-type="15" width="320" height="120" layout="horizontal">
      <Layer id="scaled" data-component-id="a" width="80" height="40"
             matrix="0.5,0,0,0.5,0,0" data-instance-scale="0.5">
        <Layer width="80" height="40"><Text text="Editable"/></Layer>
      </Layer>
      <Layer id="baked" data-component-id="b" width="40" height="20" data-instance-scale="0.5">
        <Layer width="40" height="20"><Text text="Baked"/></Layer>
      </Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 2u);
  auto& slot = page.children[0];
  EXPECT_TRUE(slot.flow);
  EXPECT_EQ(slot.box.width, 40);
  EXPECT_EQ(slot.box.height, 20);
  ASSERT_EQ(slot.children.size(), 1u);
  auto& content = slot.children.front();
  EXPECT_EQ(content.box.width, 80);
  EXPECT_EQ(content.transform, "matrix(0.5,0,0,0.5,0,0)");
  ASSERT_EQ(content.children.size(), 1u);
  EXPECT_EQ(content.children.front().plainText(), "Editable");
  EXPECT_EQ(page.children[1].box.width, 40);
  EXPECT_TRUE(page.children[1].transform.empty());
}

CLI_TEST(PAGXHTMLD2CTest, PreservesSoftMasksOnEditableGroups) {
  for (auto type : {std::string{}, std::string{"alpha"}, std::string{"luminance"}}) {
    const auto attr = type.empty() ? std::string{} : "maskType=\"" + type + "\"";
    auto doc = pagx::PAGXImporter::FromXML(
        R"(<pagx width="160" height="80"><Layer data-node-type="15" width="160" height="80"
          layout="horizontal">
          <Layer id="mask" visible="false" includeInLayout="false" width="80" height="40">
            <Rectangle size="80,40" position="40,20"/><Fill alpha="0.5" color="#EEEEEE"/></Layer>
          <Layer id="content" name="__clip" width="80" height="40" mask="@mask" )" +
        attr + R"(><Layer width="80" height="40"><Text text="Editable"/></Layer>
          </Layer></Layer></pagx>)");
    ASSERT_TRUE(doc);
    doc->applyLayout();
    pagx::HTMLD2COptions options;
    Converter converter(*doc, options);
    pagx::HTMLD2CFrameReport report;
    auto page = converter.buildPage(converter.frames(nullptr).front(), report);
    ASSERT_EQ(page.children.size(), 1u);
    auto& group = page.children.front();
    EXPECT_FALSE(group.clip);
    ASSERT_EQ(group.children.size(), 1u);
    EXPECT_EQ(group.children[0].plainText(), "Editable");
    ASSERT_TRUE(group.paint.count("mask-image"));
    EXPECT_EQ(group.paint.at("mask-mode"), type == "luminance" ? "luminance" : "alpha");
    EXPECT_EQ(group.paint.at("mask-repeat"), "no-repeat");
    EXPECT_EQ(group.paint.at("mask-size"), "80px 40px");
    auto& image = group.paint.at("mask-image");
    auto first = image.find("base64,");
    ASSERT_NE(first, std::string::npos);
    first += 7;
    auto bytes = pagx::Base64Decode(image.substr(first, image.size() - first - 2));
    ASSERT_TRUE(bytes);
    std::string xml(reinterpret_cast<const char*>(bytes->data()), bytes->size());
    EXPECT_NE(xml.find("fill-opacity=\"0.5\""), std::string::npos);
  }
}

CLI_TEST(PAGXHTMLD2CTest, SiblingMaskStaysOutsideTransformedFlowItem) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="180" height="160">
    <Layer data-node-type="15" width="180" height="160" layout="horizontal">
      <Layer id="mask" visible="false" includeInLayout="false" width="23" height="61"
          left="7" top="11"><Rectangle position="11.5,30.5" size="23,61"/>
          <Fill color="#EEEEEE" alpha="0.5"/></Layer>
      <Layer id="content" width="80" height="40" mask="@mask" matrix="0,1,-1,0,40,0"
          includeInLayout="false" data-stack-positioning="auto" left="0" top="0">
        <Layer width="80" height="40"><Text text="Editable"/></Layer>
      </Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 1u);
  auto& slot = page.children.front();
  EXPECT_TRUE(slot.flow);
  EXPECT_TRUE(slot.transform.empty());
  EXPECT_EQ(slot.box.width, 40);
  EXPECT_EQ(slot.box.height, 80);
  ASSERT_TRUE(slot.paint.count("mask-image"));
  EXPECT_EQ(slot.paint.at("mask-size"), "23px 61px");
  EXPECT_EQ(slot.paint.at("mask-position"), "7px 11px");
  ASSERT_EQ(slot.children.size(), 1u);
  auto& target = slot.children.front();
  EXPECT_FALSE(target.flow);
  EXPECT_FALSE(target.paint.count("mask-image"));
  EXPECT_EQ(target.box.x, 40);
  EXPECT_EQ(target.box.width, 80);
  EXPECT_EQ(target.transform, "matrix(0,1,-1,0,0,0)");
  ASSERT_EQ(target.children.size(), 1u);
  EXPECT_EQ(target.children.front().plainText(), "Editable");
}

CLI_TEST(PAGXHTMLD2CTest, UnsupportedMaskUsesCompositedFrame) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="160" height="80">
    <Layer id="mask" visible="false" width="160" height="80">
      <Text text="Text mask"/><Fill color="#000000"/></Layer>
    <Layer id="frame" data-node-type="15" width="160" height="80" mask="@mask">
      <Rectangle size="160,80" position="80,40"/><Fill color="#CC3300"/>
      <Layer width="160" height="80"><Text text="Masked"/></Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  EXPECT_TRUE(page.paint.empty());
  ASSERT_EQ(page.children.size(), 1u);
  auto& asset = page.children.front();
  EXPECT_EQ(asset.kind, Kind::Placeholder);
  EXPECT_EQ(asset.paintLayer, doc->layers.back());
  EXPECT_TRUE(asset.children.empty());
  EXPECT_FALSE(asset.svg);
  EXPECT_FALSE(asset.useImageAsset);
  EXPECT_FALSE(report.diagnostics.empty());
}

CLI_TEST(PAGXHTMLD2CTest, InvalidPathBlocksOnlySelectedPaintGraph) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="320" height="80">
    <Resources>
      <PathData id="invalid" data="M0 0C1 2 3 1e500 5 6Z"/>
      <Composition id="shared" width="160" height="80">
        <Layer id="mask" data-node-id="design-mask" visible="false" width="160" height="80">
          <Group><Path id="operand" data="@invalid"/><Fill color="#FFFFFF"/></Group>
        </Layer>
        <Layer mask="@mask" width="160" height="80"><Text text="Masked"/></Layer>
      </Composition>
    </Resources>
    <Layer id="first" data-node-type="15" width="160" height="80">
      <Layer><Text text="Visible"/></Layer>
      <Layer visible="false"><Path data="@invalid"/><Fill color="#112233"/></Layer>
    </Layer>
    <Layer id="second" data-node-type="15" width="160" height="80">
      <Layer composition="@shared" width="160" height="80"/>
    </Layer>
  </pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  options.frameIndex = 1;
  Converter converter(*doc, options);
  std::string error;
  auto frames = converter.frames(&error);
  ASSERT_EQ(frames.size(), 1u) << error;
  EXPECT_EQ(frames.front().layer->id, "first");
  options.frameIndex = 2;
  EXPECT_TRUE(converter.frames(&error).empty());
  EXPECT_NE(error.find("non-finite path coordinate"), std::string::npos) << error;
  EXPECT_NE(error.find("design-mask"), std::string::npos) << error;
  EXPECT_NE(error.find("operand"), std::string::npos) << error;
  error.clear();
  EXPECT_FALSE(pagx::HTMLD2CPage::Prepare(*doc, {}, &error));
  EXPECT_NE(error.find("design-mask"), std::string::npos) << error;
}

CLI_TEST(PAGXHTMLD2CTest, NonFinitePathLiteralWarnsBeforeContourRecovery) {
  for (std::string token : {"NaN", "-inf", "+INFINITY"}) {
    auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="80" height="80">
      <Layer id="art">
        <Path data="M0 0L10 0L)" + token + R"( 4M20 20L30 30Z"/>
        <Fill color="#123456"/>
      </Layer></pagx>)");
    ASSERT_TRUE(doc);
    ASSERT_EQ(doc->errors.size(), 1u);
    EXPECT_EQ(doc->errors.front().find("warning: line 3:"), 0u);
    ASSERT_EQ(doc->diagnostics.size(), 1u);
    EXPECT_EQ(doc->diagnostics.front().line, 3);
    EXPECT_NE(doc->diagnostics.front().message.find("Non-finite path coordinate"),
              std::string::npos);
    EXPECT_NE(pagx::PAGXExporter::ToXML(*doc).find("M20 20L30 30Z"), std::string::npos);
  }
}

CLI_TEST(PAGXHTMLD2CTest, NativePainterOrder) {
  auto doc = pagx::PAGXImporter::FromXML(
      R"(<pagx width="320" height="200"><Layer name="host" width="80" height="40">
    <Rectangle size="80,40" position="40,20"/><Fill color="#123456"/><Stroke color="#ABCDEF" width="1" placement="foreground"/>
    <Layer><Text text="between"/></Layer></Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions opts;
  Converter cv(*doc, opts);
  pagx::HTMLD2CFrameReport report;
  auto page = cv.buildPage(cv.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 1u);
  auto& host = page.children.front();
  ASSERT_EQ(host.children.size(), 3u);
  EXPECT_EQ(host.children[0].paint.at("background"), "#123456");
  EXPECT_EQ(host.children[1].plainText(), "between");
  EXPECT_TRUE(host.children[2].paint.count("box-shadow"));
  EXPECT_TRUE(host.children[2].passThrough);
  EXPECT_FALSE(host.children[0].passThrough);
  EXPECT_FALSE(host.children[1].passThrough);
  EXPECT_FALSE(host.paint.count("box-shadow"));
}

CLI_TEST(PAGXHTMLD2CTest, PaintedPanelKeepsContentInFlowBetweenItsPaintPhases) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="540" height="320">
    <Layer data-node-type="15" width="540" height="320">
      <Layer id="panel" width="488" height="109" x="12" y="24">
        <Rectangle position="244,54.5" size="488,109" roundness="10"/><Fill color="#FFFFFF"/>
        <Stroke color="#123456" width="2" align="inside" placement="foreground"/>
        <Layer id="icon" width="27" height="27" x="19" y="21">
          <Rectangle position="13.5,13.5" size="27,27"/><Fill color="#6699CC"/>
        </Layer>
        <Layer id="label" x="59" y="19">
          <TextBox width="260" height="27"><Text text="Label"/></TextBox>
        </Layer>
        <Layer id="detail" x="20" y="64">
          <TextBox width="445" height="24" overflow="hidden"><Text text="Detail"/></TextBox>
        </Layer>
      </Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 1u);
  auto& panel = page.children.front();
  ASSERT_TRUE(panel.layout && !panel.layout->row);
  ASSERT_EQ(panel.children.size(), 4u);
  auto& background = panel.children.front();
  auto& stroke = panel.children.back();
  EXPECT_FALSE(background.flow || stroke.flow);
  EXPECT_EQ(background.paint.at("background"), "#FFFFFF");
  EXPECT_TRUE(stroke.paint.count("box-shadow"));
  EXPECT_TRUE(stroke.passThrough);
  auto& row = panel.children[1];
  ASSERT_TRUE(row.flow && row.layout && row.layout->row);
  EXPECT_FALSE(row.source);
  EXPECT_EQ(row.marginLeft, 19);
  EXPECT_EQ(row.marginTop, 19);
  ASSERT_EQ(row.children.size(), 2u);
  EXPECT_TRUE(row.children[0].flow && row.children[1].flow);
  EXPECT_EQ(row.children[0].marginTop, 2);
  EXPECT_EQ(row.children[1].marginLeft, 13);
  EXPECT_EQ(row.children[1].plainText(), "Label");
  auto& detail = panel.children[2];
  EXPECT_TRUE(detail.flow);
  EXPECT_EQ(detail.marginLeft, 20);
  EXPECT_EQ(detail.marginTop, 16);
  EXPECT_EQ(detail.fixedHeight, 24);
  EXPECT_FALSE(detail.alignSelf);
}

CLI_TEST(PAGXHTMLD2CTest, PaintedArtboardKeepsOverlapAndExplicitPositioning) {
  for (std::string placement : {"x=\"22\"", "x=\"80\" data-stack-positioning=\"absolute\"",
                                "matrix=\"0,1,-1,0,110,12\"", "x=\"80\" z=\"5\""}) {
    auto doc = pagx::PAGXImporter::FromXML(
        R"(<pagx width="200" height="80">
      <Layer data-node-type="15" width="200" height="80">
        <Rectangle size="200,80" position="100,40"/><Fill color="#FFFFFF"/>
        <Stroke color="#333333" width="2" placement="foreground"/>
        <Layer id="first" x="10" y="12"><TextBox width="40" height="24"><Text text="A"/></TextBox></Layer>
        <Layer id="second" y="12" )" +
        placement + R"(><TextBox width="40" height="24"><Text text="B"/></TextBox></Layer>
      </Layer></pagx>)");
    ASSERT_TRUE(doc);
    doc->applyLayout();
    pagx::HTMLD2COptions options;
    Converter converter(*doc, options);
    pagx::HTMLD2CFrameReport report;
    auto page = converter.buildPage(converter.frames(nullptr).front(), report);
    ASSERT_FALSE(page.layout) << placement;
    ASSERT_EQ(page.children.size(), 4u);
    EXPECT_EQ(page.children[1].plainText(), "A");
    EXPECT_EQ(page.children[2].plainText(), "B");
    EXPECT_FALSE(page.children[1].flow || page.children[2].flow);
    EXPECT_FALSE(report.diagnostics.empty()) << placement;
  }
}

CLI_TEST(PAGXHTMLD2CTest, ClippedColumnKeepsPaintOrderWhenVisualRowsAreReversed) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="200" height="200">
    <Layer data-node-type="15" width="200" height="200" layout="vertical">
      <Layer id="window" width="120" height="140" scrollRect="-4,-6,128,152">
        <Rectangle size="120,140" position="60,70"/><Fill color="#FFFFFF"/>
        <Stroke color="#333333" width="4" align="outside" placement="foreground"/>
        <Layer id="top"><TextBox width="100" height="20"><Text text="Title"/></TextBox></Layer>
        <Layer id="bottom" width="120" height="24" y="116">
          <Rectangle size="120,24" position="60,12"/><Fill color="#EEEEEE"/>
          <BackgroundBlurStyle blurX="8" blurY="8"/>
        </Layer>
        <Layer id="content" y="20"><TextBox width="110" height="70"><Text text="Body"/></TextBox></Layer>
      </Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto page = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(page.children.size(), 1u);
  auto& panel = page.children.front();
  ASSERT_TRUE(panel.clip && panel.layout);
  EXPECT_EQ(panel.layout->gridRows, (std::vector<float>{26, 70, 50}));
  EXPECT_EQ(panel.box.width, 128);
  EXPECT_EQ(panel.box.height, 152);
  ASSERT_EQ(panel.children.size(), 5u);
  ASSERT_EQ(panel.children[1].sourceId, "top");
  ASSERT_EQ(panel.children[2].sourceId, "bottom");
  ASSERT_EQ(panel.children[3].sourceId, "content");
  EXPECT_EQ(panel.children[1].gridRow, 1u);
  EXPECT_EQ(panel.children[2].gridRow, 3u);
  EXPECT_EQ(panel.children[3].gridRow, 2u);
  EXPECT_EQ(panel.children[1].marginTop, 6);
  EXPECT_EQ(panel.children[2].marginTop, 26);
  EXPECT_EQ(panel.children[3].marginTop, 0);
  for (size_t i = 1; i <= 3; ++i) {
    EXPECT_TRUE(panel.children[i].flow);
    EXPECT_EQ(panel.children[i].marginLeft, 4);
  }
  EXPECT_FALSE(panel.children.front().flow || panel.children.back().flow);
  D2CNode outer;
  outer.box = {0, 0, 120, 140};
  outer.children.push_back(std::move(panel));
  Flowify(outer, false, report);
  EXPECT_FALSE(outer.children.front().staticAnchor);
  EXPECT_FALSE(outer.paddingTop);
}

CLI_TEST(PAGXHTMLD2CTest, ArtboardsPaintOwnContentAndSharedCompositionInOrder) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="300" height="100"><Resources>
    <Composition id="shared" width="100" height="30"><Layer data-node-type="13">
      <Text text="From composition"/><Fill color="#123456"/></Layer></Composition></Resources>
    <Layer name="Title board" data-node-type="15" width="100" height="80" x="80" alpha="0.5"
           composition="@shared"><Text text="Board title"/><Fill color="#BC2301"/>
      <Layer data-node-type="13" y="40"><Text text="Child label"/></Layer></Layer>
    <Layer name="Border board" data-node-type="15" width="100" height="80" x="180"
           composition="@shared"><Rectangle size="100,80"/><Fill color="#ABCDEF"/>
      <Stroke color="#112233" width="2" placement="foreground"/>
      <Layer data-node-type="13" y="40"><Text text="Other child"/></Layer></Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  auto frames = converter.frames(nullptr);
  ASSERT_EQ(frames.size(), 2u);
  pagx::HTMLD2CFrameReport report;
  auto title = converter.buildPage(frames[0], report);
  ASSERT_EQ(title.children.size(), 3u);
  EXPECT_EQ(title.opacity, 0.5f);
  EXPECT_EQ(title.children[0].plainText(), "Board title");
  EXPECT_EQ(title.children[0].opacity, 1.f);
  EXPECT_EQ(title.children[0].source, frames[0].layer);
  EXPECT_EQ(title.children[1].plainText(), "From composition");
  EXPECT_EQ(title.children[1].instances, std::vector<const pagx::Layer*>{frames[0].layer});
  EXPECT_EQ(title.children[2].plainText(), "Child label");
  auto border = converter.buildPage(frames[1], report);
  ASSERT_EQ(border.children.size(), 4u);
  EXPECT_EQ(border.children[0].paint.at("background"), "#ABCDEF");
  EXPECT_EQ(border.children[1].plainText(), "From composition");
  EXPECT_EQ(border.children[1].instances, std::vector<const pagx::Layer*>{frames[1].layer});
  EXPECT_EQ(border.children[2].plainText(), "Other child");
  EXPECT_TRUE(border.children[3].paint.count("box-shadow"));
  EXPECT_TRUE(border.paint.empty());
}

CLI_TEST(PAGXHTMLD2CTest, ArtboardImageSlotKeepsOtherLayerContent) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="100"><Resources>
    <Image id="image" source="hash:123456"/></Resources>
    <Layer name="Board" data-node-type="15" width="100" height="100">
      <Rectangle size="100,100"/><Fill><ImagePattern image="@image"/></Fill>
      <Layer data-node-type="13"><Text text="Caption"/><Fill color="#123456"/></Layer></Layer></pagx>)");
  ASSERT_TRUE(doc);
  pagx::HTMLExportRequest request;
  request.frameName = "Board";
  request.graphics = pagx::HTMLGraphicsMode::Handoff;
  auto html = pagx::HTMLExporter::ToHTML(*doc, ProjectPath::Absolute("test/out/BoardWithCaption"),
      pagx::HTMLOutputMode::FullDocument, request, nullptr, nullptr);
  EXPECT_NE(html.find(">Caption<"), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, NestedForegroundPainterDoesNotPaintAnUnrelatedTitle) {
  auto doc = pagx::PAGXImporter::FromXML(R"(<pagx width="100" height="80"><Resources>
    <Composition id="comp" width="100" height="30"><Layer data-node-type="13">
      <Text text="From comp"/><Fill color="#123456"/></Layer></Composition></Resources>
    <Layer data-node-type="15" name="Board" width="100" height="80" composition="@comp">
      <Text text="Title"/><Fill color="#BC2301"/><Group position="5,4"><Group>
        <Rectangle size="90,70"/><Stroke color="#112233" width="2" placement="foreground"/>
      </Group></Group><Layer y="50"><Text text="Child"/><Fill color="#123456"/></Layer>
    </Layer></pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions options;
  Converter converter(*doc, options);
  pagx::HTMLD2CFrameReport report;
  auto root = converter.buildPage(converter.frames(nullptr).front(), report);
  ASSERT_EQ(root.children.size(), 4u);
  EXPECT_EQ(root.children[0].plainText(), "Title");
  EXPECT_EQ(root.children[1].plainText(), "From comp");
  EXPECT_EQ(root.children[2].plainText(), "Child");
  const auto& border = root.children[3];
  EXPECT_TRUE(border.plainText().empty());
  EXPECT_EQ(border.box, (pagx::Rect{5, 4, 90, 70}));
  EXPECT_TRUE(border.paint.count("box-shadow"));
}

CLI_TEST(PAGXHTMLD2CTest, CompoundGeometryAndParentPainters) {
  auto doc = pagx::PAGXImporter::FromXML(
      R"(<pagx width="120" height="40">
    <Layer width="20" height="20" data-component-id="ring"><Rectangle size="20,20" position="10,10"/>
      <Ellipse size="10,10" position="10,10"/><MergePath mode="difference"/><Fill color="#112233"/></Layer>
    <Layer x="40" width="25" height="20" data-component-id="group"><Group position="10,0" alpha="0.5">
      <Rectangle size="8,8" position="4,4"/><Fill color="#FF0000"/></Group><Fill color="#00FF00"/></Layer>
    </pagx>)");
  ASSERT_TRUE(doc);
  doc->applyLayout();
  pagx::HTMLD2COptions opts;
  opts.svgIcons = true;
  Converter cv(*doc, opts);
  pagx::HTMLD2CFrameReport report;
  auto page = cv.buildPage(cv.frames(nullptr).front(), report);
  std::map<std::string, std::string> vectors;
  std::function<void(const D2CNode&)> visit = [&](const D2CNode& n) {
    if (n.svg) vectors[n.component] = n.svg->body;
    for (auto& c : n.children) visit(c);
  };
  visit(page);
  ASSERT_EQ(vectors.size(), 2u);
  const auto& ring = vectors.at("ring");
  EXPECT_NE(ring.find("<path "), std::string::npos);
  EXPECT_EQ(std::count(ring.begin(), ring.end(), 'M'), 2);
  const auto& group = vectors.at("group");
  EXPECT_NE(group.find("fill=\"#FF0000\""), std::string::npos);
  EXPECT_NE(group.find("fill=\"#00FF00\""), std::string::npos);
  EXPECT_NE(group.find("opacity=\"0.5\""), std::string::npos);
}

CLI_TEST(PAGXHTMLD2CTest, ExportDocumentScope) {
  namespace fs = std::filesystem;
  fs::path dir = ProjectPath::Absolute("test/out/D2CDocumentScope");
  fs::create_directories(dir);
  auto src = (dir / "design.pagx").string();
  auto dst = (dir / "page.html").string();
  std::ofstream(src) << R"(<pagx width="320" height="160">
    <Layer id="a" name="Board" data-node-type="15" width="100" height="80"
           matrix="1,0,0,1,18,12">
      <Rectangle size="100,80" position="50,40"/><Fill color="#112233"/>
      <Stroke color="#345678" align="outside"/>
      <DropShadowStyle offsetY="4" blurX="2" blurY="2" color="#000000"/>
      <Layer><Text text="First"/></Layer>
    </Layer>
    <Layer id="b" name="Other" data-node-type="15" width="120" height="60"
           matrix="1,0,0,1,180,12"><Layer><Text text="Second"/></Layer></Layer>
    </pagx>)";
  auto run = [&](const std::vector<std::string>& flags) {
    std::vector<std::string> args = {"export", "--input",       src,          "--output",
                                     dst,      "--html-report", "--html-fit", "none"};
    args.insert(args.end(), flags.begin(), flags.end());
    return CallRun(pagx::cli::RunExport, std::move(args));
  };
  {
    StreamCapture out(std::cout);
    ASSERT_EQ(run({"--html-profile", "d2c"}), 0);
    EXPECT_NE(out.str().find("selection=artboards"), std::string::npos);
    EXPECT_NE(out.str().find("frame=Board width=100 height=80"), std::string::npos);
    EXPECT_NE(out.str().find("frame=Other width=120 height=60"), std::string::npos);
  }
  {
    StreamCapture out(std::cout);
    ASSERT_EQ(run({"--html-profile", "d2c", "--html-document"}), 0);
    EXPECT_NE(out.str().find("selection=document"), std::string::npos);
    EXPECT_NE(out.str().find("frame=page width=320 height=160"), std::string::npos);
    EXPECT_EQ(out.str().find("frame=Board"), std::string::npos);
  }
  auto html = ReadTextFile(dst);
  EXPECT_NE(html.find("data-pagx-source-map"), std::string::npos);
  EXPECT_NE(html.find("First"), std::string::npos);
  EXPECT_NE(html.find("Second"), std::string::npos);
  EXPECT_NE(html.find("0 4px 4px"), std::string::npos);
  ASSERT_EQ(run({"--html-document", "--html-profile", "d2c"}), 0);
  EXPECT_EQ(ReadTextFile(dst), html);
  ASSERT_EQ(run({}), 0);
  auto fidelity = ReadTextFile(dst);
  ASSERT_EQ(run({"--html-document"}), 0);
  EXPECT_EQ(ReadTextFile(dst), fidelity);

  StreamCapture errors(std::cerr);
  EXPECT_NE(run({"--html-document", "--html-artboards"}), 0);
  EXPECT_NE(run({"--html-frame", "Board", "--html-document"}), 0);
  EXPECT_NE(run({"--html-document", "--html-frame-index", "1"}), 0);
  EXPECT_NE(run({"--format", "svg", "--html-document"}), 0);
  EXPECT_NE(errors.str().find("--html-document cannot be combined with --html-frame-index"),
            std::string::npos);
  EXPECT_EQ(ReadTextFile(dst), fidelity);
}

CLI_TEST(PAGXHTMLD2CTest, IsolatedResponsiveFragments) {
  namespace fs = std::filesystem;
  auto doc = pagx::PAGXImporter::FromXML(
      R"(<pagx width="375" height="100"><Layer name="Article" width="375" height="100" data-node-type="15" layout="vertical" gap="8">
    <Layer width="160" height="24" data-node-type="13"><TextBox width="160" lineHeight="24"><Group><Text text="Edit this text" fontSize="16"/><Fill color="#111111"/></Group></TextBox></Layer>
    <Layer width="160" height="20" data-node-type="13"><TextBox><Group><Text text="Next" fontSize="16"/><Fill color="#222222"/></Group></TextBox></Layer>
    <Layer name="Icon" width="20" height="20" data-component-id="icon"><Group><Rectangle size="16,16" position="8,8"/></Group><Group><Ellipse size="8,8" position="8,8"/></Group><MergePath mode="difference"/><Fill color="#000000"/></Layer></Layer></pagx>)");
  ASSERT_TRUE(doc);
  fs::path dir = ProjectPath::Absolute("test/out/D2CFragments");
  pagx::HTMLD2COptions opts;
  opts.svgIcons = true;
  pagx::HTMLD2CReport report;
  std::string error;
  auto fragment = [&](const char* id) {
    opts.scopeId = id;
    return pagx::HTMLExporter::ToD2CHTML(*doc, (dir / "assets").string(),
                                         pagx::HTMLOutputMode::Fragment, opts, &report, &error);
  };
  auto a = fragment("narrow");
  auto b = fragment("wide");
  ASSERT_FALSE(a.empty()) << error;
  ASSERT_FALSE(b.empty()) << error;
  ASSERT_EQ(report.frames.front().svgSymbols, 1u);
  EXPECT_NE(a.find("inarrow-"), std::string::npos);
  EXPECT_NE(b.find("iwide-"), std::string::npos);
  EXPECT_NE(a.find("Edit this text"), std::string::npos);
  auto automatic = fragment("");
  auto scope = automatic.find("data-pagx-d2c=\"");
  ASSERT_NE(scope, std::string::npos);
  scope += std::string("data-pagx-d2c=\"").size();
  auto id = automatic.substr(scope, automatic.find('"', scope) - scope);
  EXPECT_NE(automatic.find("<symbol id=\"" + id + "-i"), std::string::npos);
  EXPECT_NE(automatic.find("<use href=\"#" + id + "-i"), std::string::npos);
  std::ofstream(dir / "pair.html")
      << "<!doctype html><meta charset=utf-8><style>html{font-size:19px}body{margin:0}</style><p "
         "id=host>Host</p><div style='width:240px'>"
      << a << "</div><div style='width:375px'>" << b << "</div>";
}
}  // namespace pag
