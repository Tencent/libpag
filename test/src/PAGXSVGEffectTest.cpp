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
//  License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
//  either express or implied. See the License for the specific language governing permissions
//  and limitations under the License.
//
/////////////////////////////////////////////////////////////////////////////////////////////////

#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "pagx/PAGXDocument.h"
#include "pagx/SVGExporter.h"
#include "pagx/SVGImporter.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/GlassStyle.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/Layer.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/NoiseStyle.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/TextureFilter.h"
#include "utils/TestUtils.h"

namespace pag {

static size_t CountOccurrences(const std::string& text, const std::string& needle) {
  size_t count = 0;
  size_t position = 0;
  while ((position = text.find(needle, position)) != std::string::npos) {
    ++count;
    position += needle.size();
  }
  return count;
}

static std::string OpenTag(const std::string& svg, const std::string& tag, size_t start = 0) {
  auto position = svg.find("<" + tag + " ", start);
  if (position == std::string::npos) {
    return {};
  }
  auto end = svg.find('>', position);
  if (end == std::string::npos) {
    return {};
  }
  return svg.substr(position, end - position + 1);
}

static std::string TagAttribute(const std::string& openTag, const std::string& name) {
  auto prefix = " " + name + "=\"";
  auto start = openTag.find(prefix);
  if (start == std::string::npos) {
    return {};
  }
  start += prefix.size();
  auto end = openTag.find('"', start);
  return end == std::string::npos ? std::string() : openTag.substr(start, end - start);
}

static std::shared_ptr<pagx::PAGXDocument> MakeEffectTestDocument() {
  auto document = pagx::PAGXDocument::Make(120, 100);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  auto* rect = document->makeNode<pagx::Rectangle>("rect");
  rect->position = {60, 50};
  rect->size = {40, 30};
  auto* fill = document->makeNode<pagx::Fill>("fill");
  auto* color = document->makeNode<pagx::SolidColor>("color");
  color->color = {0.2f, 0.6f, 0.9f, 1};
  fill->color = color;
  layer->contents = {rect, fill};
  document->layers = {layer};
  document->applyLayout();
  return document;
}

static std::shared_ptr<pagx::PAGXDocument> MakeExcludeChildEffectsDocument() {
  auto document = pagx::PAGXDocument::Make(200, 200);
  auto* parent = document->makeNode<pagx::Layer>("parent");
  auto* parentRect = document->makeNode<pagx::Rectangle>("parentRect");
  parentRect->position = {70, 100};
  parentRect->size = {80, 80};
  auto* parentFill = document->makeNode<pagx::Fill>("parentFill");
  auto* parentColor = document->makeNode<pagx::SolidColor>("parentColor");
  parentColor->color = {1, 0, 0, 1};
  parentFill->color = parentColor;
  parent->contents = {parentRect, parentFill};
  auto* style = document->makeNode<pagx::DropShadowStyle>("style");
  style->offsetX = 2;
  style->offsetY = 2;
  style->blurX = 2;
  style->blurY = 2;
  style->color = {0, 0, 0, 0.5f};
  style->excludeChildEffects = true;
  parent->styles = {style};
  auto* child = document->makeNode<pagx::Layer>("child");
  auto* childRect = document->makeNode<pagx::Rectangle>("childRect");
  childRect->position = {130, 100};
  childRect->size = {60, 60};
  auto* childFill = document->makeNode<pagx::Fill>("childFill");
  auto* childColor = document->makeNode<pagx::SolidColor>("childColor");
  childColor->color = {0, 0, 1, 1};
  childFill->color = childColor;
  auto* blur = document->makeNode<pagx::BlurFilter>("childBlur");
  blur->blurX = 2;
  blur->blurY = 2;
  child->contents = {childRect, childFill};
  child->filters = {blur};
  parent->children = {child};
  document->layers = {parent};
  document->applyLayout();
  return document;
}

static void AttachWidthAnimation(pagx::PAGXDocument* document, pagx::Layer* timelineOwner,
                                 const std::string& targetId, float startWidth, float endWidth) {
  auto* animation = document->makeNode<pagx::Animation>("anim");
  animation->duration = 60;
  animation->frameRate = 60.0f;
  animation->loop = pagx::LoopMode::Once;
  document->animations.push_back(animation);
  auto* object = document->makeNode<pagx::AnimationObject>();
  object->target = targetId;
  animation->objects.push_back(object);
  auto* channel = document->makeNode<pagx::TypedChannel<float>>();
  channel->name = "size.width";
  channel->keyframes.push_back({0, startWidth, pagx::KeyframeInterpolationType::Linear, {}, {}});
  channel->keyframes.push_back({60, endWidth, pagx::KeyframeInterpolationType::Linear, {}, {}});
  object->channels.push_back(channel);
  auto timeline = std::make_unique<pagx::AnimationTimeline>();
  timeline->animationId = "anim";
  timelineOwner->timelines.push_back(std::move(timeline));
}

PAG_TEST(PAGXSVGEffectTest, OrderedBlurShadowInnerGraphKeepsCompletePreviousOutput) {
  auto document = MakeEffectTestDocument();
  auto* layer = document->layers.front();
  auto* blur = document->makeNode<pagx::BlurFilter>("blur");
  blur->blurX = 1;
  blur->blurY = 1;
  auto* shadow = document->makeNode<pagx::DropShadowFilter>("shadow");
  shadow->offsetX = 4;
  shadow->offsetY = -2;
  shadow->blurX = 1;
  shadow->blurY = 1;
  shadow->color = {0, 0, 1, 1};
  auto* inner = document->makeNode<pagx::InnerShadowFilter>("inner");
  inner->offsetX = -2;
  inner->offsetY = 2;
  inner->blurX = 1;
  inner->blurY = 1;
  inner->color = {1, 0, 0, 1};
  layer->filters = {blur, shadow, inner};

  auto svg = pagx::SVGExporter::ToSVG(*document);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<filter"), std::string::npos);
  EXPECT_NE(svg.find("<feGaussianBlur"), std::string::npos);
  EXPECT_NE(svg.find("<feOffset"), std::string::npos);
  EXPECT_NE(svg.find("<feComposite"), std::string::npos);
  EXPECT_NE(svg.find("operator=\"arithmetic\""), std::string::npos);
  EXPECT_EQ(svg.find("<feMorphology"), std::string::npos);
  EXPECT_EQ(svg.find("<feTurbulence"), std::string::npos);
  // Each later shadow consumes the previous stage's complete output instead of restarting from
  // SourceGraphic.
  auto blurTag = OpenTag(svg, "feGaussianBlur");
  ASSERT_FALSE(blurTag.empty()) << svg;
  auto blurResult = TagAttribute(blurTag, "result");
  ASSERT_FALSE(blurResult.empty()) << svg;
  auto blurPos = svg.find(blurTag);
  auto shadowAlphaTag = OpenTag(svg, "feColorMatrix", blurPos);
  ASSERT_FALSE(shadowAlphaTag.empty()) << svg;
  EXPECT_EQ(TagAttribute(shadowAlphaTag, "in"), blurResult) << svg;
  auto offsetPos = svg.find("<feOffset");
  auto innerOutPos = svg.find("operator=\"out\"");
  ASSERT_NE(offsetPos, std::string::npos) << svg;
  ASSERT_NE(innerOutPos, std::string::npos) << svg;
  EXPECT_LT(blurPos, offsetPos) << svg;
  EXPECT_LT(offsetPos, innerOutPos) << svg;
  auto innerAlphaTag = OpenTag(svg, "feColorMatrix", offsetPos);
  ASSERT_FALSE(innerAlphaTag.empty()) << svg;
  auto innerInput = TagAttribute(innerAlphaTag, "in");
  EXPECT_FALSE(innerInput.empty()) << svg;
  EXPECT_NE(innerInput, "SourceGraphic") << svg;
  EXPECT_NE(svg.find("result=\"" + innerInput + "\""), std::string::npos) << svg;
}

PAG_TEST(PAGXSVGEffectTest, StylesKeepIndependentInputsAndRealBelowAboveOrder) {
  auto document = MakeEffectTestDocument();
  auto* layer = document->layers.front();
  auto* drop = document->makeNode<pagx::DropShadowStyle>("drop");
  drop->offsetX = 2;
  drop->offsetY = 2;
  drop->blurX = 1;
  drop->blurY = 1;
  drop->color = {0, 0, 1, 1};
  drop->showBehindLayer = false;
  auto* inner = document->makeNode<pagx::InnerShadowStyle>("inner");
  inner->offsetX = 2;
  inner->offsetY = 2;
  inner->blurX = 1;
  inner->blurY = 1;
  inner->color = {1, 0, 0, 1};
  layer->styles = {drop, inner};

  auto svg = pagx::SVGExporter::ToSVG(*document);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<filter"), std::string::npos);
  EXPECT_NE(svg.find("<feMerge"), std::string::npos);
  EXPECT_EQ(CountOccurrences(svg, "<feMergeNode"), 3u) << svg;
  EXPECT_NE(svg.find("SourceAlpha"), std::string::npos);
  EXPECT_NE(svg.find("operator=\"out\""), std::string::npos);
  EXPECT_NE(svg.find("operator=\"in\""), std::string::npos);
}

PAG_TEST(PAGXSVGEffectTest, ActiveNoiseAndSpreadUseNativePrimitives) {
  auto document = MakeEffectTestDocument();
  auto* layer = document->layers.front();
  auto* shadow = document->makeNode<pagx::DropShadowStyle>("shadow");
  shadow->offsetX = 2;
  shadow->offsetY = 2;
  shadow->blurX = 2;
  shadow->blurY = 2;
  shadow->spread = 2;
  shadow->color = {0, 0, 0, 0.5f};
  auto* noise = document->makeNode<pagx::NoiseStyle>("noise");
  noise->mode = pagx::NoiseMode::Mono;
  noise->size = 4;
  noise->density = 0.5f;
  layer->styles = {shadow, noise};

  auto svg = pagx::SVGExporter::ToSVG(*document);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<feMorphology"), std::string::npos);
  EXPECT_NE(svg.find("operator=\"dilate\""), std::string::npos);
  EXPECT_NE(svg.find("radius=\"2\""), std::string::npos);
  EXPECT_NE(svg.find("<feTurbulence"), std::string::npos);
  EXPECT_NE(svg.find("<feMerge"), std::string::npos);
}

PAG_TEST(PAGXSVGEffectTest, BlendFilterKeepsConstantSourceAndMasksByInputAlpha) {
  auto document = MakeEffectTestDocument();
  auto* layer = document->layers.front();
  auto* blend = document->makeNode<pagx::BlendFilter>("blend");
  blend->color = {1, 0, 0, 1};
  blend->blendMode = pagx::BlendMode::Multiply;
  layer->filters = {blend};

  auto svg = pagx::SVGExporter::ToSVG(*document);
  ASSERT_FALSE(svg.empty()) << svg;
  auto floodPos = svg.find("<feFlood");
  auto blendPos = svg.find("<feBlend");
  auto compositePos = svg.find("operator=\"in\"");
  ASSERT_NE(floodPos, std::string::npos);
  ASSERT_NE(blendPos, std::string::npos);
  ASSERT_NE(compositePos, std::string::npos);
  EXPECT_LT(floodPos, blendPos);
  EXPECT_LT(blendPos, compositePos);
  EXPECT_NE(svg.find("mode=\"multiply\""), std::string::npos);
  EXPECT_NE(svg.find("in2=\"SourceGraphic\""), std::string::npos);
}

PAG_TEST(PAGXSVGEffectTest, PlusBlendFilterReportsMissingFeBlendEquivalent) {
  auto document = MakeEffectTestDocument();
  auto* layer = document->layers.front();
  auto* blend = document->makeNode<pagx::BlendFilter>("blend");
  blend->color = {1, 1, 1, 1};
  blend->blendMode = pagx::BlendMode::PlusLighter;
  layer->filters = {blend};

  std::vector<std::string> warnings;
  auto svg = pagx::SVGExporter::ToSVG(*document, {}, &warnings);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<feBlend"), std::string::npos);
  EXPECT_EQ(svg.find("mode=\"normal\""), std::string::npos);
  EXPECT_EQ(svg.find("mode=\"plus"), std::string::npos);
  bool warned = false;
  for (const auto& warning : warnings) {
    warned = warned || warning.find("no feBlend equivalent") != std::string::npos;
  }
  EXPECT_TRUE(warned);
}

PAG_TEST(PAGXSVGEffectTest, SharedFilterNodeKeepsIndependentLayerConsumers) {
  auto document = pagx::PAGXDocument::Make(160, 120);
  auto* firstLayer = document->makeNode<pagx::Layer>("first");
  auto* firstRect = document->makeNode<pagx::Rectangle>("firstRect");
  firstRect->position = {30, 30};
  firstRect->size = {20, 20};
  auto* firstFill = document->makeNode<pagx::Fill>("firstFill");
  auto* firstColor = document->makeNode<pagx::SolidColor>("firstColor");
  firstColor->color = {1, 0, 0, 1};
  firstFill->color = firstColor;
  firstLayer->contents = {firstRect, firstFill};

  auto* secondLayer = document->makeNode<pagx::Layer>("second");
  auto* secondRect = document->makeNode<pagx::Rectangle>("secondRect");
  secondRect->position = {100, 70};
  secondRect->size = {30, 20};
  auto* secondFill = document->makeNode<pagx::Fill>("secondFill");
  auto* secondColor = document->makeNode<pagx::SolidColor>("secondColor");
  secondColor->color = {0, 0, 1, 1};
  secondFill->color = secondColor;
  secondLayer->contents = {secondRect, secondFill};

  auto* shared = document->makeNode<pagx::BlurFilter>("shared");
  shared->blurX = 1.5f;
  shared->blurY = 2.5f;
  firstLayer->filters = {shared};
  secondLayer->filters = {shared};
  document->layers = {firstLayer, secondLayer};
  document->applyLayout();

  auto svg = pagx::SVGExporter::ToSVG(*document);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<filter"), 2u);
  EXPECT_EQ(CountOccurrences(svg, "filter=\"url(#"), 2u);
  EXPECT_EQ(CountOccurrences(svg, "<feGaussianBlur"), 2u);
  EXPECT_NE(svg.find("stdDeviation=\"1.5 2.5\""), std::string::npos);
  EXPECT_FLOAT_EQ(shared->blurX, 1.5f);
  EXPECT_FLOAT_EQ(shared->blurY, 2.5f);
}

PAG_TEST(PAGXSVGEffectTest, NoiseDuoSubtypeEmitsBothColorsAndBudgetFailureIsAtomic) {
  auto document = MakeEffectTestDocument();
  auto* layer = document->layers.front();
  auto* noise = document->makeNode<pagx::NoiseFilter>("noise");
  noise->mode = pagx::NoiseMode::Duo;
  noise->size = 4;
  noise->density = 0.5f;
  noise->seed = 2;
  noise->color = {0, 1, 0, 1};
  noise->firstColor = {1, 0, 0, 1};
  noise->secondColor = {0, 0, 1, 1};
  layer->filters = {noise};

  auto svg = pagx::SVGExporter::ToSVG(*document);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("flood-color=\"#FF0000\""), std::string::npos);
  EXPECT_NE(svg.find("flood-color=\"#0000FF\""), std::string::npos);
  EXPECT_EQ(svg.find("flood-color=\"#00FF00\""), std::string::npos);
  EXPECT_NE(svg.find("mode=\"screen\""), std::string::npos);
  EXPECT_NE(svg.find("<feTurbulence"), std::string::npos);

