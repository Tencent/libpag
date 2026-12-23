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
#include <vector>
#include "pagx/PAGXDocument.h"
#include "pagx/SVGExporter.h"
#include "pagx/nodes/Animation.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/Channel.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/Fill.h"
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
  EXPECT_NE(staticSvg.find("<image"), std::string::npos) << staticSvg;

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

}  // namespace pag
