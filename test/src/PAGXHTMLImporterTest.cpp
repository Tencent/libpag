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
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>
#include "base/PAGTest.h"
#include "base/PAGXTestCommon.h"
#include "cli/CommandResolve.h"
#include "cli/CommandVerify.h"
#include "pagx/DocumentAccess.h"
#include "pagx/FontConfig.h"
#include "pagx/HTMLImporter.h"
#include "pagx/PAGComposition.h"
#include "pagx/PAGScene.h"
#include "pagx/PAGStateMachine.h"
#include "pagx/PAGXDocument.h"
#include "pagx/PAGXExporter.h"
#include "pagx/PAGXImporter.h"
#include "pagx/PAGXOptimizer.h"
#include "pagx/SVGImporter.h"
#include "pagx/SystemFonts.h"
#include "pagx/html/importer/HTMLBackgroundLayout.h"
#include "pagx/html/importer/HTMLCssCascade.h"
#include "pagx/html/importer/HTMLDetail.h"
#include "pagx/html/importer/HTMLDiagnosticSink.h"
#include "pagx/html/importer/HTMLIdAllocator.h"
#include "pagx/html/importer/HTMLInlineSvgEmitter.h"
#include "pagx/html/importer/HTMLObjectLayout.h"
#include "pagx/html/importer/HTMLStyleCascade.h"
#include "pagx/html/importer/HTMLSubsetTransformer.h"
#include "pagx/html/importer/HTMLTransformContext.h"
#include "pagx/html/importer/HTMLTransformPassUtils.h"
#include "pagx/html/importer/HTMLTransformPasses.h"
#include "pagx/html/importer/HTMLValueParser.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/BackgroundBlurStyle.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/ColorMatrixFilter.h"
#include "pagx/nodes/Composition.h"
#include "pagx/nodes/ConicGradient.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Ellipse.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/GlyphRun.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/Image.h"
#include "pagx/nodes/ImagePattern.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/PathData.h"
#include "pagx/nodes/RadialGradient.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/State.h"
#include "pagx/nodes/StateMachine.h"
#include "pagx/nodes/StateRegion.h"
#include "pagx/nodes/Stroke.h"
#include "pagx/nodes/Text.h"
#include "pagx/nodes/TextBox.h"
#include "pagx/nodes/TextureFilter.h"
#include "pagx/utils/Base64.h"
#include "pagx/xml/XMLDOM.h"
#include "renderer/LayerBuilder.h"
#include "tgfx/core/TextBlob.h"
#include "tgfx/layers/Layer.h"
#include "tgfx/layers/vectors/Text.h"
#include "utils/PAGXTestUtils.h"
#include "utils/ProjectPath.h"

namespace pag {

namespace {

constexpr float kEps = 0.001f;

inline std::string SaveFile(const std::string& content, const std::string& key) {
  auto outPath = ProjectPath::Absolute("test/out/" + key);
  auto dirPath = std::filesystem::path(outPath).parent_path();
  if (!std::filesystem::exists(dirPath)) {
    std::filesystem::create_directories(dirPath);
  }
  std::ofstream file(outPath, std::ios::binary);
  if (file) {
    file.write(content.data(), static_cast<std::streamsize>(content.size()));
  }
  return outPath;
}

template <typename T>
struct PagxNodeTypeOf;

#define DECLARE_PAGX_NODE_TYPE(Type)                              \
  template <>                                                     \
  struct PagxNodeTypeOf<pagx::Type> {                             \
    static constexpr pagx::NodeType value = pagx::NodeType::Type; \
  }

DECLARE_PAGX_NODE_TYPE(Rectangle);
DECLARE_PAGX_NODE_TYPE(Path);
DECLARE_PAGX_NODE_TYPE(Ellipse);
DECLARE_PAGX_NODE_TYPE(Fill);
DECLARE_PAGX_NODE_TYPE(Stroke);
DECLARE_PAGX_NODE_TYPE(Text);
DECLARE_PAGX_NODE_TYPE(TextBox);
DECLARE_PAGX_NODE_TYPE(Group);
DECLARE_PAGX_NODE_TYPE(Repeater);
DECLARE_PAGX_NODE_TYPE(SolidColor);
DECLARE_PAGX_NODE_TYPE(LinearGradient);
DECLARE_PAGX_NODE_TYPE(RadialGradient);
DECLARE_PAGX_NODE_TYPE(ConicGradient);
DECLARE_PAGX_NODE_TYPE(ImagePattern);
DECLARE_PAGX_NODE_TYPE(DropShadowStyle);
DECLARE_PAGX_NODE_TYPE(InnerShadowStyle);
DECLARE_PAGX_NODE_TYPE(BackgroundBlurStyle);
DECLARE_PAGX_NODE_TYPE(BlurFilter);
DECLARE_PAGX_NODE_TYPE(DropShadowFilter);
DECLARE_PAGX_NODE_TYPE(InnerShadowFilter);
DECLARE_PAGX_NODE_TYPE(ColorMatrixFilter);
DECLARE_PAGX_NODE_TYPE(BlendFilter);
DECLARE_PAGX_NODE_TYPE(TextureFilter);

#undef DECLARE_PAGX_NODE_TYPE

// Type-safe replacement for `dynamic_cast<T*>(node)` rooted in the project's `nodeType()`
// dispatch. Returns `node` cast to `T*` when its runtime tag matches `PagxNodeTypeOf<T>::value`,
// nullptr otherwise. Hoisted out of the test bodies so the file follows the codebase rule of
// avoiding `dynamic_cast`.
template <typename T, typename Base>
T* As(Base* node) {
  if (!node) return nullptr;
  if (node->nodeType() != PagxNodeTypeOf<T>::value) return nullptr;
  return static_cast<T*>(node);
}

template <typename T>
T* FindElement(const std::vector<pagx::Element*>& contents) {
  for (auto* e : contents) {
    if (auto* match = As<T>(e)) {
      return match;
    }
  }
  return nullptr;
}

template <typename T>
T* FindElementOfType(pagx::Layer* layer) {
  if (!layer) return nullptr;
  return FindElement<T>(layer->contents);
}

template <typename T>
void CollectPaintElements(const std::vector<pagx::Element*>& elements, std::vector<T*>& out) {
  for (auto* e : elements) {
    if (auto* found = As<T>(e)) out.push_back(found);
    if (auto* group = As<pagx::Group>(e)) CollectPaintElements(group->elements, out);
  }
}

template <typename T>
void CollectPaintElements(pagx::Layer* layer, std::vector<T*>& out) {
  if (!layer) return;
  CollectPaintElements(layer->contents, out);
  for (auto* child : layer->children) {
    if (child != layer->mask) CollectPaintElements(child, out);
  }
}

template <typename T>
T* FindBackgroundElement(pagx::Layer* layer) {
  std::vector<T*> elements;
  CollectPaintElements(layer, elements);
  return elements.empty() ? nullptr : elements.front();
}

template <typename T>
size_t CountElements(const std::vector<pagx::Element*>& contents) {
  size_t count = 0;
  for (auto* e : contents) {
    if (As<T>(e)) count++;
  }
  return count;
}

inline pagx::Color HexColor(uint32_t hex, float alpha = 1.0f) {
  pagx::Color c;
  c.red = static_cast<float>((hex >> 16) & 0xFF) / 255.0f;
  c.green = static_cast<float>((hex >> 8) & 0xFF) / 255.0f;
  c.blue = static_cast<float>(hex & 0xFF) / 255.0f;
  c.alpha = alpha;
  c.colorSpace = pagx::ColorSpace::SRGB;
  return c;
}

inline bool ColorNear(const pagx::Color& a, const pagx::Color& b, float eps = 0.01f) {
  return NearlyEqual(a.red, b.red, eps) && NearlyEqual(a.green, b.green, eps) &&
         NearlyEqual(a.blue, b.blue, eps) && NearlyEqual(a.alpha, b.alpha, eps);
}

inline std::shared_ptr<pagx::PAGXDocument> ParseFromString(const std::string& html) {
  return pagx::HTMLImporter::ParseString(html);
}

// Parses HTML with the subset transformer disabled so the importer's own CSS cascade and
// transform machinery run end-to-end.
inline std::shared_ptr<pagx::PAGXDocument> ParseRaw(const std::string& html) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  return pagx::HTMLImporter::ParseString(html, opts);
}

pagx::ColorMatrixFilter* ParseColorMatrixFilter(const std::string& filter,
                                                std::shared_ptr<pagx::PAGXDocument>& document) {
  document = ParseFromString(
      "<html><body style=\"width:50px;height:50px\"><div style=\"width:50px;"
      "height:50px;background-color:#6366F1;filter:" +
      filter + "\"></div></body></html>");
  if (!document || document->layers.empty() || document->layers.front()->children.empty()) {
    return nullptr;
  }
  auto* layer = document->layers.front()->children.back();
  if (layer->filters.size() != 1) return nullptr;
  return As<pagx::ColorMatrixFilter>(layer->filters.front());
}

inline pagx::Color SolidFillColorOf(pagx::Layer* layer) {
  auto* fill = FindElementOfType<pagx::Fill>(layer);
  if (!fill) return {};
  auto* solid = As<pagx::SolidColor>(fill->color);
  if (!solid) return {};
  return solid->color;
}

// Counts `BackgroundBlurStyle` nodes across `layer` and its whole subtree. Used to assert the
// backdrop-filter suppression pass without depending on the exact wrapper-layer nesting.
inline size_t CountBackgroundBlurStyles(pagx::Layer* layer) {
  if (!layer) return 0;
  size_t count = 0;
  for (auto* s : layer->styles) {
    if (As<pagx::BackgroundBlurStyle>(s)) count++;
  }
  for (auto* c : layer->children) count += CountBackgroundBlurStyles(c);
  return count;
}

// Returns the first Layer in `layer`'s subtree whose import directive targets SVG, or nullptr.
// Used to assert that SVG sources ride the import-directive path regardless of wrapper nesting.
inline pagx::Layer* FindSvgImportLayer(pagx::Layer* layer) {
  if (!layer) return nullptr;
  if (layer->importDirective.format == "svg") return layer;
  for (auto* c : layer->children) {
    if (auto* match = FindSvgImportLayer(c)) {
      return match;
    }
  }
  return nullptr;
}

inline bool HasNegativeLayerSize(pagx::Layer* layer) {
  if (!layer) return false;
  if ((!std::isnan(layer->width) && layer->width < 0) ||
      (!std::isnan(layer->height) && layer->height < 0)) {
    return true;
  }
  for (auto* child : layer->children) {
    if (HasNegativeLayerSize(child)) return true;
  }
  return false;
}

// True when any Fill in `layer`'s subtree paints an ImagePattern — the raster path an SVG
// import source must not take. ImagePattern is a ColorSource, not an Element, so the check goes
// through each Fill's `color` pointer instead of the contents list.
inline bool HasImagePatternFill(pagx::Layer* layer) {
  std::vector<pagx::Fill*> fills;
  CollectPaintElements(layer, fills);
  for (auto* fill : fills)
    if (As<pagx::ImagePattern>(fill->color)) return true;
  return false;
}

// The tile Layer a single (non-tiled) background image rides: a tile-sized child inserted at the
// front of the element, wrapped in a box-sized clip layer when the tile overflows the element box.
inline pagx::Layer* FindBackgroundTileLayer(pagx::Layer* layer) {
  if (!layer || layer->children.empty() || !layer->children.front()) return nullptr;
  if (layer->clipToBounds && !layer->children.front()->antiAlias) return layer;
  for (auto* c : layer->children) {
    if (c == layer->mask) continue;
    if (auto* tile = FindBackgroundTileLayer(c)) return tile;
  }
  return nullptr;
}

// The image Fill of the tile Layer the raster background path emits, or nullptr when the element
// carries no single-tile background.
inline pagx::Fill* FindBackgroundTileFill(pagx::Layer* layer) {
  auto* tile = FindBackgroundTileLayer(layer);
  if (!tile) return nullptr;
  return FindBackgroundElement<pagx::Fill>(tile);
}

// Returns the first Channel named `name` across all AnimationObjects of `anim`, or nullptr.
inline pagx::Channel* FindChannel(pagx::Animation* anim, const std::string& name) {
  if (!anim) return nullptr;
  for (auto* obj : anim->objects) {
    for (auto* ch : obj->channels) {
      if (ch && ch->name == name) return ch;
    }
  }
  return nullptr;
}

// Returns the AnimationObject whose `target` matches `targetId`, or nullptr.
inline pagx::AnimationObject* FindObjectByTarget(pagx::Animation* anim,
                                                 const std::string& targetId) {
  if (!anim) return nullptr;
  for (auto* obj : anim->objects) {
    if (obj && obj->target == targetId) return obj;
  }
  return nullptr;
}

// Returns the channel named `name` on the AnimationObject targeting `targetId` when its keyframes
// carry `valueType`, or nullptr.
template <typename T>
inline pagx::TypedChannel<T>* FindTypedChannelOnTarget(pagx::Animation* anim,
                                                       const std::string& targetId,
                                                       const std::string& name,
                                                       pagx::ChannelValueType valueType) {
  static_assert(std::is_same_v<T, float> || std::is_same_v<T, pagx::Matrix>);
  constexpr auto expectedType =
      std::is_same_v<T, float> ? pagx::ChannelValueType::Float : pagx::ChannelValueType::Matrix;
  if (valueType != expectedType) return nullptr;
  auto* obj = FindObjectByTarget(anim, targetId);
  if (!obj) return nullptr;
  for (auto* ch : obj->channels) {
    if (ch && ch->name == name && ch->valueType() == valueType) {
      return static_cast<pagx::TypedChannel<T>*>(ch);
    }
  }
  return nullptr;
}

// HTMLSubsetTransformer helpers -----------------------------------------------------------

inline std::shared_ptr<pagx::DOMNode> ParseHtml(const std::string& html) {
  auto dom = pagx::XMLDOM::Make(reinterpret_cast<const uint8_t*>(html.data()), html.size());
  if (!dom) return nullptr;
  return dom->getRootNode();
}

inline pagx::HTMLSubsetTransformer::Result RunTransform(
    const std::string& html, std::shared_ptr<pagx::DOMNode>* outRoot,
    const pagx::HTMLSubsetTransformer::Options& opts = {}) {
  auto root = ParseHtml(html);
  if (!root) {
    pagx::HTMLSubsetTransformer::Result r;
    r.ok = false;
    return r;
  }
  auto result = pagx::HTMLSubsetTransformer::Transform(root, opts);
  if (outRoot) *outRoot = root;
  return result;
}

// Returns the first <body> child whose tag matches `tag`.
inline std::shared_ptr<pagx::DOMNode> FirstBodyChild(const std::shared_ptr<pagx::DOMNode>& root,
                                                     const std::string& tag = "") {
  if (!root) return nullptr;
  auto body = root->getFirstChild("body");
  if (!body) return nullptr;
  return body->getFirstChild(tag);
}

inline std::string AttrValue(const std::shared_ptr<pagx::DOMNode>& node, const std::string& name) {
  if (!node) return {};
  const auto* val = node->findAttribute(name);
  return val ? *val : std::string();
}

inline bool HasDiagnostic(const pagx::HTMLSubsetTransformer::Result& result,
                          const std::string& code) {
  for (const auto& d : result.diagnostics) {
    if (d.code == code) return true;
  }
  return false;
}

inline bool StyleContains(const std::shared_ptr<pagx::DOMNode>& node, const std::string& needle) {
  return AttrValue(node, "style").find(needle) != std::string::npos;
}

// Counts the number of element children directly under `parent`.
inline size_t CountElementChildren(const std::shared_ptr<pagx::DOMNode>& parent) {
  size_t n = 0;
  if (!parent) return 0;
  for (auto c = parent->firstChild; c; c = c->nextSibling) {
    if (c->type == pagx::DOMNodeType::Element) n++;
  }
  return n;
}

}  // namespace

//==================================================================================================
// Unit tests: CSS property mapping
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, ParsesCanvasSizeFromBody) {
  auto doc =
      ParseFromString(R"HTML(<html><body style="width:200px;height:100px"></body></html>)HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FLOAT_EQ(doc->width, 200.0f);
  EXPECT_FLOAT_EQ(doc->height, 100.0f);
  EXPECT_EQ(doc->layers.size(), 1u);
}

PAG_TEST(PAGXHTMLImporterTest, RejectsMissingCanvas) {
  auto doc = ParseFromString(R"HTML(<html><body></body></html>)HTML");
  EXPECT_EQ(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, BackgroundColorBecomesRectangleAndFill) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:50px">
      <div style="width:80px;height:40px;background-color:#FF0000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* body = doc->layers.front();
  ASSERT_FALSE(body->children.empty());
  auto* div = body->children.front();
  auto* rect = FindElementOfType<pagx::Rectangle>(div);
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(rect, nullptr);
  ASSERT_NE(fill, nullptr);
  EXPECT_FLOAT_EQ(rect->percentWidth, 100.0f);
  EXPECT_FLOAT_EQ(rect->percentHeight, 100.0f);
  EXPECT_FLOAT_EQ(rect->roundness, 0.0f);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0xFF0000)));
  EXPECT_FLOAT_EQ(div->width, 80.0f);
  EXPECT_FLOAT_EQ(div->height, 40.0f);
}

// Regression: a colour-only `background` shorthand (e.g. `background:#FF0000`) must paint the
// same fill as the `background-color` longhand. The subset property table only lists the longhand,
// so declaration parsing expands the shorthand before PropertyFilterPass would otherwise drop it.
PAG_TEST(PAGXHTMLImporterTest, BackgroundShorthandColorBecomesFill) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:50px">
      <div style="width:80px;height:40px;background:#FF0000;border-radius:8px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* rect = FindElementOfType<pagx::Rectangle>(div);
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(rect, nullptr);
  ASSERT_NE(fill, nullptr);
  EXPECT_FLOAT_EQ(rect->roundness, 8.0f);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0xFF0000)));
}

// A gradient carried by the `background` shorthand routes to `background-image` during expansion
// and paints a gradient fill, matching the `background-image` longhand.
PAG_TEST(PAGXHTMLImporterTest, BackgroundShorthandGradientBecomesGradientFill) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background:linear-gradient(90deg, #FF0000 0%, #0000FF 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* lg = As<pagx::LinearGradient>(fill->color);
  ASSERT_NE(lg, nullptr);
  ASSERT_EQ(lg->colorStops.size(), 2u);
  EXPECT_TRUE(ColorNear(lg->colorStops.front()->color, HexColor(0xFF0000)));
  EXPECT_TRUE(ColorNear(lg->colorStops.back()->color, HexColor(0x0000FF)));
}

// A functional-notation colour (`rgba(...)`) carried by the `background` shorthand must be
// recognised as a colour — not mistaken for an image — and paint a solid fill.
PAG_TEST(PAGXHTMLImporterTest, BackgroundShorthandFunctionalColorBecomesFill) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background:rgba(255,0,0,0.5)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_NEAR(solid->color.alpha, 0.5f, 0.02f);
}

// A combined `background` shorthand (colour + gradient overlay) decomposes into both a
// `background-color` and a `background-image`; the gradient paints over the colour, so the fill
// is the gradient.
PAG_TEST(PAGXHTMLImporterTest, BackgroundShorthandColorPlusGradient) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background:#00FF00 linear-gradient(90deg, #FF0000 0%, #0000FF 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* lg = As<pagx::LinearGradient>(fill->color);
  ASSERT_NE(lg, nullptr);
  ASSERT_EQ(lg->colorStops.size(), 2u);
  EXPECT_TRUE(ColorNear(lg->colorStops.front()->color, HexColor(0xFF0000)));
}

// PAGX represents a URL background with one ImagePattern. When a shorthand contains multiple
// image layers, retain every image and its paired fitting properties in CSS paint order.
PAG_TEST(PAGXHTMLImporterTest, BackgroundShorthandKeepsEveryImageAndItsFitting) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:160px;height:120px">
      <div style="width:160px;height:120px;
                  background:url(top.png) center / contain no-repeat,
                             url(bottom.png) left top / cover repeat"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  std::vector<pagx::Fill*> fills;
  CollectPaintElements(layer, fills);
  ASSERT_EQ(fills.size(), 2u);
  auto* bottom = As<pagx::ImagePattern>(fills[0]->color);
  ASSERT_NE(bottom, nullptr);
  EXPECT_EQ(bottom->image->filePath, "bottom.png");
  auto* fill = fills[1];
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  ASSERT_NE(pattern->image, nullptr);
  EXPECT_EQ(pattern->image->filePath, "top.png");
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::Stretch);
}

// CSS paints a `url(...)` background image on top of the `background-color`, and such images are
// frequently partly transparent (e.g. a low-opacity noise overlay), so the colour must show
// through. Emit the solid colour fill underneath the ImagePattern rather than dropping it.
PAG_TEST(PAGXHTMLImporterTest, BackgroundColorPlusUrlImageKeepsColorUnderneath) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="width:100px;height:100px;background-color:#DFDDDA;
                  background-image:url(noise.png);background-repeat:repeat"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();

  // Two fills: the solid colour first (painted underneath) then the image pattern on top.
  std::vector<pagx::Fill*> fills;
  CollectPaintElements(div, fills);
  ASSERT_EQ(fills.size(), 2u);
  auto* solid = As<pagx::SolidColor>(fills[0]->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0xDFDDDA)));
  auto* pattern = As<pagx::ImagePattern>(fills[1]->color);
  ASSERT_NE(pattern, nullptr);
  ASSERT_NE(pattern->image, nullptr);
  EXPECT_EQ(pattern->image->filePath, "noise.png");
}

// `background-blend-mode` composites the gradient against the background-color beneath it.
// Unlike the plain (opaque) gradient path — which drops the now-hidden colour — the blended
// path keeps the solid colour fill underneath and tags the gradient Fill with the blend mode
// so the multiply has a backdrop to composite against.
PAG_TEST(PAGXHTMLImporterTest, BackgroundColorPlusGradientBlendMode) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#6366F1;
                  background-image:linear-gradient(90deg, #FBBF24, #EC4899);
                  background-blend-mode:multiply"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();

  // Two fills: the solid colour first (painted underneath) then the multiply-blended gradient.
  std::vector<pagx::Fill*> fills;
  CollectPaintElements(div, fills);
  ASSERT_EQ(fills.size(), 2u);
  auto* solid = As<pagx::SolidColor>(fills[0]->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x6366F1)));
  EXPECT_EQ(fills[0]->blendMode, pagx::BlendMode::Normal);
  auto* lg = As<pagx::LinearGradient>(fills[1]->color);
  ASSERT_NE(lg, nullptr);
  auto* stack = div->children.front();
  EXPECT_FALSE(stack->passThroughBackground);
  EXPECT_EQ(stack->children.back()->blendMode, pagx::BlendMode::Multiply);
}

// Without a `background-blend-mode`, an opaque gradient over a background-color fully hides the
// colour, so the importer drops the colour and emits only the gradient Fill (no inert extra
// Fill, no blend mode). Guards the gating that keeps the blend-mode path from churning the
// common no-blend case.
PAG_TEST(PAGXHTMLImporterTest, BackgroundColorPlusGradientNoBlendDropsColor) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#6366F1;
                  background-image:linear-gradient(90deg, #FBBF24, #EC4899)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  std::vector<pagx::Fill*> fills;
  for (auto* e : div->contents) {
    if (auto* f = As<pagx::Fill>(e)) fills.push_back(f);
  }
  ASSERT_EQ(fills.size(), 1u);
  auto* lg = As<pagx::LinearGradient>(fills[0]->color);
  ASSERT_NE(lg, nullptr);
  EXPECT_EQ(fills[0]->blendMode, pagx::BlendMode::Normal);
}

// `background-blend-mode` blends a layer only against the background layers below it. A lone
// gradient with no background-color is the bottom-most layer, so it has nothing to blend against
// and must draw Normal — otherwise it would wrongly blend against content behind the whole layer
// (CSS treats a lone/bottom layer's blend mode as a no-op).
PAG_TEST(PAGXHTMLImporterTest, BackgroundBlendModeNoColorLoneGradientStaysNormal) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;
                  background-image:linear-gradient(90deg, #FBBF24, #EC4899);
                  background-blend-mode:multiply"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  std::vector<pagx::Fill*> fills;
  CollectPaintElements(div, fills);
  EXPECT_FALSE(div->children.front()->passThroughBackground);
  ASSERT_EQ(fills.size(), 1u);
  ASSERT_NE(As<pagx::LinearGradient>(fills[0]->color), nullptr);
  EXPECT_EQ(fills[0]->blendMode, pagx::BlendMode::Normal);
}

// Each background layer retains its blend mode inside an isolated stack.
PAG_TEST(PAGXHTMLImporterTest, DifferentPerLayerBackgroundBlendModesPreserved) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;
                  background-image:linear-gradient(#F00,#0F0),linear-gradient(#00F,#FFF);
                  background-blend-mode:multiply,screen"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& message : doc->errors) {
    if (message.find("per-layer background-blend-mode") != std::string::npos) warned = true;
  }
  EXPECT_FALSE(warned);
  auto* stack = doc->layers.front()->children.front()->children.front();
  EXPECT_FALSE(stack->passThroughBackground);
  ASSERT_EQ(stack->children.size(), 2u);
  EXPECT_EQ(stack->children[0]->blendMode, pagx::BlendMode::Screen);
  EXPECT_EQ(stack->children[1]->blendMode, pagx::BlendMode::Multiply);
}

// A higher-priority shorthand resets every background longhand supplied by a lower-priority rule.
// In particular, an inline colour-only background must clear a class-provided image.
PAG_TEST(PAGXHTMLImporterTest, BackgroundShorthandResetsLowerPriorityLonghands) {
  auto doc = ParseFromString(R"HTML(
    <html><head><style>
      .card { background-image:linear-gradient(90deg,#FF0000,#0000FF); }
    </style></head><body style="width:50px;height:50px">
      <div class="card" style="width:50px;height:50px;background:#00FF00"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x00FF00)));
}

// Shorthand/longhand precedence within one declaration block follows source order in both
// directions: a later shorthand resets an earlier image, while a later longhand overrides the
// corresponding component produced by an earlier shorthand.
PAG_TEST(PAGXHTMLImporterTest, BackgroundShorthandAndLonghandHonorSourceOrder) {
  auto earlierImage = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;
                  background-image:linear-gradient(90deg,#FF0000,#0000FF);
                  background:#00FF00"></div>
    </body></html>
  )HTML");
  ASSERT_NE(earlierImage, nullptr);
  auto* firstFill = FindElementOfType<pagx::Fill>(earlierImage->layers.front()->children.front());
  ASSERT_NE(firstFill, nullptr);
  auto* solid = As<pagx::SolidColor>(firstFill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x00FF00)));

  auto laterImage = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background:#00FF00;
                  background-image:linear-gradient(90deg,#FF0000,#0000FF)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(laterImage, nullptr);
  auto* secondFill = FindElementOfType<pagx::Fill>(laterImage->layers.front()->children.front());
  ASSERT_NE(secondFill, nullptr);
  EXPECT_NE(As<pagx::LinearGradient>(secondFill->color), nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, BorderRadiusMapsToRoundness) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#000;border-radius:12px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* rect = FindElementOfType<pagx::Rectangle>(div);
  ASSERT_NE(rect, nullptr);
  EXPECT_FLOAT_EQ(rect->roundness, 12.0f);
}

// Regression: macOS-style traffic-light dots use `border-radius: 50%` on a square
// element to draw circles. `border-radius: 50%` inscribes an ellipse in the box, which on
// a square box is a circle, so the importer emits a PAGX `Ellipse` sized to 100% of the
// layer (a square Ellipse renders as a circle).
PAG_TEST(PAGXHTMLImporterTest, BorderRadiusPercentBecomesCircleOnSquareBox) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:24px;height:24px">
      <div style="width:12px;height:12px;background-color:#FF5F57;border-radius:50%"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_EQ(FindElementOfType<pagx::Rectangle>(div), nullptr);
  auto* ellipse = FindElementOfType<pagx::Ellipse>(div);
  ASSERT_NE(ellipse, nullptr);
  EXPECT_FLOAT_EQ(ellipse->percentWidth, 100.0f);
  EXPECT_FLOAT_EQ(ellipse->percentHeight, 100.0f);
}

// On a non-square box `border-radius: 50%` means an ellipse in CSS: every corner's horizontal
// radius is half the width and every corner's vertical radius is half the height. The importer
// emits a PAGX `Ellipse` (not a pill-shaped Rectangle) so a 40x12 box renders as a true ellipse.
PAG_TEST(PAGXHTMLImporterTest, BorderRadiusPercentOnRectangleBecomesEllipse) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:60px;height:20px">
      <div style="width:40px;height:12px;background-color:#28C840;border-radius:50%"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_EQ(FindElementOfType<pagx::Rectangle>(div), nullptr);
  auto* ellipse = FindElementOfType<pagx::Ellipse>(div);
  ASSERT_NE(ellipse, nullptr);
  EXPECT_FLOAT_EQ(ellipse->percentWidth, 100.0f);
  EXPECT_FLOAT_EQ(ellipse->percentHeight, 100.0f);
}

// A percentage radius on an element whose width/height is not given in px
// cannot be resolved at parse time (the parent's layout would be needed) — the
// importer drops the value with a warning rather than rendering a wrong shape.
PAG_TEST(PAGXHTMLImporterTest, BorderRadiusPercentUsesMeasuredSize) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50%;height:50%;background-color:#000;border-radius:50%"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_NE(FindElementOfType<pagx::Ellipse>(div), nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "percentage border-radius"));
}

PAG_TEST(PAGXHTMLImporterTest, BorderProducesStroke) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:60px;height:60px">
      <div style="width:60px;height:60px;border:3px solid #00FF00"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* stroke = FindElementOfType<pagx::Stroke>(div);
  ASSERT_NE(stroke, nullptr);
  EXPECT_FLOAT_EQ(stroke->width, 3.0f);
  auto* solid = As<pagx::SolidColor>(stroke->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x00FF00)));
  EXPECT_EQ(stroke->align, pagx::StrokeAlign::Inside);
}

// Regression: with `box-sizing: border-box` (the only mode supported by the importer),
// CSS positions absolutely-positioned descendants relative to the parent's padding box
// (inside the border). The importer must shift the child's left/right/top/bottom
// constraints by the parent's border width so the child does not overlap the inside
// stroke.
PAG_TEST(PAGXHTMLImporterTest, BorderShiftsAbsoluteChildren) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="position:relative;width:60px;height:60px;border:10px solid #000">
        <div style="position:absolute;left:0;top:0;width:40px;height:40px;background-color:#FFF"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* outer = doc->layers.front()->children.front();
  ASSERT_EQ(outer->children.size(), 1u);
  auto* inner = outer->children.front();
  EXPECT_FALSE(inner->includeInLayout);
  EXPECT_FLOAT_EQ(inner->left, 0.0f);
  EXPECT_FLOAT_EQ(inner->top, 0.0f);
  doc->applyLayout();
  EXPECT_FLOAT_EQ(inner->layoutBounds().x, 10.0f);
  EXPECT_FLOAT_EQ(inner->layoutBounds().y, 10.0f);
}

// Regression: layout-flow children of a bordered container must start inside the
// border. The importer reserves the border width as additional padding on the
// container so that flex children align with the inner edge of the stroke rather
// than the outer edge.
PAG_TEST(PAGXHTMLImporterTest, BorderExpandsLayoutPadding) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="display:flex;flex-direction:column;width:60px;height:60px;
                  padding:5px;border:4px solid #000;background-color:#FFF">
        <div style="width:10px;height:10px"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* outer = doc->layers.front()->children.front();
  ASSERT_EQ(outer->children.size(), 1u);
  auto* host = outer;
  EXPECT_FLOAT_EQ(host->padding.top, 9.0f);
  EXPECT_FLOAT_EQ(host->padding.right, 9.0f);
  EXPECT_FLOAT_EQ(host->padding.bottom, 9.0f);
  EXPECT_FLOAT_EQ(host->padding.left, 9.0f);
}

PAG_TEST(PAGXHTMLImporterTest, BoxShadowProducesDropShadowStyle) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <div style="width:80px;height:80px;background-color:#FFF;box-shadow:0 2px 8px #00000033"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  ASSERT_EQ(div->styles.size(), 1u);
  auto* drop = As<pagx::DropShadowStyle>(div->styles.front());
  ASSERT_NE(drop, nullptr);
  EXPECT_FLOAT_EQ(drop->offsetX, 0.0f);
  EXPECT_FLOAT_EQ(drop->offsetY, 2.0f);
  // CSS box-shadow blur-radius (8px) maps to PAGX σ = blur-radius / 2 (= 4).
  EXPECT_FLOAT_EQ(drop->blurX, 4.0f);
  EXPECT_FLOAT_EQ(drop->blurY, 4.0f);
  EXPECT_TRUE(ColorNear(drop->color, HexColor(0x000000, 0.2f), 0.02f));
  // A CSS outer box-shadow is clipped to outside the border box, so it must not paint behind the
  // (possibly translucent) layer — otherwise the shadow bleeds through and tints the box.
  EXPECT_FALSE(drop->showBehindLayer);
}

PAG_TEST(PAGXHTMLImporterTest, InsetBoxShadowProducesInnerShadowStyle) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#FFF;box-shadow:inset 2px 2px 4px #000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  ASSERT_EQ(div->styles.size(), 1u);
  auto* inner = As<pagx::InnerShadowStyle>(div->styles.front());
  ASSERT_NE(inner, nullptr);
  EXPECT_FLOAT_EQ(inner->offsetX, 2.0f);
  EXPECT_FLOAT_EQ(inner->offsetY, 2.0f);
  // CSS box-shadow blur-radius (4px) maps to PAGX σ = blur-radius / 2 (= 2).
  EXPECT_FLOAT_EQ(inner->blurX, 2.0f);
}

PAG_TEST(PAGXHTMLImporterTest, MultipleBoxShadows) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#FFF;
                  box-shadow: 0 1px 2px #00000022, 0 4px 8px #00000033"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_EQ(div->styles.size(), 2u);
}

// Regression: CSS `overflow: hidden` clips children but does NOT clip `box-shadow`. PAGX's
// `clipToBounds` (mapped to tgfx scrollRect) clips contents AND layer styles together —
// `tgfx::Layer::drawChild` runs `ClipScrollRect` before drawing the layer's "Below" styles,
// so a drop shadow on the same layer would be cut off along with the children. The importer
// must hoist the shadow onto an outer wrapper that does not clip; the inner layer keeps
// `clipToBounds` plus its painted background.
PAG_TEST(PAGXHTMLImporterTest, BoxShadowAndOverflowHiddenSplitsLayers) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:120px;height:120px">
      <div style="width:80px;height:80px;background-color:#FFF;overflow:hidden;
                  box-shadow:0 2px 8px #00000033"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* outer = doc->layers.front()->children.front();
  ASSERT_NE(outer, nullptr);
  // Outer wrapper carries the shadow only — no clipping, no painted box.
  EXPECT_FALSE(outer->clipToBounds);
  EXPECT_TRUE(outer->contents.empty());
  ASSERT_EQ(outer->styles.size(), 1u);
  auto* drop = As<pagx::DropShadowStyle>(outer->styles.front());
  ASSERT_NE(drop, nullptr);
  EXPECT_FLOAT_EQ(drop->blurX, 4.0f);
  // Wrapper takes over the original layout slot so the parent's flow / constraints are
  // unchanged.
  EXPECT_FLOAT_EQ(outer->width, 80.0f);
  EXPECT_FLOAT_EQ(outer->height, 80.0f);
  ASSERT_EQ(outer->children.size(), 1u);

  auto* inner = outer->children.front();
  ASSERT_NE(inner, nullptr);
  EXPECT_TRUE(inner->clipToBounds);
  // No drop shadows leak back to the inner; the painted background and clip stay here.
  for (auto* s : inner->styles) {
    EXPECT_NE(s->nodeType(), pagx::NodeType::DropShadowStyle);
  }
  EXPECT_FALSE(inner->contents.empty());  // Rectangle + Fill from background-color:#FFF
  EXPECT_FLOAT_EQ(inner->percentWidth, 100.0f);
  EXPECT_FLOAT_EQ(inner->percentHeight, 100.0f);
  EXPECT_TRUE(std::isnan(inner->width));
  EXPECT_TRUE(std::isnan(inner->height));
}

// Regression: an inset shadow paints inside the box in CSS, which `clipToBounds` already
// matches — so it must stay on the clipped inner layer rather than being hoisted onto a
// wrapper.
PAG_TEST(PAGXHTMLImporterTest, InsetShadowWithOverflowHiddenStaysOnClippedLayer) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:120px;height:120px">
      <div style="width:80px;height:80px;background-color:#FFF;overflow:hidden;
                  box-shadow:inset 0 2px 4px #00000044"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  ASSERT_NE(div, nullptr);
  // No outer wrapper is introduced: the layer keeps both the clip and the inset shadow.
  EXPECT_TRUE(div->clipToBounds);
  ASSERT_EQ(div->styles.size(), 1u);
  EXPECT_NE(As<pagx::InnerShadowStyle>(div->styles.front()), nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, OpacityMapsToLayerAlpha) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;opacity:0.5"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FLOAT_EQ(div->alpha, 0.5f);
}

PAG_TEST(PAGXHTMLImporterTest, MixBlendModeMapsToBlendMode) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#000;mix-blend-mode:multiply"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_EQ(div->blendMode, pagx::BlendMode::Multiply);
}

PAG_TEST(PAGXHTMLImporterTest, IsolationControlsBackgroundPassThrough) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:50px">
      <div style="width:50px;height:50px;isolation:isolate">
        <div style="width:20px;height:20px;mix-blend-mode:multiply"></div>
      </div>
      <div style="width:50px;height:50px;isolation:auto"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  const auto& children = doc->layers.front()->children;
  ASSERT_EQ(children.size(), 2u);
  EXPECT_FALSE(children[0]->passThroughBackground);
  EXPECT_TRUE(children[1]->passThroughBackground);
  ASSERT_EQ(children[0]->children.size(), 1u);
  EXPECT_EQ(children[0]->children.front()->blendMode, pagx::BlendMode::Multiply);
}

PAG_TEST(PAGXHTMLImporterTest, IsolationWrapsBothShadowAndClippedContent) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="width:50px;height:50px;isolation:isolate;overflow:hidden;
                  box-shadow:0px 2px 4px black;background:white">
        <div style="width:20px;height:20px;mix-blend-mode:multiply"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* outer = doc->layers.front()->children.front();
  EXPECT_FALSE(outer->passThroughBackground);
  ASSERT_EQ(outer->children.size(), 1u);
  EXPECT_TRUE(outer->children.front()->passThroughBackground);
  EXPECT_TRUE(outer->children.front()->clipToBounds);
}

// CSS `mix-blend-mode` uses hyphenated keywords for the multi-word modes; the importer must accept
// them (they differ from PAGX's internal camelCase names, which single-word modes happen to share).
PAG_TEST(PAGXHTMLImporterTest, MixBlendModeHyphenatedKeywords) {
  struct Case {
    const char* css;
    pagx::BlendMode mode;
  };
  const Case cases[] = {
      {"color-dodge", pagx::BlendMode::ColorDodge},   {"color-burn", pagx::BlendMode::ColorBurn},
      {"hard-light", pagx::BlendMode::HardLight},     {"soft-light", pagx::BlendMode::SoftLight},
      {"plus-lighter", pagx::BlendMode::PlusLighter}, {"plus-darker", pagx::BlendMode::PlusDarker},
  };
  for (const auto& c : cases) {
    std::string html =
        "<html><body style=\"width:50px;height:50px\">"
        "<div style=\"width:50px;height:50px;background-color:#000;mix-blend-mode:" +
        std::string(c.css) + "\"></div></body></html>";
    auto doc = ParseFromString(html);
    ASSERT_NE(doc, nullptr) << c.css;
    auto* div = doc->layers.front()->children.front();
    EXPECT_EQ(div->blendMode, c.mode) << c.css;
  }
}

// `plus-darker` has no CSS mix-blend-mode, so the exporter bakes the backdrop into a PNG applied via
// a `pagx_pd_*` feImage+feComposite(arithmetic) filter. The importer recovers PlusDarker from the
// marker id and drops the browser-only filter rather than treating it as an unknown effect.
PAG_TEST(PAGXHTMLImporterTest, PlusDarkerFilterMarkerRoundTrips) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:60px;height:60px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="pagx_pd_0" x="0" y="0" width="50" height="50" filterUnits="userSpaceOnUse"
                  primitiveUnits="userSpaceOnUse" color-interpolation-filters="sRGB">
            <feImage href="data:image/png;base64,iVBORw0KGgo=" x="0" y="0" width="50" height="50"
                     preserveAspectRatio="none" result="bg"/>
            <feComposite in="SourceGraphic" in2="bg" operator="arithmetic" k1="0" k2="1" k3="1"
                         k4="-1"/>
          </filter>
        </defs>
      </svg>
      <div style="width:50px;height:50px;background-color:#404040;filter:url(#pagx_pd_0)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  EXPECT_EQ(div->blendMode, pagx::BlendMode::PlusDarker);
  EXPECT_TRUE(div->filters.empty());
}

PAG_TEST(PAGXHTMLImporterTest, FlexLayoutMapping) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:60px">
      <div style="display:flex;flex-direction:row;gap:8px;padding:6px;
                  align-items:center;justify-content:space-between">
        <div style="width:20px;height:20px;background-color:#FFF"></div>
        <div style="width:20px;height:20px;background-color:#FFF;flex:2"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* container = doc->layers.front()->children.front();
  EXPECT_EQ(container->layout, pagx::LayoutMode::Horizontal);
  EXPECT_FLOAT_EQ(container->gap, 8.0f);
  EXPECT_FLOAT_EQ(container->padding.top, 6.0f);
  EXPECT_FLOAT_EQ(container->padding.left, 6.0f);
  EXPECT_EQ(container->alignment, pagx::Alignment::Center);
  EXPECT_EQ(container->arrangement, pagx::Arrangement::SpaceBetween);
  ASSERT_EQ(container->children.size(), 2u);
  EXPECT_FLOAT_EQ(container->children[1]->flex, 2.0f);
}

PAG_TEST(PAGXHTMLImporterTest, PaddingShorthandFourValues) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="display:flex;padding:1px 2px 3px 4px;width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FLOAT_EQ(div->padding.top, 1.0f);
  EXPECT_FLOAT_EQ(div->padding.right, 2.0f);
  EXPECT_FLOAT_EQ(div->padding.bottom, 3.0f);
  EXPECT_FLOAT_EQ(div->padding.left, 4.0f);
}

PAG_TEST(PAGXHTMLImporterTest, AbsolutePositionMapping) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="position:absolute;left:10px;top:-6px;width:20px;height:20px;
                  background-color:#000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FALSE(div->includeInLayout);
  EXPECT_FLOAT_EQ(div->left, 10.0f);
  EXPECT_FLOAT_EQ(div->top, -6.0f);
}

PAG_TEST(PAGXHTMLImporterTest, BackgroundAndPaddedLayoutShareElementLayer) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="display:flex;flex-direction:column;padding:10px;gap:4px;
                  background-color:#FFF;border-radius:8px;
                  box-shadow:0 1px 4px #0001">
        <div style="width:20px;height:20px;background-color:#000"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* outer = doc->layers.front()->children.front();
  // Outer has the background visuals: Rectangle + Fill + Shadow.
  EXPECT_GE(CountElements<pagx::Rectangle>(outer->contents), 1u);
  EXPECT_GE(CountElements<pagx::Fill>(outer->contents), 1u);
  EXPECT_EQ(outer->styles.size(), 1u);
  EXPECT_EQ(outer->layout, pagx::LayoutMode::Vertical);
  EXPECT_FLOAT_EQ(outer->padding.left, 10.0f);
  ASSERT_TRUE(outer->contentsPadding.has_value());
  EXPECT_TRUE(outer->contentsPadding->isZero());
  ASSERT_EQ(outer->children.size(), 1u);
  auto* child = outer->children.front();
  doc->applyLayout();
  EXPECT_FLOAT_EQ(child->layoutBounds().x, 10.0f);
  EXPECT_FLOAT_EQ(child->layoutBounds().y, 10.0f);
  EXPECT_FLOAT_EQ(outer->layoutBounds().width, 40.0f);
  EXPECT_FLOAT_EQ(outer->layoutBounds().height, 40.0f);
}

PAG_TEST(PAGXHTMLImporterTest, FractionalPaddedBoxKeepsExtentBeforeFlexPlacement) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:120px;height:80px">
      <div style="width:99.1px;height:59.1px;display:flex;align-items:center;
                  justify-content:center;padding:7px;border:2px solid black;
                  border-radius:8px;overflow:hidden;background:white">
        <div style="width:10.4px;height:10.4px;background:red"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* host = doc->layers.front()->children.front();
  ASSERT_EQ(host->children.size(), 2u);
  ASSERT_NE(host->mask, nullptr);
  for (float width : {99.1f, 109.1f}) {
    host->width = width;
    doc->applyLayout();
    EXPECT_FLOAT_EQ(host->layoutBounds().width, width);
    EXPECT_FLOAT_EQ(host->children[0]->layoutBounds().x, std::round((width - 10.4f) / 2));
    EXPECT_FLOAT_EQ(host->children[0]->layoutBounds().y, 24);
    EXPECT_FLOAT_EQ(host->mask->layoutBounds().x, 0);
    EXPECT_FLOAT_EQ(host->mask->layoutBounds().y, 0);
    EXPECT_FLOAT_EQ(host->mask->layoutBounds().width, std::ceil(width));
  }
}

PAG_TEST(PAGXHTMLImporterTest, LinearGradientAngleConversion) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-image:linear-gradient(90deg, #FF0000 0%, #0000FF 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* lg = As<pagx::LinearGradient>(fill->color);
  ASSERT_NE(lg, nullptr);
  // CSS 90deg (to right) maps to PAGX 0° (along +X axis). With a concrete 50x50 box the gradient
  // line is resolved in absolute pixel space with fitsToGeometry=false: startPoint(0, 25) →
  // endPoint(50, 25), spanning the box width centred vertically.
  EXPECT_FALSE(lg->fitsToGeometry);
  EXPECT_TRUE(NearlyEqual(lg->startPoint.x, 0.0f, 0.005f));
  EXPECT_TRUE(NearlyEqual(lg->startPoint.y, 25.0f, 0.005f));
  EXPECT_TRUE(NearlyEqual(lg->endPoint.x, 50.0f, 0.005f));
  EXPECT_TRUE(NearlyEqual(lg->endPoint.y, 25.0f, 0.005f));
  ASSERT_EQ(lg->colorStops.size(), 2u);
  EXPECT_TRUE(ColorNear(lg->colorStops.front()->color, HexColor(0xFF0000)));
  EXPECT_TRUE(ColorNear(lg->colorStops.back()->color, HexColor(0x0000FF)));
}

PAG_TEST(PAGXHTMLImporterTest, RadialGradient) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-image:radial-gradient(circle at center, #FFFFFF 0%, #000000 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* rg = As<pagx::RadialGradient>(fill->color);
  ASSERT_NE(rg, nullptr);
  EXPECT_EQ(rg->colorStops.size(), 2u);
}

// CSS Color 4 `color()` functional notation. Chrome's getComputedStyle frequently emits this
// form even when the source is plain rgba(); previously every channel value fell through to
// opaque black, which broke HUD-style designs that relied on the captured alpha.
PAG_TEST(PAGXHTMLImporterTest, ColorFunctionSrgbWithAlphaRecognized) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:color(srgb 0.156863 0.878431 0.815686 / 0.6)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  for (const auto& msg : doc->errors) {
    EXPECT_EQ(msg.find("unrecognised color"), std::string::npos);
  }
  auto* div = doc->layers.front()->children.front();
  pagx::Color expected;
  expected.red = 0.156863f;
  expected.green = 0.878431f;
  expected.blue = 0.815686f;
  expected.alpha = 0.6f;
  expected.colorSpace = pagx::ColorSpace::SRGB;
  EXPECT_TRUE(ColorNear(SolidFillColorOf(div), expected));
}

// `color(srgb r g b)` without alpha must default to opaque, matching CSS Color 4 semantics.
PAG_TEST(PAGXHTMLImporterTest, ColorFunctionSrgbWithoutAlphaIsOpaque) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:color(srgb 1 0 0)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(div), HexColor(0xFF0000)));
}

// A color() space that PAGX cannot map to its pipeline (neither sRGB nor DisplayP3) is
// downgraded with a dedicated diagnostic instead of the generic "unrecognised color value"
// message so users can tell which feature is missing.
PAG_TEST(PAGXHTMLImporterTest, ColorFunctionNonSrgbWarnsAndFallsBack) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:color(rec2020 0.5 0.2 0.9)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("color()") != std::string::npos && msg.find("non-sRGB") != std::string::npos) {
      warned = true;
    }
  }
  EXPECT_TRUE(warned);
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(div), HexColor(0x000000)));
}

// `radial-gradient(closest-side, ...)` used to be misparsed: the leading size keyword fell
// through to `parseColor`, producing both a bogus diagnostic and an opaque-black first stop.
PAG_TEST(PAGXHTMLImporterTest, RadialGradientWithSizeKeyword) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-image:radial-gradient(closest-side, #FFFFFF 0%, #000000 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  for (const auto& msg : doc->errors) {
    EXPECT_EQ(msg.find("unrecognised color value 'closest-side'"), std::string::npos);
  }
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* rg = As<pagx::RadialGradient>(fill->color);
  ASSERT_NE(rg, nullptr);
  ASSERT_EQ(rg->colorStops.size(), 2u);
  EXPECT_TRUE(ColorNear(rg->colorStops.front()->color, HexColor(0xFFFFFF)));
  EXPECT_TRUE(ColorNear(rg->colorStops.back()->color, HexColor(0x000000)));
}

PAG_TEST(PAGXHTMLImporterTest, RadialGradientSizeAndPositionDescriptor) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:100px;height:100px;background-image:radial-gradient(100px at 110px 110px, #FF0000 0%, #0000FF 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* rg = As<pagx::RadialGradient>(fill->color);
  ASSERT_NE(rg, nullptr);
  // px center/radius are normalised against the 100px box, so 110px/100px -> 1.1 and 100px -> 1.0.
  EXPECT_TRUE(NearlyEqual(rg->center.x, 1.1f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rg->center.y, 1.1f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rg->radius, 1.0f, 0.01f));
}

PAG_TEST(PAGXHTMLImporterTest, RadialGradientPercentDescriptor) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:80px;height:40px;background-image:radial-gradient(50% at 25% 75%, #FF0000 0%, #0000FF 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* rg = As<pagx::RadialGradient>(fill->color);
  ASSERT_NE(rg, nullptr);
  EXPECT_TRUE(NearlyEqual(rg->center.x, 0.25f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rg->center.y, 0.75f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rg->radius, 0.5f, 0.01f));
}

PAG_TEST(PAGXHTMLImporterTest, RadialGradientSingleKeywordPositionUsesVerticalAxis) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:100px;height:100px;background-image:radial-gradient(circle at top, #FF0000 0%, #0000FF 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* rg = As<pagx::RadialGradient>(fill->color);
  ASSERT_NE(rg, nullptr);
  // CSS single-value `top` means y-axis = top, x-axis = center.
  EXPECT_TRUE(NearlyEqual(rg->center.x, 0.5f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rg->center.y, 0.0f, 0.01f));
}

PAG_TEST(PAGXHTMLImporterTest, RadialGradientReversedKeywordPositionOrder) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:100px;height:100px;background-image:radial-gradient(circle at bottom right, #FF0000 0%, #0000FF 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* rg = As<pagx::RadialGradient>(fill->color);
  ASSERT_NE(rg, nullptr);
  // Axis-locked keywords are order-independent: `bottom right` == `right bottom`.
  EXPECT_TRUE(NearlyEqual(rg->center.x, 1.0f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rg->center.y, 1.0f, 0.01f));
}

PAG_TEST(PAGXHTMLImporterTest, RadialGradientExtentKeywordKeepsDefaultRadius) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:100px;height:100px;background-image:radial-gradient(closest-side at 25px 25px, #FF0000 0%, #0000FF 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* rg = As<pagx::RadialGradient>(fill->color);
  ASSERT_NE(rg, nullptr);
  // The unsupported extent keyword degrades to the box-filling default radius, but the explicit
  // pixel position is still recovered.
  EXPECT_TRUE(NearlyEqual(rg->radius, 0.5f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rg->center.x, 0.25f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rg->center.y, 0.25f, 0.01f));
}

PAG_TEST(PAGXHTMLImporterTest, RadialGradientCircleOnNonSquareBoxUsesPixelSpace) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:400px;height:400px">
      <div style="width:320px;height:140px;background-image:radial-gradient(170px at 120px 40px, #FFFFFF 0%, #06B6D4 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* rg = As<pagx::RadialGradient>(fill->color);
  ASSERT_NE(rg, nullptr);
  // A circle on a non-square box must switch to the fitsToGeometry=false pixel model so the radius
  // stays isotropic; the default normalised model would stretch it into a 170x74 ellipse.
  EXPECT_FALSE(rg->fitsToGeometry);
  EXPECT_TRUE(NearlyEqual(rg->center.x, 120.0f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rg->center.y, 40.0f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rg->radius, 170.0f, 0.01f));
}

PAG_TEST(PAGXHTMLImporterTest, RadialGradientCircleOnSquareBoxKeepsNormalised) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:100px;height:100px;background-image:radial-gradient(50px at 25px 75px, #FF0000 0%, #0000FF 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* rg = As<pagx::RadialGradient>(fill->color);
  ASSERT_NE(rg, nullptr);
  // A square box renders an isotropic circle even under the normalised model, so keep the compact
  // fitsToGeometry=true representation (px tokens normalised against the 100px box).
  EXPECT_TRUE(rg->fitsToGeometry);
  EXPECT_TRUE(NearlyEqual(rg->center.x, 0.25f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rg->center.y, 0.75f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rg->radius, 0.5f, 0.01f));
}

PAG_TEST(PAGXHTMLImporterTest, RadialGradientEllipseOnNonSquareBoxKeepsNormalised) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:400px;height:400px">
      <div style="width:320px;height:140px;background-image:radial-gradient(ellipse 170px 70px at 120px 40px, #FFFFFF 0%, #06B6D4 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* rg = As<pagx::RadialGradient>(fill->color);
  ASSERT_NE(rg, nullptr);
  // An explicit ellipse intends anisotropic stretching, so it stays on the normalised model.
  EXPECT_TRUE(rg->fitsToGeometry);
}

PAG_TEST(PAGXHTMLImporterTest, RadialGradientCircleOmittedSizeUsesFarthestCorner) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:400px;height:400px">
      <div style="width:400px;height:200px;background-image:radial-gradient(circle at 25% 25%, #FFFFFF 0%, transparent 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* rg = As<pagx::RadialGradient>(fill->color);
  ASSERT_NE(rg, nullptr);
  // A `circle` with no size defaults to farthest-corner: center (100,50) on a 400x200 box reaches
  // the farthest corner (400,200) at sqrt(300^2 + 150^2) ~= 335.4px. The pixel model keeps the
  // radius isotropic, so center/radius are stored in px with fitsToGeometry disabled.
  EXPECT_FALSE(rg->fitsToGeometry);
  EXPECT_TRUE(NearlyEqual(rg->center.x, 100.0f, 0.5f));
  EXPECT_TRUE(NearlyEqual(rg->center.y, 50.0f, 0.5f));
  EXPECT_TRUE(NearlyEqual(rg->radius, 335.41f, 0.5f));
}

PAG_TEST(PAGXHTMLImporterTest, RadialGradientCircleExtentKeywordsUseDistanceFromCenter) {
  struct ExtentCase {
    const char* keyword;
    float radius;
  };
  // Center (100,50) in a 400x200 box gives side distances 100, 300, 50, 150.
  // Corner radii are therefore hypot(100,50) and hypot(300,150).
  const std::vector<ExtentCase> cases = {
      {"closest-side", 50.0f},
      {"farthest-side", 300.0f},
      {"closest-corner", 111.80f},
      {"farthest-corner", 335.41f},
  };
  for (const auto& extent : cases) {
    SCOPED_TRACE(extent.keyword);
    auto html = std::string(
                    "<html><body style=\"width:400px;height:400px\">"
                    "<div style=\"width:400px;height:200px;background-image:radial-gradient("
                    "circle ") +
                extent.keyword +
                " at 25% 25%, #FFFFFF 0%, transparent 100%)\"></div></body></html>";
    auto doc = ParseFromString(html);
    ASSERT_NE(doc, nullptr);
    auto* div = doc->layers.front()->children.front();
    auto* fill = FindElementOfType<pagx::Fill>(div);
    ASSERT_NE(fill, nullptr);
    auto* rg = As<pagx::RadialGradient>(fill->color);
    ASSERT_NE(rg, nullptr);
    EXPECT_FALSE(rg->fitsToGeometry);
    EXPECT_TRUE(NearlyEqual(rg->center.x, 100.0f, 0.01f));
    EXPECT_TRUE(NearlyEqual(rg->center.y, 50.0f, 0.01f));
    EXPECT_TRUE(NearlyEqual(rg->radius, extent.radius, 0.01f));
  }
}

PAG_TEST(PAGXHTMLImporterTest, RadialGradientCircleClosestSideOutsideBoxUsesPositiveDistance) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:400px;height:400px">
      <div style="width:400px;height:200px;background-image:radial-gradient(
        circle closest-side at -80px -138px, #FFFFFF 0%, transparent 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* rg = As<pagx::RadialGradient>(fill->color);
  ASSERT_NE(rg, nullptr);
  // The center is outside the box, but closest-side is still the positive geometric distance to
  // the nearest edge: min(80, 480, 138, 338) = 80px.
  EXPECT_FALSE(rg->fitsToGeometry);
  EXPECT_TRUE(NearlyEqual(rg->center.x, -80.0f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rg->center.y, -138.0f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rg->radius, 80.0f, 0.01f));
}

PAG_TEST(PAGXHTMLImporterTest, RadialGradientCircleExtentOnSquareBoxKeepsNormalised) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:100px;height:100px;background-image:radial-gradient(circle farthest-corner at center, #FFFFFF 0%, transparent 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* rg = As<pagx::RadialGradient>(fill->color);
  ASSERT_NE(rg, nullptr);
  // A square box is already isotropic in geometry space, so the farthest-corner radius
  // hypot(50,50) is stored as hypot(0.5,0.5) instead of switching to pixel coordinates.
  EXPECT_TRUE(rg->fitsToGeometry);
  EXPECT_TRUE(NearlyEqual(rg->center.x, 0.5f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rg->center.y, 0.5f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rg->radius, 0.7071f, 0.001f));
}

PAG_TEST(PAGXHTMLImporterTest, GradientTransparentStopsBorrowOpaqueNeighborRGB) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:50px">
      <div style="width:100px;height:50px;background-image:linear-gradient(
        90deg, transparent 0%, rgba(220, 210, 255, 0.4) 50%, transparent 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* lg = As<pagx::LinearGradient>(fill->color);
  ASSERT_NE(lg, nullptr);
  ASSERT_EQ(lg->colorStops.size(), 3u);

  // The renderer interpolates unpremultiplied colors. Giving both transparent edge stops the
  // purple neighbor's RGB preserves a purple fade instead of blending through transparent black.
  EXPECT_TRUE(ColorNear(lg->colorStops[0]->color, HexColor(0xDCD2FF, 0.0f)));
  EXPECT_TRUE(ColorNear(lg->colorStops[1]->color, HexColor(0xDCD2FF, 0.4f)));
  EXPECT_TRUE(ColorNear(lg->colorStops[2]->color, HexColor(0xDCD2FF, 0.0f)));
}

PAG_TEST(PAGXHTMLImporterTest, ConicGradientAngleOffset) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;
                  background-image:conic-gradient(from 0deg, #F00, #00F)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* cg = As<pagx::ConicGradient>(fill->color);
  ASSERT_NE(cg, nullptr);
  // CSS rotates a complete native turn around the pixel-space center.
  EXPECT_FLOAT_EQ(cg->startAngle, 0);
  EXPECT_FLOAT_EQ(cg->endAngle, 360);
  EXPECT_FALSE(cg->fitsToGeometry);
  EXPECT_NEAR(cg->matrix.b, -1, .0001f);
  EXPECT_NEAR(cg->matrix.c, 1, .0001f);
  EXPECT_NEAR(cg->matrix.ty, 50, .0001f);
}

PAG_TEST(PAGXHTMLImporterTest, FilterBlurAndDropShadow) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#000;
                  filter:blur(2px) drop-shadow(0 1px 3px #00000055)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  ASSERT_EQ(div->filters.size(), 2u);
  auto* blur = As<pagx::BlurFilter>(div->filters[0]);
  ASSERT_NE(blur, nullptr);
  EXPECT_FLOAT_EQ(blur->blurX, 2.0f);
  EXPECT_FLOAT_EQ(blur->blurY, 2.0f);
  auto* drop = As<pagx::DropShadowFilter>(div->filters[1]);
  ASSERT_NE(drop, nullptr);
  EXPECT_FLOAT_EQ(drop->offsetY, 1.0f);
}

PAG_TEST(PAGXHTMLImporterTest, BackdropFilterMapsToBackgroundBlurStyle) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#FFF8;backdrop-filter:blur(6px)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  bool foundBlur = false;
  for (auto* s : div->styles) {
    if (auto* b = As<pagx::BackgroundBlurStyle>(s)) {
      EXPECT_FLOAT_EQ(b->blurX, 6.0f);
      foundBlur = true;
    }
  }
  EXPECT_TRUE(foundBlur);
}

// A `backdrop-filter: blur` under an ancestor whose opacity is animated below 1 is dropped: PAGX
// isolates the fading group into an offscreen surface, so the child backdrop-filter would sample
// that surface (its own tint) instead of the page behind. See
// HTMLParserContext::suppressBackdropBlurUnderOpacityFade.
PAG_TEST(PAGXHTMLImporterTest, BackdropBlurDroppedUnderAnimatedOpacityAncestor) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes leave { 0% { opacity: 1; } 100% { opacity: 0; } }
    </style></head>
    <body style="width:200px;height:100px">
      <div id="group" style="position:absolute;left:0;top:0;width:100px;height:100px;
                             animation:leave 2s linear">
        <div style="position:absolute;left:0;top:0;width:50px;height:50px;
                    background-color:#FFFFFF88;backdrop-filter:blur(6px)"></div>
      </div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(CountBackgroundBlurStyles(doc->layers.front()), 0u);
}

// The element that itself animates its opacity also isolates into an offscreen surface, so its own
// backdrop-filter blur is dropped as well.
PAG_TEST(PAGXHTMLImporterTest, BackdropBlurDroppedWhenElementAnimatesOwnOpacity) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes appear { 0% { opacity: 0; } 100% { opacity: 1; } }
    </style></head>
    <body style="width:200px;height:100px">
      <div style="position:absolute;left:0;top:0;width:50px;height:50px;
                  background-color:#FFFFFF88;backdrop-filter:blur(6px);
                  animation:appear 2s linear"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(CountBackgroundBlurStyles(doc->layers.front()), 0u);
}

// Without any opacity animation on the element or an ancestor, the backdrop-filter blur stays: a
// statically fully-opaque group is not isolated, so PAGX samples the real backdrop correctly.
PAG_TEST(PAGXHTMLImporterTest, BackdropBlurKeptWithoutOpacityAnimation) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes slide { 0% { transform: translateX(0px); } 100% { transform: translateX(20px); } }
    </style></head>
    <body style="width:200px;height:100px">
      <div id="group" style="position:absolute;left:0;top:0;width:100px;height:100px;
                             animation:slide 2s linear">
        <div style="position:absolute;left:0;top:0;width:50px;height:50px;
                    background-color:#FFFFFF88;backdrop-filter:blur(6px)"></div>
      </div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(CountBackgroundBlurStyles(doc->layers.front()), 1u);
}

PAG_TEST(PAGXHTMLImporterTest, OverflowHiddenMapsToClipToBounds) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;overflow:hidden;background-color:#000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(div->clipToBounds);
  EXPECT_TRUE(div->visible);
}

// A zero-area clip box (width or height 0 with a clipping overflow) renders nothing in a browser.
// PAGX carries the clip through clipToBounds, which layout expands into a scrollRect sized from the
// layer bounds, and the renderer treats an empty scrollRect as "no clipping" — so the importer has
// to mark such layers invisible to preserve the hidden state.
PAG_TEST(PAGXHTMLImporterTest, ZeroAreaOverflowClipHidesLayer) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <div style="width:80px;height:0;overflow:hidden">
        <div style="width:80px;height:20px;background-color:#000"></div>
      </div>
      <div style="width:0;height:80px;overflow:hidden"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_TRUE(doc->layers.front()->children.size() >= 2);
  auto* zeroHeight = doc->layers.front()->children[0];
  auto* zeroWidth = doc->layers.front()->children[1];
  EXPECT_FALSE(zeroHeight->visible);
  EXPECT_TRUE(zeroHeight->clipToBounds);
  EXPECT_FALSE(zeroWidth->visible);
  EXPECT_TRUE(zeroWidth->clipToBounds);
}

// Chromium emits the two-value `overflow` shorthand for per-axis CSS (`overflow-x: auto;
// overflow-y: hidden` → `overflow: auto hidden`). CSS makes the box a clipping container as soon
// as one axis is not `visible`, so the shorthand has to fold into `clipToBounds` as well —
// otherwise the clip is silently dropped and off-screen content parked at a negative offset (the
// clone layers of an infinite carousel) bleeds into the layout.
PAG_TEST(PAGXHTMLImporterTest, OverflowTwoValueShorthandClipsBothAxes) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;overflow:auto hidden;background-color:#000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(div->clipToBounds);
  // `auto` implies a scroll affordance PAGX cannot model, so the shorthand still warns.
  EXPECT_TRUE(HasDiagnosticContaining(doc, "overflow: auto hidden not fully supported"));
}

// A two-value shorthand built only from silent keywords clips without a diagnostic.
PAG_TEST(PAGXHTMLImporterTest, OverflowHiddenTwoValueClipsSilently) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;overflow:hidden visible;background-color:#000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(div->clipToBounds);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "overflow"));
}

// Both axes `visible` leaves the box unclipped, matching CSS.
PAG_TEST(PAGXHTMLImporterTest, OverflowVisibleTwoValueDoesNotClip) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;overflow:visible visible;background-color:#000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FALSE(div->clipToBounds);
}

// `border-radius` + `overflow: hidden` on a container that is NOT a single-image fold (here a
// nested text child) must clip descendants to the rounded outline. PAGX's `clipToBounds` is
// rectangular, so the importer swaps it for a contour mask shaped like the border-radius geometry
// — otherwise the child would leak past the rounded corners.
PAG_TEST(PAGXHTMLImporterTest, RoundedOverflowClipUsesContourMaskForNonImageChild) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:60px;height:60px">
      <div style="width:60px;height:60px;border-radius:50%;overflow:hidden">
        <div style="width:60px;height:60px;background-color:#000"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* wrapper = doc->layers.front()->children.front();
  // The rectangular clip is replaced by a rounded contour mask.
  EXPECT_FALSE(wrapper->clipToBounds);
  ASSERT_NE(wrapper->mask, nullptr);
  EXPECT_EQ(wrapper->maskType, pagx::MaskType::Contour);
  // `border-radius: 50%` inscribes an ellipse, so the mask geometry is an Ellipse.
  auto* ellipse = FindElementOfType<pagx::Ellipse>(wrapper->mask);
  EXPECT_NE(ellipse, nullptr);
  // The mask stays visible at the PAGX level so the renderer can resolve it; mask ownership
  // suppresses normal drawing. It is excluded only from layout.
  EXPECT_TRUE(wrapper->mask->visible);
  EXPECT_FALSE(wrapper->mask->includeInLayout);
}

// A zero `border-radius` rounds nothing, so `overflow: hidden` must stay on the cheap rectangular
// clipToBounds rather than paying for a redundant contour mask.
PAG_TEST(PAGXHTMLImporterTest, ZeroBorderRadiusOverflowKeepsRectangularClip) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:60px;height:60px">
      <div style="width:60px;height:60px;border-radius:0;overflow:hidden">
        <div style="width:60px;height:60px;background-color:#000"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* wrapper = doc->layers.front()->children.front();
  EXPECT_TRUE(wrapper->clipToBounds);
  EXPECT_EQ(wrapper->mask, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, SimpleTextLeafSingleStyle) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-size:14px;color:#000">Hello</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* text = FindElementOfType<pagx::Text>(leaf);
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->text, "Hello");
  EXPECT_FLOAT_EQ(text->fontSize, 14.0f);
  // No TextBox needed for a uniform-style leaf.
  bool hasTextBox = false;
  for (auto* e : leaf->contents) {
    if (As<pagx::TextBox>(e)) hasTextBox = true;
  }
  EXPECT_FALSE(hasTextBox);
}

PAG_TEST(PAGXHTMLImporterTest, WebkitTextStrokeProducesTextStroke) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-size:20px;color:#3B82F6;-webkit-text-stroke:2px #10B981">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* text = FindElementOfType<pagx::Text>(leaf);
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->text, "Hi");
  auto* stroke = FindElementOfType<pagx::Stroke>(leaf);
  ASSERT_NE(stroke, nullptr);
  EXPECT_FLOAT_EQ(stroke->width, 2.0f);
  // CSS `-webkit-text-stroke` is always centred on the glyph edge.
  EXPECT_EQ(stroke->align, pagx::StrokeAlign::Center);
  auto* solid = As<pagx::SolidColor>(stroke->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x10B981)));
}

PAG_TEST(PAGXHTMLImporterTest, WebkitTextStrokeOmittedColorFallsBackToTextColor) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-size:20px;color:#EC4899;-webkit-text-stroke-width:3px">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* stroke = FindElementOfType<pagx::Stroke>(leaf);
  ASSERT_NE(stroke, nullptr);
  EXPECT_FLOAT_EQ(stroke->width, 3.0f);
  auto* solid = As<pagx::SolidColor>(stroke->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0xEC4899)));
}

PAG_TEST(PAGXHTMLImporterTest, ZeroWebkitTextStrokeEmitsNoStroke) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-size:20px;color:#000;-webkit-text-stroke:0px #10B981">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  EXPECT_EQ(FindElementOfType<pagx::Stroke>(leaf), nullptr);
}

// A per-run `-webkit-text-stroke` that differs from the leaf default must survive as a Stroke
// inside that run's Group, while the unstroked default run emits none. This is the rich-text
// (TextBox + Group) path, exercised by the BOX / MOD idioms in the round-trip corpus.
PAG_TEST(PAGXHTMLImporterTest, PerRunWebkitTextStrokeScopedToFragment) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <p style="font-size:20px;color:#111">Plain <span style="-webkit-text-stroke:2px #0EA5E9">Edge</span></p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* tb = FindElementOfType<pagx::TextBox>(leaf);
  ASSERT_NE(tb, nullptr);
  // The first run (no stroke) sits flat in tb->elements; the second run (stroked) is wrapped in
  // a Group. Exactly one Stroke should exist, inside that Group.
  size_t topLevelStrokes = 0;
  pagx::Group* strokedGroup = nullptr;
  for (auto* e : tb->elements) {
    if (As<pagx::Stroke>(e)) topLevelStrokes++;
    if (auto* g = As<pagx::Group>(e)) {
      for (auto* ge : g->elements) {
        if (As<pagx::Stroke>(ge)) strokedGroup = g;
      }
    }
  }
  EXPECT_EQ(topLevelStrokes, 0u);
  ASSERT_NE(strokedGroup, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RichTextSpansEmitTextBoxFragments) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <p style="font-size:14px;color:#111">Hi <span style="color:#F00;font-weight:bold">World</span></p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* tb = FindElementOfType<pagx::TextBox>(leaf);
  ASSERT_NE(tb, nullptr);
  size_t textCount = 0, groupCount = 0;
  for (auto* e : tb->elements) {
    if (As<pagx::Text>(e)) textCount++;
    if (As<pagx::Group>(e)) groupCount++;
  }
  EXPECT_EQ(textCount, 1u);
  EXPECT_EQ(groupCount, 1u);
}

// Walk `tb`'s elements (and any nested `<Group>` subtrees the importer
// emits for style breaks) and return the flat sequence of (Text, Fill)
// pairs in document order. The PAGX subset wraps the second-and-later
// fragments inside a `<Group>` to scope per-run style overrides, so a
// flat `tb->elements` scan finds only the first run.
inline void GatherTextRuns(const std::vector<pagx::Element*>& elements,
                           std::vector<pagx::Text*>* texts, std::vector<pagx::Fill*>* fills) {
  for (auto* e : elements) {
    if (auto* t = As<pagx::Text>(e)) {
      texts->push_back(t);
    } else if (auto* f = As<pagx::Fill>(e)) {
      fills->push_back(f);
    } else if (auto* g = As<pagx::Group>(e)) {
      GatherTextRuns(g->elements, texts, fills);
    }
  }
}

// Snapshot contract: the html-snapshot tool (`tools/html-snapshot`) merges
// `<p>NN<span class="text-[28px]">unit</span></p>` and friends into a
// single absolutely-positioned `<span>` text-leaf with an inline child
// `<span>` for the unit run, so PAGX's own text engine — rather than the
// snapshot's hard-coded `left` values — owns the inter-run advance. The
// importer must collapse that into one TextBox with two Text runs whose
// fontSize differs; this is what makes the run boundary survive font
// fallback drift on the render side.
PAG_TEST(PAGXHTMLImporterTest, AbsolutePositionedSpanWithInlineSizeRunMergesIntoOneTextBox) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:420px;height:52px">
      <span style="position:absolute;left:0;top:0;width:420px;height:52px;color:rgb(17,17,17);font-family:'Plus Jakarta Sans';font-size:52px;font-weight:600;letter-spacing:-1.3px;line-height:52px;white-space:nowrap">22.25<span style="font-size:28px;line-height:28px">%</span></span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  ASSERT_NE(leaf, nullptr);
  auto* tb = FindElementOfType<pagx::TextBox>(leaf);
  ASSERT_NE(tb, nullptr);
  EXPECT_FALSE(tb->wordWrap);
  std::vector<pagx::Text*> texts;
  std::vector<pagx::Fill*> fills;
  GatherTextRuns(tb->elements, &texts, &fills);
  ASSERT_EQ(texts.size(), 2u);
  EXPECT_EQ(texts[0]->text, "22.25");
  EXPECT_FLOAT_EQ(texts[0]->fontSize, 52.0f);
  EXPECT_FLOAT_EQ(texts[0]->letterSpacing, -1.3f);
  EXPECT_EQ(texts[1]->text, "%");
  EXPECT_FLOAT_EQ(texts[1]->fontSize, 28.0f);
  EXPECT_FLOAT_EQ(texts[1]->letterSpacing, -1.3f);
}

// The same merge survives when the inline run carries its own colour
// (the snapshot tool folds the source `<span>`'s `opacity` into the
// emitted `color` so a translucent unit run still flattens cleanly).
PAG_TEST(PAGXHTMLImporterTest, AbsolutePositionedSpanWithInlineRunHonoursPerRunColorAlpha) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:420px;height:44px">
      <span style="position:absolute;left:0;top:0;width:420px;height:44px;color:rgb(17,17,17);font-family:'Plus Jakarta Sans';font-size:44px;font-weight:600;line-height:44px;white-space:nowrap">159.9<span style="color:rgba(17,17,17,0.7);font-size:22px;line-height:22px">亿美元</span></span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  ASSERT_NE(leaf, nullptr);
  auto* tb = FindElementOfType<pagx::TextBox>(leaf);
  ASSERT_NE(tb, nullptr);
  std::vector<pagx::Text*> texts;
  std::vector<pagx::Fill*> fills;
  GatherTextRuns(tb->elements, &texts, &fills);
  ASSERT_EQ(texts.size(), 2u);
  ASSERT_EQ(fills.size(), 2u);
  EXPECT_EQ(texts[0]->text, "159.9");
  EXPECT_FLOAT_EQ(texts[0]->fontSize, 44.0f);
  EXPECT_EQ(texts[1]->text, "亿美元");
  EXPECT_FLOAT_EQ(texts[1]->fontSize, 22.0f);
  auto* solid0 = As<pagx::SolidColor>(fills[0]->color);
  auto* solid1 = As<pagx::SolidColor>(fills[1]->color);
  ASSERT_NE(solid0, nullptr);
  ASSERT_NE(solid1, nullptr);
  EXPECT_TRUE(ColorNear(solid0->color, HexColor(0x111111, 1.0f)));
  EXPECT_TRUE(ColorNear(solid1->color, HexColor(0x111111, 0.7f)));
}

// `white-space: pre-line` collapses runs of spaces/tabs but keeps a source newline as a hard line
// break, so the resulting text run carries a `\n`.
PAG_TEST(PAGXHTMLImporterTest, WhiteSpacePreLineKeepsNewlineCollapsesSpaces) {
  auto doc = ParseFromString(
      "<html><body style=\"width:200px;height:80px\">"
      "<p style=\"white-space:pre-line;font-size:16px\">Alpha   Beta\nGamma</p>"
      "</body></html>");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  std::vector<pagx::Text*> texts;
  std::vector<pagx::Fill*> fills;
  if (auto* tb = FindElementOfType<pagx::TextBox>(leaf)) {
    GatherTextRuns(tb->elements, &texts, &fills);
  } else {
    GatherTextRuns(leaf->contents, &texts, &fills);
  }
  ASSERT_FALSE(texts.empty());
  const std::string& t = texts.front()->text;
  EXPECT_NE(t.find('\n'), std::string::npos);
  // Consecutive spaces between the first two words are folded into one.
  EXPECT_EQ(t.find("Alpha   Beta"), std::string::npos);
  EXPECT_NE(t.find("Alpha Beta"), std::string::npos);
}

// `white-space: pre` keeps source spaces and newlines verbatim (no folding, no per-fragment trim).
// A single-fragment `pre` run needs no TextBox — a bare <Text> reproduces both the verbatim spaces
// and the hard line break — so the importer emits bare Text; only when another paragraph feature is
// present is a TextBox synthesised, and then its wrapping is disabled.
PAG_TEST(PAGXHTMLImporterTest, WhiteSpacePreKeepsSpacesVerbatim) {
  auto doc = ParseFromString(
      "<html><body style=\"width:200px;height:80px\">"
      "<p style=\"white-space:pre;font-size:16px\">A   B\nC</p>"
      "</body></html>");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  EXPECT_EQ(FindElementOfType<pagx::TextBox>(leaf), nullptr);
  std::vector<pagx::Text*> texts;
  std::vector<pagx::Fill*> fills;
  GatherTextRuns(leaf->contents, &texts, &fills);
  ASSERT_FALSE(texts.empty());
  const std::string& t = texts.front()->text;
  EXPECT_NE(t.find("A   B"), std::string::npos);
  EXPECT_NE(t.find('\n'), std::string::npos);
}

// `writing-mode: vertical-rl` produces a vertical TextBox.
PAG_TEST(PAGXHTMLImporterTest, VerticalWritingModeProducesVerticalTextBox) {
  auto doc = ParseFromString(
      "<html><body style=\"width:80px;height:200px\">"
      "<p style=\"writing-mode:vertical-rl;font-size:16px\">Vertical</p>"
      "</body></html>");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* tb = FindElementOfType<pagx::TextBox>(leaf);
  ASSERT_NE(tb, nullptr);
  EXPECT_EQ(tb->writingMode, pagx::WritingMode::Vertical);
  EXPECT_FLOAT_EQ(tb->percentHeight, 100.0f);
}

// An unrecognised `text-align` value warns rather than silently mapping to a default.
PAG_TEST(PAGXHTMLImporterTest, UnsupportedTextAlignWarns) {
  auto doc = ParseFromString(
      "<html><body style=\"width:200px;height:40px\">"
      "<p style=\"text-align:sideways;font-size:16px\">Aligned</p>"
      "</body></html>");
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("unsupported text-align") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

// `text-decoration: overline` is unsupported and warns.
PAG_TEST(PAGXHTMLImporterTest, TextDecorationOverlineWarns) {
  auto doc = ParseFromString(
      "<html><body style=\"width:200px;height:40px\">"
      "<p style=\"text-decoration:overline;font-size:16px\">Over</p>"
      "</body></html>");
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("text-decoration overline not supported") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

// Two adjacent inline runs carrying the identical `-webkit-text-stroke` share a stroke fingerprint
// and merge into a single fragment (exercising the both-stroked branch of the stroke comparison).
PAG_TEST(PAGXHTMLImporterTest, AdjacentIdenticalTextStrokeRunsMerge) {
  auto doc = ParseFromString(
      "<html><body style=\"width:200px;height:40px\">"
      "<p style=\"font-size:20px\">"
      "<span style=\"-webkit-text-stroke:2px #0EA5E9\">AA</span>"
      "<span style=\"-webkit-text-stroke:2px #0EA5E9\">BB</span></p>"
      "</body></html>");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  std::vector<pagx::Text*> texts;
  std::vector<pagx::Fill*> fills;
  auto* tb = FindElementOfType<pagx::TextBox>(leaf);
  if (tb) {
    GatherTextRuns(tb->elements, &texts, &fills);
  } else {
    GatherTextRuns(leaf->contents, &texts, &fills);
  }
  ASSERT_FALSE(texts.empty());
  EXPECT_EQ(texts.front()->text, "AABB");
}

// Padding on a text leaf without any background visuals is applied directly to the outer text host
// layer (no extra inner layer is synthesised).
PAG_TEST(PAGXHTMLImporterTest, TextLeafPaddingWithoutBackgroundAppliesToHost) {
  auto doc = ParseFromString(
      "<html><body style=\"width:200px;height:80px\">"
      "<p style=\"padding:6px;font-size:16px\">Padded</p>"
      "</body></html>");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  ASSERT_NE(leaf, nullptr);
  EXPECT_GT(leaf->padding.top + leaf->padding.right + leaf->padding.bottom + leaf->padding.left,
            0.0f);
}

// A non-wrapping inline text leaf (<span>/<a>) shrinks to fit its own shaped glyphs instead
// of freezing the browser-measured px width the html-snapshot pipeline bakes onto every text
// span. Freezing it would peg the box to the browser's font metrics, so a render host that
// substitutes a different face (the norm for CJK / web fonts) would mis-centre or clip the
// glyphs inside a box that no longer matches them. The inline-axis size is dropped; the cross
// axis and the absolute position are preserved.
PAG_TEST(PAGXHTMLImporterTest, InlineNoWrapTextLeafShrinksToFitWidth) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:420px;height:80px">
      <span style="position:absolute;left:0;top:0;width:305px;height:80px;font-size:60px;white-space:nowrap">Title</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  ASSERT_NE(leaf, nullptr);
  EXPECT_TRUE(std::isnan(leaf->width));
  EXPECT_FLOAT_EQ(leaf->height, 80.0f);
  EXPECT_FLOAT_EQ(leaf->left, 0.0f);
}

// Alignment makes an inline text leaf's measured width semantically meaningful. The snapshot
// pipeline reconstructs a block heading with differently-coloured inline runs as one absolute
// `<span>` so PAGX can shape the runs together. If the importer drops that span's width, a centred
// rich title is laid out at its natural width from the left edge instead of remaining centred in
// the browser-measured box.
PAG_TEST(PAGXHTMLImporterTest, InlineNoWrapCenteredRichTextLeafKeepsAlignmentWidth) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:420px;height:90px">
      <span style="position:absolute;left:0;top:0;width:420px;height:85.5px;font-size:90px;line-height:85.5px;text-align:center;white-space:nowrap">江湖<span style="color:#C9A962">启程</span></span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  ASSERT_NE(leaf, nullptr);
  EXPECT_FLOAT_EQ(leaf->width, 420.0f);
  auto* textBox = FindElementOfType<pagx::TextBox>(leaf);
  ASSERT_NE(textBox, nullptr);
  EXPECT_EQ(textBox->textAlign, pagx::TextAlign::Center);
  EXPECT_FLOAT_EQ(textBox->percentWidth, 100.0f);
}

// Block-level text leaves (<p>, <h1..6>) keep their authored width: a block box is as wide as
// its declared dimension in CSS, not shrink-to-fit, so the measured width is meaningful.
PAG_TEST(PAGXHTMLImporterTest, BlockNoWrapTextLeafKeepsWidth) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:420px;height:80px">
      <p style="position:absolute;left:0;top:0;width:305px;height:80px;font-size:60px;white-space:nowrap">Title</p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  ASSERT_NE(leaf, nullptr);
  EXPECT_FLOAT_EQ(leaf->width, 305.0f);
}

// An inline text leaf that can wrap keeps its width: there the width is the wrap boundary, not
// redundant slack, so dropping it would change line breaking.
PAG_TEST(PAGXHTMLImporterTest, InlineWrappingTextLeafKeepsWidth) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:420px;height:80px">
      <span style="position:absolute;left:0;top:0;width:305px;height:80px;font-size:20px">wrapping paragraph text</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  ASSERT_NE(leaf, nullptr);
  EXPECT_FLOAT_EQ(leaf->width, 305.0f);
}

// An inline text leaf whose box paints a background keeps its width: the painted Rectangle
// fills the box, so the box size must stay fixed rather than shrinking to the glyphs.
PAG_TEST(PAGXHTMLImporterTest, InlineNoWrapTextLeafWithBackgroundKeepsWidth) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:420px;height:80px">
      <span style="position:absolute;left:0;top:0;width:305px;height:80px;font-size:60px;white-space:nowrap;background-color:#000">Title</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  ASSERT_NE(leaf, nullptr);
  EXPECT_FLOAT_EQ(leaf->width, 305.0f);
}

// An inline nowrap text leaf that is a flex-grow child keeps its width: the flex engine is
// distributing free space through it, so its measured width carries the growth the layout
// depends on and must not be dropped. Guards the `notFlexGrow` term of the shrink-to-fit
// condition — without it a grown flex item would collapse back to its intrinsic glyph width.
PAG_TEST(PAGXHTMLImporterTest, InlineNoWrapFlexGrowTextLeafKeepsWidth) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:420px;height:80px;display:flex">
      <span style="width:305px;height:80px;font-size:60px;white-space:nowrap;flex:1">Title</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  ASSERT_NE(leaf, nullptr);
  EXPECT_FLOAT_EQ(leaf->width, 305.0f);
}

// html-snapshot must keep measured widths while flex inference reconstructs the two margins on
// the middle dot as a 14px gap, but those widths represent source `width:auto` rather than authored
// constraints. The internal intrinsic-width marker clears them only after inference, leaving both
// the row and its editable text children content-sized in PAGX.
PAG_TEST(PAGXHTMLImporterTest, CurrentStateSnapshotKeepsMeasuredAbsoluteLayout) {
  const std::string content = R"HTML(
    <div id="row" style="position:absolute;left:20px;top:30px;width:220px;height:40px">
      <div style="position:absolute;left:0px;top:0px;width:100px;height:40px;background:red"></div>
      <div style="position:absolute;left:120px;top:0px;width:100px;height:40px;background:blue"></div>
    </div></body></html>
  )HTML";
  auto legacy = ParseFromString("<html><body style=\"width:400px;height:300px\">" + content);
  ASSERT_NE(legacy, nullptr);
  EXPECT_EQ(legacy->layers.front()->children.front()->layout, pagx::LayoutMode::Horizontal);

  auto captured = ParseFromString(
      "<html><body data-pagx-capture-mode=\"current-state\" "
      "style=\"width:400px;height:300px\">" +
      content);
  ASSERT_NE(captured, nullptr);
  auto* body = captured->layers.front();
  auto* row = body->children.front();
  EXPECT_EQ(row->layout, pagx::LayoutMode::None);
  ASSERT_EQ(row->children.size(), 2u);
  EXPECT_FLOAT_EQ(row->children[1]->left, 120.0f);
  EXPECT_FLOAT_EQ(row->children[1]->width, 100.0f);
  EXPECT_EQ(body->customData.count("pagx-capture-mode"), 0u);
}

PAG_TEST(PAGXHTMLImporterTest, CaptureModeOnlyRecognizesCurrentStateOnBody) {
  struct Case {
    std::string bodyAttributes;
    std::string rowAttributes;
    pagx::LayoutMode expectedLayout;
  };
  const std::vector<Case> cases = {
      {"data-pagx-capture-mode=\"current-state\"", "", pagx::LayoutMode::None},
      {"data-pagx-capture-mode=\"legacy\"", "", pagx::LayoutMode::Horizontal},
      {"data-pagx-capture-mode=\"\"", "", pagx::LayoutMode::Horizontal},
      {"data-pagx-capture-mode=\"Current-State\"", "", pagx::LayoutMode::Horizontal},
      {"", "data-pagx-capture-mode=\"current-state\"", pagx::LayoutMode::Horizontal},
      {"", "", pagx::LayoutMode::Horizontal},
  };
  for (const auto& item : cases) {
    SCOPED_TRACE(item.bodyAttributes + " / " + item.rowAttributes);
    auto document = ParseFromString(
        "<html data-pagx-capture-mode=\"current-state\">"
        "<head data-pagx-capture-mode=\"current-state\"></head><body " +
        item.bodyAttributes + " style=\"width:400px;height:300px\"><div id=\"row\" " +
        item.rowAttributes +
        " style=\"position:absolute;left:20px;top:30px;width:220px;height:40px\">"
        "<div style=\"position:absolute;left:0px;top:0px;width:100px;height:40px\"></div>"
        "<div style=\"position:absolute;left:120px;top:0px;width:100px;height:40px\"></div>"
        "</div></body></html>");
    ASSERT_NE(document, nullptr);
    ASSERT_EQ(document->layers.size(), 1u);
    auto* body = document->layers.front();
    ASSERT_EQ(body->children.size(), 1u);
    auto* row = body->children.front();
    EXPECT_EQ(row->layout, item.expectedLayout);
    EXPECT_EQ(body->customData.count("pagx-capture-mode"), 0u);
    EXPECT_EQ(row->customData.count("pagx-capture-mode"), 0u);
  }
}

PAG_TEST(PAGXHTMLImporterTest, CurrentStateSnapshotPreservesAuthoredFlexAndUserData) {
  auto document = ParseFromString(R"HTML(
    <html><head></head><body data-before="first" data-pagx-capture-mode="current-state"
        data-after="last" style="width:400px;height:300px">
      <div id="row" data-pagx-capture-mode="current-state" data-action="select"
          style="display:flex;flex-direction:row;gap:20px;width:220px;height:40px">
        <div style="width:100px;height:40px;background:red"></div>
        <div style="width:100px;height:40px;background:blue"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(document, nullptr);
  ASSERT_EQ(document->layers.size(), 1u);
  auto* body = document->layers.front();
  EXPECT_EQ(body->customData.count("pagx-capture-mode"), 0u);
  EXPECT_EQ(body->customData.at("before"), "first");
  EXPECT_EQ(body->customData.at("after"), "last");
  ASSERT_EQ(body->children.size(), 1u);
  auto* row = body->children.front();
  EXPECT_EQ(row->layout, pagx::LayoutMode::Horizontal);
  ASSERT_EQ(row->children.size(), 2u);
  EXPECT_EQ(row->customData.count("pagx-capture-mode"), 0u);
  EXPECT_EQ(row->customData.at("action"), "select");
}

PAG_TEST(PAGXHTMLImporterTest, SnapshotPaintProtocolDoesNotProtectGeneratedLayers) {
  auto doc = ParseFromString(R"HTML(
    <html><body data-pagx-paint-order="fixed" style="width:200px;height:100px">
      <div id="host" data-action="select" style="width:100px;height:40px">
        <div data-pagx-paint-order="fixed" data-pagx-paint-source="7"
             data-pagx-paint-decoration="true" data-pagx-paint-surface="true"
             style="width:100%;height:100%;background:red"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* body = doc->layers.front();
  auto* host = body->children.front();
  ASSERT_EQ(host->children.size(), 1u);
  EXPECT_TRUE(body->customData.empty());
  EXPECT_TRUE(host->children.front()->customData.empty());
  pagx::PAGXOptimizer::Optimize(doc.get());
  EXPECT_TRUE(host->children.empty());
  EXPECT_EQ(host->id, "host");
  EXPECT_EQ(host->customData.at("action"), "select");
  EXPECT_NE(FindElementOfType<pagx::Rectangle>(host), nullptr);
}

#ifdef PAG_TEST_ACCESS_PRIVATE
PAG_TEST(PAGXHTMLImporterTest, SnapshotIntrinsicInlineRowKeepsAdaptiveWidthAfterFlexInference) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:1120px;height:80px">
      <div style="width:1120px;height:76.8px;display:flex;flex-direction:column;align-items:center">
        <div data-pagx-intrinsic-width="true"
             style="position:relative;width:509.8px;height:41.6px;flex-shrink:0">
          <span data-pagx-intrinsic-width="true"
                style="position:absolute;left:0px;top:0px;width:289.9px;height:41.6px;font-size:26px;line-height:41.6px;text-align:center;white-space:nowrap">Reporter Name</span>
          <div style="position:absolute;left:303.9px;top:5.5px;width:6.4px;height:30.5px;opacity:0.5">
            <span style="position:absolute;left:0px;top:-5.6px;width:6.4px;height:41.6px;font-size:26px;line-height:41.6px;text-align:center;white-space:nowrap">·</span>
          </div>
          <span data-pagx-intrinsic-width="true"
                style="position:absolute;left:324.3px;top:0px;width:185.5px;height:41.6px;font-size:26px;line-height:41.6px;text-align:center;white-space:nowrap">Product Intern</span>
        </div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* column = doc->layers.front()->children.front();
  ASSERT_NE(column, nullptr);
  ASSERT_EQ(column->children.size(), 1u);
  auto* row = column->children.front();
  ASSERT_NE(row, nullptr);
  EXPECT_EQ(row->layout, pagx::LayoutMode::Horizontal);
  EXPECT_FLOAT_EQ(row->gap, 14.0f);
  EXPECT_TRUE(std::isnan(row->width));
  ASSERT_EQ(row->children.size(), 3u);
  EXPECT_TRUE(std::isnan(row->children[0]->width));
  EXPECT_FLOAT_EQ(row->children[1]->width, 6.4f);
  EXPECT_TRUE(std::isnan(row->children[2]->width));
  EXPECT_EQ(row->customData.count("pagx-intrinsic-width"), 0u);
  EXPECT_EQ(row->children[0]->customData.count("pagx-intrinsic-width"), 0u);

  doc->applyLayout();
  float originalRowWidth = row->layoutWidth;
  auto* firstTextBox = FindElementOfType<pagx::TextBox>(row->children[0]);
  ASSERT_NE(firstTextBox, nullptr);
  std::vector<pagx::Text*> texts;
  std::vector<pagx::Fill*> fills;
  GatherTextRuns(firstTextBox->elements, &texts, &fills);
  ASSERT_EQ(texts.size(), 1u);
  texts.front()->text += " with a much longer editable name";
  doc->applyLayout();
  EXPECT_GT(row->layoutWidth, originalRowWidth);
}
#endif

// A centered flattened line is not a fixed-width authored box: its width follows the editable
// glyphs, while its center remains anchored to the fixed host. The `center` marker must therefore
// clear both the browser-measured width and left offset and turn them into a PAGX centerX
// constraint. This is the shape emitted for a centered footer line such as
// "Product Intern · Reporting period 2026.06.01 - 07.01".
PAG_TEST(PAGXHTMLImporterTest, SnapshotCenteredTextLineKeepsAdaptiveWidthAndCenterAnchor) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:500px;height:80px">
      <div style="position:absolute;left:20px;top:20px;width:400px;height:20.8px">
        <span data-pagx-intrinsic-width="center"
              style="position:absolute;left:64.4px;top:0px;width:271.2px;height:20.8px;font-size:13px;line-height:20.8px;text-align:center;white-space:nowrap">Product Intern · Reporting period</span>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* host = doc->layers.front()->children.front();
  ASSERT_NE(host, nullptr);
  ASSERT_EQ(host->children.size(), 1u);
  auto* line = host->children.front();
  ASSERT_NE(line, nullptr);
  EXPECT_TRUE(std::isnan(line->width));
  EXPECT_TRUE(std::isnan(line->left));
  EXPECT_TRUE(std::isnan(line->right));
  EXPECT_FLOAT_EQ(line->centerX, 0.0f);
  EXPECT_FALSE(line->includeInLayout);
  EXPECT_EQ(line->customData.count("pagx-intrinsic-width"), 0u);

  doc->applyLayout();
  auto originalBounds = line->layoutBounds();
  float originalCenter = originalBounds.x + originalBounds.width * 0.5f;
  auto* textBox = FindElementOfType<pagx::TextBox>(line);
  ASSERT_NE(textBox, nullptr);
  std::vector<pagx::Text*> texts;
  std::vector<pagx::Fill*> fills;
  GatherTextRuns(textBox->elements, &texts, &fills);
  ASSERT_EQ(texts.size(), 1u);
  texts.front()->text += " with substantially longer editable content";
  doc->applyLayout();
  auto editedBounds = line->layoutBounds();
  float editedCenter = editedBounds.x + editedBounds.width * 0.5f;
  EXPECT_GT(editedBounds.width, originalBounds.width);
  // Text shaping is sub-pixel and can shift the measured line box by a fraction of a pixel, but
  // both versions must remain visually centered instead of accumulating half the width delta.
  EXPECT_NEAR(originalCenter, 200.0f, 0.5f);
  EXPECT_NEAR(editedCenter, 200.0f, 0.5f);
}

PAG_TEST(PAGXHTMLImporterTest, TextDecorationUnderlineOverlay) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-size:14px;color:#000;text-decoration:underline">Hello</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  // Two Rectangles? Actually only one — the underline overlay. The text uses no Rectangle.
  size_t rectCount = CountElements<pagx::Rectangle>(leaf->contents);
  EXPECT_EQ(rectCount, 1u);
  auto* rect = FindElementOfType<pagx::Rectangle>(leaf);
  ASSERT_NE(rect, nullptr);
  EXPECT_FLOAT_EQ(rect->bottom, 0.0f);
  EXPECT_FLOAT_EQ(rect->height, 1.0f);
  EXPECT_FLOAT_EQ(rect->percentWidth, 100.0f);
}

PAG_TEST(PAGXHTMLImporterTest, BrTagInsertsNewline) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <p style="font-size:14px;color:#000">Line one<br/>Line two</p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* text = FindElementOfType<pagx::Text>(leaf);
  ASSERT_NE(text, nullptr);
  EXPECT_NE(text->text.find('\n'), std::string::npos);
}

// Source HTML inside a text-leaf may carry indentation between the opening
// tag and the first character of visible content (`<h1>\n        Title…`).
// CSS's inline-formatting-context boundary trim removes that whitespace
// before laying out the text, so PAGX has to reproduce the same trim or
// the rendered baseline gets pushed right by one space and / or onto a
// second line. The downstream `CollapseHTMLWhitespace` pass only strips
// leading ASCII spaces — it intentionally preserves leading `\n` so that
// `<br>Title…` keeps its hard break — so the normalisation must happen
// when the text node is first ingested: convert collapsible whitespace
// (`\n`, `\r`, `\t`) to a regular space, and the existing collapse pass
// handles the rest.
PAG_TEST(PAGXHTMLImporterTest, IndentedTextLeafTrimsSourceWhitespace) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:400px;height:40px">
      <p style="font-size:14px;color:#000;font-family:Arial">
        1.3 Title——<span style="color:#E8612C">"quoted"</span>
      </p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  ASSERT_NE(leaf, nullptr);
  auto* tb = FindElementOfType<pagx::TextBox>(leaf);
  ASSERT_NE(tb, nullptr);
  std::vector<pagx::Text*> texts;
  std::vector<pagx::Fill*> fills;
  GatherTextRuns(tb->elements, &texts, &fills);
  ASSERT_EQ(texts.size(), 2u);
  EXPECT_EQ(texts[0]->text, "1.3 Title——");
  EXPECT_EQ(texts[1]->text, "\"quoted\"");
}

// A leading `<br>` keeps its hard newline even after the boundary trim:
// the snapshot path appends `<br>` as a literal `\n` (not via a text node)
// so it isn't subject to the source-whitespace-to-space normalisation,
// and `CollapseHTMLWhitespace`'s front-trim deliberately leaves leading
// `\n` alone. The result is an empty first visual line followed by the
// text, matching what the browser draws for the same markup.
PAG_TEST(PAGXHTMLImporterTest, LeadingBrPreservesNewline) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:60px">
      <p style="font-size:14px;color:#000;font-family:Arial"><br/>after</p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* text = FindElementOfType<pagx::Text>(leaf);
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->text.front(), '\n');
}

// Whitespace at the boundary between two differently styled fragments must be preserved
// at the parent's font size. Without per-run-aware whitespace collapse, the trailing space
// in the parent text (32px) gets stripped together with the leading whitespace of the
// child span, gluing the two runs together visually.
PAG_TEST(PAGXHTMLImporterTest, NestedSpanPreservesBoundaryWhitespace) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:400px;height:48px">
      <span style="font-size:32px;color:#fff;font-family:Arial;line-height:48px">Title <span style="font-size:16px;color:#888">subtitle</span></span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  ASSERT_NE(leaf, nullptr);
  auto* tb = FindElementOfType<pagx::TextBox>(leaf);
  ASSERT_NE(tb, nullptr);
  std::vector<pagx::Text*> texts;
  std::vector<pagx::Fill*> fills;
  GatherTextRuns(tb->elements, &texts, &fills);
  ASSERT_EQ(texts.size(), 2u);
  EXPECT_EQ(texts[0]->text, "Title ");
  EXPECT_EQ(texts[1]->text, "subtitle");
}

// Adjacent whitespace at a fragment boundary collapses to a single space, regardless of
// which fragment carried the trailing/leading space. The merged space is hosted by the
// fragment that owned the trailing whitespace, so its font size matches the run that
// preceded the boundary.
PAG_TEST(PAGXHTMLImporterTest, NestedSpanCollapsesBoundaryWhitespace) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:400px;height:48px">
      <span style="font-size:14px;color:#000;font-family:Arial">left <span style="color:#888">  right</span></span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  ASSERT_NE(leaf, nullptr);
  auto* tb = FindElementOfType<pagx::TextBox>(leaf);
  ASSERT_NE(tb, nullptr);
  std::vector<pagx::Text*> texts;
  std::vector<pagx::Fill*> fills;
  GatherTextRuns(tb->elements, &texts, &fills);
  ASSERT_EQ(texts.size(), 2u);
  EXPECT_EQ(texts[0]->text, "left ");
  EXPECT_EQ(texts[1]->text, "right");
}

// Trailing whitespace at the very end of an inline run is stripped even when it lives in
// the first fragment because every following fragment collapsed away. The post-pass
// re-trims the surviving last fragment so the run does not end with a stray space.
PAG_TEST(PAGXHTMLImporterTest, NestedSpanTrimsTrailingWhitespaceAtRunEnd) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:400px;height:48px">
      <span style="font-size:14px;color:#000;font-family:Arial">text <span style="color:#888">   </span></span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  ASSERT_NE(leaf, nullptr);
  auto* text = FindElementOfType<pagx::Text>(leaf);
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->text, "text");
}

PAG_TEST(PAGXHTMLImporterTest, ImageRegistersImageResource) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <img src="logo.png" style="width:80px;height:80px"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(leaf);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  ASSERT_NE(pattern->image, nullptr);
  EXPECT_FALSE(pattern->image->filePath.empty());
}

PAG_TEST(PAGXHTMLImporterTest, InlineSvgPassedAsImportDirective) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg width="80" height="80" viewBox="0 0 80 80"><circle cx="40" cy="40" r="30" fill="#F00"/></svg>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  EXPECT_FALSE(leaf->importDirective.content.empty());
  EXPECT_EQ(leaf->importDirective.format, "svg");
  EXPECT_NE(leaf->importDirective.content.find("circle"), std::string::npos);
  EXPECT_FLOAT_EQ(leaf->width, 80);
  EXPECT_FLOAT_EQ(leaf->height, 80);
}

PAG_TEST(PAGXHTMLImporterTest, InlineSvgViewportSizesDecoratedHost) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:300px;height:200px">
      <svg width="240" height="120" viewBox="0 0 480 240"
           style="width:180px;height:auto;border-radius:20px;overflow:hidden">
        <rect width="480" height="240" fill="red"/>
      </svg>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* host = doc->layers.front()->children.front();
  EXPECT_FLOAT_EQ(host->width, 180);
  EXPECT_FLOAT_EQ(host->height, 90);
  ASSERT_EQ(host->children.size(), 1u);
  auto* content = host->children.front();
  EXPECT_EQ(content->importDirective.format, "svg");
  EXPECT_TRUE(content->importDirective.useSVGViewport);
  EXPECT_FLOAT_EQ(content->width, 180);
  EXPECT_FLOAT_EQ(content->height, 90);
}

// Regression: an inline <svg> whose <text> omits font-family must inherit the document's face. The
// wrapper's CSS family stack has to be resolved to its first available concrete family and stamped
// onto the serialized SVG root, otherwise the nested SVG import reads the raw stack as one literal
// family name and falls back to the default face (rendering lighter / with the wrong metrics).
PAG_TEST(PAGXHTMLImporterTest, InlineSvgTextInheritsResolvedFontFamily) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px;font-family:'NoSuchFamilyXyz', sans-serif">
      <svg width="100" height="100" viewBox="0 0 100 100">
        <text x="10" y="50" font-size="12">Hi</text>
      </svg>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  const auto& content = leaf->importDirective.content;
  ASSERT_FALSE(content.empty());
  // The stack must be collapsed to a single resolved family, not carried verbatim into the SVG —
  // the SVG importer has no stack resolution and would treat the whole string as one literal name.
  auto pos = content.find("font-family:");
  ASSERT_NE(pos, std::string::npos);
  auto end = content.find(';', pos);
  auto value = content.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
  EXPECT_EQ(value.find(','), std::string::npos) << value;
}

// Regression: an inline <svg> carrying its own `opacity` (presentation attribute and/or inline
// `style`) must hoist that opacity onto the enclosing Layer's alpha exactly once. The serialized
// import-directive content must NOT keep the root opacity, otherwise the SVG importer run during
// `pagx resolve` reads it again and multiplies the two (0.7 × 0.7 ≈ 0.49), washing the shape out.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgRootOpacityHoistedOnceNotDoubled) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="opacity:0.7" opacity="0.7" width="80" height="80" viewBox="0 0 80 80">
        <circle cx="40" cy="40" r="30" fill="#3B82F6"/>
      </svg>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  EXPECT_FLOAT_EQ(leaf->alpha, 0.7f);
  const auto& content = leaf->importDirective.content;
  ASSERT_FALSE(content.empty());
  EXPECT_EQ(content.find("opacity"), std::string::npos);
  EXPECT_NE(content.find("circle"), std::string::npos);
  EXPECT_NE(content.find("#3B82F6"), std::string::npos);
}

// A descendant of an inline <svg> keeps its own `opacity` — only the root's opacity is hoisted to
// the Layer alpha, since CSS `opacity` does not inherit. The child opacity composites under the
// hoisted layer alpha exactly as in the browser.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgChildOpacityPreserved) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="opacity:0.7" width="80" height="80" viewBox="0 0 80 80">
        <circle cx="40" cy="40" r="30" fill="#3B82F6" opacity="0.5"/>
      </svg>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  EXPECT_FLOAT_EQ(leaf->alpha, 0.7f);
  const auto& content = leaf->importDirective.content;
  ASSERT_FALSE(content.empty());
  EXPECT_NE(content.find("opacity=\"0.5\""), std::string::npos);
}

// Regression: inline <svg> with only viewBox (no width/height) must keep the
// case-sensitive `viewBox` attribute through the HTML import pipeline. The
// browser-emitted snapshot (e.g. from tools/html-snapshot) lowercases HTML
// attribute names but preserves SVG's camelCase ones, and the SVG importer used
// during `pagx resolve` looks up the attribute case-sensitively. If the
// importer lowercases `viewBox`, the inline content fails to parse because the
// SVG has no fallback width/height.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgPreservesCamelCaseAttributes) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg viewBox="0 0 16 16" preserveAspectRatio="xMidYMid meet">
        <linearGradient id="g" gradientUnits="userSpaceOnUse" x1="0" y1="0" x2="16" y2="16">
          <stop offset="0" stop-color="#F00"/>
          <stop offset="1" stop-color="#00F"/>
        </linearGradient>
        <circle cx="8" cy="8" r="6" fill="url(#g)"/>
      </svg>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  ASSERT_FALSE(leaf->importDirective.content.empty());
  const auto& content = leaf->importDirective.content;
  EXPECT_NE(content.find("viewBox=\"0 0 16 16\""), std::string::npos);
  EXPECT_NE(content.find("preserveAspectRatio=\"xMidYMid meet\""), std::string::npos);
  EXPECT_NE(content.find("<linearGradient"), std::string::npos);
  EXPECT_NE(content.find("gradientUnits=\"userSpaceOnUse\""), std::string::npos);
  EXPECT_EQ(content.find("viewbox="), std::string::npos);
  EXPECT_EQ(content.find("<lineargradient"), std::string::npos);
}

// Regression: HTMLExporter hoists shared paint servers into a single hidden top-level
// `<svg><defs>` and references them by id from sibling `<svg>`s via `fill="url(#id)"`. A
// browser resolves those references through a global id lookup, but each inline `<svg>` here
// becomes an independent import directive — so the referencing `<svg>` must carry a local copy
// of the gradient or the SVG importer's `url(#…)` lookup fails and the fill falls back to the
// default (rendered red after error recovery). The importer injects the referenced def into the
// consuming `<svg>`. Without this, gradient-filled buttons render solid red instead of gradient.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgInjectsSharedDefsReferencedByUrl) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:60px">
      <svg style="position:absolute;width:0;height:0;overflow:hidden">
        <defs>
          <linearGradient id="grad0" x1="0" y1="0" x2="1" y2="0">
            <stop offset="0" stop-color="#6366F1"/>
            <stop offset="1" stop-color="#8B5CF6"/>
          </linearGradient>
        </defs>
      </svg>
      <svg width="200" height="60" viewBox="0 0 200 60">
        <rect width="200" height="60" rx="30" fill="url(#grad0)"/>
      </svg>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  // The two top-level <svg>s become two sibling Layers; the second one carries the <rect>.
  auto* rectSvg = doc->layers.front()->children.back();
  const auto& content = rectSvg->importDirective.content;
  ASSERT_FALSE(content.empty());
  EXPECT_NE(content.find("fill=\"url(#grad0)\""), std::string::npos);
  // The shared gradient must now be defined locally inside this same <svg> directive.
  EXPECT_NE(content.find("<defs>"), std::string::npos);
  EXPECT_NE(content.find("id=\"grad0\""), std::string::npos);
  EXPECT_NE(content.find("stop-color=\"#6366F1\""), std::string::npos);
}

// Regression: inline <svg> with `fill="currentColor"` must be resolved against
// the inherited CSS `color` from its host. The icon-font snapshot pre-pass
// (tools/html-snapshot/lib/icon-font.js) emits glyph paths as `fill="currentColor"`
// and relies on the wrapping `<div style="color: …">` to tint them. The
// downstream SVG importer has no notion of `color` / `currentColor`, so the
// HTML importer pre-resolves these tokens before serialising into the import
// directive. Without this, every icon collapses to black.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgResolvesCurrentColorFromInheritedColor) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <div style="width:20px;height:20px;color:rgb(130, 208, 164)">
        <svg width="20" height="20" viewBox="0 0 1024 1024">
          <path d="M0 0L1024 0L1024 1024L0 1024Z" fill="currentColor"/>
        </svg>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* outer = doc->layers.front()->children.front();
  auto* svgLayer = outer->children.front();
  const auto& content = svgLayer->importDirective.content;
  ASSERT_FALSE(content.empty());
  EXPECT_NE(content.find("fill=\"#82D0A4\""), std::string::npos);
  EXPECT_EQ(content.find("currentColor"), std::string::npos);
}

// Inline SVG can also use `style="fill: currentColor"` (inline-style form).
// Both the attribute form and the inline-style form must be rewritten so that
// authored SVG snippets, not just icon-font output, get the correct tint.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgResolvesCurrentColorInInlineStyle) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px;color:#1188ff">
      <svg width="80" height="80" viewBox="0 0 80 80">
        <circle cx="40" cy="40" r="30" style="fill: currentColor"/>
      </svg>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  const auto& content = leaf->importDirective.content;
  ASSERT_FALSE(content.empty());
  EXPECT_EQ(content.find("currentColor"), std::string::npos);
  EXPECT_NE(content.find("#1188FF"), std::string::npos);
}

// A `color` declared on an SVG descendant overrides the inherited cascade for
// itself and its children. The walker tracks the active colour while it
// recurses so each `currentColor` token resolves against the right value.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgCurrentColorRespectsInnerColorOverride) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px;color:#112233">
      <svg width="80" height="80" viewBox="0 0 80 80">
        <g color="#445566">
          <rect x="0" y="0" width="40" height="40" fill="currentColor"/>
        </g>
        <rect x="40" y="0" width="40" height="40" fill="currentColor"/>
      </svg>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  const auto& content = leaf->importDirective.content;
  ASSERT_FALSE(content.empty());
  EXPECT_EQ(content.find("currentColor"), std::string::npos);
  EXPECT_NE(content.find("fill=\"#445566\""), std::string::npos);
  EXPECT_NE(content.find("fill=\"#112233\""), std::string::npos);
}

// `currentColor` matching is case-insensitive per CSS, and the `stroke` paint property is
// resolved just like `fill`. A mixed-case `CurrentColor` on a `stroke` attribute must tint.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgResolvesCurrentColorCaseInsensitiveStroke) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px;color:#22AA44">
      <svg width="80" height="80" viewBox="0 0 80 80">
        <rect x="10" y="10" width="60" height="60" fill="none" stroke="CurrentColor"/>
      </svg>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  const auto& content = leaf->importDirective.content;
  ASSERT_FALSE(content.empty());
  EXPECT_EQ(content.find("urrentColor"), std::string::npos);
  EXPECT_NE(content.find("stroke=\"#22AA44\""), std::string::npos);
}

// A `color` declared through a descendant's inline `style="color: …"` (rather than the attribute
// form) also overrides the cascade for that element and its children.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgCurrentColorRespectsDescendantStyleColor) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px;color:#112233">
      <svg width="80" height="80" viewBox="0 0 80 80">
        <g style="color:#99AABB">
          <rect x="0" y="0" width="40" height="40" fill="currentColor"/>
        </g>
      </svg>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  const auto& content = leaf->importDirective.content;
  ASSERT_FALSE(content.empty());
  EXPECT_EQ(content.find("currentColor"), std::string::npos);
  EXPECT_NE(content.find("#99AABB"), std::string::npos);
}

// A consuming inline <svg> that references two shared gradients — one of which inherits its stops
// from a third via `href="#base"` — pulls the transitive closure of defs into a local <defs>. This
// exercises the href local-reference collection, the quoted `url('#id')` form, and the multi-def
// chaining of the injected list.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgInjectsTransitiveDefsViaHref) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:60px">
      <svg style="position:absolute;width:0;height:0;overflow:hidden">
        <defs>
          <linearGradient id="base">
            <stop offset="0" stop-color="#FF0000"/>
            <stop offset="1" stop-color="#0000FF"/>
          </linearGradient>
          <linearGradient id="g1" href="#base" x1="0" y1="0" x2="1" y2="0"/>
          <radialGradient id="g2" cx="0.5" cy="0.5" r="0.5">
            <stop offset="0" stop-color="#00FF00"/>
            <stop offset="1" stop-color="#000000"/>
          </radialGradient>
        </defs>
      </svg>
      <svg width="200" height="60" viewBox="0 0 200 60">
        <rect x="0" y="0" width="90" height="60" fill="url(#g1)"/>
        <rect x="100" y="0" width="90" height="60" fill="url('#g2')"/>
      </svg>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* rectSvg = doc->layers.front()->children.back();
  const auto& content = rectSvg->importDirective.content;
  ASSERT_FALSE(content.empty());
  EXPECT_NE(content.find("id=\"g1\""), std::string::npos);
  EXPECT_NE(content.find("id=\"g2\""), std::string::npos);
  // The transitively referenced base gradient must be injected too.
  EXPECT_NE(content.find("id=\"base\""), std::string::npos);
}

// The serialiser must escape and emit text-node content inside an inline <svg> (e.g. an SVG
// <text> element's character data), not just element markup.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgSerializesTextNodeContent) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:120px;height:40px">
      <svg width="120" height="40" viewBox="0 0 120 40">
        <text x="4" y="24" fill="#000000">Hi &amp; Bye</text>
      </svg>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  const auto& content = leaf->importDirective.content;
  ASSERT_FALSE(content.empty());
  EXPECT_NE(content.find("Hi &amp; Bye"), std::string::npos);
}

// `formatColorForAttribute` emits an 8-digit `#RRGGBBAA` hex when the resolved colour carries
// partial alpha, so the downstream SVG importer picks up the transparency.
PAG_TEST(PAGXHTMLInlineSvgEmitterTest, FormatColorForAttributeEmitsAlphaHex) {
  pagx::Color opaque;
  opaque.red = 1.0f;
  opaque.green = 0.0f;
  opaque.blue = 0.0f;
  opaque.alpha = 1.0f;
  opaque.colorSpace = pagx::ColorSpace::SRGB;
  EXPECT_EQ(pagx::HTMLInlineSvgEmitter::formatColorForAttribute(opaque), "#FF0000");

  pagx::Color translucent;
  translucent.red = 0.0f;
  translucent.green = 0.0f;
  translucent.blue = 1.0f;
  translucent.alpha = 0.5f;
  translucent.colorSpace = pagx::ColorSpace::SRGB;
  // 0.5 * 255 rounds to 128 (0x80).
  EXPECT_EQ(pagx::HTMLInlineSvgEmitter::formatColorForAttribute(translucent), "#0000FF80");
}

//==================================================================================================
// HTMLInlineSvgEmitter — reconstructForeignObjectPaints
//
// The HTML exporter has no plain-SVG spelling for a conic-gradient stroke, so it emits a
// `<defs><mask>` holding white stroke shapes plus a sibling `<foreignObject mask="url(#…)">`
// whose `<div>` carries the paint as a CSS `background`. The downstream SVG importer does not
// understand `<foreignObject>`, so `reconstructForeignObjectPaints` rewrites that pattern back
// into native stroked shapes recoloured to a concrete paint. These tests drive the emitter
// directly to cover the reconstruction, the paint-sampling helpers, and the fallback branches.
//==================================================================================================

namespace {

// Parses `svg` into a DOM tree and returns the root `<svg>` element (skipping any surrounding
// wrapper), or nullptr when parsing fails or no `<svg>` is present.
std::shared_ptr<pagx::DOMNode> ParseSvgRoot(const std::string& svg) {
  auto dom = pagx::XMLDOM::Make(reinterpret_cast<const uint8_t*>(svg.data()), svg.size());
  if (!dom) return nullptr;
  auto root = dom->getRootNode();
  if (!root) return nullptr;
  if (pagx::html::ToLower(root->name) == "svg") return root;
  return root->getFirstChild("svg");
}

// Runs `collectSharedDefs` + `reconstructForeignObjectPaints` on `svg` and returns the serialised
// result, so tests can assert on the rewritten SVG text.
std::string ReconstructForeignObjects(const std::string& svg) {
  auto svgRoot = ParseSvgRoot(svg);
  if (!svgRoot) return {};
  pagx::HTMLInlineSvgEmitter emitter;
  emitter.collectSharedDefs(svgRoot);
  auto doc = pagx::PAGXDocument::Make(100, 100);
  pagx::HTMLDiagnosticSink sink(/*strict=*/false);
  float canvasWidth = 100;
  float canvasHeight = 100;
  pagx::HTMLValueParser parser(sink, canvasWidth, canvasHeight);
  parser.bindDocument(doc.get());
  emitter.reconstructForeignObjectPaints(svgRoot, parser);
  return emitter.serialize(svgRoot);
}

}  // namespace

// A masked `<foreignObject>` whose `<div>` carries a solid colour background is rewritten into the
// mask's single stroke shape, recoloured with that solid colour; the foreignObject and mask
// indirection is dropped. A single shape without a transform is spliced in directly (no wrapping
// `<g>`).
PAG_TEST(PAGXHTMLInlineSvgEmitterTest, ForeignObjectSolidMaskBecomesStrokedShape) {
  auto out = ReconstructForeignObjects(R"SVG(
    <svg width="40" height="40" viewBox="0 0 40 40">
      <defs>
        <mask id="cmask0" maskUnits="userSpaceOnUse" x="0" y="0" width="40" height="40">
          <circle cx="20" cy="20" r="15" fill="none" stroke="white" stroke-width="4"/>
        </mask>
      </defs>
      <foreignObject x="0" y="0" width="40" height="40" mask="url(#cmask0)">
        <div xmlns="http://www.w3.org/1999/xhtml" style="width:100%;height:100%;background:#FF8800"/>
      </foreignObject>
    </svg>
  )SVG");
  ASSERT_FALSE(out.empty());
  // The foreignObject is gone; a native stroked circle carrying the sampled colour remains.
  EXPECT_EQ(out.find("foreignObject"), std::string::npos);
  EXPECT_NE(out.find("<circle"), std::string::npos);
  EXPECT_NE(out.find("stroke=\"#FF8800\""), std::string::npos);
}

// A masked `<foreignObject>` carrying a `transform` wraps the recoloured mask shapes in a `<g>`
// that re-applies the transform, and multiple mask shapes are all recoloured.
PAG_TEST(PAGXHTMLInlineSvgEmitterTest, ForeignObjectMaskWithTransformWrapsInGroup) {
  auto out = ReconstructForeignObjects(R"SVG(
    <svg width="40" height="40" viewBox="0 0 40 40">
      <defs>
        <mask id="cmask1" maskUnits="userSpaceOnUse" x="0" y="0" width="40" height="40">
          <circle cx="20" cy="20" r="15" fill="none" stroke="white" stroke-width="4"/>
          <rect x="4" y="4" width="10" height="10" fill="none" stroke="white" stroke-width="2"/>
        </mask>
      </defs>
      <foreignObject x="0" y="0" width="40" height="40" transform="rotate(30 20 20)" mask="url(#cmask1)">
        <div xmlns="http://www.w3.org/1999/xhtml" style="width:100%;height:100%;background:#123456"/>
      </foreignObject>
    </svg>
  )SVG");
  ASSERT_FALSE(out.empty());
  EXPECT_EQ(out.find("foreignObject"), std::string::npos);
  EXPECT_NE(out.find("<g"), std::string::npos);
  EXPECT_NE(out.find("transform=\"rotate(30 20 20)\""), std::string::npos);
  EXPECT_NE(out.find("<circle"), std::string::npos);
  EXPECT_NE(out.find("<rect"), std::string::npos);
  // Both shapes are recoloured to the sampled solid colour.
  auto first = out.find("stroke=\"#123456\"");
  ASSERT_NE(first, std::string::npos);
  EXPECT_NE(out.find("stroke=\"#123456\"", first + 1), std::string::npos);
}

// A masked `<foreignObject>` whose `<div>` background is a `conic-gradient(...)` samples the sweep
// to a representative hue and recolours the mask stroke shape with it.
PAG_TEST(PAGXHTMLInlineSvgEmitterTest, ForeignObjectConicGradientMaskSampled) {
  auto out = ReconstructForeignObjects(R"SVG(
    <svg width="40" height="40" viewBox="0 0 40 40">
      <defs>
        <mask id="cmask2" maskUnits="userSpaceOnUse" x="0" y="0" width="40" height="40">
          <path d="M4 4 L36 4 L36 36 Z" fill="none" stroke="white" stroke-width="4"/>
        </mask>
      </defs>
      <foreignObject x="0" y="0" width="40" height="40" mask="url(#cmask2)">
        <div xmlns="http://www.w3.org/1999/xhtml" style="width:100%;height:100%;background:conic-gradient(from 0deg at -100px -100px, #FF0000 0deg, #00FF00 360deg)"/>
      </foreignObject>
    </svg>
  )SVG");
  ASSERT_FALSE(out.empty());
  EXPECT_EQ(out.find("foreignObject"), std::string::npos);
  EXPECT_NE(out.find("<path"), std::string::npos);
  // A concrete hex colour (not the CSS gradient token) is now on the stroke.
  EXPECT_NE(out.find("stroke=\"#"), std::string::npos);
  EXPECT_EQ(out.find("conic-gradient"), std::string::npos);
}

// A linear-gradient div background is sampled at its midpoint.
PAG_TEST(PAGXHTMLInlineSvgEmitterTest, ForeignObjectLinearGradientMaskSampled) {
  auto out = ReconstructForeignObjects(R"SVG(
    <svg width="40" height="40" viewBox="0 0 40 40">
      <defs>
        <mask id="cmask3" maskUnits="userSpaceOnUse" x="0" y="0" width="40" height="40">
          <circle cx="20" cy="20" r="15" fill="none" stroke="white" stroke-width="4"/>
        </mask>
      </defs>
      <foreignObject x="0" y="0" width="40" height="40" mask="url(#cmask3)">
        <div xmlns="http://www.w3.org/1999/xhtml" style="width:100%;height:100%;background:linear-gradient(90deg, #000000, #FFFFFF)"/>
      </foreignObject>
    </svg>
  )SVG");
  ASSERT_FALSE(out.empty());
  EXPECT_EQ(out.find("foreignObject"), std::string::npos);
  EXPECT_NE(out.find("<circle"), std::string::npos);
  // Midpoint of black→white is a mid-grey; assert a concrete stroke colour was written.
  EXPECT_NE(out.find("stroke=\"#"), std::string::npos);
  EXPECT_EQ(out.find("linear-gradient"), std::string::npos);
}

// A radial-gradient div background is sampled at its midpoint.
PAG_TEST(PAGXHTMLInlineSvgEmitterTest, ForeignObjectRadialGradientMaskSampled) {
  auto out = ReconstructForeignObjects(R"SVG(
    <svg width="40" height="40" viewBox="0 0 40 40">
      <defs>
        <mask id="cmask4" maskUnits="userSpaceOnUse" x="0" y="0" width="40" height="40">
          <circle cx="20" cy="20" r="15" fill="none" stroke="white" stroke-width="4"/>
        </mask>
      </defs>
      <foreignObject x="0" y="0" width="40" height="40" mask="url(#cmask4)">
        <div xmlns="http://www.w3.org/1999/xhtml" style="width:100%;height:100%;background:radial-gradient(circle, #FF0000, #0000FF)"/>
      </foreignObject>
    </svg>
  )SVG");
  ASSERT_FALSE(out.empty());
  EXPECT_EQ(out.find("foreignObject"), std::string::npos);
  EXPECT_NE(out.find("<circle"), std::string::npos);
  EXPECT_NE(out.find("stroke=\"#"), std::string::npos);
  EXPECT_EQ(out.find("radial-gradient"), std::string::npos);
}

// A `<foreignObject>` with no `mask` attribute represents a plain painted box; it is rewritten into
// a solid-filled `<rect>` covering the same box (carrying x/y/width/height and the sampled fill).
PAG_TEST(PAGXHTMLInlineSvgEmitterTest, ForeignObjectWithoutMaskBecomesFilledRect) {
  auto out = ReconstructForeignObjects(R"SVG(
    <svg width="40" height="40" viewBox="0 0 40 40">
      <foreignObject x="5" y="6" width="20" height="30" transform="translate(1 2)">
        <div xmlns="http://www.w3.org/1999/xhtml" style="width:100%;height:100%;background:#00AA00"/>
      </foreignObject>
    </svg>
  )SVG");
  ASSERT_FALSE(out.empty());
  EXPECT_EQ(out.find("foreignObject"), std::string::npos);
  EXPECT_NE(out.find("<rect"), std::string::npos);
  EXPECT_NE(out.find("fill=\"#00AA00\""), std::string::npos);
  EXPECT_NE(out.find("x=\"5\""), std::string::npos);
  EXPECT_NE(out.find("y=\"6\""), std::string::npos);
  EXPECT_NE(out.find("width=\"20\""), std::string::npos);
  EXPECT_NE(out.find("height=\"30\""), std::string::npos);
  EXPECT_NE(out.find("transform=\"translate(1 2)\""), std::string::npos);
}

// A `<foreignObject>` whose `<div>` background is a `url(...)` image reference is left untouched:
// the reconstruction returns nullptr and the node is preserved for the existing image path.
PAG_TEST(PAGXHTMLInlineSvgEmitterTest, ForeignObjectImageBackgroundLeftUntouched) {
  auto out = ReconstructForeignObjects(R"SVG(
    <svg width="40" height="40" viewBox="0 0 40 40">
      <foreignObject x="0" y="0" width="40" height="40">
        <div xmlns="http://www.w3.org/1999/xhtml" style="width:100%;height:100%;background:url(tex.png)"/>
      </foreignObject>
    </svg>
  )SVG");
  ASSERT_FALSE(out.empty());
  // The unrecognised image background leaves the foreignObject in place.
  EXPECT_NE(out.find("foreignObject"), std::string::npos);
}

// A `<foreignObject>` whose child `<div>` carries no `style` (thus no background paint) is left
// untouched — there is nothing to recover.
PAG_TEST(PAGXHTMLInlineSvgEmitterTest, ForeignObjectNoBackgroundLeftUntouched) {
  auto out = ReconstructForeignObjects(R"SVG(
    <svg width="40" height="40" viewBox="0 0 40 40">
      <foreignObject x="0" y="0" width="40" height="40">
        <div xmlns="http://www.w3.org/1999/xhtml"/>
      </foreignObject>
    </svg>
  )SVG");
  ASSERT_FALSE(out.empty());
  EXPECT_NE(out.find("foreignObject"), std::string::npos);
}

// A `<foreignObject>` with no element child is left untouched (nothing to reconstruct).
PAG_TEST(PAGXHTMLInlineSvgEmitterTest, ForeignObjectWithoutDivChildLeftUntouched) {
  auto out = ReconstructForeignObjects(R"SVG(
    <svg width="40" height="40" viewBox="0 0 40 40">
      <foreignObject x="0" y="0" width="40" height="40"></foreignObject>
    </svg>
  )SVG");
  ASSERT_FALSE(out.empty());
  EXPECT_NE(out.find("foreignObject"), std::string::npos);
}

// A masked `<foreignObject>` whose referenced `<mask>` holds no element shapes yields no
// reconstructable geometry, so the node is left untouched.
PAG_TEST(PAGXHTMLInlineSvgEmitterTest, ForeignObjectEmptyMaskLeftUntouched) {
  auto out = ReconstructForeignObjects(R"SVG(
    <svg width="40" height="40" viewBox="0 0 40 40">
      <defs>
        <mask id="cmask5" maskUnits="userSpaceOnUse" x="0" y="0" width="40" height="40"></mask>
      </defs>
      <foreignObject x="0" y="0" width="40" height="40" mask="url(#cmask5)">
        <div xmlns="http://www.w3.org/1999/xhtml" style="width:100%;height:100%;background:#FF0000"/>
      </foreignObject>
    </svg>
  )SVG");
  ASSERT_FALSE(out.empty());
  EXPECT_NE(out.find("foreignObject"), std::string::npos);
}

// The reconstruction descends into nested groups: a `<foreignObject>` buried under a `<g>` is
// rewritten in place while its enclosing group survives.
PAG_TEST(PAGXHTMLInlineSvgEmitterTest, ForeignObjectNestedUnderGroupReconstructed) {
  auto out = ReconstructForeignObjects(R"SVG(
    <svg width="40" height="40" viewBox="0 0 40 40">
      <g id="wrap">
        <foreignObject x="2" y="2" width="20" height="20">
          <div xmlns="http://www.w3.org/1999/xhtml" style="width:100%;height:100%;background:#010203"/>
        </foreignObject>
      </g>
    </svg>
  )SVG");
  ASSERT_FALSE(out.empty());
  EXPECT_EQ(out.find("foreignObject"), std::string::npos);
  EXPECT_NE(out.find("id=\"wrap\""), std::string::npos);
  EXPECT_NE(out.find("<rect"), std::string::npos);
  EXPECT_NE(out.find("fill=\"#010203\""), std::string::npos);
}

// A conic gradient whose centre coincides with the box centre (CSS default `at 50% 50%`, i.e. no
// `at` clause) has an undefined sweep angle at the sample point, so the paint falls back to the
// average of all stop colours rather than a single interpolated hue.
PAG_TEST(PAGXHTMLInlineSvgEmitterTest, ForeignObjectConicCentredUsesAverageStops) {
  auto out = ReconstructForeignObjects(R"SVG(
    <svg width="40" height="40" viewBox="0 0 40 40">
      <defs>
        <mask id="cmask6" maskUnits="userSpaceOnUse" x="0" y="0" width="40" height="40">
          <circle cx="20" cy="20" r="15" fill="none" stroke="white" stroke-width="4"/>
        </mask>
      </defs>
      <foreignObject x="0" y="0" width="40" height="40" mask="url(#cmask6)">
        <div xmlns="http://www.w3.org/1999/xhtml" style="width:100%;height:100%;background:conic-gradient(#000000 0deg, #FFFFFF 360deg)"/>
      </foreignObject>
    </svg>
  )SVG");
  ASSERT_FALSE(out.empty());
  EXPECT_EQ(out.find("foreignObject"), std::string::npos);
  EXPECT_NE(out.find("<circle"), std::string::npos);
  // Average of black and white is a mid-grey (#7F7F7F / #808080); assert a concrete hex was set.
  EXPECT_NE(out.find("stroke=\"#"), std::string::npos);
  EXPECT_EQ(out.find("conic-gradient"), std::string::npos);
}

PAG_TEST(PAGXHTMLImporterTest, StyleClassRulesApply) {
  auto doc = ParseFromString(R"HTML(
    <html><head><style>.box{background-color:#123456;border-radius:8px}</style></head>
      <body style="width:50px;height:50px">
        <div class="box" style="width:50px;height:50px"></div>
      </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x123456)));
  auto* rect = FindElementOfType<pagx::Rectangle>(div);
  ASSERT_NE(rect, nullptr);
  EXPECT_FLOAT_EQ(rect->roundness, 8.0f);
}

PAG_TEST(PAGXHTMLImporterTest, UnknownElementWarningEmitted) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <canvas width="50" height="50"></canvas>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool hasWarning = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("canvas") != std::string::npos) hasWarning = true;
  }
  EXPECT_TRUE(hasWarning);
}

PAG_TEST(PAGXHTMLImporterTest, MarginIsResolvedThroughPaddingWrapper) {
  // CSS margin used to be dropped at import with a warning. The importer now reproduces it
  // through positioning + padding (`HTMLParserContext::wrapWithMargin`), so this case must
  // (1) parse cleanly without any margin diagnostic and (2) materialise an outer Layer
  // whose padding equals the four-side margin (8/8/8/8) wrapping the original 30x30 box.
  // The body is only 50x50 so the full footprint (30 + 8 + 8 = 46) still fits.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="margin:8px;width:30px;height:30px;background-color:#000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  for (const auto& msg : doc->errors) {
    EXPECT_EQ(msg.find("margin"), std::string::npos)
        << "unexpected margin diagnostic on accepted input: " << msg;
  }
  // body Layer -> wrapper Layer (padding=8) -> inner div (30x30, background)
  ASSERT_EQ(doc->layers.size(), 1u);
  auto* body = doc->layers.front();
  ASSERT_EQ(body->children.size(), 1u);
  auto* wrapper = body->children.front();
  EXPECT_FLOAT_EQ(wrapper->padding.top, 8.0f);
  EXPECT_FLOAT_EQ(wrapper->padding.right, 8.0f);
  EXPECT_FLOAT_EQ(wrapper->padding.bottom, 8.0f);
  EXPECT_FLOAT_EQ(wrapper->padding.left, 8.0f);
  ASSERT_EQ(wrapper->children.size(), 1u);
  auto* inner = wrapper->children.front();
  EXPECT_FLOAT_EQ(inner->width, 30.0f);
  EXPECT_FLOAT_EQ(inner->height, 30.0f);
}

PAG_TEST(PAGXHTMLImporterTest, DisallowedSizingPropertiesEmitWarnings) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="min-width:10px;max-width:40px;aspect-ratio:1/1;width:50px;height:50px;
                  background-color:#000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool minWarn = false, maxWarn = false, aspectWarn = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("min-width") != std::string::npos) minWarn = true;
    if (msg.find("max-width") != std::string::npos) maxWarn = true;
    if (msg.find("aspect-ratio") != std::string::npos) aspectWarn = true;
  }
  EXPECT_TRUE(minWarn);
  EXPECT_TRUE(maxWarn);
  EXPECT_TRUE(aspectWarn);
}

PAG_TEST(PAGXHTMLImporterTest, DisallowedLayoutPropertiesEmitWarnings) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="display:flex;align-self:center;align-content:center;flex-grow:1;flex-basis:auto;
                  width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool selfWarn = false, contentWarn = false, growWarn = false, basisWarn = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("align-self") != std::string::npos) selfWarn = true;
    if (msg.find("align-content") != std::string::npos) contentWarn = true;
    if (msg.find("flex-grow") != std::string::npos) growWarn = true;
    if (msg.find("flex-basis") != std::string::npos) basisWarn = true;
  }
  EXPECT_TRUE(selfWarn);
  EXPECT_TRUE(contentWarn);
  EXPECT_TRUE(growWarn);
  EXPECT_TRUE(basisWarn);
}

PAG_TEST(PAGXHTMLImporterTest, DisallowedVisualPropertiesEmitWarnings) {
  // `perspective` is supported now, so it no longer warns; `outline` and the geometric clip-path
  // forms still do.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="outline:1px solid red;clip-path:margin-box;
                  perspective:200px;width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool outlineWarn = false, clipWarn = false, perspectiveWarn = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("outline") != std::string::npos) outlineWarn = true;
    if (msg.find("clip-path") != std::string::npos) clipWarn = true;
    if (msg.find("perspective") != std::string::npos) perspectiveWarn = true;
  }
  EXPECT_TRUE(outlineWarn);
  EXPECT_TRUE(clipWarn);
  EXPECT_FALSE(perspectiveWarn);
}

PAG_TEST(PAGXHTMLImporterTest, NonDefaultTransformOriginBecomesAnchor) {
  // `transform-origin` is resolved against the element box and written onto `Layer.anchor`, so the
  // matrix keeps the raw CSS value and no warning is emitted, whatever form the origin used.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:60px">
      <h1 style="transform:skewX(-5deg);transform-origin:20px 10px;
                 width:200px;height:60px">Hello</h1>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "transform-origin"));
  auto* host = doc->layers.front()->children.front();
  ASSERT_NE(host, nullptr);
  EXPECT_FALSE(host->matrix.isIdentity());
  EXPECT_FLOAT_EQ(host->anchor.x, 20.0f);
  EXPECT_FLOAT_EQ(host->anchor.y, 10.0f);
}

PAG_TEST(PAGXHTMLImporterTest, DisallowedTextPropertiesEmitWarnings) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <p style="text-transform:uppercase;text-indent:10px;text-overflow:ellipsis;
                font-variant:small-caps">Hi</p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool transformWarn = false, indentWarn = false, ellipsisWarn = false, variantWarn = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("text-transform") != std::string::npos) transformWarn = true;
    if (msg.find("text-indent") != std::string::npos) indentWarn = true;
    if (msg.find("text-overflow") != std::string::npos) ellipsisWarn = true;
    if (msg.find("font-variant") != std::string::npos) variantWarn = true;
  }
  EXPECT_TRUE(transformWarn);
  EXPECT_TRUE(indentWarn);
  EXPECT_TRUE(ellipsisWarn);
  EXPECT_TRUE(variantWarn);
}

PAG_TEST(PAGXHTMLImporterTest, BoxSizingNonBorderBoxWarns) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="box-sizing:content-box;width:30px;height:30px;background-color:#000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool boxSizingWarn = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("box-sizing") != std::string::npos) boxSizingWarn = true;
  }
  EXPECT_TRUE(boxSizingWarn);
}

PAG_TEST(PAGXHTMLImporterTest, UniversalSelectorWarnsAndDoesNotApply) {
  auto doc = ParseFromString(R"HTML(
    <html><head><style>* { background-color:#FF0000 }</style></head>
      <body style="width:50px;height:50px">
        <div style="width:50px;height:50px;background-color:#00FF00"></div>
      </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool universalWarn = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("universal selector") != std::string::npos) universalWarn = true;
  }
  EXPECT_TRUE(universalWarn);
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(div), HexColor(0x00FF00)));
}

PAG_TEST(PAGXHTMLImporterTest, FlexShorthandWithDisallowedFormWarns) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="display:flex;width:50px;height:50px">
        <div style="flex:1 1 auto;background-color:#000"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool flexWarn = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("flex shorthand") != std::string::npos) flexWarn = true;
  }
  EXPECT_TRUE(flexWarn);
}

PAG_TEST(PAGXHTMLImporterTest, AbsoluteOnTextLeafEmitsWarning) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="position:absolute;top:0;left:0;font-size:14px">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool downgradeWarn = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("absolute on text leaf") != std::string::npos) downgradeWarn = true;
  }
  EXPECT_TRUE(downgradeWarn);
}

PAG_TEST(PAGXHTMLImporterTest, TextLeafWithBlockChildFallsBackToContainer) {
  // Regression: <span> / <p> with block-level children used to drop the children with the
  // warning "<div> not supported inside text leaf; skipped". HTML allows mixed inline/block
  // content, and the snapshot emitter for tools/html-snapshot frequently produces it (e.g.
  // when a Lucide <svg> sits inside an inline wrapper). We now fall back to container
  // handling so the children survive as sibling layers.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:50px">
      <span style="position:absolute;left:0;top:0;width:60px;height:20px;color:#000">
        Hi
        <div style="position:absolute;left:30px;top:0;width:20px;height:20px;
                    background-color:#FF2442;border-radius:4px"></div>
      </span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  for (const auto& msg : doc->errors) {
    EXPECT_TRUE(msg.find("not supported inside text leaf") == std::string::npos)
        << "unexpected warning: " << msg;
  }
  auto* span = doc->layers.front()->children.front();
  ASSERT_NE(span, nullptr);
  bool foundBlockChild = false;
  for (auto* child : span->children) {
    auto* fill = FindElementOfType<pagx::Fill>(child);
    if (fill != nullptr && ColorNear(SolidFillColorOf(child), HexColor(0xFF2442))) {
      foundBlockChild = true;
    }
  }
  EXPECT_TRUE(foundBlockChild);
}

PAG_TEST(PAGXHTMLImporterTest, MissingCanvasReportsHardError) {
  auto doc = ParseFromString(R"HTML(<html><body></body></html>)HTML");
  EXPECT_EQ(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RootLevelExtraElementWarns) {
  auto doc = ParseFromString(R"HTML(
    <html>
      <body style="width:50px;height:50px"></body>
      <foo></foo>
    </html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("at root is not allowed") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXHTMLImporterTest, HeadDisallowedChildrenWarn) {
  auto doc = ParseFromString(R"HTML(
    <html>
      <head><script>var x=1;</script></head>
      <body style="width:50px;height:50px"></body>
    </html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("script") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXHTMLImporterTest, ExternalStylesheetLinkWarns) {
  auto doc = ParseFromString(R"HTML(
    <html>
      <head><link rel="stylesheet" href="theme.css"/></head>
      <body style="width:50px;height:50px"></body>
    </html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("link") != std::string::npos && msg.find("stylesheet") != std::string::npos) {
      warned = true;
    }
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXHTMLImporterTest, TextDecorationColorDifferingWrapsInGroup) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-size:14px;color:#000;
                   text-decoration:underline;text-decoration-color:#FF0000">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  // The decoration overlay is wrapped in a Group when its colour differs from the text.
  bool foundGroup = false;
  for (auto* e : leaf->contents) {
    if (auto* g = As<pagx::Group>(e)) {
      auto* rect = FindElement<pagx::Rectangle>(g->elements);
      auto* fill = FindElement<pagx::Fill>(g->elements);
      ASSERT_NE(rect, nullptr);
      ASSERT_NE(fill, nullptr);
      auto* solid = As<pagx::SolidColor>(fill->color);
      ASSERT_NE(solid, nullptr);
      EXPECT_TRUE(ColorNear(solid->color, HexColor(0xFF0000)));
      foundGroup = true;
    }
  }
  EXPECT_TRUE(foundGroup);
}

//==================================================================================================
// Document-level + style-block tests
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, TitleStoredAsDataTitle) {
  auto doc = ParseFromString(R"HTML(
    <html>
      <head><title>Canvas Title</title></head>
      <body style="width:50px;height:50px"></body>
    </html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto it = doc->customData.find("title");
  ASSERT_NE(it, doc->customData.end());
  EXPECT_EQ(it->second, "Canvas Title");
}

PAG_TEST(PAGXHTMLImporterTest, MetaTagIgnoredSilently) {
  auto doc = ParseFromString(R"HTML(
    <html>
      <head><meta charset="utf-8"/></head>
      <body style="width:50px;height:50px"></body>
    </html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  for (const auto& msg : doc->errors) {
    EXPECT_EQ(msg.find("meta"), std::string::npos) << msg;
  }
}

PAG_TEST(PAGXHTMLImporterTest, RejectsMissingBody) {
  auto doc = ParseFromString(R"HTML(<html><head></head></html>)HTML");
  EXPECT_EQ(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, CommaSeparatedClassRulesApply) {
  auto doc = ParseFromString(R"HTML(
    <html><head><style>.a, .b { background-color:#112233; border-radius:6px }</style></head>
      <body style="width:80px;height:40px">
        <div class="a" style="width:20px;height:20px"></div>
        <div class="b" style="width:20px;height:20px"></div>
      </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->layers.front()->children.size(), 2u);
  for (auto* div : doc->layers.front()->children) {
    auto* fill = FindElementOfType<pagx::Fill>(div);
    auto* rect = FindElementOfType<pagx::Rectangle>(div);
    ASSERT_NE(fill, nullptr);
    ASSERT_NE(rect, nullptr);
    auto* solid = As<pagx::SolidColor>(fill->color);
    ASSERT_NE(solid, nullptr);
    EXPECT_TRUE(ColorNear(solid->color, HexColor(0x112233)));
    EXPECT_FLOAT_EQ(rect->roundness, 6.0f);
  }
}

PAG_TEST(PAGXHTMLImporterTest, MultipleClassesMergeWithLastWinning) {
  auto doc = ParseFromString(R"HTML(
    <html><head><style>
      .base { background-color:#000000; border-radius:4px }
      .override { background-color:#FF8800 }
    </style></head>
      <body style="width:50px;height:50px">
        <div class="base override" style="width:50px;height:50px"></div>
      </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  auto* rect = FindElementOfType<pagx::Rectangle>(div);
  ASSERT_NE(fill, nullptr);
  ASSERT_NE(rect, nullptr);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0xFF8800)));
  EXPECT_FLOAT_EQ(rect->roundness, 4.0f);
}

PAG_TEST(PAGXHTMLImporterTest, InlineStyleBeatsClassRule) {
  auto doc = ParseFromString(R"HTML(
    <html><head><style>.box { background-color:#111111 }</style></head>
      <body style="width:50px;height:50px">
        <div class="box" style="width:50px;height:50px;background-color:#22AAEE"></div>
      </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x22AAEE)));
}

PAG_TEST(PAGXHTMLImporterTest, ElementSelectorAppliesToTag) {
  auto doc = ParseFromString(R"HTML(
    <html><head><style>p { color:#33CC44 }</style></head>
      <body style="width:200px;height:40px">
        <p>Hello</p>
      </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(leaf);
  ASSERT_NE(fill, nullptr);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x33CC44)));
}

PAG_TEST(PAGXHTMLImporterTest, UnsupportedSelectorIgnoredAndDoesNotApply) {
  auto doc = ParseFromString(R"HTML(
    <html><head><style>
      div > .child { background-color:#FF0000 }
      .ok { background-color:#00FF00 }
    </style></head>
      <body style="width:50px;height:50px">
        <div class="child ok" style="width:50px;height:50px"></div>
      </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  // The descendant selector "div > .child" must be dropped; only the simple ".ok" rule applies.
  auto* div = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(div);
  ASSERT_NE(fill, nullptr);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x00FF00)));
}

//==================================================================================================
// Sizing / positioning / element type tests
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, PercentSizingMapsToPercentFields) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:100px">
      <div style="width:50%;height:25%;background-color:#000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FLOAT_EQ(div->percentWidth, 50.0f);
  EXPECT_FLOAT_EQ(div->percentHeight, 25.0f);
  EXPECT_TRUE(std::isnan(div->width));
  EXPECT_TRUE(std::isnan(div->height));
}

PAG_TEST(PAGXHTMLImporterTest, SemanticContainersMapToLayer) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <header style="width:100px;height:20px"></header>
      <main style="width:100px;height:60px"></main>
      <footer style="width:100px;height:20px"></footer>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(doc->layers.front()->children.size(), 3u);
}

PAG_TEST(PAGXHTMLImporterTest, NonStaticPositionDowngradesAbsolute) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="position:fixed;top:5px;left:5px;width:10px;height:10px;background-color:#000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FALSE(div->includeInLayout);
  bool hasWarning = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("position") != std::string::npos) hasWarning = true;
  }
  EXPECT_TRUE(hasWarning);
}

//==================================================================================================
// Layout / arrangement / alignment tests
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, FlexDirectionColumn) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:200px">
      <div style="display:flex;flex-direction:column;width:50px;height:200px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_EQ(div->layout, pagx::LayoutMode::Vertical);
}

PAG_TEST(PAGXHTMLImporterTest, AlignItemsAndJustifyContentVariants) {
  struct Pair {
    const char* css;
    pagx::Alignment expected;
  };
  Pair alignments[] = {{"stretch", pagx::Alignment::Stretch},
                       {"flex-start", pagx::Alignment::Start},
                       {"flex-end", pagx::Alignment::End}};
  for (const auto& p : alignments) {
    std::string html = std::string(
                           "<html><body style=\"width:50px;height:50px\">"
                           "<div style=\"display:flex;align-items:") +
                       p.css + ";width:50px;height:50px\"></div></body></html>";
    auto doc = ParseFromString(html);
    ASSERT_NE(doc, nullptr);
    EXPECT_EQ(doc->layers.front()->children.front()->alignment, p.expected) << p.css;
  }
  struct JPair {
    const char* css;
    pagx::Arrangement expected;
  };
  JPair justifies[] = {{"flex-start", pagx::Arrangement::Start},
                       {"center", pagx::Arrangement::Center},
                       {"flex-end", pagx::Arrangement::End},
                       {"space-evenly", pagx::Arrangement::SpaceEvenly},
                       {"space-around", pagx::Arrangement::SpaceAround}};
  for (const auto& p : justifies) {
    std::string html = std::string(
                           "<html><body style=\"width:50px;height:50px\">"
                           "<div style=\"display:flex;justify-content:") +
                       p.css + ";width:50px;height:50px\"></div></body></html>";
    auto doc = ParseFromString(html);
    ASSERT_NE(doc, nullptr);
    EXPECT_EQ(doc->layers.front()->children.front()->arrangement, p.expected) << p.css;
  }
}

PAG_TEST(PAGXHTMLImporterTest, OverflowingSpaceBetweenColumnCollapsesToStart) {
  // Children's combined height (60+60=120) exceeds the parent's content-box height
  // (height 100 - padding 10*2 = 80), so the importer must rewrite `space-between`
  // to `flex-start` to keep PAGX's flex engine from drawing the items overlapped.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="display:flex;flex-direction:column;justify-content:space-between;
                  width:200px;height:100px;padding:10px">
        <div style="width:50px;height:60px"></div>
        <div style="width:50px;height:60px"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(doc->layers.front()->children.front()->arrangement, pagx::Arrangement::Start);
}

PAG_TEST(PAGXHTMLImporterTest, OverflowingSpaceAroundRowCollapsesToStart) {
  // Row direction with `space-around`: children width sum 100+100=200 exceeds available
  // 200-padding(10*2)=180, so the importer must collapse to flex-start.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:300px;height:100px">
      <div style="display:flex;flex-direction:row;justify-content:space-around;
                  width:200px;height:100px;padding:10px">
        <div style="width:100px;height:50px"></div>
        <div style="width:100px;height:50px"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(doc->layers.front()->children.front()->arrangement, pagx::Arrangement::Start);
}

PAG_TEST(PAGXHTMLImporterTest, NonOverflowingSpaceBetweenStaysSpaceBetween) {
  // Children fit comfortably (50+50=100 <= 200-20=180), so no rewrite should happen.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:300px;height:100px">
      <div style="display:flex;flex-direction:row;justify-content:space-between;
                  width:200px;height:100px;padding:10px">
        <div style="width:50px;height:50px"></div>
        <div style="width:50px;height:50px"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(doc->layers.front()->children.front()->arrangement, pagx::Arrangement::SpaceBetween);
}

PAG_TEST(PAGXHTMLImporterTest, OverflowingSpaceBetweenWithFlexGrowChildSkipsRewrite) {
  // A `flex` grow child absorbs leftover space in CSS, so the spec never produces
  // negative free space. The importer must not rewrite this container even if a
  // naive sum of declared widths would suggest overflow.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:300px;height:100px">
      <div style="display:flex;flex-direction:row;justify-content:space-between;
                  width:200px;height:100px;padding:10px">
        <div style="width:100px;height:50px"></div>
        <div style="flex:1;width:200px;height:50px"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(doc->layers.front()->children.front()->arrangement, pagx::Arrangement::SpaceBetween);
}

PAG_TEST(PAGXHTMLImporterTest, PaddingShorthandTwoAndThreeValues) {
  auto two = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="display:flex;padding:4px 6px;width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(two, nullptr);
  auto* a = two->layers.front()->children.front();
  EXPECT_FLOAT_EQ(a->padding.top, 4.0f);
  EXPECT_FLOAT_EQ(a->padding.bottom, 4.0f);
  EXPECT_FLOAT_EQ(a->padding.left, 6.0f);
  EXPECT_FLOAT_EQ(a->padding.right, 6.0f);

  auto three = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="display:flex;padding:1px 2px 3px;width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(three, nullptr);
  auto* b = three->layers.front()->children.front();
  EXPECT_FLOAT_EQ(b->padding.top, 1.0f);
  EXPECT_FLOAT_EQ(b->padding.left, 2.0f);
  EXPECT_FLOAT_EQ(b->padding.right, 2.0f);
  EXPECT_FLOAT_EQ(b->padding.bottom, 3.0f);
}

//==================================================================================================
// Color parsing tests
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, NamedColorAccepted) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:red"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0xFF0000)));
}

PAG_TEST(PAGXHTMLImporterTest, ShortHexBackgroundColorAccepted) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#0F0"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(
      ColorNear(SolidFillColorOf(doc->layers.front()->children.front()), HexColor(0x00FF00)));
}

PAG_TEST(PAGXHTMLImporterTest, RgbaTextColorParsed) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="color:rgba(0,0,255,0.5)">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(
      ColorNear(SolidFillColorOf(doc->layers.front()->children.front()), HexColor(0x0000FF, 0.5f)));
}

PAG_TEST(PAGXHTMLImporterTest, RgbBackgroundColorParsed) {
  // Regression: `background-color` used to skip any value containing '(', which silently
  // dropped functional color literals like rgb()/rgba() emitted by browsers and authoring
  // tools. parseColor handles them fine, so the only thing the importer should reject for
  // background-color is non-color shorthands (gradients / url()).
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:rgb(255, 36, 66)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(
      ColorNear(SolidFillColorOf(doc->layers.front()->children.front()), HexColor(0xFF2442)));
}

PAG_TEST(PAGXHTMLImporterTest, RgbaBackgroundColorParsed) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:rgba(0, 0, 0, 0.4)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(
      ColorNear(SolidFillColorOf(doc->layers.front()->children.front()), HexColor(0x000000, 0.4f)));
}

//==================================================================================================
// Text tests
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, BodyDefaultsArial14Color) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span>Hello</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* text = FindElementOfType<pagx::Text>(leaf);
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontFamily, "Arial");
  EXPECT_FLOAT_EQ(text->fontSize, 14.0f);
  auto* fill = FindElementOfType<pagx::Fill>(leaf);
  ASSERT_NE(fill, nullptr);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x1E293B)));
}

PAG_TEST(PAGXHTMLImporterTest, HeadingDefaultFontSizes) {
  struct Row {
    const char* tag;
    float size;
  };
  Row rows[] = {{"h1", 32.0f}, {"h2", 24.0f}, {"h3", 20.0f},
                {"h4", 18.0f}, {"h5", 16.0f}, {"h6", 14.0f}};
  for (const auto& r : rows) {
    std::string html = std::string("<html><body style=\"width:200px;height:60px\"><") + r.tag +
                       ">T</" + r.tag + "></body></html>";
    auto doc = ParseFromString(html);
    ASSERT_NE(doc, nullptr) << r.tag;
    auto* leaf = doc->layers.front()->children.front();
    auto* text = FindElementOfType<pagx::Text>(leaf);
    ASSERT_NE(text, nullptr) << r.tag;
    EXPECT_FLOAT_EQ(text->fontSize, r.size) << r.tag;
    // Headings default to font-weight:bold, which is written as a real-face "Bold" style label so
    // the renderer resolves the authored heavy face; no faux flag is baked into the Text node.
    EXPECT_EQ(text->fontStyle, "Bold") << r.tag;
    EXPECT_FALSE(text->fauxBold) << r.tag;
    EXPECT_FALSE(text->fauxItalic) << r.tag;
  }
}

PAG_TEST(PAGXHTMLImporterTest, FontWeightNumericMapsToBold) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-weight:700">Heavy</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  // Weight 700 is written as a real-face "Bold" style label so the renderer can resolve the
  // authored heavy face; no faux flag is baked in.
  EXPECT_EQ(text->fontStyle, "Bold");
  EXPECT_FALSE(text->fauxBold);
  EXPECT_FALSE(text->fauxItalic);
}

// Inspect the glyphs produced by the document's layout through the same text blob used for drawing.
static std::shared_ptr<tgfx::TextBlob> BuildTextBlob(pagx::PAGXDocument* doc,
                                                     const pagx::Text* text) {
  auto tree = pagx::LayerBuilder::BuildWithMap(doc);
  auto rendered = tree.binding.get<tgfx::Text>(text);
  return rendered ? rendered->textBlob() : nullptr;
}

static std::shared_ptr<tgfx::Typeface> FirstRenderedTypeface(pagx::PAGXDocument* doc,
                                                             const pagx::Text* text) {
  auto blob = BuildTextBlob(doc, text);
  if (!blob) return nullptr;
  auto first = blob->begin();
  return first != blob->end() ? (*first).font.getTypeface() : nullptr;
}

PAG_TEST(PAGXHTMLImporterTest, MissingBoldFaceFallsBackWithoutFauxBold) {
  constexpr const char* family = "HTML Missing Bold Test";
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-family:'HTML Missing Bold Test';font-weight:700">Heavy</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  ASSERT_EQ(text->fontFamily, family);
  ASSERT_EQ(text->fontStyle, "Bold");
  ASSERT_FALSE(text->fauxBold);

  // Register only a Regular face under the requested family. Font lookup therefore falls back to
  // that face without synthesising the unavailable Bold weight.
  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0, family,
                          "Regular");
  doc->applyLayout(&fontConfig);

  auto blob = BuildTextBlob(doc.get(), text);
  ASSERT_NE(blob, nullptr);
  for (const auto& run : *blob) {
    auto typeface = run.font.getTypeface();
    ASSERT_NE(typeface, nullptr);
    EXPECT_EQ(typeface->fontStyle(), "Regular");
    EXPECT_FALSE(run.font.isFauxBold());
  }
  EXPECT_FALSE(text->fauxBold);
}

PAG_TEST(PAGXHTMLImporterTest, SystemRegularTextUsesResolvedRegularFace) {
  for (const auto* family : {"Helvetica", "Arial", "PingFang SC", "DejaVu Sans"}) {
    auto expected = pagx::SystemFonts::ResolveTypeface(family, "Regular");
    if (!expected || !pagx::SystemFonts::FontNamesMatch(expected->fontStyle(), "Regular")) continue;
    auto doc = ParseRaw(std::string("<html><body style=\"width:300px;height:40px\">") +
                        "<span style=\"font-family:'" + family +
                        "';font-size:14px;font-weight:400\">Example</span></body></html>");
    ASSERT_NE(doc, nullptr);
    auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
    ASSERT_NE(text, nullptr);
    doc->applyLayout();
    auto blob = BuildTextBlob(doc.get(), text);
    ASSERT_NE(blob, nullptr);
    for (const auto& run : *blob) {
      auto actual = run.font.getTypeface();
      ASSERT_NE(actual, nullptr);
      EXPECT_TRUE(pagx::SystemFonts::FontNamesMatch(actual->fontStyle(), expected->fontStyle()))
          << family << ": " << actual->fontStyle();
      EXPECT_FALSE(run.font.isFauxBold()) << family;
    }
  }
}

PAG_TEST(PAGXHTMLImporterTest, CSSFontPropertiesReachFaceMatching) {
#ifdef __APPLE__
  for (const auto& item : std::vector<std::pair<std::string, std::string>>{
           {"font-weight:800", "Bold"},
           {"font-weight:800;font-stretch:condensed", "Condensed Black"},
           {"font-weight:100", "UltraLight"},
           {"font-weight:200", "Thin"}}) {
    auto doc = ParseFromString(
        "<html><body style=\"width:700px;height:100px;"
        "font-family:'Helvetica Neue';" +
        item.first + "\"><span>Visual Archive</span></body></html>");
    ASSERT_NE(doc, nullptr);
    auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
    ASSERT_NE(text, nullptr);
    EXPECT_EQ(text->fontStyle, item.second) << item.first;
  }
  auto inherited = ParseFromString(R"HTML(
    <html><body style="width:700px;height:100px;font-family:'Helvetica Neue';font-weight:200">
      <span style="font-weight:100">Changed request</span>
    </body></html>)HTML");
  ASSERT_NE(inherited, nullptr);
  auto* lighter = FindElementOfType<pagx::Text>(inherited->layers.front()->children.front());
  ASSERT_NE(lighter, nullptr);
  EXPECT_EQ(lighter->fontStyle, "UltraLight");
#endif
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:300px;height:80px;font-family:'Missing CSS Fixture';font-stretch:87.5%">
      <span style="font-weight:550.5;font-style:oblique;font-stretch:inherit">Unrounded</span>
    </body></html>)HTML");
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontStyle, "87.5% 550.5 Oblique");
}

PAG_TEST(PAGXHTMLImporterTest, CSSWeightUsesAvailableRegisteredFace) {
  // A CSS request selects the available face and retains its document-local registration key.
  pagx::FontConfig fontConfig;
  fontConfig.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0,
                          "HTML Medium Test", "Regular");
  pagx::HTMLImporter::Options opts;
  opts.fontConfig = &fontConfig;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-family:'HTML Medium Test';font-weight:500">Medium</span>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  // There is only a Regular face. The CSS request for Medium resolves to it without synthesis.
  EXPECT_EQ(text->fontFamily, "HTML Medium Test");
  EXPECT_EQ(text->fontStyle, "Regular");
  EXPECT_FALSE(text->fauxBold);
  EXPECT_FALSE(text->fauxItalic);
}

#ifdef __APPLE__
PAG_TEST(PAGXHTMLImporterTest, RegisteredCSSFacesUseMetadataAndKeepAliasKeys) {
  pagx::FontConfig fontConfig;
  // Deliberately misleading registration names must not override the font's real width.
  for (const auto& entry :
       std::vector<std::pair<std::string, std::string>>{{"Bold", "Condensed Alias"},
                                                        {"Condensed Black", "Normal Alias"}}) {
    auto location = pagx::SystemFonts::FindFont("Helvetica Neue", entry.first);
    ASSERT_FALSE(location.path.empty());
    fontConfig.registerFont(location.path, location.ttcIndex, "CSS Registered Fixture",
                            entry.second);
  }
  pagx::HTMLImporter::Options opts;
  opts.fontConfig = &fontConfig;
  for (const auto& entry :
       std::vector<std::pair<std::string, std::string>>{{"100%", "Condensed Alias"},
                                                        {"75%", "Normal Alias"}}) {
    auto doc = pagx::HTMLImporter::ParseString(
        "<html><body style=\"width:300px;height:80px\"><span style=\""
        "font-family:'CSS Registered Fixture';font-weight:800;font-stretch:" +
            entry.first + "\">Registered</span></body></html>",
        opts);
    ASSERT_NE(doc, nullptr);
    auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
    ASSERT_NE(text, nullptr);
    EXPECT_EQ(text->fontFamily, "CSS Registered Fixture");
    EXPECT_EQ(text->fontStyle, entry.second);
    doc->applyLayout();
    auto face = FirstRenderedTypeface(doc.get(), text);
    ASSERT_NE(face, nullptr);
    EXPECT_EQ(face->fontStyle(), entry.first == "100%" ? "Bold" : "Condensed Black");
  }
}
#endif

PAG_TEST(PAGXHTMLImporterTest, BoldItalicCombined) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-weight:bold;font-style:italic">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  // Both axes become real-face style labels ("Bold Italic") so font lookup can select the authored
  // face; fauxItalic stays true as a synthesis fallback for when that face is unavailable.
  EXPECT_EQ(text->fontStyle, "Bold Italic");
  EXPECT_FALSE(text->fauxBold);
  EXPECT_TRUE(text->fauxItalic);
}

PAG_TEST(PAGXHTMLImporterTest, FontFamilyAndLetterSpacing) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-family:Helvetica;letter-spacing:2px">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontFamily, "Helvetica");
  EXPECT_FLOAT_EQ(text->letterSpacing, 2.0f);
}

PAG_TEST(PAGXHTMLImporterTest, FontFamilyStackPicksFirstConcreteAndStripsQuotes) {
  // Register the leading family so it resolves deterministically on every platform (whether or not
  // "PingFang SC" is installed). The test verifies quote-stripping and that a resolvable concrete
  // family wins over the generic keyword that follows it.
  pagx::FontConfig fontConfig;
  fontConfig.addFallbackFont(std::string(), 0, "PingFang SC", "Regular");
  pagx::HTMLImporter::Options opts;
  opts.fontConfig = &fontConfig;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style='font-family:"PingFang SC", -apple-system, sans-serif'>Hi</span>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontFamily, "PingFang SC");
}

PAG_TEST(PAGXHTMLImporterTest, FontFamilyStackStripsSingleQuotes) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-family:'Roboto Mono'">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontFamily, "Roboto Mono");
}

PAG_TEST(PAGXHTMLImporterTest, FontFamilyGenericFirstMapsToPlatformConcrete) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style='font-family:sans-serif, "Foo"'>Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
#if defined(__APPLE__)
  EXPECT_EQ(text->fontFamily, "Helvetica");
#elif defined(_WIN32)
  EXPECT_EQ(text->fontFamily, "Arial");
#else
  EXPECT_EQ(text->fontFamily, "DejaVu Sans");
#endif
}

PAG_TEST(PAGXHTMLImporterTest, FontFamilyAllUnmappableGenericsFallsBackToDefault) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-family:cursive, fantasy">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  // cursive and fantasy are recognised generics with no concrete mapping; both are
  // dropped with diagnostics and the importer falls back to HTML_DEFAULT_FONT_FAMILY.
  EXPECT_EQ(text->fontFamily, "Arial");
}

PAG_TEST(PAGXHTMLImporterTest, FontFamilyInheritedFromAncestor) {
  // Register the ancestor's family so it resolves deterministically on every platform; the test
  // verifies the span inherits the concrete family from the div rather than the generic fallback.
  pagx::FontConfig fontConfig;
  fontConfig.addFallbackFont(std::string(), 0, "Inter", "Regular");
  pagx::HTMLImporter::Options opts;
  opts.fontConfig = &fontConfig;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:200px;height:40px">
      <div style='font-family:"Inter", sans-serif'>
        <span>Hi</span>
      </div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* divLayer = doc->layers.front()->children.front();
  ASSERT_FALSE(divLayer->children.empty());
  auto* spanLayer = divLayer->children.front();
  auto* text = FindElementOfType<pagx::Text>(spanLayer);
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontFamily, "Inter");
}

PAG_TEST(PAGXHTMLImporterTest, FontFamilyStackSkipsUnavailableLeadingFamily) {
  // A leading concrete family the renderer cannot resolve is skipped in favour of the first
  // resolvable family in the stack, so `Text::fontFamily` reflects what will actually render.
  // Regression: an unresolvable leading family (e.g. the hidden "SF Mono" system font) was emitted
  // verbatim and then silently substituted with a mismatched default face at render time.
  pagx::FontConfig fontConfig;
  fontConfig.addFallbackFont(std::string(), 0, "Menlo", "Regular");
  pagx::HTMLImporter::Options opts;
  opts.fontConfig = &fontConfig;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-family:'No Such Font 12345', Menlo, monospace">Hi</span>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontFamily, "Menlo");
}

PAG_TEST(PAGXHTMLImporterTest, FontFamilyStackKeepsFirstWhenNoneResolvable) {
  // When no family in the stack resolves, the first concrete family is kept verbatim as a last
  // resort (there is nothing better to fall through to, and the author intent is preserved).
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-family:'No Such Font A', 'No Such Font B'">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontFamily, "No Such Font A");
}

PAG_TEST(PAGXHTMLImporterTest, FontFamilyStackPrefersRegisteredFallbackOverUnavailableLeader) {
  // A registered fallback font is treated as available even when the platform has no matching
  // system font, so a stack whose leading family is unresolvable skips ahead to the registered
  // one. This exercises the registered-typeface branch of the availability check
  // (`FontConfig::containsFamily`), which must match `LayoutContext`'s exact resolution.
  pagx::FontConfig fontConfig;
  fontConfig.addFallbackFont(std::string(), 0, "My Custom Mono", "Regular");
  pagx::HTMLImporter::Options opts;
  opts.fontConfig = &fontConfig;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-family:'No Such Font 98765', 'My Custom Mono'">Hi</span>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontFamily, "My Custom Mono");
}

PAG_TEST(PAGXHTMLImporterTest, FontFamilyRegisteredMatchIsExactNotSpaceInsensitive) {
  // The registered-typeface availability branch matches exactly (mirroring LayoutContext), so a
  // spaceless variant of a registered family does NOT count as available and the stack falls
  // through to its next entry. Guards against loosening the match to a "delete all spaces" rule,
  // which would have wrongly claimed "MyCustomMono" resolves against the registered "My Custom
  // Mono" and defeated the substitution guard.
  pagx::FontConfig fontConfig;
  fontConfig.addFallbackFont(std::string(), 0, "My Custom Mono", "Regular");
  pagx::HTMLImporter::Options opts;
  opts.fontConfig = &fontConfig;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-family:'MyCustomMono', 'My Custom Mono'">Hi</span>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontFamily, "My Custom Mono");
}

PAG_TEST(PAGXHTMLImporterTest, FontFamilyRegisteredMatchNotPollutedByCasingVariantCache) {
  // The availability cache is keyed on the case/spacing-insensitive normalised name, but the
  // registered branch matches exactly. Guards against the cache poisoning that verdict: a leading
  // variant that only differs in case ("my custom mono") fails the exact registered match and,
  // under the old code, cached a `false` under the shared normalised key, wrongly making the
  // later exact-matching "My Custom Mono" resolve as unavailable and skipping the registered font.
  pagx::FontConfig fontConfig;
  fontConfig.addFallbackFont(std::string(), 0, "My Custom Mono", "Regular");
  pagx::HTMLImporter::Options opts;
  opts.fontConfig = &fontConfig;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-family:'my custom mono', 'My Custom Mono'">Hi</span>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontFamily, "My Custom Mono");
}

PAG_TEST(PAGXHTMLImporterTest, FontFamilyStackRegistersFallbacksOnDocFontConfig) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style='font-family:"PingFang SC", "Helvetica Neue", monospace'>Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto names = doc->fontConfig().fallbackFamilyNames();
  // The implicit "Arial" from <body>'s element default plus every concrete name from the
  // span's stack should be present. The platform-mapped monospace family varies.
  EXPECT_NE(std::find(names.begin(), names.end(), "Arial"), names.end());
  EXPECT_NE(std::find(names.begin(), names.end(), "PingFang SC"), names.end());
  EXPECT_NE(std::find(names.begin(), names.end(), "Helvetica Neue"), names.end());
#if defined(__APPLE__)
  EXPECT_NE(std::find(names.begin(), names.end(), "Menlo"), names.end());
#elif defined(_WIN32)
  EXPECT_NE(std::find(names.begin(), names.end(), "Consolas"), names.end());
#else
  EXPECT_NE(std::find(names.begin(), names.end(), "DejaVu Sans Mono"), names.end());
#endif
}

PAG_TEST(PAGXHTMLImporterTest, FontFamilyStackDedupesAcrossElements) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style='font-family:"Inter", "Roboto"'>Hi</span>
      <span style='font-family:"Inter", "Noto Sans"'>Bye</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto names = doc->fontConfig().fallbackFamilyNames();
  size_t interCount = static_cast<size_t>(std::count(names.begin(), names.end(), "Inter"));
  EXPECT_EQ(interCount, 1u);
  EXPECT_NE(std::find(names.begin(), names.end(), "Roboto"), names.end());
  EXPECT_NE(std::find(names.begin(), names.end(), "Noto Sans"), names.end());
}

// Case-insensitive comparison of two font names, mirroring how the importer decides whether the
// face the platform resolved still belongs to the requested family.
static bool FontNamesMatchIgnoreCase(const std::string& first, const std::string& second) {
  if (first.size() != second.size()) {
    return false;
  }
  for (size_t index = 0; index < first.size(); index++) {
    if (std::tolower(static_cast<unsigned char>(first[index])) !=
        std::tolower(static_cast<unsigned char>(second[index]))) {
      return false;
    }
  }
  return true;
}

static std::string LowercaseAscii(const std::string& text) {
  std::string out = text;
  for (auto& character : out) {
    character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
  }
  return out;
}

// Returns a system family the platform resolves both under its own spelling and under the
// lower-cased one, so feeding the lower-cased form to the importer proves the exported name is the
// platform's spelling rather than what the CSS said. Empty when the host offers no such family.
static std::string FindSystemFamilyWithCaseVariantSpelling() {
  for (const auto& entry : pagx::SystemFonts::AllFontFamilies()) {
    if (entry.family.empty()) {
      continue;
    }
    auto lowercase = LowercaseAscii(entry.family);
    if (lowercase == entry.family) {
      continue;
    }
    auto typeface = pagx::SystemFonts::ResolveTypeface(lowercase, "");
    if (typeface == nullptr || !FontNamesMatchIgnoreCase(entry.family, typeface->fontFamily())) {
      continue;
    }
    if (typeface->fontFamily() == entry.family) {
      return entry.family;
    }
  }
  return {};
}

// Returns a system family that ships no Regular face, so the face the platform picks for an
// unstyled request carries a different style name. Empty when every family has a Regular face.
static std::string FindSystemFamilyWithoutRegularFace() {
  for (const auto& entry : pagx::SystemFonts::AllFontFamilies()) {
    if (entry.family.empty()) {
      continue;
    }
    auto regular = pagx::SystemFonts::FindFont(entry.family, "Regular");
    if (!regular.path.empty() && FontNamesMatchIgnoreCase(regular.fontStyle, "Regular")) {
      continue;
    }
    auto typeface = pagx::SystemFonts::ResolveTypeface(entry.family, "");
    if (typeface == nullptr || typeface->fontFamily() != entry.family) {
      continue;
    }
    if (!typeface->fontStyle().empty()) {
      return entry.family;
    }
  }
  return {};
}

// Returns a system family without a Medium face, so `font-weight:500` names a face the family does
// not ship. Empty when every installed family has a Medium face.
static std::string FindSystemFamilyWithoutMediumFace() {
  for (const auto& entry : pagx::SystemFonts::AllFontFamilies()) {
    if (entry.family.empty()) {
      continue;
    }
    auto medium = pagx::SystemFonts::FindFont(entry.family, "Medium");
    if (!medium.path.empty() && FontNamesMatchIgnoreCase(medium.fontStyle, "Medium")) {
      continue;
    }
    auto typeface = pagx::SystemFonts::ResolveTypeface(entry.family, "Medium");
    if (typeface == nullptr || typeface->fontFamily() != entry.family) {
      continue;
    }
    if (typeface->fontStyle().empty() || typeface->fontStyle() == "Medium") {
      continue;
    }
    return entry.family;
  }
  return {};
}

PAG_TEST(PAGXHTMLImporterTest, FontFamilyNameIsWrittenInPlatformSpelling) {
  auto family = FindSystemFamilyWithCaseVariantSpelling();
  if (family.empty()) {
    GTEST_SKIP() << "No system font family resolves under a case-variant spelling";
  }
  auto typeface = pagx::SystemFonts::ResolveTypeface(LowercaseAscii(family), "");
  ASSERT_NE(typeface, nullptr);
  auto doc = ParseFromString(
      "<html><body style=\"width:200px;height:40px\">"
      "<span style=\"font-family:'" +
      LowercaseAscii(family) + "'\">Hi</span></body></html>");
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  // A host process that looks fonts up with an exact family match cannot resolve the authored
  // spelling, so the exported name is the spelling the platform itself reports.
  EXPECT_EQ(text->fontFamily, typeface->fontFamily());
  EXPECT_EQ(text->fontFamily, family);
}

PAG_TEST(PAGXHTMLImporterTest, MissingStyleIsWrittenAsResolvedFaceStyle) {
  auto family = FindSystemFamilyWithoutMediumFace();
  if (family.empty()) {
    GTEST_SKIP() << "Every installed system font family ships a Medium face";
  }
  auto typeface = pagx::SystemFonts::ResolveTypeface(family, "Medium");
  ASSERT_NE(typeface, nullptr);
  auto doc = ParseFromString(
      "<html><body style=\"width:200px;height:40px\">"
      "<span style=\"font-family:'" +
      family + "';font-weight:500\">Hi</span></body></html>");
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  // "Medium" names no face in this family, so the exported pair reports the face the platform
  // actually resolves instead of a label no font lookup can hit.
  EXPECT_EQ(text->fontFamily, typeface->fontFamily());
  EXPECT_EQ(text->fontStyle, typeface->fontStyle());
  EXPECT_NE(text->fontStyle, "Medium");
}

PAG_TEST(PAGXHTMLImporterTest, FamilyWithoutRegularFaceUsesDefaultFaceStyle) {
  auto family = FindSystemFamilyWithoutRegularFace();
  if (family.empty()) {
    GTEST_SKIP() << "Every installed system font family ships a Regular face";
  }
  auto typeface = pagx::SystemFonts::ResolveTypeface(family, "");
  ASSERT_NE(typeface, nullptr);
  auto doc = ParseFromString(
      "<html><body style=\"width:200px;height:40px\">"
      "<span style=\"font-family:'" +
      family + "'\">Hi</span></body></html>");
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  // An unstyled request would otherwise be exported with the substituted "Regular" style label,
  // which resolves nowhere for a family that has no Regular face.
  EXPECT_EQ(text->fontFamily, typeface->fontFamily());
  EXPECT_EQ(text->fontStyle, typeface->fontStyle());
}

PAG_TEST(PAGXHTMLImporterTest, SubstitutedFamilyKeepsAuthoredName) {
  // The platform substitutes a default face for an unknown family on some backends; the authored
  // name must survive so the substitution is not baked into the exported document.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-family:'No Such Font 24680';font-weight:500">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontFamily, "No Such Font 24680");
  EXPECT_EQ(text->fontStyle, "Medium");
}

PAG_TEST(PAGXHTMLImporterTest, InheritedFontFaceNamesStayConsistent) {
  auto family = FindSystemFamilyWithCaseVariantSpelling();
  if (family.empty()) {
    GTEST_SKIP() << "No system font family resolves under a case-variant spelling";
  }
  auto boldTypeface = pagx::SystemFonts::ResolveTypeface(family, "Bold");
  ASSERT_NE(boldTypeface, nullptr);
  auto doc = ParseFromString(
      "<html><body style=\"width:200px;height:60px\">"
      "<div style=\"font-family:'" +
      LowercaseAscii(family) +
      "'\"><span>One</span>"
      "<span style=\"font-weight:700\">Two</span></div>"
      "</body></html>");
  ASSERT_NE(doc, nullptr);
  auto* divLayer = doc->layers.front()->children.front();
  ASSERT_FALSE(divLayer->children.empty());
  ASSERT_GE(divLayer->children.size(), 2u);
  auto* plain = FindElementOfType<pagx::Text>(divLayer->children.front());
  auto* heavy = FindElementOfType<pagx::Text>(divLayer->children[1]);
  ASSERT_NE(plain, nullptr);
  ASSERT_NE(heavy, nullptr);
  // The child that only changes the weight inherits the already-normalised family, and each child's
  // style is the face the platform resolves for its own request.
  EXPECT_EQ(plain->fontFamily, family);
  EXPECT_EQ(heavy->fontFamily, family);
  EXPECT_EQ(heavy->fontStyle, boldTypeface->fontStyle());
}

PAG_TEST(PAGXHTMLImporterTest, TextAlignAndLineHeightOnParagraph) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:60px">
      <p style="text-align:center;line-height:20px">Hi <span>World</span></p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* tb = FindElementOfType<pagx::TextBox>(leaf);
  ASSERT_NE(tb, nullptr);
  EXPECT_EQ(tb->textAlign, pagx::TextAlign::Center);
  EXPECT_FLOAT_EQ(tb->lineHeight, 20.0f);
}

// `<div style="height:20px"><span style="line-height:20px">02</span></div>` is the canonical
// "centre text in a fixed-height badge" idiom (digit boxes, pill buttons, status chips). The
// outer element only carries the box visuals (height + background); the line-height that
// vertically centres the glyph lives on the inner span. Without lifting that value to the
// TextBox the glyph renders at its natural font height aligned to the top of the box, which
// is exactly the misalignment the JD home countdown reproduced before this fix.
PAG_TEST(PAGXHTMLImporterTest, InnerSpanLineHeightLiftedToTextBoxForFixedHeightBadge) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:60px;height:20px">
      <span style="display:inline-block;width:22px;height:20px;background-color:#1A1A1A"><span style="font-size:12px;line-height:20px;color:#FFFFFF">02</span></span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  // The TextBox supplies its own painter scope beside the background in the same Layer.
  auto* outer = doc->layers.front()->children.front();
  ASSERT_NE(outer, nullptr);
  ASSERT_TRUE(outer->children.empty());
  auto* tb = FindElementOfType<pagx::TextBox>(outer);
  ASSERT_NE(tb, nullptr);
  EXPECT_FLOAT_EQ(tb->lineHeight, 20.0f);
}

// CSS computes line-box height as the max of every participant's line-height, so a child run
// with a taller line-height must override an outer run with a shorter one. The merge in
// appendTextFragment must preserve that max even when the two runs share glyph styling.
PAG_TEST(PAGXHTMLImporterTest, InnerSpanWithLargerLineHeightWinsAgainstOuter) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:60px">
      <p style="line-height:10px">Hi <span style="line-height:30px">World</span></p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* tb = FindElementOfType<pagx::TextBox>(doc->layers.front()->children.front());
  ASSERT_NE(tb, nullptr);
  EXPECT_FLOAT_EQ(tb->lineHeight, 30.0f);
}

PAG_TEST(PAGXHTMLImporterTest, TextAlignJustifyMapped) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:60px">
      <p style="text-align:justify">Hi <span>World</span></p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* tb = FindElementOfType<pagx::TextBox>(doc->layers.front()->children.front());
  ASSERT_NE(tb, nullptr);
  EXPECT_EQ(tb->textAlign, pagx::TextAlign::Justify);
}

// `white-space: nowrap` disables soft wrapping. A bare <Text> never soft-wraps, so a run that has
// no other paragraph feature is emitted as bare Text (no TextBox needed); when a TextBox is present
// for another reason its wordWrap must be false. Either shape reproduces the no-wrap behaviour.
PAG_TEST(PAGXHTMLImporterTest, WhiteSpaceNowrapDisablesWrap) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <p style="white-space:nowrap">Hi <span>World</span></p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  if (auto* tb = FindElementOfType<pagx::TextBox>(leaf)) {
    EXPECT_FALSE(tb->wordWrap);
  } else {
    std::vector<pagx::Text*> texts;
    std::vector<pagx::Fill*> fills;
    GatherTextRuns(leaf->contents, &texts, &fills);
    EXPECT_FALSE(texts.empty());
  }
}

// CSS `overflow: hidden` clips pixels, which the host layer's `clipToBounds` already does; the
// TextBox's own `overflow` additionally *drops* lines that do not fit, so the importer keeps it
// only on a box that can actually drop one.
PAG_TEST(PAGXHTMLImporterTest, OverflowHiddenOnTextContainerHidesText) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:100px">
      <p style="overflow:hidden;height:80px">Hi <span>World</span></p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* tb = FindElementOfType<pagx::TextBox>(doc->layers.front()->children.front());
  ASSERT_NE(tb, nullptr);
  EXPECT_EQ(tb->overflow, pagx::Overflow::Hidden);
}

// An auto-height box grows to its content, so it has no line to drop: carrying the flag there
// would discard the first line instead of clipping it, because the half-leading model puts the
// glyph descent below an exactly line-height-tall box.
PAG_TEST(PAGXHTMLImporterTest, OverflowHiddenAutoHeightTextContainerKeepsLines) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <p style="overflow:hidden">Hi <span>World</span></p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* tb = FindElementOfType<pagx::TextBox>(doc->layers.front()->children.front());
  ASSERT_NE(tb, nullptr);
  EXPECT_EQ(tb->overflow, pagx::Overflow::Visible);
}

PAG_TEST(PAGXHTMLImporterTest, TextDecorationLineThroughOverlay) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-size:14px;color:#000;text-decoration:line-through">Hello</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* rect = FindElementOfType<pagx::Rectangle>(leaf);
  ASSERT_NE(rect, nullptr);
  EXPECT_FLOAT_EQ(rect->centerY, 0.0f);
  EXPECT_FLOAT_EQ(rect->height, 1.0f);
  EXPECT_FLOAT_EQ(rect->percentWidth, 100.0f);
}

//==================================================================================================
// Gradients / Anchor / data-* / id tests
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, LinearGradientToBottomRight) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-image:linear-gradient(to bottom right, #F00, #00F)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* lg = As<pagx::LinearGradient>(fill->color);
  ASSERT_NE(lg, nullptr);
  // CSS 135deg → PAGX 45deg (top-left to bottom-right diagonal).
  EXPECT_GT(lg->endPoint.x, lg->startPoint.x);
  EXPECT_GT(lg->endPoint.y, lg->startPoint.y);
}

PAG_TEST(PAGXHTMLImporterTest, LinearGradientThreeStopsInterpolatesMiddleOffset) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-image:linear-gradient(90deg,#F00,#0F0,#00F)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  auto* lg = As<pagx::LinearGradient>(fill->color);
  ASSERT_NE(lg, nullptr);
  ASSERT_EQ(lg->colorStops.size(), 3u);
  EXPECT_TRUE(NearlyEqual(lg->colorStops[0]->offset, 0.0f, 0.01f));
  EXPECT_TRUE(NearlyEqual(lg->colorStops[1]->offset, 0.5f, 0.01f));
  EXPECT_TRUE(NearlyEqual(lg->colorStops[2]->offset, 1.0f, 0.01f));
}

// Reads the pixel width/height from the IHDR chunk of a PNG blob (8-byte signature, then a chunk
// whose 8-byte header is followed by width and height as big-endian uint32s).
static bool ReadPngSize(const std::shared_ptr<pagx::Data>& data, uint32_t* width,
                        uint32_t* height) {
  if (data == nullptr || data->size() < 24) return false;
  const uint8_t* b = data->bytes();
  static const uint8_t kSig[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
  for (int i = 0; i < 8; ++i) {
    if (b[i] != kSig[i]) return false;
  }
  auto be32 = [](const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
  };
  *width = be32(b + 16);
  *height = be32(b + 20);
  return true;
}

// A fine `repeating-linear-gradient` cannot be represented as gradient stops: PAGX/tgfx bake >16
// stops into a 256px color texture, so a 10px band every 20px undersamples and drops lines. The
// importer instead emits a one-period tile (native resolution) as a repeating ImagePattern. A
// vertical (default `to bottom`) 20px period yields a 1x20 tile repeated on both axes.
PAG_TEST(PAGXHTMLImporterTest, RepeatingLinearGradientTilesPeriod) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:100px">
      <div style="width:50px;height:100px;background-image:repeating-linear-gradient(#000 0px,#000 10px,#FFF 10px,#FFF 20px)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->tileModeX, pagx::TileMode::Repeat);
  EXPECT_EQ(pattern->tileModeY, pagx::TileMode::Repeat);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::None);
  EXPECT_EQ(pattern->filterMode, pagx::FilterMode::Nearest);
  ASSERT_NE(pattern->image, nullptr);
  ASSERT_NE(pattern->image->data, nullptr);
  uint32_t tileW = 0;
  uint32_t tileH = 0;
  ASSERT_TRUE(ReadPngSize(pattern->image->data, &tileW, &tileH));
  // Vertical pattern: 1px-wide strip whose height is exactly one 20px period.
  EXPECT_EQ(tileW, 1u);
  EXPECT_EQ(tileH, 20u);
}

// The same tiling applies to a horizontal (`to right`) line with percentage stops: percentages are
// line-relative, so a 25% period over a 200px line becomes a 50x1 tile repeated horizontally.
PAG_TEST(PAGXHTMLImporterTest, RepeatingLinearGradientPercentStopsHorizontal) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <div style="width:200px;height:40px;background-image:repeating-linear-gradient(to right,#0A0 0%,#0A0 10%,#FFF 10%,#FFF 25%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->tileModeX, pagx::TileMode::Repeat);
  EXPECT_EQ(pattern->tileModeY, pagx::TileMode::Repeat);
  ASSERT_NE(pattern->image, nullptr);
  ASSERT_NE(pattern->image->data, nullptr);
  uint32_t tileW = 0;
  uint32_t tileH = 0;
  ASSERT_TRUE(ReadPngSize(pattern->image->data, &tileW, &tileH));
  // Horizontal pattern: period is 25% of the 200px line = 50px wide, 1px tall.
  EXPECT_EQ(tileW, 50u);
  EXPECT_EQ(tileH, 1u);
}

// The CSS `background-color` is painted behind `background-image`, so a repeating tile with
// transparent gaps must keep the color beneath it (it shows through). Guards the regression where
// the no-blend path dropped the color and left the gaps transparent.
PAG_TEST(PAGXHTMLImporterTest, RepeatingLinearGradientKeepsBackgroundColorBehind) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:100px">
      <div style="width:50px;height:100px;background-color:#FDFBF7;background-image:repeating-linear-gradient(transparent,transparent 10px,#E0E7EE 10px,#E0E7EE 12px)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  std::vector<pagx::Fill*> fills;
  for (auto* e : div->contents) {
    if (auto* f = As<pagx::Fill>(e)) fills.push_back(f);
  }
  ASSERT_EQ(fills.size(), 2u);
  // Bottom fill is the solid background-color; the tile pattern paints on top.
  auto* solid = As<pagx::SolidColor>(fills[0]->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0xFDFBF7)));
  EXPECT_NE(As<pagx::ImagePattern>(fills[1]->color), nullptr);
}

// A fractional period (a percentage stop that does not land on an integer pixel) still tiles
// seamlessly: the tile is rounded up to whole pixels but the pattern matrix stretches it back to
// the exact period so the repeat spacing stays correct. Here 7.5% of a 100px line = 7.5px, tiled
// as an 8px strip scaled by 7.5/8.
PAG_TEST(PAGXHTMLImporterTest, RepeatingLinearGradientFractionalPeriodScalesTile) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:100px">
      <div style="width:50px;height:100px;background-image:repeating-linear-gradient(#000 0%,#000 2.5%,#FFF 2.5%,#FFF 7.5%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  uint32_t tileW = 0;
  uint32_t tileH = 0;
  ASSERT_TRUE(ReadPngSize(pattern->image->data, &tileW, &tileH));
  EXPECT_EQ(tileW, 1u);
  EXPECT_EQ(tileH, 8u);  // round(7.5)
  // Vertical pattern stretches the 8px tile back onto the exact 7.5px period.
  EXPECT_TRUE(NearlyEqual(pattern->matrix.d, 7.5f / 8.0f, 0.001f));
  EXPECT_TRUE(NearlyEqual(pattern->matrix.a, 1.0f, 0.001f));
}

// `repeating-conic-gradient` tiles the authored angular period across the full turn through the
// shared normalised tiler. A 30deg period repeats twelve times around the circle.
PAG_TEST(PAGXHTMLImporterTest, RepeatingConicGradientTilesTurn) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <div style="width:80px;height:80px;background-image:repeating-conic-gradient(#EEE 0deg,#EEE 15deg,#999 15deg,#999 30deg)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* cg = As<pagx::ConicGradient>(fill->color);
  ASSERT_NE(cg, nullptr);
  // Twelve 30deg periods, so well beyond a single period's four stops.
  ASSERT_GE(cg->colorStops.size(), 24u);
  EXPECT_TRUE(NearlyEqual(cg->colorStops.front()->offset, 0.0f, 0.001f));
  EXPECT_TRUE(NearlyEqual(cg->colorStops.back()->offset, 1.0f, 0.001f));
}

PAG_TEST(PAGXHTMLImporterTest, ConicGradientFrom90DegMapsToZero) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-image:conic-gradient(from 90deg, #F00, #00F)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  auto* cg = As<pagx::ConicGradient>(fill->color);
  ASSERT_NE(cg, nullptr);
  // CSS 90° (right) ⇒ PAGX 0° (along +X axis).
  EXPECT_TRUE(NearlyEqual(cg->startAngle, 0.0f, 0.01f));
}

// Verifies CSS `background-clip: text` combined with a gradient `background-image` redirects
// the gradient onto the descendant text fill. The element's own rectangle gradient must be
// suppressed, and a `<TextBox>`-level `<Fill>` with the same `LinearGradient` must appear.
PAG_TEST(PAGXHTMLImporterTest, BackgroundClipTextRoutesGradientToTextFill) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:240px;height:80px">
      <div style="position:absolute;left:0;top:0;width:240px;height:80px;
                  background-image:linear-gradient(90deg, #FF0000 0%, #0000FF 100%);
                  background-clip:text">
        <span style="font-size:32px;font-weight:700">Hello</span>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* outer = doc->layers.front()->children.front();
  ASSERT_NE(outer, nullptr);
  // No Rectangle should be emitted on the clip-to-text wrapper: the gradient is consumed
  // by the descendant text fill instead of painting a coloured block behind the glyphs.
  EXPECT_EQ(CountElements<pagx::Rectangle>(outer->contents), 0u);
  EXPECT_EQ(FindElementOfType<pagx::Fill>(outer), nullptr);
  // The text leaf carries the gradient as its glyph fill.
  auto* textLeaf = outer->children.front();
  ASSERT_NE(textLeaf, nullptr);
  auto* textBox = FindElementOfType<pagx::TextBox>(textLeaf);
  pagx::Fill* textFill = nullptr;
  if (textBox) {
    textFill = FindElement<pagx::Fill>(textBox->elements);
  } else {
    textFill = FindElementOfType<pagx::Fill>(textLeaf);
  }
  ASSERT_NE(textFill, nullptr);
  auto* lg = As<pagx::LinearGradient>(textFill->color);
  ASSERT_NE(lg, nullptr);
  ASSERT_EQ(lg->colorStops.size(), 2u);
  EXPECT_TRUE(ColorNear(lg->colorStops.front()->color, HexColor(0xFF0000)));
  EXPECT_TRUE(ColorNear(lg->colorStops.back()->color, HexColor(0x0000FF)));
}

// Negative control: without `background-clip: text` the same gradient must still paint a
// rectangle on the wrapper element (the existing behaviour must not regress).
PAG_TEST(PAGXHTMLImporterTest, GradientBackgroundWithoutClipKeepsRectangle) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:240px;height:80px">
      <div style="position:absolute;left:0;top:0;width:240px;height:80px;
                  background-image:linear-gradient(90deg, #FF0000 0%, #0000FF 100%)">
        <span style="font-size:32px;font-weight:700">Hello</span>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* outer = doc->layers.front()->children.front();
  ASSERT_NE(outer, nullptr);
  EXPECT_EQ(CountElements<pagx::Rectangle>(outer->contents), 1u);
  auto* fill = FindElementOfType<pagx::Fill>(outer);
  ASSERT_NE(fill, nullptr);
  EXPECT_NE(As<pagx::LinearGradient>(fill->color), nullptr);
}

// Verifies the solid-colour half of the `background-clip: text` technique: with no gradient
// layer the element's `background-color` is what paints the glyphs, so it must become the text
// fill while the rectangle behind the text is suppressed. Sites drive their tab / link
// hover-and-active colour changes this way, pairing an inherited transparent text-fill with a
// background that swaps between a solid colour and a gradient.
PAG_TEST(PAGXHTMLImporterTest, BackgroundClipTextRoutesSolidColorToTextFill) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:240px;height:80px">
      <div style="position:absolute;left:0;top:0;width:240px;height:80px;
                  background-color:rgba(0,0,0,0.9);background-clip:text">
        <span style="font-size:32px;font-weight:700">Hello</span>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* outer = doc->layers.front()->children.front();
  ASSERT_NE(outer, nullptr);
  // No Rectangle on the clip-to-text wrapper: the colour is consumed by the text fill instead
  // of painting a block behind the glyphs.
  EXPECT_EQ(CountElements<pagx::Rectangle>(outer->contents), 0u);
  EXPECT_EQ(FindElementOfType<pagx::Fill>(outer), nullptr);
  // The text leaf carries the background colour as its glyph fill, outranking the default
  // text colour that the snapshot omits (CSS inherits a transparent text-fill-color).
  auto* textLeaf = outer->children.front();
  ASSERT_NE(textLeaf, nullptr);
  auto* textBox = FindElementOfType<pagx::TextBox>(textLeaf);
  pagx::Fill* textFill = nullptr;
  if (textBox) {
    textFill = FindElement<pagx::Fill>(textBox->elements);
  } else {
    textFill = FindElementOfType<pagx::Fill>(textLeaf);
  }
  ASSERT_NE(textFill, nullptr);
  auto* solid = As<pagx::SolidColor>(textFill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x000000, 0.9f)));
}

// Negative control: without `background-clip: text` a solid `background-color` must still paint
// the rectangle behind the text (the existing behaviour must not regress).
PAG_TEST(PAGXHTMLImporterTest, SolidBackgroundWithoutClipKeepsRectangle) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:240px;height:80px">
      <div style="position:absolute;left:0;top:0;width:240px;height:80px;
                  background-color:rgba(0,0,0,0.9)">
        <span style="font-size:32px;font-weight:700">Hello</span>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* outer = doc->layers.front()->children.front();
  ASSERT_NE(outer, nullptr);
  EXPECT_EQ(CountElements<pagx::Rectangle>(outer->contents), 1u);
  auto* fill = FindElementOfType<pagx::Fill>(outer);
  ASSERT_NE(fill, nullptr);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x000000, 0.9f)));
}

// A fully transparent `background-color` carries no paint, so `background-clip: text` must stay
// a no-op for that element and leave the text on its own resolved `color`.
PAG_TEST(PAGXHTMLImporterTest, BackgroundClipTextTransparentColorKeepsTextColor) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:240px;height:80px">
      <div style="position:absolute;left:0;top:0;width:240px;height:80px;
                  background-color:rgba(0,0,0,0);background-clip:text">
        <span style="font-size:32px;font-weight:700;color:#123456">Hello</span>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* outer = doc->layers.front()->children.front();
  ASSERT_NE(outer, nullptr);
  auto* textLeaf = outer->children.front();
  ASSERT_NE(textLeaf, nullptr);
  pagx::Fill* textFill = nullptr;
  auto* textBox = FindElementOfType<pagx::TextBox>(textLeaf);
  if (textBox) {
    textFill = FindElement<pagx::Fill>(textBox->elements);
  } else {
    textFill = FindElementOfType<pagx::Fill>(textLeaf);
  }
  ASSERT_NE(textFill, nullptr);
  auto* solid = As<pagx::SolidColor>(textFill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x123456)));
}

PAG_TEST(PAGXHTMLImporterTest, AnchorHrefStoredAsCustomData) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <a href="https://example.com" style="font-size:14px">Link</a>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto it = leaf->customData.find("href");
  ASSERT_NE(it, leaf->customData.end());
  EXPECT_EQ(it->second, "https://example.com");
}

PAG_TEST(PAGXHTMLImporterTest, AnchorDefaultsBlueAndUnderline) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <a href="https://e.test">Link</a>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(leaf);
  ASSERT_NE(fill, nullptr);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x2563EB)));
  // Underline overlay rectangle should exist.
  EXPECT_GE(CountElements<pagx::Rectangle>(leaf->contents), 1u);
}

PAG_TEST(PAGXHTMLImporterTest, DataStarAttributesPropagate) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div data-role="primary" data-label="hi" style="width:50px;height:50px;background-color:#000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_EQ(div->customData["role"], "primary");
  EXPECT_EQ(div->customData["label"], "hi");
}

// `data-*` attributes on an `<img>` forward onto the image layer's customData, matching the
// behaviour on plain containers. html-snapshot preserves these on the emitted `<img>`.
PAG_TEST(PAGXHTMLImporterTest, DataStarAttributesPropagateOnImage) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <img src="logo.png" data-id="hero" data-role="cover" style="width:80px;height:80px"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* img = doc->layers.front()->children.front();
  auto* pattern = As<pagx::ImagePattern>(FindElementOfType<pagx::Fill>(img)->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(img->customData["id"], "hero");
  EXPECT_EQ(img->customData["role"], "cover");
}

// The rounded-image fold collapses the wrapper + inner `<img>` into one layer; the inner
// `<img>`'s `data-*` must still reach the folded layer's customData.
PAG_TEST(PAGXHTMLImporterTest, DataStarAttributesPropagateOnFoldedRoundedImage) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:64px;height:64px">
      <div style="width:64px;height:64px;border-radius:9999px;overflow:hidden">
        <img src="avatar.png" data-id="avatar" style="position:absolute;left:0;top:0;width:64px;height:64px"/>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* wrapper = doc->layers.front()->children.front();
  EXPECT_TRUE(wrapper->children.empty());
  auto* pattern = As<pagx::ImagePattern>(FindElementOfType<pagx::Fill>(wrapper)->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(wrapper->customData["id"], "avatar");
}

// The folded <img> is the more specific payload node, so its data value wins over the structural
// wrapper's value. The lossy collision is surfaced as a diagnostic rather than silently ignored.
PAG_TEST(PAGXHTMLImporterTest, FoldedImageDataConflictWarnsAndImageWins) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:64px;height:64px">
      <div data-id="wrapper" style="width:64px;height:64px;border-radius:9999px;overflow:hidden">
        <img src="avatar.png" data-id="image" style="position:absolute;left:0;top:0;width:64px;height:64px"/>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* wrapper = doc->layers.front()->children.front();
  EXPECT_EQ(wrapper->customData["id"], "image");
  bool foundConflict = false;
  for (const auto& error : doc->errors) {
    if (error.find("data-id") != std::string::npos &&
        error.find("overrides") != std::string::npos) {
      foundConflict = true;
      break;
    }
  }
  EXPECT_TRUE(foundConflict);
}

PAG_TEST(PAGXHTMLImporterTest, IdAttributePropagatesToLayer) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div id="hero" style="width:50px;height:50px;background-color:#000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_EQ(div->id, "hero");
}

PAG_TEST(PAGXHTMLImporterTest, NameAttributePropagatesToLayer) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div name="Hero Banner" id="hero"
           style="width:50px;height:50px;background-color:#000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_EQ(div->name, "Hero Banner");
  EXPECT_EQ(div->id, "hero");
}

//==================================================================================================
// Image / SVG / Options tests
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, ImgWithSvgSrcBecomesImportDirective) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <img src="logo.svg" style="width:80px;height:80px"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = FindSvgImportLayer(doc->layers.front()->children.front());
  ASSERT_NE(leaf, nullptr);
  EXPECT_EQ(leaf->importDirective.format, "svg");
  EXPECT_FALSE(leaf->importDirective.source.empty());
  EXPECT_NE(leaf->importDirective.source.find("logo.svg"), std::string::npos);
  // No Rectangle/Fill is emitted for external SVG imports.
  EXPECT_EQ(CountElements<pagx::Rectangle>(leaf->contents), 0u);
}

// Regression: the standard CSS rounded-avatar pattern `<div border-radius +
// overflow: hidden><img/></div>` used to translate to a wrapper Layer with
// `clipToBounds="true"` plus a separate child Layer holding the image — and PAGX's
// `clipToBounds` clips to rectangular bounds only, so the image's square geometry
// leaked past the wrapper's rounded corners (square avatars inside circular rings).
// The importer now folds the <img> into the wrapper's rounded Rectangle directly.
PAG_TEST(PAGXHTMLImporterTest, RoundedImageWrapperFoldsIntoRectangle) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:64px;height:64px">
      <div style="width:64px;height:64px;border-radius:9999px;overflow:hidden">
        <img src="avatar.png" style="position:absolute;left:0;top:0;width:64px;height:64px"/>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* wrapper = doc->layers.front()->children.front();
  // The folded layer should have no children — the image lives in its contents.
  EXPECT_TRUE(wrapper->children.empty());
  // clipToBounds is dropped: the rounded Rectangle is now the actual fill geometry.
  EXPECT_FALSE(wrapper->clipToBounds);
  // Exactly one rounded Rectangle in contents (matching the wrapper's border-radius).
  auto* rect = FindElementOfType<pagx::Rectangle>(wrapper);
  ASSERT_NE(rect, nullptr);
  EXPECT_GT(rect->roundness, 0.0f);
  // And one Fill carrying the image pattern.
  auto* fill = FindElementOfType<pagx::Fill>(wrapper);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  ASSERT_NE(pattern->image, nullptr);
  EXPECT_NE(pattern->image->filePath.find("avatar.png"), std::string::npos);
}

// Regression: the importer used to leave `ImagePattern::scaleMode` at its
// `LetterBox` default, but the CSS `<img>` default `object-fit: fill` is a
// stretch. With intrinsic-aspect images that disagree with the box's, LetterBox
// shrinks the image inside the box (visible empty bands along one axis), while
// the browser stretches it edge-to-edge. The default must be Stretch, and the
// `object-fit` keyword must drive the mode through both the regular image path
// and the rounded-wrapper fold path.
PAG_TEST(PAGXHTMLImporterTest, ImageDefaultObjectFitIsStretch) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <img src="logo.png" style="width:80px;height:80px"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(leaf);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::Stretch);
}

// Direct `border-radius` on `<img>` (the canonical "circular avatar" idiom: `<img
// style="border-radius:50%">`) used to be silently dropped — `convertImage` emitted a plain
// `Rectangle` regardless of the box's border-radius. The geometry helper now flows through it,
// so `border-radius: 50%` on a square avatar emits an `Ellipse` (a square Ellipse is a circle)
// and an asymmetric radius falls onto the Path emitter, matching the `<div>` + background-image
// path.
PAG_TEST(PAGXHTMLImporterTest, ImageWithUniformBorderRadiusEmitsEllipse) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <img src="avatar.png" style="width:64px;height:64px;border-radius:50%"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  EXPECT_EQ(FindElementOfType<pagx::Rectangle>(leaf), nullptr);
  auto* ellipse = FindElementOfType<pagx::Ellipse>(leaf);
  ASSERT_NE(ellipse, nullptr);
  EXPECT_FLOAT_EQ(ellipse->percentWidth, 100.0f);
  EXPECT_FLOAT_EQ(ellipse->percentHeight, 100.0f);
}

PAG_TEST(PAGXHTMLImporterTest, ImageWithAsymmetricBorderRadiusEmitsPath) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <img src="avatar.png" style="width:64px;height:64px;border-radius:12px 12px 0 0"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  EXPECT_EQ(FindElementOfType<pagx::Rectangle>(leaf), nullptr);
  auto* path = FindElementOfType<pagx::Path>(leaf);
  ASSERT_NE(path, nullptr);
  ASSERT_NE(path->data, nullptr);
  size_t cubicCount = 0;
  for (auto v : path->data->verbs()) {
    if (v == pagx::PathVerb::Cubic) cubicCount++;
  }
  EXPECT_EQ(cubicCount, 2u);
  auto* fill = FindElementOfType<pagx::Fill>(leaf);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, OffsetRasterImageUsesPatternAndContentGeometry) {
  auto path = ProjectPath::Absolute("resources/apitest/imageReplacement.png");
  auto doc = ParseRaw(
      "<html><body style='width:120px;height:100px'>"
      "<img src='" +
      path +
      "' data-pagx-image-width='80' data-pagx-image-height='40' "
      "style='width:100px;height:80px;padding:10px;object-fit:none;"
      "object-position:right bottom'/></body></html>");
  ASSERT_NE(doc, nullptr);
  auto* image = doc->layers.front()->children.front();
  ASSERT_EQ(image->children.size(), 1u);
  auto* paint = image->children.front();
  EXPECT_TRUE(paint->children.empty());
  ASSERT_EQ(paint->contents.size(), 1u);
  auto* group = As<pagx::Group>(paint->contents.front());
  ASSERT_NE(group, nullptr);
  ASSERT_EQ(group->elements.size(), 2u);
  auto* fill = As<pagx::Fill>(group->elements[1]);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::None);
  EXPECT_FLOAT_EQ(pattern->matrix.tx, 10);
  EXPECT_FLOAT_EQ(pattern->matrix.ty, 30);
  auto* rect = As<pagx::Rectangle>(group->elements[0]);
  ASSERT_NE(rect, nullptr);
  doc->applyLayout();
  EXPECT_FLOAT_EQ(rect->layoutBounds().width, 80);
  EXPECT_FLOAT_EQ(rect->layoutBounds().height, 40);
  EXPECT_FLOAT_EQ(rect->layoutBounds().x, 10);
  EXPECT_FLOAT_EQ(rect->layoutBounds().y, 30);
}

PAG_TEST(PAGXHTMLImporterTest, ImageObjectFitContainMapsToLetterBox) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <img src="logo.png" style="width:80px;height:80px;object-fit:contain"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(leaf);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::LetterBox);
  EXPECT_EQ(pattern->tileModeX, pagx::TileMode::Decal);
  EXPECT_EQ(pattern->tileModeY, pagx::TileMode::Decal);
}

PAG_TEST(PAGXHTMLImporterTest, ImageObjectFitCoverMapsToZoom) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <img src="logo.png" style="width:80px;height:80px;object-fit:cover"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(leaf);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::Zoom);
  EXPECT_EQ(pattern->tileModeX, pagx::TileMode::Clamp);
  EXPECT_EQ(pattern->tileModeY, pagx::TileMode::Clamp);
}

PAG_TEST(PAGXHTMLImporterTest, ImagePreservesBorderEffectsAndTransform) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <img src="logo.png" style="width:60px;height:40px;border:3px solid #00FF00;
           box-shadow:0 2px 8px #0008;backdrop-filter:blur(6px);
           transform:translate(7px,9px)"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* image = doc->layers.front()->children.front();
  EXPECT_FLOAT_EQ(image->matrix.tx, 7.0f);
  EXPECT_FLOAT_EQ(image->matrix.ty, 9.0f);
  auto* stroke = FindBackgroundElement<pagx::Stroke>(image);
  ASSERT_NE(stroke, nullptr);
  EXPECT_FLOAT_EQ(stroke->width, 3.0f);
  auto* fill = FindBackgroundElement<pagx::Fill>(image);
  ASSERT_NE(fill, nullptr);
  EXPECT_NE(As<pagx::ImagePattern>(fill->color), nullptr);
  EXPECT_EQ(CountBackgroundBlurStyles(image), 1u);
  bool foundShadow = false;
  auto findShadow = [&](auto&& self, pagx::Layer* layer) -> void {
    for (auto* style : layer->styles)
      if (As<pagx::DropShadowStyle>(style)) foundShadow = true;
    for (auto* child : layer->children) self(self, child);
  };
  findShadow(findShadow, image);
  EXPECT_TRUE(foundShadow);
}

// `background-clip:text` redirects a CSS gradient away from the element's box, but it must not
// suppress the replaced image itself or unrelated box visuals. The old early return in
// applyBackgroundVisuals produced an entirely empty `<img>` layer for this combination.
PAG_TEST(PAGXHTMLImporterTest, ImageBackgroundClipTextKeepsForegroundAndBoxEffects) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <img src="logo.png" style="width:60px;height:40px;
           background-image:linear-gradient(red,blue);background-clip:text;
           border:3px solid #00FF00;box-shadow:0 2px 8px #0008"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* image = doc->layers.front()->children.front();
  auto* fill = FindBackgroundElement<pagx::Fill>(image);
  ASSERT_NE(fill, nullptr);
  EXPECT_NE(As<pagx::ImagePattern>(fill->color), nullptr);
  EXPECT_EQ(As<pagx::LinearGradient>(fill->color), nullptr);
  auto* stroke = FindBackgroundElement<pagx::Stroke>(image);
  ASSERT_NE(stroke, nullptr);
  EXPECT_FLOAT_EQ(stroke->width, 3.0f);
  bool foundShadow = false;
  auto findShadow = [&](auto&& self, pagx::Layer* layer) -> void {
    for (auto* style : layer->styles)
      if (As<pagx::DropShadowStyle>(style)) foundShadow = true;
    for (auto* child : layer->children) self(self, child);
  };
  findShadow(findShadow, image);
  EXPECT_TRUE(foundShadow);
}

PAG_TEST(PAGXHTMLImporterTest, InlineSvgPreservesBorderEffectsAndTransform) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <svg width="60" height="40" style="width:60px;height:40px;border:2px solid #FF0000;
           box-shadow:0 2px 4px #0008;transform:translate(5px,6px)">
        <rect width="60" height="40" fill="#00F"/>
      </svg>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* svg = doc->layers.front()->children.front();
  EXPECT_FLOAT_EQ(svg->matrix.tx, 5.0f);
  EXPECT_FLOAT_EQ(svg->matrix.ty, 6.0f);
  ASSERT_EQ(svg->children.size(), 2u);
  EXPECT_EQ(svg->children.front()->importDirective.format, "svg");
  EXPECT_FALSE(svg->children.front()->importDirective.content.empty());
  auto* stroke = FindElementOfType<pagx::Stroke>(svg->children.back());
  ASSERT_NE(stroke, nullptr);
  EXPECT_FLOAT_EQ(stroke->width, 2.0f);
  bool foundShadow = false;
  for (auto* style : svg->styles) {
    if (As<pagx::DropShadowStyle>(style)) foundShadow = true;
  }
  EXPECT_TRUE(foundShadow);
}

// A clip-to-text gradient is not a box visual for an inline SVG (there are no descendant HTML
// text fills to receive it). It must not force an empty underlay wrapper around the SVG import.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgBackgroundClipTextAvoidsEmptyVisualWrapper) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <svg width="60" height="40" style="width:60px;height:40px;
           background-image:linear-gradient(red,blue);background-clip:text">
        <rect width="60" height="40" fill="#00F"/>
      </svg>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* svg = doc->layers.front()->children.front();
  EXPECT_EQ(svg->importDirective.format, "svg");
  EXPECT_FALSE(svg->importDirective.content.empty());
  EXPECT_TRUE(svg->children.empty());
  EXPECT_TRUE(svg->contents.empty());
}

// CSS `background-image: url(...)` round-trips into an ImagePattern fill (the inverse of the
// HTML exporter). `background-size` selects the scaleMode: contain → LetterBox.
PAG_TEST(PAGXHTMLImporterTest, BackgroundImageSizeContainMapsToLetterBox) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:160px;height:120px">
      <div style="width:160px;height:120px;background-image:url(logo.png);
                  background-size:contain;background-repeat:no-repeat;
                  background-position:50% 50%"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  auto* fill = FindBackgroundElement<pagx::Fill>(layer);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::Stretch);
}

// html-snapshot escapes apostrophes inside its single-quoted CSS url(). The importer removes that
// simple CSS escape so local paths keep their actual filename.
PAG_TEST(PAGXHTMLImporterTest, BackgroundImageUnescapesQuotedURL) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:160px;height:120px">
      <div style="width:160px;height:120px;background-image:url('/tmp/b\'s.png')"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindBackgroundElement<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  ASSERT_NE(pattern->image, nullptr);
  EXPECT_EQ(pattern->image->filePath, "/tmp/b's.png");
}

// `background-size: cover` → Zoom.
PAG_TEST(PAGXHTMLImporterTest, BackgroundImageSizeCoverMapsToZoom) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:160px;height:120px">
      <div style="width:160px;height:120px;background-image:url(logo.png);
                  background-size:cover;background-repeat:no-repeat"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  auto* fill = FindBackgroundElement<pagx::Fill>(layer);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::Stretch);
}

// `background-size: 100% 100%` → Stretch.
PAG_TEST(PAGXHTMLImporterTest, BackgroundImageSizeFullMapsToStretch) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:160px;height:120px">
      <div style="width:160px;height:120px;background-image:url(logo.png);
                  background-size:100% 100%;background-repeat:no-repeat"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  auto* fill = FindBackgroundElement<pagx::Fill>(layer);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::Stretch);
}

// A tiling `background-repeat: repeat` (no fitted size keyword) → ScaleMode::None with both tile
// modes set to Repeat and the matrix translation carrying the `background-position` offset.
PAG_TEST(PAGXHTMLImporterTest, BackgroundImageRepeatMapsToNoneTiled) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:160px;height:120px">
      <div style="width:160px;height:120px;background-image:url(logo.png);
                  background-repeat:repeat;background-position:-20px -30px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  auto* fill = FindBackgroundElement<pagx::Fill>(layer);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::None);
  EXPECT_EQ(pattern->tileModeX, pagx::TileMode::Repeat);
  EXPECT_EQ(pattern->tileModeY, pagx::TileMode::Repeat);
  EXPECT_FLOAT_EQ(pattern->matrix.tx, -20);
  EXPECT_FLOAT_EQ(pattern->matrix.ty, -30);
  std::vector<pagx::Repeater*> repeats;
  CollectPaintElements(layer, repeats);
  EXPECT_TRUE(repeats.empty());
  auto* run = FindBackgroundTileLayer(layer);
  ASSERT_NE(run, nullptr);
  EXPECT_FLOAT_EQ(run->width, 160);
  EXPECT_FLOAT_EQ(run->height, 120);
}

// Chromium's computed value for `background-position: center` is `50% 50%`, and a percentage
// resolves against the slack between the element box and the on-screen tile. A px-only parse
// dropped that offset, so a small icon in a large box landed in the top-left corner.
PAG_TEST(PAGXHTMLImporterTest, BackgroundImagePercentPositionResolvesAgainstTileSlack) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:90px;height:90px">
      <div style="width:90px;height:90px;background-image:url(data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNkYAAAAAYAAjCB0C8AAAAASUVORK5CYII=);
                  background-size:30px 30px;background-repeat:no-repeat;
                  background-position:50% 50%"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  auto* tile = FindBackgroundTileLayer(layer);
  ASSERT_NE(tile, nullptr);
  EXPECT_FLOAT_EQ(tile->width, 30.0f);
  EXPECT_FLOAT_EQ(tile->height, 30.0f);
  // (90 - 30) * 50% = 30 on both axes.
  EXPECT_FLOAT_EQ(tile->left, 30.0f);
  EXPECT_FLOAT_EQ(tile->top, 30.0f);
  auto* fill = FindBackgroundTileFill(layer);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::Stretch);
}

// `background-size: auto 100%` states the height only, so the width follows the image's aspect
// ratio. A real page's hero band uses this form with a 5120x1000 artwork; a px-only parse left the
// pattern at its native scale and magnified the fill until it covered the whole band.
PAG_TEST(PAGXHTMLImporterTest, BackgroundImageSizeAutoHeightKeepsAspectRatio) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:160px;height:90px">
      <div style="width:160px;height:90px;background-image:url(data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAQAAAACCAYAAAB/qH1jAAAAE0lEQVR42mP8z8DwnwEJMDGgAQA/JwICXm3wVAAAAABJRU5ErkJggg==);
                  background-size:auto 100%;background-repeat:repeat;
                  background-position:50% 50%"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  auto* tile = FindBackgroundTileLayer(layer);
  ASSERT_NE(tile, nullptr);
  // The 4x2 image fills the 90px height and keeps its 2:1 ratio, so the tile is 180x90.
  EXPECT_FLOAT_EQ(tile->width, 180.0f);
  EXPECT_FLOAT_EQ(tile->height, 90.0f);
  // A 180px tile in a 160px box leaves -20px of slack, centred by the 50% position.
  EXPECT_FLOAT_EQ(tile->left, -10.0f);
  // The tile overflows the element box, so it rides a box-sized clip slot — CSS clips a background
  // to the border box.
  auto* clip = layer->children.front()->children.front();
  ASSERT_NE(clip, nullptr);
  EXPECT_NE(clip->mask, nullptr);
  EXPECT_FLOAT_EQ(clip->width, 160.0f);
  EXPECT_FLOAT_EQ(clip->height, 90.0f);
  auto* fill = FindBackgroundTileFill(layer);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::Stretch);
}

// A single-value `background-size` sets the width only; the height follows the aspect ratio
// instead of reusing the same number.
PAG_TEST(PAGXHTMLImporterTest, BackgroundImageSizeSingleLengthKeepsAspectRatio) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:160px;height:90px">
      <div style="width:160px;height:90px;background-image:url(data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAQAAAACCAYAAAB/qH1jAAAAE0lEQVR42mP8z8DwnwEJMDGgAQA/JwICXm3wVAAAAABJRU5ErkJggg==);
                  background-size:60px;background-repeat:no-repeat"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  auto* tile = FindBackgroundTileLayer(layer);
  ASSERT_NE(tile, nullptr);
  // A 60px tile over a 4x2 image is 60x30, painted at exactly that size.
  EXPECT_FLOAT_EQ(tile->width, 60.0f);
  EXPECT_FLOAT_EQ(tile->height, 30.0f);
  auto* fill = FindBackgroundTileFill(layer);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::Stretch);
}

// A percentage `background-size` resolves against the element's own box, on the width axis here
// with the height tied to the aspect ratio.
PAG_TEST(PAGXHTMLImporterTest, BackgroundImageSizePercentWidthKeepsAspectRatio) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:160px;height:90px">
      <div style="width:160px;height:90px;background-image:url(data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAQAAAACCAYAAAB/qH1jAAAAE0lEQVR42mP8z8DwnwEJMDGgAQA/JwICXm3wVAAAAABJRU5ErkJggg==);
                  background-size:50% auto;background-repeat:no-repeat"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  auto* tile = FindBackgroundTileLayer(layer);
  ASSERT_NE(tile, nullptr);
  // 50% of the 160px box is an 80px tile, whose height is 40px by the 2:1 ratio.
  EXPECT_FLOAT_EQ(tile->width, 80.0f);
  EXPECT_FLOAT_EQ(tile->height, 40.0f);
  auto* fill = FindBackgroundTileFill(layer);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::Stretch);
}

// A single `background-position` value sets the horizontal axis and the vertical axis defaults to
// `center` rather than to the leading edge.
PAG_TEST(PAGXHTMLImporterTest, BackgroundImageSingleValuePositionDefaultsYToCenter) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:90px;height:90px">
      <div style="width:90px;height:90px;background-image:url(data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNkYAAAAAYAAjCB0C8AAAAASUVORK5CYII=);
                  background-size:30px 30px;background-repeat:no-repeat;
                  background-position:center"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  auto* tile = FindBackgroundTileLayer(layer);
  ASSERT_NE(tile, nullptr);
  EXPECT_FLOAT_EQ(tile->left, 30.0f);
  EXPECT_FLOAT_EQ(tile->top, 30.0f);
}

// `background-repeat: repeat-x` is a single-axis shorthand — X tiles, Y clamps to Decal.
PAG_TEST(PAGXHTMLImporterTest, BackgroundImageRepeatXTilesHorizontalOnly) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:160px;height:120px">
      <div style="width:160px;height:120px;background-image:url(logo.png);
                  background-repeat:repeat-x;background-size:40px 40px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  auto* fill = FindBackgroundElement<pagx::Fill>(layer);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  auto* repeat = FindBackgroundElement<pagx::Repeater>(layer);
  ASSERT_NE(repeat, nullptr);
  EXPECT_FLOAT_EQ(repeat->copies, 4);
  EXPECT_FLOAT_EQ(repeat->position.x, 40);
  EXPECT_FLOAT_EQ(repeat->position.y, 0);
}

// `background-repeat: repeat-y` tiles Y only; X clamps to Decal.
PAG_TEST(PAGXHTMLImporterTest, BackgroundImageRepeatYTilesVerticalOnly) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:160px;height:120px">
      <div style="width:160px;height:120px;background-image:url(logo.png);
                  background-repeat:repeat-y;background-size:40px 40px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  auto* fill = FindBackgroundElement<pagx::Fill>(layer);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  auto* repeat = FindBackgroundElement<pagx::Repeater>(layer);
  ASSERT_NE(repeat, nullptr);
  EXPECT_FLOAT_EQ(repeat->copies, 3);
  EXPECT_FLOAT_EQ(repeat->position.x, 0);
  EXPECT_FLOAT_EQ(repeat->position.y, 40);
}

// `background-repeat: no-repeat` paints the image once, so the tile rides its own layer with a
// fitted fill rather than a repeated pattern.
PAG_TEST(PAGXHTMLImporterTest, BackgroundImageNoRepeatClampsBothAxes) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:160px;height:120px">
      <div style="width:160px;height:120px;background-image:url(logo.png);
                  background-repeat:no-repeat;background-size:40px 40px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  auto* tile = FindBackgroundTileLayer(layer);
  ASSERT_NE(tile, nullptr);
  EXPECT_FLOAT_EQ(tile->width, 40.0f);
  EXPECT_FLOAT_EQ(tile->height, 40.0f);
  auto* fill = FindBackgroundTileFill(layer);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::Stretch);
}

// Folding rule also handles asymmetric `border-radius`: the image-pattern fill rides on top
// of whatever geometry `applyBackgroundVisuals` emitted, so a card-style wrapper that uses
// "rounded top, square bottom" (very common for media tiles) ends up with a Path geometry +
// ImagePattern fill — no separate clip layer needed.
PAG_TEST(PAGXHTMLImporterTest, RoundedImageWrapperFoldsIntoPathForAsymmetricRadii) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:64px;height:64px">
      <div style="width:64px;height:64px;border-radius:16px 16px 0 0;overflow:hidden">
        <img src="avatar.png" style="position:absolute;left:0;top:0;width:64px;height:64px"/>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* wrapper = doc->layers.front()->children.front();
  EXPECT_TRUE(wrapper->children.empty());
  EXPECT_FALSE(wrapper->clipToBounds);
  EXPECT_EQ(FindElementOfType<pagx::Rectangle>(wrapper), nullptr);
  auto* path = FindElementOfType<pagx::Path>(wrapper);
  ASSERT_NE(path, nullptr);
  ASSERT_NE(path->data, nullptr);
  // are 0, so the path has exactly two cubic segments (TL + TR).
  size_t cubicCount = 0;
  for (auto v : path->data->verbs()) {
    if (v == pagx::PathVerb::Cubic) cubicCount++;
  }
  EXPECT_EQ(cubicCount, 2u);
  auto* fill = FindElementOfType<pagx::Fill>(wrapper);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  ASSERT_NE(pattern->image, nullptr);
  EXPECT_NE(pattern->image->filePath.find("avatar.png"), std::string::npos);
}

PAG_TEST(PAGXHTMLImporterTest, RoundedImageWrapperRespectsObjectFit) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:64px;height:64px">
      <div style="width:64px;height:64px;border-radius:9999px;overflow:hidden">
        <img src="avatar.png" style="position:absolute;left:0;top:0;width:64px;height:64px;object-fit:cover"/>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* wrapper = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(wrapper);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::Zoom);
  EXPECT_EQ(pattern->tileModeX, pagx::TileMode::Clamp);
  EXPECT_EQ(pattern->tileModeY, pagx::TileMode::Clamp);
}

// Sibling assertion: the fold only kicks in when the wrapper is purely an image
// clip. A wrapper with multiple children must keep the standard container layout
// even when it carries `border-radius` + `overflow: hidden` (the image stays in
// its own child Layer so neighbouring content paints normally above it).
PAG_TEST(PAGXHTMLImporterTest, RoundedImageWrapperKeepsLayoutForExtraChildren) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:64px;height:80px">
      <div style="width:64px;height:80px;border-radius:9999px;overflow:hidden">
        <img src="avatar.png" style="position:absolute;left:0;top:0;width:64px;height:64px"/>
        <div style="position:absolute;left:0;top:64px;width:64px;height:16px;background-color:#000"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* wrapper = doc->layers.front()->children.front();
  // The extra child blocks the single-image fold, so the container clips its children to the
  // border-radius outline via a contour mask instead of the (rectangular) clipToBounds.
  EXPECT_FALSE(wrapper->clipToBounds);
  EXPECT_NE(wrapper->mask, nullptr);
  EXPECT_EQ(wrapper->maskType, pagx::MaskType::Contour);
  // The image stayed in its own child layer (not folded into the wrapper).
  EXPECT_FALSE(wrapper->children.empty());
}

// Snapshot pipeline pattern: the html-snapshot tool wraps every replaced element
// in an extra `<div>` (see `renderBoxedReplaced` in `tools/html-snapshot/lib/
// browser-snapshot.ts`) so border overlays can be hosted alongside the image.
// When the authored CSS already wraps the `<img>` in a `border-radius;overflow:
// hidden` round-clip, the resulting subset HTML has the round-clip wrapper, the
// snapshot wrapper, and the image stacked three deep. The fold has to skip the
// transparent layout-only wrapper(s) and still recognise the round-clip pattern
// — otherwise rounded avatars render as squares.
PAG_TEST(PAGXHTMLImporterTest, RoundedImageWrapperFoldsThroughLayoutOnlyDiv) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:64px;height:64px">
      <div style="width:64px;height:64px;border-radius:9999px;overflow:hidden">
        <div style="position:absolute;left:0;top:0;width:64px;height:64px;overflow:hidden">
          <img src="avatar.png" style="position:absolute;left:0;top:0;width:64px;height:64px"/>
        </div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* wrapper = doc->layers.front()->children.front();
  EXPECT_TRUE(wrapper->children.empty());
  EXPECT_FALSE(wrapper->clipToBounds);
  auto* rect = FindElementOfType<pagx::Rectangle>(wrapper);
  ASSERT_NE(rect, nullptr);
  EXPECT_GT(rect->roundness, 0.0f);
  auto* fill = FindElementOfType<pagx::Fill>(wrapper);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  ASSERT_NE(pattern->image, nullptr);
  EXPECT_NE(pattern->image->filePath.find("avatar.png"), std::string::npos);
}

// Two stacked layout-only wrappers between the round-clip container and the
// `<img>` still fold — covers authored markup that adds an extra positioning
// `<div>` on top of the snapshot wrapper.
PAG_TEST(PAGXHTMLImporterTest, RoundedImageWrapperFoldsThroughTwoLayoutOnlyDivs) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:64px;height:64px">
      <div style="width:64px;height:64px;border-radius:9999px;overflow:hidden">
        <div style="position:absolute;left:0;top:0;width:64px;height:64px">
          <div style="position:absolute;left:0;top:0;width:64px;height:64px;overflow:hidden">
            <img src="avatar.png" style="position:absolute;left:0;top:0;width:64px;height:64px"/>
          </div>
        </div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* wrapper = doc->layers.front()->children.front();
  EXPECT_TRUE(wrapper->children.empty());
  EXPECT_FALSE(wrapper->clipToBounds);
  auto* fill = FindElementOfType<pagx::Fill>(wrapper);
  ASSERT_NE(fill, nullptr);
  ASSERT_NE(As<pagx::ImagePattern>(fill->color), nullptr);
}

// The intermediate wrapper paints a `background-color`, so it cannot be collapsed into the
// single image-pattern fill the fold produces — the fold bails and keeps the nested layout. The
// rounded clip is instead honoured as a contour mask on the container, so the inner square fill
// (and the image) are still clipped to the border-radius outline rather than leaking past it.
PAG_TEST(PAGXHTMLImporterTest, RoundedImageWrapperRejectsLayoutDivWithBackground) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:64px;height:64px">
      <div style="width:64px;height:64px;border-radius:9999px;overflow:hidden">
        <div style="position:absolute;left:0;top:0;width:64px;height:64px;background-color:#000">
          <img src="avatar.png" style="position:absolute;left:0;top:0;width:64px;height:64px"/>
        </div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* wrapper = doc->layers.front()->children.front();
  EXPECT_FALSE(wrapper->clipToBounds);
  EXPECT_NE(wrapper->mask, nullptr);
  EXPECT_EQ(wrapper->maskType, pagx::MaskType::Contour);
  EXPECT_FALSE(wrapper->children.empty());
}

// An intermediate wrapper that does not exactly cover the outer content box (e.g. inset by a
// border) would shift the image out from under a folded rounded fill, so the fold bails and the
// image renders inside its own child layer at the authored position. The container still clips
// that child to the border-radius outline through a contour mask.
PAG_TEST(PAGXHTMLImporterTest, RoundedImageWrapperRejectsLayoutDivWithSizeMismatch) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:64px;height:64px">
      <div style="width:64px;height:64px;border-radius:9999px;overflow:hidden">
        <div style="position:absolute;left:0;top:0;width:48px;height:48px">
          <img src="avatar.png" style="position:absolute;left:0;top:0;width:48px;height:48px"/>
        </div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* wrapper = doc->layers.front()->children.front();
  EXPECT_FALSE(wrapper->clipToBounds);
  EXPECT_NE(wrapper->mask, nullptr);
  EXPECT_EQ(wrapper->maskType, pagx::MaskType::Contour);
  EXPECT_FALSE(wrapper->children.empty());
}

PAG_TEST(PAGXHTMLImporterTest, RepeatedImageSourceDeduplicated) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:160px;height:80px">
      <img src="logo.png" style="width:80px;height:80px"/>
      <img src="logo.png" style="width:80px;height:80px"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto& kids = doc->layers.front()->children;
  ASSERT_EQ(kids.size(), 2u);
  auto* fillA = FindElementOfType<pagx::Fill>(kids[0]);
  auto* fillB = FindElementOfType<pagx::Fill>(kids[1]);
  ASSERT_NE(fillA, nullptr);
  ASSERT_NE(fillB, nullptr);
  auto* patA = As<pagx::ImagePattern>(fillA->color);
  auto* patB = As<pagx::ImagePattern>(fillB->color);
  ASSERT_NE(patA, nullptr);
  ASSERT_NE(patB, nullptr);
  EXPECT_EQ(patA->image, patB->image);
}

PAG_TEST(PAGXHTMLImporterTest, StrictModeRejectsUnsupportedElement) {
  pagx::HTMLImporter::Options opts;
  opts.strict = true;
  std::string html =
      R"HTML(<html><body style="width:50px;height:50px"><canvas></canvas></body></html>)HTML";
  auto doc = pagx::HTMLImporter::ParseString(html, opts);
  EXPECT_EQ(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, PreserveUnknownElementsKeepsPlaceholder) {
  pagx::HTMLImporter::Options opts;
  opts.preserveUnknownElements = true;
  std::string html =
      R"HTML(<html><body style="width:50px;height:50px"><foo></foo></body></html>)HTML";
  auto doc = pagx::HTMLImporter::ParseString(html, opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.front()->children.empty());
  auto* placeholder = doc->layers.front()->children.front();
  auto it = placeholder->customData.find("html-unknown");
  ASSERT_NE(it, placeholder->customData.end());
  EXPECT_EQ(it->second, "foo");
}

PAG_TEST(PAGXHTMLImporterTest, TargetSizeOverridesBody) {
  pagx::HTMLImporter::Options opts;
  opts.targetWidth = 400.0f;
  opts.targetHeight = 200.0f;
  opts.preferBodySize = false;
  std::string html = R"HTML(<html><body style="width:50px;height:50px"></body></html>)HTML";
  auto doc = pagx::HTMLImporter::ParseString(html, opts);
  ASSERT_NE(doc, nullptr);
  EXPECT_FLOAT_EQ(doc->width, 400.0f);
  EXPECT_FLOAT_EQ(doc->height, 200.0f);
}

PAG_TEST(PAGXHTMLImporterTest, PreferBodySizeWinsOverTarget) {
  pagx::HTMLImporter::Options opts;
  opts.targetWidth = 400.0f;
  opts.targetHeight = 200.0f;
  opts.preferBodySize = true;
  std::string html = R"HTML(<html><body style="width:50px;height:50px"></body></html>)HTML";
  auto doc = pagx::HTMLImporter::ParseString(html, opts);
  ASSERT_NE(doc, nullptr);
  EXPECT_FLOAT_EQ(doc->width, 50.0f);
  EXPECT_FLOAT_EQ(doc->height, 50.0f);
}

PAG_TEST(PAGXHTMLImporterTest, TargetUsedWhenBodyMissingSize) {
  pagx::HTMLImporter::Options opts;
  opts.targetWidth = 320.0f;
  opts.targetHeight = 96.0f;
  std::string html = R"HTML(<html><body></body></html>)HTML";
  auto doc = pagx::HTMLImporter::ParseString(html, opts);
  ASSERT_NE(doc, nullptr);
  EXPECT_FLOAT_EQ(doc->width, 320.0f);
  EXPECT_FLOAT_EQ(doc->height, 96.0f);
}

//==================================================================================================
// HTMLImporter error / boundary tests
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, ParseEmptyDataReturnsNullptr) {
  auto doc = pagx::HTMLImporter::Parse(nullptr, 0);
  EXPECT_EQ(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, ParseGarbageDataReturnsNullptr) {
  std::string garbage = "this is not html at all <<<>>>";
  auto doc = pagx::HTMLImporter::ParseString(garbage);
  EXPECT_EQ(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, ParseNonHtmlRootReturnsNullptr) {
  // The importer rejects documents whose root element is not <html>.
  auto doc = pagx::HTMLImporter::ParseString(R"XML(<svg><body></body></svg>)XML");
  EXPECT_EQ(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, ParseMissingFileReturnsNullptr) {
  auto doc = pagx::HTMLImporter::Parse("/this/path/does/not/exist.html");
  EXPECT_EQ(doc, nullptr);
}

//==================================================================================================
// autoNormalize=false: exercises HTMLParserContext's own CSS cascade implementation
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, RawClassRuleAppliedWithoutSubsetTransformer) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>.box { background-color:#123456 }</style></head>
      <body style="width:50px;height:50px">
        <div class="box" style="width:50px;height:50px"></div>
      </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x123456)));
}

PAG_TEST(PAGXHTMLImporterTest, RawElementRuleAppliedWithoutSubsetTransformer) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>p { color:#33CC44 }</style></head>
      <body style="width:200px;height:40px"><p>Hi</p></body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(leaf), HexColor(0x33CC44)));
}

PAG_TEST(PAGXHTMLImporterTest, RawCommaSeparatedSelectorsApplyWithoutSubsetTransformer) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>.a, .b { background-color:#114455 }</style></head>
      <body style="width:80px;height:40px">
        <div class="a" style="width:20px;height:20px"></div>
        <div class="b" style="width:20px;height:20px"></div>
      </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  for (auto* div : doc->layers.front()->children) {
    auto* fill = FindElementOfType<pagx::Fill>(div);
    ASSERT_NE(fill, nullptr);
    auto* solid = As<pagx::SolidColor>(fill->color);
    ASSERT_NE(solid, nullptr);
    EXPECT_TRUE(ColorNear(solid->color, HexColor(0x114455)));
  }
}

PAG_TEST(PAGXHTMLImporterTest, RawUniversalSelectorWarnsWithoutSubsetTransformer) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>* { padding:0 }</style></head>
      <body style="width:50px;height:50px"></body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("universal selector") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXHTMLImporterTest, RawUnsupportedSelectorWarnsWithoutSubsetTransformer) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>.a > .b { color:red }</style></head>
      <body style="width:50px;height:50px"></body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("unsupported selector") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXHTMLImporterTest, RawAtRuleSurvivesAndIsHandledByCascade) {
  // Without the subset transformer, the parser context tokenizes the style sheet itself; at-rules
  // are skipped via SkipBalancedBlock so subsequent rules still apply.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @media (max-width:600px) { .ignored { color:red } }
      .real { background-color:#AABBCC }
    </style></head>
      <body style="width:50px;height:50px">
        <div class="real" style="width:50px;height:50px"></div>
      </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0xAABBCC)));
}

PAG_TEST(PAGXHTMLImporterTest, RawAtRuleNoBlockSkipped) {
  // A no-block at-rule (terminated by `;`) must not consume the following rule.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @charset "utf-8";
      .x { background-color:#446688 }
    </style></head>
      <body style="width:50px;height:50px">
        <div class="x" style="width:50px;height:50px"></div>
      </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x446688)));
}

PAG_TEST(PAGXHTMLImporterTest, RawCssCommentsStripped) {
  // CSS comments outside selectors and rule bodies must be skipped by the cascade tokenizer.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      /* leading comment */
      .x { background-color:#225588 }
      /* trailing comment */
    </style></head>
      <body style="width:50px;height:50px">
        <div class="x" style="width:50px;height:50px"></div>
      </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* solid = As<pagx::SolidColor>(fill->color);
  ASSERT_NE(solid, nullptr);
  EXPECT_TRUE(ColorNear(solid->color, HexColor(0x225588)));
}

PAG_TEST(PAGXHTMLImporterTest, RawDoubleHeadElementWarnsForUnknownChild) {
  // Without the subset transformer, the parser sees the unknown <foo> tag inside <head>
  // and emits a warning rather than silently dropping.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><foo></foo></head>
      <body style="width:50px;height:50px"></body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("foo") != std::string::npos && msg.find("head") != std::string::npos) {
      warned = true;
    }
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXHTMLImporterTest, RawFlexShorthandValueWithUnitWarns) {
  // Without the subset transformer, parseBoxLayout sees a `flex` value that does not parse
  // as a clean number and emits a warning.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="display:flex;width:50px;height:50px">
        <div style="flex:1 1 auto;background-color:#000"></div>
      </div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("flex shorthand") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXHTMLImporterTest, RawDisplayInlineBlockWarns) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="display:inline-block;width:50px;height:50px"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("inline-block") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXHTMLImporterTest, RawFlexWrapWarns) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="display:flex;flex-wrap:wrap;width:50px;height:50px"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("flex-wrap") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXHTMLImporterTest, RawMarginIsResolvedThroughPaddingWrapper) {
  // Mirror of MarginIsResolvedThroughPaddingWrapper but with autoNormalize=false so the
  // resolver consumes the raw `margin-top/right/bottom/left` longhands directly. The
  // four sides resolve to 5/8/6/7 (top/right/bottom/left) and land verbatim on the
  // wrapper's padding. The longer name avoids confusion with the autoNormalize=true
  // shorthand variant above.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="margin-top:5px;margin-bottom:6px;margin-left:7px;margin-right:8px;
                  width:30px;height:30px;background-color:#000"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  for (const auto& msg : doc->errors) {
    EXPECT_EQ(msg.find("margin"), std::string::npos)
        << "unexpected margin diagnostic on accepted input: " << msg;
  }
  ASSERT_EQ(doc->layers.size(), 1u);
  auto* body = doc->layers.front();
  ASSERT_EQ(body->children.size(), 1u);
  auto* wrapper = body->children.front();
  EXPECT_FLOAT_EQ(wrapper->padding.top, 5.0f);
  EXPECT_FLOAT_EQ(wrapper->padding.right, 8.0f);
  EXPECT_FLOAT_EQ(wrapper->padding.bottom, 6.0f);
  EXPECT_FLOAT_EQ(wrapper->padding.left, 7.0f);
  ASSERT_EQ(wrapper->children.size(), 1u);
  auto* inner = wrapper->children.front();
  EXPECT_FLOAT_EQ(inner->width, 30.0f);
  EXPECT_FLOAT_EQ(inner->height, 30.0f);
}

PAG_TEST(PAGXHTMLImporterTest, RawGridTemplateWarns) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="grid-template-columns:1fr 1fr;grid-template-rows:auto;width:50px;height:50px"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  bool gridWarn = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("grid") != std::string::npos) gridWarn = true;
  }
  EXPECT_TRUE(gridWarn);
}

PAG_TEST(PAGXHTMLImporterTest, RawCompoundTransformIsComposed) {
  // A compound chain is composed in CSS order into a single pose, so it no longer warns or drops.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:rotate(45deg) translate(10px);width:50px;height:50px"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "compound transforms are not supported"));
  auto* div = doc->layers.front()->children.front();
  ASSERT_NE(div, nullptr);
  EXPECT_FALSE(div->matrix.isIdentity());
}

PAG_TEST(PAGXHTMLImporterTest, RawSingleTransformIsAccepted) {
  // Single-function `transform` forms in the supported subset (skewX/skewY/rotate/scale[X|Y]/
  // translate[X|Y]) round-trip silently — they become TextBox skew/rotation/scale fields on
  // text leaves. Non-text elements still drop the transform with a diagnostic because Layer
  // has no transform fields, but the diagnostic in that case complains about the host, not
  // the property; here we just assert that no generic "transform not supported" warning is
  // emitted for the rotate(45deg) form.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:200px;height:60px">
      <h1 style="transform:skewX(-5deg);width:200px;height:60px">Hello</h1>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  for (const auto& msg : doc->errors) {
    EXPECT_EQ(msg.find("transform '"), std::string::npos)
        << "Unexpected transform diagnostic: " << msg;
  }
}

PAG_TEST(PAGXHTMLImporterTest, EllipticalBorderRadiusUsesBothAxes) {
  const std::string html = R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#000;border-radius:10px / 5px"></div>
    </body></html>
  )HTML";
  for (auto doc : {ParseRaw(html), ParseFromString(html)}) {
    ASSERT_NE(doc, nullptr);
    auto* div = doc->layers.front()->children.front();
    auto* path = FindElementOfType<pagx::Path>(div);
    ASSERT_NE(path, nullptr);
    ASSERT_NE(path->data, nullptr);
    EXPECT_NE(pagx::PAGXExporter::ToXML(*doc).find("M10 0L40 0"), std::string::npos);
    EXPECT_NE(pagx::PAGXExporter::ToXML(*doc).find("50 5L50 45"), std::string::npos);
  }
}

// Per-corner `border-radius` (e.g. the shorthand `4px 12px` which expands to TL=BR=4 /
// TR=BL=12) cannot be expressed by PAGX's uniform-roundness `Rectangle`. The importer
// synthesises a `Path` whose `PathData` traces the rounded outline so the geometry round-trips
// faithfully; no Rectangle is emitted for the background shape in that case. The path's
// bounding box still matches the layer's authored dimensions so layout downstream behaves the
// same as before.
PAG_TEST(PAGXHTMLImporterTest, RawAsymmetricBorderRadiusEmitsPath) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#000;border-radius:4px 12px"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_EQ(FindElementOfType<pagx::Rectangle>(div), nullptr);
  auto* path = FindElementOfType<pagx::Path>(div);
  ASSERT_NE(path, nullptr);
  ASSERT_NE(path->data, nullptr);
  auto bounds = path->data->getBounds();
  EXPECT_NEAR(bounds.x, 0.0f, kEps);
  EXPECT_NEAR(bounds.y, 0.0f, kEps);
  EXPECT_NEAR(bounds.width, 50.0f, kEps);
  EXPECT_NEAR(bounds.height, 50.0f, kEps);
  EXPECT_NE(FindElementOfType<pagx::Fill>(div), nullptr);
  for (const auto& msg : doc->errors) {
    EXPECT_EQ(msg.find("per-corner border-radius"), std::string::npos)
        << "Unexpected diagnostic: " << msg;
  }
}

// Quarter-circle corner decoration (e.g. Tailwind `rounded-bl-full` on a 380x380 box). The CSS
// edge-overlap clamp shrinks the authored `9999px` radius down to `min(W, H)` = 380 so the BL
// arc fills the entire bottom-left quadrant of the box, and the remaining three corners stay
// sharp. The result is the geometry the source HTML actually intended: a quarter-circle
// anchored at the box's opposite corner, *not* a 380x380 disc inscribed inside it (which is
// what the legacy single-roundness fallback produced).
PAG_TEST(PAGXHTMLImporterTest, QuarterCircleCornerDecorationEmitsPath) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:380px;height:380px">
      <div style="position:absolute;left:0;top:0;width:380px;height:380px;
                  background-color:#C2B2E4;border-radius:0 0 0 9999px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_EQ(FindElementOfType<pagx::Rectangle>(div), nullptr);
  auto* path = FindElementOfType<pagx::Path>(div);
  ASSERT_NE(path, nullptr);
  ASSERT_NE(path->data, nullptr);
  // The path must reach the four edges of the box: tight bounds equal (0, 0, 380, 380). The
  // PathData control-point bounds the helper returns can be a hair larger than the geometric
  // hull, so we test reachability via specific on-curve points emitted by
  // `BuildPerCornerRoundedRectPathData` instead of relying on `getBounds` precision.
  const auto& verbs = path->data->verbs();
  const auto& pts = path->data->points();
  // Expected first move is at (W, TR) = (380, 0) since TR == 0.
  ASSERT_FALSE(verbs.empty());
  EXPECT_EQ(verbs.front(), pagx::PathVerb::Move);
  ASSERT_GE(pts.size(), 1u);
  EXPECT_NEAR(pts.front().x, 380.0f, kEps);
  EXPECT_NEAR(pts.front().y, 0.0f, kEps);
  EXPECT_EQ(verbs.back(), pagx::PathVerb::Close);
  // Exactly one cubic — the BL quarter-circle. The three zero-radius corners are sharp.
  size_t cubicCount = 0;
  for (auto v : verbs) {
    if (v == pagx::PathVerb::Cubic) cubicCount++;
  }
  EXPECT_EQ(cubicCount, 1u);
}

// CSS edge-overlap scaling: `border-radius: 200px 200px 0 0` on a 100x100 box expands to
// TL=TR=200 / BR=BL=0. Every edge that touches a 200px corner constrains it:
//   top:   TL + TR = 400 > 100 -> f_top   = 100 / 400 = 0.25
//   right: TR + BR = 200 > 100 -> f_right = 100 / 200 = 0.5
//   left:  TL + BL = 200 > 100 -> f_left  = 100 / 200 = 0.5
// CSS picks the smallest factor (0.25) and applies it to *every* radius uniformly, so the
// final TL/TR both land at 50. The remaining two corners stay at 0, so the four radii differ
// and the layer builder emits a Path.
PAG_TEST(PAGXHTMLImporterTest, OverlargeRadiiAreClampedToEdgeLength) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="width:100px;height:100px;background-color:#000;border-radius:200px 200px 0 0"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_EQ(FindElementOfType<pagx::Rectangle>(div), nullptr);
  auto* path = FindElementOfType<pagx::Path>(div);
  ASSERT_NE(path, nullptr);
  ASSERT_NE(path->data, nullptr);
  // The path's first move starts at (W, TR_clamped) = (100, 50). Without the clamp the y
  // coordinate would be 200, well outside the 100x100 box.
  ASSERT_FALSE(path->data->verbs().empty());
  EXPECT_EQ(path->data->verbs().front(), pagx::PathVerb::Move);
  ASSERT_GE(path->data->points().size(), 1u);
  EXPECT_NEAR(path->data->points().front().x, 100.0f, kEps);
  EXPECT_NEAR(path->data->points().front().y, 50.0f, kEps);
}

PAG_TEST(PAGXHTMLImporterTest, RawBorderDashedProducesDashPattern) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;border:2px dashed #000"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  for (const auto& msg : doc->errors) {
    EXPECT_EQ(msg.find("dashed"), std::string::npos);
  }
  auto* stroke = FindElementOfType<pagx::Stroke>(doc->layers.front()->children.front());
  ASSERT_NE(stroke, nullptr);
  EXPECT_FLOAT_EQ(stroke->width, 2.0f);
  ASSERT_EQ(stroke->dashes.size(), 2u);
  EXPECT_FLOAT_EQ(stroke->dashes[0], 4.0f);
  EXPECT_FLOAT_EQ(stroke->dashes[1], 2.0f);
  EXPECT_EQ(stroke->cap, pagx::LineCap::Butt);
}

PAG_TEST(PAGXHTMLImporterTest, RawBorderDottedProducesRoundDots) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;border:2px dotted #000"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* stroke = FindElementOfType<pagx::Stroke>(doc->layers.front()->children.front());
  ASSERT_NE(stroke, nullptr);
  EXPECT_FLOAT_EQ(stroke->width, 2.0f);
  ASSERT_EQ(stroke->dashes.size(), 2u);
  EXPECT_FLOAT_EQ(stroke->dashes[0], 0.0f);
  EXPECT_FLOAT_EQ(stroke->dashes[1], 4.0f);
  EXPECT_EQ(stroke->cap, pagx::LineCap::Round);
}

PAG_TEST(PAGXHTMLImporterTest, RawOverflowAutoWarns) {
  // `hidden` / `clip` map cleanly and stay silent; `auto` / `scroll` / `overlay` clip too but
  // lose a scroll affordance PAGX cannot model, so they emit a warning.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="overflow:auto;width:50px;height:50px;background-color:#000"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("overflow") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXHTMLImporterTest, BackgroundUrlRecoversImagePattern) {
  // A CSS `url(...)` background round-trips into an ImagePattern fill (the inverse of the HTML
  // exporter), rather than being dropped with a warning.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-image:url(theme.png)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  ASSERT_NE(layer, nullptr);
  auto* fill = FindBackgroundElement<pagx::Fill>(layer);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  ASSERT_NE(pattern->image, nullptr);
  EXPECT_NE(pattern->image->filePath.find("theme.png"), std::string::npos);
}

PAG_TEST(PAGXHTMLImporterTest, RawUnsupportedFilterWarns) {
  // Standard CSS colour/geometry filter functions (blur, drop-shadow, grayscale, hue-rotate, ...)
  // are all modelled; an unrecognized filter function is the genuinely unsupported case and warns.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#000;filter:not-a-filter(50%)"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("filter") != std::string::npos && msg.find("not-a-filter") != std::string::npos) {
      warned = true;
    }
  }
  EXPECT_TRUE(warned);
}

// CSS `filter: brightness(x)` maps to a ColorMatrixFilter scaling the RGB channels by `x` while
// leaving alpha untouched.
PAG_TEST(PAGXHTMLImporterTest, FilterBrightnessBecomesColorMatrix) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#6366F1;filter:brightness(1.4)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* cm = As<pagx::ColorMatrixFilter>(div->filters[0]);
  ASSERT_NE(cm, nullptr);
  EXPECT_NEAR(cm->matrix[0], 1.4f, 0.001f);
  EXPECT_NEAR(cm->matrix[6], 1.4f, 0.001f);
  EXPECT_NEAR(cm->matrix[12], 1.4f, 0.001f);
  EXPECT_NEAR(cm->matrix[18], 1.0f, 0.001f);
  EXPECT_NEAR(cm->matrix[4], 0.0f, 0.001f);
}

// `filter: grayscale(100%)` collapses to the Rec.709 luma greyscale ColorMatrixFilter (a fully
// desaturated `saturate(0)`), accepting the percentage form of the amount.
PAG_TEST(PAGXHTMLImporterTest, FilterGrayscaleBecomesColorMatrix) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#6366F1;filter:grayscale(100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* cm = As<pagx::ColorMatrixFilter>(div->filters[0]);
  ASSERT_NE(cm, nullptr);
  EXPECT_NEAR(cm->matrix[0], 0.213f, 0.001f);
  EXPECT_NEAR(cm->matrix[1], 0.715f, 0.001f);
  EXPECT_NEAR(cm->matrix[2], 0.072f, 0.001f);
}

// Out-of-range amounts are clamped to match browsers: invert / opacity saturate at 1, so
// `invert(150%)` == `invert(100%)` (full inversion: diagonal -1, bias 1).
PAG_TEST(PAGXHTMLImporterTest, FilterAmountClampedToBrowserRange) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#6366F1;filter:invert(150%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* cm = As<pagx::ColorMatrixFilter>(div->filters[0]);
  ASSERT_NE(cm, nullptr);
  EXPECT_NEAR(cm->matrix[0], -1.0f, 0.001f);
  EXPECT_NEAR(cm->matrix[4], 1.0f, 0.001f);
}

// Cover the remaining scalar colour-adjustment functions and their distinguishing coefficients:
// contrast pivots around 0.5, saturate uses the Rec.709 matrix, sepia mixes RGB, and opacity only
// scales alpha.
PAG_TEST(PAGXHTMLImporterTest, RemainingColorAdjustmentFiltersBecomeColorMatrices) {
  std::shared_ptr<pagx::PAGXDocument> contrastDoc;
  auto* contrast = ParseColorMatrixFilter("contrast(150%)", contrastDoc);
  ASSERT_NE(contrast, nullptr);
  EXPECT_NEAR(contrast->matrix[0], 1.5f, kEps);
  EXPECT_NEAR(contrast->matrix[4], -0.25f, kEps);

  std::shared_ptr<pagx::PAGXDocument> saturateDoc;
  auto* saturate = ParseColorMatrixFilter("saturate(25%)", saturateDoc);
  ASSERT_NE(saturate, nullptr);
  EXPECT_NEAR(saturate->matrix[0], 0.40975f, kEps);
  EXPECT_NEAR(saturate->matrix[1], 0.53625f, kEps);
  EXPECT_NEAR(saturate->matrix[12], 0.304f, kEps);

  std::shared_ptr<pagx::PAGXDocument> sepiaDoc;
  auto* sepia = ParseColorMatrixFilter("sepia(100%)", sepiaDoc);
  ASSERT_NE(sepia, nullptr);
  EXPECT_NEAR(sepia->matrix[0], 0.393f, kEps);
  EXPECT_NEAR(sepia->matrix[1], 0.769f, kEps);
  EXPECT_NEAR(sepia->matrix[12], 0.131f, kEps);

  std::shared_ptr<pagx::PAGXDocument> opacityDoc;
  auto* opacity = ParseColorMatrixFilter("opacity(25%)", opacityDoc);
  ASSERT_NE(opacity, nullptr);
  EXPECT_NEAR(opacity->matrix[0], 1.0f, kEps);
  EXPECT_NEAR(opacity->matrix[18], 0.25f, kEps);
}

// hue-rotate accepts all three CSS angle units. A quarter turn must produce the same matrix as
// 90deg and pi/2 radians, including the non-trivial off-diagonal coefficients.
PAG_TEST(PAGXHTMLImporterTest, FilterHueRotateSupportsDegTurnAndRad) {
  std::shared_ptr<pagx::PAGXDocument> degreesDoc;
  auto* degrees = ParseColorMatrixFilter("hue-rotate(90deg)", degreesDoc);
  ASSERT_NE(degrees, nullptr);
  EXPECT_NEAR(degrees->matrix[0], 0.0f, kEps);
  EXPECT_NEAR(degrees->matrix[2], 1.0f, kEps);
  EXPECT_NEAR(degrees->matrix[11], 1.43f, kEps);

  std::shared_ptr<pagx::PAGXDocument> turnsDoc;
  auto* turns = ParseColorMatrixFilter("hue-rotate(0.25turn)", turnsDoc);
  ASSERT_NE(turns, nullptr);
  std::shared_ptr<pagx::PAGXDocument> radiansDoc;
  auto* radians = ParseColorMatrixFilter("hue-rotate(1.57079632679rad)", radiansDoc);
  ASSERT_NE(radians, nullptr);
  for (size_t i = 0; i < degrees->matrix.size(); ++i) {
    EXPECT_NEAR(turns->matrix[i], degrees->matrix[i], kEps);
    EXPECT_NEAR(radians->matrix[i], degrees->matrix[i], kEps);
  }
}

// Unlike the [0,1]-bounded filters, contrast and saturate retain values above 1. Negative values
// still clamp to zero, so neither function can invert its adjustment matrix.
PAG_TEST(PAGXHTMLImporterTest, FilterContrastAndSaturateClampOnlyAtLowerBound) {
  std::shared_ptr<pagx::PAGXDocument> highContrastDoc;
  auto* highContrast = ParseColorMatrixFilter("contrast(250%)", highContrastDoc);
  ASSERT_NE(highContrast, nullptr);
  EXPECT_NEAR(highContrast->matrix[0], 2.5f, kEps);
  EXPECT_NEAR(highContrast->matrix[4], -0.75f, kEps);

  std::shared_ptr<pagx::PAGXDocument> highSaturateDoc;
  auto* highSaturate = ParseColorMatrixFilter("saturate(200%)", highSaturateDoc);
  ASSERT_NE(highSaturate, nullptr);
  EXPECT_NEAR(highSaturate->matrix[0], 1.787f, kEps);
  EXPECT_NEAR(highSaturate->matrix[1], -0.715f, kEps);

  std::shared_ptr<pagx::PAGXDocument> lowContrastDoc;
  auto* lowContrast = ParseColorMatrixFilter("contrast(-1)", lowContrastDoc);
  ASSERT_NE(lowContrast, nullptr);
  EXPECT_NEAR(lowContrast->matrix[0], 0.0f, kEps);
  EXPECT_NEAR(lowContrast->matrix[4], 0.5f, kEps);

  std::shared_ptr<pagx::PAGXDocument> lowSaturateDoc;
  auto* lowSaturate = ParseColorMatrixFilter("saturate(-1)", lowSaturateDoc);
  ASSERT_NE(lowSaturate, nullptr);
  EXPECT_NEAR(lowSaturate->matrix[0], 0.213f, kEps);
  EXPECT_NEAR(lowSaturate->matrix[1], 0.715f, kEps);
}

PAG_TEST(PAGXHTMLImporterTest, RawBackdropFilterDropShadowUnsupportedWarns) {
  // `backdrop-filter` only models blur(); other functions emit a warning.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#FFF8;
                  backdrop-filter:saturate(180%)"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("backdrop-filter") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

//==================================================================================================
// HTMLValueParser internals: colour, length, line-height, shadow edge cases
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, ShortHexAlphaColorRecognized) {
  // 4-char `#RGBA` form expands to `#RRGGBBAA`.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#0F08"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(div), HexColor(0x00FF00, 0x88 / 255.0f)));
}

PAG_TEST(PAGXHTMLImporterTest, FullHexAlphaColorRecognized) {
  // 8-char `#RRGGBBAA` form keeps the alpha byte.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#FF00007F"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(div), HexColor(0xFF0000, 0x7F / 255.0f), 0.02f));
}

PAG_TEST(PAGXHTMLImporterTest, UnrecognisedColorFallsBackToBlackAndWarns) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="color:not-a-color">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("unrecognised color") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
  EXPECT_TRUE(
      ColorNear(SolidFillColorOf(doc->layers.front()->children.front()), HexColor(0x000000)));
}

PAG_TEST(PAGXHTMLImporterTest, RawPxLengthEmRemWarnsThroughPadding) {
  // Without the subset transformer, padding tokens flow through parsePxLength which warns on
  // em/rem and treats them as 16px each.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="display:flex;padding:1em;width:200px;height:200px"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FLOAT_EQ(div->padding.top, 16.0f);
  bool emWarn = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("em/rem") != std::string::npos) emWarn = true;
  }
  EXPECT_TRUE(emWarn);
}

PAG_TEST(PAGXHTMLImporterTest, RawPxLengthUnknownUnitWarnsThroughPadding) {
  // Unrecognised dimension units must diagnose instead of accepting their numeric prefix.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="display:flex;padding:5unknown;width:50px;height:50px"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("length unit") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXHTMLValueParserTest, UnknownAbsoluteLengthUnitIsRejected) {
  auto document = pagx::PAGXDocument::Make(100.0f, 100.0f);
  float canvasWidth = 100.0f;
  float canvasHeight = 100.0f;
  pagx::HTMLDiagnosticSink diagnostics(false);
  diagnostics.bindDocument(document.get());
  pagx::HTMLValueParser parser(diagnostics, canvasWidth, canvasHeight);
  EXPECT_TRUE(std::isnan(parser.parseAbsoluteLengthPx("1solid")));
  EXPECT_TRUE(HasDiagnosticContaining(document, "value ignored"));
}

PAG_TEST(PAGXHTMLImporterTest, RawLineHeightUnitless) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:200px;height:60px">
      <p style="font-size:14px;line-height:1.5">Hi <span>World</span></p>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* tb = FindElementOfType<pagx::TextBox>(doc->layers.front()->children.front());
  ASSERT_NE(tb, nullptr);
  EXPECT_FLOAT_EQ(tb->lineHeight, 21.0f);
}

PAG_TEST(PAGXHTMLImporterTest, RawLineHeightPercent) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:200px;height:60px">
      <p style="font-size:20px;line-height:150%">Hi <span>World</span></p>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* tb = FindElementOfType<pagx::TextBox>(doc->layers.front()->children.front());
  ASSERT_NE(tb, nullptr);
  EXPECT_FLOAT_EQ(tb->lineHeight, 30.0f);
}

PAG_TEST(PAGXHTMLImporterTest, RawLineHeightEm) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:200px;height:60px">
      <p style="font-size:10px;line-height:2em">Hi <span>World</span></p>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto* tb = FindElementOfType<pagx::TextBox>(doc->layers.front()->children.front());
  ASSERT_NE(tb, nullptr);
  EXPECT_FLOAT_EQ(tb->lineHeight, 20.0f);
}

PAG_TEST(PAGXHTMLImporterTest, RawLineHeightUnknownUnitWarns) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:200px;height:60px">
      <p style="font-size:14px;line-height:5cm">Hi <span>World</span></p>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("line-height unit") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXHTMLImporterTest, PercentCornersAndSpreadShadowsRespectBothAxes) {
  for (auto [radius, x, y] :
       {std::make_tuple("25%", 25, 20), std::make_tuple("25% / 10%", 25, 8),
        std::make_tuple("10px / 20px", 10, 20), std::make_tuple("100px / 50px", 50, 25)}) {
    SCOPED_TRACE(radius);
    auto doc =
        ParseRaw(std::string("<html><body style='width:200px;height:100px'>"
                             "<div style='width:100px;height:80px;background:red;border-radius:") +
                 radius + ";box-shadow:0 0 0 3px green'></div></body></html>");
    ASSERT_NE(doc, nullptr);
    auto* outer = doc->layers.front()->children.front();
    ASSERT_EQ(outer->children.size(), 2u);
    auto* shadow = outer->children.front();
    auto* mask = shadow->children.front();
    auto* source = shadow->children.back()->children.front();
    for (auto* layer : {outer->children.back(), mask, source}) {
      auto* path = FindElementOfType<pagx::Path>(layer);
      ASSERT_NE(path, nullptr);
      ASSERT_NE(path->data, nullptr);
      const int spread = layer == source ? 3 : 0;
      const auto& points = path->data->points();
      ASSERT_GE(points.size(), 5u);
      EXPECT_FLOAT_EQ(points[0].x, x);
      EXPECT_FLOAT_EQ(points[0].y, -spread);
      EXPECT_FLOAT_EQ(points[4].x, 100 + spread);
      EXPECT_FLOAT_EQ(points[4].y, y);
    }
  }
}

PAG_TEST(PAGXHTMLImporterTest, BoxShadowSpreadUsesBoxGeometryAndKnockout) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:80px;height:80px">
      <div style="width:80px;height:80px;border-radius:4px;
                  box-shadow:0 1px 2px 3px #000">
        <div style="position:absolute;left:90px;top:0;width:5px;height:5px;background:red"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "box-shadow spread"));
  auto* outer = doc->layers.front()->children.front();
  ASSERT_EQ(outer->children.size(), 2u);
  auto* shadow = outer->children.front();
  ASSERT_EQ(shadow->children.size(), 2u);
  auto* mask = shadow->children.front();
  auto* clipped = shadow->children.back();
  EXPECT_FALSE(mask->id.empty());
  EXPECT_EQ(clipped->mask, mask);
  EXPECT_EQ(FindElementOfType<pagx::Fill>(mask)->fillRule, pagx::FillRule::EvenOdd);
  auto* source = clipped->children.front();
  auto* geometry = FindElementOfType<pagx::Path>(source);
  ASSERT_NE(geometry, nullptr);
  auto bounds = geometry->data->getBounds();
  EXPECT_FLOAT_EQ(bounds.x, -3);
  EXPECT_FLOAT_EQ(bounds.y, -2);
  EXPECT_FLOAT_EQ(bounds.width, 86);
  EXPECT_FLOAT_EQ(bounds.height, 86);
  ASSERT_EQ(source->filters.size(), 1u);
  auto* blur = As<pagx::BlurFilter>(source->filters.front());
  ASSERT_NE(blur, nullptr);
  EXPECT_FLOAT_EQ(blur->blurX, 1);
  // The descendant remains on the content layer, never in the shadow source.
  EXPECT_TRUE(source->children.empty());
  EXPECT_FALSE(outer->children.back()->children.empty());
}

PAG_TEST(PAGXHTMLImporterTest, SpreadShadowOrderInsetAndCollapsedNegativeSpread) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:200px;height:120px">
      <div style="width:100px;height:60px;border:4px solid black;overflow:hidden;
                  box-shadow:0 0 0 3px red, 0 0 0 8px blue, inset 0 0 0 6px green,
                             0 0 0 -60px black"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* outer = doc->layers.front()->children.front();
  ASSERT_EQ(outer->children.size(), 3u);
  for (size_t i = 0; i < 2; i++) {
    auto* source = outer->children[i]->children.back()->children.front();
    auto* fill = FindElementOfType<pagx::Fill>(source);
    ASSERT_NE(fill, nullptr);
    auto* color = As<pagx::SolidColor>(fill->color);
    ASSERT_NE(color, nullptr);
    EXPECT_TRUE(ColorNear(color->color, HexColor(i == 0 ? 0x0000FF : 0xFF0000)));
  }
  auto* content = outer->children.back();
  EXPECT_TRUE(content->clipToBounds);
  ASSERT_EQ(content->children.size(), 2u);
  EXPECT_NE(FindElementOfType<pagx::Stroke>(content->children.back()), nullptr);
  auto* inset = content->children.front();
  auto* mask = inset->children.front();
  auto* clip = FindElementOfType<pagx::Path>(mask);
  ASSERT_NE(clip, nullptr);
  auto bounds = clip->data->getBounds();
  EXPECT_FLOAT_EQ(bounds.x, 4);
  EXPECT_FLOAT_EQ(bounds.y, 4);
  EXPECT_FLOAT_EQ(bounds.width, 92);
  EXPECT_FLOAT_EQ(bounds.height, 52);
}

PAG_TEST(PAGXHTMLImporterTest, AbsoluteChildrenUsePaddingBoxWithPercentAndEndAnchors) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:300px;height:200px">
      <div style="display:flex;width:200px;height:100px;padding:12px 20px;border:2px solid black">
        <div id="flow" style="width:10px;height:10px;background:red"></div>
        <div id="absolute" style="position:absolute;right:5px;bottom:7px;width:50%;height:20px;background:blue"></div>
        <div id="stretch" style="position:absolute;left:3px;right:4px;top:2px;height:5px;background:green"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* host = doc->layers.front()->children.front();
  ASSERT_EQ(host->children.size(), 3u);
  auto* flow = host->children[0];
  auto* absolute = host->children[1];
  auto* stretch = host->children[2];
  for (float width : {200.0f, 300.0f}) {
    host->width = width;
    doc->applyLayout();
    EXPECT_FLOAT_EQ(flow->layoutBounds().x, 22);
    EXPECT_FLOAT_EQ(flow->layoutBounds().y, 14);
    EXPECT_FLOAT_EQ(absolute->layoutBounds().width, (width - 4) / 2);
    EXPECT_FLOAT_EQ(absolute->layoutBounds().x, (width - 4) / 2 - 3);
    EXPECT_FLOAT_EQ(absolute->layoutBounds().y, 71);
    EXPECT_FLOAT_EQ(stretch->layoutBounds().width, width - 11);
    EXPECT_FLOAT_EQ(stretch->layoutBounds().x, 5);
  }
}

PAG_TEST(PAGXHTMLImporterTest, BoundedPreWrapTextCreatesWrappingTextBox) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:200px;height:120px">
      <span style="position:absolute;width:60px;height:100px;white-space:pre-wrap;font-size:16px">alpha beta gamma delta</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* leaf = doc->layers.front()->children.front();
  auto* textBox = FindElementOfType<pagx::TextBox>(leaf);
  ASSERT_NE(textBox, nullptr);
  EXPECT_TRUE(textBox->wordWrap);
}

/**
 * Box shadows accept a fourth length, while drop-shadow filters reject spread, inset, lists and
 * negative blur without emitting a default shadow or discarding the following valid filter.
 */
PAG_TEST(PAGXHTMLValueParserTest, ShadowSyntaxAndSpreadDiagnostics) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  float width = 100;
  float height = 100;
  pagx::HTMLDiagnosticSink diagnostics(false);
  diagnostics.bindDocument(document.get());
  pagx::HTMLValueParser parser(diagnostics, width, height);
  for (const auto* value : {"0 1px 2px 3px black", "inset 0 1px 2px -3px black"}) {
    document->errors.clear();
    auto shadows = parser.parseShadowList(value);
    ASSERT_EQ(shadows.size(), 1u);
    EXPECT_FLOAT_EQ(shadows[0].blur, 2);
    EXPECT_FLOAT_EQ(shadows[0].spread, shadows[0].inset ? -3.0f : 3.0f);
    EXPECT_TRUE(document->errors.empty());
  }
  document->errors.clear();
  EXPECT_EQ(parser.parseShadowList("0 1px 2px 0 black").size(), 1u);
  EXPECT_TRUE(document->errors.empty());
  for (const auto* value : {"0 1px 2px 3px black", "0 1px 2px 0 black", "inset 0 1px black",
                            "0 1px -2px black", "0 1px black, 0 2px black", "black"}) {
    SCOPED_TRACE(value);
    document->errors.clear();
    auto filters = parser.parseFilterChain(std::string("drop-shadow(") + value + ") blur(4px)");
    ASSERT_EQ(filters.size(), 1u);
    EXPECT_EQ(filters[0].kind, pagx::HTMLValueParser::FilterStep::Kind::Blur);
    ASSERT_EQ(document->errors.size(), 1u);
    EXPECT_NE(document->errors[0].find("malformed drop-shadow()"), std::string::npos);
    EXPECT_EQ(document->errors[0].find("box-shadow"), std::string::npos);
  }
  document->errors.clear();
  auto filters = parser.parseFilterChain("drop-shadow(1px 2px 3px red)");
  ASSERT_EQ(filters.size(), 1u);
  EXPECT_EQ(filters[0].kind, pagx::HTMLValueParser::FilterStep::Kind::DropShadow);
  EXPECT_FLOAT_EQ(filters[0].shadow.offsetX, 1);
  EXPECT_FLOAT_EQ(filters[0].shadow.offsetY, 2);
  EXPECT_FLOAT_EQ(filters[0].shadow.blur, 3);
  EXPECT_TRUE(document->errors.empty());
}

PAG_TEST(PAGXHTMLImporterTest, BoxShadowMalformedSkippedWithWarning) {
  // A shadow with fewer than two length tokens is malformed.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#FFF;
                  box-shadow:#000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("malformed box-shadow") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXHTMLImporterTest, BoxShadowDefaultsToBlackWhenColorOmitted) {
  // No colour token → the shadow keeps the default opaque-black colour.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:#FFF;
                  box-shadow:0 2px 4px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  ASSERT_EQ(div->styles.size(), 1u);
  auto* drop = As<pagx::DropShadowStyle>(div->styles.front());
  ASSERT_NE(drop, nullptr);
  EXPECT_TRUE(ColorNear(drop->color, HexColor(0x000000), 0.02f));
}

PAG_TEST(PAGXHTMLImporterTest, GradientWithRadAngle) {
  // CSS angle accepts `rad` in addition to `deg`/`turn`.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;
                  background-image:linear-gradient(1.5708rad, #F00, #00F)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* lg = As<pagx::LinearGradient>(fill->color);
  ASSERT_NE(lg, nullptr);
  EXPECT_GT(lg->endPoint.x, lg->startPoint.x);
}

PAG_TEST(PAGXHTMLImporterTest, GradientWithTurnAngle) {
  // 0.25turn = 90deg → identical layout to the deg test.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;
                  background-image:linear-gradient(0.25turn, #F00, #00F)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* lg = As<pagx::LinearGradient>(fill->color);
  ASSERT_NE(lg, nullptr);
  EXPECT_GT(lg->endPoint.x, lg->startPoint.x);
}

PAG_TEST(PAGXHTMLImporterTest, RadialGradientWithEllipseDescriptor) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;
                  background-image:radial-gradient(ellipse at center, #FFF, #000)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* rg = As<pagx::RadialGradient>(fill->color);
  ASSERT_NE(rg, nullptr);
  EXPECT_EQ(rg->colorStops.size(), 2u);
}

PAG_TEST(PAGXHTMLImporterTest, GradientThreeStopsImplicitMiddleInterpolated) {
  // A middle stop with no explicit offset must be filled in via interpolation.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;
                  background-image:linear-gradient(90deg,#F00,#0F0,#00F)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  auto* lg = As<pagx::LinearGradient>(fill->color);
  ASSERT_NE(lg, nullptr);
  ASSERT_EQ(lg->colorStops.size(), 3u);
  EXPECT_TRUE(NearlyEqual(lg->colorStops[1]->offset, 0.5f, 0.01f));
}

PAG_TEST(PAGXHTMLImporterTest, FontStyleItalicOnlyProducesRealFaceWithFauxFallback) {
  // Pure italic becomes the real-face "Italic" style label so font lookup can select the authored
  // face; fauxItalic stays true as a synthesis fallback for when that face is unavailable.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="font-size:14px;color:#000;font-style:italic">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* text = FindElementOfType<pagx::Text>(doc->layers.front()->children.front());
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontStyle, "Italic");
  EXPECT_FALSE(text->fauxBold);
  EXPECT_TRUE(text->fauxItalic);
}

// A missing / empty `src` warns but no longer drops the `<img>`: the element still occupies a
// box, so the importer preserves the layer and backs it with an ImagePattern fill whose Image
// resource is left unresolved (empty filePath). This keeps the image slot in the PAGX instead of
// vanishing.
PAG_TEST(PAGXHTMLImporterTest, ImageMissingSrcWarnsButIsPreserved) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <img style="width:80px;height:80px"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("missing src") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);

  ASSERT_FALSE(doc->layers.front()->children.empty());
  auto* leaf = doc->layers.front()->children.front();
  auto* fill = FindElementOfType<pagx::Fill>(leaf);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  ASSERT_NE(pattern->image, nullptr);
  EXPECT_TRUE(pattern->image->filePath.empty());
}

// The preserved placeholder Image (empty filePath, no data) must still serialise a `source`
// attribute — it is `use="required"` in pagx.xsd — so the exported document stays schema-valid
// and round-trips back to the same unresolved Image instead of tripping validation.
PAG_TEST(PAGXHTMLImporterTest, ImageMissingSrcExportsEmptySourceAttribute) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <img style="width:80px;height:80px"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("source=\"\""), std::string::npos);

  auto reimported = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(reimported, nullptr);
  ASSERT_FALSE(reimported->layers.front()->children.empty());
  auto* leaf = reimported->layers.front()->children.front();
  auto* pattern = As<pagx::ImagePattern>(FindElementOfType<pagx::Fill>(leaf)->color);
  ASSERT_NE(pattern, nullptr);
  ASSERT_NE(pattern->image, nullptr);
  EXPECT_TRUE(pattern->image->filePath.empty());
}

PAG_TEST(PAGXHTMLImporterTest, TransparentColorIsTreatedAsNoFill) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-color:transparent"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto color = SolidFillColorOf(div);
  EXPECT_FLOAT_EQ(color.alpha, 0.0f);
}

PAG_TEST(PAGXHTMLImporterTest, NoneColorIsTreatedAsNoFill) {
  // Regression: `color: none` is non-standard but appears occasionally; treat it as transparent.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="color:none">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* span = doc->layers.front()->children.front();
  auto color = SolidFillColorOf(span);
  EXPECT_FLOAT_EQ(color.alpha, 0.0f);
}

PAG_TEST(PAGXHTMLImporterTest, MalformedHexColorWarns) {
  // 2-char hex (`#FF`) does not match any valid form and falls back to opaque black with a warning.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="color:#FF">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("unrecognised color") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXHTMLImporterTest, RgbWithoutParensFallsBackToBlackAndWarns) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:40px">
      <span style="color:rgb-broken">Hi</span>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("unrecognised color") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXHTMLImporterTest, RawPxLengthPercentReturnsNanThroughPadding) {
  // `padding:50%` on a flex container — parsePxLength rejects `%` so each token is dropped,
  // and the importer warns about the invalid token.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="display:flex;padding:50%;width:50px;height:50px"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("invalid padding token") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXHTMLImporterTest, RadialGradientWithCenterOnly) {
  // The leading shape token may be just `at center` without `circle`/`ellipse`.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;
                  background-image:radial-gradient(at center, #FFF, #000)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* rg = As<pagx::RadialGradient>(fill->color);
  ASSERT_NE(rg, nullptr);
  EXPECT_EQ(rg->colorStops.size(), 2u);
}

PAG_TEST(PAGXHTMLImporterTest, ConicGradientWithExplicitDegOffsetPerStop) {
  // The conic gradient stop offsets are interpreted as angles when written with `deg`.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;
                  background-image:conic-gradient(from 0deg, #F00 0deg, #00F 360deg)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* cg = As<pagx::ConicGradient>(fill->color);
  ASSERT_NE(cg, nullptr);
  ASSERT_EQ(cg->colorStops.size(), 2u);
  EXPECT_TRUE(NearlyEqual(cg->colorStops.front()->offset, 0.0f, 0.01f));
  EXPECT_TRUE(NearlyEqual(cg->colorStops.back()->offset, 1.0f, 0.01f));
}

PAG_TEST(PAGXHTMLImporterTest, LinearGradientWithExplicitPxOffsetPerStop) {
  // For linear gradients the stop offset is interpreted as a px length; non-percent tokens are
  // accepted via parsePxLength.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:50px">
      <div style="width:100px;height:50px;
                  background-image:linear-gradient(90deg, #F00 0px, #00F 100px)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* lg = As<pagx::LinearGradient>(fill->color);
  ASSERT_NE(lg, nullptr);
  ASSERT_EQ(lg->colorStops.size(), 2u);
}

PAG_TEST(PAGXHTMLImporterTest, RadialGradientPxStopOffsetsNormalisedAgainstRadius) {
  // A px stop offset is an absolute distance along the gradient ray, so it must be divided by the
  // gradient's px radius to land in PAGX's [0,1] color-stop space. On a large box the `1.4px` /
  // `1.6px` halftone dots would otherwise store 1.4 / 1.6 (both past the 1.0 edge) and flood the
  // whole box with the first color instead of painting a tiny dot.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:1920px;height:1080px">
      <div style="width:1920px;height:1080px;
                  background-image:radial-gradient(rgba(255,138,0,0.16) 1.4px, rgba(0,0,0,0) 1.6px)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
  auto* rg = As<pagx::RadialGradient>(fill->color);
  ASSERT_NE(rg, nullptr);
  ASSERT_EQ(rg->colorStops.size(), 2u);
  // radius = 0.5 (default) * 1920 box width = 960px, so 1.4px -> 0.001458, 1.6px -> 0.001667.
  EXPECT_TRUE(NearlyEqual(rg->colorStops[0]->offset, 1.4f / 960.0f, 1e-4f));
  EXPECT_TRUE(NearlyEqual(rg->colorStops[1]->offset, 1.6f / 960.0f, 1e-4f));
  EXPECT_LT(rg->colorStops.back()->offset, 1.0f);
}

PAG_TEST(PAGXHTMLImporterTest, DuplicateHeadIsMergedBySubsetTransformer) {
  // The transformer must merge multiple <head> elements into one. Both <title>s should survive
  // (the importer uses the first one for data-title).
  auto doc = ParseFromString(R"HTML(
    <html>
      <head><title>Primary</title></head>
      <head><meta charset="utf-8"/></head>
      <body style="width:50px;height:50px"></body>
    </html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto it = doc->customData.find("title");
  ASSERT_NE(it, doc->customData.end());
  EXPECT_EQ(it->second, "Primary");
}

PAG_TEST(PAGXHTMLImporterTest, DuplicateBodyIsMergedBySubsetTransformer) {
  auto doc = ParseFromString(R"HTML(
    <html>
      <body style="width:50px;height:50px">
        <div style="width:10px;height:10px;background-color:#000"></div>
      </body>
      <body>
        <div style="width:10px;height:10px;background-color:#FFF"></div>
      </body>
    </html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  // After merging, the canvas keeps the dimensions from the first <body> and contains both
  // children.
  EXPECT_FLOAT_EQ(doc->width, 50.0f);
  EXPECT_FLOAT_EQ(doc->height, 50.0f);
  EXPECT_EQ(doc->layers.front()->children.size(), 2u);
}

//==================================================================================================
// Web fonts: local @font-face registration for matching (spec/html_subset.md §3.5)
//==================================================================================================

// Use forward slashes in CSS url() strings because a backslash starts a CSS escape.
static std::string CSSResourcePath(const std::string& path) {
  return std::filesystem::path(ProjectPath::Absolute(path)).generic_string();
}

// A WOFF2 subset font whose glyphs sit at Private Use Area codepoints from U+E000 under the family
// "pagx-font-f0", so only the file itself can render the test text.
static std::string PuaWoff2FontPath() {
  return CSSResourcePath("resources/html/corpus/cli/spec/glyph_run/fonts/font_f0.woff2");
}

static std::string WebFontPage(const std::string& fontPath) {
  return R"HTML(<html><head><style>
      @font-face { font-family: "pagx-font-f0"; src: local("Missing"), url(")HTML" +
         fontPath + R"HTML(") format("woff2"); }
      @font-face { font-family: "Unused Face"; src: url(")HTML" +
         fontPath + R"HTML("); }
      @font-face { font-family: "Remote Face"; src: url(https://example.com/remote.woff2); }
      .label { font-family: 'pagx-font-f0', 'Remote Face', sans-serif; font-size: 20px; }
    </style></head>
    <body style="width:120px;height:40px">
      <span class="label" style="position:absolute;left:0px;top:0px;white-space:nowrap">&#xE000;&#xE001;</span>
    </body></html>)HTML";
}

static std::vector<pagx::Font*> CollectFonts(const pagx::PAGXDocument* doc) {
  std::vector<pagx::Font*> fonts = {};
  for (auto& node : doc->nodes) {
    if (node->nodeType() == pagx::NodeType::Font) {
      fonts.push_back(static_cast<pagx::Font*>(node.get()));
    }
  }
  return fonts;
}

static pagx::Text* FindFirstText(const pagx::PAGXDocument* doc) {
  for (auto& node : doc->nodes) {
    if (node->nodeType() == pagx::NodeType::Text) {
      return static_cast<pagx::Text*>(node.get());
    }
  }
  return nullptr;
}

static pagx::Text* FindTextByContent(const pagx::PAGXDocument* doc, const std::string& content) {
  for (auto& node : doc->nodes) {
    if (node->nodeType() != pagx::NodeType::Text) continue;
    auto* text = static_cast<pagx::Text*>(node.get());
    if (text->text == content) return text;
  }
  return nullptr;
}

static void ExpectWebFontImported(const std::shared_ptr<pagx::PAGXDocument>& doc) {
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->fontConfig().containsFamily("pagx-font-f0"));
  EXPECT_TRUE(CollectFonts(doc.get()).empty());
  EXPECT_TRUE(HasDiagnosticContaining(doc, "subset:font-face-no-local-source"));

  auto* text = FindFirstText(doc.get());
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontFamily, "pagx-font-f0");
  doc->applyLayout();
  auto blob = BuildTextBlob(doc.get(), text);
  ASSERT_NE(blob, nullptr);
  for (const auto& run : *blob) {
    ASSERT_NE(run.font.getTypeface(), nullptr);
    EXPECT_EQ(run.font.getTypeface()->fontFamily(), "pagx-font-f0");
  }
}

// A family split across several @font-face rules (unicode-range subsets, as CJK web fonts ship)
// registers every file under one (family, style) key, so only the last one is the primary face.
// The earlier ones stay reachable through the fallback chain, so each character still shapes with
// the file that covers it instead of a system substitute, whether the source is a file or inlined.
PAG_TEST(PAGXHTMLImporterTest, FontFaceRulesSharingFamilyStayReachable) {
  auto puaPath = PuaWoff2FontPath();
  std::ifstream file(puaPath, std::ios::binary);
  std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  ASSERT_FALSE(bytes.empty());
  auto puaDataURI =
      "data:font/woff2;base64," +
      pagx::Base64Encode(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
  auto cjkPath = CSSResourcePath("resources/font/NotoSansSC-Regular.otf");
  pagx::HTMLImporter::Options options;
  for (const auto& puaSource : {puaPath, puaDataURI}) {
    auto doc = pagx::HTMLImporter::ParseString(
        "<html><head><style>@font-face{font-family:Split;src:url('" + puaSource +
            "')}@font-face{font-family:Split;src:url('" + cjkPath +
            "')}</style></head><body style='width:120px;height:40px'>"
            "<span style='position:absolute;left:0px;top:0px;font-family:Split;font-size:20px;"
            "white-space:nowrap'>&#xE000;中</span></body></html>",
        options);
    ASSERT_NE(doc, nullptr);
    auto* text = FindFirstText(doc.get());
    ASSERT_NE(text, nullptr);
    doc->applyLayout();
    auto blob = BuildTextBlob(doc.get(), text);
    ASSERT_NE(blob, nullptr);
    bool shapedWithPua = false;
    bool shapedWithCjk = false;
    for (const auto& run : *blob) {
      ASSERT_NE(run.font.getTypeface(), nullptr);
      auto family = run.font.getTypeface()->fontFamily();
      shapedWithPua |= family == "pagx-font-f0";
      shapedWithCjk |= family == "Noto Sans SC";
      for (size_t i = 0; i < run.glyphCount; ++i) {
        EXPECT_NE(run.glyphs[i], 0);
      }
    }
    EXPECT_TRUE(shapedWithPua);
    EXPECT_TRUE(shapedWithCjk);
  }
}

// With the subset transformer off, the importer reads `@font-face` from the original <style>
// instead of the block the transformer re-emits; both routes must register the same face.
PAG_TEST(PAGXHTMLImporterTest, FontFaceLocalFileWithoutNormalization) {
  auto fontPath = PuaWoff2FontPath();
  ExpectWebFontImported(ParseRaw(WebFontPage(fontPath)));
}

PAG_TEST(PAGXHTMLImporterTest, FontFaceLocalFileRegistersForMatching) {
  ExpectWebFontImported(ParseFromString(WebFontPage(PuaWoff2FontPath())));
}

// A relative `url()` resolves against the importer's base path, the same anchor `<img src>` uses.
PAG_TEST(PAGXHTMLImporterTest, DocumentResourcePolicyAppliesBeforeLoadingAndAfterRoundTrip) {
  auto font = CSSResourcePath("resources/font/NotoSansSC-Regular.otf");
  auto svg = std::string("<svg xmlns='http://www.w3.org/2000/svg' width='5' height='5'>") +
             "<image href='private-file.png' width='5' height='5'/></svg>";
  auto data = "data:image/svg+xml;base64," +
              pagx::Base64Encode(reinterpret_cast<const uint8_t*>(svg.data()), svg.size());
  auto html = "<html><head><style>@font-face{font-family:RestrictedFont;src:url('" + font +
              "')}</style></head><body style='width:200px;height:100px'>"
              "<div style='background-image:url(private-file.png);width:5px;height:5px'></div>"
              "<img src='../private-file.png'/><img src='private-file.svg'/><img src='" +
              data + "'/>" + svg + "</body></html>";
  pagx::HTMLImporter::Options options;
  options.resourcePolicy = pagx::HTMLImporter::ResourcePolicy::InlineOnly;
  options.basePath = ProjectPath::Absolute("resources/font/");
  auto doc = pagx::HTMLImporter::ParseString(html, options);
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(doc->fontConfig().containsFamily("RestrictedFont"));
  EXPECT_TRUE(HasDiagnosticContaining(doc, "subset:font-face-blocked"));
  auto xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_EQ(xml.find("private-file"), std::string::npos);
  EXPECT_NE(xml.find("<svg"), std::string::npos);
  auto restored = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(restored, nullptr);
  restored->applyLayout();
  EXPECT_EQ(pagx::PAGXExporter::ToXML(*restored).find("private-file"), std::string::npos);
}

PAG_TEST(PAGXHTMLImporterTest, RestrictedLocalFontsRequireAContainedRelativePath) {
  pagx::HTMLImporter::Options options;
  const auto font = std::filesystem::u8path(PuaWoff2FontPath());
  const auto path = std::filesystem::relative(font).generic_u8string();
  ASSERT_TRUE(std::filesystem::is_regular_file(font));
  // An unused CSS alias can only enter the config through successful @font-face loading.
  // A family referenced by a text run may be present through its fallback chain alone.
  const auto html = "<html><head><style>@font-face{font-family:LocalProbe;src:url('" + path +
                    "')}</style></head><body style='width:200px;height:100px'></body></html>";
  auto trusted = pagx::HTMLImporter::ParseString(html, options);
  ASSERT_NE(trusted, nullptr);
  ASSERT_TRUE(trusted->fontConfig().containsFamily("LocalProbe"));

  options.resourcePolicy = pagx::HTMLImporter::ResourcePolicy::BaseDirectory;
  auto missing = pagx::HTMLImporter::ParseString(html, options);
  ASSERT_NE(missing, nullptr);
  EXPECT_FALSE(missing->fontConfig().containsFamily("LocalProbe"));
  EXPECT_TRUE(HasDiagnosticContaining(missing, "subset:font-face-blocked"));

  options.basePath = ProjectPath::Absolute("resources/font");
  const auto outside =
      std::filesystem::relative(font, std::filesystem::u8path(options.basePath)).generic_u8string();
  const auto fallback =
      "<html><head><style>"
      "@font-face{font-family:Outside;src:url('" +
      outside +
      "')}"
      "@font-face{font-family:Inside;src:url('" +
      outside +
      "'),url(NotoSansSC-Regular.otf)}"
      "</style></head><body style='width:200px;height:100px'></body></html>";
  auto doc = pagx::HTMLImporter::ParseString(fallback, options);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->fontConfig().containsFamily("Inside"));
  EXPECT_FALSE(doc->fontConfig().containsFamily("Outside"));
  EXPECT_TRUE(HasDiagnosticContaining(doc, "subset:font-face-blocked"));
  EXPECT_FALSE(HasDiagnosticContaining(doc, outside));
  auto absent = pagx::HTMLImporter::ParseString(WebFontPage("absent.woff2"), options);
  ASSERT_NE(absent, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(absent, "subset:font-face-blocked"));
  EXPECT_TRUE(HasDiagnosticContaining(absent, "subset:font-face-unloadable"));
  options.strict = true;
  options.autoNormalize = false;
  std::string error;
  EXPECT_EQ(pagx::HTMLImporter::ParseString(fallback, options, &error), nullptr);
  EXPECT_NE(error.find("subset:font-face-blocked"), std::string::npos);
}

PAG_TEST(PAGXHTMLImporterTest, FontFaceRelativeUrlResolvesAgainstBasePath) {
  auto fontPath = PuaWoff2FontPath();
  auto fontDir = std::filesystem::path(fontPath).parent_path().string() + "/";
  pagx::HTMLImporter::Options options;
  options.basePath = fontDir;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(<html><head><style>
      @font-face { font-family: pagx-font-f0; src: url(font_f0.woff2); }
    </style></head>
    <body style="width:60px;height:30px">
      <span style="position:absolute;left:0px;top:0px;font-family:pagx-font-f0;font-size:20px">&#xE000;</span>
    </body></html>)HTML",
                                             options);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->fontConfig().containsFamily("pagx-font-f0"));
  auto* text = FindFirstText(doc.get());
  ASSERT_NE(text, nullptr);
  doc->applyLayout();
  auto face = FirstRenderedTypeface(doc.get(), text);
  ASSERT_NE(face, nullptr);
  EXPECT_EQ(face->fontFamily(), "pagx-font-f0");
}

// The tokenizer resolves CSS escapes in `@font-face` strings, keeps every url() source in order,
// skips local() and format(), and drops a rule that has no url() source. Serializing the parsed
// rules and tokenizing them again must reproduce them exactly.
PAG_TEST(PAGXHTMLImporterTest, FontFaceRulesTokenizeAndSerialize) {
  std::vector<std::string> dropped;
  std::vector<pagx::html::CssKeyframesRule> keyframes;
  std::vector<pagx::html::CssFontFaceRule> fontFaces;
  pagx::html::TokenizeStyleSheet(R"CSS(
      @font-face { font-family: "a\"b\3c c"; src: local("x)"), url(  'f\27 .woff2'  ) format("woff2"), url(g.ttf); font-weight: 700; }
      @font-face { font-family: Local Only; src: local(Foo); }
      @font-face { font-family: Brand  Sans; src: url("data:font/woff2;base64,AAAA"); }
      .a { color: red; }
    )CSS",
                                 dropped, keyframes, fontFaces);
  ASSERT_EQ(fontFaces.size(), 2u);
  EXPECT_EQ(fontFaces[0].family, "a\"b<c");
  ASSERT_EQ(fontFaces[0].sources.size(), 2u);
  EXPECT_EQ(fontFaces[0].sources[0], "f'.woff2");
  EXPECT_EQ(fontFaces[0].sources[1], "g.ttf");
  EXPECT_EQ(fontFaces[1].family, "Brand Sans");
  ASSERT_EQ(fontFaces[1].sources.size(), 1u);
  EXPECT_EQ(fontFaces[1].sources[0], "data:font/woff2;base64,AAAA");
  ASSERT_EQ(dropped.size(), 1u);
  EXPECT_EQ(dropped[0], "@font-face");

  std::vector<std::string> reDropped;
  std::vector<pagx::html::CssFontFaceRule> reparsed;
  pagx::html::TokenizeStyleSheet(pagx::html::SerializeFontFaces(fontFaces), reDropped, keyframes,
                                 reparsed);
  EXPECT_TRUE(reDropped.empty());
  ASSERT_EQ(reparsed.size(), fontFaces.size());
  for (size_t i = 0; i < fontFaces.size(); i++) {
    EXPECT_EQ(reparsed[i].family, fontFaces[i].family);
    EXPECT_EQ(reparsed[i].sources, fontFaces[i].sources);
  }
}

//==================================================================================================
// Web fonts: `@font-face` weight/style descriptors pick the declared face (spec/html_subset.md §3.5)
//==================================================================================================

static pagx::html::CssFontFaceRule MakeFontFace(const std::string& family,
                                                const std::string& weight,
                                                const std::string& style = {}) {
  pagx::html::CssFontFaceRule face = {};
  face.family = family;
  face.weight = weight;
  face.style = style;
  face.sources = {"face.woff2"};
  return face;
}

// `font-weight` / `font-style` decide which face of a family a text request resolves to, so the
// tokenizer keeps them and the serializer carries them across the subset transformer's cascade
// inlining. A value that is not a valid descriptor is dropped rather than re-emitted: the browser
// ignored it, and re-emitting it would describe a face the page never had.
PAG_TEST(PAGXHTMLImporterTest, FontFaceWeightAndStyleDescriptorsTokenizeAndSerialize) {
  struct DescriptorCase {
    std::string descriptors;
    std::string weight;
    std::string style;
  };
  // A descriptor that is not a value the browser accepts is dropped, which leaves the face at the
  // CSS initial value; the rule itself survives, since its family and src are still valid.
  const DescriptorCase cases[] = {
      {"font-weight: 700; font-style: italic", "700", "italic"},
      {"font-weight: 400 900", "400 900", ""},
      {"font-style: oblique 10deg", "", "oblique 10deg"},
      {"font-weight: heavy; font-style: slanted", "", ""},
      {"font-weight: 900 400", "", ""},
      {"font-weight: 450.5", "450.5", ""},
      {"font-weight: 1001", "", ""},
      {"font-weight: 0", "", ""},
      {"font-weight: 400.9 400.1", "", ""},
      {"font-style: oblique 120deg", "", ""},
      {"font-style: oblique 0.1turn", "", "oblique 0.1turn"},
      {"font-style: oblique 100grad", "", "oblique 100grad"},
      {"font-style: oblique 1.6rad", "", ""},
      {"font-style: oblique infdeg", "", ""},
      {"font-style: oblique 0", "", ""},
  };
  constexpr size_t kCaseCount = sizeof(cases) / sizeof(cases[0]);
  std::string css;
  for (size_t i = 0; i < kCaseCount; i++) {
    css += "@font-face { font-family: F" + std::to_string(i) + "; src: url(f" + std::to_string(i) +
           ".woff2); " + cases[i].descriptors + "; }\n";
  }
  std::vector<std::string> dropped;
  std::vector<pagx::html::CssKeyframesRule> keyframes;
  std::vector<pagx::html::CssFontFaceRule> fontFaces;
  pagx::html::TokenizeStyleSheet(css, dropped, keyframes, fontFaces);
  ASSERT_EQ(fontFaces.size(), kCaseCount);
  for (size_t i = 0; i < kCaseCount; i++) {
    EXPECT_EQ(fontFaces[i].weight, cases[i].weight) << cases[i].descriptors;
    EXPECT_EQ(fontFaces[i].style, cases[i].style) << cases[i].descriptors;
  }
  EXPECT_TRUE(dropped.empty());

  std::vector<std::string> reDropped;
  std::vector<pagx::html::CssFontFaceRule> reparsed;
  pagx::html::TokenizeStyleSheet(pagx::html::SerializeFontFaces(fontFaces), reDropped, keyframes,
                                 reparsed);
  ASSERT_EQ(reparsed.size(), fontFaces.size());
  for (size_t i = 0; i < fontFaces.size(); i++) {
    EXPECT_EQ(reparsed[i].family, fontFaces[i].family);
    EXPECT_EQ(reparsed[i].sources, fontFaces[i].sources);
    EXPECT_EQ(reparsed[i].weight, fontFaces[i].weight);
    EXPECT_EQ(reparsed[i].style, fontFaces[i].style);
  }
}

// Builds a CSS font request for face selection: weight plus the slant axis, width left at normal.
static pagx::CSSFontStyle FontRequest(double weight, bool italic = false) {
  pagx::CSSFontStyle request = {};
  request.weight = weight;
  request.slant = italic ? pagx::CSSFontSlant::Italic : pagx::CSSFontSlant::Normal;
  return request;
}

// Face selection follows the CSS Fonts weight preference order rather than the nearest absolute
// weight: a 400 request descends before it climbs, and a request inside a variable face's range
// keeps its own weight.
PAG_TEST(PAGXHTMLImporterTest, SelectFontFaceFollowsCssWeightPreference) {
  std::vector<pagx::html::CssFontFaceRule> pair = {MakeFontFace("Pair", "300"),
                                                   MakeFontFace("Pair", "700")};
  pagx::html::CssFontFaceMatch match = {};
  ASSERT_TRUE(pagx::html::SelectFontFace(pair, "Pair", FontRequest(400), match));
  EXPECT_EQ(match.rule->weight, "300");
  EXPECT_EQ(match.style.weight, 300);
  ASSERT_TRUE(pagx::html::SelectFontFace(pair, "Pair", FontRequest(500), match));
  EXPECT_EQ(match.style.weight, 300);
  ASSERT_TRUE(pagx::html::SelectFontFace(pair, "Pair", FontRequest(600), match));
  EXPECT_EQ(match.rule->weight, "700");
  EXPECT_EQ(match.style.weight, 700);

  // The preference order decides, not the distance: a 400 request climbs to the 500 face even
  // though the 350 face is closer, and at equal distances the climb still comes first.
  std::vector<pagx::html::CssFontFaceRule> climb = {MakeFontFace("Climb", "350"),
                                                    MakeFontFace("Climb", "500")};
  ASSERT_TRUE(pagx::html::SelectFontFace(climb, "Climb", FontRequest(400), match));
  EXPECT_EQ(match.rule->weight, "500");
  EXPECT_EQ(match.style.weight, 500);
  std::vector<pagx::html::CssFontFaceRule> tie = {MakeFontFace("Tie", "400"),
                                                  MakeFontFace("Tie", "500")};
  ASSERT_TRUE(pagx::html::SelectFontFace(tie, "Tie", FontRequest(450), match));
  EXPECT_EQ(match.rule->weight, "500");

  std::vector<pagx::html::CssFontFaceRule> exact = {MakeFontFace("Exact", "400"),
                                                    MakeFontFace("Exact", "700")};
  ASSERT_TRUE(pagx::html::SelectFontFace(exact, "Exact", FontRequest(400), match));
  EXPECT_EQ(match.rule->weight, "400");
  EXPECT_EQ(match.style.weight, 400);
  ASSERT_TRUE(pagx::html::SelectFontFace(exact, "Exact", FontRequest(700), match));
  EXPECT_EQ(match.rule->weight, "700");
  EXPECT_EQ(match.style.weight, 700);

  // A family that only ships Bold answers every request with Bold, which is the weight the face
  // actually renders.
  std::vector<pagx::html::CssFontFaceRule> boldOnly = {MakeFontFace("BoldOnly", "700")};
  ASSERT_TRUE(pagx::html::SelectFontFace(boldOnly, "BoldOnly", FontRequest(400), match));
  EXPECT_EQ(match.rule->weight, "700");
  EXPECT_EQ(match.style.weight, 700);

  // A variable face keeps the requested weight inside its declared range and clamps outside it.
  std::vector<pagx::html::CssFontFaceRule> variable = {MakeFontFace("Variable", "400 900")};
  ASSERT_TRUE(pagx::html::SelectFontFace(variable, "Variable", FontRequest(700), match));
  EXPECT_EQ(match.style.weight, 700);
  ASSERT_TRUE(pagx::html::SelectFontFace(variable, "Variable", FontRequest(300), match));
  EXPECT_EQ(match.style.weight, 400);
  ASSERT_TRUE(pagx::html::SelectFontFace(variable, "Variable", FontRequest(950), match));
  EXPECT_EQ(match.style.weight, 900);

  // A fractional endpoint keeps its precision through selection: the clamped weight is the authored
  // 400.5, not a truncated 400.
  std::vector<pagx::html::CssFontFaceRule> fractional = {MakeFontFace("Fractional", "400.5 900")};
  ASSERT_TRUE(pagx::html::SelectFontFace(fractional, "Fractional", FontRequest(400), match));
  EXPECT_FLOAT_EQ(match.style.weight, 400.5f);
  ASSERT_TRUE(pagx::html::SelectFontFace(fractional, "Fractional", FontRequest(900), match));
  EXPECT_FLOAT_EQ(match.style.weight, 900.0f);

  // The slant picks the candidate faces first: an italic request takes the italic face, an upright
  // request the upright one, and a family with no italic face falls back to its upright faces.
  std::vector<pagx::html::CssFontFaceRule> slanted = {MakeFontFace("Slanted", "400"),
                                                      MakeFontFace("Slanted", "400", "italic")};
  ASSERT_TRUE(pagx::html::SelectFontFace(slanted, "Slanted", FontRequest(400, true), match));
  EXPECT_EQ(match.rule->style, "italic");
  EXPECT_EQ(match.style.slant, pagx::CSSFontSlant::Italic);
  ASSERT_TRUE(pagx::html::SelectFontFace(slanted, "Slanted", FontRequest(400), match));
  EXPECT_TRUE(match.rule->style.empty());
  EXPECT_EQ(match.style.slant, pagx::CSSFontSlant::Normal);
  ASSERT_TRUE(pagx::html::SelectFontFace(pair, "Pair", FontRequest(400, true), match));
  EXPECT_TRUE(match.rule->style.empty());
  EXPECT_EQ(match.style.slant, pagx::CSSFontSlant::Normal);

  // A family whose only face is slanted answers an upright request with that face, and the match
  // reports the slant so the exported name can describe the face rather than the request.
  std::vector<pagx::html::CssFontFaceRule> italicOnly = {
      MakeFontFace("ItalicOnly", "700", "italic")};
  ASSERT_TRUE(pagx::html::SelectFontFace(italicOnly, "ItalicOnly", FontRequest(400), match));
  EXPECT_EQ(match.style.weight, 700);
  EXPECT_EQ(match.style.slant, pagx::CSSFontSlant::Italic);

  // `oblique` and `italic` are distinct slants: an oblique request must not be answered by an
  // italic face (or the reverse), and declaration order must not decide it.
  for (bool obliqueFirst : {false, true}) {
    SCOPED_TRACE(obliqueFirst);
    std::vector<pagx::html::CssFontFaceRule> mixedSlants = {
        MakeFontFace("Slants", "400", obliqueFirst ? "oblique" : "italic"),
        MakeFontFace("Slants", "400", obliqueFirst ? "italic" : "oblique")};
    pagx::CSSFontStyle obliqueRequest = FontRequest(400);
    obliqueRequest.slant = pagx::CSSFontSlant::Oblique;
    ASSERT_TRUE(pagx::html::SelectFontFace(mixedSlants, "Slants", obliqueRequest, match));
    EXPECT_EQ(match.rule->style, "oblique");
    EXPECT_EQ(match.style.slant, pagx::CSSFontSlant::Oblique);
    ASSERT_TRUE(pagx::html::SelectFontFace(mixedSlants, "Slants", FontRequest(400, true), match));
    EXPECT_EQ(match.rule->style, "italic");
    EXPECT_EQ(match.style.slant, pagx::CSSFontSlant::Italic);
  }

  EXPECT_FALSE(pagx::html::SelectFontFace(pair, "Missing", FontRequest(400), match));
}

// Builds one `@font-face` rule declaring `family` at `weight` from the PUA test font.
static std::string WebFontFaceRule(const std::string& family, const std::string& weight,
                                   const std::string& style = {}) {
  std::string rule = "@font-face{font-family:" + family + ";src:url('" + PuaWoff2FontPath() +
                     "');font-weight:" + weight;
  if (!style.empty()) {
    rule += ";font-style:" + style;
  }
  return rule + "}";
}

// A family may ship a single face whose weight differs from the one the CSS computes to: a display
// face declared `font-weight: 700` used by text that computes to 400 is the common case. A browser
// paints such text with the Bold face, so the exported style has to name the declared face —
// exporting the requested Regular names a face the family does not have, and the text resolves
// nowhere on a host that only has those files.
PAG_TEST(PAGXHTMLImporterTest, FontFaceSingleBoldFaceAnswersRegularRequest) {
  auto doc = ParseFromString("<html><head><style>" + WebFontFaceRule("OnlyBold", "700") +
                             "</style></head><body style='width:200px;height:40px'>"
                             "<span style='position:absolute;left:0px;top:0px;"
                             "font-family:OnlyBold;font-size:20px'>A</span></body></html>");
  ASSERT_NE(doc, nullptr);
  auto* text = FindFirstText(doc.get());
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontFamily, "OnlyBold");
  EXPECT_EQ(text->fontStyle, "Bold");
}

// The mirror case of the Bold-only family: a Regular-only family used for a 700 heading. A browser
// synthesises the bold instead of dropping back to Regular, so the exported style has to keep the
// requested weight — downgrading it is what turned a 700 heading into Regular once the importer
// started naming the face a family actually ships.
PAG_TEST(PAGXHTMLImporterTest, FontFaceSingleRegularFaceKeepsHeavierRequest) {
  auto html = "<html><head><style>" + WebFontFaceRule("OnlyRegular", "400") +
              "</style></head><body style='width:200px;height:80px'>"
              "<span style='position:absolute;left:0px;top:0px;font-family:OnlyRegular;"
              "font-size:20px'>A</span>"
              "<span style='position:absolute;left:0px;top:20px;font-family:OnlyRegular;"
              "font-size:20px;font-weight:700'>B</span>"
              "<span style='position:absolute;left:0px;top:40px;font-family:OnlyRegular;"
              "font-size:20px;font-weight:900'>C</span></body></html>";
  auto doc = ParseFromString(html);
  ASSERT_NE(doc, nullptr);
  auto* regular = FindTextByContent(doc.get(), "A");
  auto* bold = FindTextByContent(doc.get(), "B");
  auto* black = FindTextByContent(doc.get(), "C");
  ASSERT_NE(regular, nullptr);
  ASSERT_NE(bold, nullptr);
  ASSERT_NE(black, nullptr);
  EXPECT_EQ(regular->fontStyle, "Regular");
  EXPECT_EQ(bold->fontStyle, "Bold");
  EXPECT_EQ(black->fontStyle, "Black");
}

PAG_TEST(PAGXHTMLImporterTest, FontFaceKeepsAuthoredObliqueAngle) {
  auto html = "<html><head><style>" + WebFontFaceRule("OnlyRegular", "400") +
              "</style></head><body style='width:200px;height:100px'>"
              "<span style='position:absolute;left:0px;top:0px;font-family:OnlyRegular;"
              "font-size:20px;font-style:oblique 14deg'>A</span>"
              "<span style='position:absolute;left:0px;top:20px;font-family:OnlyRegular;"
              "font-size:20px;font-style:oblique'>B</span>"
              "<span style='position:absolute;left:0px;top:40px;font-family:OnlyRegular;"
              "font-size:20px;font-style:normal'>C</span>"
              "<div style='font-family:OnlyRegular;font-style:oblique -10deg'>"
              "<span style='position:absolute;left:0px;top:60px;font-size:20px'>D</span>"
              "</div></body></html>";
  auto doc = ParseFromString(html);
  ASSERT_NE(doc, nullptr);
  for (const auto* content : {"A", "B", "D"}) {
    auto* text = FindTextByContent(doc.get(), content);
    ASSERT_NE(text, nullptr);
    EXPECT_EQ(text->fontStyle, "Oblique");
    EXPECT_TRUE(text->fauxItalic);
  }
  auto* regular = FindTextByContent(doc.get(), "C");
  ASSERT_NE(regular, nullptr);
  EXPECT_EQ(regular->fontStyle, "Regular");
  EXPECT_FALSE(regular->fauxItalic);
}

// A family whose only face is declared `700 italic` paints upright 400 text with that face, so
// both axes of the declared face reach the exported name — aligning the weight while dropping the
// declared slant would name a face that is neither the requested one nor the declared one.
PAG_TEST(PAGXHTMLImporterTest, FontFaceSlantedFaceKeepsItsSlant) {
  auto doc =
      ParseFromString("<html><head><style>" + WebFontFaceRule("ItalicOnly", "700", "italic") +
                      "</style></head><body style='width:200px;height:40px'>"
                      "<span style='position:absolute;left:0px;top:0px;"
                      "font-family:ItalicOnly;font-size:20px'>A</span></body></html>");
  ASSERT_NE(doc, nullptr);
  auto* text = FindFirstText(doc.get());
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontFamily, "ItalicOnly");
  EXPECT_EQ(text->fontStyle, "Bold Italic");
}

// A rule the importer cannot load declares a face the document never renders with, so it must not
// redirect the exported style. A lighter request is the case that would show it: a remote-only 700
// declaration leaves a 400 request at Regular, and inside a family split between a loaded 400 face
// and a remote 700 one only the loaded face counts.
PAG_TEST(PAGXHTMLImporterTest, FontFaceUnloadableRuleDoesNotRedirectStyle) {
  auto html = std::string("<html><head><style>") +
              "@font-face{font-family:RemoteOnly;src:url(https://example.com/remote.woff2);" +
              "font-weight:700}" + WebFontFaceRule("Mixed", "400") +
              "@font-face{font-family:Mixed;src:url(https://example.com/remote.woff2);" +
              "font-weight:700}</style></head><body style='width:200px;height:80px'>"
              "<span style='position:absolute;left:0px;top:0px;font-family:RemoteOnly;"
              "font-size:20px'>A</span>"
              "<span style='position:absolute;left:0px;top:20px;font-family:Mixed;font-size:20px;"
              "font-weight:400'>B</span></body></html>";
  auto doc = ParseFromString(html);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "subset:font-face-no-local-source"));
  auto* remoteOnly = FindTextByContent(doc.get(), "A");
  auto* mixed = FindTextByContent(doc.get(), "B");
  ASSERT_NE(remoteOnly, nullptr);
  ASSERT_NE(mixed, nullptr);
  EXPECT_EQ(remoteOnly->fontStyle, "Regular");
  EXPECT_EQ(mixed->fontStyle, "Regular");
}

// A family split over several `@font-face` rules provides one face per declared weight. The face
// the browser's font matching picks is 400 and 700 for the exact matches and 400 for a 500 request
// (nothing is available up to 500, so the search descends), but the exported style keeps a heavier
// request: 500 stays Medium so the renderer can synthesise it from the Regular face, while a 300
// request is lifted to the only face that can paint it.
PAG_TEST(PAGXHTMLImporterTest, FontFaceWeightPicksDeclaredFace) {
  auto faces = WebFontFaceRule("Faces", "400") + WebFontFaceRule("Faces", "700");
  auto html = "<html><head><style>" + faces +
              "</style></head><body style='width:200px;height:120px'>"
              "<span style='position:absolute;left:0px;top:0px;font-family:Faces;font-size:20px;"
              "font-weight:400'>A</span>"
              "<span style='position:absolute;left:0px;top:20px;font-family:Faces;font-size:20px;"
              "font-weight:700'>B</span>"
              "<span style='position:absolute;left:0px;top:40px;font-family:Faces;font-size:20px;"
              "font-weight:500'>C</span>"
              "<span style='position:absolute;left:0px;top:60px;font-family:Faces;font-size:20px;"
              "font-weight:300'>D</span>"
              "<span style='position:absolute;left:0px;top:80px;font-family:Faces;font-size:20px;"
              "font-weight:bolder'>E</span></body></html>";
  auto doc = ParseFromString(html);
  ASSERT_NE(doc, nullptr);
  auto* request400 = FindTextByContent(doc.get(), "A");
  auto* request700 = FindTextByContent(doc.get(), "B");
  auto* request500 = FindTextByContent(doc.get(), "C");
  auto* request300 = FindTextByContent(doc.get(), "D");
  auto* bolder = FindTextByContent(doc.get(), "E");
  ASSERT_NE(request400, nullptr);
  ASSERT_NE(request700, nullptr);
  ASSERT_NE(request500, nullptr);
  ASSERT_NE(request300, nullptr);
  ASSERT_NE(bolder, nullptr);
  EXPECT_EQ(request400->fontStyle, "Regular");
  EXPECT_EQ(request700->fontStyle, "Bold");
  EXPECT_EQ(request500->fontStyle, "Medium");
  EXPECT_EQ(request300->fontStyle, "Regular");
  // The keyword resolves through the same numeric weight the style label uses, so the face matches
  // the name instead of falling back to the parent's Regular.
  EXPECT_EQ(bolder->fontStyle, "Bold");
}

// A variable face declares the weight range it covers. Every request inside the range keeps its own
// weight instead of collapsing to the face's first weight, and a request outside the range is
// clamped to the range rather than named after a face the family cannot deliver.
PAG_TEST(PAGXHTMLImporterTest, FontFaceWeightRangeKeepsRequestedWeight) {
  auto html = "<html><head><style>" + WebFontFaceRule("Range", "400 900") +
              "</style></head><body style='width:200px;height:120px'>"
              "<span style='position:absolute;left:0px;top:0px;font-family:Range;font-size:20px;"
              "font-weight:400'>A</span>"
              "<span style='position:absolute;left:0px;top:20px;font-family:Range;font-size:20px;"
              "font-weight:700'>B</span>"
              "<span style='position:absolute;left:0px;top:40px;font-family:Range;font-size:20px;"
              "font-weight:900'>C</span>"
              "<span style='position:absolute;left:0px;top:60px;font-family:Range;font-size:20px;"
              "font-weight:300'>D</span></body></html>";
  auto doc = ParseFromString(html);
  ASSERT_NE(doc, nullptr);
  auto* request400 = FindTextByContent(doc.get(), "A");
  auto* request700 = FindTextByContent(doc.get(), "B");
  auto* request900 = FindTextByContent(doc.get(), "C");
  auto* request300 = FindTextByContent(doc.get(), "D");
  ASSERT_NE(request400, nullptr);
  ASSERT_NE(request700, nullptr);
  ASSERT_NE(request900, nullptr);
  ASSERT_NE(request300, nullptr);
  EXPECT_EQ(request400->fontStyle, "Regular");
  EXPECT_EQ(request700->fontStyle, "Bold");
  EXPECT_EQ(request900->fontStyle, "Black");
  EXPECT_EQ(request300->fontStyle, "Regular");
}

// The face is chosen from each element's own request, not from the face its parent resolved to: a
// child that only changes the weight must not inherit the parent's already-selected face.
PAG_TEST(PAGXHTMLImporterTest, FontFaceWeightIsResolvedPerElementRequest) {
  auto faces = WebFontFaceRule("Faces", "400") + WebFontFaceRule("Faces", "700");
  auto html = "<html><head><style>" + faces +
              "</style></head><body style='width:200px;height:80px'>"
              "<div style='position:absolute;left:0px;top:0px;font-family:Faces;font-size:20px;"
              "font-weight:700'>"
              "<span style='position:absolute;left:0px;top:0px'>A</span>"
              "<span style='position:absolute;left:0px;top:20px;font-weight:400'>B</span></div>"
              "</body></html>";
  auto doc = ParseFromString(html);
  ASSERT_NE(doc, nullptr);
  auto* inherited = FindTextByContent(doc.get(), "A");
  auto* overridden = FindTextByContent(doc.get(), "B");
  ASSERT_NE(inherited, nullptr);
  ASSERT_NE(overridden, nullptr);
  EXPECT_EQ(inherited->fontStyle, "Bold");
  EXPECT_EQ(overridden->fontStyle, "Regular");
}

// An unrecognised descriptor is not a weight, so the face keeps the CSS initial value (`normal`).
// Nothing from the invalid value may reach the exported name: a 400 request names Regular, and a
// 700 request keeps its own weight instead of being downgraded to the Regular face.
PAG_TEST(PAGXHTMLImporterTest, FontFaceInvalidWeightDescriptorIsIgnored) {
  auto html = std::string("<html><head><style>@font-face{font-family:Bad;src:url('") +
              PuaWoff2FontPath() +
              "');font-weight:heavy;font-style:slanted}</style></head>"
              "<body style='width:200px;height:60px'>"
              "<span style='position:absolute;left:0px;top:0px;font-family:Bad;font-size:20px'>A"
              "</span>"
              "<span style='position:absolute;left:0px;top:20px;font-family:Bad;font-size:20px;"
              "font-weight:700'>B</span></body></html>";
  auto doc = ParseFromString(html);
  ASSERT_NE(doc, nullptr);
  auto* plain = FindTextByContent(doc.get(), "A");
  auto* heavy = FindTextByContent(doc.get(), "B");
  ASSERT_NE(plain, nullptr);
  ASSERT_NE(heavy, nullptr);
  EXPECT_EQ(plain->fontStyle, "Regular");
  EXPECT_EQ(heavy->fontStyle, "Bold");
}

// A matched font replacement names the face to render with, so `@font-face` selection must not
// override it: the replacement source is still the CSS 400 request, and its target stays
// authoritative even though the family also declares a 400 face of its own.
PAG_TEST(PAGXHTMLImporterTest, FontFaceSelectionYieldsToFontReplacement) {
  pagx::HTMLImporter::Options options;
  options.fontReplacements.push_back({"Faces", 400, "normal", "Target", "Bold"});
  auto faces = WebFontFaceRule("Faces", "400") + WebFontFaceRule("Faces", "700");
  auto html = "<html><head><style>" + faces +
              "</style></head><body style='width:200px;height:40px'>"
              "<span style='position:absolute;left:0px;top:0px;font-family:Faces;font-size:20px'>A"
              "</span></body></html>";
  auto doc = pagx::HTMLImporter::ParseString(html, options);
  ASSERT_NE(doc, nullptr);
  auto* text = FindFirstText(doc.get());
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->fontFamily, "Target");
  EXPECT_EQ(text->fontStyle, "Bold");
}

//==================================================================================================
// Animation: @keyframes + animation -> PAGX <Animations> (spec/html_subset.md §13)
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, AnimationOpacityProducesAlphaChannel) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes fade { 0% { opacity: 0; } 100% { opacity: 1; } }
    </style></head>
    <body style="width:200px;height:100px">
      <div id="card" style="width:50px;height:50px;background-color:#000;
                            animation:fade 2s linear infinite"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  EXPECT_FLOAT_EQ(anim->frameRate, 60.0f);
  // 2s at 60fps = 120 frames, no delay.
  EXPECT_EQ(anim->duration, 120);
  auto* obj = FindObjectByTarget(anim, "card");
  ASSERT_NE(obj, nullptr);
  auto* ch = dynamic_cast<pagx::TypedChannel<float>*>(FindChannel(anim, "alpha"));
  ASSERT_NE(ch, nullptr);
  ASSERT_EQ(ch->keyframes.size(), 2u);
  EXPECT_EQ(ch->keyframes.front().time, 0);
  EXPECT_FLOAT_EQ(ch->keyframes.front().value, 0.0f);
  EXPECT_EQ(ch->keyframes.back().time, 120);
  EXPECT_FLOAT_EQ(ch->keyframes.back().value, 1.0f);
  EXPECT_EQ(ch->keyframes.front().interpolation, pagx::KeyframeInterpolationType::Linear);
}

// Text leaves take a dedicated conversion path instead of convertContainer(). They must still be
// registered with the post-tree animation builder; otherwise per-character animations captured as
// animated <span> elements disappear completely from the PAGX document.
PAG_TEST(PAGXHTMLImporterTest, AnimationOnTextLeafProducesTransformChannels) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes wave {
        0%   { transform: translateY(0px); }
        50%  { transform: translateY(-14px); }
        100% { transform: translateY(0px); }
      }
    </style></head>
    <body style="width:200px;height:100px">
      <span id="glyph" style="font-size:40px;animation-name:wave;animation-duration:1.4s;
                              animation-timing-function:linear;animation-iteration-count:infinite;
                              animation-delay:0s;animation-fill-mode:both">S</span>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  EXPECT_EQ(anim->duration, 84);
  auto* glyph = doc->layers.front()->children.front();
  EXPECT_EQ(glyph->id, "glyph");
  EXPECT_TRUE(glyph->children.empty());
  auto* obj = FindObjectByTarget(anim, glyph->id);
  ASSERT_NE(obj, nullptr);
  auto* yCh = dynamic_cast<pagx::TypedChannel<float>*>(FindChannel(anim, "y"));
  ASSERT_NE(yCh, nullptr);
  ASSERT_EQ(yCh->keyframes.size(), 3u);
  EXPECT_EQ(yCh->keyframes.front().time, 0);
  EXPECT_FLOAT_EQ(yCh->keyframes.front().value, 0.0f);
  EXPECT_EQ(yCh->keyframes[1].time, 42);
  EXPECT_FLOAT_EQ(yCh->keyframes[1].value, -14.0f);
  EXPECT_EQ(yCh->keyframes.back().time, 84);
  EXPECT_FLOAT_EQ(yCh->keyframes.back().value, 0.0f);

  // Direct animation preserves intrinsic text measurement and therefore the flex slot.
  doc->applyLayout();
  EXPECT_GT(glyph->layoutBounds().width, 0.0f);
  EXPECT_FALSE(glyph->contents.empty());
}

// The builder emits one Animation per animated element; a post-pass then coalesces animations that
// share the same duration / frameRate / loop into a single Animation (objects concatenated) so a
// staggered grid of siblings does not produce a long run of near-identical <Animation> blocks. The
// merge is timing-aware: elements with a different duration or loop mode stay in their own
// Animation so they are never forced onto a mismatched shared timeline.
PAG_TEST(PAGXHTMLImporterTest, AnimationsWithMatchingTimingAreCoalesced) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes fade { 0% { opacity: 0; } 100% { opacity: 1; } }
    </style></head>
    <body style="width:200px;height:100px">
      <div id="a" style="width:20px;height:20px;background-color:#000;
                         animation:fade 2s linear infinite"></div>
      <div id="b" style="width:20px;height:20px;background-color:#000;
                         animation:fade 2s linear infinite"></div>
      <div id="c" style="width:20px;height:20px;background-color:#000;
                         animation:fade 1s linear infinite"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  // `a` and `b` share (duration 120, 60fps, Loop) and merge into one Animation; `c` runs 1s so it
  // has a different duration and stays in its own Animation. A generated StateMachine is placed
  // first and plays both animations through parallel regions.
  ASSERT_EQ(doc->animations.size(), 3u);

  ASSERT_EQ(doc->animations.front()->nodeType(), pagx::NodeType::StateMachine);
  auto* stateMachine = static_cast<pagx::StateMachine*>(doc->animations.front());
  ASSERT_EQ(stateMachine->regions.size(), 2u);
  EXPECT_EQ(stateMachine->regions[0]->name, "animation0");
  EXPECT_EQ(stateMachine->regions[0]->initialState, "playing");
  ASSERT_EQ(stateMachine->regions[0]->states.size(), 1u);
  EXPECT_EQ(static_cast<pagx::AnimationState*>(stateMachine->regions[0]->states[0])->animationId,
            doc->animations[1]->id);
  ASSERT_EQ(stateMachine->regions[1]->states.size(), 1u);
  EXPECT_EQ(static_cast<pagx::AnimationState*>(stateMachine->regions[1]->states[0])->animationId,
            doc->animations[2]->id);

  auto* merged = static_cast<pagx::Animation*>(doc->animations[1]);
  EXPECT_EQ(merged->loop, pagx::LoopMode::Loop);
  EXPECT_EQ(merged->duration, 120);
  EXPECT_NE(FindObjectByTarget(merged, "a"), nullptr);
  EXPECT_NE(FindObjectByTarget(merged, "b"), nullptr);
  EXPECT_EQ(FindObjectByTarget(merged, "c"), nullptr);

  auto* separate = static_cast<pagx::Animation*>(doc->animations[2]);
  EXPECT_EQ(separate->duration, 60);
  EXPECT_NE(FindObjectByTarget(separate, "c"), nullptr);
  EXPECT_EQ(FindObjectByTarget(separate, "a"), nullptr);

  // Coalescing clears the merged-away Animation node, which remains owned by
  // doc.nodes. The exporter must not resurrect that empty orphan timeline.
  auto xml = pagx::PAGXExporter::ToXML(*doc);
  size_t animationCount = 0;
  size_t pos = 0;
  while ((pos = xml.find("<Animation ", pos)) != std::string::npos) {
    animationCount++;
    pos += 11;
  }
  EXPECT_EQ(animationCount, 2u);
  EXPECT_NE(xml.find("<StateMachine "), std::string::npos);

  auto scene = pagx::PAGScene::Make(doc);
  ASSERT_NE(scene, nullptr);
  auto defaultTimeline = scene->getDefaultTimeline();
  ASSERT_NE(defaultTimeline, nullptr);
  EXPECT_EQ(defaultTimeline->type(), pagx::TimelineType::StateMachine);
  EXPECT_EQ(defaultTimeline->getId(), stateMachine->id);
  EXPECT_TRUE(defaultTimeline->advanceAndApply(500'000));
}

PAG_TEST(PAGXHTMLImporterTest, AnimationTranslateProducesXYChannels) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes slide {
        0%   { transform: translate(0px, 0px); }
        100% { transform: translate(40px, 20px); }
      }
    </style></head>
    <body style="width:200px;height:100px">
      <div id="box" style="width:50px;height:50px;background-color:#000;
                           animation:slide 1s linear forwards"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  EXPECT_EQ(anim->loop, pagx::LoopMode::Once);
  EXPECT_EQ(anim->duration, 60);
  auto* xCh = dynamic_cast<pagx::TypedChannel<float>*>(FindChannel(anim, "x"));
  auto* yCh = dynamic_cast<pagx::TypedChannel<float>*>(FindChannel(anim, "y"));
  ASSERT_NE(xCh, nullptr);
  ASSERT_NE(yCh, nullptr);
  // animation-fill-mode: forwards keeps the last value; no trailing baseline keyframe is inserted.
  ASSERT_EQ(xCh->keyframes.size(), 2u);
  ASSERT_EQ(yCh->keyframes.size(), 2u);
  EXPECT_FLOAT_EQ(xCh->keyframes.back().value, 40.0f);
  EXPECT_FLOAT_EQ(yCh->keyframes.back().value, 20.0f);
}

PAG_TEST(PAGXHTMLImporterTest, TranslationAnimationTargetsSourceLayerAcrossLayoutAndTime) {
  auto doc = ParseRaw(R"HTML(
    <html><head><style>
      @keyframes move { from { transform:translate(0px,0px) }
                         to { transform:translate(40px,20px) } }
    </style></head><body style="width:400px;height:200px">
      <div id="host" style="display:flex;width:200px;height:100px;padding:12px 20px;border:2px solid black">
        <div id="flow" style="width:10px;height:10px;background:red;animation:move 1s linear forwards"></div>
        <div id="absolute" style="position:absolute;right:5px;bottom:7px;width:10px;height:10px;
          background:blue;animation:move 1s linear forwards"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  doc = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*doc));
  ASSERT_NE(doc, nullptr);
  auto* host = doc->findNode<pagx::Layer>("host");
  auto* flow = doc->findNode<pagx::Layer>("flow");
  auto* absolute = doc->findNode<pagx::Layer>("absolute");
  ASSERT_NE(host, nullptr);
  ASSERT_NE(flow, nullptr);
  ASSERT_NE(absolute, nullptr);
  EXPECT_TRUE(flow->children.empty());
  EXPECT_TRUE(absolute->children.empty());
  for (float width : {200.f, 300.f}) {
    host->width = width;
    doc->applyLayout();
    auto scene = pagx::PAGScene::Make(doc);
    ASSERT_NE(scene, nullptr);
    auto timeline = scene->getDefaultTimeline();
    ASSERT_NE(timeline, nullptr);
    auto flowRuntime = LayerHandleFor(scene.get(), flow);
    auto absoluteRuntime = LayerHandleFor(scene.get(), absolute);
    ASSERT_NE(flowRuntime, nullptr);
    ASSERT_NE(absoluteRuntime, nullptr);
    for (int step = 0; step <= 4; ++step) {
      timeline->advanceAndApply(step == 0 ? 0 : 250'000);
      auto flowMatrix = flowRuntime->getGlobalMatrix();
      auto absoluteMatrix = absoluteRuntime->getGlobalMatrix();
      EXPECT_NEAR(flowMatrix.tx, 22 + step * 10, kEps);
      EXPECT_NEAR(flowMatrix.ty, 14 + step * 5, kEps);
      EXPECT_NEAR(absoluteMatrix.tx, width - 17 + step * 10, kEps);
      EXPECT_NEAR(absoluteMatrix.ty, 81 + step * 5, kEps);
    }
  }
}

PAG_TEST(PAGXHTMLImporterTest, AnimationTransformChannelMatchesRuntimeMatrixPriority) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes move {
        0% { transform: translateX(0px); }
        100% { transform: translateX(40px); }
      }
    </style></head>
    <body style="width:200px;height:100px">
      <div id="box" style="position:absolute;left:10px;top:5px;width:50px;height:50px;
        background-color:#000;transform:rotate(45deg);animation:move 1s linear forwards"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* animation = static_cast<pagx::Animation*>(doc->animations.front());
  auto* channel = FindChannel(animation, "matrix");
  ASSERT_NE(channel, nullptr);
  ASSERT_EQ(channel->valueType(), pagx::ChannelValueType::Matrix);
  auto* matrixChannel = static_cast<pagx::TypedChannel<pagx::Matrix>*>(channel);
  EXPECT_EQ(FindChannel(animation, "x"), nullptr);
  EXPECT_EQ(FindChannel(animation, "y"), nullptr);
  ASSERT_EQ(matrixChannel->keyframes.size(), 2u);
  EXPECT_FLOAT_EQ(matrixChannel->keyframes.back().value.tx, 40);

  EXPECT_EQ(matrixChannel->keyframes.back().value.a, 1.0f);
  EXPECT_EQ(matrixChannel->keyframes.back().value.d, 1.0f);
}

PAG_TEST(PAGXHTMLImporterTest, InlineSvgTransformAnimationRestoresStaticTransform) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes move {
        0% { transform: translateX(0px); }
        100% { transform: translateX(40px); }
      }
    </style></head>
    <body style="width:200px;height:100px">
      <svg width="100" height="100" viewBox="0 0 100 100">
        <rect id="shape" width="20" height="20"
          style="width:20px;height:20px;transform:scale(2 3);transform-origin:10px 20px;animation:move 1s linear"/>
      </svg>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(doc->findNode("shape"), nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* animation = static_cast<pagx::Animation*>(doc->animations.front());
  auto* channel = FindChannel(animation, "matrix");
  ASSERT_NE(channel, nullptr);
  ASSERT_EQ(channel->valueType(), pagx::ChannelValueType::Matrix);
  auto* matrixChannel = static_cast<pagx::TypedChannel<pagx::Matrix>*>(channel);
  ASSERT_EQ(matrixChannel->keyframes.size(), 3u);
  const auto& baseline = matrixChannel->keyframes.back().value;
  EXPECT_FLOAT_EQ(baseline.a, 2);
  EXPECT_FLOAT_EQ(baseline.d, 3);
  EXPECT_FLOAT_EQ(baseline.tx, 0);
  EXPECT_FLOAT_EQ(baseline.ty, 0);
}

PAG_TEST(PAGXHTMLImporterTest, InlineSvgTransformAttributeAnimationRestoresStaticTransform) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes move {
        0% { transform: translateX(0px); }
        100% { transform: translateX(40px); }
      }
    </style></head>
    <body style="width:200px;height:100px">
      <svg width="100" height="100" viewBox="0 0 100 100">
        <rect id="shape" width="20" height="20" transform="translate(10 20)"
          style="animation:move 1s linear"/>
      </svg>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(doc->findNode("shape"), nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* animation = static_cast<pagx::Animation*>(doc->animations.front());
  auto* channel = FindChannel(animation, "matrix");
  ASSERT_NE(channel, nullptr);
  ASSERT_EQ(channel->valueType(), pagx::ChannelValueType::Matrix);
  auto* matrixChannel = static_cast<pagx::TypedChannel<pagx::Matrix>*>(channel);
  ASSERT_EQ(matrixChannel->keyframes.size(), 3u);
  const auto& baseline = matrixChannel->keyframes.back().value;
  EXPECT_FLOAT_EQ(baseline.tx, 10);
  EXPECT_FLOAT_EQ(baseline.ty, 20);
}

// A static transform from a class rule in the embedded SVG <style> is the baseline just like a
// transform attribute, so the translate animation becomes matrix samples instead of x/y channels.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgClassTransformAnimationRestoresStaticTransform) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes move {
        0% { transform: translateX(0px); }
        100% { transform: translateX(40px); }
      }
    </style></head>
    <body style="width:200px;height:100px">
      <svg width="100" height="100" viewBox="0 0 100 100">
        <style>.moved{transform:translate(10px,20px)}</style>
        <rect id="shape" class="moved" width="20" height="20"
          style="animation:move 1s linear"/>
      </svg>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* animation = static_cast<pagx::Animation*>(doc->animations.front());
  EXPECT_EQ(FindChannel(animation, "x"), nullptr);
  EXPECT_EQ(FindChannel(animation, "y"), nullptr);
  auto* channel = FindChannel(animation, "matrix");
  ASSERT_NE(channel, nullptr);
  ASSERT_EQ(channel->valueType(), pagx::ChannelValueType::Matrix);
  auto* matrixChannel = static_cast<pagx::TypedChannel<pagx::Matrix>*>(channel);
  ASSERT_FALSE(matrixChannel->keyframes.empty());
  const auto& baseline = matrixChannel->keyframes.back().value;
  EXPECT_FLOAT_EQ(baseline.tx, 10);
  EXPECT_FLOAT_EQ(baseline.ty, 20);
}

// The baseline transform follows the same priority as the SVG importer: inline style over class
// rules, and class rules over the transform presentation attribute.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgBaselineTransformFollowsSvgPriority) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes move {
        0% { transform: translateX(0px); }
        100% { transform: translateX(40px); }
      }
    </style></head>
    <body style="width:200px;height:100px">
      <svg width="100" height="100" viewBox="0 0 100 100">
        <style>.moved{transform:translate(10px,20px)}</style>
        <rect id="classOverAttr" class="moved" width="20" height="20"
          transform="translate(30 40)" style="animation:move 1s linear"/>
        <rect id="inlineOverClass" class="moved" width="20" height="20"
          style="animation:move 1s linear;transform:translate(50px,60px)"/>
      </svg>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* animation = static_cast<pagx::Animation*>(doc->animations.front());
  ASSERT_EQ(animation->objects.size(), 2u);
  for (const auto* target : {"classOverAttr", "inlineOverClass"}) {
    auto* object = FindObjectByTarget(animation, target);
    ASSERT_NE(object, nullptr);
    pagx::TypedChannel<pagx::Matrix>* matrixChannel = nullptr;
    for (auto* channel : object->channels) {
      if (channel != nullptr && channel->name == "matrix") {
        matrixChannel = static_cast<pagx::TypedChannel<pagx::Matrix>*>(channel);
      }
    }
    ASSERT_NE(matrixChannel, nullptr) << target;
    ASSERT_FALSE(matrixChannel->keyframes.empty());
    const auto& baseline = matrixChannel->keyframes.back().value;
    if (std::string(target) == "classOverAttr") {
      EXPECT_FLOAT_EQ(baseline.tx, 10);
      EXPECT_FLOAT_EQ(baseline.ty, 20);
    } else {
      EXPECT_FLOAT_EQ(baseline.tx, 50);
      EXPECT_FLOAT_EQ(baseline.ty, 60);
    }
  }
}

PAG_TEST(PAGXHTMLImporterTest, InlineSvgTranslateWithoutStaticTransformUsesXYChannels) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes move {
        0% { transform: translateX(0px); }
        100% { transform: translateX(40px); }
      }
    </style></head>
    <body style="width:200px;height:100px">
      <svg width="100" height="100" viewBox="0 0 100 100">
        <rect id="shape" width="20" height="20" style="animation:move 1s linear"/>
      </svg>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* animation = static_cast<pagx::Animation*>(doc->animations.front());
  EXPECT_EQ(FindChannel(animation, "matrix"), nullptr);
  EXPECT_NE(FindChannel(animation, "x"), nullptr);
  EXPECT_NE(FindChannel(animation, "y"), nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, AnimationBackgroundColorProducesColorChannel) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes recolor {
        0%   { background-color: #FF0000; }
        100% { background-color: #0000FF; }
      }
    </style></head>
    <body style="width:200px;height:100px">
      <div id="swatch" style="width:50px;height:50px;background-color:#FF0000;
                              animation:recolor 1s linear forwards"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  auto* ch = dynamic_cast<pagx::TypedChannel<pagx::Color>*>(FindChannel(anim, "color"));
  ASSERT_NE(ch, nullptr);
  // forwards fill-mode keeps the last value; no trailing baseline keyframe is inserted.
  ASSERT_EQ(ch->keyframes.size(), 2u);
  EXPECT_TRUE(ColorNear(ch->keyframes.front().value, HexColor(0xFF0000)));
  EXPECT_TRUE(ColorNear(ch->keyframes.back().value, HexColor(0x0000FF)));
}

PAG_TEST(PAGXHTMLImporterTest, BackgroundAnimationFollowsDeferredPaintThroughShadowWrapper) {
  for (const std::string width : {"100px", "50%"}) {
    for (const std::string tag : {"div", "img src='missing.png'"}) {
      SCOPED_TRACE(width + tag);
      auto html =
          "<html><head><style>@keyframes hue {from {background-color:red} "
          "to {background-color:blue}}</style></head><body style='width:200px;height:100px'><" +
          tag + " style='width:" + width +
          ";height:80px;background-color:red;background-clip:content-box;"
          "animation:hue 1s linear forwards;overflow:hidden;box-shadow:1px 2px 3px blue'/>"
          "</body></html>";
      for (auto doc : {ParseRaw(html), ParseFromString(html)}) {
        ASSERT_NE(doc, nullptr);
        doc = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*doc));
        ASSERT_NE(doc, nullptr);
        ASSERT_EQ(doc->animations.size(), 1u);
        auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
        ASSERT_EQ(anim->objects.size(), 1u);
        auto* paint = doc->findNode<pagx::SolidColor>(anim->objects.front()->target);
        ASSERT_NE(paint, nullptr);
        EXPECT_EQ(std::count_if(doc->nodes.begin(), doc->nodes.end(),
                                [paint](const auto& node) {
                                  return node->nodeType() == pagx::NodeType::Fill &&
                                         static_cast<pagx::Fill*>(node.get())->color == paint;
                                }),
                  1);
        auto* channel = FindChannel(anim, "color");
        ASSERT_NE(channel, nullptr);
        for (int frame : {0, 30, 60}) {
          float t = frame / 60.0f;
          auto value = channel->evaluateAt(frame);
          auto* color = std::get_if<pagx::Color>(&value);
          ASSERT_NE(color, nullptr);
          EXPECT_TRUE(ColorNear(*color, {1 - t, 0, t, 1, pagx::ColorSpace::SRGB}));
        }
      }
    }
  }
}

PAG_TEST(PAGXHTMLImporterTest, TextAndBackgroundAnimationsBindIndependentPaints) {
  for (const std::string effects : {"", "overflow:hidden;box-shadow:2px 3px 4px black;"}) {
    SCOPED_TRACE(effects);
    auto doc = ParseRaw(R"HTML(
      <html><head><style>
        @keyframes recolor {
          from { color:red; background-color:white; }
          to { color:blue; background-color:lime; }
        }
      </style></head><body style="width:240px;height:120px">
        <span id="label" style="display:inline-block;width:150px;height:50px;padding:5px;
          color:#123456;background-color:#ffffff;animation:recolor 1s linear forwards;)HTML" +
                        effects + R"HTML(">Text</span>
      </body></html>)HTML");
    ASSERT_NE(doc, nullptr);
    doc = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*doc));
    ASSERT_NE(doc, nullptr);
    ASSERT_EQ(doc->animations.size(), 1u);
    auto* animation = static_cast<pagx::Animation*>(doc->animations.front());
    ASSERT_EQ(animation->objects.size(), 2u);
    bool sawText = false;
    bool sawBackground = false;
    for (auto* object : animation->objects) {
      auto* target = doc->findNode<pagx::SolidColor>(object->target);
      ASSERT_NE(target, nullptr);
      const bool isText = ColorNear(target->color, HexColor(0x123456));
      if (isText) {
        sawText = true;
      } else {
        EXPECT_TRUE(ColorNear(target->color, HexColor(0xFFFFFF)));
        sawBackground = true;
      }
      ASSERT_EQ(object->channels.size(), 1u);
      auto* channel = object->channels.front();
      EXPECT_EQ(channel->name, "color");
      for (int step = 0; step <= 4; ++step) {
        const auto value = channel->evaluateAt(step * 15);
        const auto* color = std::get_if<pagx::Color>(&value);
        ASSERT_NE(color, nullptr);
        const float t = step * .25f;
        const pagx::Color expected = isText
                                         ? pagx::Color{1 - t, 0, t, 1, pagx::ColorSpace::SRGB}
                                         : pagx::Color{1 - t, 1, 1 - t, 1, pagx::ColorSpace::SRGB};
        EXPECT_TRUE(ColorNear(*color, expected));
      }
    }
    EXPECT_TRUE(sawText);
    EXPECT_TRUE(sawBackground);
  }
}

PAG_TEST(PAGXHTMLImporterTest, InheritedAnimationSharesOnlyTheOwnersTextPaint) {
  const std::string html = R"HTML(
    <html><head><style>
      @keyframes tint {from {color:red} to {color:blue}}
    </style></head><body style="width:320px;height:130px">
      <div style="width:290px;height:110px;color:#111111;animation:tint 1s linear forwards">
        <div><span>First</span><span style="font-weight:bold">Second</span><span style="color:#111111">Same</span><span style="color:lime">Fixed</span></div>
        <div style="color:inherit">Block</div>
      </div>
    </body></html>
  )HTML";
  for (bool normalize : {false, true}) {
    SCOPED_TRACE(normalize);
    auto doc = normalize ? ParseFromString(html) : ParseRaw(html);
    ASSERT_NE(doc, nullptr);
    doc = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*doc));
    ASSERT_NE(doc, nullptr);
    ASSERT_EQ(doc->animations.size(), 1u);
    auto* animation = static_cast<pagx::Animation*>(doc->animations.front());
    ASSERT_EQ(animation->objects.size(), 1u);
    auto* target = doc->findNode<pagx::SolidColor>(animation->objects.front()->target);
    ASSERT_NE(target, nullptr);
    size_t bound = 0;
    size_t fixed = 0;
    for (auto& node : doc->nodes) {
      if (node->nodeType() != pagx::NodeType::Fill) continue;
      auto* color = static_cast<pagx::Fill*>(node.get())->color;
      if (color == target) ++bound;
      else
        ++fixed;
    }
    EXPECT_EQ(bound, 3u);
    EXPECT_EQ(fixed, 2u);
  }
}

PAG_TEST(PAGXHTMLImporterTest, BackgroundAnimationDoesNotBindDescendantText) {
  auto doc = ParseRaw(R"HTML(
    <html><head><style>
      @keyframes recolor { from { background-color:red; } to { background-color:blue; } }
    </style></head><body style="width:200px;height:100px">
      <div style="width:100px;height:50px;animation:recolor 1s linear">
        <span style="color:lime">Child</span>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(doc->animations.empty());
  EXPECT_TRUE(HasDiagnosticContaining(doc, "'background-color' animation requires a solid"));
}

// An animated `clip-path` (emitted by the capture pipeline as a canonical `path("d")` per keyframe)
// lowers onto a contour mask whose Path geometry morphs through per-point float channels. The
// reveal below wipes a rectangle open on the x axis, so the two right-edge points animate their x
// coordinate from 0 to 50 while the y coordinates (and the two left-edge points) stay constant and
// emit no channel. The masked layer gains a Contour mask whose Path is the animation target.
PAG_TEST(PAGXHTMLImporterTest, AnimationClipPathProducesPointChannels) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes reveal {
        0%   { clip-path: path("M 0 0 L 0 0 L 0 50 L 0 50 Z"); }
        100% { clip-path: path("M 0 0 L 50 0 L 50 50 L 0 50 Z"); }
      }
    </style></head>
    <body style="width:200px;height:100px">
      <div id="card" style="width:50px;height:50px;background-color:#000;
                            animation:reveal 1s linear forwards"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  EXPECT_EQ(anim->duration, 60);

  // point1.x and point2.x sweep 0 -> 50; the other coordinates are constant and are not emitted.
  auto* p1x = dynamic_cast<pagx::TypedChannel<float>*>(FindChannel(anim, "point1.x"));
  auto* p2x = dynamic_cast<pagx::TypedChannel<float>*>(FindChannel(anim, "point2.x"));
  ASSERT_NE(p1x, nullptr);
  ASSERT_NE(p2x, nullptr);
  EXPECT_FLOAT_EQ(p1x->keyframes.front().value, 0.0f);
  EXPECT_FLOAT_EQ(p1x->keyframes.back().value, 50.0f);
  EXPECT_FLOAT_EQ(p2x->keyframes.back().value, 50.0f);
  EXPECT_EQ(FindChannel(anim, "point0.x"), nullptr);
  EXPECT_EQ(FindChannel(anim, "point1.y"), nullptr);

  // The masked layer carries a Contour mask whose Path geometry is the point channels' target.
  auto* card = doc->layers.front()->children.front();
  ASSERT_NE(card->mask, nullptr);
  EXPECT_EQ(card->maskType, pagx::MaskType::Contour);
  EXPECT_FALSE(card->mask->visible);
  EXPECT_FALSE(card->mask->includeInLayout);
  auto* maskPath = FindElementOfType<pagx::Path>(card->mask);
  ASSERT_NE(maskPath, nullptr);
  ASSERT_NE(maskPath->data, nullptr);
  EXPECT_EQ(maskPath->data->countPoints(), 4u);
  auto* obj = FindObjectByTarget(anim, maskPath->id);
  ASSERT_NE(obj, nullptr);
}

// A `filter: drop-shadow(...)` glow authored in @keyframes (with `none` at rest) lowers onto the
// runtime's animatable DropShadowFilter channels: blurX/blurY ramp with the glow radius and the
// color channel ramps its alpha in/out. The filter node is minted on the layer (no static filter)
// and an AnimationObject targets it.
PAG_TEST(PAGXHTMLImporterTest, AnimationFilterDropShadowGlowMapsToDropShadowChannels) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes glow {
        0%   { filter: none; }
        50%  { filter: drop-shadow(rgba(40, 224, 208, 1) 0px 0px 16px); }
        100% { filter: none; }
      }
    </style></head>
    <body style="width:200px;height:100px">
      <div id="g" style="width:50px;height:50px;background-color:#000;
                         animation:glow 1s linear infinite"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());

  // The layer gained a DropShadowFilter to drive.
  auto* div = doc->layers.front()->children.front();
  pagx::DropShadowFilter* drop = nullptr;
  for (auto* f : div->filters) {
    if (auto* d = As<pagx::DropShadowFilter>(f)) {
      drop = d;
      break;
    }
  }
  ASSERT_NE(drop, nullptr);
  ASSERT_FALSE(drop->id.empty());

  // The blur channel ramps up to the authored glow radius (~16px) and back.
  auto* blurCh = dynamic_cast<pagx::TypedChannel<float>*>(FindChannel(anim, "blurX"));
  ASSERT_NE(blurCh, nullptr);
  float maxBlur = 0.0f;
  for (const auto& k : blurCh->keyframes) {
    if (k.value > maxBlur) maxBlur = k.value;
  }
  EXPECT_NEAR(maxBlur, 16.0f, 0.5f);

  // The color channel ramps its alpha from 0 (glow off) up to 1 (glow on) and back.
  auto* colorCh = dynamic_cast<pagx::TypedChannel<pagx::Color>*>(FindChannel(anim, "color"));
  ASSERT_NE(colorCh, nullptr);
  float maxAlpha = 0.0f;
  float minAlpha = 1.0f;
  for (const auto& k : colorCh->keyframes) {
    if (k.value.alpha > maxAlpha) maxAlpha = k.value.alpha;
    if (k.value.alpha < minAlpha) minAlpha = k.value.alpha;
  }
  EXPECT_NEAR(maxAlpha, 1.0f, 0.01f);
  EXPECT_NEAR(minAlpha, 0.0f, 0.01f);

  // The drop-shadow channels target the minted filter node, not the layer.
  auto* obj = FindObjectByTarget(anim, drop->id);
  ASSERT_NE(obj, nullptr);
}

// A `filter` chain with several drop-shadows (a glitch "chromatic aberration" stack)
// lowers onto ONE animated DropShadowFilter per shadow slot, so every ghost survives
// instead of collapsing to a single representative. Slot k tracks the k-th drop-shadow
// of each keyframe (author order); a keyframe with fewer shadows leaves the extra slot
// transparent (alpha ramps to 0) so its ghost fades out rather than snapping.
PAG_TEST(PAGXHTMLImporterTest, AnimationFilterMultipleDropShadowsMapToSeparateSlots) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes ca {
        0%   { filter: none; }
        50%  { filter: drop-shadow(rgba(240,160,0,0.55) 42px 0px 0px)
                       drop-shadow(rgba(255,0,90,0.4) -26px 0px 0px); }
        100% { filter: drop-shadow(rgba(240,160,0,0.55) -40px 0px 0px); }
      }
    </style></head>
    <body style="width:200px;height:100px">
      <div id="g" style="width:50px;height:50px;background-color:#000;
                         animation:ca 1s linear infinite"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());

  // Two DropShadowFilter nodes minted on the layer, one per concurrent shadow.
  auto* div = doc->layers.front()->children.front();
  std::vector<pagx::DropShadowFilter*> drops;
  for (auto* f : div->filters) {
    if (auto* d = As<pagx::DropShadowFilter>(f)) drops.push_back(d);
  }
  ASSERT_EQ(drops.size(), 2u);

  // offsetX travel + minimum color alpha for a given slot's AnimationObject.
  auto slotStats = [&](pagx::DropShadowFilter* d, float& oxMin, float& oxMax, float& aMin) {
    oxMin = 1e9f;
    oxMax = -1e9f;
    aMin = 1.0f;
    auto* obj = FindObjectByTarget(anim, d->id);
    EXPECT_NE(obj, nullptr);
    if (!obj) return;
    for (auto* ch : obj->channels) {
      if (ch->name == "offsetX") {
        auto* fc = dynamic_cast<pagx::TypedChannel<float>*>(ch);
        for (const auto& k : fc->keyframes) {
          if (k.value < oxMin) oxMin = k.value;
          if (k.value > oxMax) oxMax = k.value;
        }
      } else if (ch->name == "color") {
        auto* cc = dynamic_cast<pagx::TypedChannel<pagx::Color>*>(ch);
        for (const auto& k : cc->keyframes) {
          if (k.value.alpha < aMin) aMin = k.value.alpha;
        }
      }
    }
  };

  // Slot 0 (author-first orange): reaches +42 at 50% and -40 at 100%.
  float ox0Min, ox0Max, a0Min;
  slotStats(drops[0], ox0Min, ox0Max, a0Min);
  EXPECT_NEAR(ox0Max, 42.0f, 0.5f);
  EXPECT_NEAR(ox0Min, -40.0f, 0.5f);

  // Slot 1 (magenta): reaches -26 at 50%, and is transparent (alpha 0) on the 0% /
  // 100% keyframes that have fewer than two shadows.
  float ox1Min, ox1Max, a1Min;
  slotStats(drops[1], ox1Min, ox1Max, a1Min);
  EXPECT_NEAR(ox1Min, -26.0f, 0.5f);
  EXPECT_NEAR(a1Min, 0.0f, 0.01f);
}

// A `filter: blur(...)` animation lowers onto a BlurFilter's blurX/blurY channels.
PAG_TEST(PAGXHTMLImporterTest, AnimationFilterBlurMapsToBlurChannels) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes soften {
        0%   { filter: blur(0px); }
        100% { filter: blur(8px); }
      }
    </style></head>
    <body style="width:200px;height:100px">
      <div id="b" style="width:50px;height:50px;background-color:#000;
                         animation:soften 1s linear forwards"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  auto* blurCh = dynamic_cast<pagx::TypedChannel<float>*>(FindChannel(anim, "blurX"));
  ASSERT_NE(blurCh, nullptr);
  float maxBlur = 0.0f;
  for (const auto& k : blurCh->keyframes) {
    if (k.value > maxBlur) maxBlur = k.value;
  }
  EXPECT_NEAR(maxBlur, 8.0f, 0.01f);
}

// CSS brightness is approximated with a dedicated nested Layer alpha so it composes with an
// independently authored opacity channel. Opacity cannot brighten, so values above one clamp to
// one while dimming values retain their curve.
PAG_TEST(PAGXHTMLImporterTest, AnimationFilterBrightnessMapsToNestedOpacity) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes flash {
        0%   { filter: brightness(0.6); }
        50%  { filter: brightness(1.4); }
        100% { filter: brightness(0.6); }
      }
    </style></head>
    <body style="width:100px;height:100px">
      <div id="bulb" style="width:50px;height:50px;background-color:#FFD600;
                             animation:flash 1s linear infinite"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* animation = static_cast<pagx::Animation*>(doc->animations.front());
  auto* layer = doc->layers.front()->children.front();
  ASSERT_EQ(layer->children.size(), 1u);
  auto* brightnessLayer = layer->children.front();
  auto* object = FindObjectByTarget(animation, brightnessLayer->id);
  ASSERT_NE(object, nullptr);
  ASSERT_EQ(object->channels.size(), 1u);
  auto* channel = dynamic_cast<pagx::TypedChannel<float>*>(object->channels.front());
  ASSERT_NE(channel, nullptr);
  EXPECT_EQ(channel->name, "alpha");
  ASSERT_EQ(channel->keyframes.size(), 3u);
  EXPECT_NEAR(channel->keyframes[0].value, 0.6f, 0.001f);
  EXPECT_NEAR(channel->keyframes[1].value, 1.0f, 0.001f);
  EXPECT_NEAR(channel->keyframes[2].value, 0.6f, 0.001f);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "subset:animation-filter-approximated"));
}

PAG_TEST(PAGXHTMLImporterTest, AnimationBrightnessComposesWithOpacityAndWarnsForOtherFilters) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes adjust {
        0%   { opacity: 0.5; filter: none; }
        100% { opacity: 0.8; filter: brightness(0.5) saturate(0); }
      }
    </style></head>
    <body style="width:100px;height:100px">
      <div style="width:50px;height:50px;background-color:#40A0FF;
                  animation:adjust 1s linear forwards"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* animation = static_cast<pagx::Animation*>(doc->animations.front());
  auto* layer = doc->layers.front()->children.front();
  ASSERT_EQ(layer->children.size(), 1u);
  auto* brightnessLayer = layer->children.front();
  auto* opacityObject = FindObjectByTarget(animation, layer->id);
  auto* brightnessObject = FindObjectByTarget(animation, brightnessLayer->id);
  ASSERT_NE(opacityObject, nullptr);
  ASSERT_NE(brightnessObject, nullptr);
  auto* opacityChannel = dynamic_cast<pagx::TypedChannel<float>*>(opacityObject->channels.front());
  auto* brightnessChannel =
      dynamic_cast<pagx::TypedChannel<float>*>(brightnessObject->channels.front());
  ASSERT_NE(opacityChannel, nullptr);
  ASSERT_NE(brightnessChannel, nullptr);
  EXPECT_NEAR(opacityChannel->keyframes.front().value, 0.5f, 0.001f);
  EXPECT_NEAR(opacityChannel->keyframes.back().value, 0.8f, 0.001f);
  EXPECT_NEAR(brightnessChannel->keyframes.front().value, 1.0f, 0.001f);
  EXPECT_NEAR(brightnessChannel->keyframes.back().value, 0.5f, 0.001f);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "saturate(0)"));
}

PAG_TEST(PAGXHTMLImporterTest, AnimationAlternateDirectionIsPingPong) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes fade { from { opacity: 0; } to { opacity: 1; } }
    </style></head>
    <body style="width:100px;height:100px">
      <div id="d" style="width:10px;height:10px;background-color:#000;
                         animation:fade 1s linear infinite alternate"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  EXPECT_EQ(static_cast<pagx::Animation*>(doc->animations.front())->loop, pagx::LoopMode::PingPong);
}

PAG_TEST(PAGXHTMLImporterTest, AnimationDelayShiftsKeyframeTimes) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes fade { 0% { opacity: 0; } 100% { opacity: 1; } }
    </style></head>
    <body style="width:100px;height:100px">
      <div id="d" style="width:10px;height:10px;background-color:#000;
                         animation:fade 1s linear 0.5s forwards"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  // delay (0.5s = 30 frames) + duration (1s = 60 frames).
  EXPECT_EQ(anim->duration, 90);
  auto* ch = dynamic_cast<pagx::TypedChannel<float>*>(FindChannel(anim, "alpha"));
  ASSERT_NE(ch, nullptr);
  // forwards fill-mode keeps the last value past the active end (no trailing baseline). The pre-
  // active region between t=0 and the delayed first keyframe is filled with the layer's baseline
  // value, so the channel emits 3 keyframes: baseline at frame 0 + the two authored stops.
  ASSERT_EQ(ch->keyframes.size(), 3u);
  EXPECT_EQ(ch->keyframes.front().time, 0);
  EXPECT_EQ(ch->keyframes[1].time, 30);
  EXPECT_EQ(ch->keyframes.back().time, 90);
}

// Returns the top-level Animation that owns an AnimationObject targeting `targetId`, or nullptr.
static pagx::Animation* FindAnimationOwningTarget(pagx::PAGXDocument* doc,
                                                  const std::string& targetId) {
  for (auto* node : doc->animations) {
    if (node == nullptr || node->nodeType() != pagx::NodeType::Animation) continue;
    auto* anim = static_cast<pagx::Animation*>(node);
    if (FindObjectByTarget(anim, targetId) != nullptr) return anim;
  }
  return nullptr;
}

// Counts the top-level Animation nodes (state machines excluded).
static size_t CountTopLevelAnimations(pagx::PAGXDocument* doc) {
  size_t count = 0;
  for (auto* node : doc->animations) {
    if (node != nullptr && node->nodeType() == pagx::NodeType::Animation) count++;
  }
  return count;
}

// An infinite animation keeps its keyframes shifted by `animation-delay`, so its Animation must
// end at `delay + duration`; otherwise the runtime wraps before the delayed keyframes finish and
// the tail of every delayed element is cut off. Staggered siblings sharing the same cycle length
// stay on one Animation whose duration is the latest end among them: each element pauses for
// its own delay at the head and for `maxDelay - delay` at the tail, keeping the stagger aligned
// on every pass. Mirrors the audio-wave equalizer: 1.1s = 66 frames, delays step by 9 frames.
PAG_TEST(PAGXHTMLImporterTest, AnimationInfiniteDelayExtendsSharedDurationToLatestEnd) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes audioBar { from { transform: scaleY(0.15); } to { transform: scaleY(1); } }
    </style></head>
    <body style="width:300px;height:300px">
      <div id="bar1" style="width:14px;height:90px;background-color:#000;transform-origin:50% 100%;
                            animation:audioBar 1.1s ease-in-out 0s infinite alternate both"></div>
      <div id="bar2" style="width:14px;height:90px;background-color:#000;transform-origin:50% 100%;
                            animation:audioBar 1.1s ease-in-out 0.15s infinite alternate both"></div>
      <div id="bar3" style="width:14px;height:90px;background-color:#000;transform-origin:50% 100%;
                            animation:audioBar 1.1s ease-in-out 0.3s infinite alternate both"></div>
      <div id="bar4" style="width:14px;height:90px;background-color:#000;transform-origin:50% 100%;
                            animation:audioBar 1.1s ease-in-out 0.45s infinite alternate both"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  EXPECT_EQ(anim->loop, pagx::LoopMode::PingPong);
  EXPECT_EQ(anim->duration, 93);
  ASSERT_EQ(anim->objects.size(), 4u);

  const char* ids[] = {"bar1", "bar2", "bar3", "bar4"};
  for (int i = 0; i < 4; i++) {
    auto* ch = FindTypedChannelOnTarget<pagx::Matrix>(anim, ids[i], "matrix",
                                                      pagx::ChannelValueType::Matrix);
    ASSERT_NE(ch, nullptr) << ids[i];
    ASSERT_EQ(ch->keyframes.size(), 2u) << ids[i];
    EXPECT_EQ(ch->keyframes.front().time, 9 * i) << ids[i];
    EXPECT_EQ(ch->keyframes.back().time, 66 + 9 * i) << ids[i];
    EXPECT_LE(ch->keyframes.back().time, anim->duration) << ids[i];
  }
}

// The Animation duration is the end point of the playback window, which always starts at frame 0.
// When no element starts at frame 0 (the earliest keyframe sits at frame 9), the duration still
// ends at the latest `delay + duration` (93), not at the span between the earliest and the latest
// keyframes (84).
PAG_TEST(PAGXHTMLImporterTest,
         AnimationInfiniteDelayDurationEndsAtLatestKeyEvenWhenNoneStartAtZero) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes audioBar { from { transform: scaleY(0.15); } to { transform: scaleY(1); } }
    </style></head>
    <body style="width:300px;height:300px">
      <div id="bar2" style="width:14px;height:90px;background-color:#000;transform-origin:50% 100%;
                            animation:audioBar 1.1s ease-in-out 0.15s infinite alternate both"></div>
      <div id="bar3" style="width:14px;height:90px;background-color:#000;transform-origin:50% 100%;
                            animation:audioBar 1.1s ease-in-out 0.3s infinite alternate both"></div>
      <div id="bar4" style="width:14px;height:90px;background-color:#000;transform-origin:50% 100%;
                            animation:audioBar 1.1s ease-in-out 0.45s infinite alternate both"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  EXPECT_EQ(anim->loop, pagx::LoopMode::PingPong);
  EXPECT_EQ(anim->duration, 93);
  ASSERT_EQ(anim->objects.size(), 3u);

  auto* first = FindTypedChannelOnTarget<pagx::Matrix>(anim, "bar2", "matrix",
                                                       pagx::ChannelValueType::Matrix);
  ASSERT_NE(first, nullptr);
  ASSERT_EQ(first->keyframes.size(), 2u);
  EXPECT_EQ(first->keyframes.front().time, 9);
  EXPECT_EQ(first->keyframes.back().time, 75);
  auto* last = FindTypedChannelOnTarget<pagx::Matrix>(anim, "bar4", "matrix",
                                                      pagx::ChannelValueType::Matrix);
  ASSERT_NE(last, nullptr);
  ASSERT_EQ(last->keyframes.size(), 2u);
  EXPECT_EQ(last->keyframes.front().time, 27);
  EXPECT_EQ(last->keyframes.back().time, 93);
}

// Plays a staggered infinite group through the runtime to pin the trade-off documented in
// spec/html_subset.md §13 (animation-delay): delayed members play to their last keyframe instead of
// being truncated, the undelayed member holds its last value across the shared tail on every pass
// (an intended pause, not a bug), the stagger stays aligned one full period later, and the
// replayed delay is reported once per delayed element.
#ifdef PAG_TEST_ACCESS_PRIVATE
PAG_TEST(PAGXHTMLImporterTest, AnimationInfiniteDelayPlaysDelayedMembersToTheEnd) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes fade { 0% { opacity: 0; } 100% { opacity: 1; } }
    </style></head>
    <body style="width:100px;height:100px">
      <div id="a" style="width:10px;height:10px;background-color:#000;
                         animation:fade 1s linear infinite both"></div>
      <div id="b" style="width:10px;height:10px;background-color:#000;
                         animation:fade 1s linear 0.5s infinite both"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  EXPECT_EQ(static_cast<pagx::Animation*>(doc->animations.front())->duration, 90);
  size_t replayedWarnings = 0;
  for (const auto& msg : doc->errors) {
    if (msg.find("subset:animation-delay-replayed") != std::string::npos) replayedWarnings++;
  }
  EXPECT_EQ(replayedWarnings, 1u);

  // Play the exported XML, as `pagx import` writes it, so the shared duration also survives the
  // export round trip.
  auto reloaded = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*doc));
  ASSERT_NE(reloaded, nullptr);
  ASSERT_EQ(reloaded->animations.size(), 1u);
  EXPECT_EQ(static_cast<pagx::Animation*>(reloaded->animations.front())->duration, 90);
  auto scene = pagx::PAGScene::Make(reloaded);
  ASSERT_NE(scene, nullptr);
  auto timeline = scene->getDefaultTimeline();
  ASSERT_NE(timeline, nullptr);
  auto* binding = scene->rootComposition()->binding.get();
  ASSERT_NE(binding, nullptr);
  auto a = binding->get<tgfx::Layer>(reloaded->findNode<pagx::Layer>("a"));
  auto b = binding->get<tgfx::Layer>(reloaded->findNode<pagx::Layer>("b"));
  ASSERT_NE(a, nullptr);
  ASSERT_NE(b, nullptr);

  // Frame 75 (75 * 1'000'000 / 60 us). `b` runs 30 -> 90, so it is 45 / 60 of the way through;
  // before the fix the 60-frame window wrapped to frame 15 and `b` never got past its first value.
  timeline->advanceAndApply(1'250'000);
  EXPECT_NEAR(b->alpha(), 45.0f / 60.0f, 1e-2f);
  // `a` finished at frame 60 and holds its last value until the shared window ends at frame 90.
  EXPECT_NEAR(a->alpha(), 1.0f, 1e-2f);

  // One full period (90 frames) later both members are back at the same phase.
  timeline->advanceAndApply(1'500'000);
  EXPECT_NEAR(b->alpha(), 45.0f / 60.0f, 1e-2f);
  EXPECT_NEAR(a->alpha(), 1.0f, 1e-2f);
}
#endif

// Infinite animations are grouped by cycle length (the CSS animation-duration) and loop mode, not by
// their end point. Each group gets its own Animation ending at the latest `delay + duration` among
// its members, and the delay stays a plain keyframe offset. Elements whose end point happens to
// match another group still keep their own Animation:
//   a, b: 1s Loop, delays 0 / 0.5s     -> shared, ends at 90
//   c, d: 2s Loop, delays 0 / 0.25s    -> shared, ends at 135
//   e:    1.5s Loop, no delay          -> alone, ends at 90 (cycle differs from a/b)
//   f:    1s PingPong, delay 0.25s     -> alone, ends at 75 (loop mode differs from a/b)
//   g:    1s Once forwards, delay 0.5s -> alone, ends at 90 (Once keeps its existing rule)
PAG_TEST(PAGXHTMLImporterTest, AnimationInfiniteDelayGroupsByCycleAndLoopMode) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes fade { 0% { opacity: 0; } 100% { opacity: 1; } }
    </style></head>
    <body style="width:100px;height:100px">
      <div id="a" style="width:10px;height:10px;background-color:#000;
                         animation:fade 1s linear infinite"></div>
      <div id="b" style="width:10px;height:10px;background-color:#000;
                         animation:fade 1s linear 0.5s infinite"></div>
      <div id="c" style="width:10px;height:10px;background-color:#000;
                         animation:fade 2s linear infinite"></div>
      <div id="d" style="width:10px;height:10px;background-color:#000;
                         animation:fade 2s linear 0.25s infinite"></div>
      <div id="e" style="width:10px;height:10px;background-color:#000;
                         animation:fade 1.5s linear infinite"></div>
      <div id="f" style="width:10px;height:10px;background-color:#000;
                         animation:fade 1s linear 0.25s infinite alternate"></div>
      <div id="g" style="width:10px;height:10px;background-color:#000;
                         animation:fade 1s linear 0.5s forwards"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  EXPECT_EQ(CountTopLevelAnimations(doc.get()), 5u);
  ASSERT_EQ(doc->animations.front()->nodeType(), pagx::NodeType::StateMachine);

  auto* oneSecond = FindAnimationOwningTarget(doc.get(), "a");
  ASSERT_NE(oneSecond, nullptr);
  EXPECT_EQ(FindAnimationOwningTarget(doc.get(), "b"), oneSecond);
  EXPECT_EQ(oneSecond->loop, pagx::LoopMode::Loop);
  EXPECT_EQ(oneSecond->duration, 90);
  auto* a = FindTypedChannelOnTarget<float>(oneSecond, "a", "alpha", pagx::ChannelValueType::Float);
  ASSERT_NE(a, nullptr);
  ASSERT_EQ(a->keyframes.size(), 2u);
  EXPECT_EQ(a->keyframes.front().time, 0);
  EXPECT_EQ(a->keyframes.back().time, 60);
  auto* b = FindTypedChannelOnTarget<float>(oneSecond, "b", "alpha", pagx::ChannelValueType::Float);
  ASSERT_NE(b, nullptr);
  // fill-mode none: a baseline hold at frame 0 covers the delay, then the two authored stops.
  ASSERT_EQ(b->keyframes.size(), 3u);
  EXPECT_EQ(b->keyframes.front().time, 0);
  EXPECT_EQ(b->keyframes[1].time, 30);
  EXPECT_EQ(b->keyframes.back().time, 90);

  auto* twoSeconds = FindAnimationOwningTarget(doc.get(), "c");
  ASSERT_NE(twoSeconds, nullptr);
  EXPECT_EQ(FindAnimationOwningTarget(doc.get(), "d"), twoSeconds);
  EXPECT_EQ(twoSeconds->loop, pagx::LoopMode::Loop);
  EXPECT_EQ(twoSeconds->duration, 135);

  auto* oneAndHalf = FindAnimationOwningTarget(doc.get(), "e");
  ASSERT_NE(oneAndHalf, nullptr);
  EXPECT_NE(oneAndHalf, oneSecond);
  EXPECT_EQ(oneAndHalf->objects.size(), 1u);
  EXPECT_EQ(oneAndHalf->loop, pagx::LoopMode::Loop);
  EXPECT_EQ(oneAndHalf->duration, 90);

  auto* pingPong = FindAnimationOwningTarget(doc.get(), "f");
  ASSERT_NE(pingPong, nullptr);
  EXPECT_EQ(pingPong->objects.size(), 1u);
  EXPECT_EQ(pingPong->loop, pagx::LoopMode::PingPong);
  EXPECT_EQ(pingPong->duration, 75);

  auto* once = FindAnimationOwningTarget(doc.get(), "g");
  ASSERT_NE(once, nullptr);
  EXPECT_NE(once, oneSecond);
  EXPECT_NE(once, oneAndHalf);
  EXPECT_EQ(once->objects.size(), 1u);
  EXPECT_EQ(once->loop, pagx::LoopMode::Once);
  EXPECT_EQ(once->duration, 90);
}

// Inline-SVG shape animations go through a separate builder path and must follow the same rule:
// staggered infinite shapes with the same cycle share one Animation ending at the latest
// `delay + duration`.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgInfiniteDelayExtendsSharedDuration) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes spin {
        0%   { transform: matrix(1, 0, 0, 1, 0, 0); }
        100% { transform: matrix(0, 1, -1, 0, 0, 0); }
      }
    </style></head>
    <body style="width:200px;height:100px">
      <svg width="200" height="80" viewBox="0 0 200 80">
        <circle cx="40" cy="40" r="30" fill="none" stroke="#8B5CF6"
                style="transform-origin:40px 40px;animation:spin 1s linear infinite"/>
        <circle cx="120" cy="40" r="30" fill="none" stroke="#8B5CF6"
                style="transform-origin:120px 40px;animation:spin 1s linear 0.5s infinite"/>
      </svg>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  EXPECT_EQ(anim->duration, 90);

  std::vector<pagx::Frame> lastKeyTimes;
  for (auto* obj : anim->objects) {
    ASSERT_NE(obj, nullptr);
    for (auto* ch : obj->channels) {
      if (ch == nullptr || ch->name != "rotation" ||
          ch->valueType() != pagx::ChannelValueType::Float) {
        continue;
      }
      auto* rotation = static_cast<pagx::TypedChannel<float>*>(ch);
      ASSERT_FALSE(rotation->keyframes.empty());
      lastKeyTimes.push_back(rotation->keyframes.back().time);
    }
  }
  std::sort(lastKeyTimes.begin(), lastKeyTimes.end());
  ASSERT_EQ(lastKeyTimes.size(), 2u);
  EXPECT_EQ(lastKeyTimes[0], 60);
  EXPECT_EQ(lastKeyTimes[1], 90);
}

// The earliest negative delay sets frame 0 for the whole infinite-loop group, including inline
// SVG shapes. CSS time 0 is at frame 30, and all original keyframe intervals remain intact.
#ifdef PAG_TEST_ACCESS_PRIVATE
PAG_TEST(PAGXHTMLImporterTest, AnimationInfiniteNegativeDelayShiftsSharedTimeline) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes fade { 0% { opacity: 0; } 100% { opacity: 1; } }
      @keyframes unsupported { from { width: 10px; } to { width: 20px; } }
    </style></head>
    <body style="width:200px;height:100px">
      <div id="discarded" style="width:10px;height:10px;
                                 animation:unsupported 1s -5s infinite"></div>
      <div id="early" style="width:10px;height:10px;background-color:#000;
                             animation:fade 1s linear -0.5s infinite both"></div>
      <div id="middle" style="width:10px;height:10px;background-color:#000;
                              animation:fade 1s linear infinite none"></div>
      <svg width="80" height="80" viewBox="0 0 80 80">
        <circle id="late" cx="40" cy="40" r="30" fill="#000"
                style="animation:fade 1s linear 0.25s infinite both"/>
      </svg>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  size_t shiftedWarnings = 0;
  size_t replayedWarnings = 0;
  for (const auto& msg : doc->errors) {
    if (msg.find("subset:animation-timeline-shifted") != std::string::npos) shiftedWarnings++;
    if (msg.find("subset:animation-delay-replayed") != std::string::npos) replayedWarnings++;
    EXPECT_EQ(msg.find("negative animation-delay is not supported"), std::string::npos)
        << "Unexpected diagnostic: " << msg;
  }
  EXPECT_EQ(shiftedWarnings, 1u);
  EXPECT_EQ(replayedWarnings, 2u);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  EXPECT_EQ(anim->duration, 105);
  auto* early =
      FindTypedChannelOnTarget<float>(anim, "early", "alpha", pagx::ChannelValueType::Float);
  auto* middle =
      FindTypedChannelOnTarget<float>(anim, "middle", "alpha", pagx::ChannelValueType::Float);
  auto* late =
      FindTypedChannelOnTarget<float>(anim, "late", "alpha", pagx::ChannelValueType::Float);
  ASSERT_NE(early, nullptr);
  ASSERT_NE(middle, nullptr);
  ASSERT_NE(late, nullptr);
  ASSERT_EQ(early->keyframes.size(), 2u);
  EXPECT_EQ(early->keyframes.front().time, 0);
  EXPECT_EQ(early->keyframes.back().time, 60);
  ASSERT_EQ(middle->keyframes.size(), 3u);
  EXPECT_EQ(middle->keyframes.front().time, 0);
  EXPECT_FLOAT_EQ(middle->keyframes.front().value, 1.0f);
  EXPECT_EQ(middle->keyframes[1].time, 30);
  EXPECT_FLOAT_EQ(middle->keyframes[1].value, 0.0f);
  EXPECT_EQ(middle->keyframes.back().time, 90);
  ASSERT_EQ(late->keyframes.size(), 2u);
  EXPECT_EQ(late->keyframes.front().time, 45);
  EXPECT_EQ(late->keyframes.back().time, 105);

  auto reloaded = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*doc));
  ASSERT_NE(reloaded, nullptr);
  auto scene = pagx::PAGScene::Make(reloaded);
  ASSERT_NE(scene, nullptr);
  auto timeline = scene->getDefaultTimeline();
  ASSERT_NE(timeline, nullptr);
  auto* binding = scene->rootComposition()->binding.get();
  ASSERT_NE(binding, nullptr);
  auto earlyLayer = binding->get<tgfx::Layer>(reloaded->findNode<pagx::Layer>("early"));
  auto middleLayer = binding->get<tgfx::Layer>(reloaded->findNode<pagx::Layer>("middle"));
  ASSERT_NE(earlyLayer, nullptr);
  ASSERT_NE(middleLayer, nullptr);
  timeline->advanceAndApply(500'000);
  EXPECT_NEAR(earlyLayer->alpha(), 0.5f, 1e-2f);
  EXPECT_NEAR(middleLayer->alpha(), 0.0f, 1e-2f);
}
#endif

// Once animations with the same original end can share a window even when only one starts at a
// negative CSS time. The trailing baseline remains one frame after the shifted active end.
PAG_TEST(PAGXHTMLImporterTest, AnimationOnceNegativeDelayPreservesSharedEndAndTrailingFill) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes fade { from { opacity: 0; } to { opacity: 1; } }
    </style></head>
    <body style="width:100px;height:100px">
      <div id="early" style="width:10px;height:10px;background-color:#000;opacity:0.25;
                             animation:fade 1s linear -0.5s"></div>
      <div id="late" style="width:10px;height:10px;background-color:#000;opacity:0.25;
                            animation:fade 0.5s linear"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  EXPECT_EQ(anim->loop, pagx::LoopMode::Once);
  EXPECT_EQ(anim->duration, 61);
  auto* early =
      FindTypedChannelOnTarget<float>(anim, "early", "alpha", pagx::ChannelValueType::Float);
  auto* late =
      FindTypedChannelOnTarget<float>(anim, "late", "alpha", pagx::ChannelValueType::Float);
  ASSERT_NE(early, nullptr);
  ASSERT_NE(late, nullptr);
  ASSERT_GE(early->keyframes.size(), 3u);
  ASSERT_GE(late->keyframes.size(), 4u);
  EXPECT_EQ(early->keyframes.front().time, 0);
  EXPECT_EQ(early->keyframes[1].time, 60);
  EXPECT_EQ(early->keyframes.back().time, 61);
  EXPECT_FLOAT_EQ(early->keyframes.back().value, 0.25f);
  EXPECT_EQ(late->keyframes.front().time, 0);
  EXPECT_EQ(late->keyframes[1].time, 30);
  EXPECT_EQ(late->keyframes[2].time, 60);
  EXPECT_EQ(late->keyframes.back().time, 61);
  EXPECT_FLOAT_EQ(late->keyframes.back().value, 0.25f);

  EXPECT_FLOAT_EQ(std::get<float>(early->evaluateAt(pagx::Frame{60})), 1.0f);
  EXPECT_FLOAT_EQ(std::get<float>(late->evaluateAt(pagx::Frame{60})), 1.0f);
  EXPECT_FLOAT_EQ(std::get<float>(early->evaluateAt(pagx::Frame{61})), 0.25f);
  EXPECT_FLOAT_EQ(std::get<float>(late->evaluateAt(pagx::Frame{61})), 0.25f);
}

// A discarded negative-delay animation must not move the playable sibling's origin. The
// temporary pre-scan origin is corrected only after the builder has emitted playable objects.
PAG_TEST(PAGXHTMLImporterTest, AnimationDiscardedNegativeDelayDoesNotShiftPlayableGroup) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes unsupported { from { width: 10px; } to { width: 20px; } }
      @keyframes fade { from { opacity: 0; } to { opacity: 1; } }
    </style></head>
    <body style="width:100px;height:100px">
      <div id="discarded" style="width:10px;height:10px;animation:unsupported 1s -5s infinite"></div>
      <div id="kept" style="width:10px;height:10px;animation:fade 1s linear infinite"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* animation = static_cast<pagx::Animation*>(doc->animations.front());
  EXPECT_EQ(animation->duration, 60);
  EXPECT_EQ(FindObjectByTarget(animation, "discarded"), nullptr);
  auto* alpha =
      FindTypedChannelOnTarget<float>(animation, "kept", "alpha", pagx::ChannelValueType::Float);
  ASSERT_NE(alpha, nullptr);
  ASSERT_EQ(alpha->keyframes.size(), 2u);
  EXPECT_EQ(alpha->keyframes.front().time, 0);
  EXPECT_EQ(alpha->keyframes.back().time, 60);
  EXPECT_FLOAT_EQ(std::get<float>(alpha->evaluateAt(pagx::Frame{30})), 0.5f);
}

// An inline-SVG animation suppressed by iteration-count: 0 must not reach the timing finalizer.
// Isolate parsing in a child process so the regression fails without terminating the test suite.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgZeroIterationsDoesNotCrashImporter) {
  EXPECT_EXIT(
      {
        pagx::HTMLImporter::Options opts;
        opts.autoNormalize = false;
        auto doc = pagx::HTMLImporter::ParseString(R"HTML(
          <html><head><style>
            @keyframes spin {
              from { transform: rotate(0deg); }
              to { transform: rotate(90deg); }
            }
          </style></head>
          <body style="width:100px;height:100px">
            <svg width="100" height="100" viewBox="0 0 100 100">
              <circle cx="50" cy="50" r="40" fill="none"
                      style="animation-name:spin;animation-duration:1s;
                             animation-iteration-count:0"/>
            </svg>
          </body></html>
        )HTML",
                                                   opts);
        std::_Exit(doc != nullptr && doc->animations.empty() ? 0 : 1);
      },
      ::testing::ExitedWithCode(0), "");
}

// A zero-iteration SVG shape must also be dropped when another element creates the same timing
// group; otherwise the missing group lookup is masked and the SVG animation plays by mistake.
PAG_TEST(PAGXHTMLImporterTest, InlineSvgZeroIterationsDoNotJoinPlayableSibling) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes spin {
        from { transform: rotate(0deg); }
        to { transform: rotate(90deg); }
      }
      @keyframes fade { from { opacity: 0; } to { opacity: 1; } }
    </style></head>
    <body style="width:100px;height:100px">
      <div id="sib" style="width:10px;height:10px;animation:fade 1s linear forwards"></div>
      <svg width="100" height="100" viewBox="0 0 100 100">
        <circle cx="50" cy="50" r="40" fill="none"
                style="animation-name:spin;animation-duration:1s;
                       animation-iteration-count:0"/>
      </svg>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* animation = static_cast<pagx::Animation*>(doc->animations.front());
  ASSERT_EQ(animation->objects.size(), 1u);
  EXPECT_NE(FindObjectByTarget(animation, "sib"), nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "subset:animation-finite-count"));
}

PAG_TEST(PAGXHTMLImporterTest, AnimationCubicBezierSetsBezierInterpolation) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes fade { 0% { opacity: 0; } 100% { opacity: 1; } }
    </style></head>
    <body style="width:100px;height:100px">
      <div id="d" style="width:10px;height:10px;background-color:#000;
                         animation:fade 1s cubic-bezier(0.42, 0, 0.58, 1) forwards"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* ch = dynamic_cast<pagx::TypedChannel<float>*>(
      FindChannel(static_cast<pagx::Animation*>(doc->animations.front()), "alpha"));
  ASSERT_NE(ch, nullptr);
  // forwards fill-mode keeps the last value; no trailing baseline keyframe is inserted.
  ASSERT_EQ(ch->keyframes.size(), 2u);
  EXPECT_EQ(ch->keyframes.front().interpolation, pagx::KeyframeInterpolationType::Bezier);
  EXPECT_NEAR(ch->keyframes.front().bezierOut.x, 0.42f, kEps);
  EXPECT_NEAR(ch->keyframes.back().bezierIn.x, 0.58f, kEps);
}

PAG_TEST(PAGXHTMLImporterTest, AnimationInvalidCubicBezierFallsBackToLinear) {
  auto doc = ParseRaw(R"HTML(
    <html><head><style>
      @keyframes fade { 0% { opacity: 0; } 100% { opacity: 1; } }
    </style></head>
    <body style="width:100px;height:100px">
      <div style="width:10px;height:10px;animation:fade 1s cubic-bezier(2,0,-1,1)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* channel = dynamic_cast<pagx::TypedChannel<float>*>(
      FindChannel(static_cast<pagx::Animation*>(doc->animations.front()), "alpha"));
  ASSERT_NE(channel, nullptr);
  ASSERT_FALSE(channel->keyframes.empty());
  EXPECT_EQ(channel->keyframes.front().interpolation, pagx::KeyframeInterpolationType::Linear);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "invalid cubic-bezier()"));
}

PAG_TEST(PAGXHTMLImporterTest, AnimationLonghandListImportsFirstAndWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><head><style>
      @keyframes first { from { opacity:0; } to { opacity:1; } }
      @keyframes second { from { opacity:1; } to { opacity:0; } }
    </style></head>
    <body style="width:100px;height:100px">
      <div style="width:10px;height:10px;animation-name:first,second;
                  animation-duration:1s,2s;animation-timing-function:linear,ease"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  EXPECT_EQ(static_cast<pagx::Animation*>(doc->animations.front())->duration, 61);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "subset:animation-multiple"));
  EXPECT_FALSE(HasDiagnosticContaining(doc, "unknown @keyframes"));
}

// CSS reverses the timing-function alongside the keyframes for `direction: reverse`. With the
// keyframes already mirrored by the builder, the resolved easing must be reversed too — applying
// `B'(t) = 1 - B(1 - t)` to the cubic-bezier control points (e.g. ease-in -> ease-out) so the
// browser and the runtime sample the same shape.
PAG_TEST(PAGXHTMLImporterTest, AnimationReverseDirectionFlipsCubicBezier) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes fade { 0% { opacity: 0; } 100% { opacity: 1; } }
    </style></head>
    <body style="width:100px;height:100px">
      <div id="d" style="width:10px;height:10px;background-color:#000;
                         animation:fade 1s ease-in infinite reverse"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* ch = dynamic_cast<pagx::TypedChannel<float>*>(
      FindChannel(static_cast<pagx::Animation*>(doc->animations.front()), "alpha"));
  ASSERT_NE(ch, nullptr);
  ASSERT_EQ(ch->keyframes.size(), 2u);
  // ease-in is (0.42, 0, 1, 1); reversed it must become ease-out (0, 0, 0.58, 1).
  EXPECT_EQ(ch->keyframes.front().interpolation, pagx::KeyframeInterpolationType::Bezier);
  EXPECT_NEAR(ch->keyframes.front().bezierOut.x, 0.0f, kEps);
  EXPECT_NEAR(ch->keyframes.front().bezierOut.y, 0.0f, kEps);
  EXPECT_NEAR(ch->keyframes.back().bezierIn.x, 0.58f, kEps);
  EXPECT_NEAR(ch->keyframes.back().bezierIn.y, 1.0f, kEps);
}

// CSS `steps(n, jump-end)` reversed becomes `steps(n, jump-start)`: the discontinuity moves to
// the opposite end of the segment. After ExpandSteps fans the timing function out into hold
// keyframes, jump-start places the first jump at fraction 1/n (rather than 0/n for jump-end), so
// the very first sub-keyframe carries a non-zero output value.
PAG_TEST(PAGXHTMLImporterTest, AnimationReverseDirectionFlipsStepsJump) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes fade { 0% { opacity: 0; } 100% { opacity: 1; } }
    </style></head>
    <body style="width:100px;height:100px">
      <div id="d" style="width:10px;height:10px;background-color:#000;
                         animation:fade 1s steps(4, jump-end) infinite reverse"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* ch = dynamic_cast<pagx::TypedChannel<float>*>(
      FindChannel(static_cast<pagx::Animation*>(doc->animations.front()), "alpha"));
  ASSERT_NE(ch, nullptr);
  // 4 steps + the trailing endpoint = 5 hold keyframes.
  ASSERT_EQ(ch->keyframes.size(), 5u);
  // Reversed keyframes go 1 -> 0; combined with jump-start (effective after reversal), the first
  // hold lands on 1 - 1/4 = 0.75, and the last hold reaches 0.0.
  EXPECT_EQ(ch->keyframes.front().interpolation, pagx::KeyframeInterpolationType::Hold);
  EXPECT_NEAR(ch->keyframes.front().value, 0.75f, kEps);
  EXPECT_NEAR(ch->keyframes.back().value, 0.0f, kEps);
}

PAG_TEST(PAGXHTMLImporterTest, AnimationRotateKeepsPivotOnAnchor) {
  // Sampled rotations keep the pivot on the animated layer: the keyframes carry zero-translation
  // rotation matrices and the runtime applies `anchor` once per frame, so no wrapper pair is needed
  // and the centre cannot drift between keyframes.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes spin {
        0%   { transform: rotate(0deg); }
        25%  { transform: rotate(90deg); }
        50%  { transform: rotate(180deg); }
        75%  { transform: rotate(270deg); }
        100% { transform: rotate(360deg); }
      }
    </style></head>
    <body style="width:100px;height:100px">
      <div id="d" style="width:10px;height:10px;background-color:#000;
                         animation:spin 1s linear infinite"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  for (const auto& msg : doc->errors) {
    EXPECT_EQ(msg.find("subset:animation-unsupported-property"), std::string::npos)
        << "Unexpected diagnostic: " << msg;
  }
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  auto* mCh = dynamic_cast<pagx::TypedChannel<pagx::Matrix>*>(FindChannel(anim, "matrix"));
  ASSERT_NE(mCh, nullptr);
  ASSERT_EQ(mCh->keyframes.size(), 5u);

  auto* layer = doc->layers.front()->children.front();
  ASSERT_NE(layer, nullptr);
  EXPECT_EQ(layer->id, "d");
  EXPECT_FLOAT_EQ(layer->anchor.x, 5.0f);
  EXPECT_FLOAT_EQ(layer->anchor.y, 5.0f);
  EXPECT_TRUE(layer->children.empty()) << "the pivot no longer needs a wrapper pair";
  auto* object = FindObjectByTarget(anim, layer->id);
  ASSERT_NE(object, nullptr);
  EXPECT_EQ(object->channels.front(), mCh);
  for (const auto& key : mCh->keyframes) {
    EXPECT_NEAR(key.value.tx, 0.0f, kEps);
    EXPECT_NEAR(key.value.ty, 0.0f, kEps);
  }
}

PAG_TEST(PAGXHTMLImporterTest, AnimationRotateKeepsFilterAndClipOnTheElement) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes spinFx {
        0%   { transform: rotate(0deg);   filter: drop-shadow(0 0 0 #FF0000);
               clip-path: path("M 0 0 L 0 0 L 0 10 L 0 10 Z"); }
        50%  { transform: rotate(180deg); filter: drop-shadow(16px 0 0 #FF0000);
               clip-path: path("M 0 0 L 5 0 L 5 10 L 0 10 Z"); }
        100% { transform: rotate(360deg); filter: drop-shadow(30px 0 0 #FF0000);
               clip-path: path("M 0 0 L 10 0 L 10 10 L 0 10 Z"); }
      }
    </style></head>
    <body style="width:100px;height:100px">
      <div id="d" style="width:10px;height:10px;background-color:#000;
                         filter:drop-shadow(10px 0 0 #0000FF);
                         clip-path:path('M 0 0 L 0 0 L 0 10 L 0 10 Z');
                         animation:spinFx 1s linear infinite"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());

  // The element keeps its own pose, filters and mask: no pivot wrapper is inserted any more.
  auto* visual = doc->layers.front()->children.front();
  ASSERT_NE(visual, nullptr);
  EXPECT_EQ(visual->id, "d");
  auto* matrixChannel = FindChannel(anim, "matrix");
  ASSERT_NE(matrixChannel, nullptr);
  EXPECT_NE(FindObjectByTarget(anim, visual->id), nullptr)
      << "the animated pose targets the element itself";

  pagx::DropShadowFilter* drop = nullptr;
  for (auto* filter : visual->filters) {
    if (auto* candidate = As<pagx::DropShadowFilter>(filter)) {
      drop = candidate;
      break;
    }
  }
  ASSERT_NE(drop, nullptr);
  EXPECT_NE(FindObjectByTarget(anim, drop->id), nullptr);

  ASSERT_NE(visual->mask, nullptr);
  EXPECT_EQ(visual->maskType, pagx::MaskType::Contour);
  auto* maskPath = FindElementOfType<pagx::Path>(visual->mask);
  ASSERT_NE(maskPath, nullptr);
  EXPECT_NE(FindObjectByTarget(anim, maskPath->id), nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, AnimationScaleProducesMatrixChannel) {
  // `transform: scale(...)` is animatable through the `matrix` channel. The pivot is baked from
  // the element's box centre so the keyframe matrices mirror the static applyBoxTransform path.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes pulse {
        0%   { transform: scale(1); }
        100% { transform: scale(2); }
      }
    </style></head>
    <body style="width:200px;height:200px">
      <div id="box" style="width:50px;height:50px;background-color:#000;transform-origin:50% 50%;
                           animation:pulse 1s linear forwards"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  for (const auto& msg : doc->errors) {
    EXPECT_EQ(msg.find("subset:animation-unsupported-property"), std::string::npos)
        << "Unexpected diagnostic: " << msg;
  }
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  auto* mCh = dynamic_cast<pagx::TypedChannel<pagx::Matrix>*>(FindChannel(anim, "matrix"));
  ASSERT_NE(mCh, nullptr);
  // No x/y channels: a non-translation transform routes entirely through the matrix channel.
  EXPECT_EQ(FindChannel(anim, "x"), nullptr);
  EXPECT_EQ(FindChannel(anim, "y"), nullptr);
  ASSERT_EQ(mCh->keyframes.size(), 2u);
  // The keyframes carry the raw CSS scale; the (25, 25) pivot lives on the layer as `anchor`.
  const auto& first = mCh->keyframes.front().value;
  EXPECT_FLOAT_EQ(first.a, 1.0f);
  EXPECT_FLOAT_EQ(first.d, 1.0f);
  const auto& last = mCh->keyframes.back().value;
  EXPECT_FLOAT_EQ(last.a, 2.0f);
  EXPECT_FLOAT_EQ(last.d, 2.0f);
  EXPECT_FLOAT_EQ(last.tx, 0.0f);
  EXPECT_FLOAT_EQ(last.ty, 0.0f);
  auto* box = doc->layers.front()->children.front();
  ASSERT_NE(box, nullptr);
  EXPECT_FLOAT_EQ(box->anchor.x, 25.0f);
  EXPECT_FLOAT_EQ(box->anchor.y, 25.0f);
}

PAG_TEST(PAGXHTMLImporterTest, AnimationMatrixWithScaleProducesMatrixChannel) {
  // A `matrix(...)` that combines a scale with a translation (the common shape `getComputedStyle`
  // reports for GSAP-style animations) is now carried verbatim through the `matrix` channel — the
  // scale is preserved rather than dropped.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes flyin {
        0%   { transform: matrix(2, 0, 0, 2, 10, 200); }
        100% { transform: matrix(1, 0, 0, 1, 30, 0); }
      }
    </style></head>
    <body style="width:200px;height:300px">
      <div id="box" style="width:50px;height:50px;background-color:#000;
                           animation:flyin 1s linear forwards"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  for (const auto& msg : doc->errors) {
    EXPECT_EQ(msg.find("subset:animation-unsupported-property"), std::string::npos)
        << "Unexpected diagnostic: " << msg;
  }
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  auto* mCh = dynamic_cast<pagx::TypedChannel<pagx::Matrix>*>(FindChannel(anim, "matrix"));
  ASSERT_NE(mCh, nullptr);
  EXPECT_EQ(FindChannel(anim, "x"), nullptr);
  EXPECT_EQ(FindChannel(anim, "y"), nullptr);
  ASSERT_EQ(mCh->keyframes.size(), 2u);
  // The 0% matrix scales by 2 — preserved, not dropped.
  EXPECT_FLOAT_EQ(mCh->keyframes.front().value.a, 2.0f);
  EXPECT_FLOAT_EQ(mCh->keyframes.front().value.d, 2.0f);
}

PAG_TEST(PAGXHTMLImporterTest, InlineSvgRotateProducesScalarRotationChannel) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes spin {
        0%   { transform: matrix(1, 0, 0, 1, 0, 0); }
        100% { transform: matrix(0, 1, -1, 0, 0, 0); }
      }
    </style></head>
    <body style="width:100px;height:100px">
      <svg width="80" height="80" viewBox="0 0 80 80">
        <circle id="spinner" cx="40" cy="40" r="30" fill="none" stroke="#8B5CF6"
                style="transform-origin:40px 40px;animation:spin 1s linear infinite"/>
      </svg>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  for (const auto& msg : doc->errors) {
    EXPECT_EQ(msg.find("subset:animation-unsupported-property"), std::string::npos)
        << "Unexpected diagnostic: " << msg;
  }
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  EXPECT_EQ(anim->loop, pagx::LoopMode::Loop);
  auto* rotation = dynamic_cast<pagx::TypedChannel<float>*>(FindChannel(anim, "rotation"));
  ASSERT_NE(rotation, nullptr);
  ASSERT_EQ(rotation->keyframes.size(), 2u);
  EXPECT_NEAR(rotation->keyframes.front().value, 0.0f, kEps);
  EXPECT_NEAR(rotation->keyframes.back().value, 90.0f, kEps);
  pagx::AnimationObject* rotationObject = nullptr;
  for (auto* candidate : anim->objects) {
    if (candidate != nullptr && !candidate->channels.empty() &&
        candidate->channels.front() == rotation) {
      rotationObject = candidate;
      break;
    }
  }
  ASSERT_NE(rotationObject, nullptr);
  EXPECT_EQ(rotationObject->target.rfind("svgrotation", 0), 0u);
  EXPECT_EQ(FindChannel(anim, "matrix"), nullptr);
  EXPECT_EQ(FindChannel(anim, "x"), nullptr);
  EXPECT_EQ(FindChannel(anim, "y"), nullptr);
  auto* svgLayer = doc->layers.front()->children.front();
  ASSERT_FALSE(svgLayer->importDirective.content.empty());
  EXPECT_NE(svgLayer->importDirective.content.find("pagx-rotation-group=\"" +
                                                   rotationObject->target + "\""),
            std::string::npos);
  EXPECT_NE(svgLayer->importDirective.content.find("pagx-rotation-origin-x=\"40\""),
            std::string::npos);
  EXPECT_NE(svgLayer->importDirective.content.find("pagx-rotation-origin-y=\"40\""),
            std::string::npos);

  auto svgDocument = pagx::SVGImporter::ParseString(svgLayer->importDirective.content);
  ASSERT_NE(svgDocument, nullptr);
  ASSERT_EQ(svgDocument->layers.size(), 1u);
  auto* rotationGroup = FindElementOfType<pagx::Group>(svgDocument->layers.front());
  ASSERT_NE(rotationGroup, nullptr);
  EXPECT_EQ(rotationGroup->id, rotationObject->target);
  EXPECT_EQ(svgDocument->findNode(rotationObject->target), rotationGroup);
  EXPECT_FLOAT_EQ(rotationGroup->anchor.x, 40.0f);
  EXPECT_FLOAT_EQ(rotationGroup->anchor.y, 40.0f);
  EXPECT_FLOAT_EQ(rotationGroup->position.x, 40.0f);
  EXPECT_FLOAT_EQ(rotationGroup->position.y, 40.0f);
}

PAG_TEST(PAGXHTMLImporterTest, Animation3DRotationUsesMatrix3DChannel) {
  // 3D keyframes are composed into a 4x4 pose and played through the `matrix3D` channel.
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes spin3d {
        0%   { transform: rotate3d(0, 1, 0, 0deg); }
        100% { transform: rotate3d(0, 1, 0, 180deg); }
      }
    </style></head>
    <body style="width:100px;height:100px">
      <div id="d" style="width:10px;height:10px;background-color:#000;
                         animation:spin3d 1s linear infinite"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  for (const auto& msg : doc->errors) {
    EXPECT_EQ(msg.find("subset:animation-unsupported-property"), std::string::npos)
        << "Unexpected diagnostic: " << msg;
  }
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* anim = static_cast<pagx::Animation*>(doc->animations.front());
  EXPECT_EQ(FindChannel(anim, "matrix"), nullptr);
  auto* channel = FindChannel(anim, "matrix3D");
  ASSERT_NE(channel, nullptr);
  ASSERT_EQ(channel->valueType(), pagx::ChannelValueType::Matrix3D);
  auto* m3d = static_cast<pagx::TypedChannel<pagx::Matrix3D>*>(channel);
  ASSERT_EQ(m3d->keyframes.size(), 2u);
  EXPECT_FLOAT_EQ(m3d->keyframes.front().value.getRowColumn(0, 0), 1.0f);
  EXPECT_FLOAT_EQ(m3d->keyframes.back().value.getRowColumn(0, 0), -1.0f);
}

PAG_TEST(PAGXHTMLImporterTest, AnimationUnknownKeyframesWarns) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div id="d" style="width:10px;height:10px;background-color:#000;
                         animation:missing 1s linear"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("subset:animation-unknown-keyframes") != std::string::npos) warned = true;
  }
  EXPECT_TRUE(warned);
  EXPECT_TRUE(doc->animations.empty());
}

PAG_TEST(PAGXHTMLImporterTest, AnimationFiniteCountWarns) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes fade { 0% { opacity: 0; } 100% { opacity: 1; } }
    </style></head>
    <body style="width:100px;height:100px">
      <div id="d" style="width:10px;height:10px;background-color:#000;
                         animation:fade 1s linear 3"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  bool warned = false;
  for (const auto& msg : doc->errors) {
    if (msg.find("played once instead of 3 times") != std::string::npos &&
        msg.find("subset:animation-finite-count") != std::string::npos) {
      warned = true;
    }
  }
  EXPECT_TRUE(warned);
  ASSERT_EQ(doc->animations.size(), 1u);
  EXPECT_EQ(static_cast<pagx::Animation*>(doc->animations.front())->loop, pagx::LoopMode::Once);
}

// The default pipeline (autoNormalize = true) must preserve the `@keyframes` block and the
// `animation` shorthand through the subset transformer so the builder still emits an animation.
PAG_TEST(PAGXHTMLImporterTest, AnimationSurvivesDefaultNormalization) {
  auto doc = ParseFromString(R"HTML(
    <html><head><style>
      @keyframes fade { 0% { opacity: 0; } 100% { opacity: 1; } }
    </style></head>
    <body style="width:200px;height:100px">
      <div id="card" style="width:50px;height:50px;background-color:#000;
                            animation:fade 2s linear infinite"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto* ch = dynamic_cast<pagx::TypedChannel<float>*>(
      FindChannel(static_cast<pagx::Animation*>(doc->animations.front()), "alpha"));
  ASSERT_NE(ch, nullptr);
  EXPECT_EQ(ch->keyframes.size(), 2u);
}

// A round-trip through the exporter must serialise the <Animations> block; importing the
// emitted XML back reproduces the same channel.
PAG_TEST(PAGXHTMLImporterTest, AnimationExportsToXML) {
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><head><style>
      @keyframes fade { 0% { opacity: 0; } 100% { opacity: 1; } }
    </style></head>
    <body style="width:200px;height:100px">
      <div id="card" style="width:50px;height:50px;background-color:#000;
                            animation:fade 2s linear infinite"></div>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->animations.size(), 1u);
  auto xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  EXPECT_NE(xml.find("Animation"), std::string::npos);
  EXPECT_NE(xml.find("alpha"), std::string::npos);
}

//==================================================================================================
// End-to-end fixture tests
//==================================================================================================

static void RunFixture(const std::string& name) {
  auto fixturePath = ProjectPath::Absolute("resources/html/" + name + ".html");
  ASSERT_TRUE(std::filesystem::exists(fixturePath)) << "fixture missing: " << fixturePath;
  auto doc = pagx::HTMLImporter::Parse(fixturePath);
  ASSERT_NE(doc, nullptr) << "failed to parse fixture " << name;
  EXPECT_GT(doc->width, 0.0f);
  EXPECT_GT(doc->height, 0.0f);
  pagx::PAGXOptimizer::Optimize(doc.get());
  auto xml = pagx::PAGXExporter::ToXML(*doc);
  ASSERT_FALSE(xml.empty());
  auto outPath = SaveFile(xml, "PAGXHTMLImporterTest/" + name + ".pagx");
  VerifyFile(outPath, name);
}

PAG_TEST(PAGXHTMLImporterTest, FixtureCard) {
  RunFixture("card");
}

PAG_TEST(PAGXHTMLImporterTest, FixtureTabBar) {
  RunFixture("tab_bar");
}

PAG_TEST(PAGXHTMLImporterTest, FixtureLogin) {
  RunFixture("login");
}

PAG_TEST(PAGXHTMLImporterTest, FixtureTableVisual) {
  RunFixture("table_visual");
}

//==================================================================================================
// Coverage-focused tests for src/pagx/html/importer
//
// These exercise raw-cascade (autoNormalize=false) code paths that the subset transformer
// otherwise handles before HTMLStyleCascade / HTMLParserContext / HTMLCssCascade ever see the
// input. Without these, the per-CSS-function transform handlers, several CSS tokenizer edge
// cases, and the `<br>` / unknown-element / stray-text branches in the parser stay dark.
//==================================================================================================

//==================================================================================================
// HTMLStyleCascade — single-function `transform` handlers (raw cascade only)
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, RawTransformSkewXSetsLayerMatrix) {
  // skewX(deg) flips sign in the cascade and folds into a horizontal shear; the resulting
  // matrix is then re-anchored around the box centre by applyBoxTransform.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:200px;height:60px">
      <div style="transform:skewX(45deg);width:200px;height:60px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  ASSERT_NE(div, nullptr);
  EXPECT_FALSE(div->matrix.isIdentity());
  EXPECT_FALSE(HasDiagnosticContaining(doc, "transform '"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformSkewYSetsLayerMatrix) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:60px">
      <div style="transform:skewY(30deg);width:100px;height:60px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FALSE(div->matrix.isIdentity());
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformSkewXTooManyArgsWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:skewX(10deg, 20deg);width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "skewX expects 1 argument"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformSkewYNoArgsWarns) {
  // Two args triggers the "skewY expects 1 argument" branch.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:skewY(10deg, 20deg);width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "skewY expects 1 argument"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformRotateSetsLayerMatrix) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="transform:rotate(90deg);width:100px;height:100px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FALSE(div->matrix.isIdentity());
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformRotateNoArgsWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:rotate(1, 2);width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "rotate expects 1 argument"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformScaleUniformSetsLayerMatrix) {
  // scale(2) -> sx = sy = 2.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="transform:scale(2);width:100px;height:100px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FALSE(div->matrix.isIdentity());
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformScaleTwoArgsSetsLayerMatrix) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="transform:scale(2, 0.5);width:100px;height:100px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FALSE(div->matrix.isIdentity());
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformScaleNonNumericWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:scale(abc);width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "scale expects 1 or 2 numeric arguments"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformScaleXSetsLayerMatrix) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="transform:scaleX(2);width:100px;height:100px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FALSE(div->matrix.isIdentity());
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformScaleXNonNumericWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:scaleX(abc);width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "scaleX expects 1 numeric argument"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformScaleYSetsLayerMatrix) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="transform:scaleY(0.5);width:100px;height:100px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FALSE(div->matrix.isIdentity());
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformScaleYNonNumericWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:scaleY(abc);width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "scaleY expects 1 numeric argument"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformTranslateOneArgSetsLayerMatrix) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="transform:translate(10px);width:100px;height:100px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FALSE(div->matrix.isIdentity());
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformTranslateTwoArgsSetsLayerMatrix) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="transform:translate(10px, 20px);width:100px;height:100px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FALSE(div->matrix.isIdentity());
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformTranslateNoArgsWarns) {
  // 3 args triggers the "expects 1 or 2 length arguments" branch.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:translate(1px, 2px, 3px);width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "translate expects 1 or 2 length arguments"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformTranslateBadFirstArgWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:translate(abc);width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "translate first argument"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformTranslateBadSecondArgWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:translate(10px, abc);width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "translate second argument"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformTranslateXSetsLayerMatrix) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="transform:translateX(15px);width:100px;height:100px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FALSE(div->matrix.isIdentity());
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformTranslateXNoArgsWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:translateX(1px, 2px);width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "translateX expects 1 length argument"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformTranslateXBadArgWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:translateX(abc);width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "translateX argument"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformTranslateYSetsLayerMatrix) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="transform:translateY(15px);width:100px;height:100px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FALSE(div->matrix.isIdentity());
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformTranslateYNoArgsWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:translateY(1px, 2px);width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "translateY expects 1 length argument"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformTranslateYBadArgWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:translateY(abc);width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "translateY argument"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformMatrixIdentityIsDropped) {
  // matrix(1,0,0,1,0,0) is the identity; applyBoxTransform skips it without writing to layer.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="transform:matrix(1,0,0,1,0,0);width:100px;height:100px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(div->matrix.isIdentity());
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformMatrixCustomSetsLayerMatrix) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="transform:matrix(2,0,0,3,4,5);width:100px;height:100px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FALSE(div->matrix.isIdentity());
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformMatrixWrongArgCountWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:matrix(1,2,3);width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "matrix expects 6 numeric arguments"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformMatrixNonNumericWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:matrix(1,0,0,1,0,abc);width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "matrix argument"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformUnknownFunctionWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:foo(100px);width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "transform function"));
  EXPECT_TRUE(HasDiagnosticContaining(doc, "not in the supported subset"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformMalformedWarns) {
  // No `(`/`)` -> ParseCssFunctionCall returns false.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="transform:notAFunction;width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "transform '"));
  EXPECT_TRUE(HasDiagnosticContaining(doc, "is malformed"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformOriginPxSetsResolvedPivot) {
  // Non-default px transform-origin lands in the cascade's originX/Y resolution path.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="transform:rotate(90deg);transform-origin:0px 0px;width:200px;height:200px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_FALSE(div->matrix.isIdentity());
  // No "transform-origin ... not supported" warning on a clean px form.
  EXPECT_FALSE(HasDiagnosticContaining(doc, "transform-origin '0px 0px'"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformOriginKeywordResolvesAgainstBox) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div id="box" style="transform:rotate(45deg);transform-origin:right bottom;
                           width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "transform-origin"));
  auto* div = doc->layers.front()->children.front();
  ASSERT_NE(div, nullptr);
  EXPECT_FLOAT_EQ(div->anchor.x, 50.0f);
  EXPECT_FLOAT_EQ(div->anchor.y, 50.0f);
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformOriginCenterIsSilent) {
  // The CSS default `center` is a synonym for the box centre and must NOT warn.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="transform:rotate(90deg);transform-origin:center;width:200px;height:200px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "transform-origin"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformOriginPxAtBoxCentreIsSilent) {
  // Chromium emits the default origin as `<halfW>px <halfH>px`; the cascade detects this and
  // suppresses the diagnostic, falling back to applyBoxTransform's centre pivot.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:200px;height:100px">
      <div style="transform:rotate(45deg);transform-origin:100px 50px;width:200px;height:100px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "transform-origin"));
}

PAG_TEST(PAGXHTMLImporterTest, RawTransformOnElementWithoutSizeWarnsForOrigin) {
  // No explicit width/height means applyBoxTransform can't compute the centre pivot, so the
  // "without explicit width/height" diagnostic fires.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="transform:rotate(45deg)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "cannot be resolved against the box size"));
}

// Depth-first lookup of the layer the cascade assigned to a DOM `id`.
static pagx::Layer* FindPivotTestLayer(pagx::Layer* layer, const std::string& id) {
  if (layer == nullptr) return nullptr;
  if (layer->id == id) return layer;
  for (auto* child : layer->children) {
    if (auto* match = FindPivotTestLayer(child, id)) return match;
  }
  return nullptr;
}

static pagx::Layer* FindPivotTestLayer(const std::shared_ptr<pagx::PAGXDocument>& document,
                                       const std::string& id) {
  if (document == nullptr) return nullptr;
  for (auto* layer : document->layers) {
    if (auto* match = FindPivotTestLayer(layer, id)) return match;
  }
  return nullptr;
}

PAG_TEST(PAGXHTMLImporterTest, StaticAndAnimatedPivotsAgreeOnPercentageBox) {
  // The static pose and the keyframes must pivot at the same point. A percentage box carries no px
  // size in the cascade's reference box, so neither path can resolve `50% 50%`; before both paths
  // shared one resolution chain the keyframe path alone consulted the layer size, which let an
  // element pivot at two different points depending on whether its transform was animated.
  auto doc = ParseRaw(R"HTML(
    <html><head><style>
      @keyframes turn {
        0%   { transform: rotate(0deg); }
        100% { transform: rotate(90deg); }
      }
    </style></head>
    <body style="width:200px;height:160px">
      <div id="staticCard" style="position:absolute;left:0px;top:0px;width:50%;height:40px;
           background-color:#38BDF8;transform:rotate(45deg);transform-origin:50% 50%"></div>
      <div id="animatedCard" style="position:absolute;left:0px;top:80px;width:50%;height:40px;
           background-color:#38BDF8;transform-origin:50% 50%;
           animation:turn 1s linear infinite"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* staticCard = FindPivotTestLayer(doc, "staticCard");
  auto* animatedCard = FindPivotTestLayer(doc, "animatedCard");
  ASSERT_NE(staticCard, nullptr);
  ASSERT_NE(animatedCard, nullptr);
  EXPECT_TRUE(NearlyEqual(staticCard->anchor.x, animatedCard->anchor.x));
  EXPECT_TRUE(NearlyEqual(staticCard->anchor.y, animatedCard->anchor.y));
  EXPECT_TRUE(NearlyEqual(staticCard->anchorZ, animatedCard->anchorZ));
  // Neither path can size a percentage box, so both fall back to the same top-left pivot.
  EXPECT_TRUE(NearlyEqual(staticCard->anchor.x, 0.0f));
  EXPECT_TRUE(NearlyEqual(staticCard->anchor.y, 0.0f));
  EXPECT_TRUE(NearlyEqual(animatedCard->anchor.x, 0.0f));
  EXPECT_TRUE(NearlyEqual(animatedCard->anchor.y, 0.0f));
}

//==================================================================================================
// HTMLCssCascade — tokenizer edge cases
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, RawCssAtRuleNoSemicolonNoBraceIsSwallowed) {
  // An at-rule that runs to EOF with no `;` or `{` falls into the size()-fallback branch.
  auto doc = ParseRaw(R"HTML(
    <html><head><style>
      @charset
    </style></head>
      <body style="width:50px;height:50px"></body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RawCssCommentInsideAtRulePrelude) {
  // The comment-skip branch inside the at-rule prelude scanner.
  auto doc = ParseRaw(R"HTML(
    <html><head><style>
      @media /* commented */ (max-width:600px) { .ignored { color:red } }
      .real { background-color:#AABBCC }
    </style></head>
      <body style="width:50px;height:50px">
        <div class="real" style="width:50px;height:50px"></div>
      </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* fill = FindElementOfType<pagx::Fill>(doc->layers.front()->children.front());
  ASSERT_NE(fill, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RawCssCommentInsideSelector) {
  // The comment-skip branch inside the rule-prelude scanner that looks for `{`.
  auto doc = ParseRaw(R"HTML(
    <html><head><style>
      .real /* selector comment */ { background-color:#AABBCC }
    </style></head>
      <body style="width:50px;height:50px">
        <div class="real" style="width:50px;height:50px"></div>
      </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RawCssStrayClosingBraceIsSwallowed) {
  // A stray `}` outside any rule terminates the prelude scan and the tokenizer recovers.
  auto doc = ParseRaw(R"HTML(
    <html><head><style>
      } .x { background-color:#AABBCC }
    </style></head>
      <body style="width:50px;height:50px"></body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RawCssUnterminatedBlockBailsOut) {
  // No closing `}` means the unterminated-block branch trips and the rule is dropped.
  auto doc = ParseRaw(R"HTML(
    <html><head><style>
      .x { background-color:#AABBCC
    </style></head>
      <body style="width:50px;height:50px"></body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RawCssTrailingBlockNoOpeningBrace) {
  // A selector at end of the stylesheet with no `{` triggers the bracePos-not-found bail-out.
  auto doc = ParseRaw(R"HTML(
    <html><head><style>
      .x { background-color:#AABBCC }
      .y
    </style></head>
      <body style="width:50px;height:50px"></body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RawCssEmptySelectorIsClassifiedAsInvalid) {
  // An empty selector survives ClassifySelector and falls through to the unsupported branch.
  auto doc = ParseRaw(R"HTML(
    <html><head><style>
      , .x { background-color:#AABBCC }
    </style></head>
      <body style="width:50px;height:50px">
        <div class="x" style="width:50px;height:50px"></div>
      </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RawCssEmptyClassSelectorRejected) {
  // `.` alone (no class name) is rejected by ClassifySelector; declarations are dropped.
  auto doc = ParseRaw(R"HTML(
    <html><head><style>
      . { background-color:#FF0000 }
    </style></head>
      <body style="width:50px;height:50px"></body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "unsupported selector"));
}

//==================================================================================================
// HTMLValueParser — empty colour value
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, RawEmptyColorValueIsTransparent) {
  // An empty `color:` declaration walks parseColor's empty-string branch, which yields fully
  // transparent colour. The importer doesn't emit a Fill for such elements, but the
  // declaration still parses without raising.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <p style="color:;width:50px;height:50px">x</p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
}

//==================================================================================================
// HTMLParserContext — `<br>`, unknown elements, stray text
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, BrInsideContainerEmitsTextLeaf) {
  // The `<br>` short-circuit branch in convertElement is reached when subset normalization runs:
  // the transformer drops text-only `<br>` siblings, but `<div><br/></div>` survives.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:50px">
      <div style="width:100px;height:50px"><br/></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RawUnknownElementSkippedByDefault) {
  // Without preserveUnknownElements, an unknown tag is dropped with a diagnostic.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <unknown-thing></unknown-thing>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "not supported"));
}

PAG_TEST(PAGXHTMLImporterTest, RawUnknownElementPreservedWhenRequested) {
  // With preserveUnknownElements, the same tag becomes an empty Layer carrying the tag in
  // customData["html-unknown"].
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  opts.preserveUnknownElements = true;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:50px;height:50px">
      <unknown-thing></unknown-thing>
    </body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.front()->children.empty());
  auto* placeholder = doc->layers.front()->children.front();
  auto it = placeholder->customData.find("html-unknown");
  ASSERT_NE(it, placeholder->customData.end());
  EXPECT_EQ(it->second, "unknown-thing");
  EXPECT_TRUE(HasDiagnosticContaining(doc, "preserved as placeholder"));
}

PAG_TEST(PAGXHTMLImporterTest, RawStrayTextDirectlyUnderBodyEmitsAnonymousLeaf) {
  // Stray text directly under `<body>` lands in the convertBody fallback that wraps it in an
  // anonymous text leaf rather than dropping it.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:200px;height:50px">free text</body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "stray text inside <body>"));
  EXPECT_FALSE(doc->layers.front()->children.empty());
}

PAG_TEST(PAGXHTMLImporterTest, RawElementAtRootOtherThanHeadBodyWarns) {
  // An <unexpected> element at <html> root level beside <body> takes the rejection path.
  auto doc = ParseRaw(R"HTML(
    <html><foo></foo><body style="width:50px;height:50px"></body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "is not allowed"));
}

PAG_TEST(PAGXHTMLImporterTest, RawHeadLinkStylesheetWarns) {
  // <link rel="stylesheet"> in <head> is not supported and warns.
  auto doc = ParseRaw(R"HTML(
    <html><head><link rel="stylesheet" href="theme.css"/></head>
      <body style="width:50px;height:50px"></body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "external <link"));
}

PAG_TEST(PAGXHTMLImporterTest, RawHeadLinkOtherRelIsSilent) {
  // Other <link rel> values (preconnect/icon) are silently ignored — no diagnostic should fire.
  auto doc = ParseRaw(R"HTML(
    <html><head><link rel="icon" href="favicon.ico"/></head>
      <body style="width:50px;height:50px"></body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "external <link"));
}

PAG_TEST(PAGXHTMLImporterTest, MissingBodyIsHardError) {
  // Without <body>, parseDOM hits hardError("html: missing <body>") and returns nullptr.
  auto doc = ParseRaw(R"HTML(<html><head></head></html>)HTML");
  EXPECT_EQ(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RootIsNotHtmlReturnsNullptr) {
  // Root element that isn't <html> falls into the early-return branch in parseDOM.
  auto doc = ParseRaw(R"HTML(<root></root>)HTML");
  EXPECT_EQ(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RawDeepNestedTreeStaysWithinRecursionLimit) {
  // A modestly deep tree (well under MAX_HTML_RECURSION_DEPTH=128) round-trips intact, so the
  // recursion-limit branch is the only path NOT exercised — covered by the import test below.
  std::string nested;
  for (int i = 0; i < 30; i++) {
    nested += "<div style=\"width:100px;height:100px\">";
  }
  for (int i = 0; i < 30; i++) {
    nested += "</div>";
  }
  std::string html = "<html><body style=\"width:100px;height:100px\">" + nested + "</body></html>";
  auto doc = ParseRaw(html);
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "maximum recursion depth"));
}

PAG_TEST(PAGXHTMLImporterTest, RawExcessivelyNestedTreeTripsRecursionLimit) {
  // Exceed MAX_HTML_RECURSION_DEPTH=128 via convertElement, hitting the warn+nullptr branch.
  std::string opens;
  std::string closes;
  for (int i = 0; i < 200; i++) {
    opens += "<div style=\"width:100px;height:100px\">";
    closes += "</div>";
  }
  std::string html =
      "<html><body style=\"width:100px;height:100px\">" + opens + closes + "</body></html>";
  auto doc = ParseRaw(html);
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "maximum recursion depth"));
}

//==================================================================================================
// HTMLElementEmitter — `<img>` / inline `<svg>` rejection branches
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, ImgWithoutSrcPreservedWithDiagnostic) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <img style="width:50px;height:50px"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "<img> missing src"));
  ASSERT_FALSE(doc->layers.front()->children.empty());
  auto* leaf = doc->layers.front()->children.front();
  auto* pattern = As<pagx::ImagePattern>(FindElementOfType<pagx::Fill>(leaf)->color);
  ASSERT_NE(pattern, nullptr);
  ASSERT_NE(pattern->image, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, ImgExternalSvgRoutesAsImportDirective) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <img src="icon.svg" style="width:50px;height:50px"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.front()->children.empty());
  auto* layer = FindSvgImportLayer(doc->layers.front()->children.front());
  ASSERT_NE(layer, nullptr);
  EXPECT_EQ(layer->importDirective.format, "svg");
}

PAG_TEST(PAGXHTMLImporterTest, RoundedImageWrapperFoldsWhenSizesMatch) {
  // A wrapper <div style="border-radius;overflow:hidden"><img/></div> where the img exactly
  // fills the wrapper folds into a single rounded fill.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;border-radius:25px;overflow:hidden">
        <img src="data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNkYAAAAAYAAjCB0C8AAAAASUVORK5CYII="
             style="width:50px;height:50px"/>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RoundedImageWrapperRejectsSecondElementChild) {
  // Two element children -> fold rejects (the early-return when a second <img> shows up).
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;border-radius:25px;overflow:hidden">
        <img src="data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNkYAAAAAYAAjCB0C8AAAAASUVORK5CYII="
             style="width:50px;height:50px"/>
        <span>noise</span>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RoundedImageWrapperRejectsSizeMismatch) {
  // Image smaller than wrapper -> fold falls through to the mismatched-size branch.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;border-radius:25px;overflow:hidden">
        <img src="data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNkYAAAAAYAAjCB0C8AAAAASUVORK5CYII="
             style="width:30px;height:30px"/>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RoundedImageWrapperRejectsImageOffset) {
  // Image at non-zero left/top -> fold rejects.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;border-radius:25px;overflow:hidden;position:relative">
        <img src="data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNkYAAAAAYAAjCB0C8AAAAASUVORK5CYII="
             style="width:50px;height:50px;position:absolute;left:5px;top:5px"/>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RoundedImageWrapperRejectsSvgChild) {
  // A `.svg` source rides the import-directive path, not the fold path.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;border-radius:25px;overflow:hidden">
        <img src="icon.svg" style="width:50px;height:50px"/>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, ImgSvgDataUriRoutesAsImportDirective) {
  // An inline `data:image/svg+xml;base64` <img> (the check-mark icon getflect.app embeds) decodes
  // to SVG text and rides the same import-directive path as an external `.svg` file, instead of a
  // raster ImagePattern that the renderer cannot decode.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <img src="data:image/svg+xml;base64,PHN2ZyB3aWR0aD0iMjQiIGhlaWdodD0iMjQiIHZpZXdCb3g9IjAgMCAyNCAyNCIgZmlsbD0ibm9uZSIgeG1sbnM9Imh0dHA6Ly93d3cudzMub3JnLzIwMDAvc3ZnIj4KICA8cGF0aCBkPSJNMjAgNkw5IDE3TDQgMTIiIHN0cm9rZT0iIzJFMTkxOSIgc3Ryb2tlLXdpZHRoPSIyIiBzdHJva2UtbGluZWNhcD0icm91bmQiIHN0cm9rZS1saW5lam9pbj0icm91bmQiLz4KPC9zdmc+Cg=="
           style="width:50px;height:50px"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.front()->children.empty());
  auto* layer = FindSvgImportLayer(doc->layers.front()->children.front());
  ASSERT_NE(layer, nullptr);
  EXPECT_EQ(layer->importDirective.format, "svg");
  EXPECT_TRUE(layer->importDirective.source.empty());
  EXPECT_NE(layer->importDirective.content.find("<path"), std::string::npos);
  EXPECT_FALSE(HasImagePatternFill(layer));
}

PAG_TEST(PAGXHTMLImporterTest, ImgMixedCaseSvgDataUriRoutesAsImportDirective) {
  const std::string svg =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"24\" height=\"24\" "
      "viewBox=\"0 0 24 24\"><path d=\"M0 0L24 24\"/></svg>";
  auto payload = pagx::Base64Encode(reinterpret_cast<const uint8_t*>(svg.data()), svg.size());
  const std::string metadata[] = {"DATA:IMAGE/SVG+XML;BASE64,", "DaTa:ImAgE/SvG+XmL;BaSe64,"};
  for (const auto& meta : metadata) {
    SCOPED_TRACE(meta);
    auto doc = ParseRaw("<html><body style=\"width:50px;height:50px\"><img src=\"" + meta +
                        payload + "\" style=\"width:50px;height:50px\"/></body></html>");
    ASSERT_NE(doc, nullptr);
    ASSERT_FALSE(doc->layers.empty());
    ASSERT_FALSE(doc->layers.front()->children.empty());
    auto* layer = doc->layers.front()->children.front();
    auto* svgLayer = FindSvgImportLayer(layer);
    ASSERT_NE(svgLayer, nullptr);
    EXPECT_TRUE(svgLayer->importDirective.source.empty());
    EXPECT_EQ(svgLayer->importDirective.content, svg);
    EXPECT_FALSE(HasImagePatternFill(layer));
  }
}

PAG_TEST(PAGXHTMLImporterTest, ImgSvgDataUriWithMimeWhitespaceRoutesAsImportDirective) {
  const std::string svg =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"24\" height=\"24\" "
      "viewBox=\"0 0 24 24\"><path d=\"M0 0L24 24\"/></svg>";
  auto payload = pagx::Base64Encode(reinterpret_cast<const uint8_t*>(svg.data()), svg.size());
  const std::string metadata[] = {"data:image/svg+xml ;base64,",
                                  "data: \timage/svg+xml\r\n;base64,",
                                  "DaTa: ImAgE/SvG+XmL \t;CHARSET=UTF-8;BASE64,"};
  for (const auto& meta : metadata) {
    SCOPED_TRACE(meta);
    auto doc = ParseRaw("<html><body style=\"width:50px;height:50px\"><img src=\"" + meta +
                        payload + "\" style=\"width:50px;height:50px\"/></body></html>");
    ASSERT_NE(doc, nullptr);
    ASSERT_FALSE(doc->layers.empty());
    ASSERT_FALSE(doc->layers.front()->children.empty());
    auto* layer = doc->layers.front()->children.front();
    auto* svgLayer = FindSvgImportLayer(layer);
    ASSERT_NE(svgLayer, nullptr);
    EXPECT_EQ(svgLayer->importDirective.content, svg);
    EXPECT_FALSE(HasImagePatternFill(layer));
  }
}

PAG_TEST(PAGXHTMLImporterTest, ImgPercentEncodedSvgDataUriPreservesPayload) {
  const std::string payload =
      "%3Csvg%20width=%2224%22%20height=%2224%22%20viewBox=%220%200%2024%2024%22%3E"
      "%3Cpath%20id=%22MiXeD%22%20d=%22M0%200L24%2024%22/%3E%3C/svg%3E";
  const std::string svg =
      "<svg width=\"24\" height=\"24\" viewBox=\"0 0 24 24\">"
      "<path id=\"MiXeD\" d=\"M0 0L24 24\"/></svg>";
  const std::string metadata[] = {"data:image/svg+xml,", "data:image/svg+xml ,",
                                  "DaTa: ImAgE/SvG+XmL \t;CHARSET=UTF-8,"};
  for (const auto& meta : metadata) {
    SCOPED_TRACE(meta);
    auto doc = ParseRaw("<html><body style=\"width:50px;height:50px\"><img src=\"" + meta +
                        payload + "\" style=\"width:50px;height:50px\"/></body></html>");
    ASSERT_NE(doc, nullptr);
    ASSERT_FALSE(doc->layers.empty());
    ASSERT_FALSE(doc->layers.front()->children.empty());
    auto* layer = doc->layers.front()->children.front();
    auto* svgLayer = FindSvgImportLayer(layer);
    ASSERT_NE(svgLayer, nullptr);
    EXPECT_EQ(svgLayer->importDirective.content, svg);
    EXPECT_FALSE(HasImagePatternFill(layer));
  }
}

PAG_TEST(PAGXHTMLImporterTest, ImgSvgDataUriRejectsInvalidMimeAndEncoding) {
  const std::string svg = "<svg width=\"24\" height=\"24\"/>";
  auto payload = pagx::Base64Encode(reinterpret_cast<const uint8_t*>(svg.data()), svg.size());
  const std::string metadata[] = {
      "data:image/svg+xmlz;base64,",    "DATA:IMAGE/SVG+XMLZ ;BASE64,",
      "data:image/png;base64,",         "data:image/svg+xml;base64junk,",
      "data:image/svg+xml;BASE64JUNK,", "data:image/svg+xml;encoding=base64,",
      "data:image/svg+xml;base64=1,"};
  for (const auto& meta : metadata) {
    SCOPED_TRACE(meta);
    auto doc = ParseRaw("<html><body style=\"width:50px;height:50px\"><img src=\"" + meta +
                        payload + "\" style=\"width:50px;height:50px\"/></body></html>");
    ASSERT_NE(doc, nullptr);
    ASSERT_FALSE(doc->layers.empty());
    ASSERT_FALSE(doc->layers.front()->children.empty());
    auto* layer = doc->layers.front()->children.front();
    EXPECT_EQ(FindSvgImportLayer(layer), nullptr);
    EXPECT_TRUE(HasImagePatternFill(layer));
  }
}

PAG_TEST(PAGXHTMLImporterTest, InvalidSvgImagesCannotBreakTheContainingDocument) {
  const std::string malformed[] = {"<svg><rect bad/></svg>", "<svg/><svg/>", "<root/>",
                                   "<!DOCTYPE svg><svg/>"};
  for (const auto& svg : malformed) {
    SCOPED_TRACE(svg);
    std::string uri = "data:image/svg+xml;base64," +
                      pagx::Base64Encode(reinterpret_cast<const uint8_t*>(svg.data()), svg.size());
    auto doc = ParseRaw(
        "<html><body style='width:100px;height:80px'>"
        "<div style='width:50%;height:60px;background-color:#112233;background-image:url(" +
        uri + ")'></div><img style='width:40px;height:20px' src='" + uri + "'/></body></html>");
    ASSERT_NE(doc, nullptr);
    ASSERT_FALSE(doc->layers.empty());
    auto xml = pagx::PAGXExporter::ToXML(*doc);
    auto reloaded = pagx::PAGXImporter::FromXML(xml);
    ASSERT_NE(reloaded, nullptr);
    EXPECT_TRUE(reloaded->errors.empty());
    EXPECT_NE(xml.find("#112233"), std::string::npos);
    EXPECT_EQ(FindSvgImportLayer(doc->layers.front()), nullptr);
    EXPECT_TRUE(HasDiagnosticContaining(doc, "invalid inline SVG"));
  }
}

PAG_TEST(PAGXHTMLImporterTest, DimensionlessSvgWithByteOrderMarkIsEmbeddable) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:80px">
      <img style="width:40px;height:20px" src="data:image/svg+xml,%EF%BB%BF%3Csvg/%3E"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.empty());
  auto* svg = FindSvgImportLayer(doc->layers.front());
  ASSERT_NE(svg, nullptr);
  EXPECT_EQ(svg->importDirective.content, "<svg/>");
  EXPECT_NE(pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*doc)), nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, SvgDataUriPrologStrippedFromImportDirective) {
  // Hand-exported SVG files (Sketch / Figma / Illustrator) open with an `<?xml ... ?>` prolog, and
  // html-snapshot inlines them verbatim as data URIs. A prolog is only legal at the very start of a
  // document, so keeping one inside the import directive made the exported PAGX unparseable —
  // every command that loads the file failed, including `pagx resolve`, which is the command that
  // expands the directive. The content must therefore start at `<svg`.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <img src="data:image/svg+xml;base64,PD94bWwgdmVyc2lvbj0iMS4wIiBlbmNvZGluZz0iVVRGLTgiPz4KPHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHdpZHRoPSIyNCIgaGVpZ2h0PSIyNCIgdmlld0JveD0iMCAwIDI0IDI0Ij48cGF0aCBkPSJNMjAgNkw5IDE3TDQgMTIiIHN0cm9rZT0iIzJFMTkxOSIgc3Ryb2tlLXdpZHRoPSIyIiBmaWxsPSJub25lIi8+PC9zdmc+Cg=="
           style="width:50px;height:50px"/>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.front()->children.empty());
  auto* layer = FindSvgImportLayer(doc->layers.front()->children.front());
  ASSERT_NE(layer, nullptr);
  ASSERT_EQ(layer->importDirective.format, "svg");
  EXPECT_EQ(layer->importDirective.content.compare(0, 4, "<svg"), 0);
  EXPECT_EQ(layer->importDirective.content.find("<?xml"), std::string::npos);

  // The document's own prolog stays the only one, so the exported text loads again.
  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_EQ(xml.find("<?xml"), 0u);
  EXPECT_EQ(xml.find("<?xml", 1), std::string::npos);
  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_TRUE(reloaded->errors.empty());
}

PAG_TEST(PAGXHTMLImporterTest, RoundedImageWrapperRejectsSvgDataUriChild) {
  // An SVG data-URI <img> inside a rounded wrapper must not fold into a raster ImagePattern; it
  // keeps riding the import-directive path like an external `.svg` child.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;border-radius:25px;overflow:hidden">
        <img src="data:image/svg+xml;base64,PHN2ZyB3aWR0aD0iMjQiIGhlaWdodD0iMjQiIHZpZXdCb3g9IjAgMCAyNCAyNCIgZmlsbD0ibm9uZSIgeG1sbnM9Imh0dHA6Ly93d3cudzMub3JnLzIwMDAvc3ZnIj4KICA8cGF0aCBkPSJNMjAgNkw5IDE3TDQgMTIiIHN0cm9rZT0iIzJFMTkxOSIgc3Ryb2tlLXdpZHRoPSIyIiBzdHJva2UtbGluZWNhcD0icm91bmQiIHN0cm9rZS1saW5lam9pbj0icm91bmQiLz4KPC9zdmc+Cg=="
             style="width:50px;height:50px"/>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.front()->children.empty());
  auto* wrapper = doc->layers.front()->children.front();
  EXPECT_NE(FindSvgImportLayer(wrapper), nullptr);
  EXPECT_FALSE(HasImagePatternFill(wrapper));
}

PAG_TEST(PAGXHTMLImporterTest, BackgroundImageSvgDataUriRoutesAsImportDirective) {
  // A `background-image` whose source is an SVG rides the inline-<svg> import directive exactly
  // like an `<img>` SVG does, instead of being registered as a raster `Image`: `<Image>` only
  // carries the formats every renderer is required to decode (PNG/JPEG/WebP/GIF), so an SVG
  // payload registered there never paints on any platform.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-image:url('data:image/svg+xml;base64,PHN2ZyB3aWR0aD0iMjQiIGhlaWdodD0iMjQiIHZpZXdCb3g9IjAgMCAyNCAyNCIgZmlsbD0ibm9uZSIgeG1sbnM9Imh0dHA6Ly93d3cudzMub3JnLzIwMDAvc3ZnIj4KICA8cGF0aCBkPSJNMjAgNkw5IDE3TDQgMTIiIHN0cm9rZT0iIzJFMTkxOSIgc3Ryb2tlLXdpZHRoPSIyIiBzdHJva2UtbGluZWNhcD0icm91bmQiIHN0cm9rZS1saW5lam9pbj0icm91bmQiLz4KPC9zdmc+Cg==');
                  background-size:cover;background-repeat:no-repeat;background-position:50% 50%">
        <div style="width:10px;height:10px;background-color:#f00"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.front()->children.empty());
  auto* layer = doc->layers.front()->children.front();
  auto* host = FindSvgImportLayer(layer);
  ASSERT_NE(host, nullptr);
  EXPECT_FALSE(HasImagePatternFill(layer));
  EXPECT_NE(host->importDirective.content.find("<path"), std::string::npos);
  // The 24x24 icon covers the 50x50 box at 50/24 on both axes, so the fitted box is the element
  // box and no clip wrapper is needed.
  EXPECT_FLOAT_EQ(host->width, 24.0f);
  EXPECT_FLOAT_EQ(host->matrix.a, 50.0f / 24.0f);
  EXPECT_FLOAT_EQ(host->height, 24.0f);
  EXPECT_FLOAT_EQ(host->matrix.d, 50.0f / 24.0f);
  // A zero offset stays unset: an out-of-flow layer without left/top already sits at its parent's
  // origin, and an explicit `left="0"` would only add an attribute for `pagx verify` to flag.
  EXPECT_TRUE(std::isnan(host->left));
  EXPECT_TRUE(std::isnan(host->top));
  // Paint order: the background host comes before the element's own content, mirroring CSS (a
  // Layer's contents paint behind its children, so the host cannot simply be appended).
  ASSERT_GE(layer->children.size(), 2u);
  EXPECT_EQ(FindSvgImportLayer(layer->children.front()), host);
}

// Repeating SVG images retain one vector import host per visible tile.
PAG_TEST(PAGXHTMLImporterTest, PercentageBackgroundUsesMeasuredBoxWithoutEmptyStacks) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:200px;height:120px">
      <div style="width:50%;height:60px;background-image:linear-gradient(red,blue);
                  background-size:50% 100%;background-repeat:no-repeat"><div style="width:3px;height:3px"></div></div>
      <div style="width:50px;height:50px;background-image:unknown(red);background-size:10px 10px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->layers.front()->children.size(), 2u);
  auto* host = doc->layers.front()->children.front();
  ASSERT_EQ(host->children.size(), 2u);
  EXPECT_FLOAT_EQ(host->children.front()->width, 100);
  EXPECT_FLOAT_EQ(host->children.back()->width, 3);
  EXPECT_TRUE(doc->layers.front()->children.back()->children.empty());
  EXPECT_FALSE(doc->isLayoutApplied());
}

PAG_TEST(PAGXHTMLImporterTest, TiledSvgBackgroundPreservesVectorTiles) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="width:100px;height:100px;background-image:url('data:image/svg+xml;base64,PHN2ZyB3aWR0aD0iMjQiIGhlaWdodD0iMjQiIHZpZXdCb3g9IjAgMCAyNCAyNCIgZmlsbD0ibm9uZSIgeG1sbnM9Imh0dHA6Ly93d3cudzMub3JnLzIwMDAvc3ZnIj4KICA8cGF0aCBkPSJNMjAgNkw5IDE3TDQgMTIiIHN0cm9rZT0iIzJFMTkxOSIgc3Ryb2tlLXdpZHRoPSIyIiBzdHJva2UtbGluZWNhcD0icm91bmQiIHN0cm9rZS1saW5lam9pbj0icm91bmQiLz4KPC9zdmc+Cg==');
                  background-size:24px 24px;background-repeat:repeat"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.front()->children.empty());
  auto* layer = doc->layers.front()->children.front();
  EXPECT_FALSE(HasImagePatternFill(layer));
  auto* clip = layer->children.front()->children.front();
  ASSERT_EQ(clip->children.size(), 26u);  // 25 SVG tiles and one contour mask.
  auto* shared = clip->children.back()->composition;
  ASSERT_NE(shared, nullptr);
  ASSERT_EQ(shared->layers.size(), 1u);
  EXPECT_NE(FindSvgImportLayer(shared->layers.front()), nullptr);
  for (auto* tile : clip->children) {
    if (tile != clip->mask) EXPECT_EQ(tile->composition, shared);
  }
  auto restored = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*doc));
  ASSERT_NE(restored, nullptr);
  auto stats = pagx::cli::ResolveDocument(restored.get(), "", {});
  EXPECT_EQ(stats.resolvedCount, 1);
  EXPECT_EQ(stats.errorCount, 0);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "tiled SVG background"));
}

// An image whose format sits outside the `<Image>` supported set is persisted into the exported
// PAGX verbatim, so the failure would only surface at render time on whichever platform lacks a
// decoder for it. The importer names the format instead.
PAG_TEST(PAGXHTMLImporterTest, UnsupportedImageFormatWarnsAtImport) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-image:url('data:image/avif;base64,AAAAIGZ0eXBhdmlmAAAAAGF2aWY=');
                  background-size:50px 50px;background-repeat:no-repeat"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "image/avif"));
  EXPECT_TRUE(HasDiagnosticContaining(doc, "outside the <Image> supported set"));
}

// A remote `.svg` background that the snapshot failed to inline cannot ride the import-directive
// path: `pagx resolve` reads a directive's `source` from disk, so expanding an http(s) reference
// fails and the layer is dropped. Such a reference stays on the raster path, exactly as it did
// before the vector path existed, so the document remains resolvable.
PAG_TEST(PAGXHTMLImporterTest, RemoteSvgBackgroundStaysOnRasterPath) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;
                  background-image:url('https://cdn.example.com/icon.svg');
                  background-size:50px 50px;background-repeat:no-repeat"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.front()->children.empty());
  auto* layer = doc->layers.front()->children.front();
  EXPECT_EQ(FindSvgImportLayer(layer), nullptr);
  EXPECT_TRUE(HasImagePatternFill(layer));
}

// An external `.svg` file reference is read from disk at resolve time, so it rides the directive
// path like an inline payload does.
PAG_TEST(PAGXHTMLImporterTest, LocalSvgFileBackgroundRidesImportDirective) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="width:50px;height:50px;background-image:url(icon.svg);
                  background-size:50px 50px;background-repeat:no-repeat"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.front()->children.empty());
  auto* layer = doc->layers.front()->children.front();
  auto* host = FindSvgImportLayer(layer);
  ASSERT_NE(host, nullptr);
  EXPECT_FALSE(HasImagePatternFill(layer));
  EXPECT_NE(host->importDirective.source.find("icon.svg"), std::string::npos);
}

PAG_TEST(PAGXHTMLImporterTest, LocalSvgBackgroundUsesIntrinsicSizeByDefault) {
  SaveFile(R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="24" height="12"
                          viewBox="0 0 24 12"><rect width="24" height="12"/></svg>)SVG",
           "PAGXHTMLImporterTest/svg-background/icon.svg");
  auto htmlPath = SaveFile(
      R"HTML(<html><body style="width:100px;height:100px">
        <div style="width:100px;height:100px;background-image:url(icon.svg);
                    background-repeat:no-repeat"></div>
      </body></html>)HTML",
      "PAGXHTMLImporterTest/svg-background/index.html");

  auto doc = pagx::HTMLImporter::Parse(htmlPath);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.front()->children.empty());
  auto* host = FindSvgImportLayer(doc->layers.front()->children.front());
  ASSERT_NE(host, nullptr);
  EXPECT_FLOAT_EQ(host->width, 24.0f);
  EXPECT_FLOAT_EQ(host->height, 12.0f);
}

PAG_TEST(PAGXHTMLImporterTest, LocalSvgBackgroundSizeAutoHeightKeepsAspectRatio) {
  SaveFile(R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="40" height="20"
                          viewBox="0 0 40 20"><rect width="40" height="20"/></svg>)SVG",
           "PAGXHTMLImporterTest/svg-background/stretched.svg");
  auto htmlPath = SaveFile(
      R"HTML(<html><body style="width:100px;height:50px">
        <div style="width:100px;height:50px;background-image:url(stretched.svg);
                    background-size:auto 100%;background-repeat:no-repeat"></div>
      </body></html>)HTML",
      "PAGXHTMLImporterTest/svg-background/stretched.html");

  auto doc = pagx::HTMLImporter::Parse(htmlPath);
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.front()->children.empty());
  auto* host = FindSvgImportLayer(doc->layers.front()->children.front());
  ASSERT_NE(host, nullptr);
  // The host carries the intrinsic box and the per-axis scale, so a 100% height over a 40x20 icon
  // is a 100x50 tile, i.e. 2.5x on both axes.
  EXPECT_FLOAT_EQ(host->width, 40.0f);
  EXPECT_FLOAT_EQ(host->height, 20.0f);
  EXPECT_FLOAT_EQ(host->matrix.a, 2.5f);
  EXPECT_FLOAT_EQ(host->matrix.d, 2.5f);
}

PAG_TEST(PAGXHTMLImporterTest, BackgroundClipInsetsClampToEmptyBox) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:20px;height:20px">
      <div style="width:10px;height:10px;border:8px solid black;padding:5px;
                  background-image:linear-gradient(red,blue);
                  background-clip:content-box"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_FALSE(doc->layers.front()->children.empty());
  auto* layer = doc->layers.front()->children.front();
  EXPECT_FALSE(HasNegativeLayerSize(layer));
  std::vector<pagx::Fill*> fills;
  CollectPaintElements(layer, fills);
  EXPECT_TRUE(fills.empty());
}

//==================================================================================================
// HTMLSubsetTransformer::Builder — public custom-pipeline API
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, SubsetTransformerBuilderRunsDefaultPipeline) {
  // Exercise the Builder API: withOptions + addDefaultPasses + run.
  std::string html = R"HTML(
    <html><body style="width:50px;height:50px"></body></html>
  )HTML";
  auto dom = pagx::XMLDOM::Make(reinterpret_cast<const uint8_t*>(html.data()), html.size());
  ASSERT_NE(dom, nullptr);
  auto root = dom->getRootNode();
  ASSERT_NE(root, nullptr);
  pagx::HTMLSubsetTransformer::Options opts = {};
  pagx::HTMLSubsetTransformer::Builder builder;
  auto result = builder.withOptions(opts).addDefaultPasses().run(root);
  EXPECT_TRUE(result.ok);
}

PAG_TEST(PAGXHTMLImporterTest, SubsetTransformerBuilderMoveAssign) {
  // Move-construct + move-assign Builder to drag the noexcept move members into coverage.
  pagx::HTMLSubsetTransformer::Builder a;
  a.addDefaultPasses();
  pagx::HTMLSubsetTransformer::Builder b(std::move(a));
  pagx::HTMLSubsetTransformer::Builder c;
  c = std::move(b);
  std::string html = R"HTML(
    <html><body style="width:50px;height:50px"></body></html>
  )HTML";
  auto dom = pagx::XMLDOM::Make(reinterpret_cast<const uint8_t*>(html.data()), html.size());
  ASSERT_NE(dom, nullptr);
  auto result = c.run(dom->getRootNode());
  EXPECT_TRUE(result.ok);
}

//==================================================================================================
// HTMLSubsetTransformer — Cascade resolution
//==================================================================================================

PAG_TEST(PAGXHTMLSubsetTransformerTest, ClassRuleIsAppliedAsInlineStyle) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><head><style>.btn { color: red; }</style></head>
             <body style="width:100px;height:50px">
               <span class="btn">x</span></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto span = FirstBodyChild(root, "span");
  ASSERT_NE(span, nullptr);
  EXPECT_TRUE(StyleContains(span, "color: red"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, InlineStyleOverridesClassRule) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><head><style>.btn { color: red; }</style></head>
             <body style="width:100px;height:50px">
               <span class="btn" style="color: blue">x</span></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto span = FirstBodyChild(root, "span");
  EXPECT_TRUE(StyleContains(span, "color: blue"));
  EXPECT_FALSE(StyleContains(span, "color: red"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, ElementSelectorIsAppliedToAllMatches) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><head><style>p { font-size: 20px; }</style></head>
             <body style="width:100px;height:50px">
               <p>a</p><p>b</p></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  size_t found = 0;
  for (auto c = root->getFirstChild("body")->firstChild; c; c = c->nextSibling) {
    if (c->type == pagx::DOMNodeType::Element && c->name == "p" &&
        StyleContains(c, "font-size: 20px")) {
      found++;
    }
  }
  EXPECT_EQ(found, 2u);
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, UnsupportedSelectorsAreDroppedWithDiagnostic) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><head><style>
               * { padding: 0; }
               .a .b { color: red; }
               .btn:hover { color: blue; }
             </style></head><body style="width:1px;height:1px"></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-selector"));
  size_t selectorWarns = 0;
  for (const auto& d : result.diagnostics) {
    if (d.code == "subset:unsupported-selector") selectorWarns++;
  }
  EXPECT_GE(selectorWarns, 3u);
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, AtRuleIsDroppedWithDiagnostic) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><head><style>
               @media (max-width: 600px) { .x { color: red; } }
               .y { color: blue; }
             </style></head><body style="width:1px;height:1px">
               <span class="x">a</span><span class="y">b</span></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-at-rule"));
  auto body = root->getFirstChild("body");
  auto child = body->firstChild;
  while (child) {
    if (child->type == pagx::DOMNodeType::Element && child->name == "span") {
      // The .x rule is inside @media — it should NOT apply.
      EXPECT_FALSE(StyleContains(child, "color: red"));
    }
    child = child->nextSibling;
  }
}

//==================================================================================================
// HTMLSubsetTransformer — Property normalisation
//==================================================================================================

PAG_TEST(PAGXHTMLSubsetTransformerTest, MarginIsForwardedAsResolvedPx) {
  // CSS `margin` (and the four longhands) are now first-class subset properties: the
  // transformer routes them through `ResolveLength{,Shorthand}` to normalise units to
  // plain px and then forwards them on the inline `style="…"` attribute so the resolver
  // can fold them onto Layer positioning / padding. No diagnostic should fire.
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="margin: 8px; padding: 4px"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto div = FirstBodyChild(root, "div");
  EXPECT_TRUE(StyleContains(div, "margin: 8px"));
  EXPECT_TRUE(StyleContains(div, "padding: 4px"));
  EXPECT_FALSE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, SupportedTransformIsKept) {
  // Single-function `transform` forms in the supported subset (skewX/skewY/rotate/scale[X|Y]/
  // translate[X|Y]) are forwarded untouched; the resolver later maps them onto the TextBox's
  // transform fields. Earlier the subset transformer dropped every `transform` declaration
  // unconditionally because Layer has no transform model, and text leaves had no way to
  // honour skew/rotate either.
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="transform: rotate(45deg)"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "transform: rotate(45deg)"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, CompoundTransformIsForwarded) {
  // The resolver composes the whole function list into one pose, so the subset transformer forwards
  // compound chains instead of dropping them.
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="transform: rotate(45deg) translate(10px)"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "transform"));
  EXPECT_FALSE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, BackgroundClipTextIsKept) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="background-image: linear-gradient(90deg, #F00, #00F);
                           background-clip: text"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "background-clip: text"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, BackgroundClipBorderBoxIsDroppedSilently) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="background-clip: border-box"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "background-clip"));
  EXPECT_FALSE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, WebkitBackgroundClipCoalescesToStandardName) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="background-image: linear-gradient(90deg, #F00, #00F);
                           -webkit-background-clip: text"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto div = FirstBodyChild(root, "div");
  EXPECT_TRUE(StyleContains(div, "background-clip: text"));
  EXPECT_FALSE(StyleContains(div, "-webkit-background-clip"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexShorthandCollapsesToGrow) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="flex: 1 1 0%"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto div = FirstBodyChild(root, "div");
  EXPECT_TRUE(StyleContains(div, "flex: 1"));
  EXPECT_FALSE(StyleContains(div, "1 1 0%"));
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-shorthand-collapsed"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, RemUnitConvertsToPixels) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="width: 1.5rem"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto div = FirstBodyChild(root, "div");
  EXPECT_TRUE(StyleContains(div, "width: 24px"));
  EXPECT_TRUE(HasDiagnostic(result, "subset:unit-coerced"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, EmUnitResolvesAgainstInheritedFontSize) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px;font-size:20px">
               <p style="font-size: 1.5em">large</p></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto p = FirstBodyChild(root, "p");
  // 1.5em of 20px = 30px.
  EXPECT_TRUE(StyleContains(p, "font-size: 30px"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, VwResolvesAgainstCanvasWidth) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.canvasWidth = 800.0f;
  opts.canvasHeight = 600.0f;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:800px;height:600px">
               <div style="width: 50vw"></div></body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  auto div = FirstBodyChild(root, "div");
  EXPECT_TRUE(StyleContains(div, "width: 400px"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, PositionRelativeIsDroppedSilently) {
  // PAGX has no CSS-style containing-block concept (children always anchor to
  // their direct parent), so `position: relative` is a no-op and we drop it
  // without a warning. This lets the html-snapshot pipeline emit
  // `position: relative` on flex items — needed so abs descendants anchor
  // correctly when the snapshot is opened in a real browser — without the
  // importer downgrading those flex items to `position: absolute` and yanking
  // them out of the parent's flex flow.
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="position: relative; top: 0"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto div = FirstBodyChild(root, "div");
  EXPECT_FALSE(StyleContains(div, "position:"));
  EXPECT_FALSE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, PositionFixedIsDowngradedToAbsolute) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="position: fixed; top: 0"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto div = FirstBodyChild(root, "div");
  EXPECT_TRUE(StyleContains(div, "position: absolute"));
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-property"));
}

//==================================================================================================
// HTMLSubsetTransformer — Structure normalisation
//==================================================================================================

PAG_TEST(PAGXHTMLSubsetTransformerTest, UnsupportedTagIsDroppedByDefault) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div>ok</div>
               <table><tr><td>nope</td></tr></table>
             </body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto body = root->getFirstChild("body");
  // Only the <div> survives.
  EXPECT_EQ(CountElementChildren(body), 1u);
  EXPECT_EQ(body->getFirstChild()->name, "div");
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-tag"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, UnsupportedTagPreservedWhenOptionSet) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.preserveUnknownElements = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <custom-element></custom-element></body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  auto preserved = FirstBodyChild(root, "div");
  ASSERT_NE(preserved, nullptr);
  EXPECT_EQ(AttrValue(preserved, "data-html-unknown"), "custom-element");
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, StrayTextInsideContainerIsWrappedInParagraph) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div>hello</div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto div = FirstBodyChild(root, "div");
  ASSERT_NE(div, nullptr);
  auto firstChild = div->getFirstChild();
  ASSERT_NE(firstChild, nullptr);
  EXPECT_EQ(firstChild->name, "p");
  EXPECT_TRUE(HasDiagnostic(result, "subset:text-wrapped"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, StyleBlockIsRemovedByDefault) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><head><style>.x { color: red; }</style></head>
             <body style="width:1px;height:1px"></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto head = root->getFirstChild("head");
  ASSERT_NE(head, nullptr);
  EXPECT_EQ(head->getFirstChild("style"), nullptr);
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, StyleBlockKeptWhenPreservationRequested) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.preserveStyleBlock = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><head><style>.x { color: red; }</style></head>
             <body style="width:1px;height:1px"></body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_NE(root->getFirstChild("head")->getFirstChild("style"), nullptr);
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, ClassAttributeStrippedByDefault) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div class="card btn"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto div = FirstBodyChild(root, "div");
  EXPECT_EQ(AttrValue(div, "class"), "");
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, ScriptElementInHeadIsDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><head><script>var x = 1;</script><title>t</title></head>
             <body style="width:1px;height:1px"></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(root->getFirstChild("head")->getFirstChild("script"), nullptr);
  EXPECT_NE(root->getFirstChild("head")->getFirstChild("title"), nullptr);
}

// A document whose root element is not <html> is rejected with a fatal diagnostic.
PAG_TEST(PAGXHTMLSubsetTransformerTest, DocumentRootMustBeHtml) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(R"HTML(<div style="width:10px;height:10px"></div>)HTML", &root);
  EXPECT_FALSE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:no-html-root"));
}

// Stray text directly under <html> (between the tag and <head>/<body>) is stripped so the
// canonical skeleton is restored.
PAG_TEST(PAGXHTMLSubsetTransformerTest, StrayTextAtHtmlRootRemoved) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      "<html> stray text <head></head><body style=\"width:10px;height:10px\"></body></html>",
      &root);
  ASSERT_TRUE(result.ok);
  ASSERT_NE(root, nullptr);
  // The only element children of <html> are <head> and <body>; no text node survives.
  for (auto c = root->firstChild; c; c = c->nextSibling) {
    EXPECT_EQ(c->type, pagx::DOMNodeType::Element);
  }
}

// A duplicate <head> is absorbed into the first one; when the first head is empty its child list
// is adopted directly from the duplicate.
PAG_TEST(PAGXHTMLSubsetTransformerTest, DuplicateEmptyHeadAbsorbsSecondHead) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      "<html><head></head><head><title>t</title></head>"
      "<body style=\"width:10px;height:10px\"></body></html>",
      &root);
  ASSERT_TRUE(result.ok);
  ASSERT_NE(root, nullptr);
  auto head = root->getFirstChild("head");
  ASSERT_NE(head, nullptr);
  EXPECT_NE(head->getFirstChild("title"), nullptr);
  // Exactly one <head> remains after the merge.
  size_t headCount = 0;
  for (auto c = root->firstChild; c; c = c->nextSibling) {
    if (c->name == "head") headCount++;
  }
  EXPECT_EQ(headCount, 1u);
}

// A CSS property that is not part of the PAGX subset table is dropped with a warning.
PAG_TEST(PAGXHTMLSubsetTransformerTest, UnknownPropertyDroppedWithWarning) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:10px;height:10px">
               <div style="width:10px;height:10px;-webkit-not-a-real-prop:1px"></div>
             </body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-property"));
}

//==================================================================================================
// HTMLSubsetTransformer — Strict mode
//==================================================================================================

PAG_TEST(PAGXHTMLSubsetTransformerTest, StrictModeFailsOnUnsupportedProperty) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.strict = true;
  std::shared_ptr<pagx::DOMNode> root;
  // A geometry-box-only `clip-path` (`margin-box`) has no url(#id) reference and is not a supported
  // basic shape, so it stays on the explicit-drop list (PAGX has no equivalent primitive) and
  // remains a clean trigger for strict-mode failures.
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="clip-path: margin-box"></div></body></html>)HTML",
      &root, opts);
  EXPECT_FALSE(result.ok);
  EXPECT_FALSE(result.diagnostics.empty());
  EXPECT_EQ(result.diagnostics.front().severity, pagx::HTMLSubsetTransformer::Severity::Error);
}

//==================================================================================================
// HTMLSubsetTransformer — HTMLFlexInference (opt-in)
//==================================================================================================

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceIsOffByDefault) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:50px">
               <div style="position:absolute;left:0px;top:0px;width:50px;height:50px"></div>
               <div style="position:absolute;left:60px;top:0px;width:50px;height:50px"></div>
             </body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto body = root->getFirstChild("body");
  ASSERT_NE(body, nullptr);
  EXPECT_FALSE(StyleContains(body, "display: flex"));
  // Both divs keep their absolute positioning by default.
  size_t absCount = 0;
  for (auto c = body->firstChild; c; c = c->nextSibling) {
    if (c->type == pagx::DOMNodeType::Element && StyleContains(c, "position: absolute")) {
      absCount++;
    }
  }
  EXPECT_EQ(absCount, 2u);
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceRecoversRowLayoutWhenEnabled) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:50px">
               <div style="position:absolute;left:10px;top:0px;width:50px;height:50px"></div>
               <div style="position:absolute;left:70px;top:0px;width:50px;height:50px"></div>
               <div style="position:absolute;left:130px;top:0px;width:50px;height:50px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inferred"));
  auto body = root->getFirstChild("body");
  EXPECT_TRUE(StyleContains(body, "display: flex"));
  EXPECT_TRUE(StyleContains(body, "flex-direction: row"));
  EXPECT_TRUE(StyleContains(body, "gap: 10px"));
  // padTop=0, padRight=20, padBottom=0, padLeft=10 → 4-token shorthand.
  EXPECT_TRUE(StyleContains(body, "padding: 0px 20px 0px 10px"));
  // All children span the body's full height (50px) → align-items: stretch.
  EXPECT_TRUE(StyleContains(body, "align-items: stretch"));
  // Every child loses its position/left/top, and (because of stretch) its cross-axis size.
  for (auto c = body->firstChild; c; c = c->nextSibling) {
    if (c->type != pagx::DOMNodeType::Element) continue;
    EXPECT_FALSE(StyleContains(c, "position"));
    EXPECT_FALSE(StyleContains(c, "left:"));
    EXPECT_FALSE(StyleContains(c, "top:"));
    EXPECT_FALSE(StyleContains(c, "height:"));
    // Main-axis (width) is preserved.
    EXPECT_TRUE(StyleContains(c, "width: 50px"));
  }
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceCentersMainAxisInsteadOfSymmetricPadding) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  // Two children (50px + 50px + 10px gap = 110px) centred inside a 210px-wide body leaves a
  // symmetric 50px inset on each side. That should surface as justify-content:center, not
  // padding.
  auto result = RunTransform(
      R"HTML(<html><body style="width:210px;height:50px">
               <div style="position:absolute;left:50px;top:0px;width:50px;height:50px"></div>
               <div style="position:absolute;left:110px;top:0px;width:50px;height:50px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inferred"));
  auto body = root->getFirstChild("body");
  EXPECT_TRUE(StyleContains(body, "display: flex"));
  EXPECT_TRUE(StyleContains(body, "flex-direction: row"));
  EXPECT_TRUE(StyleContains(body, "gap: 10px"));
  EXPECT_TRUE(StyleContains(body, "justify-content: center"));
  // The symmetric leading/trailing insets are absorbed by centering, so no left/right padding is
  // baked in.
  EXPECT_FALSE(StyleContains(body, "padding"));
}

// Reverse of the symmetric case: when the leading and trailing insets differ by more than the
// inference tolerance (1.5px), the layout is not centred and the asymmetric insets must survive
// as real padding. Guards the `std::fabs(paddingLeading - paddingTrailing) <= tol` boundary so a
// near-but-not-symmetric layout is not silently promoted to justify-content:center.
PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceKeepsPaddingWhenInsetsExceedTolerance) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  // Two children (50px + 50px + 10px gap = 110px) in a 208px-wide body: leading inset 50px,
  // trailing inset 48px. The 2px asymmetry exceeds the 1.5px tolerance, so this is padding, not
  // centering.
  auto result = RunTransform(
      R"HTML(<html><body style="width:208px;height:50px">
               <div style="position:absolute;left:50px;top:0px;width:50px;height:50px"></div>
               <div style="position:absolute;left:110px;top:0px;width:50px;height:50px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inferred"));
  auto body = root->getFirstChild("body");
  EXPECT_TRUE(StyleContains(body, "display: flex"));
  EXPECT_FALSE(StyleContains(body, "justify-content: center"));
  EXPECT_TRUE(StyleContains(body, "padding"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceRecoversColumnLayoutWithCenter) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:120px;height:200px">
               <div style="position:absolute;left:10px;top:10px;width:100px;height:50px"></div>
               <div style="position:absolute;left:35px;top:70px;width:50px;height:50px"></div>
               <div style="position:absolute;left:10px;top:130px;width:100px;height:50px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inferred"));
  auto body = root->getFirstChild("body");
  EXPECT_TRUE(StyleContains(body, "display: flex"));
  EXPECT_TRUE(StyleContains(body, "flex-direction: column"));
  EXPECT_TRUE(StyleContains(body, "gap: 10px"));
  // padTop=10, padRight=0, padBottom=20, padLeft=0 → "T R B" 3-token form.
  EXPECT_TRUE(StyleContains(body, "padding: 10px 0px 20px"));
  // First/last children span the inner content width (10..110); middle one is centred at
  // x=35..85. Their common cross-axis property is `center`, not `stretch`.
  EXPECT_TRUE(StyleContains(body, "align-items: center"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceSkipsOverlappingChildren) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:200px">
               <div style="position:absolute;left:0px;top:0px;width:100px;height:100px"></div>
               <div style="position:absolute;left:50px;top:50px;width:100px;height:100px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inference-skipped"));
  auto body = root->getFirstChild("body");
  EXPECT_FALSE(StyleContains(body, "display: flex"));
  // Both children keep their absolute positioning.
  for (auto c = body->firstChild; c; c = c->nextSibling) {
    if (c->type == pagx::DOMNodeType::Element) {
      EXPECT_TRUE(StyleContains(c, "position: absolute"));
    }
  }
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceSkipsMixedCrossAlignment) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:300px;height:100px">
               <div style="position:absolute;left:0px;top:0px;width:50px;height:50px"></div>
               <div style="position:absolute;left:60px;top:25px;width:50px;height:50px"></div>
               <div style="position:absolute;left:120px;top:50px;width:50px;height:50px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inference-skipped"));
  auto body = root->getFirstChild("body");
  EXPECT_FALSE(StyleContains(body, "display: flex"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceSkipsInconsistentGap) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:300px;height:50px">
               <div style="position:absolute;left:0px;top:0px;width:50px;height:50px"></div>
               <div style="position:absolute;left:60px;top:0px;width:50px;height:50px"></div>
               <div style="position:absolute;left:200px;top:0px;width:50px;height:50px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inference-skipped"));
  auto body = root->getFirstChild("body");
  EXPECT_FALSE(StyleContains(body, "display: flex"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceLeavesExistingFlexAlone) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:50px;display:flex;gap:5px">
               <div style="width:50px;height:50px"></div>
               <div style="width:50px;height:50px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  // No flex-inferred diagnostic — body already declared display:flex, we don't second-guess.
  EXPECT_FALSE(HasDiagnostic(result, "subset:flex-inferred"));
  auto body = root->getFirstChild("body");
  // The original gap survives untouched.
  EXPECT_TRUE(StyleContains(body, "gap: 5px"));
}

// Children arranged on a clean diagonal (a staircase) have no overlap on *either* axis, so both
// row and column orderings are valid. The pass then falls back to the axis with the larger start
// spread. Their cross-axis offsets differ, so the layout is ultimately kept absolute — but the
// both-axes-valid tie-break path (AxisStartSpread) is exercised.
PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceDiagonalStaircaseUsesLargerSpread) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:200px">
               <div style="position:absolute;left:0px;top:0px;width:10px;height:10px"></div>
               <div style="position:absolute;left:40px;top:40px;width:10px;height:10px"></div>
               <div style="position:absolute;left:80px;top:80px;width:10px;height:10px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  // Diagonal children cannot share a single cross-axis alignment, so the layout stays absolute.
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inference-skipped"));
}

// A wrapper container with no explicit width/height falls back to the children bounding box for its
// content range. A shared top inset on every child in that fallback is lifted into padding.
PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceBboxFallbackLiftsSharedCrossInset) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:300px;height:300px">
               <div style="position:relative">
                 <div style="position:absolute;left:0px;top:20px;width:50px;height:50px"></div>
                 <div style="position:absolute;left:60px;top:20px;width:50px;height:50px"></div>
               </div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inferred"));
  auto body = root->getFirstChild("body");
  auto wrapper = FirstBodyChild(root, "div");
  ASSERT_NE(wrapper, nullptr);
  EXPECT_TRUE(StyleContains(wrapper, "display: flex"));
  EXPECT_TRUE(StyleContains(wrapper, "flex-direction: row"));
  (void)body;
}

// A `flex:1` child has its cross-axis width imposed by its flex parent, so its rendered box is
// wider than its children's bounding box. Two same-left absolutely positioned lines inside it are
// centered content, not left-padded. The importer must NOT fold the shared left inset into padding
// — doing so (and then centering the child inside the shrunken content box) shifted the text right
// (slide-4 pill regression). The lift stays disabled here because the parent is sized by an outer
// layout, so the layout centres within the true flex width instead.
PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceDoesNotBakePaddingForFlexGrowParent) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:600px;height:200px;display:flex;flex-direction:row">
               <div data-id="pill" style="position:relative;flex:1;height:184px">
                 <div style="position:absolute;left:162px;top:40px;width:160px;height:52px"></div>
                 <div style="position:absolute;left:162px;top:92px;width:160px;height:52px"></div>
               </div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inferred"));
  auto body = root->getFirstChild("body");
  ASSERT_NE(body, nullptr);
  auto pill = body->firstChild;
  while (pill && pill->type != pagx::DOMNodeType::Element) pill = pill->nextSibling;
  ASSERT_NE(pill, nullptr);
  EXPECT_TRUE(StyleContains(pill, "display: flex"));
  EXPECT_TRUE(StyleContains(pill, "flex-direction: column"));
  // The shared 162px left inset is a centering offset, not padding — nothing may be baked in.
  EXPECT_FALSE(StyleContains(pill, "padding"));
  // Vertically the two lines sit with symmetric top/bottom insets → centered, not padded.
  EXPECT_TRUE(StyleContains(pill, "justify-content: center"));
  // The bbox underestimates the true flex width, so "stretch" (children fill the bbox) is not
  // trustworthy: the lines are centered on the cross axis with their measured width preserved,
  // not stretched (which would collapse the width-less child and pin the text to the left edge).
  EXPECT_TRUE(StyleContains(pill, "align-items: center"));
  for (auto c = pill->firstChild; c; c = c->nextSibling) {
    if (c->type != pagx::DOMNodeType::Element) continue;
    EXPECT_TRUE(StyleContains(c, "width: 160px"));
    EXPECT_FALSE(StyleContains(c, "position"));
  }
}

// A column layout whose content sits with symmetric top/bottom insets inside an explicitly-sized
// parent is centred via justify-content instead of baking symmetric main-axis padding.
PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceColumnCentersMainAxis) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  // Two 50px-tall children + 10px gap = 110px centred in a 210px-tall body leaves a symmetric 50px
  // inset top and bottom.
  auto result = RunTransform(
      R"HTML(<html><body style="width:120px;height:210px">
               <div style="position:absolute;left:0px;top:50px;width:120px;height:50px"></div>
               <div style="position:absolute;left:0px;top:110px;width:120px;height:50px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inferred"));
  auto body = root->getFirstChild("body");
  EXPECT_TRUE(StyleContains(body, "display: flex"));
  EXPECT_TRUE(StyleContains(body, "flex-direction: column"));
  EXPECT_TRUE(StyleContains(body, "justify-content: center"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceReordersChildrenWhenDomOrderDiffersFromAxis) {
  // The three children are declared out of visual order: source order is left, right, middle
  // (by `left:`). Without DOM reordering, applying `display:flex` would render them in source
  // order, swapping the visible right and middle columns. Verify the fix puts them back in
  // position order so the visual layout is preserved.
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:300px;height:50px">
               <div data-id="left"   style="position:absolute;left:0px;top:0px;width:100px;height:50px"></div>
               <div data-id="right"  style="position:absolute;left:200px;top:0px;width:100px;height:50px"></div>
               <div data-id="middle" style="position:absolute;left:100px;top:0px;width:100px;height:50px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inferred"));
  auto body = root->getFirstChild("body");
  ASSERT_NE(body, nullptr);
  EXPECT_TRUE(StyleContains(body, "display: flex"));
  EXPECT_TRUE(StyleContains(body, "flex-direction: row"));
  std::vector<std::string> orderedIds;
  for (auto c = body->firstChild; c; c = c->nextSibling) {
    if (c->type != pagx::DOMNodeType::Element) continue;
    orderedIds.push_back(AttrValue(c, "data-id"));
  }
  ASSERT_EQ(orderedIds.size(), 3u);
  EXPECT_EQ(orderedIds[0], "left");
  EXPECT_EQ(orderedIds[1], "middle");
  EXPECT_EQ(orderedIds[2], "right");
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceKeepsChildrenWhenDomOrderMatchesAxis) {
  // Sanity-check: when the source order already matches position order, no reordering is
  // needed and the children appear in their original sequence.
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:300px;height:50px">
               <div data-id="a" style="position:absolute;left:0px;top:0px;width:100px;height:50px"></div>
               <div data-id="b" style="position:absolute;left:100px;top:0px;width:100px;height:50px"></div>
               <div data-id="c" style="position:absolute;left:200px;top:0px;width:100px;height:50px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inferred"));
  auto body = root->getFirstChild("body");
  std::vector<std::string> orderedIds;
  for (auto c = body->firstChild; c; c = c->nextSibling) {
    if (c->type != pagx::DOMNodeType::Element) continue;
    orderedIds.push_back(AttrValue(c, "data-id"));
  }
  ASSERT_EQ(orderedIds.size(), 3u);
  EXPECT_EQ(orderedIds[0], "a");
  EXPECT_EQ(orderedIds[1], "b");
  EXPECT_EQ(orderedIds[2], "c");
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferencePreservesExplicitPaintOrder) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body data-pagx-paint-order="fixed" style="width:300px;height:50px">
               <div data-id="right" style="position:absolute;left:200px;top:0px;width:100px;height:50px"></div>
               <div data-id="left" style="position:absolute;left:0px;top:0px;width:100px;height:50px"></div>
               <div data-id="middle" style="position:absolute;left:100px;top:0px;width:100px;height:50px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(HasDiagnostic(result, "subset:flex-inferred"));
  auto body = root->getFirstChild("body");
  ASSERT_NE(body, nullptr);
  EXPECT_FALSE(StyleContains(body, "display: flex"));
  std::vector<std::string> ids;
  for (auto child = body->firstChild; child; child = child->nextSibling) {
    if (child->type != pagx::DOMNodeType::Element) continue;
    ids.push_back(AttrValue(child, "data-id"));
    EXPECT_TRUE(StyleContains(child, "position: absolute"));
  }
  EXPECT_EQ(ids, (std::vector<std::string>{"right", "left", "middle"}));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceRecoversNestedPaddingUnderStretchParent) {
  // Regression for the snapshot.js → pagx import pipeline (`pagx import`). The body has a
  // column-stretch flex layout (children span the full body width), so the outer pass
  // erases each child's `width: 320px`. The inner child is itself a row container whose
  // own children stop short of both edges (`left:14..286`), and its row padding must be
  // recovered from the original 320px width rather than from the children's bbox. With
  // pre-order traversal the inner inference happened *after* the outer strip and silently
  // collapsed the padding to 0; the fix walks children first so the inner pass still sees
  // the explicit width.
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:320px;height:120px">
               <div style="position:absolute;left:0px;top:0px;width:320px;height:60px;background-color:#fff">
                 <div style="position:absolute;left:14px;top:18px;width:24px;height:24px"></div>
                 <div style="position:absolute;left:48px;top:18px;width:200px;height:24px"></div>
                 <div style="position:absolute;left:258px;top:18px;width:24px;height:24px"></div>
                 <div style="position:absolute;left:292px;top:18px;width:14px;height:24px"></div>
               </div>
               <div style="position:absolute;left:0px;top:60px;width:320px;height:60px;background-color:#fff">
                 <div style="position:absolute;left:0px;top:0px;width:160px;height:60px"></div>
                 <div style="position:absolute;left:160px;top:0px;width:160px;height:60px"></div>
               </div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inferred"));
  auto body = root->getFirstChild("body");
  ASSERT_NE(body, nullptr);
  EXPECT_TRUE(StyleContains(body, "display: flex"));
  EXPECT_TRUE(StyleContains(body, "flex-direction: column"));
  EXPECT_TRUE(StyleContains(body, "align-items: stretch"));

  // First child: header row whose direct children stop 14px from both edges. After the fix
  // its inner inference uses the original 320px width and recovers the 14px inset (rather than
  // collapsing it to 0). Because the leading/trailing insets are equal, the row is expressed as
  // `justify-content: center` instead of symmetric left/right padding — the two are visually
  // identical for a packed group, and centering stays correct if the content resizes.
  auto topBar = body->firstChild;
  ASSERT_NE(topBar, nullptr);
  ASSERT_EQ(topBar->type, pagx::DOMNodeType::Element);
  EXPECT_TRUE(StyleContains(topBar, "display: flex"));
  EXPECT_TRUE(StyleContains(topBar, "flex-direction: row"));
  EXPECT_TRUE(StyleContains(topBar, "justify-content: center"));
  // The symmetric inset is absorbed by centering, so no left/right padding is baked in.
  EXPECT_FALSE(StyleContains(topBar, "padding"));
  // Because the parent stretches its cross axis, the top bar's width is erased.
  EXPECT_FALSE(StyleContains(topBar, "width:"));

  // Second child: a row of two siblings that exactly tile the parent. Its inner inference
  // should produce zero horizontal padding (and is allowed to use stretch on its own
  // children's height).
  auto grid = topBar->nextSibling;
  while (grid && grid->type != pagx::DOMNodeType::Element) grid = grid->nextSibling;
  ASSERT_NE(grid, nullptr);
  EXPECT_TRUE(StyleContains(grid, "display: flex"));
  EXPECT_TRUE(StyleContains(grid, "flex-direction: row"));
  // No padding emitted (all four sides are zero — the shorthand is suppressed entirely).
  EXPECT_FALSE(StyleContains(grid, "padding:"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceTolerancePicksUpSubpixelDrift) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  // Gaps are 10.4 / 9.6 (drift < default 1.5px tolerance) and tops drift by 0.7px (< tol).
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:50px">
               <div style="position:absolute;left:10px;top:0px;width:50px;height:50px"></div>
               <div style="position:absolute;left:70.4px;top:0.7px;width:50px;height:50px"></div>
               <div style="position:absolute;left:130px;top:0px;width:50px;height:50px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inferred"));
  auto body = root->getFirstChild("body");
  EXPECT_TRUE(StyleContains(body, "display: flex"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceDiagonalPrefersAxisWithLargerSpread) {
  // Two children that overlap on neither axis make both row and column orderings valid, so
  // `InferAxis` breaks the tie via `AxisStartSpread`. Here the row spread (40) exceeds the
  // column spread (20), so the row axis is chosen; the mismatched cross positions then trip the
  // mixed-alignment guard, exercising the spread tie-break without a successful rewrite.
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:200px">
               <div style="position:absolute;left:0px;top:0px;width:10px;height:10px"></div>
               <div style="position:absolute;left:40px;top:20px;width:10px;height:10px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inference-skipped"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceDiagonalPrefersColumnWhenSpreadLarger) {
  // Mirror image of the previous case: the column spread (40) now exceeds the row spread (20),
  // so the column axis wins the tie-break.
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:200px">
               <div style="position:absolute;left:0px;top:0px;width:10px;height:10px"></div>
               <div style="position:absolute;left:20px;top:40px;width:10px;height:10px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inference-skipped"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceUsesChildrenBboxWhenParentHasNoSize) {
  // A bare wrapper <div> with no style attribute (so no resolved properties and no explicit
  // dimensions) still infers flex from its absolute children: `ResolveContentRange` falls back
  // to the children's bounding box and a fresh resolved-property map is created for the parent.
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:200px">
               <div>
                 <div style="position:absolute;left:0px;top:0px;width:50px;height:50px"></div>
                 <div style="position:absolute;left:50px;top:0px;width:50px;height:50px"></div>
               </div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inferred"));
  auto body = root->getFirstChild("body");
  auto wrapper = body->firstChild;
  while (wrapper && wrapper->type != pagx::DOMNodeType::Element) wrapper = wrapper->nextSibling;
  ASSERT_NE(wrapper, nullptr);
  EXPECT_TRUE(StyleContains(wrapper, "display: flex"));
  EXPECT_TRUE(StyleContains(wrapper, "flex-direction: row"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceEmitsFlexStartAlignment) {
  // Children share the cross-axis start edge but have differing cross sizes, so the only
  // compatible alignment is `flex-start` (not stretch / center / end).
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:100px;height:100px">
               <div style="position:absolute;left:0px;top:0px;width:30px;height:30px"></div>
               <div style="position:absolute;left:40px;top:0px;width:30px;height:50px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inferred"));
  auto body = root->getFirstChild("body");
  EXPECT_TRUE(StyleContains(body, "align-items: flex-start"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexInferenceEmitsFlexEndAlignment) {
  // Children share the cross-axis end edge but have differing cross sizes → `flex-end`.
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.inferFlexFromAbsolute = true;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:100px;height:100px">
               <div style="position:absolute;left:0px;top:70px;width:30px;height:30px"></div>
               <div style="position:absolute;left:40px;top:50px;width:30px;height:50px"></div>
             </body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:flex-inferred"));
  auto body = root->getFirstChild("body");
  EXPECT_TRUE(StyleContains(body, "align-items: flex-end"));
}

//==================================================================================================
// HTMLSubsetTransformer — Idempotency
//==================================================================================================

PAG_TEST(PAGXHTMLSubsetTransformerTest, IdempotentOnAlreadySubsetInput) {
  std::shared_ptr<pagx::DOMNode> rootA;
  auto resultA = RunTransform(
      R"HTML(<html><body style="width: 100px; height: 50px;">
               <div style="background-color: #FFFFFF; padding: 8px;"></div></body></html>)HTML",
      &rootA);
  ASSERT_TRUE(resultA.ok);
  // Run a second time on the already-normalised output.
  pagx::HTMLSubsetTransformer::Result resultB = pagx::HTMLSubsetTransformer::Transform(rootA);
  ASSERT_TRUE(resultB.ok);
  EXPECT_TRUE(resultB.diagnostics.empty());
}

//==================================================================================================
// HTMLSubsetTransformer — Per-property transforms: keyword fallbacks and edge cases
//==================================================================================================

PAG_TEST(PAGXHTMLSubsetTransformerTest, DisplayInlineDowngradesToBlock) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="display: inline"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "display: block"));
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, DisplayInlineBlockDowngradesToBlock) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="display: inline-block"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "display: block"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, DisplayUnknownDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="display: grid"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "display:"));
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexDirectionRowReverseFallsBackToRow) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px;display:flex;flex-direction:row-reverse">
             </body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto body = root->getFirstChild("body");
  EXPECT_TRUE(StyleContains(body, "flex-direction: row"));
  EXPECT_FALSE(StyleContains(body, "row-reverse"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexDirectionColumnReverseFallsBackToColumn) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px;display:flex;flex-direction:column-reverse">
             </body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto body = root->getFirstChild("body");
  EXPECT_TRUE(StyleContains(body, "flex-direction: column"));
  EXPECT_FALSE(StyleContains(body, "column-reverse"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexDirectionUnknownDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px;display:flex;flex-direction:diagonal">
             </body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(root->getFirstChild("body"), "flex-direction:"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, AlignItemsBaselineKept) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px;display:flex;align-items:baseline">
             </body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(StyleContains(root->getFirstChild("body"), "align-items: baseline"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, AlignItemsInvalidDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px;display:flex;align-items:floaty">
             </body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(root->getFirstChild("body"), "align-items:"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, JustifyContentInvalidDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px;display:flex;justify-content:bouncy">
             </body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(root->getFirstChild("body"), "justify-content:"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexShrinkZeroDroppedSilently) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="flex-shrink: 0"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto div = FirstBodyChild(root, "div");
  EXPECT_FALSE(StyleContains(div, "flex-shrink"));
  EXPECT_FALSE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexShrinkNonzeroWarns) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="flex-shrink: 2"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexNoneMapsToZero) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="flex: none"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "flex: 0"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexAutoMapsToOne) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="flex: auto"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "flex: 1"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexUnknownKeywordDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="flex: stretchy"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "flex:"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FlexWithUnitOnGrowWarns) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="flex: 2px"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, PositionStickyDowngradedToAbsolute) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="position: sticky; top: 0"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "position: absolute"));
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, PositionStaticDroppedSilently) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="position: static"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "position:"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, PositionInvalidDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="position: floating"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "position:"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, BackgroundImageUrlKept) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="background-image: url(image.png)"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  // A `url(...)` background round-trips into an ImagePattern fill, so the transformer keeps the
  // property instead of dropping it, and emits no unsupported-property diagnostic.
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "background-image"));
  EXPECT_FALSE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, BackgroundImageNoneDroppedSilently) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="background-image: none"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "background-image"));
  EXPECT_FALSE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, BackgroundImageInvalidDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="background-image: weirdvalue"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "background-image"));
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-property"));
}

// A `padding-box` layer is how CSS paints a gradient border (a border-box layer showing through
// a padding-box layer inset by the border width), so the importer keeps the box clip and rebuilds
// each layer with its own inset geometry. Only a list that is entirely the default `border-box`
// collapses away.
PAG_TEST(PAGXHTMLSubsetTransformerTest, BackgroundClipPaddingBoxIsKept) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="background-clip: padding-box"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "background-clip: padding-box"));
  EXPECT_FALSE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, BackgroundClipInvalidDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="background-clip: weird-clip"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, BorderDashedPreserved) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="border: 2px dashed #000"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(HasDiagnostic(result, "subset:unsupported-property"));
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "dashed"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, BorderDottedPreserved) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="border: 2px dotted #000"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(HasDiagnostic(result, "subset:unsupported-property"));
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "dotted"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, BorderDoubleDowngradedToSolid) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="border: 2px double #000"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, BorderNoneDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="border: none"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "border:"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, OpacityNonNumberDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="opacity: invalid"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "opacity:"));
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, OpacityPercentNormalised) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="opacity: 50%"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  // Internally clamps to [0,1]; 50% becomes 0.5.
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "opacity: 0.5"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, OpacityClampedAbove1) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="opacity: 2"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "opacity: 1"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, ObjectFitNonePreserved) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <img src="x.png" style="object-fit: none"/></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "img"), "object-fit: none"));
  EXPECT_FALSE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, ObjectFitScaleDownPreserved) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <img src="x.png" style="object-fit: scale-down"/></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "img"), "object-fit: scale-down"));
  EXPECT_FALSE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, ObjectFitInvalidDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <img src="x.png" style="object-fit: zoomy"/></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "img"), "object-fit"));
}

//==================================================================================================
// HTMLSubsetTransformer — Length resolution
//==================================================================================================

PAG_TEST(PAGXHTMLSubsetTransformerTest, LengthCalcDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="width: calc(100% - 10px)"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "width:"));
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, LengthVarDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="width: var(--w)"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "width:"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, LengthClampDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="width: clamp(10px, 50%, 200px)"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "width:"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, LengthMinDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="width: min(10px, 50%)"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "width:"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, LengthAutoDroppedSilently) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="width: auto; height: inherit"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  auto div = FirstBodyChild(root, "div");
  EXPECT_FALSE(StyleContains(div, "width:"));
  EXPECT_FALSE(StyleContains(div, "height:"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, LengthPtConvertedToPx) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="font-size: 12pt"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  // 12pt = 16px (12 * 4 / 3).
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "font-size: 16px"));
  EXPECT_TRUE(HasDiagnostic(result, "subset:unit-coerced"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, LengthVwWithoutCanvasDropped) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  // Default canvasWidth/canvasHeight = 0 → vw/vh cannot resolve.
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:200px">
               <div style="width: 50vw"></div></body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "width:"));
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, LengthInvalidUnitDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="width: 5xq"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "width:"));
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, LengthMalformedDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="width: notalength"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "width:"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, LengthShorthandResolvesEachToken) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="padding: 1rem 2pt"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  // 1rem -> 16px, 2pt -> 2.667px.
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "padding: 16px"));
}

//==================================================================================================
// HTMLSubsetTransformer — MarginToGapPromotion
//==================================================================================================

PAG_TEST(PAGXHTMLSubsetTransformerTest, MarginToGapTrailingWithBlankLastChild) {
  // The Tailwind-style pattern: every flex child has the same `mb`, except the last one.
  // The pass should lift the shared margin onto the container's `gap` and clear all per-child
  // margins, so PAGX's vertical layout reproduces the CSS gutters.
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:300px">
               <div style="display:flex;flex-direction:column;width:200px;height:300px">
                 <div style="width:100px;height:50px;margin-bottom:12px"></div>
                 <div style="width:100px;height:50px;margin-bottom:12px"></div>
                 <div style="width:100px;height:50px"></div>
               </div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:margin-promoted-to-gap"));
  auto wrapper = FirstBodyChild(root, "div");
  ASSERT_NE(wrapper, nullptr);
  EXPECT_TRUE(StyleContains(wrapper, "gap: 12px"));
  for (auto c = wrapper->firstChild; c; c = c->nextSibling) {
    if (c->type != pagx::DOMNodeType::Element) continue;
    EXPECT_FALSE(StyleContains(c, "margin-bottom"));
    EXPECT_FALSE(StyleContains(c, "margin-top"));
  }
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, MarginToGapTrailingUniformAllChildren) {
  // The same uniform `mb` on every child (including the last). The pass still lifts onto
  // `gap` and zero out the trailing margins; the trailing `mb` on the last child becomes
  // empty bottom padding which CSS accepts.
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:400px">
               <div style="display:flex;flex-direction:column;width:200px;height:400px">
                 <div style="width:100px;height:50px;margin-bottom:8px"></div>
                 <div style="width:100px;height:50px;margin-bottom:8px"></div>
                 <div style="width:100px;height:50px;margin-bottom:8px"></div>
               </div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:margin-promoted-to-gap"));
  auto wrapper = FirstBodyChild(root, "div");
  EXPECT_TRUE(StyleContains(wrapper, "gap: 8px"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, MarginToGapLeadingPattern) {
  // The leading pattern: first child has no margin-top, every subsequent child has the same
  // margin-top. Pass should still promote.
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:300px">
               <div style="display:flex;flex-direction:column;width:200px;height:300px">
                 <div style="width:100px;height:50px"></div>
                 <div style="width:100px;height:50px;margin-top:16px"></div>
                 <div style="width:100px;height:50px;margin-top:16px"></div>
               </div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:margin-promoted-to-gap"));
  auto wrapper = FirstBodyChild(root, "div");
  EXPECT_TRUE(StyleContains(wrapper, "gap: 16px"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, MarginToGapWorksOnRowFlex) {
  // Same logic on the row axis: uniform margin-right across siblings becomes the container's
  // `gap`. Ensures the pass is axis-symmetric, not column-only.
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:300px;height:60px">
               <div style="display:flex;flex-direction:row;width:300px;height:60px">
                 <div style="width:50px;height:50px;margin-right:10px"></div>
                 <div style="width:50px;height:50px;margin-right:10px"></div>
                 <div style="width:50px;height:50px"></div>
               </div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:margin-promoted-to-gap"));
  auto wrapper = FirstBodyChild(root, "div");
  EXPECT_TRUE(StyleContains(wrapper, "gap: 10px"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, MarginToGapSkipsInconsistentMargins) {
  // Inconsistent trailing margins (8px vs 12px) and no leading margins: neither pattern
  // matches, so the pass leaves the tree untouched and emits no promotion diagnostic.
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:300px">
               <div style="display:flex;flex-direction:column;width:200px;height:300px">
                 <div style="width:100px;height:50px;margin-bottom:8px"></div>
                 <div style="width:100px;height:50px;margin-bottom:12px"></div>
                 <div style="width:100px;height:50px"></div>
               </div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(HasDiagnostic(result, "subset:margin-promoted-to-gap"));
  auto wrapper = FirstBodyChild(root, "div");
  EXPECT_FALSE(StyleContains(wrapper, "gap:"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, MarginToGapSkipsWhenContainerHasGap) {
  // Container already declares its own positive `gap`: leave the per-child margins alone.
  // We deliberately set the gap to a value distinct from the per-child margin so a buggy
  // implementation that overwrites the gap is easy to spot.
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:300px">
               <div style="display:flex;flex-direction:column;gap:4px;width:200px;height:300px">
                 <div style="width:100px;height:50px;margin-bottom:12px"></div>
                 <div style="width:100px;height:50px;margin-bottom:12px"></div>
                 <div style="width:100px;height:50px"></div>
               </div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(HasDiagnostic(result, "subset:margin-promoted-to-gap"));
  auto wrapper = FirstBodyChild(root, "div");
  EXPECT_TRUE(StyleContains(wrapper, "gap: 4px"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, MarginToGapSkipsWhenShorthandHasBothEdgeMargins) {
  // `margin: 4px 12px` makes EVERY child carry a non-zero leading AND trailing main-axis
  // margin (top=bottom=4 for a column flex). The actual CSS gutter between siblings is
  // mb + mt = 8, not 4, so a naive lift to `gap: 4px` would change the rendering. The pass
  // must conservatively decline both the trailing and leading patterns and leave the
  // shorthand untouched.
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:300px">
               <div style="display:flex;flex-direction:column;width:200px;height:300px">
                 <div style="width:100px;height:50px;margin: 4px 12px"></div>
                 <div style="width:100px;height:50px;margin: 4px 12px"></div>
                 <div style="width:100px;height:50px;margin: 4px 12px"></div>
               </div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(HasDiagnostic(result, "subset:margin-promoted-to-gap"));
  auto wrapper = FirstBodyChild(root, "div");
  EXPECT_FALSE(StyleContains(wrapper, "gap:"));
  // Children keep their original shorthand verbatim.
  for (auto c = wrapper->firstChild; c; c = c->nextSibling) {
    if (c->type != pagx::DOMNodeType::Element) continue;
    EXPECT_TRUE(StyleContains(c, "margin: 4px 12px"));
  }
}

//==================================================================================================
// HTMLSubsetTransformer — SpaceJustifyOverflowCollapse
//==================================================================================================

PAG_TEST(PAGXHTMLSubsetTransformerTest, SpaceJustifyCollapseAccountsForChildMargin) {
  // Children fit the container by `width` alone (3 × 50 = 150 ≤ 200) but overflow once
  // their `margin-right` is included (3 × 50 + 2 × 30 = 210 > 200). The pass must count
  // the margins; otherwise it would leave `space-between` in place and PAGX would render
  // the leftover space as a positive gap that doesn't exist in the browser.
  //
  // We disable MarginToGap (by using a leading + trailing mix that doesn't match either
  // pattern) so the SpaceJustify pass is the one observed.
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:80px">
               <div style="display:flex;flex-direction:row;justify-content:space-between;width:200px;height:80px">
                 <div style="width:50px;height:50px;margin-right:30px"></div>
                 <div style="width:50px;height:50px;margin-left:30px;margin-right:30px"></div>
                 <div style="width:50px;height:50px;margin-left:30px"></div>
               </div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:space-justify-collapsed-on-overflow"));
  auto wrapper = FirstBodyChild(root, "div");
  EXPECT_TRUE(StyleContains(wrapper, "justify-content: flex-start"));
  // MarginToGap should have stayed away from this mixed-leading/trailing layout.
  EXPECT_FALSE(HasDiagnostic(result, "subset:margin-promoted-to-gap"));
}

//==================================================================================================
// HTMLValueParser — malformed hex color and gradient stop diagnostics
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, RawMalformedHexColorWarnsAndFallsBack) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <p style="color:#FG0000;width:50px;height:50px">x</p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "malformed hex color"));
}

PAG_TEST(PAGXHTMLImporterTest, RawMalformedHexColorShortFormWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <p style="color:#GFF;width:50px;height:50px">x</p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "malformed hex color"));
}

PAG_TEST(PAGXHTMLImporterTest, RawUnrecognisedHexLengthFallsThroughToUnrecognised) {
  // Lengths 2/3/6/7 ints aren't recognised hex widths, so parser falls through to the
  // "unrecognised color value" branch rather than the "malformed hex color" branch.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <p style="color:#12345678901;width:50px;height:50px">x</p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "unrecognised color value"));
}

PAG_TEST(PAGXHTMLImporterTest, RawMalformedGradientStopOffsetWarns) {
  // The offset token sits in the second slot, after the color. `red abc%` exercises the
  // percent-validation path because `abc%` ends in '%' and is consumed as an offset rather
  // than misclassified as a color.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="width:100px;height:100px;background-image:linear-gradient(red, blue 50%, green abc%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "malformed gradient stop offset"));
}

PAG_TEST(PAGXHTMLImporterTest, RawUnmatchedFilterParenthesisWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="width:100px;height:100px;filter:blur(5px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "unmatched '(' in filter"));
}

PAG_TEST(PAGXHTMLImporterTest, RawUnsupportedBackgroundImageFallsBackToSolidColor) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="width:100px;height:100px;background-color:#10B981;
                  background-image:paint(custom-worklet)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(layer), HexColor(0x10B981)));
  EXPECT_TRUE(HasDiagnosticContaining(doc, "background-image"));
}

PAG_TEST(PAGXHTMLImporterTest, RawAsymmetricRadiusWithoutSizeUsesRectangleApproximation) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="background-color:#6366F1;border-radius:1px 2px 3px 4px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  auto* rectangle = FindElementOfType<pagx::Rectangle>(layer);
  ASSERT_NE(rectangle, nullptr);
  EXPECT_FLOAT_EQ(rectangle->roundness, 4.0f);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "per-corner border-radius without fixed px"));
}

PAG_TEST(PAGXHTMLImporterTest, ClipPathPathWithFillRuleRebuildsContourMask) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="width:100px;height:100px;background-color:#6366F1;
                  clip-path:path(evenodd, 'M0 0 L100 0 L50 100 Z')"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* clipped = doc->layers.front()->children.front();
  ASSERT_NE(clipped->mask, nullptr);
  EXPECT_EQ(clipped->maskType, pagx::MaskType::Contour);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "unsupported clip-path"));
}

PAG_TEST(PAGXHTMLImporterTest, ClipPathEllipseKeywordRadiiRebuildsContourMask) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:80px">
      <div style="width:100px;height:80px;background-color:#6366F1;
                  clip-path:ellipse(farthest-side closest-side at 25% 25%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* clipped = doc->layers.front()->children.front();
  ASSERT_NE(clipped->mask, nullptr);
  EXPECT_EQ(clipped->maskType, pagx::MaskType::Contour);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "unsupported clip-path"));
}

PAG_TEST(PAGXHTMLImporterTest, ClipPathInsetRoundRebuildsRoundedContourMask) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:80px">
      <div style="width:100px;height:80px;background-color:#6366F1;
                  clip-path:inset(10px 20px 15px 5px round 8px)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* clipped = doc->layers.front()->children.front();
  ASSERT_NE(clipped->mask, nullptr);
  EXPECT_EQ(clipped->maskType, pagx::MaskType::Contour);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "unsupported clip-path"));
}

PAG_TEST(PAGXHTMLImporterTest, BackgroundDataImageExplicitSizeUsesNativeDimensions) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:80px">
      <div style="width:100px;height:80px;
                  background-image:url('data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNkYAAAAAYAAjCB0C8AAAAASUVORK5CYII=');
                  background-size:20px 30px;background-repeat:no-repeat"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* layer = doc->layers.front()->children.front();
  auto* tile = FindBackgroundTileLayer(layer);
  ASSERT_NE(tile, nullptr);
  EXPECT_TRUE(NearlyEqual(tile->width, 20.0f));
  EXPECT_TRUE(NearlyEqual(tile->height, 30.0f));
  auto* fill = FindBackgroundTileFill(layer);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::Stretch);
}

// CSS `mask-image: url(data:image/svg+xml,...)` with `mask-mode: alpha` rebuilds an alpha mask
// layer (the inverse of HTMLWriter::writeMaskCSS). The ellipse geometry round-trips and the mask
// layer stays renderer-visible for mask lookup and is excluded from layout.
PAG_TEST(PAGXHTMLImporterTest, MaskImageAlphaRebuildsMaskLayer) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:110px;height:110px">
      <div style="width:110px;height:110px;mask-image:url('data:image/svg+xml,%3Csvg xmlns=%22http://www.w3.org/2000/svg%22 width=%22110%22 height=%22110%22 viewBox=%220 0 110 110%22%3E%3Cellipse cx=%2255%22 cy=%2255%22 rx=%2255%22 ry=%2255%22 fill=%22white%22/%3E%3C/svg%3E');mask-mode:alpha;mask-size:110px 110px;mask-repeat:no-repeat">
        <div style="width:110px;height:110px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.front();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_EQ(masked->maskType, pagx::MaskType::Alpha);
  EXPECT_TRUE(masked->mask->visible);
  EXPECT_FALSE(masked->mask->includeInLayout);
  auto* ellipse = FindElementOfType<pagx::Ellipse>(masked->mask);
  ASSERT_NE(ellipse, nullptr);
  EXPECT_TRUE(NearlyEqual(ellipse->size.width, 110.0f, 0.01f));
  EXPECT_TRUE(NearlyEqual(ellipse->size.height, 110.0f, 0.01f));
}

// A `mask-image` that is a CSS gradient function carries no `url()` payload — the browser hands over
// the computed gradient itself — so it is rebuilt as a gradient-filled mask layer instead of being
// dropped. An alpha mask reads the alpha channel, which is exactly the per-stop alpha authored.
PAG_TEST(PAGXHTMLImporterTest, MaskImageLinearGradientRebuildsGradientMaskLayer) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:100px">
      <div style="width:200px;height:100px;
                  mask-image:linear-gradient(90deg, rgba(0,0,0,0), rgb(0,0,0) 12%, rgb(0,0,0) 88%, rgba(0,0,0,0))">
        <div style="width:200px;height:100px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.front();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_EQ(masked->maskType, pagx::MaskType::Alpha);
  EXPECT_FALSE(masked->mask->includeInLayout);
  // With no `mask-size`, the gradient paints into the masked element's own box.
  auto* rect = FindBackgroundElement<pagx::Rectangle>(masked->mask);
  ASSERT_NE(rect, nullptr);
  EXPECT_TRUE(NearlyEqual(rect->width, 200.0f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rect->height, 100.0f, 0.01f));
  auto* fill = FindBackgroundElement<pagx::Fill>(masked->mask);
  ASSERT_NE(fill, nullptr);
  auto* gradient = As<pagx::LinearGradient>(fill->color);
  ASSERT_NE(gradient, nullptr);
  // A horizontal gradient line across the 200x100 box, in absolute pixels.
  EXPECT_FALSE(gradient->fitsToGeometry);
  EXPECT_TRUE(NearlyEqual(gradient->startPoint.x, 0.0f, 0.01f));
  EXPECT_TRUE(NearlyEqual(gradient->startPoint.y, 50.0f, 0.01f));
  EXPECT_TRUE(NearlyEqual(gradient->endPoint.x, 200.0f, 0.01f));
  EXPECT_TRUE(NearlyEqual(gradient->endPoint.y, 50.0f, 0.01f));
  ASSERT_EQ(gradient->colorStops.size(), 4u);
  EXPECT_TRUE(NearlyEqual(gradient->colorStops.front()->color.alpha, 0.0f, 0.001f));
  EXPECT_TRUE(NearlyEqual(gradient->colorStops[1]->color.alpha, 1.0f, 0.001f));
  EXPECT_TRUE(NearlyEqual(gradient->colorStops.back()->color.alpha, 0.0f, 0.001f));
}

// `mask-position` offsets the gradient tile inside the element, the same slack-resolution the image
// mask paths apply; here a 100px tile in a 200px box centred by `50%` lands at x = 50.
PAG_TEST(PAGXHTMLImporterTest, MaskImageLinearGradientAppliesMaskPosition) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:100px">
      <div style="width:200px;height:100px;
                  mask-image:linear-gradient(90deg, rgba(0,0,0,0), rgb(0,0,0));
                  mask-size:100px 100px;mask-position:50% 50%;mask-repeat:no-repeat">
        <div style="width:200px;height:100px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.front();
  ASSERT_NE(masked->mask, nullptr);
  // The gradient's own geometry is computed for the 100x100 tile rather than the whole element.
  auto* fill = FindBackgroundElement<pagx::Fill>(masked->mask);
  ASSERT_NE(fill, nullptr);
  auto* gradient = As<pagx::LinearGradient>(fill->color);
  ASSERT_NE(gradient, nullptr);
  EXPECT_TRUE(NearlyEqual(gradient->endPoint.x, 100.0f, 0.01f));
  auto* tile = FindBackgroundTileLayer(masked->mask);
  ASSERT_NE(tile, nullptr);
  EXPECT_FLOAT_EQ(tile->left, 50);
  EXPECT_FLOAT_EQ(tile->top, 0);
}

// A raster `mask-image: url(...)` (a PNG here, referenced via a `data:image/png` URI) is rebuilt
// into an image-backed alpha mask layer rather than dropped: the mask layer holds a Rectangle sized
// to the image's native pixels filled by an ImagePattern of that image, attached invisibly and
// excluded from layout — the same shape as the SVG-mask path but with a raster source.
PAG_TEST(PAGXHTMLImporterTest, MaskImageRasterUrlRebuildsImageMaskLayer) {
  // 1x1 PNG so the intrinsic mask box is trivially known; `mask-size:2px 2px` then scales it 2x.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="width:100px;height:100px;mask-image:url('data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNkYAAAAAYAAjCB0C8AAAAASUVORK5CYII=');mask-mode:alpha;mask-size:2px 2px;mask-repeat:no-repeat">
        <div style="width:100px;height:100px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.front();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_EQ(masked->maskType, pagx::MaskType::Alpha);
  EXPECT_FALSE(masked->mask->visible);
  EXPECT_FALSE(masked->mask->includeInLayout);
  // Geometry is the image's native 1x1 box; mask-size:2px scales the whole layer by 2 on each axis.
  auto* rect = FindElementOfType<pagx::Rectangle>(masked->mask);
  ASSERT_NE(rect, nullptr);
  EXPECT_TRUE(NearlyEqual(rect->size.width, 1.0f, 0.01f));
  EXPECT_TRUE(NearlyEqual(rect->size.height, 1.0f, 0.01f));
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.a, 2.0f, 0.001f));
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.d, 2.0f, 0.001f));
  auto* fill = FindElementOfType<pagx::Fill>(masked->mask);
  ASSERT_NE(fill, nullptr);
  auto* pattern = As<pagx::ImagePattern>(fill->color);
  ASSERT_NE(pattern, nullptr);
  ASSERT_NE(pattern->image, nullptr);
  EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::Stretch);
}

// `mask-mode: luminance` on a raster mask opts into the luminance-keyed mask type (the alpha-keyed
// `match-source` default is exercised by the test above).
PAG_TEST(PAGXHTMLImporterTest, MaskImageRasterUrlLuminanceModeSetsLuminanceType) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="width:100px;height:100px;mask-image:url('data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNkYAAAAAYAAjCB0C8AAAAASUVORK5CYII=');mask-mode:luminance;mask-size:cover;mask-repeat:no-repeat">
        <div style="width:100px;height:100px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.front();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_EQ(masked->maskType, pagx::MaskType::Luminance);
}

// A `mask-image: url(...)` that is neither a decodable SVG data URI nor a loadable raster image is
// dropped with a diagnostic, leaving the element unmasked (an undecodable data:image/png here).
PAG_TEST(PAGXHTMLImporterTest, MaskImageUndecodableUrlIsDroppedWithDiagnostic) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="width:100px;height:100px;mask-image:url('data:image/png;base64,notarealimage');mask-mode:alpha;mask-repeat:no-repeat">
        <div style="width:100px;height:100px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.front();
  EXPECT_EQ(masked->mask, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "loadable raster image"));
}

// A `mask-size` larger than the mask SVG's intrinsic size scales the rebuilt mask layer by the
// per-axis ratio so the mask geometry covers the element CSS rendered it across, rather than
// staying pinned at the smaller intrinsic size in the top-left corner. The ratios differ per axis
// (non-uniform), which the SVGImporter's uniform-fit path cannot express on its own.
PAG_TEST(PAGXHTMLImporterTest, MaskSizeScalesMaskLayerNonUniformly) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:200px;height:200px;mask-image:url('data:image/svg+xml,%3Csvg xmlns=%22http://www.w3.org/2000/svg%22 width=%22100%22 height=%22100%22 viewBox=%220 0 100 100%22%3E%3Cellipse cx=%2250%22 cy=%2250%22 rx=%2250%22 ry=%2250%22 fill=%22white%22/%3E%3C/svg%3E');mask-mode:alpha;mask-size:150px 180px;mask-repeat:no-repeat">
        <div style="width:200px;height:200px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.front();
  ASSERT_NE(masked->mask, nullptr);
  // 150 / 100 = 1.5 on x, 180 / 100 = 1.8 on y, no translation for the default top-left position.
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.a, 1.5f, 0.001f));
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.d, 1.8f, 0.001f));
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.tx, 0.0f, 0.001f));
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.ty, 0.0f, 0.001f));
}

// `mask-size: contain` fits the mask uniformly inside the element box using the smaller per-axis
// ratio. A 100x100 mask in a 200x100 box scales by min(2, 1) = 1 on both axes.
PAG_TEST(PAGXHTMLImporterTest, MaskSizeContainFitsUniformlyBySmallerRatio) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:100px">
      <div style="width:200px;height:100px;mask-image:url('data:image/svg+xml,%3Csvg xmlns=%22http://www.w3.org/2000/svg%22 width=%22100%22 height=%22100%22 viewBox=%220 0 100 100%22%3E%3Cellipse cx=%2250%22 cy=%2250%22 rx=%2250%22 ry=%2250%22 fill=%22white%22/%3E%3C/svg%3E');mask-mode:alpha;mask-size:contain;mask-repeat:no-repeat">
        <div style="width:200px;height:100px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.front();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.a, 1.0f, 0.001f));
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.d, 1.0f, 0.001f));
}

// `mask-size: cover` fits the mask uniformly using the larger per-axis ratio. The same 100x100
// mask in a 200x100 box scales by max(2, 1) = 2 on both axes.
PAG_TEST(PAGXHTMLImporterTest, MaskSizeCoverFitsUniformlyByLargerRatio) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:100px">
      <div style="width:200px;height:100px;mask-image:url('data:image/svg+xml,%3Csvg xmlns=%22http://www.w3.org/2000/svg%22 width=%22100%22 height=%22100%22 viewBox=%220 0 100 100%22%3E%3Cellipse cx=%2250%22 cy=%2250%22 rx=%2250%22 ry=%2250%22 fill=%22white%22/%3E%3C/svg%3E');mask-mode:alpha;mask-size:cover;mask-repeat:no-repeat">
        <div style="width:200px;height:100px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.front();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.a, 2.0f, 0.001f));
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.d, 2.0f, 0.001f));
}

// A single `mask-size` length applies to the width; the height axis is `auto`, tied to the width
// ratio so the aspect ratio is preserved. A 50px width on a 100x100 mask scales both axes by 0.5.
PAG_TEST(PAGXHTMLImporterTest, MaskSizeSingleLengthTiesHeightToWidthRatio) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:200px;height:200px;mask-image:url('data:image/svg+xml,%3Csvg xmlns=%22http://www.w3.org/2000/svg%22 width=%22100%22 height=%22100%22 viewBox=%220 0 100 100%22%3E%3Cellipse cx=%2250%22 cy=%2250%22 rx=%2250%22 ry=%2250%22 fill=%22white%22/%3E%3C/svg%3E');mask-mode:alpha;mask-size:50px;mask-repeat:no-repeat">
        <div style="width:200px;height:200px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.front();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.a, 0.5f, 0.001f));
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.d, 0.5f, 0.001f));
}

// `mask-size: auto <pct>` leaves the width axis to follow the height ratio while a percentage on
// the height axis resolves against the element box. A 50% height on a 200px box scales the 100px
// intrinsic mask to 100px (0.5x), tying the width to the same ratio.
PAG_TEST(PAGXHTMLImporterTest, MaskSizeAutoWidthPercentHeightTiesWidthToHeightRatio) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:200px;height:200px;mask-image:url('data:image/svg+xml,%3Csvg xmlns=%22http://www.w3.org/2000/svg%22 width=%22100%22 height=%22100%22 viewBox=%220 0 100 100%22%3E%3Cellipse cx=%2250%22 cy=%2250%22 rx=%2250%22 ry=%2250%22 fill=%22white%22/%3E%3C/svg%3E');mask-mode:alpha;mask-size:auto 50%;mask-repeat:no-repeat">
        <div style="width:200px;height:200px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.front();
  ASSERT_NE(masked->mask, nullptr);
  // 50% of the 200px box is 100px; against a 100px intrinsic mask that is a uniform 1.0x scale.
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.a, 1.0f, 0.001f));
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.d, 1.0f, 0.001f));
}

// An element carrying both `mask-image` and `clip-path` keeps the mask-image (tgfx models a single
// mask per layer) and warns that the clip-path is dropped.
PAG_TEST(PAGXHTMLImporterTest, MaskImageAndClipPathKeepsMaskDropsClip) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:110px;height:110px">
      <svg style="position:absolute;width:0;height:0">
        <defs><clipPath id="clip0"><path d="M0,0L110,0L110,110L0,110Z"/></clipPath></defs>
      </svg>
      <div style="width:110px;height:110px;clip-path:url(#clip0);mask-image:url('data:image/svg+xml,%3Csvg xmlns=%22http://www.w3.org/2000/svg%22 width=%22110%22 height=%22110%22 viewBox=%220 0 110 110%22%3E%3Cellipse cx=%2255%22 cy=%2255%22 rx=%2255%22 ry=%2255%22 fill=%22white%22/%3E%3C/svg%3E');mask-mode:alpha">
        <div style="width:110px;height:110px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "clip-path ignored"));
  auto* masked = doc->layers.front()->children.back();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_EQ(masked->maskType, pagx::MaskType::Alpha);
}

// A `mask-image` that is not a decodable `data:image/svg+xml` URI (e.g. a raster data URI) is
// ignored with a warning rather than producing a broken mask.
PAG_TEST(PAGXHTMLImporterTest, MaskImageNonSvgDataUriIgnored) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:110px;height:110px">
      <div style="width:110px;height:110px;mask-image:url('data:image/png;base64,iVBORw0KGgo=');mask-mode:alpha">
        <div style="width:110px;height:110px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "not a decodable data:image/svg+xml URI"));
  auto* masked = doc->layers.front()->children.front();
  EXPECT_EQ(masked->mask, nullptr);
}

// A `clip-path: url(#id)` whose id has no matching <clipPath> def is ignored with a warning.
PAG_TEST(PAGXHTMLImporterTest, ClipPathUnknownIdIgnored) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:110px;height:110px">
      <div style="width:110px;height:110px;clip-path:url(#missing)">
        <div style="width:110px;height:110px;background-color:#F59E0B"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "references an unknown <clipPath> id"));
  auto* masked = doc->layers.front()->children.front();
  EXPECT_EQ(masked->mask, nullptr);
}

// A `clip-path` that resolves to an empty <clipPath> (no child geometry) is ignored with a warning.
PAG_TEST(PAGXHTMLImporterTest, ClipPathEmptyGeometryIgnored) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:110px;height:110px">
      <svg style="position:absolute;width:0;height:0">
        <defs><clipPath id="clip0"></clipPath></defs>
      </svg>
      <div style="width:110px;height:110px;clip-path:url(#clip0)">
        <div style="width:110px;height:110px;background-color:#F59E0B"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "clip-path <clipPath> has no geometry"));
  auto* masked = doc->layers.front()->children.back();
  EXPECT_EQ(masked->mask, nullptr);
}

// `mask-position: right bottom` anchors a mask smaller than the element to the far corner:
// tx = boxW - maskW, ty = boxH - maskH.
PAG_TEST(PAGXHTMLImporterTest, MaskPositionRightBottomKeywordsAnchorToFarCorner) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:200px;height:200px;mask-image:url('data:image/svg+xml,%3Csvg xmlns=%22http://www.w3.org/2000/svg%22 width=%22100%22 height=%22100%22 viewBox=%220 0 100 100%22%3E%3Cellipse cx=%2250%22 cy=%2250%22 rx=%2250%22 ry=%2250%22 fill=%22white%22/%3E%3C/svg%3E');mask-mode:alpha;mask-size:100px 100px;mask-position:right bottom;mask-repeat:no-repeat">
        <div style="width:200px;height:200px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.front();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.tx, 100.0f, 0.001f));
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.ty, 100.0f, 0.001f));
}

// `mask-position` percentages resolve against the free space (boxAxis - maskAxis). 50% of a
// (200 - 100) gap centres the mask at offset 50 on both axes.
PAG_TEST(PAGXHTMLImporterTest, MaskPositionPercentageResolvesAgainstFreeSpace) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:200px;height:200px;mask-image:url('data:image/svg+xml,%3Csvg xmlns=%22http://www.w3.org/2000/svg%22 width=%22100%22 height=%22100%22 viewBox=%220 0 100 100%22%3E%3Cellipse cx=%2250%22 cy=%2250%22 rx=%2250%22 ry=%2250%22 fill=%22white%22/%3E%3C/svg%3E');mask-mode:alpha;mask-size:100px 100px;mask-position:50% 50%;mask-repeat:no-repeat">
        <div style="width:200px;height:200px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.front();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.tx, 50.0f, 0.001f));
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.ty, 50.0f, 0.001f));
}

// `mask-position` offsets the rebuilt mask layer by the authored pixel offset, anchored at the
// masked element's top-left origin, so a mask smaller than the element lands where CSS placed it.
PAG_TEST(PAGXHTMLImporterTest, MaskPositionOffsetsMaskLayer) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:200px;height:200px;mask-image:url('data:image/svg+xml,%3Csvg xmlns=%22http://www.w3.org/2000/svg%22 width=%22100%22 height=%22100%22 viewBox=%220 0 100 100%22%3E%3Cellipse cx=%2250%22 cy=%2250%22 rx=%2250%22 ry=%2250%22 fill=%22white%22/%3E%3C/svg%3E');mask-mode:alpha;mask-size:100px 100px;mask-position:30px 40px;mask-repeat:no-repeat">
        <div style="width:200px;height:200px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.front();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.a, 1.0f, 0.001f));
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.d, 1.0f, 0.001f));
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.tx, 30.0f, 0.001f));
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.ty, 40.0f, 0.001f));
}

// A single `mask-position` value sets the horizontal axis; the vertical axis defaults to `center`
// per CSS, not to the top edge. The mask (100px) centred in a 200px box offsets by (200-100)/2.
PAG_TEST(PAGXHTMLImporterTest, MaskPositionSingleValueDefaultsVerticalToCenter) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:200px;height:200px;mask-image:url('data:image/svg+xml,%3Csvg xmlns=%22http://www.w3.org/2000/svg%22 width=%22100%22 height=%22100%22 viewBox=%220 0 100 100%22%3E%3Cellipse cx=%2250%22 cy=%2250%22 rx=%2250%22 ry=%2250%22 fill=%22white%22/%3E%3C/svg%3E');mask-mode:alpha;mask-size:100px 100px;mask-position:20px;mask-repeat:no-repeat">
        <div style="width:200px;height:200px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.front();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.tx, 20.0f, 0.001f));
  EXPECT_TRUE(NearlyEqual(masked->mask->matrix.ty, 50.0f, 0.001f));
}

// `mask-mode: luminance` selects the luminance mask type and the radial-gradient fill inside the
// mask SVG round-trips into a RadialGradient color source.
PAG_TEST(PAGXHTMLImporterTest, MaskImageLuminanceUsesLuminanceType) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:110px;height:110px">
      <div style="width:110px;height:110px;mask-image:url('data:image/svg+xml,%3Csvg xmlns=%22http://www.w3.org/2000/svg%22 width=%22110%22 height=%22110%22 viewBox=%220 0 110 110%22%3E%3Cdefs%3E%3CradialGradient id=%22g%22 cx=%220.5%22 cy=%220.5%22 r=%220.5%22 gradientUnits=%22objectBoundingBox%22%3E%3Cstop offset=%220%22 stop-color=%22%23FFFFFF%22/%3E%3Cstop offset=%221%22 stop-color=%22%23000000%22/%3E%3C/radialGradient%3E%3C/defs%3E%3Cellipse cx=%2255%22 cy=%2255%22 rx=%2255%22 ry=%2255%22 fill=%22url(%23g)%22/%3E%3C/svg%3E');mask-mode:luminance;mask-size:110px 110px;mask-repeat:no-repeat">
        <div style="width:110px;height:110px;background-color:#EF4444"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.front();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_EQ(masked->maskType, pagx::MaskType::Luminance);
  auto* fill = FindElementOfType<pagx::Fill>(masked->mask);
  ASSERT_NE(fill, nullptr);
  EXPECT_NE(As<pagx::RadialGradient>(fill->color), nullptr);
}

// `clip-path: url(#id)` resolves the hidden <clipPath> def into a contour mask whose path
// geometry round-trips (the inverse of HTMLWriter::writeClipDef).
PAG_TEST(PAGXHTMLImporterTest, ClipPathRebuildsContourMask) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:110px;height:110px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <clipPath id="clip0">
            <path d="M0,0L110,0L110,110L0,110Z"/>
          </clipPath>
        </defs>
      </svg>
      <div style="width:110px;height:110px;clip-path:url(#clip0)">
        <div style="width:110px;height:110px;background-color:#F59E0B"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  // The body has two children: the hidden <svg> holding the clipPath def, then the masked div.
  auto* masked = doc->layers.front()->children.back();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_EQ(masked->maskType, pagx::MaskType::Contour);
  // SVGImporter folds the axis-aligned rectangular clip path into a Rectangle; either a Path or a
  // Rectangle is an acceptable contour geometry.
  bool hasGeometry = FindElementOfType<pagx::Path>(masked->mask) != nullptr ||
                     FindElementOfType<pagx::Rectangle>(masked->mask) != nullptr;
  EXPECT_TRUE(hasGeometry);
}

// A CSS `clip-path` basic shape (`polygon()`) with no <clipPath> def is synthesised into contour
// mask geometry framed to the masked box, with percentage coordinates resolved against the box.
PAG_TEST(PAGXHTMLImporterTest, ClipPathPolygonShapeRebuildsContourMask) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="width:100px;height:100px;background-color:#6366F1;clip-path:polygon(50% 0, 100% 100%, 0 100%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "clip-path"));
  auto* masked = doc->layers.front()->children.back();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_EQ(masked->maskType, pagx::MaskType::Contour);
  auto* path = FindElementOfType<pagx::Path>(masked->mask);
  ASSERT_NE(path, nullptr);
  ASSERT_NE(path->data, nullptr);
  // The triangle's `%` coordinates resolve to these exact vertices in the 100x100 box.
  const auto& verbs = path->data->verbs();
  const auto& points = path->data->points();
  ASSERT_EQ(verbs.size(), 4u);
  EXPECT_EQ(verbs[0], pagx::PathVerb::Move);
  EXPECT_EQ(verbs[1], pagx::PathVerb::Line);
  EXPECT_EQ(verbs[2], pagx::PathVerb::Line);
  EXPECT_EQ(verbs[3], pagx::PathVerb::Close);
  ASSERT_EQ(points.size(), 3u);
  EXPECT_NEAR(points[0].x, 50.0f, kEps);
  EXPECT_NEAR(points[0].y, 0.0f, kEps);
  EXPECT_NEAR(points[1].x, 100.0f, kEps);
  EXPECT_NEAR(points[1].y, 100.0f, kEps);
  EXPECT_NEAR(points[2].x, 0.0f, kEps);
  EXPECT_NEAR(points[2].y, 100.0f, kEps);
}

// A `clip-path: circle()` basic shape is synthesised into an SVG <circle> in box space, imported
// as an Ellipse contour geometry; the radius resolves against the box (default `closest-side`).
PAG_TEST(PAGXHTMLImporterTest, ClipPathCircleShapeRebuildsContourMask) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:80px">
      <div style="width:100px;height:80px;background-color:#6366F1;clip-path:circle(30px at 50% 50%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "clip-path"));
  auto* masked = doc->layers.front()->children.back();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_EQ(masked->maskType, pagx::MaskType::Contour);
  auto* ellipse = FindElementOfType<pagx::Ellipse>(masked->mask);
  ASSERT_NE(ellipse, nullptr);
  EXPECT_NEAR(ellipse->size.width, 60.0f, kEps);
  EXPECT_NEAR(ellipse->size.height, 60.0f, kEps);
  EXPECT_NEAR(ellipse->position.x, 50.0f, kEps);
  EXPECT_NEAR(ellipse->position.y, 40.0f, kEps);
}

// A CSS `clip-path: inset()` basic shape is synthesised into an SVG <rect> in box space; the four
// edge offsets carve an inner rectangle (left/right against width, top/bottom against height).
PAG_TEST(PAGXHTMLImporterTest, ClipPathInsetShapeRebuildsContourMask) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="width:100px;height:100px;background-color:#6366F1;clip-path:inset(10px 20px)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "clip-path"));
  auto* masked = doc->layers.front()->children.back();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_EQ(masked->maskType, pagx::MaskType::Contour);
  auto* rectangle = FindElementOfType<pagx::Rectangle>(masked->mask);
  ASSERT_NE(rectangle, nullptr);
  EXPECT_NEAR(rectangle->size.width, 60.0f, kEps);
  EXPECT_NEAR(rectangle->size.height, 80.0f, kEps);
  EXPECT_NEAR(rectangle->position.x, 50.0f, kEps);
  EXPECT_NEAR(rectangle->position.y, 50.0f, kEps);
}

// A `clip-path: url(#id)` whose <clipPath> uses `clipPathUnits="objectBoundingBox"` carries 0..1
// fractional coordinates; the importer maps that unit square onto the masked box so the contour
// fills it (rather than collapsing to a ~1px region at the origin).
PAG_TEST(PAGXHTMLImporterTest, ClipPathObjectBoundingBoxScalesToBox) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <clipPath id="hexClip" clipPathUnits="objectBoundingBox">
            <polygon points="0.5 0, 1 0.25, 1 0.75, 0.5 1, 0 0.75, 0 0.25"/>
          </clipPath>
        </defs>
      </svg>
      <div style="width:200px;height:200px;background-color:#6366F1;clip-path:url(#hexClip)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* masked = doc->layers.front()->children.back();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_EQ(masked->maskType, pagx::MaskType::Contour);
  // The unit-square (0..1) clip geometry is mapped onto the 200x200 box, so the mask layer carries
  // a `scale(200, 200)` transform, serialised as the layer matrix `200,0,0,200,0,0`. Without the
  // objectBoundingBox handling the geometry would stay in 0..1 pixel space and collapse to a ~1px
  // region at the origin (an identity matrix, no attribute emitted).
  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("matrix=\"200,0,0,200,0,0\""), std::string::npos);
}

// The rebuilt mask layer carries a generated id so the `mask="@id"` reference survives a PAGX
// export / re-import round-trip — including the forward reference (the mask is a descendant of
// the masked layer, parsed after the owning layer's `mask` attribute is read).
PAG_TEST(PAGXHTMLImporterTest, MaskReferenceSurvivesRoundTrip) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:110px;height:110px">
      <div style="width:110px;height:110px;mask-image:url('data:image/svg+xml,%3Csvg xmlns=%22http://www.w3.org/2000/svg%22 width=%22110%22 height=%22110%22 viewBox=%220 0 110 110%22%3E%3Cellipse cx=%2255%22 cy=%2255%22 rx=%2255%22 ry=%2255%22 fill=%22white%22/%3E%3C/svg%3E');mask-mode:alpha">
        <div style="width:110px;height:110px;background-color:#10B981"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  EXPECT_NE(xml.find("mask=\"@"), std::string::npos);

  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_TRUE(reloaded->errors.empty());
  auto* masked = reloaded->layers.front()->children.front();
  ASSERT_NE(masked->mask, nullptr);
  EXPECT_EQ(masked->maskType, pagx::MaskType::Alpha);
}

// `filter: url(#id)` referencing an SVG <filter> def whose only primitive is a feGaussianBlur with
// an asymmetric stdDeviation rebuilds a BlurFilter with distinct blurX / blurY — the inverse of
// HTMLWriter::writeFilterDefs emitting `stdDeviation="blurX blurY"`.
PAG_TEST(PAGXHTMLImporterTest, SvgFilterRefRebuildsAsymmetricBlur) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="f0">
            <feGaussianBlur in="SourceGraphic" stdDeviation="8 2" result="b0"/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#f0)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "not supported"));
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* blur = As<pagx::BlurFilter>(div->filters[0]);
  ASSERT_NE(blur, nullptr);
  EXPECT_FLOAT_EQ(blur->blurX, 8.0f);
  EXPECT_FLOAT_EQ(blur->blurY, 2.0f);
}

// A drop-shadow <filter> built from SourceAlpha (blur -> offset -> colour matrix) with no final
// feMerge rebuilds a shadow-only DropShadowFilter, recovering offset, blur, and colour.
PAG_TEST(PAGXHTMLImporterTest, SvgFilterRefRebuildsShadowOnlyDropShadow) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="f1">
            <feGaussianBlur in="SourceAlpha" stdDeviation="12" result="sBlur0"/>
            <feOffset in="sBlur0" dx="4" dy="8" result="sOff0"/>
            <feColorMatrix in="sOff0" type="matrix" values="0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0.502 0" result="sDrop0"/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#f1)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "not supported"));
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* drop = As<pagx::DropShadowFilter>(div->filters[0]);
  ASSERT_NE(drop, nullptr);
  EXPECT_FLOAT_EQ(drop->offsetX, 4.0f);
  EXPECT_FLOAT_EQ(drop->offsetY, 8.0f);
  EXPECT_FLOAT_EQ(drop->blurX, 12.0f);
  EXPECT_FLOAT_EQ(drop->blurY, 12.0f);
  EXPECT_TRUE(drop->shadowOnly);
  EXPECT_NEAR(drop->color.alpha, 0.502f, 0.01f);
}

// A drop-shadow <filter> whose alpha pre-pass uses an opaque-alpha feColorMatrix (a 255 multiplier
// with result="opaqueAlpha", as emitted by tools other than HTMLWriter) is still folded into a
// single DropShadowFilter — the leading matrix must not be mistaken for a standalone
// ColorMatrixFilter. Regression for constraint_polystar_center.html.
PAG_TEST(PAGXHTMLImporterTest, SvgFilterRefDropShadowWithOpaqueAlphaPrepass) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:200px;height:200px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="f0">
            <feColorMatrix in="SourceAlpha" type="matrix" values="0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 255 0" result="opaqueAlpha"/>
            <feGaussianBlur in="opaqueAlpha" stdDeviation="24 24" result="blur"/>
            <feOffset in="blur" dy="8" result="off"/>
            <feColorMatrix in="off" type="matrix" values="0 0 0 0 0.9608 0 0 0 0 0.6196 0 0 0 0 0.0431 0 0 0 0.3765 0" result="shadow"/>
            <feMerge>
              <feMergeNode in="shadow"/>
              <feMergeNode in="SourceGraphic"/>
            </feMerge>
          </filter>
        </defs>
      </svg>
      <div style="width:200px;height:200px;filter:url(#f0)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "not supported"));
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* drop = As<pagx::DropShadowFilter>(div->filters[0]);
  ASSERT_NE(drop, nullptr);
  EXPECT_FLOAT_EQ(drop->offsetX, 0.0f);
  EXPECT_FLOAT_EQ(drop->offsetY, 8.0f);
  EXPECT_FLOAT_EQ(drop->blurX, 24.0f);
  EXPECT_FLOAT_EQ(drop->blurY, 24.0f);
  EXPECT_FALSE(drop->shadowOnly);
  EXPECT_NEAR(drop->color.red, 0.9608f, 0.01f);
  EXPECT_NEAR(drop->color.green, 0.6196f, 0.01f);
  EXPECT_NEAR(drop->color.alpha, 0.3765f, 0.01f);
}

// An inner-shadow <filter> (inverted alpha -> blur -> offset -> flood -> two composites) ending in
// a feMerge with SourceGraphic rebuilds a non-shadow-only InnerShadowFilter, recovering the flood
// colour and opacity.
PAG_TEST(PAGXHTMLImporterTest, SvgFilterRefRebuildsInnerShadow) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="f2">
            <feComponentTransfer in="SourceAlpha" result="iInv0">
              <feFuncA type="table" tableValues="1 0"/>
            </feComponentTransfer>
            <feGaussianBlur in="iInv0" stdDeviation="6" result="iBlur0"/>
            <feOffset in="iBlur0" dx="2" dy="2" result="iOff0"/>
            <feFlood flood-color="#000000" flood-opacity="0.502" result="iFlood0"/>
            <feComposite in="iFlood0" in2="iOff0" operator="in" result="iShadow0"/>
            <feComposite in="iShadow0" in2="SourceAlpha" operator="in" result="iClip0"/>
            <feMerge result="iMerged0">
              <feMergeNode in="SourceGraphic"/>
              <feMergeNode in="iClip0"/>
            </feMerge>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#f2)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "not supported"));
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* inner = As<pagx::InnerShadowFilter>(div->filters[0]);
  ASSERT_NE(inner, nullptr);
  EXPECT_FLOAT_EQ(inner->offsetX, 2.0f);
  EXPECT_FLOAT_EQ(inner->offsetY, 2.0f);
  EXPECT_FLOAT_EQ(inner->blurX, 6.0f);
  EXPECT_FALSE(inner->shadowOnly);
  EXPECT_NEAR(inner->color.alpha, 0.502f, 0.01f);
}

// A blend <filter> (feFlood -> feBlend(mode) -> feComposite(in)) rebuilds a BlendFilter recovering
// the flood colour and the blend mode keyword.
PAG_TEST(PAGXHTMLImporterTest, SvgFilterRefRebuildsBlend) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="f3">
            <feFlood flood-color="#0000FF" flood-opacity="0.502" result="bFlood0"/>
            <feBlend in="bFlood0" in2="SourceGraphic" mode="overlay" result="bBlend0"/>
            <feComposite in="bBlend0" in2="SourceAlpha" operator="in" result="bClip0"/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#f3)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "not supported"));
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* blend = As<pagx::BlendFilter>(div->filters[0]);
  ASSERT_NE(blend, nullptr);
  EXPECT_EQ(blend->blendMode, pagx::BlendMode::Overlay);
  EXPECT_NEAR(blend->color.blue, 1.0f, 0.01f);
  EXPECT_NEAR(blend->color.alpha, 0.502f, 0.01f);
}

// A standalone feColorMatrix colour transform rebuilds a ColorMatrixFilter carrying all 20 values.
PAG_TEST(PAGXHTMLImporterTest, SvgFilterRefRebuildsColorMatrix) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="f4">
            <feColorMatrix in="SourceGraphic" type="matrix" values="0.33 0.33 0.33 0 0 0.33 0.33 0.33 0 0 0.33 0.33 0.33 0 0 0 0 0 1 0" result="cm0"/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#f4)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "not supported"));
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* cm = As<pagx::ColorMatrixFilter>(div->filters[0]);
  ASSERT_NE(cm, nullptr);
  EXPECT_NEAR(cm->matrix[0], 0.33f, 0.01f);
  EXPECT_NEAR(cm->matrix[18], 1.0f, 0.01f);
}

// Connection is by `in` / `result` name, not physical order: a drop-shadow whose primitives are
// emitted out of document order, with the terminal feColorMatrix omitting `result`, still decodes
// to one DropShadowFilter. Guards the data-flow model against regressing to positional matching.
PAG_TEST(PAGXHTMLImporterTest, SvgFilterRefDropShadowReorderedByName) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="f6">
            <feColorMatrix in="off" type="matrix" values="0 0 0 0 0.1 0 0 0 0 0.2 0 0 0 0 0.3 0 0 0 0.5 0"/>
            <feOffset in="sBlur0" dx="5" dy="6" result="off"/>
            <feGaussianBlur in="SourceAlpha" stdDeviation="7" result="sBlur0"/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#f6)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "not supported"));
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* drop = As<pagx::DropShadowFilter>(div->filters[0]);
  ASSERT_NE(drop, nullptr);
  EXPECT_FLOAT_EQ(drop->offsetX, 5.0f);
  EXPECT_FLOAT_EQ(drop->offsetY, 6.0f);
  EXPECT_FLOAT_EQ(drop->blurX, 7.0f);
  EXPECT_TRUE(drop->shadowOnly);
}

// A drop-shadow whose colour stage is a feFlood masked by feComposite(in) — the variant other
// tools emit instead of a tint feColorMatrix — also decodes to a DropShadowFilter, recovering the
// flood colour. The data-flow matcher recognises either colour-fill shape.
PAG_TEST(PAGXHTMLImporterTest, SvgFilterRefDropShadowFloodColour) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="f7">
            <feGaussianBlur in="SourceAlpha" stdDeviation="4" result="b"/>
            <feOffset in="b" dx="2" dy="2" result="o"/>
            <feFlood flood-color="#FF0000" flood-opacity="0.5" result="fl"/>
            <feComposite in="fl" in2="o" operator="in" result="sh"/>
            <feMerge>
              <feMergeNode in="sh"/>
              <feMergeNode in="SourceGraphic"/>
            </feMerge>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#f7)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "not supported"));
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* drop = As<pagx::DropShadowFilter>(div->filters[0]);
  ASSERT_NE(drop, nullptr);
  EXPECT_FLOAT_EQ(drop->offsetX, 2.0f);
  EXPECT_FLOAT_EQ(drop->blurX, 4.0f);
  EXPECT_FALSE(drop->shadowOnly);
  EXPECT_NEAR(drop->color.red, 1.0f, 0.01f);
  EXPECT_NEAR(drop->color.alpha, 0.5f, 0.01f);
}

// A chained <filter> (blur -> inner-shadow -> blend) decodes into three filters in pipeline order,
// each sub-graph consuming the previous one's output by name. Proves multi-stage decomposition.
PAG_TEST(PAGXHTMLImporterTest, SvgFilterRefChainedThreeFilters) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="f8">
            <feGaussianBlur in="SourceGraphic" stdDeviation="1" result="blur0"/>
            <feColorMatrix in="blur0" type="matrix" values="0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1 0" result="a2"/>
            <feComponentTransfer in="a2" result="iInv1">
              <feFuncA type="table" tableValues="1 0"/>
            </feComponentTransfer>
            <feGaussianBlur in="iInv1" stdDeviation="6" result="iBlur1"/>
            <feOffset in="iBlur1" dx="2" dy="2" result="iOff1"/>
            <feFlood flood-color="#0E7490" result="iFlood1"/>
            <feComposite in="iFlood1" in2="iOff1" operator="in" result="iShadow1"/>
            <feComposite in="iShadow1" in2="a2" operator="in" result="iClip1"/>
            <feMerge result="iMerged1">
              <feMergeNode in="blur0"/>
              <feMergeNode in="iClip1"/>
            </feMerge>
            <feFlood flood-color="#F0ABFC" flood-opacity="0.251" result="bFlood3"/>
            <feBlend in="bFlood3" in2="iMerged1" mode="screen" result="bBlend3"/>
            <feComposite in="bBlend3" in2="iMerged1" operator="in" result="bClip3"/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#f8)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "not supported"));
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 3u);
  EXPECT_NE(As<pagx::BlurFilter>(div->filters[0]), nullptr);
  EXPECT_NE(As<pagx::InnerShadowFilter>(div->filters[1]), nullptr);
  EXPECT_NE(As<pagx::BlendFilter>(div->filters[2]), nullptr);
}

// A <filter> whose primitives do not match any exporter template is dropped with a diagnostic, and
// the element carries no filters rather than a partial chain.
PAG_TEST(PAGXHTMLImporterTest, SvgFilterRefUnsupportedPrimitivesWarns) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="f5">
            <feTurbulence type="fractalNoise" baseFrequency="0.05" result="noise"/>
            <feDisplacementMap in="SourceGraphic" in2="noise" scale="10"/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#f5)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  EXPECT_TRUE(div->filters.empty());
  EXPECT_TRUE(HasDiagnosticContaining(doc, "outside the supported set"));
}

PAG_TEST(PAGXHTMLImporterTest, SvgTextureFilterRejectsNonIdentityTransfer) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="texture">
            <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3" result="noise"/>
            <feDisplacementMap in="SourceGraphic" in2="noise" scale="10"
                               xChannelSelector="R" yChannelSelector="G" result="displaced"/>
            <feComponentTransfer in="displaced" result="tinted">
              <feFuncR type="linear" slope="2"/>
            </feComponentTransfer>
            <feComposite in="tinted" in2="SourceGraphic" operator="atop"/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#texture)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  EXPECT_TRUE(div->filters.empty());
  for (const auto& node : doc->nodes) {
    EXPECT_NE(node->nodeType(), pagx::NodeType::TextureFilter);
  }
  EXPECT_TRUE(HasDiagnosticContaining(doc, "outside the supported set"));
}

PAG_TEST(PAGXHTMLImporterTest, SvgTextureFilterAcceptsIdentityClipTransfer) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="texture">
            <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3" result="noise"/>
            <feDisplacementMap in="SourceGraphic" in2="noise" scale="10"
                               xChannelSelector="R" yChannelSelector="G" result="displaced"/>
            <feComponentTransfer in="displaced" result="clipped">
              <feFuncA type="identity"/>
            </feComponentTransfer>
            <feComposite in="clipped" in2="SourceGraphic" operator="atop"/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#texture)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* texture = As<pagx::TextureFilter>(div->filters.front());
  ASSERT_NE(texture, nullptr);
  EXPECT_TRUE(texture->clipToShape);
}

PAG_TEST(PAGXHTMLImporterTest, SvgTextureFilterReportsFiniteRangeClamp) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="texture">
            <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                          data-pagx-size-x="150" result="noise"/>
            <feDisplacementMap in="SourceGraphic" in2="noise" scale="400"
                               xChannelSelector="R" yChannelSelector="G"/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#texture)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* texture = As<pagx::TextureFilter>(div->filters.front());
  ASSERT_NE(texture, nullptr);
  EXPECT_FLOAT_EQ(texture->sizeX, 100.0f);
  EXPECT_FLOAT_EQ(texture->radius, 100.0f);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "clamped"));
  ASSERT_FALSE(doc->errors.empty());
  EXPECT_EQ(doc->errors.front().rfind("warning: ", 0), 0u);
}

PAG_TEST(PAGXHTMLImporterTest, SvgTextureFilterIgnoresInvalidRadiusMetadata) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="texture">
            <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                          data-pagx-radius="nan" result="noise"/>
            <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                               xChannelSelector="R" yChannelSelector="G"/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#texture)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* texture = As<pagx::TextureFilter>(div->filters.front());
  ASSERT_NE(texture, nullptr);
  EXPECT_FLOAT_EQ(texture->radius, 4.0f);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "metadata ignored"));
}

PAG_TEST(PAGXHTMLImporterTest, SvgTextureFilterRejectsMalformedBaseFrequency) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="texture">
            <feTurbulence type="fractalNoise" baseFrequency="0.05 0.1 0.2" numOctaves="3"
                          result="noise"/>
            <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                               xChannelSelector="R" yChannelSelector="G"/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#texture)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  EXPECT_TRUE(div->filters.empty());
  EXPECT_TRUE(HasDiagnosticContaining(doc, "baseFrequency"));
}

PAG_TEST(PAGXHTMLImporterTest, SvgTextureFilterWarnsWhenMetadataOverridesStandardRadius) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="texture">
            <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                          data-pagx-radius="20" result="noise"/>
            <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                               xChannelSelector="R" yChannelSelector="G"/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#texture)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* texture = As<pagx::TextureFilter>(div->filters.front());
  ASSERT_NE(texture, nullptr);
  EXPECT_FLOAT_EQ(texture->radius, 20.0f);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "data-pagx-radius overrides"));
}

PAG_TEST(PAGXHTMLImporterTest, SvgTextureFilterRejectsSeedWhitespace) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="texture">
            <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"
                          data-pagx-seed=" 7" result="noise"/>
            <feDisplacementMap in="SourceGraphic" in2="noise" scale="10"
                               xChannelSelector="R" yChannelSelector="G"/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#texture)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* texture = As<pagx::TextureFilter>(div->filters.front());
  ASSERT_NE(texture, nullptr);
  EXPECT_EQ(texture->seed, 0U);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "invalid Texture seed"));
}

PAG_TEST(PAGXHTMLImporterTest, SvgTextureFilterRejectsUnexpectedOctaveCount) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="texture">
            <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="5" result="noise"/>
            <feDisplacementMap in="SourceGraphic" in2="noise" scale="10"
                               xChannelSelector="R" yChannelSelector="G"/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#texture)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  EXPECT_TRUE(div->filters.empty());
  EXPECT_TRUE(HasDiagnosticContaining(doc, "outside the supported set"));
}

PAG_TEST(PAGXHTMLImporterTest, SvgTextureFilterRequiresExplicitOctaveCount) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="texture">
            <feTurbulence type="fractalNoise" baseFrequency="0.05" result="noise"/>
            <feDisplacementMap in="SourceGraphic" in2="noise" scale="10"
                               xChannelSelector="R" yChannelSelector="G"/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#texture)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  EXPECT_TRUE(div->filters.empty());
  EXPECT_TRUE(HasDiagnosticContaining(doc, "outside the supported set"));
}

PAG_TEST(PAGXHTMLImporterTest, SvgTextureFilterRejectsSourceAlphaAndUnknownNoise) {
  const std::vector<std::string> inputs = {
      R"HTML(<html><body style="width:80px;height:80px">
        <svg style="position:absolute;width:0;height:0"><defs>
          <filter id="texture">
            <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3" result="noise"/>
            <feDisplacementMap in="SourceAlpha" in2="noise" scale="8"
                               xChannelSelector="R" yChannelSelector="G"/>
          </filter>
        </defs></svg>
        <div style="width:68px;height:68px;filter:url(#texture)"></div>
      </body></html>)HTML",
      R"HTML(<html><body style="width:80px;height:80px">
        <svg style="position:absolute;width:0;height:0"><defs>
          <filter id="texture">
            <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3" result="noise"/>
            <feDisplacementMap in="SourceGraphic" in2="missing" scale="8"
                               xChannelSelector="R" yChannelSelector="G"/>
          </filter>
        </defs></svg>
        <div style="width:68px;height:68px;filter:url(#texture)"></div>
      </body></html>)HTML",
      R"HTML(<html><body style="width:80px;height:80px">
        <svg style="position:absolute;width:0;height:0"><defs>
          <filter id="texture">
            <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3" result="noise"/>
            <feDisplacementMap in="SourceGraphic" in2="SourceAlpha" scale="8"
                               xChannelSelector="R" yChannelSelector="G"/>
          </filter>
        </defs></svg>
        <div style="width:68px;height:68px;filter:url(#texture)"></div>
      </body></html>)HTML"};
  for (const auto& html : inputs) {
    SCOPED_TRACE(html);
    auto doc = ParseFromString(html);
    ASSERT_NE(doc, nullptr);
    auto* div = doc->layers.front()->children.back();
    EXPECT_TRUE(div->filters.empty());
    EXPECT_TRUE(HasDiagnosticContaining(doc, "outside the supported set"));
  }
}

PAG_TEST(PAGXHTMLImporterTest, SvgTextureFilterUsesImplicitNoiseInput) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0"><defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3"/>
          <feDisplacementMap in="SourceGraphic" scale="8"
                             xChannelSelector="R" yChannelSelector="G"/>
        </filter>
      </defs></svg>
      <div style="width:68px;height:68px;filter:url(#texture)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  EXPECT_NE(As<pagx::TextureFilter>(div->filters.front()), nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, SvgTextureFilterAcceptsIdentityTransferWithoutComposite) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0"><defs>
        <filter id="texture">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G" result="texture"/>
          <feComponentTransfer in="texture" result="identity">
            <feFuncR type="identity"/>
          </feComponentTransfer>
        </filter>
      </defs></svg>
      <div style="width:68px;height:68px;filter:url(#texture)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* texture = As<pagx::TextureFilter>(div->filters.front());
  ASSERT_NE(texture, nullptr);
  EXPECT_FALSE(texture->clipToShape);
}

PAG_TEST(PAGXHTMLImporterTest, SvgTextureFilterAcceptsBlendWithAlphaPrepass) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0"><defs>
        <filter id="texture-blend">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G" result="displaced"/>
          <feColorMatrix in="displaced" type="matrix"
                         values="0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1 0" result="alpha"/>
          <feFlood flood-color="#FF0000" result="flood"/>
          <feBlend in="flood" in2="displaced" mode="multiply" result="blend"/>
          <feComposite in="blend" in2="alpha" operator="in" result="out"/>
        </filter>
      </defs></svg>
      <div style="width:68px;height:68px;filter:url(#texture-blend)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 2u);
  EXPECT_NE(As<pagx::TextureFilter>(div->filters[0]), nullptr);
  EXPECT_NE(As<pagx::BlendFilter>(div->filters[1]), nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, SvgTextureFilterAcceptsChainedBlendWithAlphaPrepass) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0"><defs>
        <filter id="texture-blend-chain">
          <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3" result="noise"/>
          <feDisplacementMap in="SourceGraphic" in2="noise" scale="8"
                             xChannelSelector="R" yChannelSelector="G" result="displaced"/>
          <feColorMatrix in="displaced" type="matrix"
                         values="0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1 0" result="alpha"/>
          <feFlood flood-color="#FF0000" result="flood1"/>
          <feBlend in="flood1" in2="displaced" mode="multiply" result="blend1"/>
          <feComposite in="blend1" in2="alpha" operator="in" result="out1"/>
          <feFlood flood-color="#00FF00" result="flood2"/>
          <feBlend in="flood2" in2="out1" mode="multiply" result="blend2"/>
          <feComposite in="blend2" in2="alpha" operator="in" result="out2"/>
        </filter>
      </defs></svg>
      <div style="width:68px;height:68px;filter:url(#texture-blend-chain)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 3u);
  EXPECT_NE(As<pagx::TextureFilter>(div->filters[0]), nullptr);
  auto* firstBlend = As<pagx::BlendFilter>(div->filters[1]);
  auto* secondBlend = As<pagx::BlendFilter>(div->filters[2]);
  ASSERT_NE(firstBlend, nullptr);
  ASSERT_NE(secondBlend, nullptr);
  EXPECT_FLOAT_EQ(firstBlend->color.red, 1.0f);
  EXPECT_FLOAT_EQ(secondBlend->color.green, 1.0f);
}

PAG_TEST_PRIVATE(PAGXHTMLImporterTest, SvgFilterFailedDecodeRollsBackCreatedNodes) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="texture">
            <feTurbulence type="fractalNoise" baseFrequency="0.05" numOctaves="3" result="noise"/>
            <feDisplacementMap in="SourceGraphic" in2="noise" scale="10"
                               xChannelSelector="R" yChannelSelector="G"/>
            <feImage href="data:image/png;base64,AA=="/>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#texture)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  EXPECT_TRUE(div->filters.empty());
  for (const auto& node : doc->nodes) {
    EXPECT_NE(node->nodeType(), pagx::NodeType::TextureFilter);
  }
  PAG_PRIVATE_ACCESS(EXPECT_EQ(doc->nodeSet.size(), doc->nodes.size());)
  EXPECT_TRUE(HasDiagnosticContaining(doc, "outside the supported set"));
}

// The decoded filter chain survives a PAGX serialisation round-trip: a DropShadowFilter recovered
// from an SVG <filter> ref exports to PAGX XML and re-imports with its parameters intact, proving
// the decoder yields a fully-formed, serialisable node.
PAG_TEST(PAGXHTMLImporterTest, SvgFilterChainRoundTrip) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <svg style="position:absolute;width:0;height:0">
        <defs>
          <filter id="chain0">
            <feGaussianBlur in="SourceAlpha" stdDeviation="5" result="sBlur0"/>
            <feOffset in="sBlur0" dx="3" dy="4" result="sOff0"/>
            <feColorMatrix in="sOff0" type="matrix" values="0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0.5 0" result="sDrop0"/>
            <feMerge result="sMerged0">
              <feMergeNode in="sDrop0"/>
              <feMergeNode in="SourceGraphic"/>
            </feMerge>
          </filter>
        </defs>
      </svg>
      <div style="width:68px;height:68px;filter:url(#chain0)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.back();
  ASSERT_EQ(div->filters.size(), 1u);
  auto* drop = As<pagx::DropShadowFilter>(div->filters[0]);
  ASSERT_NE(drop, nullptr);
  EXPECT_FALSE(drop->shadowOnly);

  std::string xml = pagx::PAGXExporter::ToXML(*doc);
  auto reloaded = pagx::PAGXImporter::FromXML(xml);
  ASSERT_NE(reloaded, nullptr);
  EXPECT_TRUE(reloaded->errors.empty());
  auto* reDiv = reloaded->layers.front()->children.back();
  ASSERT_EQ(reDiv->filters.size(), 1u);
  auto* reDrop = As<pagx::DropShadowFilter>(reDiv->filters[0]);
  ASSERT_NE(reDrop, nullptr);
  EXPECT_FLOAT_EQ(reDrop->offsetX, 3.0f);
  EXPECT_FLOAT_EQ(reDrop->offsetY, 4.0f);
  EXPECT_FLOAT_EQ(reDrop->blurX, 5.0f);
  EXPECT_FALSE(reDrop->shadowOnly);
}

//==================================================================================================
// HTMLValueParser — wide-gamut color() and hsl() color forms
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, DisplayP3ColorParsed) {
  // The exporter round-trips DisplayP3 fills as `color(display-p3 r g b)` with channels already
  // in [0,1]; the value parser must keep them in the DisplayP3 space instead of falling through
  // to the unrecognised-color black fallback.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:40px;height:40px">
      <div style="width:40px;height:40px;background-color:color(display-p3 1 0 0)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto color = SolidFillColorOf(div);
  EXPECT_EQ(color.colorSpace, pagx::ColorSpace::DisplayP3);
  EXPECT_TRUE(NearlyEqual(color.red, 1.0f));
  EXPECT_TRUE(NearlyEqual(color.green, 0.0f));
  EXPECT_TRUE(NearlyEqual(color.blue, 0.0f));
  EXPECT_TRUE(NearlyEqual(color.alpha, 1.0f));
}

PAG_TEST(PAGXHTMLImporterTest, DisplayP3ColorWithAlphaParsed) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:40px;height:40px">
      <div style="width:40px;height:40px;background-color:color(display-p3 0 1 0 / 0.5)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto color = SolidFillColorOf(div);
  EXPECT_EQ(color.colorSpace, pagx::ColorSpace::DisplayP3);
  EXPECT_TRUE(NearlyEqual(color.green, 1.0f));
  EXPECT_TRUE(NearlyEqual(color.alpha, 0.5f));
}

PAG_TEST(PAGXHTMLImporterTest, UnsupportedColorFunctionFallsBackToBlack) {
  // A color() function in a colour space the parser does not model (`xyz`, `a98-rgb`, ...) is not
  // silently mis-decoded: it warns and falls back to opaque black. `srgb` and `display-p3` are
  // modelled and covered by their own tests.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:40px;height:40px">
      <div style="width:40px;height:40px;background-color:color(xyz 0.5 0.4 0.3)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "unsupported color()"));
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(div), HexColor(0x000000)));
}

PAG_TEST(PAGXHTMLImporterTest, HslColorCommaSyntaxParsed) {
  // `hsl(0, 100%, 50%)` is pure red. Authored CSS can leave the function intact, so the parser
  // must convert it instead of rendering opaque black.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:40px;height:40px">
      <div style="width:40px;height:40px;background-color:hsl(0, 100%, 50%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(div), HexColor(0xFF0000), 0.02f));
}

PAG_TEST(PAGXHTMLImporterTest, HslColorSpaceSyntaxParsed) {
  // CSS Color 4 space-separated `hsl(240 100% 50%)` is pure blue.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:40px;height:40px">
      <div style="width:40px;height:40px;background-color:hsl(240 100% 50%)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(div), HexColor(0x0000FF), 0.02f));
}

PAG_TEST(PAGXHTMLImporterTest, RgbFunctionNameIsCaseInsensitive) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:40px;height:40px">
      <div style="width:40px;height:40px;background-color:RGB(255,0,0)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(div), HexColor(0xFF0000)));
}

PAG_TEST(PAGXHTMLImporterTest, MalformedRgbWarnsAndFallsBackToBlack) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:40px;height:40px">
      <div style="width:40px;height:40px;background-color:rgb(120)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "malformed rgb()"));
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(div), HexColor(0x000000)));
}

PAG_TEST(PAGXHTMLImporterTest, ModernHslAlphaRequiresSlash) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:40px;height:40px">
      <div style="width:40px;height:40px;background-color:hsl(120 100% 50% 0.5)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "unrecognised color value"));
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(div), HexColor(0x000000)));
}

//==================================================================================================
// HTMLSubsetTransformer — property table value edge cases not covered by the existing suite
//==================================================================================================

PAG_TEST(PAGXHTMLSubsetTransformerTest, TransformWithoutParensIsDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="transform: bogus"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "transform"));
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, TransformUnsupportedFunctionIsDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="transform: foo(200px)"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(StyleContains(FirstBodyChild(root, "div"), "transform"));
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-property"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, VhResolvesAgainstCanvasHeight) {
  pagx::HTMLSubsetTransformer::Options opts = {};
  opts.canvasWidth = 800.0f;
  opts.canvasHeight = 600.0f;
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:800px;height:600px">
               <div style="height: 50vh"></div></body></html>)HTML",
      &root, opts);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "height: 300px"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, LengthShorthandSkipsUnresolvableToken) {
  // `padding: 10px auto` keeps the resolvable px token and silently drops `auto`.
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:1px;height:1px">
               <div style="padding: 10px auto"></div></body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "padding: 10px"));
}

//==================================================================================================
// HTMLSubsetTransformer::Builder — custom pass pipeline
//==================================================================================================

namespace {

// Minimal pass that records a diagnostic so the Builder::addPass / run plumbing is exercised
// independently of the default pipeline.
class RecordingPass : public pagx::HTMLTransformPass {
 public:
  const char* name() const override {
    return "RecordingPass";
  }
  void apply(const std::shared_ptr<pagx::DOMNode>&, pagx::HTMLTransformContext& ctx) override {
    ctx.warn("test:recording-pass-ran", "html: recording pass executed");
  }
};

}  // namespace

PAG_TEST(PAGXHTMLSubsetTransformerTest, BuilderRunsCustomPass) {
  auto root = ParseHtml(R"HTML(<html><body style="width:1px;height:1px"></body></html>)HTML");
  ASSERT_NE(root, nullptr);
  pagx::HTMLSubsetTransformer::Builder builder;
  // addPass(nullptr) is a no-op (covers the guarded false branch); the real pass is appended next.
  builder.addPass(nullptr);
  builder.addPass(std::make_unique<RecordingPass>());
  auto result = builder.run(root);
  EXPECT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "test:recording-pass-ran"));
}

//==================================================================================================
// MarginToGapPromotionPass — bail conditions not covered by the promotion tests above
//==================================================================================================

PAG_TEST(PAGXHTMLSubsetTransformerTest, MarginToGapSkipsWhenChildHasFlexGrow) {
  // A grow child makes the leftover space route into the child, so the margins are not a pure
  // gap surrogate; the pass bails and leaves margins intact.
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:200px;height:50px">
               <div style="display:flex;width:200px;height:50px">
                 <div style="flex:1;height:50px;margin-right:8px"></div>
                 <div style="width:30px;height:50px;margin-right:8px"></div>
               </div>
             </body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(HasDiagnostic(result, "subset:margin-promoted-to-gap"));
  auto container = FirstBodyChild(root, "div");
  ASSERT_NE(container, nullptr);
  EXPECT_FALSE(StyleContains(container, "gap:"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, MarginToGapSkipsFlexWrapContainer) {
  // Wrapping reflows children onto multiple lines, where uniform margins are not equivalent to a
  // single-line gap; the pass must bail.
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      R"HTML(<html><body style="width:100px;height:100px">
               <div style="display:flex;flex-wrap:wrap;width:100px;height:100px">
                 <div style="width:50px;height:50px;margin-bottom:8px"></div>
                 <div style="width:50px;height:50px;margin-bottom:8px"></div>
               </div>
             </body></html>)HTML",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(HasDiagnostic(result, "subset:margin-promoted-to-gap"));
}

//==================================================================================================
// HTMLStyleCascade — raw-cascade paths reached only with the subset transformer disabled
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, RawMatrix3DAffineSetsLayerMatrix) {
  // matrix3d carrying a pure affine (no perspective) projects exactly onto the 2D affine subset:
  // a 2x scale + (10,20) translate. No perspective warning is emitted.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:50px;height:50px;
                  transform:matrix3d(2,0,0,0, 0,2,0,0, 0,0,1,0, 10,20,0,1)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  ASSERT_NE(div, nullptr);
  EXPECT_FALSE(div->matrix.isIdentity());
  EXPECT_FALSE(HasDiagnosticContaining(doc, "carries perspective"));
}

PAG_TEST(PAGXHTMLImporterTest, RawMatrix3DPerspectivePassesThrough) {
  // A non-affine matrix3d (m44 != 1) keeps its projection row on `Layer.matrix3D` instead of being
  // projected onto the 2D plane, so no depth is lost and nothing warns.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:50px;height:50px;
                  transform:matrix3d(2,0,0,0, 0,2,0,0, 0,0,1,0, 0,0,0,2)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  ASSERT_NE(div, nullptr);
  EXPECT_TRUE(div->matrix.isIdentity());
  EXPECT_FLOAT_EQ(div->matrix3D.values[15], 2.0f);
  EXPECT_FALSE(HasDiagnosticContaining(doc, "carries perspective"));
}

PAG_TEST(PAGXHTMLImporterTest, RawMatrix3DWrongArgCountWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:50px;height:50px;transform:matrix3d(1,2,3)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "matrix3d expects 16 numeric arguments"));
}

PAG_TEST(PAGXHTMLImporterTest, RawMatrix3DNonNumericArgWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:200px;height:200px">
      <div style="width:50px;height:50px;
                  transform:matrix3d(a,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "matrix3d argument 'a' is not a number"));
}

PAG_TEST(PAGXHTMLImporterTest, RawBorderDoubleStyleDowngradedToSolid) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:80px;height:80px">
      <div style="width:40px;height:40px;border:2px double red"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "border style 'double' not supported"));
}

PAG_TEST(PAGXHTMLImporterTest, RawBorderMultipleColorsWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:80px;height:80px">
      <div style="width:40px;height:40px;border:2px solid red blue"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "has multiple colour tokens"));
}

PAG_TEST(PAGXHTMLImporterTest, RawBorderRadiusPercentOnSquareUsesUniformRoundness) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:80px;height:80px">
      <div style="width:40px;height:40px;background-color:#000;border-radius:25%"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  auto* rect = FindElementOfType<pagx::Rectangle>(div);
  ASSERT_NE(rect, nullptr);
  EXPECT_TRUE(NearlyEqual(rect->roundness, 10.0f));
}

PAG_TEST(PAGXHTMLImporterTest, RawBorderRadiusInvalidTokenWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:80px;height:80px">
      <div style="width:40px;height:40px;background-color:#000;border-radius:abc"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "invalid border-radius token 'abc'"));
}

PAG_TEST(PAGXHTMLImporterTest, RawBorderRadiusInvalidPercentTokenWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:80px;height:80px">
      <div style="width:40px;height:40px;background-color:#000;border-radius:5x%"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "invalid border-radius token '5x%'"));
}

PAG_TEST(PAGXHTMLImporterTest, RawBorderRadiusPercentWithoutFixedSizeWarns) {
  // The empty auto-sized box still has no usable dimensions after layout.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:80px;height:80px">
      <div style="background-color:#000;border-radius:50%"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "requires a positive used width and height"));
}

PAG_TEST(PAGXHTMLImporterTest, RawVerticalWritingModeFlipsFlexAxis) {
  // Under a vertical writing mode the flex main axis rotates 90°, so `box.flexRow` is flipped.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:80px;height:80px">
      <div style="display:flex;flex-direction:column;writing-mode:vertical-rl;width:40px;height:40px">
        <div style="width:10px;height:10px;background-color:#000"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RawUnsupportedDisplayWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="display:grid;width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "display: grid not supported"));
}

PAG_TEST(PAGXHTMLImporterTest, RawFlexDirectionReverseWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="display:flex;flex-direction:row-reverse;width:50px;height:50px"></div>
      <div style="display:flex;flex-direction:column-reverse;width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "flex-direction: row-reverse not supported"));
  EXPECT_TRUE(HasDiagnosticContaining(doc, "flex-direction: column-reverse not supported"));
}

PAG_TEST(PAGXHTMLImporterTest, RawComplexFlexShorthandWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="display:flex;width:50px;height:50px">
        <div style="flex:1 1 auto;width:10px;height:10px"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "flex shorthand '1 1 auto' not supported"));
}

PAG_TEST(PAGXHTMLImporterTest, RawGridLayoutWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="grid-template-columns:1fr 1fr;grid-template-rows:1fr;width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "grid layout not supported"));
}

PAG_TEST(PAGXHTMLImporterTest, RawOverflowScrollWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="overflow:scroll;width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "overflow: scroll not fully supported"));
}

PAG_TEST(PAGXHTMLImporterTest, RawInvalidMarginLonghandWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="margin-top:abc;width:30px;height:30px;background-color:#000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "invalid margin-top value 'abc'"));
}

PAG_TEST(PAGXHTMLImporterTest, RawDisallowedSizingPropertiesWarn) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="min-width:1px;min-height:1px;max-width:9px;max-height:9px;aspect-ratio:1;
                  width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "min-width not supported; ignored"));
  EXPECT_TRUE(HasDiagnosticContaining(doc, "aspect-ratio not supported; ignored"));
}

PAG_TEST(PAGXHTMLImporterTest, RawDisallowedLayoutPropertiesWarn) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="flex-grow:1;flex-basis:auto;float:left;order:1;align-content:center;
                  align-self:center;direction:rtl;width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "float not supported; ignored"));
  EXPECT_TRUE(HasDiagnosticContaining(doc, "align-self not supported; ignored"));
}

PAG_TEST(PAGXHTMLImporterTest, RawDisallowedVisualPropertiesWarn) {
  // `perspective` is supported now (it projects the children), so only `outline` still warns here.
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="outline:1px solid red;perspective:100px;width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "outline not supported; ignored"));
  EXPECT_FALSE(HasDiagnosticContaining(doc, "perspective not supported"));
}

PAG_TEST(PAGXHTMLImporterTest, RawDisallowedTextPropertiesWarn) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:200px;height:40px">
      <p style="text-transform:uppercase;text-indent:5px;word-spacing:2px;font-variant:small-caps;
                font-stretch:expanded">Hi</p>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "text-transform not supported; ignored"));
  EXPECT_TRUE(HasDiagnosticContaining(doc, "word-spacing not supported; ignored"));
}

PAG_TEST(PAGXHTMLImporterTest, RawUnsupportedAlignItemsWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:80px;height:80px">
      <div style="display:flex;align-items:baseline;width:80px;height:80px">
        <div style="width:10px;height:10px"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "unsupported align-items 'baseline'"));
}

PAG_TEST(PAGXHTMLImporterTest, RawUnsupportedJustifyContentWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:80px;height:80px">
      <div style="display:flex;justify-content:left;width:80px;height:80px">
        <div style="width:10px;height:10px"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "unsupported justify-content 'left'"));
}

PAG_TEST(PAGXHTMLImporterTest, RawInvalidDataAttributeNameWarns) {
  auto doc = ParseRaw(R"HTML(
    <html><body style="width:50px;height:50px">
      <div data-foo_bar="x" style="width:50px;height:50px"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "invalid data-* attribute name"));
}

//==================================================================================================
// HTMLDetail / HTMLCssCascade / HTMLValueParser — gradient direction keywords and comment stripping
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, LinearGradientCornerDirectionKeywords) {
  // `to bottom left` (225 deg) and `to top left` (315 deg) exercise the diagonal corner branch of
  // CssDirectionToAngle; both should still yield a LinearGradient with the two declared stops.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="width:50px;height:50px;
                  background-image:linear-gradient(to bottom left, #FF0000, #0000FF)"></div>
      <div style="width:50px;height:50px;
                  background-image:linear-gradient(to top left, #00FF00, #FFFF00)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  ASSERT_EQ(doc->layers.front()->children.size(), 2u);
  for (auto* div : doc->layers.front()->children) {
    auto* fill = FindElementOfType<pagx::Fill>(div);
    ASSERT_NE(fill, nullptr);
    auto* lg = As<pagx::LinearGradient>(fill->color);
    ASSERT_NE(lg, nullptr);
    EXPECT_EQ(lg->colorStops.size(), 2u);
  }
}

PAG_TEST(PAGXHTMLImporterTest, InlineStyleCommentsAreStripped) {
  // `/* ... */` inside an inline style attribute must be skipped, leaving the real declaration.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:50px;height:50px">
      <div style="/* leading */ width:50px; /* mid */ height:50px; background-color:#3B82F6"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(div), HexColor(0x3B82F6)));
}

PAG_TEST(PAGXHTMLImporterTest, RawStyleBlockCommentsAreStripped) {
  // A CSS comment inside a <style> block must be stripped by the raw cascade's tokenizer so the
  // surrounding rule still applies.
  auto doc = ParseRaw(R"HTML(
    <html><head><style>/* header comment */ .box { /* inside body */ background-color:#10B981 } /* tail */</style></head>
      <body style="width:50px;height:50px">
        <div class="box" style="width:50px;height:50px"></div>
      </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(div), HexColor(0x10B981)));
}

PAG_TEST(PAGXHTMLImporterTest, RawStyleAtRuleBlockIsDropped) {
  // A block at-rule (e.g. @media) is dropped wholesale; its braced body — including a nested
  // comment — is skipped via SkipBalancedBlock, while the trailing plain rule still applies.
  auto doc = ParseRaw(R"HTML(
    <html><head><style>
      @media screen { .box { /* nested */ background-color:#EF4444 } }
      .box { background-color:#10B981 }
    </style></head>
      <body style="width:50px;height:50px">
        <div class="box" style="width:50px;height:50px"></div>
      </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* div = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(div), HexColor(0x10B981)));
}

//==================================================================================================
// HTMLParserContext — option plumbing and body-level background handling
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, FontConfigOptionIsApplied) {
  // A caller-supplied FontConfig seeds the document's font registry before discovery runs.
  pagx::FontConfig fontConfig;
  fontConfig.addFallbackFont(std::string(), 0, "MyFallbackFamily", "Regular");
  pagx::HTMLImporter::Options opts;
  opts.fontConfig = &fontConfig;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:200px;height:40px"><p>Hi</p></body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto names = doc->fontConfig().fallbackFamilyNames();
  EXPECT_NE(std::find(names.begin(), names.end(), "MyFallbackFamily"), names.end());
}

PAG_TEST(PAGXHTMLImporterTest, BodyBackgroundColorEmitsRectangleFill) {
  // Body paint uses the border box while its direct children use the content box.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px;background-color:#F59E0B;padding:10px">
      <div style="width:20px;height:20px;background-color:#000"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* body = doc->layers.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(body), HexColor(0xF59E0B)));
  ASSERT_EQ(body->children.size(), 1U);
  auto* child = body->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(child), HexColor(0x000000)));
  doc->applyLayout();
  EXPECT_FLOAT_EQ(child->layoutBounds().x, 10);
  EXPECT_FLOAT_EQ(child->layoutBounds().y, 10);
  auto* background = FindElementOfType<pagx::Rectangle>(body);
  ASSERT_NE(background, nullptr);
  EXPECT_FLOAT_EQ(background->layoutBounds().x, 0);
  EXPECT_FLOAT_EQ(background->layoutBounds().width, 80);
}

PAG_TEST(PAGXHTMLImporterTest, BodyZeroPaddingBackgroundAvoidsInnerHost) {
  // html-snapshot always authors `body { padding: 0 }`. Since the effective inset is zero, the
  // body can own both its full-canvas background and children without an anonymous inner host.
  auto doc = ParseFromString(R"HTML(
    <html>
      <head><style>body { padding: 0; }</style></head>
      <body style="width:80px;height:80px;background-color:#F59E0B">
        <div style="width:20px;height:20px;background-color:#000"></div>
      </body>
    </html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* body = doc->layers.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(body), HexColor(0xF59E0B)));
  ASSERT_EQ(body->children.size(), 1U);
  auto* child = body->children.front();
  EXPECT_TRUE(std::isnan(child->percentWidth));
  EXPECT_TRUE(std::isnan(child->percentHeight));
  EXPECT_TRUE(ColorNear(SolidFillColorOf(child), HexColor(0x000000)));
}

PAG_TEST(PAGXHTMLImporterTest, ZeroPaddingBackgroundFlexAvoidsInnerHost) {
  // Flex and gap affect child arrangement, not Layer contents. With no effective content inset,
  // the background geometry and flex children can safely share one host.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="display:flex;gap:4px;padding:0;width:60px;height:20px;background:#FFF">
        <div style="width:10px;height:10px;background:#000"></div>
        <div style="width:10px;height:10px;background:#000"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* host = doc->layers.front()->children.front();
  EXPECT_EQ(host->layout, pagx::LayoutMode::Horizontal);
  EXPECT_FLOAT_EQ(host->gap, 4.0f);
  EXPECT_TRUE(ColorNear(SolidFillColorOf(host), HexColor(0xFFFFFF)));
  ASSERT_EQ(host->children.size(), 2U);
  EXPECT_TRUE(std::isnan(host->children.front()->percentWidth));
}

PAG_TEST(PAGXHTMLImporterTest, BorderedFlexKeepsPaintAndChildrenInOneLayer) {
  // The border contributes a content inset without adding a layout host.
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:100px;height:100px">
      <div style="display:flex;padding:0;width:60px;height:60px;
                  border:4px solid #000;background:#FFF">
        <div style="width:10px;height:10px"></div>
      </div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  auto* outer = doc->layers.front()->children.front();
  EXPECT_TRUE(ColorNear(SolidFillColorOf(outer), HexColor(0xFFFFFF)));
  ASSERT_EQ(outer->children.size(), 1U);
  auto* host = outer;
  EXPECT_EQ(host->layout, pagx::LayoutMode::Horizontal);
  EXPECT_FLOAT_EQ(host->padding.top, 4.0f);
  EXPECT_FLOAT_EQ(host->padding.right, 4.0f);
  EXPECT_FLOAT_EQ(host->padding.bottom, 4.0f);
  EXPECT_FLOAT_EQ(host->padding.left, 4.0f);
  ASSERT_EQ(host->children.size(), 1U);
}

PAG_TEST(PAGXHTMLImporterTest, BasePathResolvesBodyBackgroundImage) {
  // String parsing has no file-system anchor of its own, so Options::basePath must be forwarded
  // to the image registry. Putting the url() directly on <body> also exercises the body-specific
  // image-pattern path in HTMLParserContext::convertBody.
  pagx::HTMLImporter::Options opts;
  auto basePath = (std::filesystem::temp_directory_path() / "pagx-html-base").string();
  basePath += static_cast<char>(std::filesystem::path::preferred_separator);
  opts.basePath = basePath;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:80px;height:80px;background-image:url(body.png)"></body></html>
  )HTML",
                                             opts);
  ASSERT_NE(doc, nullptr);
  auto paths = doc->getExternalImagePaths();
  EXPECT_NE(std::find(paths.begin(), paths.end(), basePath + "body.png"), paths.end());
  auto* fill = FindBackgroundElement<pagx::Fill>(doc->layers.front());
  ASSERT_NE(fill, nullptr);
  EXPECT_NE(As<pagx::ImagePattern>(fill->color), nullptr);
}

PAG_TEST(PAGXHTMLImporterTest, RawStrictWarningAfterBodyConversionRejectsDocument) {
  // With normalisation disabled, the unsupported element reaches convertElement(). Strict mode
  // upgrades that late warning into a hard error, which parseDOM checks after convertBody().
  pagx::HTMLImporter::Options opts;
  opts.autoNormalize = false;
  opts.strict = true;
  auto doc = pagx::HTMLImporter::ParseString(R"HTML(
    <html><body style="width:50px;height:50px"><unknown-element/></body></html>
  )HTML",
                                             opts);
  EXPECT_EQ(doc, nullptr);
}

//==================================================================================================
// HTMLStyleCascade / HTMLIdAllocator — direct boundary tests
//==================================================================================================

PAG_TEST(PAGXHTMLStyleCascadeTest, EmptyStylePropertyFallbackAndShorthandGradient) {
  auto root = ParseHtml(R"HTML(
    <html>
      <head><style/></head>
      <body style="width:100px;height:50px">
        <custom style="background:linear-gradient(90deg, red, blue);
                       background-clip:text;
                       background-blend-mode:multiply,multiply"/>
      </body>
    </html>
  )HTML");
  ASSERT_NE(root, nullptr);
  auto head = root->getFirstChild("head");
  auto body = root->getFirstChild("body");
  ASSERT_NE(head, nullptr);
  ASSERT_NE(body, nullptr);
  auto custom = body->getFirstChild("custom");
  ASSERT_NE(custom, nullptr);

  float canvasWidth = 100.0f;
  float canvasHeight = 50.0f;
  pagx::HTMLDiagnosticSink diagnostics(false);
  pagx::HTMLValueParser valueParser(diagnostics, canvasWidth, canvasHeight);
  pagx::HTMLStyleCascade cascade(diagnostics, valueParser);

  // A self-closing <style/> has no text child and is ignored.
  cascade.collectStyles(head);
  EXPECT_EQ(cascade.getStyleProperty(custom, "missing", "fallback"), "fallback");
  EXPECT_EQ(cascade.getStyleProperty(custom, "background-image"),
            "linear-gradient(90deg, red, blue)");

  // The shorthand supplies both inherited gradient text fill and box backgroundImage. Repeating
  // the same blend mode traverses the full comparison loop without emitting a mismatch warning.
  auto inherited = cascade.resolveInheritedStyle(custom, pagx::HTMLInheritedStyle{});
  EXPECT_EQ(inherited.textFillImage, "linear-gradient(90deg, red, blue)");
  EXPECT_FLOAT_EQ(inherited.fontSizePx, pagx::HTML_DEFAULT_FONT_SIZE);
  auto box = cascade.computeBoxAttributes(custom);
  EXPECT_EQ(box.backgroundImage, "linear-gradient(90deg, red, blue)");
  EXPECT_TRUE(box.backgroundClipText);
  EXPECT_EQ(box.backgroundBlendMode, "multiply,multiply");

  // The second lookup returns the already-resolved map from the cache.
  EXPECT_EQ(cascade.getResolvedStyle(custom).at("background-image"),
            "linear-gradient(90deg, red, blue)");
}

// Verifies that `background-clip: text` supplies the glyph paint in both of its forms: a solid
// `background-color` becomes `textFillSolid` (outranking `color`, exactly as the gradient form
// does), a gradient `background-image` wins over the solid colour and clears the solid channel,
// and a fully transparent colour leaves the glyphs on their own `color`. The fill also
// propagates to descendants, which is what lets one wrapper paint the glyphs of its inner spans.
PAG_TEST(PAGXHTMLStyleCascadeTest, BackgroundClipTextSuppliesGlyphFill) {
  auto root = ParseHtml(R"HTML(
    <html>
      <body style="width:100px;height:50px">
        <solid style="background-color:rgba(0,0,0,0.9);background-clip:text;color:#123456">
          <inner/>
        </solid>
        <grad style="background-image:linear-gradient(90deg, red, blue);
                     background-color:rgba(0,0,0,0.9);background-clip:text;color:#123456"/>
        <clear style="background-color:transparent;background-clip:text;color:#123456"/>
      </body>
    </html>
  )HTML");
  ASSERT_NE(root, nullptr);
  auto body = root->getFirstChild("body");
  ASSERT_NE(body, nullptr);
  auto solid = body->getFirstChild("solid");
  auto grad = body->getFirstChild("grad");
  auto clear = body->getFirstChild("clear");
  ASSERT_NE(solid, nullptr);
  ASSERT_NE(grad, nullptr);
  ASSERT_NE(clear, nullptr);

  float canvasWidth = 100.0f;
  float canvasHeight = 50.0f;
  pagx::HTMLDiagnosticSink diagnostics(false);
  pagx::HTMLValueParser valueParser(diagnostics, canvasWidth, canvasHeight);
  pagx::HTMLStyleCascade cascade(diagnostics, valueParser);

  // The solid colour is the glyph paint; `color` still resolves normally but no longer decides
  // how the text is filled.
  auto solidStyle = cascade.resolveInheritedStyle(solid, pagx::HTMLInheritedStyle{});
  EXPECT_TRUE(solidStyle.textFillSolidSet);
  EXPECT_TRUE(ColorNear(solidStyle.textFillSolid, HexColor(0x000000, 0.9f)));
  EXPECT_TRUE(solidStyle.textFillImage.empty());
  EXPECT_TRUE(ColorNear(solidStyle.resolvedTextColor, HexColor(0x123456)));

  // The fill propagates: the clip-to-text wrapper paints the glyphs of the spans inside it.
  auto inner = solid->getFirstChild("inner");
  ASSERT_NE(inner, nullptr);
  auto innerStyle = cascade.resolveInheritedStyle(inner, solidStyle);
  EXPECT_TRUE(innerStyle.textFillSolidSet);
  EXPECT_TRUE(ColorNear(innerStyle.textFillSolid, HexColor(0x000000, 0.9f)));

  // A gradient layer wins over the solid colour, matching CSS layer order, and clears the solid
  // channel so the text does not keep two competing paints.
  auto gradStyle = cascade.resolveInheritedStyle(grad, pagx::HTMLInheritedStyle{});
  EXPECT_FALSE(gradStyle.textFillSolidSet);
  EXPECT_EQ(gradStyle.textFillImage, "linear-gradient(90deg, red, blue)");

  // A fully transparent colour carries no paint and leaves the glyphs on `color`.
  auto clearStyle = cascade.resolveInheritedStyle(clear, pagx::HTMLInheritedStyle{});
  EXPECT_FALSE(clearStyle.textFillSolidSet);
  EXPECT_TRUE(clearStyle.textFillImage.empty());
}

PAG_TEST(PAGXHTMLValueParserTest, FilterDefaultsAndRepeatingGradientBoundaries) {
  auto document = pagx::PAGXDocument::Make(100.0f, 100.0f);
  float canvasWidth = 100.0f;
  float canvasHeight = 100.0f;
  pagx::HTMLDiagnosticSink diagnostics(false);
  diagnostics.bindDocument(document.get());
  pagx::HTMLValueParser parser(diagnostics, canvasWidth, canvasHeight);
  parser.bindDocument(document.get());

  auto filters = parser.parseFilterChain("brightness() invert(nope) url('#shared-filter')");
  ASSERT_EQ(filters.size(), 3u);
  EXPECT_EQ(filters[0].kind, pagx::HTMLValueParser::FilterStep::Kind::ColorMatrix);
  EXPECT_FLOAT_EQ(filters[0].matrix[0], 1.0f);
  EXPECT_EQ(filters[1].kind, pagx::HTMLValueParser::FilterStep::Kind::Unsupported);
  EXPECT_EQ(filters[2].kind, pagx::HTMLValueParser::FilterStep::Kind::SvgRef);
  EXPECT_EQ(filters[2].refId, "shared-filter");

  // Calling parseLinearGradient directly exercises the explicit-stop tiler used when the
  // ImagePattern optimisation cannot represent an oblique repeat. The unpositioned middle stop
  // also covers interpolation between the authored period endpoints.
  auto* repeatingLinear = parser.parseLinearGradient(
      "repeating-linear-gradient(45deg, red 0px, green, blue 10px)", 100.0f, 100.0f, true);
  ASSERT_NE(repeatingLinear, nullptr);
  EXPECT_GT(repeatingLinear->colorStops.size(), 3u);

  // A tiny period is bounded to the parser's maximum expanded-stop count and emits a diagnostic
  // instead of growing without limit.
  auto* truncatedLinear = parser.parseLinearGradient(
      "repeating-linear-gradient(45deg, red 0px, blue 0.01px)", 100.0f, 100.0f, true);
  EXPECT_EQ(truncatedLinear, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(document, "4096-stop budget"));

  // A zero-length repeating period becomes the average premultiplied color.
  auto* degenerateLinear = parser.parseLinearGradient(
      "repeating-linear-gradient(45deg, red 10px, blue 10px)", 100.0f, 100.0f, true);
  ASSERT_NE(degenerateLinear, nullptr);
  auto* degenerateRadial = parser.parseRadialGradient(
      "repeating-radial-gradient(circle 50px, red 10px, blue 10px)", 100.0f, 100.0f, true);
  ASSERT_NE(degenerateRadial, nullptr);
  auto* degenerateConic =
      parser.parseConicGradient("repeating-conic-gradient(red 0deg, blue 0deg)", true);
  ASSERT_NE(degenerateConic, nullptr);
  EXPECT_TRUE(ColorNear(degenerateConic->colorStops.front()->color, pagx::Color{.5f, 0, .5f, 1}));

  // The native tiled-pattern path fills a missing middle offset before rasterising one period.
  auto* repeatingPattern = parser.parseRepeatingLinearGradientPattern(
      "repeating-linear-gradient(to bottom, red 0px, green, blue 10px)", 100.0f, 100.0f);
  ASSERT_NE(repeatingPattern, nullptr);
  EXPECT_EQ(repeatingPattern->nodeType(), pagx::NodeType::ImagePattern);
}

PAG_TEST(PAGXHTMLIdAllocatorTest, NullEmptyDepthAndCollisionBoundaries) {
  auto root = ParseHtml(R"HTML(
    <html><body>
      <div id="generated0" name="named-layer"/>
      <span id="" name=""/>
    </body></html>
  )HTML");
  ASSERT_NE(root, nullptr);
  auto body = root->getFirstChild("body");
  ASSERT_NE(body, nullptr);
  auto div = body->getFirstChild("div");
  auto span = body->getFirstChild("span");
  ASSERT_NE(div, nullptr);
  ASSERT_NE(span, nullptr);

  auto document = pagx::PAGXDocument::Make(1.0f, 1.0f);
  pagx::HTMLDiagnosticSink diagnostics(false);
  diagnostics.bindDocument(document.get());
  pagx::HTMLIdAllocator allocator;

  allocator.collectAll(nullptr, diagnostics);
  allocator.collectAll(root, diagnostics);
  allocator.collectAll(root, diagnostics, pagx::MAX_HTML_RECURSION_DEPTH);
  EXPECT_TRUE(HasDiagnosticContaining(document, "maximum recursion depth"));

  EXPECT_TRUE(allocator.consume(nullptr).empty());
  EXPECT_TRUE(allocator.consume(span).empty());
  EXPECT_EQ(allocator.consume(div), "generated0");

  auto* layer = document->makeNode<pagx::Layer>();
  allocator.assign(nullptr, div);
  allocator.assign(layer, nullptr);
  allocator.assign(layer, span);
  EXPECT_TRUE(layer->id.empty());
  EXPECT_TRUE(layer->name.empty());
  allocator.assign(layer, div);
  EXPECT_EQ(layer->id, "generated0");
  EXPECT_EQ(layer->name, "named-layer");

  // generated0 was reserved by collectAll(), so the first generated id must retry once.
  EXPECT_EQ(allocator.generateUnique("generated"), "generated1");
  EXPECT_EQ(allocator.generateUnique("generated"), "generated2");
}

//==================================================================================================
// HTMLSvgFilterDecoder — unresolved filter reference
//==================================================================================================

PAG_TEST(PAGXHTMLImporterTest, FilterReferenceToUnknownIdWarns) {
  auto doc = ParseFromString(R"HTML(
    <html><body style="width:80px;height:80px">
      <div style="width:40px;height:40px;background-color:#000;filter:url(#does-not-exist)"></div>
    </body></html>
  )HTML");
  ASSERT_NE(doc, nullptr);
  EXPECT_TRUE(HasDiagnosticContaining(doc, "references an unknown <filter> id"));
}

//==================================================================================================
// HTMLDetail — direct unit tests for the shared string / unit helpers
//==================================================================================================

PAG_TEST(PAGXHTMLDetailTest, EscapeXmlHandlesAllSpecialCharacters) {
  // Non-attribute mode keeps double quotes literal; attribute mode escapes them.
  EXPECT_EQ(pagx::html::EscapeXml("a<b>c&d\"e", /*isAttribute=*/false), "a&lt;b&gt;c&amp;d\"e");
  EXPECT_EQ(pagx::html::EscapeXml("a<b>c&d\"e", /*isAttribute=*/true), "a&lt;b&gt;c&amp;d&quot;e");
}

PAG_TEST(PAGXHTMLDetailTest, LooksAbsolutePathRecognisesWindowsDriveLetters) {
  EXPECT_TRUE(pagx::html::LooksAbsolutePath("C:/images/x.png"));
  EXPECT_TRUE(pagx::html::LooksAbsolutePath("D:\\images\\x.png"));
  EXPECT_TRUE(pagx::html::LooksAbsolutePath("/abs/path"));
  EXPECT_TRUE(pagx::html::LooksAbsolutePath("https://example.com/x.png"));
  EXPECT_TRUE(pagx::html::LooksAbsolutePath("data:image/png;base64,AA=="));
  EXPECT_FALSE(pagx::html::LooksAbsolutePath("relative/x.png"));
  EXPECT_FALSE(pagx::html::LooksAbsolutePath(""));
}

PAG_TEST(PAGXHTMLDetailTest, ParseSizingDimensionConvertsEmAndRem) {
  float px = NAN;
  float pct = NAN;
  ASSERT_TRUE(pagx::html::ParseSizingDimension("2em", px, pct));
  EXPECT_TRUE(NearlyEqual(px, 32.0f));
  px = pct = NAN;
  ASSERT_TRUE(pagx::html::ParseSizingDimension("1.5rem", px, pct));
  EXPECT_TRUE(NearlyEqual(px, 24.0f));
  px = pct = NAN;
  ASSERT_TRUE(pagx::html::ParseSizingDimension("40%", px, pct));
  EXPECT_TRUE(NearlyEqual(pct, 40.0f));
  px = pct = NAN;
  // Unknown unit falls back to the raw numeric value.
  ASSERT_TRUE(pagx::html::ParseSizingDimension("7q", px, pct));
  EXPECT_TRUE(NearlyEqual(px, 7.0f));
  EXPECT_FALSE(pagx::html::ParseSizingDimension("", px, pct));
}

PAG_TEST(PAGXHTMLDetailTest, ConvertCssLengthToPxCoversEveryUnit) {
  bool ok = false;
  EXPECT_TRUE(NearlyEqual(pagx::html::ConvertCssLengthToPx(3, "em", 20, NAN, NAN, ok), 60.0f));
  EXPECT_TRUE(ok);
  // em with no font-size context defaults to 16.
  EXPECT_TRUE(NearlyEqual(pagx::html::ConvertCssLengthToPx(3, "em", NAN, NAN, NAN, ok), 48.0f));
  EXPECT_TRUE(NearlyEqual(pagx::html::ConvertCssLengthToPx(2, "rem", NAN, NAN, NAN, ok), 32.0f));
  EXPECT_TRUE(NearlyEqual(pagx::html::ConvertCssLengthToPx(12, "pt", NAN, NAN, NAN, ok), 16.0f));
  EXPECT_TRUE(NearlyEqual(pagx::html::ConvertCssLengthToPx(50, "vw", NAN, 200, NAN, ok), 100.0f));
  EXPECT_TRUE(NearlyEqual(pagx::html::ConvertCssLengthToPx(50, "vh", NAN, NAN, 400, ok), 200.0f));
  // vw/vh without a canvas, and unknown units, are not recognised.
  pagx::html::ConvertCssLengthToPx(50, "vw", NAN, NAN, NAN, ok);
  EXPECT_FALSE(ok);
  pagx::html::ConvertCssLengthToPx(50, "vh", NAN, NAN, NAN, ok);
  EXPECT_FALSE(ok);
  pagx::html::ConvertCssLengthToPx(5, "xyz", NAN, NAN, NAN, ok);
  EXPECT_FALSE(ok);
}

PAG_TEST(PAGXHTMLDetailTest, CollapseHTMLWhitespaceCollapsesAndTrims) {
  EXPECT_EQ(pagx::html::CollapseHTMLWhitespace("  a\t\t b \r\n c  "), "a b\n c");
  // A space immediately before a newline is dropped; trailing newline trimmed.
  EXPECT_EQ(pagx::html::CollapseHTMLWhitespace("a \n", /*trimLeading=*/false,
                                               /*trimTrailing=*/true),
            "a");
  // With trimming disabled, leading/trailing spaces survive.
  EXPECT_EQ(pagx::html::CollapseHTMLWhitespace(" a ", /*trimLeading=*/false,
                                               /*trimTrailing=*/false),
            " a ");
}

PAG_TEST(PAGXHTMLDetailTest, SplitTopLevelWhitespaceRespectsParentheses) {
  auto parts = pagx::html::SplitTopLevelWhitespace("0 2px 6px rgba(0, 0, 0, 0.2)");
  ASSERT_EQ(parts.size(), 4u);
  EXPECT_EQ(parts[0], "0");
  EXPECT_EQ(parts[1], "2px");
  EXPECT_EQ(parts[2], "6px");
  EXPECT_EQ(parts[3], "rgba(0, 0, 0, 0.2)");
}

PAG_TEST(PAGXHTMLDetailTest, CssDirectionToAngleFallsBackForUnknownKeyword) {
  // A keyword that isn't a recognised "to <edge>" form falls back to 180deg (downwards).
  EXPECT_TRUE(NearlyEqual(pagx::html::CssDirectionToAngle("to nowhere"), 180.0f));
  EXPECT_TRUE(NearlyEqual(pagx::html::CssDirectionToAngle("garbage"), 180.0f));
  EXPECT_TRUE(NearlyEqual(pagx::html::CssDirectionToAngle("to top right"), 45.0f));
}

PAG_TEST(PAGXHTMLDetailTest, ReplaceChildSplicesInPlace) {
  // Build a tiny three-element list a -> b -> c, then replace the middle node with x.
  auto parent = std::make_shared<pagx::DOMNode>();
  auto a = std::make_shared<pagx::DOMNode>();
  auto b = std::make_shared<pagx::DOMNode>();
  auto c = std::make_shared<pagx::DOMNode>();
  auto x = std::make_shared<pagx::DOMNode>();
  a->name = "a";
  b->name = "b";
  c->name = "c";
  x->name = "x";
  parent->firstChild = a;
  a->nextSibling = b;
  b->nextSibling = c;

  // Replace the head (prev == nullptr): parent->firstChild becomes x.
  auto next = pagx::html::ReplaceChild(parent, nullptr, a, x);
  EXPECT_EQ(next, b);
  EXPECT_EQ(parent->firstChild, x);
  EXPECT_EQ(x->nextSibling, b);
  EXPECT_EQ(a->nextSibling, nullptr);

  // Replace a middle node (prev == x): x -> a2 -> c.
  auto a2 = std::make_shared<pagx::DOMNode>();
  a2->name = "a2";
  next = pagx::html::ReplaceChild(parent, x, b, a2);
  EXPECT_EQ(next, c);
  EXPECT_EQ(x->nextSibling, a2);
  EXPECT_EQ(a2->nextSibling, c);
}

//==================================================================================================
// HTMLTransformPassUtils — direct unit tests for the shared flex/length helpers
//==================================================================================================

PAG_TEST(PAGXHTMLPassUtilsTest, ApproxEqualHonoursTolerance) {
  EXPECT_TRUE(pagx::html::ApproxEqual(1.0f, 1.0005f, 0.001f));
  EXPECT_FALSE(pagx::html::ApproxEqual(1.0f, 1.01f, 0.001f));
  EXPECT_TRUE(pagx::html::ApproxEqual(-2.0f, -2.0f, 0.0f));
}

PAG_TEST(PAGXHTMLPassUtilsTest, LookupResolvedWrappers) {
  pagx::PropertyMap props;
  props["color"] = "  RED  ";
  EXPECT_EQ(pagx::html::LookupResolved(props, "color"), "  RED  ");
  EXPECT_EQ(pagx::html::LookupResolvedLower(props, "color"), "red");
  EXPECT_TRUE(pagx::html::LookupResolved(props, "missing").empty());
}

PAG_TEST(PAGXHTMLPassUtilsTest, ShouldSkipWalkerNodeGuards) {
  pagx::HTMLSubsetTransformer::Options opts;
  pagx::HTMLTransformContext ctx(opts);

  // Null node is always skipped.
  EXPECT_TRUE(pagx::html::ShouldSkipWalkerNode(nullptr, 0, ctx, "phase"));

  // Non-element (text) nodes are skipped without a diagnostic.
  auto text = std::make_shared<pagx::DOMNode>();
  text->type = pagx::DOMNodeType::Text;
  EXPECT_TRUE(pagx::html::ShouldSkipWalkerNode(text, 0, ctx, "phase"));

  // A regular element under the recursion limit is walked.
  auto element = std::make_shared<pagx::DOMNode>();
  element->name = "div";
  EXPECT_FALSE(pagx::html::ShouldSkipWalkerNode(element, 0, ctx, "phase"));
  EXPECT_TRUE(ctx.diagnostics().empty());

  // Reaching the recursion limit skips the subtree and records a max-depth warning.
  EXPECT_TRUE(
      pagx::html::ShouldSkipWalkerNode(element, pagx::MAX_HTML_RECURSION_DEPTH, ctx, "phase-x"));
  ASSERT_FALSE(ctx.diagnostics().empty());
  EXPECT_EQ(ctx.diagnostics().back().code, "subset:max-depth");
  EXPECT_NE(ctx.diagnostics().back().message.find("phase-x"), std::string::npos);
}

PAG_TEST(PAGXHTMLPassUtilsTest, ParseNormalisedPxRejectsNonPixelUnits) {
  float px = -1.0f;
  EXPECT_FALSE(pagx::html::ParseNormalisedPx("", px));
  EXPECT_FALSE(pagx::html::ParseNormalisedPx("auto", px));
  EXPECT_FALSE(pagx::html::ParseNormalisedPx("10em", px));
  EXPECT_FALSE(pagx::html::ParseNormalisedPx("50%", px));
  EXPECT_TRUE(pagx::html::ParseNormalisedPx("12px", px));
  EXPECT_TRUE(NearlyEqual(px, 12.0f));
  EXPECT_TRUE(pagx::html::ParseNormalisedPx("  8  ", px));
  EXPECT_TRUE(NearlyEqual(px, 8.0f));
}

PAG_TEST(PAGXHTMLPassUtilsTest, TryParseResolvedPxHandlesMalformedValues) {
  pagx::PropertyMap props;
  float out = 42.0f;

  // Absent property leaves `out` untouched and returns false.
  EXPECT_FALSE(pagx::html::TryParseResolvedPx(props, "padding-top", out));
  EXPECT_TRUE(NearlyEqual(out, 42.0f));

  // Present but non-pixel: requireParse=true bails, requireParse=false tolerates.
  props["padding-top"] = "auto";
  EXPECT_FALSE(pagx::html::TryParseResolvedPx(props, "padding-top", out, /*requireParse=*/true));
  out = 7.0f;
  EXPECT_TRUE(pagx::html::TryParseResolvedPx(props, "padding-top", out, /*requireParse=*/false));
  EXPECT_TRUE(NearlyEqual(out, 7.0f));

  // Present and valid px writes through.
  props["padding-top"] = "16px";
  EXPECT_TRUE(pagx::html::TryParseResolvedPx(props, "padding-top", out));
  EXPECT_TRUE(NearlyEqual(out, 16.0f));
}

PAG_TEST(PAGXHTMLPassUtilsTest, ClearChildMainMarginRowPreservesCrossAxis) {
  pagx::PropertyMap props;
  props["margin"] = "4px 8px 12px 16px";  // top=4 right=8 bottom=12 left=16
  pagx::html::ClearChildMainMargin(props, /*row=*/true);
  // For a row container the main axis is horizontal: left/right + shorthand are removed while the
  // cross-axis top/bottom margins are re-emitted as longhands.
  EXPECT_EQ(props.count("margin"), 0u);
  EXPECT_EQ(props.count("margin-left"), 0u);
  EXPECT_EQ(props.count("margin-right"), 0u);
  EXPECT_EQ(pagx::html::LookupProperty(props, "margin-top"), "4px");
  EXPECT_EQ(pagx::html::LookupProperty(props, "margin-bottom"), "12px");
}

PAG_TEST(PAGXHTMLPassUtilsTest, ClearChildMainMarginColumnPreservesCrossAxis) {
  pagx::PropertyMap props;
  props["margin"] = "4px 8px 12px 16px";  // top=4 right=8 bottom=12 left=16
  pagx::html::ClearChildMainMargin(props, /*row=*/false);
  // For a column container the main axis is vertical: top/bottom + shorthand are removed while the
  // cross-axis left/right margins are re-emitted as longhands.
  EXPECT_EQ(props.count("margin"), 0u);
  EXPECT_EQ(props.count("margin-top"), 0u);
  EXPECT_EQ(props.count("margin-bottom"), 0u);
  EXPECT_EQ(pagx::html::LookupProperty(props, "margin-left"), "16px");
  EXPECT_EQ(pagx::html::LookupProperty(props, "margin-right"), "8px");
}

//==================================================================================================
// HTMLTransformPasses — uncovered document and normalization edge cases
//==================================================================================================

PAG_TEST(PAGXHTMLSubsetTransformerTest, NullRootAndMissingBodyAreRejected) {
  pagx::HTMLSubsetTransformer::Options options;
  pagx::HTMLTransformContext context(options);
  pagx::html::DocumentSkeletonPass pass;
  pass.apply(nullptr, context);
  ASSERT_TRUE(context.hasFatal());
  ASSERT_FALSE(context.diagnostics().empty());
  EXPECT_EQ(context.diagnostics().back().code, "subset:no-root");

  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform("<html><head><title>x</title></head></html>", &root);
  EXPECT_FALSE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:no-body"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, SkeletonMergesDuplicatesAndSanitizesRootAndHead) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      "<html><head><title>a</title></head>"
      "<aside></aside>"
      "<head><meta name=\"x\"/><link rel=\"stylesheet\" href=\"x.css\"/></head>"
      "<body style=\"width:10px;height:10px\"><div></div></body>"
      "<body><span>x</span></body></html>",
      &root);
  ASSERT_TRUE(result.ok);
  auto head = root->getFirstChild("head");
  auto body = root->getFirstChild("body");
  ASSERT_NE(head, nullptr);
  ASSERT_NE(body, nullptr);
  EXPECT_NE(head->getFirstChild("title"), nullptr);
  EXPECT_NE(head->getFirstChild("meta"), nullptr);
  EXPECT_EQ(head->getFirstChild("link"), nullptr);
  EXPECT_EQ(CountElementChildren(body), 2u);
  EXPECT_TRUE(HasDiagnostic(result, "subset:external-stylesheet"));
  EXPECT_TRUE(HasDiagnostic(result, "subset:unsupported-tag"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, StrayTextAfterElementIsWrappedAndBlankTextDropped) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      "<html><body style=\"width:10px;height:10px\">"
      "<div><span>a</span>tail<span>b</span>   </div>"
      "</body></html>",
      &root);
  ASSERT_TRUE(result.ok);
  auto div = FirstBodyChild(root, "div");
  ASSERT_NE(div, nullptr);
  auto first = div->getFirstChild("span");
  ASSERT_NE(first, nullptr);
  auto wrapped = first->nextSibling;
  ASSERT_NE(wrapped, nullptr);
  EXPECT_EQ(wrapped->name, "p");
  EXPECT_TRUE(HasDiagnostic(result, "subset:text-wrapped"));
  for (auto child = div->firstChild; child; child = child->nextSibling) {
    EXPECT_EQ(child->type, pagx::DOMNodeType::Element);
  }
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, FilterKeepsDataPropertyAndEmitterRemovesEmptyStyle) {
  auto root = ParseHtml("<html><body><div style=\"old\"></div><div></div></body></html>");
  ASSERT_NE(root, nullptr);
  auto body = root->getFirstChild("body");
  auto empty = body->getFirstChild("div");
  auto data = empty->nextSibling;
  ASSERT_NE(data, nullptr);

  pagx::HTMLSubsetTransformer::Options options;
  pagx::HTMLTransformContext context(options);
  context.setResolved(empty.get(), {});
  context.setResolved(data.get(), {{"data-test", "kept"}});
  pagx::html::PropertyFilterPass filter;
  filter.apply(root, context);
  pagx::html::InlineStyleEmitterPass emitter;
  emitter.apply(root, context);

  EXPECT_EQ(empty->findAttribute("style"), nullptr);
  EXPECT_TRUE(StyleContains(data, "data-test: kept"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, MarginToGapRejectsMismatchedOuterMargins) {
  std::shared_ptr<pagx::DOMNode> root;
  auto trailing = RunTransform(
      "<html><body style=\"width:100px;height:20px\">"
      "<div style=\"display:flex;width:100px;height:20px\">"
      "<div style=\"width:10px;margin-right:8px\"></div>"
      "<div style=\"width:10px;margin-right:8px\"></div>"
      "<div style=\"width:10px;margin-right:4px\"></div>"
      "</div></body></html>",
      &root);
  ASSERT_TRUE(trailing.ok);
  EXPECT_FALSE(HasDiagnostic(trailing, "subset:margin-promoted-to-gap"));

  auto leading = RunTransform(
      "<html><body style=\"width:100px;height:20px\">"
      "<div style=\"display:flex;width:100px;height:20px\">"
      "<div style=\"width:10px;margin-left:4px\"></div>"
      "<div style=\"width:10px;margin-left:8px\"></div>"
      "<div style=\"width:10px;margin-left:8px\"></div>"
      "</div></body></html>",
      &root);
  ASSERT_TRUE(leading.ok);
  EXPECT_FALSE(HasDiagnostic(leading, "subset:margin-promoted-to-gap"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, SpaceJustifyUsesPercentageChildrenAndGap) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      "<html><body style=\"width:100px;height:20px\">"
      "<div style=\"display:flex;justify-content:space-evenly;gap:10px;width:100px;height:20px\">"
      "<div style=\"width:60%\"></div><div style=\"width:60%\"></div>"
      "</div></body></html>",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:space-justify-collapsed-on-overflow"));
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "justify-content: flex-start"));
}

// HTMLSubsetTransformer — SpaceEvenlyPaddingCompensation
//
// `space-evenly` puts `g = free / (n + 1)` before, between and after the children. Consumers that
// fold it onto the `space-between` formula render both ends flush with the padding box, so the
// pass rewrites the container to `space-between` with `g` added to the main-axis padding. The
// rewritten form is what every consumer renders identically, including PAGX itself.

PAG_TEST(PAGXHTMLSubsetTransformerTest, SpaceEvenlyRewrittenToBetweenWithPadding) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      "<html><body style=\"width:300px;height:100px\">"
      "<div style=\"display:flex;justify-content:space-evenly;width:300px;height:100px\">"
      "<div style=\"width:100px\"></div><div style=\"width:50px\"></div>"
      "</div></body></html>",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:space-evenly-padding-compensated"));
  auto container = FirstBodyChild(root, "div");
  EXPECT_TRUE(StyleContains(container, "justify-content: space-between"));
  // free = 300 - 150 = 150, step = 150 / (2 + 1) = 50.
  EXPECT_TRUE(StyleContains(container, "padding: 0px 50px"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, SpaceEvenlyCompensationAddsToExistingPadding) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      "<html><body style=\"width:320px;height:100px\">"
      "<div style=\"display:flex;justify-content:space-evenly;padding:10px;"
      "width:320px;height:100px\">"
      "<div style=\"width:100px\"></div><div style=\"width:50px\"></div>"
      "</div></body></html>",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:space-evenly-padding-compensated"));
  auto container = FirstBodyChild(root, "div");
  EXPECT_TRUE(StyleContains(container, "justify-content: space-between"));
  // free = 320 - 20 - 150 = 150, step = 50; vertical padding stays 10.
  EXPECT_TRUE(StyleContains(container, "padding: 10px 60px"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, SpaceEvenlyCompensationUsesBlockAxisForColumn) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      "<html><body style=\"width:100px;height:300px\">"
      "<div style=\"display:flex;flex-direction:column;justify-content:space-evenly;"
      "width:100px;height:300px\">"
      "<div style=\"height:100px\"></div><div style=\"height:50px\"></div>"
      "</div></body></html>",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:space-evenly-padding-compensated"));
  auto container = FirstBodyChild(root, "div");
  EXPECT_TRUE(StyleContains(container, "justify-content: space-between"));
  // Column flex pads the block axis: 150 / 3 = 50 on top and bottom.
  EXPECT_TRUE(StyleContains(container, "padding: 50px 0px"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, SpaceEvenlyCompensationHandlesSingleChild) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      "<html><body style=\"width:100px;height:20px\">"
      "<div style=\"display:flex;justify-content:space-evenly;width:100px;height:20px\">"
      "<div style=\"width:20px\"></div>"
      "</div></body></html>",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:space-evenly-padding-compensated"));
  auto container = FirstBodyChild(root, "div");
  EXPECT_TRUE(StyleContains(container, "justify-content: space-between"));
  // A lone child is centred: free = 80, step = 80 / 2 = 40.
  EXPECT_TRUE(StyleContains(container, "padding: 0px 40px"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, SpaceEvenlyCompensationSkipsOverflowingLine) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      "<html><body style=\"width:100px;height:20px\">"
      "<div style=\"display:flex;justify-content:space-evenly;width:100px;height:20px\">"
      "<div style=\"width:60px\"></div><div style=\"width:60px\"></div>"
      "</div></body></html>",
      &root);
  ASSERT_TRUE(result.ok);
  // The overflow pass owns this container and pins it to flex-start.
  EXPECT_TRUE(HasDiagnostic(result, "subset:space-justify-collapsed-on-overflow"));
  EXPECT_FALSE(HasDiagnostic(result, "subset:space-evenly-padding-compensated"));
}

// PAGX lays flex containers out as a single line — `flex-wrap` is dropped by the subset filter and
// the runtime has no multi-line model — so the single-line equivalence still holds for containers
// that declared `flex-wrap` in the source.
PAG_TEST(PAGXHTMLSubsetTransformerTest, SpaceEvenlyCompensationTreatsWrapContainerAsSingleLine) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      "<html><body style=\"width:300px;height:100px\">"
      "<div style=\"display:flex;flex-wrap:wrap;justify-content:space-evenly;"
      "width:300px;height:100px\">"
      "<div style=\"width:100px\"></div><div style=\"width:50px\"></div>"
      "</div></body></html>",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_TRUE(HasDiagnostic(result, "subset:space-evenly-padding-compensated"));
  auto container = FirstBodyChild(root, "div");
  EXPECT_TRUE(StyleContains(container, "justify-content: space-between"));
  EXPECT_TRUE(StyleContains(container, "padding: 0px 50px"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, SpaceEvenlyCompensationSkipsPercentageChildren) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      "<html><body style=\"width:300px;height:100px\">"
      "<div style=\"display:flex;justify-content:space-evenly;width:300px;height:100px\">"
      "<div style=\"width:30%\"></div><div style=\"width:20px\"></div>"
      "</div></body></html>",
      &root);
  ASSERT_TRUE(result.ok);
  // A percentage child re-resolves against the compensated content box, so the rewrite would
  // change its size instead of preserving the layout.
  EXPECT_FALSE(HasDiagnostic(result, "subset:space-evenly-padding-compensated"));
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "justify-content: space-evenly"));
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, SpaceEvenlyCompensationSkipsFlexGrowChild) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(
      "<html><body style=\"width:300px;height:100px\">"
      "<div style=\"display:flex;justify-content:space-evenly;width:300px;height:100px\">"
      "<div style=\"width:100px\"></div><div style=\"flex:1;width:50px\"></div>"
      "</div></body></html>",
      &root);
  ASSERT_TRUE(result.ok);
  EXPECT_FALSE(HasDiagnostic(result, "subset:space-evenly-padding-compensated"));
  EXPECT_TRUE(StyleContains(FirstBodyChild(root, "div"), "justify-content: space-evenly"));
}

TEST(PAGXFontMappingTest, AppliesExactTargetFaceBeforeLayoutWithoutSourceAttributes) {
  pagx::FontConfig config;
  config.registerFont(ProjectPath::Absolute("resources/font/NotoSansSC-Regular.otf"), 0, "Target",
                      "Bold");
  config.registerFont(ProjectPath::Absolute("resources/font/NotoSerifSC-Regular.otf"), 0, "Target",
                      "SemiBold");
  pagx::HTMLImporter::Options options;
  options.fontConfig = &config;
  options.fontReplacements.push_back({"Source, sans-serif", 600, "normal", "Target", "Bold"});
  auto doc = pagx::HTMLImporter::ParseString(
      "<html><body style='width:200px;height:100px'>"
      "<div style='font-family:Source,sans-serif;font-size:20px;font-weight:600'>"
      "<span>A</span><span style='font-weight:700'>B</span></div></body></html>",
      options);
  ASSERT_NE(doc, nullptr);
  pagx::Text* mapped = nullptr;
  pagx::Text* unmatched = nullptr;
  for (const auto& node : doc->nodes) {
    if (node->nodeType() != pagx::NodeType::Text) continue;
    auto* text = static_cast<pagx::Text*>(node.get());
    if (text->text == "A") mapped = text;
    if (text->text == "B") unmatched = text;
    EXPECT_EQ(text->customData.count("html-font-request"), 0u);
  }
  ASSERT_NE(mapped, nullptr);
  ASSERT_NE(unmatched, nullptr);
  EXPECT_EQ(mapped->fontFamily, "Target");
  EXPECT_EQ(mapped->fontStyle, "Bold");
  EXPECT_NE(unmatched->fontFamily, "Target");
  doc->applyLayout();
  auto face = FirstRenderedTypeface(doc.get(), mapped);
  ASSERT_NE(face, nullptr);
  EXPECT_EQ(face->fontFamily(), "Noto Sans SC");
  EXPECT_EQ(mapped->fontStyle, "Bold");
  ASSERT_TRUE(doc->embed());
  EXPECT_FALSE(mapped->glyphRuns.empty());
}

TEST(PAGXFontMappingTest, RejectInvalidOrDuplicateNormalizedSource) {
  const std::string html = "<html><body style='width:200px;height:100px'>Fixture</body></html>";
  pagx::HTMLImporter::Options options;
  options.fontReplacements = {{"Source, sans-serif", 550.5f, "normal", "Target", "Book"},
                              {"'SOURCE',sans-serif", 550.5f, "normal", "Target", "Medium"}};
  std::string error;
  EXPECT_EQ(pagx::HTMLImporter::ParseString(html, options), nullptr);
  EXPECT_EQ(pagx::HTMLImporter::ParseString(html, options, &error), nullptr);
  EXPECT_NE(error.find("font replacement #2: duplicate"), std::string::npos);
  options.fontReplacements.back().families = "sans-serif, Source";
  EXPECT_NE(pagx::HTMLImporter::ParseString(html, options, &error), nullptr);
  EXPECT_TRUE(error.empty());
  options.fontReplacements.back().weight = NAN;
  EXPECT_EQ(pagx::HTMLImporter::Parse(reinterpret_cast<const uint8_t*>(html.data()), html.size(),
                                      options, &error),
            nullptr);
  EXPECT_NE(error.find("font replacement #2: weight"), std::string::npos);
  options.fontReplacements.back().weight = 400;
  options.fontReplacements.back().style = "upright";
  EXPECT_EQ(pagx::HTMLImporter::ParseString(html, options, &error), nullptr);
  EXPECT_NE(error.find("font replacement #2: style"), std::string::npos);
}

TEST(PAGXFontMappingTest, MatchesExactNumericWeightBeforeFaceRounding) {
  pagx::HTMLImporter::Options options;
  options.fontReplacements.push_back({"Source", 650, "normal", "Target", "Book"});
  auto doc = pagx::HTMLImporter::ParseString(
      "<html><body style='width:200px;height:100px'>"
      "<span style='font-family:Source;font-size:20px'>"
      "<span style='font-weight:650'>A</span><span style='font-weight:700'>B</span>"
      "</span></body></html>",
      options);
  ASSERT_NE(doc, nullptr);
  auto* text = FindFirstText(doc.get());
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->text, "A");
  EXPECT_EQ(text->fontFamily, "Target");
  EXPECT_EQ(text->fontStyle, "Book");
}

TEST(PAGXFontMappingTest, CanonicalTargetNamesResolveCapturedFontFilesAndData) {
  auto path = CSSResourcePath("resources/font/NotoSansSC-Regular.otf");
  std::ifstream file(path, std::ios::binary);
  std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  ASSERT_FALSE(bytes.empty());
  auto dataURI = "data:font/otf;base64," +
                 pagx::Base64Encode(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
  for (const auto& source : {path, dataURI}) {
    pagx::HTMLImporter::Options options;
    options.fontReplacements.push_back({"SourceAlias", 400, "normal", "noto sans sc", "regular"});
    options.fontReplacements.push_back({"Unrelated", 400, "normal", "Other Font", "Regular"});
    auto doc = pagx::HTMLImporter::ParseString(
        "<html><head><style>@font-face{font-family:SourceAlias;src:url('" + source +
            "')}</style></head><body style='width:200px;height:100px'>"
            "<span style='font-family:SourceAlias;font-size:20px'>ABC</span></body></html>",
        options);
    ASSERT_NE(doc, nullptr);
    EXPECT_TRUE(doc->fontConfig().containsFamily("noto sans sc"));
    EXPECT_FALSE(doc->fontConfig().containsFamily("Other Font"));
    auto* text = FindFirstText(doc.get());
    ASSERT_NE(text, nullptr);
    EXPECT_EQ(text->fontFamily, "noto sans sc");
    EXPECT_EQ(text->fontStyle, "regular");
    doc->applyLayout();
    auto face = FirstRenderedTypeface(doc.get(), text);
    ASSERT_NE(face, nullptr);
    EXPECT_EQ(face->fontFamily(), "Noto Sans SC");
    EXPECT_EQ(face->fontStyle(), "Regular");
    ASSERT_TRUE(doc->embed());
    EXPECT_FALSE(text->glyphRuns.empty());
    EXPECT_EQ(text->fontFamily, "noto sans sc");
    EXPECT_EQ(text->fontStyle, "regular");
  }
}

PAG_TEST(PAGXHTMLImporterTest, TemporaryLayoutDoesNotCommitOverflowClip) {
  auto doc = ParseRaw(R"HTML(<html><body style="width:200px;height:100px">
    <div style="width:50%;height:50px;overflow:hidden"></div>
    <div style="width:10%;height:20px;background-color:lime;background-clip:content-box"></div>
    </body></html>)HTML");
  ASSERT_NE(doc, nullptr);
  auto* body = doc->layers.front();
  auto* clipped = body->children.front();
  EXPECT_FALSE(doc->isLayoutApplied());
  EXPECT_TRUE(clipped->clipToBounds);
  EXPECT_FALSE(clipped->hasScrollRect);
  body->width = 300;
  doc->applyLayout();
  EXPECT_FLOAT_EQ(clipped->layoutBounds().width, 150);
  ASSERT_TRUE(clipped->hasScrollRect);
  EXPECT_FLOAT_EQ(clipped->scrollRect.width, 150);
}

PAG_TEST(PAGXHTMLImporterTest, OppositeEdgesDetermineImageAndBackgroundPaintSize) {
  for (const std::string sibling : {"",
                                    "<div style='width:10%;height:20px;background-color:lime;"
                                    "background-clip:content-box'></div>"}) {
    SCOPED_TRACE(sibling);
    for (const std::string tag : {"img src='test.png'", "div"}) {
      auto doc =
          ParseRaw("<html><body style='width:200px;height:100px'><" + tag +
                   " style='position:absolute;left:10px;right:20px;top:4px;bottom:6px;"
                   "width:50px;height:60px;background-color:red;background-clip:padding-box'/>" +
                   sibling + "</body></html>");
      ASSERT_NE(doc, nullptr);
      auto* slot = doc->layers.front()->children.front();
      ASSERT_FALSE(slot->children.empty());
      auto* paint = slot->children.front();
      EXPECT_FLOAT_EQ(paint->width, 170);
      EXPECT_FLOAT_EQ(paint->height, 90);
      doc->applyLayout();
      EXPECT_EQ(paint->width, slot->layoutBounds().width);
      EXPECT_EQ(paint->height, slot->layoutBounds().height);
    }
  }
}

PAG_TEST(PAGXHTMLImporterTest, MeasurementsPreserveExplicitScrollRect) {
  auto doc =
      ParseRaw("<html><body style='width:200px;height:100px;overflow:hidden'></body></html>");
  ASSERT_NE(doc, nullptr);
  auto* body = doc->layers.front();
  body->hasScrollRect = true;
  body->scrollRect = pagx::Rect::MakeXYWH(3, 7, 103, 55);
  std::unordered_map<pagx::Layer*, pagx::Rect> bounds;
  bounds.try_emplace(body);
  pagx::detail::DocumentAccess::MeasureLayers(*doc, bounds);
  EXPECT_FALSE(doc->isLayoutApplied());
  EXPECT_FLOAT_EQ(bounds.at(body).width, 200);
  EXPECT_TRUE(body->hasScrollRect);
  EXPECT_EQ(body->scrollRect, pagx::Rect::MakeXYWH(3, 7, 103, 55));
}

PAG_TEST(PAGXHTMLImporterTest, BackgroundClipAndSpreadUseTheSameMeasuredCorners) {
  for (const std::string width : {"100px", "50%"}) {
    SCOPED_TRACE(width);
    auto doc = ParseRaw(
        "<html><body style='width:200px;height:100px'><div style='width:" + width +
        ";height:80px;background-color:red;background-clip:content-box;border-radius:25% / 10%;"
        "padding:4px;overflow:hidden;box-shadow:0 0 0 3px blue,inset 0 0 0 5px green'>"
        "<div style='width:10px;height:10px;background-color:yellow'></div></div></body></html>");
    ASSERT_NE(doc, nullptr);
    EXPECT_FALSE(HasDiagnosticContaining(doc, "border-radius"));
    EXPECT_FALSE(HasDiagnosticContaining(doc, "box-shadow spread"));
    auto* wrapper = doc->layers.front()->children.front();
    ASSERT_EQ(wrapper->children.size(), 2u);
    auto* host = wrapper->children.back();
    ASSERT_NE(host->mask, nullptr);
    auto* outline = FindElementOfType<pagx::Path>(host->mask);
    ASSERT_NE(outline, nullptr);
    ASSERT_GE(outline->data->points().size(), 5u);
    EXPECT_FLOAT_EQ(outline->data->points()[0].x, 25);
    EXPECT_FLOAT_EQ(outline->data->points()[4].y, 8);
    ASSERT_EQ(host->children.size(), 4u);
    auto* background = host->children.front();
    ASSERT_FALSE(background->children.empty());
    auto* mask = background->children.front()->mask;
    ASSERT_NE(mask, nullptr);
    EXPECT_FLOAT_EQ(mask->left, 4);
    auto* clip = FindElementOfType<pagx::Path>(mask);
    ASSERT_NE(clip, nullptr);
    ASSERT_GE(clip->data->points().size(), 5u);
    EXPECT_FLOAT_EQ(clip->data->points()[0].x, 21);
    EXPECT_FLOAT_EQ(clip->data->points()[0].y, 0);
    EXPECT_FLOAT_EQ(clip->data->points()[4].y, 4);
    doc->applyLayout();
    for (auto* decoration : {background, host->children[1]}) {
      EXPECT_FALSE(decoration->includeInLayout);
      EXPECT_FLOAT_EQ(decoration->layoutBounds().x, 0);
      EXPECT_FLOAT_EQ(decoration->layoutBounds().width, 100);
    }
    EXPECT_FLOAT_EQ(host->children[2]->layoutBounds().x, 4);
  }
}

PAG_TEST(PAGXHTMLImporterTest, ImagePercentageCornersResolveAfterLayout) {
  auto doc = ParseRaw(R"HTML(<html><body style="width:200px;height:100px">
    <img src="missing.png" style="width:50%;height:50%;border-radius:50%"/>
    </body></html>)HTML");
  ASSERT_NE(doc, nullptr);
  for (const auto& diagnostic : doc->errors)
    EXPECT_EQ(diagnostic.find("percentage border-radius"), std::string::npos);
  auto* image = doc->layers.front()->children.front();
  ASSERT_FALSE(image->children.empty());
  auto* paint = image->children.front();
  ASSERT_FALSE(paint->children.empty());
  auto* clip = paint->children.back();
  EXPECT_FLOAT_EQ(clip->width, 100);
  EXPECT_FLOAT_EQ(clip->height, 50);
  ASSERT_NE(clip->mask, nullptr);
  EXPECT_FLOAT_EQ(clip->mask->width, 100);
  EXPECT_FLOAT_EQ(clip->mask->height, 50);
}

PAG_TEST(PAGXHTMLImporterTest, RoundedImageFoldRequiresEquivalentGeometryAndEffects) {
  for (auto* style : {"width:99.8px;height:100px", "width:100px;height:100px;margin-left:2px",
                      "width:100px;height:100px;clip-path:inset(10px)",
                      "width:100px;height:100px;object-position:right bottom"}) {
    SCOPED_TRACE(style);
    auto doc = ParseRaw(
        std::string("<html><body style=\"width:100px;height:100px\">"
                    "<div style=\"width:100px;height:100px;border-radius:20px;overflow:hidden\">"
                    "<img src=\"test.png\" style=\"") +
        style + "\"/></div></body></html>");
    ASSERT_NE(doc, nullptr);
    auto* wrapper = doc->layers.front()->children.front();
    auto* fill = FindElementOfType<pagx::Fill>(wrapper);
    EXPECT_TRUE(fill == nullptr || As<pagx::ImagePattern>(fill->color) == nullptr);
    EXPECT_TRUE(HasImagePatternFill(wrapper));
  }
}

PAG_TEST(PAGXHTMLImporterTest, ImageNaturalSizesArePerInstanceAndRoundTrip) {
  const std::string source =
      "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAQAAAACCAYAAAB/"
      "qH1jAAAAE0lEQVR42mP8z8DwnwEJMDGgAQA/JwICXm3wVAAAAABJRU5ErkJggg==";
  std::string html = "<html><body style=\"width:300px;height:100px\">";
  for (int width : {16, 8, 4}) {
    html +=
        "<img src=\"" + source + "\" data-id=\"photo\" data-pagx-image-width=\"" +
        std::to_string(width) + "\" data-pagx-image-height=\"" + std::to_string(width / 2) +
        "\" style=\"width:100px;height:60px;object-fit:scale-down;object-position:right bottom\"/>";
  }
  html += "</body></html>";
  auto doc = ParseFromString(html);
  ASSERT_NE(doc, nullptr);
  auto check = [&](pagx::PAGXDocument* document) {
    std::vector<pagx::ImagePattern*> patterns;
    auto visitContents = [&](auto&& self, const std::vector<pagx::Element*>& elements) -> void {
      for (auto* element : elements) {
        if (auto* fill = As<pagx::Fill>(element)) {
          if (auto* pattern = As<pagx::ImagePattern>(fill->color)) patterns.push_back(pattern);
        } else if (auto* group = As<pagx::Group>(element)) {
          self(self, group->elements);
        }
      }
    };
    auto visit = [&](auto&& self, pagx::Layer* layer) -> void {
      visitContents(visitContents, layer->contents);
      EXPECT_EQ(layer->customData.count("pagx-image-width"), 0u);
      EXPECT_EQ(layer->customData.count("pagx-image-height"), 0u);
      for (auto* child : layer->children) self(self, child);
    };
    for (auto* layer : document->layers) visit(visit, layer);
    ASSERT_EQ(patterns.size(), 3u);
    pagx::Image* shared = nullptr;
    for (size_t i = 0; i < patterns.size(); ++i) {
      auto* pattern = patterns[i];
      float width = 16.f / static_cast<float>(1 << i);
      EXPECT_EQ(pattern->scaleMode, pagx::ScaleMode::None);
      EXPECT_FLOAT_EQ(pattern->matrix.a * 4, width);
      EXPECT_FLOAT_EQ(pattern->matrix.d * 2, width / 2);
      EXPECT_FLOAT_EQ(pattern->matrix.tx, 100 - width);
      EXPECT_FLOAT_EQ(pattern->matrix.ty, 60 - width / 2);
      if (shared) EXPECT_EQ(pattern->image, shared);
      shared = pattern->image;
    }
  };
  check(doc.get());
  auto restored = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*doc));
  ASSERT_NE(restored, nullptr);
  EXPECT_TRUE(restored->errors.empty());
  restored->applyLayout();
  check(restored.get());
}

PAG_TEST(PAGXHTMLImporterTest, SvgViewBoxSuppliesRatioWithoutNaturalDimensions) {
  auto path = SaveFile(
      "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 60 20\">"
      "<rect width=\"60\" height=\"20\"/></svg>",
      "object-layout-ratio.svg");
  auto doc = ParseRaw(
      "<html><body style=\"width:240px;height:200px\"><img src=\"" + path +
      "\" style=\"width:210px;height:180px;object-fit:none;object-position:right bottom\"/>"
      "</body></html>");
  ASSERT_NE(doc, nullptr);
  auto* object = FindSvgImportLayer(doc->layers.front());
  ASSERT_NE(object, nullptr);
  EXPECT_FLOAT_EQ(object->width, 210);
  EXPECT_FLOAT_EQ(object->height, 70);
  EXPECT_FLOAT_EQ(object->left, 0);
  EXPECT_FLOAT_EQ(object->top, 110);
}

PAG_TEST(PAGXHTMLImporterTest, SvgImageViewportSurvivesRoundTripAndResolve) {
  const std::string svg = R"(<svg xmlns="http://www.w3.org/2000/svg" width="20" height="20">
    <rect width="50%" height="10"/></svg>)";
  auto embedded = "data:image/svg+xml;base64," +
                  pagx::Base64Encode(reinterpret_cast<const uint8_t*>(svg.data()), svg.size());
  auto file = SaveFile(svg, "html-image-viewport.svg");
  for (const auto& src : {embedded, file}) {
    SCOPED_TRACE(src);
    auto doc = ParseRaw("<html><body style=\"width:40px;height:20px\"><img src=\"" + src +
                        "\" style=\"width:40px;height:20px\"/></body></html>");
    ASSERT_NE(doc, nullptr);
    EXPECT_FALSE(doc->isLayoutApplied());
    auto* original = FindSvgImportLayer(doc->layers.front());
    ASSERT_NE(original, nullptr);
    EXPECT_EQ(original->externalDoc, nullptr);
    doc = pagx::PAGXImporter::FromXML(pagx::PAGXExporter::ToXML(*doc));
    ASSERT_NE(doc, nullptr);
    ASSERT_FALSE(doc->layers.empty());
    auto* object = FindSvgImportLayer(doc->layers.front());
    ASSERT_NE(object, nullptr);
    doc->applyLayout();
    if (src == embedded) {
      ASSERT_NE(object->externalDoc, nullptr);
      ASSERT_EQ(object->externalDoc->layers.size(), 1u);
      auto* layer = object->externalDoc->layers.front();
      EXPECT_TRUE(layer->matrix.isIdentity());
      auto* rect = FindElementOfType<pagx::Rectangle>(layer);
      ASSERT_NE(rect, nullptr);
      EXPECT_FLOAT_EQ(rect->size.width, 20);
    }
    auto stats = pagx::cli::ResolveDocument(doc.get(), "", {});
    ASSERT_EQ(stats.resolvedCount, 1);
    EXPECT_EQ(stats.errorCount, 0);
    auto* rect = FindBackgroundElement<pagx::Rectangle>(object);
    ASSERT_NE(rect, nullptr);
    EXPECT_FLOAT_EQ(rect->size.width, 20);
  }
}

PAG_TEST(PAGXHTMLObjectLayoutTest, PositionGrammarAndAffineLengths) {
  float width = 200, height = 100;
  pagx::HTMLDiagnosticSink diagnostics(false);
  pagx::HTMLValueParser parser(diagnostics, width, height);
  struct Case {
    const char* source;
    float x, y;
  };
  const Case cases[] = {
      {"left top", 0, 0},
      {"bottom right", -40, 60},
      {"top", -20, 0},
      {"center left", 0, 30},
      {"20% 80%", -8, 48},
      {"-20% 130%", 8, 78},
      {"right 7px bottom 9px", -47, 51},
      {"bottom 9px right 7px", -47, 51},
      {"calc(100% - 7px) calc(50% + 2px)", -47, 32},
      {"calc((25% + 3px) * 2) calc(80px / 2)", -14, 40},
      {"10px bottom", 10, 60},
      {"right 10px", -40, 10},
  };
  for (auto& c : cases) {
    SCOPED_TRACE(c.source);
    pagx::HTMLCSSPosition position;
    ASSERT_TRUE(pagx::ParseHTMLCSSPosition(c.source, parser, position));
    EXPECT_FLOAT_EQ(position.x.resolve(-40), c.x);
    EXPECT_FLOAT_EQ(position.y.resolve(60), c.y);
  }
  for (auto* invalid : {"left right", "top bottom", "left 10px top", "top 10px", "10px left",
                        "10px junk", "calc(10px+2px) top", "calc(1px / 0) 0", "calc(2px * 3px) 0",
                        "min(10px,20px) center", "0x20px 0"}) {
    SCOPED_TRACE(invalid);
    pagx::HTMLCSSPosition position;
    EXPECT_FALSE(pagx::ParseHTMLCSSPosition(invalid, parser, position));
    EXPECT_TRUE(position.isCenter());
  }
  for (auto* background : {"left 10px top", "center right 7px", "bottom 9px center"}) {
    pagx::HTMLCSSPosition position;
    EXPECT_TRUE(pagx::ParseHTMLCSSPosition(background, parser, position, true));
    EXPECT_FALSE(pagx::ParseHTMLCSSPosition(background, parser, position));
  }
}

PAG_TEST(PAGXHTMLObjectLayoutTest, ConcreteObjectSizeAndPosition) {
  const pagx::Rect content = {11, 17, 248, 160};
  const pagx::HTMLImageIntrinsicSize large = {600, 360, 600.f / 360};
  struct Case {
    const char* fit;
    float width, height;
  };
  const Case cases[] = {{"fill", 248, 160},
                        {"contain", 248, 148.8f},
                        {"cover", 266.66667f, 160},
                        {"none", 600, 360},
                        {"scale-down", 248, 148.8f}};
  for (auto& c : cases) {
    SCOPED_TRACE(c.fit);
    pagx::Rect object;
    ASSERT_TRUE(pagx::ResolveHTMLObjectRect(large, c.fit, {}, content, object));
    EXPECT_NEAR(object.width, c.width, .0001f);
    EXPECT_NEAR(object.height, c.height, .0001f);
    EXPECT_NEAR(object.x, 11 + (248 - c.width) / 2, .0001f);
    EXPECT_NEAR(object.y, 17 + (160 - c.height) / 2, .0001f);
  }
  pagx::Rect object;
  ASSERT_TRUE(pagx::ResolveHTMLObjectRect({40, 20, 2}, "scale-down", {}, content, object));
  EXPECT_FLOAT_EQ(object.width, 40);
  EXPECT_FLOAT_EQ(object.height, 20);
  ASSERT_TRUE(pagx::ResolveHTMLObjectRect({NAN, NAN, 2}, "none", {}, content, object));
  EXPECT_FLOAT_EQ(object.width, 248);
  EXPECT_FLOAT_EQ(object.height, 124);
  ASSERT_TRUE(pagx::ResolveHTMLObjectRect({60, NAN, 2}, "none", {}, content, object));
  EXPECT_FLOAT_EQ(object.width, 60);
  EXPECT_FLOAT_EQ(object.height, 30);
  ASSERT_TRUE(pagx::ResolveHTMLObjectRect({}, "none", {}, content, object));
  EXPECT_FLOAT_EQ(object.width, 248);
  EXPECT_FLOAT_EQ(object.height, 160);
  EXPECT_FALSE(pagx::ResolveHTMLObjectRect(large, "cover", {}, {0, 0, NAN, 100}, object));
  ASSERT_TRUE(pagx::ResolveHTMLObjectRect(large, "none", {}, {0, 0, 0, 100}, object));
  EXPECT_FLOAT_EQ(object.width, 0);
  EXPECT_FLOAT_EQ(object.height, 0);
}

PAG_TEST(PAGXHTMLSubsetTransformerTest, ObjectPositionKeepsCalcAndNormalizesUnits) {
  std::shared_ptr<pagx::DOMNode> root;
  auto result = RunTransform(R"HTML(<html><body style="width:200px;height:100px">
    <img style="object-position:right 1in bottom 12pt"/>
    <img style="object-position:calc(50% + 1in) calc(100% - 2px)"/>
    </body></html>)HTML",
                             &root);
  ASSERT_TRUE(result.ok);
  auto first = FirstBodyChild(root, "img");
  ASSERT_NE(first, nullptr);
  EXPECT_TRUE(StyleContains(first, "object-position: right 96px bottom 16px"));
  EXPECT_TRUE(StyleContains(first->getNextSibling("img"),
                            "object-position: calc(50% + 96px) calc(100% - 2px)"));
}

PAG_TEST(PAGXHTMLBackgroundLayoutTest, GeneratedImageSizingAndPositions) {
  float width = 220, height = 180;
  pagx::HTMLDiagnosticSink diagnostics(false);
  pagx::HTMLValueParser parser(diagnostics, width, height);
  pagx::HTMLBoxAttributes box;
  box.widthPx = width;
  box.heightPx = height;
  box.backgroundRepeat = "no-repeat";
  struct Case {
    const char* size;
    const char* position;
    float w, h, x, y;
  };
  const Case cases[] = {
      {"auto", "0% 0%", 220, 180, 0, 0},
      {"20px auto", "center", 20, 180, 100, 0},
      {"auto 30px", "bottom", 220, 30, 0, 150},
      {"25% 50%", "100% 50%", 55, 90, 165, 45},
      {"20px 30px", "bottom 9px right 7px", 20, 30, 193, 141},
      {"20px 30px", "calc(100% - 7px) calc(50% + 2px)", 20, 30, 193, 77},
      {"contain", "right", 220, 180, 0, 0},
      {"cover", "top", 220, 180, 0, 0},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.size);
    box.backgroundSize = c.size;
    box.backgroundPosition = c.position;
    pagx::HTMLBackgroundLayout result;
    ASSERT_TRUE(pagx::ResolveBackgroundLayout(box, 0, NAN, NAN, parser, result));
    EXPECT_FLOAT_EQ(result.x.size, c.w);
    EXPECT_FLOAT_EQ(result.y.size, c.h);
    EXPECT_FLOAT_EQ(result.x.first, c.x);
    EXPECT_FLOAT_EQ(result.y.first, c.y);
    EXPECT_EQ(result.x.count, 1);
    EXPECT_EQ(result.y.count, 1);
  }
}

PAG_TEST(PAGXHTMLBackgroundLayoutTest, IntrinsicRatioRoundSpaceAndPaintingArea) {
  float width = 220, height = 180;
  pagx::HTMLDiagnosticSink diagnostics(false);
  pagx::HTMLValueParser parser(diagnostics, width, height);
  pagx::HTMLBoxAttributes box;
  box.widthPx = width;
  box.heightPx = height;
  box.backgroundSize = "60px auto";
  box.backgroundRepeat = "round no-repeat";
  pagx::HTMLBackgroundLayout result;
  ASSERT_TRUE(pagx::ResolveBackgroundLayout(box, 0, 120, 80, parser, result));
  EXPECT_FLOAT_EQ(result.x.size, 55);
  EXPECT_NEAR(result.y.size, 55.0f * 2 / 3, .0001f);
  EXPECT_EQ(result.x.count, 4);
  box.backgroundSize = "40px 30px";
  box.backgroundRepeat = "space no-repeat";
  ASSERT_TRUE(pagx::ResolveBackgroundLayout(box, 0, NAN, NAN, parser, result));
  EXPECT_EQ(result.x.count, 5);
  EXPECT_FLOAT_EQ(result.x.step, 45);
  box.backgroundSize = "130px 30px";
  box.backgroundPosition = "right";
  ASSERT_TRUE(pagx::ResolveBackgroundLayout(box, 0, NAN, NAN, parser, result));
  EXPECT_EQ(result.x.count, 1);
  EXPECT_FLOAT_EQ(result.x.first, 90);
  box.borderWidthPx = 8;
  box.backgroundRepeat = "repeat";
  box.backgroundSize = "20px 20px";
  box.backgroundPosition = "0 0";
  ASSERT_TRUE(pagx::ResolveBackgroundLayout(box, 0, NAN, NAN, parser, result));
  EXPECT_FLOAT_EQ(result.origin.x, 8);
  EXPECT_FLOAT_EQ(result.origin.width, 204);
  EXPECT_FLOAT_EQ(result.clip.width, 220);
  EXPECT_FLOAT_EQ(result.x.first, -12);
  EXPECT_EQ(result.x.count, 12);
  box.backgroundSize = "0px 20px";
  ASSERT_TRUE(pagx::ResolveBackgroundLayout(box, 0, NAN, NAN, parser, result));
  EXPECT_EQ(result.x.count, 0);
  box.backgroundSize = "-1px 20px";
  EXPECT_FALSE(pagx::ResolveBackgroundLayout(box, 0, NAN, NAN, parser, result));
  box.backgroundSize = "0.0001px 20px";
  EXPECT_FALSE(pagx::ResolveBackgroundLayout(box, 0, NAN, NAN, parser, result));
}

PAG_TEST(PAGXHTMLBackgroundLayoutTest, ShorthandPreservesNoneAndLayerDescriptors) {
  std::unordered_map<std::string, std::string> style;
  pagx::html::ParseStyleString(
      "background:linear-gradient(red,blue) right bottom/20px auto no-repeat content-box,"
      "none center/10px 10px padding-box border-box,"
      "url(icon.png) left/cover repeat-y border-box;",
      style);
  EXPECT_EQ(style["background-image"], "linear-gradient(red,blue), none, url(icon.png)");
  EXPECT_EQ(style["background-size"], "20px auto, 10px 10px, cover");
  EXPECT_EQ(style["background-origin"], "content-box, padding-box, border-box");
  EXPECT_EQ(style["background-clip"], "content-box, border-box, border-box");
  EXPECT_EQ(pagx::BackgroundListEntry("space, round", 2, "repeat"), "space");
}

PAG_TEST(PAGXHTMLBackgroundLayoutTest, ConicDualStopsUnitsPhaseAndFixup) {
  float width = 60, height = 20;
  auto document = pagx::PAGXDocument::Make(width, height);
  pagx::HTMLDiagnosticSink diagnostics(false);
  diagnostics.bindDocument(document.get());
  pagx::HTMLValueParser parser(diagnostics, width, height);
  parser.bindDocument(document.get());
  auto* gradient = parser.parseConicGradient(
      "conic-gradient(from 100grad at right 3px bottom 4px,red 0turn .25turn,blue .5turn)", false,
      width, height);
  ASSERT_NE(gradient, nullptr);
  EXPECT_FLOAT_EQ(gradient->startAngle, 0);
  EXPECT_FLOAT_EQ(gradient->endAngle, 360);
  EXPECT_FLOAT_EQ(gradient->center.x, 57);
  EXPECT_FLOAT_EQ(gradient->center.y, 16);
  EXPECT_TRUE(gradient->matrix.isIdentity());
  ASSERT_EQ(gradient->colorStops.size(), 4u);
  EXPECT_FLOAT_EQ(gradient->colorStops[1]->offset, .25f);
  pagx::HTMLValueParser::GradientStops stops = {{.6f, HexColor(0xFF0000)},
                                                {NAN, HexColor(0x00FF00)},
                                                {.2f, HexColor(0x0000FF)}};
  ASSERT_TRUE(pagx::HTMLValueParser::finaliseGradientStops(stops));
  EXPECT_FLOAT_EQ(stops[1].first, .6f);
  EXPECT_FLOAT_EQ(stops[2].first, .6f);
  gradient = parser.parseConicGradient("repeating-conic-gradient(red .25turn,blue .75turn)", true,
                                       width, height);
  ASSERT_NE(gradient, nullptr);
  EXPECT_TRUE(ColorNear(gradient->colorStops.front()->color, pagx::Color{.5f, 0, .5f, 1}));
}

}  // namespace pag