  auto boundedDocument = MakeEffectTestDocument();
  auto* boundedLayer = boundedDocument->layers.front();
  auto* boundedNoise = boundedDocument->makeNode<pagx::NoiseFilter>("boundedNoise");
  boundedNoise->mode = pagx::NoiseMode::Duo;
  boundedNoise->firstColor = {1, 0, 0, 1};
  boundedNoise->secondColor = {0, 0, 1, 1};
  boundedLayer->filters = {boundedNoise};
  pagx::SVGExportOptions options = {};
  options.budget.maxOutputBytes = 16;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto bounded = pagx::SVGExporter::ToSVG(*boundedDocument, options);
  EXPECT_TRUE(bounded.empty());
  bool budgetRejected = false;
  for (const auto& diagnostic : diagnostics) {
    budgetRejected = budgetRejected || (diagnostic.reasonCode == "budget-exceeded" &&
                                        diagnostic.action == pagx::SVGDiagnosticAction::Rejected);
  }
  EXPECT_TRUE(budgetRejected);
}

PAG_TEST(PAGXSVGEffectTest, BlurUsesFiniteStdDeviationWithoutFabricatedKernelProof) {
  auto document = MakeEffectTestDocument();
  auto* layer = document->layers.front();
  auto* blur = document->makeNode<pagx::BlurFilter>("blur");
  blur->blurX = 1;
  blur->blurY = 2;
  layer->filters = {blur};

  auto svg = pagx::SVGExporter::ToSVG(*document);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<feGaussianBlur"), std::string::npos);
  EXPECT_NE(svg.find("stdDeviation=\"1 2\""), std::string::npos);
  EXPECT_EQ(svg.find("<feConvolveMatrix"), std::string::npos);
}

