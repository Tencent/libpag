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

#include <limits>
#include "pagx/PAGXDocument.h"
#include "pagx/nodes/BlendFilter.h"
#include "pagx/nodes/BlurFilter.h"
#include "pagx/nodes/DropShadowFilter.h"
#include "pagx/nodes/DropShadowStyle.h"
#include "pagx/nodes/InnerShadowFilter.h"
#include "pagx/nodes/InnerShadowStyle.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/NoiseStyle.h"
#include "pagx/svg/SVGEffectEmitter.h"
#include "pagx/xml/XMLBuilder.h"
#include "tgfx/layers/Layer.h"
#include "tgfx/layers/filters/BlendFilter.h"
#include "tgfx/layers/filters/BlurFilter.h"
#include "tgfx/layers/filters/DropShadowFilter.h"
#include "tgfx/layers/filters/InnerShadowFilter.h"
#include "tgfx/layers/filters/NoiseFilter.h"
#include "tgfx/layers/layerstyles/DropShadowStyle.h"
#include "tgfx/layers/layerstyles/InnerShadowStyle.h"
#include "tgfx/layers/layerstyles/NoiseStyle.h"
#include "utils/TestUtils.h"

namespace pag {

static std::shared_ptr<pagx::SVGFrameSnapshot> MakeEffectTestFrame(pagx::PAGXDocument* document) {
  auto frame = std::make_shared<pagx::SVGFrameSnapshot>();
  frame->root = tgfx::Layer::Make();
  auto instance = std::make_unique<pagx::SVGExportInstance>();
  instance->contextDoc = document;
  instance->instancePath = "root";
  frame->instances.push_back(std::move(instance));
  pagx::SVGInstanceLayerSnapshot layer = {};
  layer.contextDoc = document;
  layer.instancePath = "root";
  layer.layerPath = "root/layer[0]";
  layer.runtimeLayer = frame->root;
  frame->layers.push_back(std::move(layer));
  return frame;
}

static void AddEffectTestFilter(pagx::SVGFrameSnapshot* frame, const pagx::Node* node,
                                std::shared_ptr<tgfx::LayerFilter> filter) {
  frame->instances.front()->actors.effectSources[filter.get()] = node;
  frame->layers.front().filters.push_back(std::move(filter));
}

static void AddEffectTestStyle(pagx::SVGFrameSnapshot* frame, const pagx::Node* node,
                               std::shared_ptr<tgfx::LayerStyle> style) {
  frame->instances.front()->actors.effectSources[style.get()] = node;
  frame->layers.front().styles.push_back(std::move(style));
}

static pagx::SVGEffectNativeContext EffectTestContext() {
  pagx::SVGEffectNativeContext context = {};
  context.scope = "root/layer[0]";
  context.sourceInputId = "source-content";
  context.fullTimeBounds = tgfx::Rect::MakeWH(40, 30);
  context.inputs.fullTimeComplete = true;
  context.inputs.viewportImages = true;
  context.inputs.sourcePixelGrid = true;
  context.inputs.noDownsampling = true;
  context.inputs.contentId = "source-content";
  context.inputs.contourId = "source-contour";
  context.inputs.ownGeometryId = "source-geometry";
  context.inputs.contentWithoutChildEffectsId = "source-without-child-effects";
  context.inputs.contourWithoutChildEffectsId = "source-contour-without-child-effects";
  return context;
}

static const pagx::KeyValue* EffectTestParameter(const pagx::SVGEffectSnapshot& effect,
                                                 const std::string& name) {
  for (const auto& parameter : effect.parameters)
    if (parameter.first == name) return &parameter.second;
  return nullptr;
}

PAG_TEST(PAGXSVGEffectTest, CapturesEachActualConsumerInsteadOfAuthorValues) {
  auto document = pagx::PAGXDocument::Make(40, 30);
  auto* author = document->makeNode<pagx::BlurFilter>("shared-blur");
  author->blurX = 99;
  auto frame = MakeEffectTestFrame(document.get());
  auto first = tgfx::BlurFilter::Make(1, 2);
  auto second = tgfx::BlurFilter::Make(3, 4, tgfx::TileMode::Clamp);
  AddEffectTestFilter(frame.get(), author, first);
  AddEffectTestFilter(frame.get(), author, second);
  auto budget = std::make_shared<pagx::SVGExportBudget>(pagx::SVGBudget{});
  ASSERT_TRUE(pagx::CaptureSVGEffectSnapshots(frame.get(), budget, nullptr));
  const auto& effects = frame->layers.front().filterSnapshots;
  ASSERT_EQ(effects.size(), 2u);
  EXPECT_EQ(effects[0].source, author);
  EXPECT_EQ(effects[0].runtimeEndpoint, first.get());
  EXPECT_EQ(effects[1].runtimeEndpoint, second.get());
  ASSERT_NE(EffectTestParameter(effects[0], "blurX"), nullptr);
  EXPECT_EQ(std::get<float>(*EffectTestParameter(effects[0], "blurX")), 1);
  EXPECT_EQ(std::get<float>(*EffectTestParameter(effects[1], "blurX")), 3);
  EXPECT_EQ(effects[1].tileMode, tgfx::TileMode::Clamp);
  EXPECT_EQ(author->blurX, 99);
}

PAG_TEST(PAGXSVGEffectTest, NoiseSubtypeUsesActualFactoryEvidence) {
  auto document = pagx::PAGXDocument::Make(40, 30);
  auto* author = document->makeNode<pagx::NoiseFilter>("noise");
  auto frame = MakeEffectTestFrame(document.get());
  auto actual = tgfx::NoiseFilter::MakeDuo(2, 1, {1, 0, 0, 1}, {0, 0, 1, 1});
  AddEffectTestFilter(frame.get(), author, actual);
  frame->instances.front()->actors.noiseKinds[actual.get()] = pagx::RuntimeNoiseKind::Duo;
  auto budget = std::make_shared<pagx::SVGExportBudget>(pagx::SVGBudget{});
  ASSERT_TRUE(pagx::CaptureSVGEffectSnapshots(frame.get(), budget, nullptr));
  const auto& effect = frame->layers.front().filterSnapshots.front();
  EXPECT_EQ(std::get<int>(*EffectTestParameter(effect, "mode")), 1);
  EXPECT_NE(EffectTestParameter(effect, "firstColor"), nullptr);
  EXPECT_NE(EffectTestParameter(effect, "secondColor"), nullptr);
  EXPECT_EQ(EffectTestParameter(effect, "color"), nullptr);
  frame->instances.front()->actors.noiseKinds.clear();
  auto failedBudget = std::make_shared<pagx::SVGExportBudget>(pagx::SVGBudget{});
  EXPECT_FALSE(pagx::CaptureSVGEffectSnapshots(frame.get(), failedBudget, nullptr));
  EXPECT_TRUE(failedBudget->failed());
}

PAG_TEST(PAGXSVGEffectTest, NonzeroGaussianUsesFiniteSourceKernelNotPrimitiveName) {
  auto document = pagx::PAGXDocument::Make(40, 30);
  auto* author = document->makeNode<pagx::BlurFilter>("blur");
  auto frame = MakeEffectTestFrame(document.get());
  AddEffectTestFilter(frame.get(), author, tgfx::BlurFilter::Make(1, 2));
  auto budget = std::make_shared<pagx::SVGExportBudget>(pagx::SVGBudget{});
  ASSERT_TRUE(pagx::CaptureSVGEffectSnapshots(frame.get(), budget, nullptr));
  auto context = EffectTestContext();
  auto plan = pagx::BuildSVGNativeFilterPlan(frame->layers.front(), context, budget);
  EXPECT_EQ(plan.capability, pagx::SVGCapabilityClass::Generated);
  ASSERT_EQ(plan.primitives.size(), 2u);
  EXPECT_EQ(plan.primitives[0].tag, "feConvolveMatrix");
  EXPECT_EQ(plan.primitives[1].tag, "feConvolveMatrix");
  EXPECT_FALSE(plan.noOp);
  EXPECT_LE(plan.maxChannelResidual, 1.0 / 255);
  context.inputs.noDownsampling = false;
  auto rejected = pagx::BuildSVGNativeFilterPlan(frame->layers.front(), context, budget);
  EXPECT_EQ(rejected.capability, pagx::SVGCapabilityClass::Baked);
}

PAG_TEST(PAGXSVGEffectTest, OrderedBlurShadowInnerGraphKeepsCompletePreviousOutput) {
  auto document = pagx::PAGXDocument::Make(40, 30);
  auto frame = MakeEffectTestFrame(document.get());
  AddEffectTestFilter(frame.get(), document->makeNode<pagx::BlurFilter>(),
                      tgfx::BlurFilter::Make(1, 1));
  AddEffectTestFilter(frame.get(), document->makeNode<pagx::DropShadowFilter>(),
                      tgfx::DropShadowFilter::Make(4, -2, 1, 1, {0, 0, 1, 1}, false));
  AddEffectTestFilter(frame.get(), document->makeNode<pagx::InnerShadowFilter>(),
                      tgfx::InnerShadowFilter::Make(-2, 2, 1, 1, {1, 0, 0, 1}, false));
  auto budget = std::make_shared<pagx::SVGExportBudget>(pagx::SVGBudget{});
  ASSERT_TRUE(pagx::CaptureSVGEffectSnapshots(frame.get(), budget, nullptr));
  auto context = EffectTestContext();
  context.previousOutputOffset = {10, 20};
  auto plan = pagx::BuildSVGNativeFilterPlan(frame->layers.front(), context, budget);
  EXPECT_EQ(plan.capability, pagx::SVGCapabilityClass::Generated);
  EXPECT_EQ(plan.inputBounds.left, 10);
  EXPECT_EQ(plan.inputBounds.top, 20);
  EXPECT_LT(plan.outputBounds.left, plan.inputBounds.left);
  EXPECT_GT(plan.outputBounds.right, plan.inputBounds.right);
  pagx::XMLBuilder defs;
  ASSERT_TRUE(pagx::EmitSVGNativeEffectPlan(defs, plan, {}, nullptr, budget));
  auto xml = defs.release();
  EXPECT_NE(xml.find("operator=\"out\""), std::string::npos);
  EXPECT_NE(xml.find("operator=\"in\""), std::string::npos);
  EXPECT_NE(xml.find("operator=\"arithmetic\""), std::string::npos);
  EXPECT_EQ(xml.find("feMorphology"), std::string::npos);
  EXPECT_EQ(xml.find("feTurbulence"), std::string::npos);
}

PAG_TEST(PAGXSVGEffectTest, StylesKeepIndependentInputsAndRealBelowAboveOrder) {
  auto document = pagx::PAGXDocument::Make(40, 30);
  auto frame = MakeEffectTestFrame(document.get());
  auto drop = tgfx::DropShadowStyle::Make(2, 2, 1, 1, {0, 0, 1, 1}, false);
  drop->setExcludeChildEffects(true);
  AddEffectTestStyle(frame.get(), document->makeNode<pagx::DropShadowStyle>(), drop);
  AddEffectTestStyle(frame.get(), document->makeNode<pagx::InnerShadowStyle>(),
                     tgfx::InnerShadowStyle::Make(2, 2, 1, 1, {1, 0, 0, 1}));
  auto budget = std::make_shared<pagx::SVGExportBudget>(pagx::SVGBudget{});
  ASSERT_TRUE(pagx::CaptureSVGEffectSnapshots(frame.get(), budget, nullptr));
  EXPECT_FALSE(frame->layers.front().styleSnapshots[0].above);
  EXPECT_TRUE(frame->layers.front().styleSnapshots[1].above);
  auto context = EffectTestContext();
  auto plan = pagx::BuildSVGNativeStylePlan(frame->layers.front(), 0, context, budget);
  EXPECT_EQ(plan.capability, pagx::SVGCapabilityClass::Generated);
  EXPECT_FALSE(plan.replacesSource);
  pagx::XMLBuilder defs;
  ASSERT_TRUE(pagx::EmitSVGNativeEffectPlan(defs, plan, {}, nullptr, budget));
  auto xml = defs.release();
  EXPECT_NE(xml.find("#source-without-child-effects"), std::string::npos);
  EXPECT_NE(xml.find("#source-contour-without-child-effects"), std::string::npos);
}

PAG_TEST(PAGXSVGEffectTest, ActiveNoiseAndUnprovedSpreadRequireCompleteComposite) {
  auto document = pagx::PAGXDocument::Make(40, 30);
  auto frame = MakeEffectTestFrame(document.get());
  auto shadow = tgfx::DropShadowStyle::Make(2, 2, 1, 1, {0, 0, 1, 1});
  shadow->setSpread(2);
  AddEffectTestStyle(frame.get(), document->makeNode<pagx::DropShadowStyle>(), shadow);
  AddEffectTestStyle(frame.get(), document->makeNode<pagx::NoiseStyle>(),
                     tgfx::NoiseStyle::MakeMono(2, 1, {0, 0, 0, 1}, 1));
  auto budget = std::make_shared<pagx::SVGExportBudget>(pagx::SVGBudget{});
  ASSERT_TRUE(pagx::CaptureSVGEffectSnapshots(frame.get(), budget, nullptr));
  auto context = EffectTestContext();
  EXPECT_EQ(pagx::BuildSVGNativeStylePlan(frame->layers.front(), 0, context, budget).capability,
            pagx::SVGCapabilityClass::Baked);
  EXPECT_EQ(pagx::BuildSVGNativeStylePlan(frame->layers.front(), 1, context, budget).capability,
            pagx::SVGCapabilityClass::Baked);
}

PAG_TEST(PAGXSVGEffectTest, NonzeroSpreadUsesOnlyCertifiedSourceCoverage) {
  auto document = pagx::PAGXDocument::Make(40, 30);
  auto frame = MakeEffectTestFrame(document.get());
  auto shadow = tgfx::DropShadowStyle::Make(2, 2, 0, 0, {0, 0, 1, 1});
  shadow->setSpread(2);
  AddEffectTestStyle(frame.get(), document->makeNode<pagx::DropShadowStyle>(), shadow);
  auto budget = std::make_shared<pagx::SVGExportBudget>(pagx::SVGBudget{});
  ASSERT_TRUE(pagx::CaptureSVGEffectSnapshots(frame.get(), budget, nullptr));
  auto context = EffectTestContext();
  context.inputs.spreadEquivalent = true;
  context.inputs.spreadEndpoint = shadow.get();
  context.inputs.spreadId = "source-spread";
  context.inputs.spreadBounds = tgfx::Rect::MakeLTRB(-2, -2, 42, 32);
  auto plan = pagx::BuildSVGNativeStylePlan(frame->layers.front(), 0, context, budget);
  EXPECT_EQ(plan.capability, pagx::SVGCapabilityClass::Generated);
  EXPECT_GT(plan.outputBounds.right, context.fullTimeBounds.right);
  pagx::XMLBuilder defs;
  ASSERT_TRUE(pagx::EmitSVGNativeEffectPlan(defs, plan, {}, nullptr, budget));
  auto xml = defs.release();
  EXPECT_NE(xml.find("#source-spread"), std::string::npos);
  EXPECT_EQ(xml.find("feMorphology"), std::string::npos);
  context.inputs.spreadEndpoint = nullptr;
  EXPECT_EQ(pagx::BuildSVGNativeStylePlan(frame->layers.front(), 0, context, budget).capability,
            pagx::SVGCapabilityClass::Baked);
}

PAG_TEST(PAGXSVGEffectTest, BlendFilterKeepsConstantSourceAndMasksByInputAlpha) {
  auto document = pagx::PAGXDocument::Make(40, 30);
  auto frame = MakeEffectTestFrame(document.get());
  AddEffectTestFilter(frame.get(), document->makeNode<pagx::BlendFilter>(),
                      tgfx::BlendFilter::Make({1, 0, 0, 1}, tgfx::BlendMode::Multiply));
  auto budget = std::make_shared<pagx::SVGExportBudget>(pagx::SVGBudget{});
  ASSERT_TRUE(pagx::CaptureSVGEffectSnapshots(frame.get(), budget, nullptr));
  auto context = EffectTestContext();
  auto plan = pagx::BuildSVGNativeFilterPlan(frame->layers.front(), context, budget);
  EXPECT_EQ(plan.capability, pagx::SVGCapabilityClass::Native);
  ASSERT_EQ(plan.primitives.size(), 4u);
  EXPECT_EQ(plan.primitives[0].tag, "feFlood");
  EXPECT_EQ(plan.primitives[1].tag, "feBlend");
  EXPECT_EQ(plan.primitives[2].tag, "feColorMatrix");
  EXPECT_EQ(plan.primitives[3].tag, "feComposite");
  pagx::XMLBuilder defs;
  ASSERT_TRUE(pagx::EmitSVGNativeEffectPlan(defs, plan, {}, nullptr, budget));
  auto xml = defs.release();
  EXPECT_NE(xml.find("mode=\"multiply\""), std::string::npos);
  EXPECT_NE(xml.find("operator=\"in\""), std::string::npos);
  EXPECT_LE(plan.maxChannelResidual, 1.0 / 255);
}

PAG_TEST(PAGXSVGEffectTest, PlusBlendFilterNeverFallsBackToNormal) {
  auto document = pagx::PAGXDocument::Make(40, 30);
  auto frame = MakeEffectTestFrame(document.get());
  AddEffectTestFilter(frame.get(), document->makeNode<pagx::BlendFilter>(),
                      tgfx::BlendFilter::Make({1, 1, 1, 1}, tgfx::BlendMode::PlusLighter));
  auto budget = std::make_shared<pagx::SVGExportBudget>(pagx::SVGBudget{});
  ASSERT_TRUE(pagx::CaptureSVGEffectSnapshots(frame.get(), budget, nullptr));
  auto plan = pagx::BuildSVGNativeFilterPlan(frame->layers.front(), EffectTestContext(), budget);
  EXPECT_EQ(plan.capability, pagx::SVGCapabilityClass::Baked);
  EXPECT_TRUE(plan.primitives.empty());
  EXPECT_NE(plan.reason.find("feBlend"), std::string::npos);
}

PAG_TEST(PAGXSVGEffectTest, InvalidCoverageAndMissingTracksNeverEmitNativeSuccess) {
  auto document = pagx::PAGXDocument::Make(40, 30);
  auto frame = MakeEffectTestFrame(document.get());
  AddEffectTestFilter(frame.get(), document->makeNode<pagx::BlurFilter>(),
                      tgfx::BlurFilter::Make(1, 1));
  auto budget = std::make_shared<pagx::SVGExportBudget>(pagx::SVGBudget{});
  ASSERT_TRUE(pagx::CaptureSVGEffectSnapshots(frame.get(), budget, nullptr));
  auto context = EffectTestContext();
  context.fullTimeBounds.right = std::numeric_limits<float>::infinity();
  EXPECT_EQ(pagx::BuildSVGNativeFilterPlan(frame->layers.front(), context, budget).capability,
            pagx::SVGCapabilityClass::Baked);
  context = EffectTestContext();
  auto plan = pagx::BuildSVGNativeFilterPlan(frame->layers.front(), context, budget);
  pagx::SVGEffectAttributeBinding binding = {};
  binding.targetId = plan.primitives.front().id;
  binding.attribute = "kernelMatrix";
  plan.bindings.push_back(std::move(binding));
  pagx::XMLBuilder defs;
  EXPECT_FALSE(pagx::EmitSVGNativeEffectPlan(defs, plan, {}, nullptr, budget));
  EXPECT_TRUE(budget->failed());
  EXPECT_TRUE(defs.release().empty());
}

}  // namespace pag