PAG_TEST(PAGXSVGEffectTest, UncertifiedSpreadEmitsMorphologyWithApproximationDiagnostic) {
  auto document = MakeEffectTestDocument();
  auto* layer = document->layers.front();
  auto* shadow = document->makeNode<pagx::DropShadowStyle>("shadow");
  shadow->offsetX = 2;
  shadow->offsetY = 2;
  shadow->blurX = 0;
  shadow->blurY = 0;
  shadow->spread = 2;
  shadow->color = {0, 0, 1, 1};
  layer->styles = {shadow};
  pagx::SVGExportOptions options = {};
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;

  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<feMorphology"), std::string::npos);
  EXPECT_NE(svg.find("operator=\"dilate\""), std::string::npos);
  EXPECT_NE(svg.find("radius=\"2\""), std::string::npos);
  bool approximated = false;
  for (const auto& diagnostic : diagnostics) {
    approximated =
        approximated || (diagnostic.reasonCode == "effect-plan-unsupported" &&
                         diagnostic.action == pagx::SVGDiagnosticAction::Approximated &&
                         diagnostic.message.find("not provably native") != std::string::npos);
  }
  EXPECT_TRUE(approximated);
}

PAG_TEST(PAGXSVGEffectTest, OutputBudgetFailureNeverLeavesPartialEffectSVG) {
  auto document = MakeEffectTestDocument();
  auto* layer = document->layers.front();
  auto* blur = document->makeNode<pagx::BlurFilter>("blur");
  blur->blurX = 1;
  blur->blurY = 1;
  layer->filters = {blur};
  pagx::SVGExportOptions options = {};
  options.budget.maxOutputBytes = 24;
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;

  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  EXPECT_TRUE(svg.empty());
  bool rejected = false;
  for (const auto& diagnostic : diagnostics) {
    rejected = rejected || (diagnostic.reasonCode == "budget-exceeded" &&
                            diagnostic.action == pagx::SVGDiagnosticAction::Rejected &&
                            diagnostic.outputClass == "none");
  }
  EXPECT_TRUE(rejected);
}

PAG_TEST(PAGXSVGEffectTest, VectorOnlyKeepsVectorEffectAndRejectsBakedEffectPlan) {
  auto blurDocument = MakeEffectTestDocument();
  auto* blurLayer = blurDocument->layers.front();
  auto* blur = blurDocument->makeNode<pagx::BlurFilter>("blur");
  blur->blurX = 1;
  blur->blurY = 2;
  blurLayer->filters = {blur};
  pagx::SVGExportOptions vectorOnly = {};
  vectorOnly.staticPolicy = pagx::SVGStaticExportPolicy::VectorOnly;
  auto blurSvg = pagx::SVGExporter::ToSVG(*blurDocument, vectorOnly);
  ASSERT_FALSE(blurSvg.empty()) << blurSvg;
  EXPECT_NE(blurSvg.find("<feGaussianBlur"), std::string::npos);
  EXPECT_EQ(blurSvg.find("<image"), std::string::npos);

  auto blendDocument = MakeEffectTestDocument();
  auto* blendLayer = blendDocument->layers.front();
  auto* blend = blendDocument->makeNode<pagx::BlendFilter>("blend");
  blend->color = {1, 1, 1, 1};
  blend->blendMode = pagx::BlendMode::PlusLighter;
  blendLayer->filters = {blend};
  std::vector<pagx::SVGDiagnostic> diagnostics;
  vectorOnly.diagnostics = &diagnostics;
  auto blendSvg = pagx::SVGExporter::ToSVG(*blendDocument, vectorOnly);
  EXPECT_TRUE(blendSvg.empty());
  bool rejected = false;
  for (const auto& diagnostic : diagnostics) {
    rejected = rejected || (diagnostic.reasonCode == "effect-plan-unsupported" &&
                            diagnostic.action == pagx::SVGDiagnosticAction::Rejected &&
                            diagnostic.message.find("not provably native") != std::string::npos);
  }
  EXPECT_TRUE(rejected);
}

static std::shared_ptr<pagx::PAGXDocument> MakeMaskChainDocument(bool maskVisible) {
  auto document = pagx::PAGXDocument::Make(200, 200);
  auto* maskLayer = document->makeNode<pagx::Layer>("mask");
  maskLayer->visible = maskVisible;
  auto* maskRect = document->makeNode<pagx::Rectangle>("maskRect");
  maskRect->position = {100, 100};
  maskRect->size = {80, 80};
  auto* maskFill = document->makeNode<pagx::Fill>("maskFill");
  auto* maskColor = document->makeNode<pagx::SolidColor>("maskColor");
  maskColor->color = {1, 1, 1, 1};
  maskFill->color = maskColor;
  auto* texture = document->makeNode<pagx::TextureFilter>("texture");
  texture->sizeX = 8;
  texture->sizeY = 8;
  texture->radius = 4;
  auto* noise = document->makeNode<pagx::NoiseFilter>("noise");
  noise->size = 5;
  noise->color = {1, 1, 1, 0.5f};
  maskLayer->contents = {maskRect, maskFill};
  maskLayer->filters = {texture, noise};

  auto* owner = document->makeNode<pagx::Layer>("owner");
  auto* ownerRect = document->makeNode<pagx::Rectangle>("ownerRect");
  ownerRect->position = {100, 100};
  ownerRect->size = {120, 120};
  auto* ownerFill = document->makeNode<pagx::Fill>("ownerFill");
  auto* ownerColor = document->makeNode<pagx::SolidColor>("ownerColor");
  ownerColor->color = {0.2f, 0.6f, 0.9f, 1};
  ownerFill->color = ownerColor;
  owner->contents = {ownerRect, ownerFill};
  owner->children.push_back(maskLayer);
  owner->mask = maskLayer;
  owner->maskType = pagx::MaskType::Alpha;
  document->layers = {owner};
  document->applyLayout();
  return document;
}

static bool MaskDefHasImage(const std::string& svg) {
  auto maskStart = svg.find("<mask ");
  if (maskStart == std::string::npos) {
    return false;
  }
  auto maskEnd = svg.find("</mask>", maskStart);
  if (maskEnd == std::string::npos) {
    return false;
  }
  auto imagePos = svg.find("<image", maskStart);
  return imagePos != std::string::npos && imagePos < maskEnd;
}

PAG_TEST(PAGXSVGEffectTest, HiddenMaskRootUsesBakedTextureChainLikeVisibleRoot) {
  auto visibleDocument = MakeMaskChainDocument(true);
  auto hiddenDocument = MakeMaskChainDocument(false);
  auto visibleSvg = pagx::SVGExporter::ToSVG(*visibleDocument);
  auto hiddenSvg = pagx::SVGExporter::ToSVG(*hiddenDocument);
  ASSERT_FALSE(visibleSvg.empty()) << visibleSvg;
  ASSERT_FALSE(hiddenSvg.empty()) << hiddenSvg;
  EXPECT_NE(visibleSvg.find("mask=\"url(#mask_a)\""), std::string::npos) << visibleSvg;
  EXPECT_NE(hiddenSvg.find("mask=\"url(#mask_a)\""), std::string::npos) << hiddenSvg;
  EXPECT_TRUE(MaskDefHasImage(visibleSvg)) << visibleSvg;
  EXPECT_TRUE(MaskDefHasImage(hiddenSvg)) << hiddenSvg;
  EXPECT_EQ(hiddenSvg.find("id=\"mask\""), std::string::npos) << hiddenSvg;
}

PAG_TEST(PAGXSVGEffectTest, AnimatedExcludeChildEffectsRejectsPreserveAppearanceBake) {
  auto staticDocument = MakeExcludeChildEffectsDocument();
  auto staticSvg = pagx::SVGExporter::ToSVG(*staticDocument);
  ASSERT_FALSE(staticSvg.empty()) << staticSvg;
  EXPECT_NE(staticSvg.find("<g id=\"effectContour"), std::string::npos) << staticSvg;
  EXPECT_NE(staticSvg.find("<feImage"), std::string::npos) << staticSvg;
  EXPECT_NE(staticSvg.find("href=\"#effectContour"), std::string::npos) << staticSvg;
  EXPECT_EQ(staticSvg.find("<image"), std::string::npos) << staticSvg;

  auto animatedDocument = MakeExcludeChildEffectsDocument();
  auto* parent = animatedDocument->layers.front();
  AttachWidthAnimation(animatedDocument.get(), parent, "childRect", 60, 80);
  pagx::SVGExportOptions options = {};
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto rejectedSvg = pagx::SVGExporter::ToSVG(*animatedDocument, options);
  EXPECT_TRUE(rejectedSvg.empty());
  bool rejected = false;
  for (const auto& diagnostic : diagnostics) {
    rejected = rejected || (diagnostic.reasonCode == "style-exclude-child-effects" &&
                            diagnostic.action == pagx::SVGDiagnosticAction::Rejected &&
                            diagnostic.message.find("freezing") != std::string::npos);
  }
  EXPECT_TRUE(rejected);

  auto bestEffortDocument = MakeExcludeChildEffectsDocument();
  auto* bestEffortParent = bestEffortDocument->layers.front();
  AttachWidthAnimation(bestEffortDocument.get(), bestEffortParent, "childRect", 60, 80);
  pagx::SVGExportOptions bestEffortOptions = {};
  bestEffortOptions.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  std::vector<pagx::SVGDiagnostic> bestEffortDiagnostics;
  bestEffortOptions.diagnostics = &bestEffortDiagnostics;
  auto bestEffortSvg = pagx::SVGExporter::ToSVG(*bestEffortDocument, bestEffortOptions);
  ASSERT_FALSE(bestEffortSvg.empty()) << bestEffortSvg;
  EXPECT_EQ(bestEffortSvg.find("<image"), std::string::npos);
  EXPECT_NE(bestEffortSvg.find("<feGaussianBlur"), std::string::npos);
  bool bestEffortRejected = false;
  for (const auto& diagnostic : bestEffortDiagnostics) {
    bestEffortRejected =
        bestEffortRejected || (diagnostic.reasonCode == "style-exclude-child-effects" &&
                               diagnostic.action == pagx::SVGDiagnosticAction::Rejected);
  }
  EXPECT_FALSE(bestEffortRejected);
}

PAG_TEST(PAGXSVGEffectTest, AnimatedTextureMaskRejectsPreserveAppearanceBake) {
  auto animatedDocument = MakeMaskChainDocument(false);
  auto* owner = animatedDocument->layers.front();
  AttachWidthAnimation(animatedDocument.get(), owner, "maskRect", 80, 100);
  pagx::SVGExportOptions options = {};
  std::vector<pagx::SVGDiagnostic> diagnostics;
  options.diagnostics = &diagnostics;
  auto rejectedSvg = pagx::SVGExporter::ToSVG(*animatedDocument, options);
  EXPECT_TRUE(rejectedSvg.empty());
  bool rejected = false;
  for (const auto& diagnostic : diagnostics) {
    rejected = rejected || (diagnostic.reasonCode == "unsupported-feature" &&
                            diagnostic.action == pagx::SVGDiagnosticAction::Rejected &&
                            diagnostic.message.find("mask") != std::string::npos &&
                            diagnostic.message.find("freezing") != std::string::npos);
  }
  EXPECT_TRUE(rejected);

  auto staticDocument = MakeMaskChainDocument(false);
  auto staticSvg = pagx::SVGExporter::ToSVG(*staticDocument);
  ASSERT_FALSE(staticSvg.empty()) << staticSvg;
  EXPECT_TRUE(MaskDefHasImage(staticSvg)) << staticSvg;

  auto bestEffortDocument = MakeMaskChainDocument(true);
  auto* bestEffortOwner = bestEffortDocument->layers.front();
  AttachWidthAnimation(bestEffortDocument.get(), bestEffortOwner, "maskRect", 80, 100);
  pagx::SVGExportOptions bestEffortOptions = {};
  bestEffortOptions.staticPolicy = pagx::SVGStaticExportPolicy::BestEffort;
  std::vector<pagx::SVGDiagnostic> bestEffortDiagnostics;
  bestEffortOptions.diagnostics = &bestEffortDiagnostics;
  auto bestEffortSvg = pagx::SVGExporter::ToSVG(*bestEffortDocument, bestEffortOptions);
  ASSERT_FALSE(bestEffortSvg.empty()) << bestEffortSvg;
  EXPECT_FALSE(MaskDefHasImage(bestEffortSvg)) << bestEffortSvg;
  EXPECT_NE(bestEffortSvg.find("<feTurbulence"), std::string::npos) << bestEffortSvg;
  EXPECT_NE(bestEffortSvg.find("attributeName=\"width\""), std::string::npos) << bestEffortSvg;
  bool bestEffortRejected = false;
  for (const auto& diagnostic : bestEffortDiagnostics) {
    bestEffortRejected =
        bestEffortRejected || (diagnostic.action == pagx::SVGDiagnosticAction::Rejected);
  }
  EXPECT_FALSE(bestEffortRejected);
}

static pagx::Animation* MakeEffectAnimation(pagx::PAGXDocument* document, pagx::Frame duration,
                                            pagx::LoopMode loop) {
  auto* animation = document->makeNode<pagx::Animation>("anim");
  animation->duration = duration;
  animation->frameRate = 60.0f;
  animation->loop = loop;
  document->animations.push_back(animation);
  return animation;
}

static pagx::AnimationObject* MakeEffectAnimationObject(pagx::PAGXDocument* document,
                                                        pagx::Animation* animation,
                                                        const std::string& targetId) {
  auto* object = document->makeNode<pagx::AnimationObject>();
  object->target = targetId;
  animation->objects.push_back(object);
  return object;
}

template <typename T>
static pagx::TypedChannel<T>* MakeEffectChannel(pagx::PAGXDocument* document,
                                                pagx::AnimationObject* object,
                                                const std::string& name) {
  auto* channel = document->makeNode<pagx::TypedChannel<T>>();
  channel->name = name;
  object->channels.push_back(channel);
  return channel;
}

static void AttachEffectTimeline(pagx::Layer* layer, const std::string& animationId) {
  auto timeline = std::make_unique<pagx::AnimationTimeline>();
  timeline->animationId = animationId;
  timeline->evaluationOffset = 0;
  timeline->playing = true;
  layer->timelines.push_back(std::move(timeline));
}

static pagx::Layer* AddEffectGlassLayer(pagx::PAGXDocument* document, const std::string& id,
                                        float x, float y, float width, float height,
                                        const pagx::Color& color) {
  auto* layer = document->makeNode<pagx::Layer>(id);
  auto* rect = document->makeNode<pagx::Rectangle>(id + "Rect");
  rect->position = {x + width * 0.5f, y + height * 0.5f};
  rect->size = {width, height};
  auto* fill = document->makeNode<pagx::Fill>(id + "Fill");
  auto* solid = document->makeNode<pagx::SolidColor>(id + "Color");
  solid->color = color;
  fill->color = solid;
  layer->contents = {rect, fill};
  layer->styles = {document->makeNode<pagx::GlassStyle>(id + "Glass")};
  return layer;
}

static std::shared_ptr<pagx::PAGXDocument> MakeClosedBackdropEffectDocument() {
  auto document = pagx::PAGXDocument::Make(200, 200);
  auto* backdrop = document->makeNode<pagx::Layer>("backdrop");
  auto* backdropRect = document->makeNode<pagx::Rectangle>("backdropRect");
  backdropRect->position = {80, 100};
  backdropRect->size = {100, 100};
  auto* backdropFill = document->makeNode<pagx::Fill>("backdropFill");
  auto* backdropColor = document->makeNode<pagx::SolidColor>("backdropColor");
  backdropColor->color = {1, 0, 0, 1};
  backdropFill->color = backdropColor;
  backdrop->contents = {backdropRect, backdropFill};
  document->layers = {
      backdrop,
      AddEffectGlassLayer(document.get(), "glass", 90, 80, 80, 80, {0, 0, 1, 1}),
  };
  document->applyLayout();
  return document;
}

static void AttachVisibilityTrack(pagx::PAGXDocument* document, pagx::Layer* layer,
                                  pagx::LoopMode loop,
                                  pagx::KeyframeInterpolationType interpolation,
                                  const std::vector<std::pair<pagx::Frame, bool>>& keys) {
  auto* animation = MakeEffectAnimation(document, 60, loop);
  auto* object = MakeEffectAnimationObject(document, animation, layer->id);
  auto* channel = MakeEffectChannel<bool>(document, object, "visible");
  for (const auto& key : keys) {
    channel->keyframes.push_back({key.first, key.second, interpolation, {}, {}});
  }
  AttachEffectTimeline(layer, animation->id);
}

static void AttachIndependentBlurTracks(pagx::PAGXDocument* document, pagx::Layer* layer,
                                        const std::string& filterId) {
  auto* animation = MakeEffectAnimation(document, 60, pagx::LoopMode::Once);
  auto* object = MakeEffectAnimationObject(document, animation, filterId);
  auto* xChannel = MakeEffectChannel<float>(document, object, "blurX");
  xChannel->keyframes.push_back({0, 2.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  xChannel->keyframes.push_back({30, 6.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  xChannel->keyframes.push_back({60, 10.0f, pagx::KeyframeInterpolationType::Linear, {}, {}});
  auto* yChannel = MakeEffectChannel<float>(document, object, "blurY");
  yChannel->keyframes.push_back(
      {0, 4.0f, pagx::KeyframeInterpolationType::Bezier, {0.2f, 0.0f}, {}});
  yChannel->keyframes.push_back(
      {60, 14.0f, pagx::KeyframeInterpolationType::Bezier, {}, {0.8f, 1.0f}});
  AttachEffectTimeline(layer, animation->id);
}

static std::vector<std::string> CollectSvgOpenTags(const std::string& svg, const std::string& tag,
                                                   const std::string& required) {
  std::vector<std::string> result = {};
  const std::string prefix = "<" + tag + " ";
  size_t position = 0;
  while ((position = svg.find(prefix, position)) != std::string::npos) {
    auto end = svg.find('>', position);
    if (end == std::string::npos) {
      break;
    }
    auto openTag = svg.substr(position, end - position + 1);
    if (openTag.find(required) != std::string::npos) {
      result.push_back(openTag);
    }
    position = end + 1;
  }
  return result;
}

static void ExpectSplitBlurKernels(const std::string& svg,
                                   const std::vector<pagx::SVGDiagnostic>& diagnostics) {
  ASSERT_EQ(CountOccurrences(svg, "<feGaussianBlur "), 2u) << svg;
  auto xTag = OpenTag(svg, "feGaussianBlur");
  ASSERT_FALSE(xTag.empty()) << svg;
  const auto xPosition = svg.find(xTag);
  auto yTag = OpenTag(svg, "feGaussianBlur", xPosition + 1);
  ASSERT_FALSE(yTag.empty()) << svg;
  const auto yPosition = svg.find(yTag, xPosition + 1);
  EXPECT_EQ(TagAttribute(xTag, "stdDeviation"), "2 0") << svg;
  EXPECT_EQ(TagAttribute(yTag, "stdDeviation"), "0 4") << svg;
  const auto xResult = TagAttribute(xTag, "result");
  ASSERT_FALSE(xResult.empty()) << svg;
  EXPECT_EQ(TagAttribute(yTag, "in"), xResult) << svg;
  auto xAnimate = OpenTag(svg, "animate", xPosition);
  ASSERT_FALSE(xAnimate.empty()) << svg;
  EXPECT_EQ(TagAttribute(xAnimate, "attributeName"), "stdDeviation") << svg;
  EXPECT_EQ(TagAttribute(xAnimate, "values"), "2 0;6 0;10 0") << svg;
  EXPECT_EQ(TagAttribute(xAnimate, "keyTimes"), "0;0.5;1") << svg;
  auto yAnimate = OpenTag(svg, "animate", yPosition);
  ASSERT_FALSE(yAnimate.empty()) << svg;
  EXPECT_EQ(TagAttribute(yAnimate, "attributeName"), "stdDeviation") << svg;
  EXPECT_EQ(TagAttribute(yAnimate, "values"), "0 4;0 14") << svg;
  EXPECT_EQ(TagAttribute(yAnimate, "keyTimes"), "0;1") << svg;
  bool approximated = false;
  bool rejected = false;
  for (const auto& diagnostic : diagnostics) {
    if (diagnostic.action == pagx::SVGDiagnosticAction::Rejected) {
      rejected = true;
    }
    if (diagnostic.reasonCode == "effect-plan-approximated" &&
        diagnostic.action == pagx::SVGDiagnosticAction::Approximated) {
      approximated = true;
    }
  }
  EXPECT_TRUE(approximated);
  EXPECT_FALSE(rejected);
}

static void CollectLayerFilters(pagx::Layer* layer, std::vector<pagx::LayerFilter*>* filters) {
  if (layer == nullptr || filters == nullptr) {
    return;
  }
  for (auto* filter : layer->filters) {
    filters->push_back(filter);
  }
  for (auto* child : layer->children) {
    CollectLayerFilters(child, filters);
  }
}

static std::vector<pagx::LayerFilter*> CollectImportedFilters(pagx::PAGXDocument* document) {
  std::vector<pagx::LayerFilter*> filters = {};
  if (document == nullptr) {
    return filters;
  }
  for (auto* layer : document->layers) {
    CollectLayerFilters(layer, &filters);
  }
  return filters;
}

static std::vector<pagx::TypedChannel<float>*> FindFloatChannelsForTarget(
    pagx::PAGXDocument* document, const std::string& targetId, const std::string& channelName) {
  std::vector<pagx::TypedChannel<float>*> result = {};
  if (document == nullptr) {
    return result;
  }
  for (auto* animationNode : document->animations) {
    if (animationNode == nullptr || animationNode->nodeType() != pagx::NodeType::Animation) {
      continue;
    }
    auto* animation = static_cast<pagx::Animation*>(animationNode);
    for (auto* object : animation->objects) {
      if (object == nullptr || object->target != targetId) {
        continue;
      }
      for (auto* channel : object->channels) {
        if (channel != nullptr && channel->name == channelName &&
            channel->valueType() == pagx::ChannelValueType::Float) {
          result.push_back(static_cast<pagx::TypedChannel<float>*>(channel));
        }
      }
    }
  }
  return result;
}

static std::vector<pagx::Channel*> CollectChannelsForTarget(pagx::PAGXDocument* document,
                                                            const std::string& targetId) {
  std::vector<pagx::Channel*> result = {};
  if (document == nullptr) {
    return result;
  }
  for (auto* animationNode : document->animations) {
    if (animationNode == nullptr || animationNode->nodeType() != pagx::NodeType::Animation) {
      continue;
    }
    auto* animation = static_cast<pagx::Animation*>(animationNode);
    for (auto* object : animation->objects) {
      if (object == nullptr || object->target != targetId) {
        continue;
      }
      for (auto* channel : object->channels) {
        if (channel != nullptr) {
          result.push_back(channel);
        }
      }
    }
  }
  return result;
}

static void ExpectImportedBlurAxes(pagx::PAGXDocument* imported, pagx::LayerFilter* filter) {
  ASSERT_NE(filter, nullptr);
  ASSERT_FALSE(filter->id.empty());
  auto xChannels = FindFloatChannelsForTarget(imported, filter->id, "blurX");
  auto yChannels = FindFloatChannelsForTarget(imported, filter->id, "blurY");
  ASSERT_EQ(xChannels.size(), 1u);
  ASSERT_EQ(yChannels.size(), 1u);
  auto* xChannel = xChannels.front();
  auto* yChannel = yChannels.front();
  ASSERT_EQ(xChannel->keyframes.size(), 3u);
  EXPECT_EQ(xChannel->keyframes[0].time, 0);
  EXPECT_FLOAT_EQ(xChannel->keyframes[0].value, 2.0f);
  EXPECT_EQ(xChannel->keyframes[1].time, 30);
  EXPECT_FLOAT_EQ(xChannel->keyframes[1].value, 6.0f);
  EXPECT_EQ(xChannel->keyframes[2].time, 60);
  EXPECT_FLOAT_EQ(xChannel->keyframes[2].value, 10.0f);
  EXPECT_EQ(xChannel->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Linear);
  EXPECT_EQ(xChannel->keyframes[1].interpolation, pagx::KeyframeInterpolationType::Linear);
  ASSERT_EQ(yChannel->keyframes.size(), 2u);
  EXPECT_EQ(yChannel->keyframes[0].time, 0);
  EXPECT_FLOAT_EQ(yChannel->keyframes[0].value, 4.0f);
  EXPECT_EQ(yChannel->keyframes[1].time, 60);
  EXPECT_FLOAT_EQ(yChannel->keyframes[1].value, 14.0f);
  EXPECT_EQ(yChannel->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Bezier);
  EXPECT_FLOAT_EQ(yChannel->keyframes[0].bezierOut.x, 0.2f);
  EXPECT_FLOAT_EQ(yChannel->keyframes[0].bezierOut.y, 0.0f);
  EXPECT_FLOAT_EQ(yChannel->keyframes[1].bezierIn.x, 0.8f);
  EXPECT_FLOAT_EQ(yChannel->keyframes[1].bezierIn.y, 1.0f);
}

PAG_TEST(PAGXSVGEffectTest, ClosedBackdropDiscreteVisibilityLoopsEventWindows) {
  auto document = MakeClosedBackdropEffectDocument();
  auto* backdrop = document->layers.front();
  AttachVisibilityTrack(document.get(), backdrop, pagx::LoopMode::Loop,
                        pagx::KeyframeInterpolationType::Hold, {{0, true}, {30, false}});
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  pagx::SVGExportOptions options = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<rect"), 0u) << svg;
  EXPECT_EQ(CountOccurrences(svg, "<path"), 0u) << svg;

  auto tracks = CollectSvgOpenTags(svg, "animate", "attributeName=\"visibility\"");
  ASSERT_EQ(tracks.size(), 2u) << svg;
  EXPECT_EQ(TagAttribute(tracks[0], "values"), "visible;hidden") << svg;
  EXPECT_EQ(TagAttribute(tracks[0], "keyTimes"), "0;0.5") << svg;
  EXPECT_EQ(TagAttribute(tracks[1], "values"), "hidden;visible") << svg;
  EXPECT_EQ(TagAttribute(tracks[1], "keyTimes"), "0;0.5") << svg;
  for (const auto& track : tracks) {
    EXPECT_EQ(TagAttribute(track, "calcMode"), "discrete") << svg;
    EXPECT_EQ(TagAttribute(track, "dur"), "1s") << svg;
    EXPECT_EQ(TagAttribute(track, "repeatCount"), "indefinite") << svg;
  }

  auto frames = CollectSvgOpenTags(svg, "image", "visibility=\"hidden\"");
  ASSERT_EQ(frames.size(), 2u) << svg;
  const std::string dataPrefix = "data:image/png;base64,";
  for (const auto& frame : frames) {
    const auto href = TagAttribute(frame, "href");
    EXPECT_EQ(href.compare(0, dataPrefix.size(), dataPrefix), 0) << svg;
    EXPECT_FALSE(TagAttribute(frame, "x").empty()) << svg;
    EXPECT_FALSE(TagAttribute(frame, "y").empty()) << svg;
    EXPECT_FALSE(TagAttribute(frame, "width").empty()) << svg;
    EXPECT_FALSE(TagAttribute(frame, "height").empty()) << svg;
  }
  EXPECT_EQ(TagAttribute(frames[0], "x"), TagAttribute(frames[1], "x")) << svg;
  EXPECT_EQ(TagAttribute(frames[0], "y"), TagAttribute(frames[1], "y")) << svg;
  EXPECT_EQ(TagAttribute(frames[0], "width"), TagAttribute(frames[1], "width")) << svg;
  EXPECT_EQ(TagAttribute(frames[0], "height"), TagAttribute(frames[1], "height")) << svg;

  bool windowDiagnostic = false;
  bool rejected = false;
  for (const auto& diagnostic : diagnostics) {
    if (diagnostic.reasonCode == "backdrop-composite" &&
        diagnostic.action == pagx::SVGDiagnosticAction::Approximated &&
        diagnostic.message.find("2 discrete window(s) over 1s at a fixed replacement region") !=
            std::string::npos) {
      windowDiagnostic = true;
    }
    if (diagnostic.action == pagx::SVGDiagnosticAction::Rejected) {
      rejected = true;
    }
  }
  EXPECT_TRUE(windowDiagnostic);
  EXPECT_FALSE(rejected);
}

PAG_TEST(PAGXSVGEffectTest, ClosedBackdropDiscreteVisibilityOneShotFreezesTerminalEvent) {
  auto document = MakeClosedBackdropEffectDocument();
  auto* backdrop = document->layers.front();
  AttachVisibilityTrack(document.get(), backdrop, pagx::LoopMode::Once,
                        pagx::KeyframeInterpolationType::Hold,
                        {{0, true}, {30, false}, {60, true}});
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  pagx::SVGExportOptions options = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty()) << svg;

  auto tracks = CollectSvgOpenTags(svg, "animate", "attributeName=\"visibility\"");
  ASSERT_EQ(tracks.size(), 3u) << svg;
  EXPECT_EQ(TagAttribute(tracks[0], "values"), "visible;hidden") << svg;
  EXPECT_EQ(TagAttribute(tracks[0], "keyTimes"), "0;0.5") << svg;
  EXPECT_EQ(TagAttribute(tracks[1], "values"), "hidden;visible;hidden") << svg;
  EXPECT_EQ(TagAttribute(tracks[1], "keyTimes"), "0;0.5;1") << svg;
  EXPECT_EQ(TagAttribute(tracks[2], "values"), "hidden;visible") << svg;
  EXPECT_EQ(TagAttribute(tracks[2], "keyTimes"), "0;1") << svg;
  for (const auto& track : tracks) {
    EXPECT_EQ(TagAttribute(track, "calcMode"), "discrete") << svg;
    EXPECT_EQ(TagAttribute(track, "dur"), "1s") << svg;
    EXPECT_EQ(TagAttribute(track, "fill"), "freeze") << svg;
    EXPECT_TRUE(TagAttribute(track, "repeatCount").empty()) << svg;
  }
  auto frames = CollectSvgOpenTags(svg, "image", "visibility=\"hidden\"");
  ASSERT_EQ(frames.size(), 3u) << svg;
  const std::string dataPrefix = "data:image/png;base64,";
  for (const auto& frame : frames) {
    const auto href = TagAttribute(frame, "href");
    EXPECT_EQ(href.compare(0, dataPrefix.size(), dataPrefix), 0) << svg;
    EXPECT_EQ(TagAttribute(frame, "width"), TagAttribute(frames[0], "width")) << svg;
    EXPECT_EQ(TagAttribute(frame, "height"), TagAttribute(frames[0], "height")) << svg;
  }

  bool windowDiagnostic = false;
  bool rejected = false;
  for (const auto& diagnostic : diagnostics) {
    if (diagnostic.reasonCode == "backdrop-composite" &&
        diagnostic.action == pagx::SVGDiagnosticAction::Approximated &&
        diagnostic.message.find("3 discrete window(s) over 1s at a fixed replacement region") !=
            std::string::npos) {
      windowDiagnostic = true;
    }
    if (diagnostic.action == pagx::SVGDiagnosticAction::Rejected) {
      rejected = true;
    }
  }
  EXPECT_TRUE(windowDiagnostic);
  EXPECT_FALSE(rejected);
}

PAG_TEST(PAGXSVGEffectTest, ClosedBackdropContinuousVisibilityStillRejected) {
  auto document = MakeClosedBackdropEffectDocument();
  auto* backdrop = document->layers.front();
  AttachVisibilityTrack(document.get(), backdrop, pagx::LoopMode::Loop,
                        pagx::KeyframeInterpolationType::Linear, {{0, true}, {30, false}});
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  pagx::SVGExportOptions options = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  EXPECT_TRUE(svg.empty());
  bool rejected = false;
  for (const auto& diagnostic : diagnostics) {
    rejected = rejected ||
               (diagnostic.reasonCode == "animation-rejected" &&
                diagnostic.action == pagx::SVGDiagnosticAction::Rejected &&
                diagnostic.message.find("cannot be baked without freezing") != std::string::npos);
  }
  EXPECT_TRUE(rejected);
}

PAG_TEST(PAGXSVGEffectTest, ClosedBackdropDiscreteVisibilityEnforcesFrameBudget) {
  auto document = MakeClosedBackdropEffectDocument();
  auto* backdrop = document->layers.front();
  AttachVisibilityTrack(document.get(), backdrop, pagx::LoopMode::Loop,
                        pagx::KeyframeInterpolationType::Hold,
                        {{0, true}, {20, false}, {40, true}});
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  pagx::SVGExportOptions options = {};
  options.budget.maxGeneratedElements = 1;
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  EXPECT_TRUE(svg.empty());
  bool budgetRejected = false;
  for (const auto& diagnostic : diagnostics) {
    budgetRejected = budgetRejected || (diagnostic.reasonCode == "budget-exceeded" &&
                                        diagnostic.action == pagx::SVGDiagnosticAction::Rejected);
  }
  EXPECT_TRUE(budgetRejected);

  auto sampleLimitedDocument = MakeClosedBackdropEffectDocument();
  auto* sampleLimitedBackdrop = sampleLimitedDocument->layers.front();
  AttachVisibilityTrack(sampleLimitedDocument.get(), sampleLimitedBackdrop, pagx::LoopMode::Loop,
                        pagx::KeyframeInterpolationType::Hold,
                        {{0, true}, {20, false}, {40, true}});
  std::vector<pagx::SVGDiagnostic> sampleDiagnostics = {};
  pagx::SVGExportOptions sampleOptions = {};
  sampleOptions.budget.maxTotalSamples = 1;
  sampleOptions.diagnostics = &sampleDiagnostics;
  auto sampleSvg = pagx::SVGExporter::ToSVG(*sampleLimitedDocument, sampleOptions);
  EXPECT_TRUE(sampleSvg.empty());
  bool sampleRejected = false;
  for (const auto& diagnostic : sampleDiagnostics) {
    sampleRejected = sampleRejected || (diagnostic.reasonCode == "budget-exceeded" &&
                                        diagnostic.action == pagx::SVGDiagnosticAction::Rejected);
  }
  EXPECT_TRUE(sampleRejected);
}

PAG_TEST(PAGXSVGEffectTest, SplitAxisBlurFilterRoundTripKeepsIndependentAxisTracks) {
  auto document = MakeEffectTestDocument();
  auto* layer = document->layers.front();
  auto* blur = document->makeNode<pagx::BlurFilter>("blur");
  blur->blurX = 2.0f;
  blur->blurY = 4.0f;
  layer->filters = {blur};
  AttachIndependentBlurTracks(document.get(), layer, blur->id);
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  pagx::SVGExportOptions options = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty()) << svg;
  ExpectSplitBlurKernels(svg, diagnostics);

  auto imported = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(imported, nullptr);
  auto filters = CollectImportedFilters(imported.get());
  ASSERT_EQ(filters.size(), 1u);
  ASSERT_EQ(filters[0]->nodeType(), pagx::NodeType::BlurFilter);
  auto* importedBlur = static_cast<pagx::BlurFilter*>(filters[0]);
  EXPECT_FLOAT_EQ(importedBlur->blurX, 2.0f);
  EXPECT_FLOAT_EQ(importedBlur->blurY, 4.0f);
  ExpectImportedBlurAxes(imported.get(), importedBlur);
}

PAG_TEST(PAGXSVGEffectTest, SplitAxisShadowFilterRoundTripKeepsIndependentAxisTracks) {
  auto document = MakeEffectTestDocument();
  auto* layer = document->layers.front();
  auto* shadow = document->makeNode<pagx::DropShadowFilter>("shadow");
  shadow->offsetX = 4.0f;
  shadow->offsetY = 4.0f;
  shadow->blurX = 2.0f;
  shadow->blurY = 4.0f;
  shadow->color = {0, 0, 1, 1};
  layer->filters = {shadow};
  AttachIndependentBlurTracks(document.get(), layer, shadow->id);
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  pagx::SVGExportOptions options = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty()) << svg;
  ExpectSplitBlurKernels(svg, diagnostics);

  auto imported = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(imported, nullptr);
  auto filters = CollectImportedFilters(imported.get());
  ASSERT_EQ(filters.size(), 1u);
  ASSERT_EQ(filters[0]->nodeType(), pagx::NodeType::DropShadowFilter);
  auto* importedShadow = static_cast<pagx::DropShadowFilter*>(filters[0]);
  EXPECT_FLOAT_EQ(importedShadow->offsetX, 4.0f);
  EXPECT_FLOAT_EQ(importedShadow->offsetY, 4.0f);
  EXPECT_FLOAT_EQ(importedShadow->blurX, 2.0f);
  EXPECT_FLOAT_EQ(importedShadow->blurY, 4.0f);
  ExpectImportedBlurAxes(imported.get(), importedShadow);
}

PAG_TEST(PAGXSVGEffectTest, ShadowFilterIndependentFloodOpacityRoundTripPreservesAlphaKeys) {
  auto document = MakeEffectTestDocument();
  auto* layer = document->layers.front();
  auto* shadow = document->makeNode<pagx::DropShadowFilter>("shadow");
  shadow->offsetX = 4.0f;
  shadow->offsetY = 4.0f;
  shadow->blurX = 0.0f;
  shadow->blurY = 0.0f;
  shadow->color = {1, 0, 0, 0.25f};
  layer->filters = {shadow};
  auto* animation = MakeEffectAnimation(document.get(), 60, pagx::LoopMode::Once);
  auto* object = MakeEffectAnimationObject(document.get(), animation, shadow->id);
  auto* colorChannel = MakeEffectChannel<pagx::Color>(document.get(), object, "color");
  colorChannel->keyframes.push_back(
      {0, pagx::Color{1, 0, 0, 0.25f}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  colorChannel->keyframes.push_back(
      {15, pagx::Color{1, 0, 0, 0.75f}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  colorChannel->keyframes.push_back(
      {60, pagx::Color{1, 0, 0, 0.5f}, pagx::KeyframeInterpolationType::Linear, {}, {}});
  AttachEffectTimeline(layer, animation->id);

  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  pagx::SVGExportOptions options = {};
  options.diagnostics = &diagnostics;
  auto svg = pagx::SVGExporter::ToSVG(*document, options);
  ASSERT_FALSE(svg.empty()) << svg;
  EXPECT_NE(svg.find("<feFlood"), std::string::npos) << svg;
  EXPECT_NE(svg.find("attributeName=\"flood-opacity\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("values=\"0.25;0.75;0.5\""), std::string::npos) << svg;
  EXPECT_NE(svg.find("to=\"#FF0000\""), std::string::npos) << svg;

  auto imported = pagx::SVGImporter::ParseString(svg);
  ASSERT_NE(imported, nullptr);
  auto filters = CollectImportedFilters(imported.get());
  ASSERT_EQ(filters.size(), 1u);
  ASSERT_EQ(filters[0]->nodeType(), pagx::NodeType::DropShadowFilter);
  auto* importedShadow = static_cast<pagx::DropShadowFilter*>(filters[0]);
  EXPECT_FLOAT_EQ(importedShadow->color.red, 1.0f);
  EXPECT_FLOAT_EQ(importedShadow->color.green, 0.0f);
  EXPECT_FLOAT_EQ(importedShadow->color.blue, 0.0f);
  EXPECT_NEAR(importedShadow->color.alpha, 0.25f, 1e-4f);
  ASSERT_FALSE(importedShadow->id.empty());
  auto channels = CollectChannelsForTarget(imported.get(), importedShadow->id);
  ASSERT_EQ(channels.size(), 1u);
  ASSERT_EQ(channels.front()->name, "color");
  ASSERT_EQ(channels.front()->valueType(), pagx::ChannelValueType::Color);
  auto* importedColor = static_cast<pagx::TypedChannel<pagx::Color>*>(channels.front());
  ASSERT_EQ(importedColor->keyframes.size(), 3u);
  EXPECT_EQ(importedColor->keyframes[0].time, 0);
  EXPECT_EQ(importedColor->keyframes[1].time, 15);
  EXPECT_EQ(importedColor->keyframes[2].time, 60);
  EXPECT_FLOAT_EQ(importedColor->keyframes[0].value.red, 1.0f);
  EXPECT_FLOAT_EQ(importedColor->keyframes[0].value.green, 0.0f);
  EXPECT_FLOAT_EQ(importedColor->keyframes[0].value.blue, 0.0f);
  EXPECT_FLOAT_EQ(importedColor->keyframes[0].value.alpha, 0.25f);
  EXPECT_FLOAT_EQ(importedColor->keyframes[1].value.alpha, 0.75f);
  EXPECT_FLOAT_EQ(importedColor->keyframes[2].value.alpha, 0.5f);
  EXPECT_EQ(importedColor->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Linear);
  EXPECT_EQ(importedColor->keyframes[1].interpolation, pagx::KeyframeInterpolationType::Linear);
}

PAG_TEST(PAGXSVGEffectTest, SplitAxisBlurFromZeroFixtureKeepsYSetStep) {
  auto imported = pagx::SVGImporter::Parse(
      ProjectPath::Absolute("resources/svg/animation/split_axis_blur_from_zero.svg"));
  ASSERT_NE(imported, nullptr);
  auto filters = CollectImportedFilters(imported.get());
  ASSERT_EQ(filters.size(), 1u);
  ASSERT_EQ(filters[0]->nodeType(), pagx::NodeType::BlurFilter);
  auto* blur = static_cast<pagx::BlurFilter*>(filters[0]);
  EXPECT_FLOAT_EQ(blur->blurX, 0.0f);
  EXPECT_FLOAT_EQ(blur->blurY, 0.0f);
  ASSERT_FALSE(blur->id.empty());

  auto xChannels = FindFloatChannelsForTarget(imported.get(), blur->id, "blurX");
  auto yChannels = FindFloatChannelsForTarget(imported.get(), blur->id, "blurY");
  ASSERT_EQ(xChannels.size(), 1u);
  ASSERT_EQ(yChannels.size(), 1u);
  auto* xChannel = xChannels.front();
  auto* yChannel = yChannels.front();
  ASSERT_EQ(xChannel->keyframes.size(), 2u);
  EXPECT_EQ(xChannel->keyframes[0].time, 0);
  EXPECT_FLOAT_EQ(xChannel->keyframes[0].value, 0.0f);
  EXPECT_EQ(xChannel->keyframes[1].time, 60);
  EXPECT_FLOAT_EQ(xChannel->keyframes[1].value, 8.0f);
  EXPECT_EQ(xChannel->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Linear);
  EXPECT_FLOAT_EQ(std::get<float>(xChannel->evaluateAt(0)), 0.0f);
  EXPECT_FLOAT_EQ(std::get<float>(xChannel->evaluateAt(30)), 4.0f);
  EXPECT_FLOAT_EQ(std::get<float>(xChannel->evaluateAt(60)), 8.0f);

  ASSERT_EQ(yChannel->keyframes.size(), 2u);
  EXPECT_EQ(yChannel->keyframes[0].time, 0);
  EXPECT_FLOAT_EQ(yChannel->keyframes[0].value, 0.0f);
  EXPECT_EQ(yChannel->keyframes[1].time, 30);
  EXPECT_FLOAT_EQ(yChannel->keyframes[1].value, 6.0f);
  EXPECT_EQ(yChannel->keyframes[0].interpolation, pagx::KeyframeInterpolationType::Hold);
  EXPECT_EQ(yChannel->keyframes[1].interpolation, pagx::KeyframeInterpolationType::Hold);
  EXPECT_FLOAT_EQ(std::get<float>(yChannel->evaluateAt(0)), 0.0f);
  EXPECT_FLOAT_EQ(std::get<float>(yChannel->evaluateAt(15)), 0.0f);
  EXPECT_FLOAT_EQ(std::get<float>(yChannel->evaluateAt(30)), 6.0f);
  EXPECT_FLOAT_EQ(std::get<float>(yChannel->evaluateAt(60)), 6.0f);
}

}  // namespace pag
