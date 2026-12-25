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

#include "pagx/PAGXDocument.h"
#include "pagx/SVGExporter.h"
#include "pagx/TextLayout.h"
#include "pagx/nodes/AnimationObject.h"
#include "pagx/nodes/AnimationTimeline.h"
#include "pagx/nodes/ColorStop.h"
#include "pagx/nodes/Fill.h"
#include "pagx/nodes/Font.h"
#include "pagx/nodes/Group.h"
#include "pagx/nodes/LinearGradient.h"
#include "pagx/nodes/NoiseFilter.h"
#include "pagx/nodes/Path.h"
#include "pagx/nodes/Polystar.h"
#include "pagx/nodes/Rectangle.h"
#include "pagx/nodes/Repeater.h"
#include "pagx/nodes/SolidColor.h"
#include "pagx/nodes/StateMachine.h"
#include "pagx/nodes/Text.h"
#include "pagx/runtime/AnimationEvaluator.h"
#include "pagx/svg/SVGDocumentSceneRuntime.h"
#include "pagx/svg/SVGPathParser.h"
#include "tgfx/layers/VectorLayer.h"
#include "tgfx/layers/vectors/FillStyle.h"
#include "tgfx/layers/vectors/Rectangle.h"
#include "tgfx/layers/vectors/SolidColor.h"
#include "tgfx/layers/vectors/VectorGroup.h"
#include "utils/TestUtils.h"

namespace pag {
namespace {

pagx::Layer* MakeSessionLayer(pagx::PAGXDocument* document, const std::string& id) {
  auto* layer = document->makeNode<pagx::Layer>(id);
  auto* rectangle = document->makeNode<pagx::Rectangle>(id + "Shape");
  rectangle->size = {20, 20};
  auto* color = document->makeNode<pagx::SolidColor>(id + "Color");
  color->color = {1, 0, 0, 1};
  auto* fill = document->makeNode<pagx::Fill>(id + "Fill");
  fill->color = color;
  layer->contents = {rectangle, fill};
  return layer;
}

pagx::Animation* MakeSessionAnimation(pagx::PAGXDocument* document, const std::string& id,
                                      const std::string& target, const std::string& name,
                                      float first, float last) {
  auto* animation = document->makeNode<pagx::Animation>(id);
  animation->duration = 10;
  animation->frameRate = 10;
  animation->loop = pagx::LoopMode::Once;
  auto* object = document->makeNode<pagx::AnimationObject>();
  object->target = target;
  auto* channel = document->makeNode<pagx::TypedChannel<float>>();
  channel->name = name;
  channel->keyframes = {{0, first, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {10, last, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  object->channels.push_back(channel);
  animation->objects.push_back(object);
  return animation;
}

void AddSessionTimeline(pagx::Layer* slot, const std::string& id, int64_t offset = 0,
                        bool playing = true) {
  auto timeline = std::make_unique<pagx::AnimationTimeline>();
  timeline->animationId = id;
  timeline->evaluationOffset = offset;
  timeline->playing = playing;
  slot->timelines.push_back(std::move(timeline));
}

std::string SessionSlotPath(size_t ordinal) {
  return "root/layer[" + std::to_string(ordinal) + "]/composition";
}

}  // namespace

PAGX_TEST(PAGXSVGSessionTest, ReusedCompositionHasIndependentActorsAndOffsets) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* content = MakeSessionLayer(document.get(), "content");
  auto* composition = document->makeNode<pagx::Composition>("composition");
  composition->layers = {content};
  auto* animation = MakeSessionAnimation(document.get(), "move", "content", "x", 0, 100);
  composition->animations = {animation};
  for (size_t i = 0; i < 2; i++) {
    auto* slot = document->makeNode<pagx::Layer>("slot" + std::to_string(i));
    slot->composition = composition;
    AddSessionTimeline(slot, "move", i == 0 ? 0 : 5);
    document->layers.push_back(slot);
  }
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(500000);
  ASSERT_NE(frame, nullptr);
  auto* first = frame->LookupLayer(SessionSlotPath(0), content);
  auto* second = frame->LookupLayer(SessionSlotPath(1), content);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  EXPECT_NE(first->runtimeLayer, second->runtimeLayer);
  EXPECT_FLOAT_EQ(first->runtimeLayer->position().x, 50);
  EXPECT_FLOAT_EQ(second->runtimeLayer->position().x, 0);
  EXPECT_EQ(first->parentLayer, 0u);
  EXPECT_EQ(second->parentLayer, 2u);
  EXPECT_EQ(content->x, 0);
}

PAGX_TEST(PAGXSVGSessionTest, AnonymousRepeatedLayerRetainsEachActualSlot) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "");
  document->layers = {layer, layer};
  document->applyLayout();
  pagx::SVGExportOptions options = {};
  options.exportAnimation = false;
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get(), options);
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(0);
  ASSERT_NE(frame, nullptr);
  auto* first = frame->LookupLayer("root/layer[0]");
  auto* second = frame->LookupLayer("root/layer[1]");
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  EXPECT_NE(first->runtimeLayer, second->runtimeLayer);
  EXPECT_EQ(first->copyOrdinal, 0u);
  EXPECT_EQ(second->copyOrdinal, 1u);
  EXPECT_FALSE(first->isBindingTarget);
  EXPECT_TRUE(second->isBindingTarget);
  EXPECT_EQ(frame->root->children().size(), 2u);
  EXPECT_EQ(first->runtimeLayer->parent(), frame->root.get());
  EXPECT_EQ(second->runtimeLayer->parent(), frame->root.get());
}

// Plan 4.4: root selection does not inherit a timeline from an unrelated ordinary Layer; the
// timeline that owns the animated target is still honored.
PAGX_TEST(PAGXSVGSessionTest, RootAnimationIgnoresUnrelatedLayerTimeline) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  auto* other = MakeSessionLayer(document.get(), "other");
  document->layers = {layer, other};
  auto* animation = MakeSessionAnimation(document.get(), "move", "layer", "x", 0, 100);
  document->animations = {animation};
  AddSessionTimeline(other, "move", 5, true);
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(500000);
  ASSERT_NE(frame, nullptr);
  auto* snapshot = frame->LookupLayer("root/layer[0]");
  ASSERT_NE(snapshot, nullptr);
  // The authored start at 0.5s is frame 5; the unrelated layer's +5 frame offset would land on 100.
  EXPECT_FLOAT_EQ(snapshot->runtimeLayer->position().x, 50);
}

PAGX_TEST(PAGXSVGSessionTest, RepeatedLayerAnimationOnlyDrivesSourceLastBinding) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  document->layers = {layer, layer};
  auto* animation = MakeSessionAnimation(document.get(), "move", "layer", "x", 0, 100);
  document->animations = {animation};
  document->applyLayout();
  auto sourceActors = pagx::LayerBuilder::BuildForRuntime(document.get());
  ASSERT_NE(sourceActors.root, nullptr);
  ASSERT_TRUE(pagx::ApplyAnimationToBinding(animation, &sourceActors.binding, document.get(),
                                            500000, 0, 1));
  ASSERT_EQ(sourceActors.root->children().size(), 2u);
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(500000);
  ASSERT_NE(frame, nullptr);
  auto* first = frame->LookupLayer("root/layer[0]");
  auto* second = frame->LookupLayer("root/layer[1]");
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  EXPECT_FLOAT_EQ(first->runtimeLayer->position().x,
                  sourceActors.root->children()[0]->position().x);
  EXPECT_FLOAT_EQ(second->runtimeLayer->position().x,
                  sourceActors.root->children()[1]->position().x);
  EXPECT_FLOAT_EQ(first->runtimeLayer->position().x, 0);
  EXPECT_FLOAT_EQ(second->runtimeLayer->position().x, 50);
  auto* bindings = session->animationPlan()->BindingsFor("root", layer);
  ASSERT_NE(bindings, nullptr);
  ASSERT_EQ(bindings->size(), 1u);
  EXPECT_EQ(bindings->front().targetLayerCopy, 1u);
  EXPECT_EQ(frame->LookupLayer("root", layer), second);
}

PAGX_TEST(PAGXSVGSessionTest, RepeatedLayerGroupOnlyDrivesTheActualLastEndpoint) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  auto* group = document->makeNode<pagx::Group>("group");
  group->elements = layer->contents;
  layer->contents = {group};
  document->layers = {layer, layer};
  auto* animation = MakeSessionAnimation(document.get(), "fade", "group", "alpha", 0, 1);
  document->animations = {animation};
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(500000);
  ASSERT_NE(frame, nullptr);
  auto* first = frame->LookupLayer("root/layer[0]");
  auto* second = frame->LookupLayer("root/layer[1]");
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  auto firstVector = std::dynamic_pointer_cast<tgfx::VectorLayer>(first->runtimeLayer);
  auto secondVector = std::dynamic_pointer_cast<tgfx::VectorLayer>(second->runtimeLayer);
  ASSERT_NE(firstVector, nullptr);
  ASSERT_NE(secondVector, nullptr);
  ASSERT_FALSE(firstVector->contents().empty());
  ASSERT_FALSE(secondVector->contents().empty());
  auto firstGroup = std::dynamic_pointer_cast<tgfx::VectorGroup>(firstVector->contents().front());
  auto secondGroup = std::dynamic_pointer_cast<tgfx::VectorGroup>(secondVector->contents().front());
  ASSERT_NE(firstGroup, nullptr);
  ASSERT_NE(secondGroup, nullptr);
  EXPECT_FLOAT_EQ(firstGroup->alpha(), 1.0f);
  EXPECT_FLOAT_EQ(secondGroup->alpha(), 0.5f);
  auto* binding = &frame->instances.front()->actors.binding;
  auto boundGroup = binding->get<tgfx::VectorGroup>(group);
  ASSERT_NE(boundGroup, nullptr);
  EXPECT_EQ(boundGroup, secondGroup);
  EXPECT_NE(boundGroup, firstGroup);
  auto later = session->PrepareFrame(900000);
  ASSERT_NE(later, nullptr);
  auto laterGroup = later->instances.front()->actors.binding.get<tgfx::VectorGroup>(group);
  ASSERT_NE(laterGroup, nullptr);
  EXPECT_NE(laterGroup, boundGroup);
  EXPECT_FLOAT_EQ(firstGroup->alpha(), 1.0f);
  EXPECT_FLOAT_EQ(secondGroup->alpha(), 0.5f);
  EXPECT_EQ(group->alpha, 1);
}

PAGX_TEST(PAGXSVGSessionTest, DuplicateClocksRemainOrderedAndPausedBySlotId) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* content = MakeSessionLayer(document.get(), "content");
  auto* composition = document->makeNode<pagx::Composition>("composition");
  composition->layers = {content};
  auto* animation = MakeSessionAnimation(document.get(), "move", "content", "x", 0, 100);
  composition->animations = {animation};
  auto* first = document->makeNode<pagx::Layer>("first");
  first->composition = composition;
  AddSessionTimeline(first, "move", 0, true);
  AddSessionTimeline(first, "move", -5, false);
  auto* second = document->makeNode<pagx::Layer>("second");
  second->composition = composition;
  AddSessionTimeline(second, "move");
  document->layers = {first, second};
  document->applyLayout();
  // Two timelines write the same channel, so only BestEffort keeps both ordered drivers.
  pagx::SVGExportOptions options = {};
  options.animation.policy = pagx::SVGAnimationPolicy::BestEffort;
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get(), options);
  ASSERT_NE(session, nullptr);
  auto* bindings = session->animationPlan()->BindingsFor(SessionSlotPath(0), content);
  ASSERT_NE(bindings, nullptr);
  ASSERT_EQ(bindings->size(), 2u);
  EXPECT_EQ((*bindings)[0].driverOrdinal, 0u);
  EXPECT_EQ((*bindings)[1].driverOrdinal, 1u);
  EXPECT_FALSE((*bindings)[0].playing);
  EXPECT_FALSE((*bindings)[1].playing);
  auto frame = session->PrepareFrame(900000);
  ASSERT_NE(frame, nullptr);
  EXPECT_FLOAT_EQ(frame->LookupLayer(SessionSlotPath(0), content)->runtimeLayer->position().x, 50);
  EXPECT_FLOAT_EQ(frame->LookupLayer(SessionSlotPath(1), content)->runtimeLayer->position().x, 90);
}

PAGX_TEST(PAGXSVGSessionTest, MultipleRootClocksUseActualWriteOrder) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  document->layers = {layer};
  auto* first = MakeSessionAnimation(document.get(), "first", "layer", "x", 0, 100);
  auto* second = MakeSessionAnimation(document.get(), "second", "layer", "x", 100, 200);
  document->animations = {first, second};
  document->applyLayout();
  pagx::SVGExportOptions options = {};
  options.animation.selection = pagx::SVGAnimationSelection::All;
  // Both animations write the same channel; BestEffort keeps the actual ordered writes.
  options.animation.policy = pagx::SVGAnimationPolicy::BestEffort;
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get(), options);
  ASSERT_NE(session, nullptr);
  auto* bindings = session->animationPlan()->BindingsFor("root", layer);
  ASSERT_NE(bindings, nullptr);
  EXPECT_EQ(bindings->size(), 2u);
  EXPECT_FALSE(session->animationPlan()->rejected());
  auto frame = session->PrepareFrame(500000);
  ASSERT_NE(frame, nullptr);
  EXPECT_FLOAT_EQ(frame->LookupLayer("root", layer)->runtimeLayer->position().x, 150);
}

PAGX_TEST(PAGXSVGSessionTest, RootSelectionDoesNotReplaceExternalSameIdDriver) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto external = pagx::PAGXDocument::Make(100, 100);
  auto* rootLayer = MakeSessionLayer(document.get(), "rootLayer");
  auto* externalLayer = MakeSessionLayer(external.get(), "externalLayer");
  auto* rootAnimation = MakeSessionAnimation(document.get(), "move", "rootLayer", "x", 0, 100);
  document->animations = {rootAnimation};
  auto* externalAnimation =
      MakeSessionAnimation(external.get(), "move", "externalLayer", "x", 0, 200);
  external->animations = {externalAnimation};
  auto* composition = document->makeNode<pagx::Composition>("externalComposition");
  composition->layers = {externalLayer};
  composition->animations = {externalAnimation};
  auto* slot = document->makeNode<pagx::Layer>("slot");
  slot->composition = composition;
  slot->externalDoc = external;
  AddSessionTimeline(slot, "move", 2);
  document->layers = {rootLayer, slot};
  external->layers = {externalLayer};
  external->applyLayout();
  document->applyLayout();
  pagx::SVGExportOptions options = {};
  options.animation.selection = pagx::SVGAnimationSelection::Named;
  options.animation.animationId = "move";
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get(), options);
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(500000);
  ASSERT_NE(frame, nullptr);
  EXPECT_FLOAT_EQ(frame->LookupLayer("root", rootLayer)->runtimeLayer->position().x, 50);
  EXPECT_FLOAT_EQ(frame->LookupLayer(SessionSlotPath(1), externalLayer)->runtimeLayer->position().x,
                  60);
  const pagx::SVGDocumentSceneInstance* externalInstance = nullptr;
  for (const auto& instance : frame->instances) {
    if (instance->instancePath == SessionSlotPath(1)) {
      externalInstance = instance.get();
    }
  }
  ASSERT_NE(externalInstance, nullptr);
  EXPECT_EQ(externalInstance->actors.binding.get<tgfx::Layer>(rootLayer), nullptr);
}

PAGX_TEST(PAGXSVGSessionTest, RootAnimationDoesNotCrossCompositionScope) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* content = MakeSessionLayer(document.get(), "content");
  auto* composition = document->makeNode<pagx::Composition>("composition");
  composition->layers = {content};
  auto* slot = document->makeNode<pagx::Layer>("slot");
  slot->composition = composition;
  document->layers = {slot};
  auto* animation = MakeSessionAnimation(document.get(), "root", "content", "x", 0, 100);
  document->animations = {animation};
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  EXPECT_TRUE(session->animationPlan()->empty());
  auto frame = session->PrepareFrame(500000);
  ASSERT_NE(frame, nullptr);
  EXPECT_FLOAT_EQ(frame->LookupLayer(SessionSlotPath(0), content)->runtimeLayer->position().x, 0);
}

PAGX_TEST(PAGXSVGSessionTest, OrdinaryLayerDoesNotSpawnTimeline) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  document->layers = {layer};
  auto* animation = MakeSessionAnimation(document.get(), "unused", "layer", "x", 0, 100);
  AddSessionTimeline(layer, animation->id);
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  EXPECT_TRUE(session->Drivers().empty());
  auto frame = session->PrepareFrame(500000);
  ASSERT_NE(frame, nullptr);
  EXPECT_FLOAT_EQ(frame->LookupLayer("root", layer)->runtimeLayer->position().x, 0);
}

PAGX_TEST_PRIVATE(PAGXSVGSessionTest, RandomAccessFramesResetMixAndRetainOwnedEndpoints) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  layer->alpha = 1;
  document->layers = {layer};
  auto* animation = MakeSessionAnimation(document.get(), "fade", "layer", "alpha", 0, 1);
  document->animations = {animation};
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  auto last = session->PrepareFrame(1000000, 0.5f);
  auto first = session->PrepareFrame(0, 0.5f);
  auto middle = session->PrepareFrame(500000, 0.5f);
  auto repeatedFirst = session->PrepareFrame(0, 0.5f);
  ASSERT_NE(last, nullptr);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(middle, nullptr);
  ASSERT_NE(repeatedFirst, nullptr);
  EXPECT_FLOAT_EQ(last->LookupLayer("root", layer)->runtimeLayer->alpha(), 1);
  EXPECT_FLOAT_EQ(first->LookupLayer("root", layer)->runtimeLayer->alpha(), 0.5f);
  EXPECT_FLOAT_EQ(middle->LookupLayer("root", layer)->runtimeLayer->alpha(), 0.75f);
  EXPECT_FLOAT_EQ(repeatedFirst->LookupLayer("root", layer)->runtimeLayer->alpha(), 0.5f);
  EXPECT_NE(first->root, repeatedFirst->root);
  EXPECT_FLOAT_EQ(first->LookupLayer("root", layer)->runtimeLayer->alpha(), 0.5f);
  EXPECT_EQ(layer->alpha, 1);
  EXPECT_TRUE(document->liveScenes.empty());
      // clang-format on
  )
}

PAGX_TEST(PAGXSVGSessionTest, PreparedGeometryAtZeroUsesRuntimeAnimation) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  document->layers = {layer};
  auto* rectangle = document->findNode<pagx::Rectangle>("layerShape");
  auto* animation =
      MakeSessionAnimation(document.get(), "grow", "layerShape", "size.width", 40, 80);
  document->animations = {animation};
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  auto zero = session->PrepareFrame(0);
  auto end = session->PrepareFrame(1000000);
  ASSERT_NE(zero, nullptr);
  ASSERT_NE(end, nullptr);
  auto zeroVector = zero->instances.front()->actors.binding.get<tgfx::VectorLayer>(layer);
  auto endVector = end->instances.front()->actors.binding.get<tgfx::VectorLayer>(layer);
  ASSERT_NE(zeroVector, nullptr);
  ASSERT_NE(endVector, nullptr);
  ASSERT_FALSE(zeroVector->contents().empty());
  ASSERT_FALSE(endVector->contents().empty());
  auto zeroRect = std::dynamic_pointer_cast<tgfx::Rectangle>(zeroVector->contents().front());
  auto endRect = std::dynamic_pointer_cast<tgfx::Rectangle>(endVector->contents().front());
  ASSERT_NE(zeroRect, nullptr);
  ASSERT_NE(endRect, nullptr);
  EXPECT_FLOAT_EQ(zeroRect->size().width, 40);
  EXPECT_FLOAT_EQ(endRect->size().width, 80);
  EXPECT_FLOAT_EQ(zeroRect->size().width, 40);
  EXPECT_EQ(rectangle->size.width, 20);
}

PAGX_TEST(PAGXSVGSessionTest, PaintSnapshotsDoNotReadLaterColorEndpoints) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  document->layers = {layer};
  auto* animation = document->makeNode<pagx::Animation>("colorAnimation");
  animation->duration = 10;
  animation->frameRate = 10;
  animation->loop = pagx::LoopMode::Once;
  auto* object = document->makeNode<pagx::AnimationObject>();
  object->target = "layerColor";
  auto* channel = document->makeNode<pagx::TypedChannel<pagx::Color>>();
  channel->name = "color";
  channel->keyframes = {{0, {1, 0, 0, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}},
                        {10, {0, 0, 1, 1}, pagx::KeyframeInterpolationType::Linear, {}, {}}};
  object->channels = {channel};
  animation->objects = {object};
  document->animations = {animation};
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  auto first = session->PrepareFrame(0);
  auto last = session->PrepareFrame(1000000);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(last, nullptr);
  auto* fill = document->findNode<pagx::Fill>("layerFill");
  ASSERT_NE(fill, nullptr);
  auto firstFill = first->instances.front()->actors.binding.get<tgfx::FillStyle>(fill);
  auto lastFill = last->instances.front()->actors.binding.get<tgfx::FillStyle>(fill);
  ASSERT_NE(firstFill, nullptr);
  ASSERT_NE(lastFill, nullptr);
  auto firstSolid = std::dynamic_pointer_cast<tgfx::SolidColor>(firstFill->colorSource());
  auto lastSolid = std::dynamic_pointer_cast<tgfx::SolidColor>(lastFill->colorSource());
  ASSERT_NE(firstSolid, nullptr);
  ASSERT_NE(lastSolid, nullptr);
  EXPECT_FLOAT_EQ(firstSolid->color().red, 1);
  EXPECT_FLOAT_EQ(firstSolid->color().blue, 0);
  EXPECT_FLOAT_EQ(lastSolid->color().red, 0);
  EXPECT_FLOAT_EQ(lastSolid->color().blue, 1);
  EXPECT_FLOAT_EQ(document->findNode<pagx::SolidColor>("layerColor")->color.red, 1);
}

PAGX_TEST(PAGXSVGSessionTest, ResourceFanoutMembershipFreezesEveryActualOwner) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* first = MakeSessionLayer(document.get(), "first");
  auto* second = MakeSessionLayer(document.get(), "second");
  auto* color = document->findNode<pagx::SolidColor>("firstColor");
  document->findNode<pagx::Fill>("secondFill")->color = color;
  document->layers = {first, second};
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(0);
  ASSERT_NE(frame, nullptr);
  auto* firstLayer = frame->LookupLayer("root", first);
  auto* secondLayer = frame->LookupLayer("root", second);
  ASSERT_NE(firstLayer, nullptr);
  ASSERT_NE(secondLayer, nullptr);
  auto* firstFillNode = document->findNode<pagx::Fill>("firstFill");
  auto* secondFillNode = document->findNode<pagx::Fill>("secondFill");
  ASSERT_NE(firstFillNode, nullptr);
  ASSERT_NE(secondFillNode, nullptr);
  auto* binding = &frame->instances.front()->actors.binding;
  auto firstStyle = binding->get<tgfx::FillStyle>(firstFillNode);
  auto secondStyle = binding->get<tgfx::FillStyle>(secondFillNode);
  ASSERT_NE(firstStyle, nullptr);
  ASSERT_NE(secondStyle, nullptr);
  auto firstColor = firstStyle->colorSource();
  auto secondColor = secondStyle->colorSource();
  ASSERT_NE(firstColor, nullptr);
  ASSERT_NE(secondColor, nullptr);
  EXPECT_NE(firstColor.get(), secondColor.get());
  EXPECT_TRUE(binding->isResourceEndpoint(color, firstColor.get()));
  EXPECT_TRUE(binding->isResourceEndpoint(color, secondColor.get()));
  EXPECT_FALSE(binding->isResourceEndpoint(color, secondColor.get(), 1));
  EXPECT_FALSE(binding->isResourceEndpoint(first, firstColor.get()));
  auto later = session->PrepareFrame(500000);
  ASSERT_NE(later, nullptr);
  auto* laterBinding = &later->instances.front()->actors.binding;
  EXPECT_TRUE(binding->isResourceEndpoint(color, firstColor.get()));
  EXPECT_TRUE(binding->isResourceEndpoint(color, secondColor.get()));
  EXPECT_FALSE(laterBinding->isResourceEndpoint(color, firstColor.get()));
}

PAGX_TEST(PAGXSVGSessionTest, MaskReferencesUseTheCorrespondingCompositionCopy) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* content = MakeSessionLayer(document.get(), "content");
  auto* mask = MakeSessionLayer(document.get(), "mask");
  content->mask = mask;
  auto* composition = document->makeNode<pagx::Composition>("composition");
  composition->layers = {content, mask};
  for (size_t i = 0; i < 2; i++) {
    auto* slot = document->makeNode<pagx::Layer>("slot" + std::to_string(i));
    slot->composition = composition;
    document->layers.push_back(slot);
  }
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(0);
  ASSERT_NE(frame, nullptr);
  auto* firstContent = frame->LookupLayer(SessionSlotPath(0), content);
  auto* firstMask = frame->LookupLayer(SessionSlotPath(0), mask);
  auto* secondContent = frame->LookupLayer(SessionSlotPath(1), content);
  auto* secondMask = frame->LookupLayer(SessionSlotPath(1), mask);
  ASSERT_NE(firstContent, nullptr);
  ASSERT_NE(firstMask, nullptr);
  ASSERT_NE(secondContent, nullptr);
  ASSERT_NE(secondMask, nullptr);
  EXPECT_EQ(firstContent->runtimeLayer->mask(), firstMask->runtimeLayer);
  EXPECT_EQ(secondContent->runtimeLayer->mask(), secondMask->runtimeLayer);
  EXPECT_NE(firstMask->runtimeLayer, secondMask->runtimeLayer);
}

PAGX_TEST(PAGXSVGSessionTest, SelectedDefaultStateMachineAndUnknownNameReject) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* stateMachine = document->makeNode<pagx::StateMachine>("machine");
  auto* layer = MakeSessionLayer(document.get(), "layer");
  auto* animation = MakeSessionAnimation(document.get(), "move", "layer", "x", 0, 100);
  document->layers = {layer};
  document->animations = {stateMachine, animation};
  document->applyLayout();
  EXPECT_EQ(pagx::SVGDocumentSceneRuntime::Make(document.get()), nullptr);
  pagx::SVGExportOptions options = {};
  options.animation.selection = pagx::SVGAnimationSelection::Named;
  options.animation.animationId = "missing";
  options.animation.policy = pagx::SVGAnimationPolicy::BestEffort;
  EXPECT_EQ(pagx::SVGDocumentSceneRuntime::Make(document.get(), options), nullptr);
  options.animation.animationId = "move";
  EXPECT_NE(pagx::SVGDocumentSceneRuntime::Make(document.get(), options), nullptr);
  options.animation.selection = pagx::SVGAnimationSelection::Default;
  std::vector<pagx::SVGDiagnostic> diagnostics = {};
  options.diagnostics = &diagnostics;
  auto frozen = pagx::SVGDocumentSceneRuntime::Make(document.get(), options);
  ASSERT_NE(frozen, nullptr);
  ASSERT_FALSE(diagnostics.empty());
  EXPECT_EQ(diagnostics.front().reasonCode, "state-machine-selected");
  EXPECT_EQ(diagnostics.front().action, pagx::SVGDiagnosticAction::Frozen);
  size_t diagnosticCount = diagnostics.size();
  ASSERT_NE(frozen->PrepareFrame(0), nullptr);
  ASSERT_NE(frozen->PrepareFrame(1000000), nullptr);
  EXPECT_EQ(diagnostics.size(), diagnosticCount);
}

PAGX_TEST(PAGXSVGSessionTest, InvalidActualDriverTypeRejectsBeforeEvaluation) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* content = MakeSessionLayer(document.get(), "content");
  auto* composition = document->makeNode<pagx::Composition>("composition");
  composition->layers = {content};
  auto* slot = document->makeNode<pagx::Layer>("slot");
  slot->composition = composition;
  AddSessionTimeline(slot, "content");
  document->layers = {slot};
  document->applyLayout();
  EXPECT_EQ(pagx::SVGDocumentSceneRuntime::Make(document.get()), nullptr);
}

PAGX_TEST(PAGXSVGSessionTest, InvalidTargetPayloadRejectsButUnusedAnimationDoesNot) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  document->layers = {layer};
  auto* valid = MakeSessionAnimation(document.get(), "valid", "layer", "x", 0, 100);
  auto* invalid = MakeSessionAnimation(document.get(), "invalid", "layer", "alpha", 0, 1);
  auto* wrong = document->makeNode<pagx::TypedChannel<bool>>();
  wrong->name = "alpha";
  wrong->keyframes = {{0, true, pagx::KeyframeInterpolationType::Hold, {}, {}}};
  invalid->objects[0]->channels = {wrong};
  document->animations = {valid, invalid};
  document->applyLayout();
  EXPECT_NE(pagx::SVGDocumentSceneRuntime::Make(document.get()), nullptr);
  pagx::SVGExportOptions options = {};
  options.animation.selection = pagx::SVGAnimationSelection::All;
  EXPECT_EQ(pagx::SVGDocumentSceneRuntime::Make(document.get(), options), nullptr);
}

PAGX_TEST(PAGXSVGSessionTest, EmptyChannelWritesItsSourceTypedDefault) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  document->layers = {layer};
  auto* animation = MakeSessionAnimation(document.get(), "empty", "layer", "alpha", 0, 1);
  auto* channel = static_cast<pagx::TypedChannel<float>*>(animation->objects[0]->channels[0]);
  channel->keyframes.clear();
  animation->objects.push_back(nullptr);
  document->animations = {animation};
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  auto* bindings = session->animationPlan()->BindingsFor("root", layer);
  ASSERT_NE(bindings, nullptr);
  ASSERT_EQ(bindings->size(), 1u);
  auto frame = session->PrepareFrame(500000);
  ASSERT_NE(frame, nullptr);
  EXPECT_FLOAT_EQ(frame->LookupLayer("root", layer)->runtimeLayer->alpha(), 0);
  EXPECT_EQ(layer->alpha, 1);
}

PAGX_TEST(PAGXSVGSessionTest, EmptyMatrixParticipatesInSourceTransformPriority) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  document->layers = {layer};
  auto* animation = MakeSessionAnimation(document.get(), "emptyMatrix", "layer", "x", 0, 100);
  auto* channel = document->makeNode<pagx::TypedChannel<pagx::Matrix>>();
  channel->name = "matrix";
  animation->objects[0]->channels.push_back(channel);
  document->animations = {animation};
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  auto* bindings = session->animationPlan()->BindingsFor("root", layer);
  ASSERT_NE(bindings, nullptr);
  ASSERT_EQ(bindings->size(), 1u);
  EXPECT_EQ(bindings->front().channel->name, "matrix");
  auto frame = session->PrepareFrame(500000);
  ASSERT_NE(frame, nullptr);
  EXPECT_FLOAT_EQ(frame->LookupLayer("root", layer)->runtimeLayer->position().x, 0);
}

PAGX_TEST(PAGXSVGSessionTest, MissingTargetWithEmptyChannelIsStillRejected) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  document->layers = {layer};
  auto* animation = MakeSessionAnimation(document.get(), "empty", "missing", "alpha", 0, 1);
  auto* channel = static_cast<pagx::TypedChannel<float>*>(animation->objects[0]->channels[0]);
  channel->keyframes.clear();
  document->animations = {animation};
  document->applyLayout();
  EXPECT_EQ(pagx::SVGDocumentSceneRuntime::Make(document.get()), nullptr);
}

PAGX_TEST(PAGXSVGSessionTest, StaticMatrixMaskedChannelsDoNotRejectValidActors) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  layer->matrix.tx = 20;
  document->layers = {layer};
  auto* animation = MakeSessionAnimation(document.get(), "masked", "layer", "rotation.x", 0, 90);
  document->animations = {animation};
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  EXPECT_TRUE(session->animationPlan()->empty());
  auto frame = session->PrepareFrame(500000);
  ASSERT_NE(frame, nullptr);
  EXPECT_FLOAT_EQ(frame->LookupLayer("root", layer)->runtimeLayer->position().x, 20);
}

PAGX_TEST(PAGXSVGSessionTest, InvalidMaskedPayloadRemainsInvalidInput) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  layer->matrix.tx = 20;
  document->layers = {layer};
  auto* animation = MakeSessionAnimation(document.get(), "masked", "layer", "rotation.x", 0, 90);
  auto* channel = static_cast<pagx::TypedChannel<float>*>(animation->objects[0]->channels[0]);
  channel->keyframes[1].value = std::numeric_limits<float>::quiet_NaN();
  document->animations = {animation};
  document->applyLayout();
  pagx::SVGExportOptions options = {};
  options.animation.policy = pagx::SVGAnimationPolicy::BestEffort;
  EXPECT_EQ(pagx::SVGDocumentSceneRuntime::Make(document.get(), options), nullptr);
}

PAGX_TEST(PAGXSVGSessionTest, NegativeRepeaterCopiesAndPolystarCountFollowSourceNoOp) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  auto* repeater = document->makeNode<pagx::Repeater>();
  repeater->copies = -1;
  auto* polystar = document->makeNode<pagx::Polystar>();
  polystar->pointCount = -1;
  layer->contents.insert(layer->contents.begin() + 1, repeater);
  layer->contents.insert(layer->contents.begin() + 2, polystar);
  document->layers = {layer};
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(0);
  ASSERT_NE(frame, nullptr);
  auto* snapshot = frame->LookupLayer("root", layer);
  ASSERT_NE(snapshot, nullptr);
  EXPECT_NE(snapshot->runtimeLayer, nullptr);
  EXPECT_EQ(repeater->copies, -1);
  EXPECT_EQ(polystar->pointCount, -1);
}

PAGX_TEST(PAGXSVGSessionTest, ZeroCopiesClearBeforeARepeaterWithEmptyContext) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  auto* zero = document->makeNode<pagx::Repeater>();
  zero->copies = 0;
  auto* empty = document->makeNode<pagx::Repeater>();
  empty->copies = 1000000000;
  layer->contents.insert(layer->contents.begin() + 1, zero);
  layer->contents.insert(layer->contents.begin() + 2, empty);
  document->layers = {layer};
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(0);
  ASSERT_NE(frame, nullptr);
  auto* captured = frame->LookupLayer("root", layer);
  ASSERT_NE(captured, nullptr);
  auto vectorLayer = std::dynamic_pointer_cast<tgfx::VectorLayer>(captured->runtimeLayer);
  ASSERT_NE(vectorLayer, nullptr);
  EXPECT_TRUE(vectorLayer->getBounds().isEmpty());
}

PAGX_TEST(PAGXSVGSessionTest, CyclesRejectAndSiblingCompositionReuseIsNotACycle) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* composition = document->makeNode<pagx::Composition>("composition");
  auto* slot = document->makeNode<pagx::Layer>("slot");
  slot->composition = composition;
  document->layers = {slot};
  document->applyLayout();
  composition->layers = {slot};
  EXPECT_EQ(pagx::SVGDocumentSceneRuntime::Make(document.get()), nullptr);
}

PAGX_TEST(PAGXSVGSessionTest, SharedInstanceBudgetRejectsBeforeSlotAllocation) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* content = MakeSessionLayer(document.get(), "content");
  auto* composition = document->makeNode<pagx::Composition>("composition");
  composition->layers = {content};
  auto* slot = document->makeNode<pagx::Layer>("slot");
  slot->composition = composition;
  document->layers = {slot};
  document->applyLayout();
  pagx::SVGBudget limits = {};
  limits.maxInstances = 1;
  auto budget = std::make_shared<pagx::SVGExportBudget>(limits);
  EXPECT_EQ(pagx::SVGDocumentSceneRuntime::Make(document.get(), {}, nullptr, budget), nullptr);
  EXPECT_TRUE(budget->failed());
  EXPECT_EQ(budget->remaining(pagx::SVGBudgetKind::Instances), 0u);
}

PAGX_TEST(PAGXSVGSessionTest, ExpandedPathInputsRejectBeforeBuildingPrivateActors) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* content = document->makeNode<pagx::Layer>("content");
  auto* path = document->makeNode<pagx::Path>("path");
  path->data = document->makeNode<pagx::PathData>();
  *path->data = pagx::PathDataFromSVGString("M0 0 L20 0 L20 20 L0 20 Z");
  content->contents = {path};
  auto* composition = document->makeNode<pagx::Composition>("composition");
  composition->layers = {content};
  for (size_t i = 0; i < 2; i++) {
    auto* slot = document->makeNode<pagx::Layer>("slot" + std::to_string(i));
    slot->composition = composition;
    document->layers.push_back(slot);
  }
  document->applyLayout();
  pagx::SVGBudget limits = {};
  limits.maxGeometryPoints = path->data->countPoints();
  auto budget = std::make_shared<pagx::SVGExportBudget>(limits);
  EXPECT_EQ(pagx::SVGDocumentSceneRuntime::Make(document.get(), {}, nullptr, budget), nullptr);
  EXPECT_TRUE(budget->failed());
  EXPECT_EQ(budget->failureNode(), path);
  EXPECT_EQ(budget->failureInstancePath(), "root/layer[1]/composition/layer[0]");
}

PAGX_TEST(PAGXSVGSessionTest, ExpandedGradientStopsRejectBeforeEndpointAllocation) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* content = MakeSessionLayer(document.get(), "content");
  auto* gradient = document->makeNode<pagx::LinearGradient>("gradient");
  gradient->endPoint = {20, 0};
  for (size_t i = 0; i < 2; i++) {
    auto* stop = document->makeNode<pagx::ColorStop>();
    stop->color = {1, 0, 0, 1};
    gradient->colorStops.push_back(stop);
  }
  auto* fill = document->findNode<pagx::Fill>("contentFill");
  fill->color = gradient;
  auto* composition = document->makeNode<pagx::Composition>("composition");
  composition->layers = {content};
  for (size_t i = 0; i < 2; i++) {
    auto* slot = document->makeNode<pagx::Layer>("slot" + std::to_string(i));
    slot->composition = composition;
    document->layers.push_back(slot);
  }
  document->applyLayout();
  pagx::SVGBudget limits = {};
  limits.maxGeometryPoints = 2;
  auto budget = std::make_shared<pagx::SVGExportBudget>(limits);
  EXPECT_EQ(pagx::SVGDocumentSceneRuntime::Make(document.get(), {}, nullptr, budget), nullptr);
  EXPECT_TRUE(budget->failed());
  EXPECT_EQ(budget->failureNode(), fill);
}

PAGX_TEST(PAGXSVGSessionTest, OwnedMaterialRecordsConsumeTheSharedSessionQuota) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  auto* gradient = document->makeNode<pagx::LinearGradient>("gradient");
  gradient->endPoint = {20, 0};
  for (size_t i = 0; i < 2; i++) {
    auto* stop = document->makeNode<pagx::ColorStop>();
    stop->color = {1, 0, 0, 1};
    gradient->colorStops.push_back(stop);
  }
  document->findNode<pagx::Fill>("layerFill")->color = gradient;
  document->layers = {layer};
  document->applyLayout();
  pagx::SVGBudget limits = {};
  limits.maxGeneratedElements = 100;
  auto budget = std::make_shared<pagx::SVGExportBudget>(limits);
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get(), {}, nullptr, budget);
  ASSERT_NE(session, nullptr);
  auto before = budget->remaining(pagx::SVGBudgetKind::GeneratedElements);
  auto frame = session->PrepareFrame(0);
  ASSERT_NE(frame, nullptr);
  auto* captured = frame->LookupLayer("root", layer);
  ASSERT_NE(captured, nullptr);
  EXPECT_GT(before - budget->remaining(pagx::SVGBudgetKind::GeneratedElements), 0u);
  EXPECT_GE(budget->used(pagx::SVGBudgetKind::GeneratedElements), 2u);
  EXPECT_GT(budget->used(pagx::SVGBudgetKind::WorkingBytes), 0u);
}

PAGX_TEST_PRIVATE(PAGXSVGSessionTest, SessionBuildDoesNotPopulateAuthorTextOrFontCaches) {
  // clang-format off
  PAG_PRIVATE_ACCESS(
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = document->makeNode<pagx::Layer>("layer");
  auto* text = document->makeNode<pagx::Text>("text");
  text->text = "abc";
  text->fontSize = 20;
  auto* font = document->makeNode<pagx::Font>("font");
  font->unitsPerEm = 100;
  auto* glyph = document->makeNode<pagx::Glyph>();
  glyph->path = document->makeNode<pagx::PathData>();
  *glyph->path = pagx::PathDataFromSVGString("M0 0 L20 0 L20 20 L0 20 Z");
  glyph->advance = 20;
  font->glyphs = {glyph};
  auto* run = document->makeNode<pagx::GlyphRun>();
  run->font = font;
  run->fontSize = 20;
  run->glyphs = {1};
  text->glyphRuns = {run};
  auto* fill = document->makeNode<pagx::Fill>("fill");
  auto* color = document->makeNode<pagx::SolidColor>("color");
  color->color = {1, 0, 0, 1};
  fill->color = color;
  layer->contents = {text, fill};
  document->layers = {layer};
  document->applyLayout();
  auto* glyphData = text->glyphData();
  auto glyphRuns = text->glyphRuns;
  ASSERT_EQ(font->renderCache, nullptr);
  ASSERT_EQ(text->glyphData()->textBlob, nullptr);
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  auto frame = session->PrepareFrame(0);
  ASSERT_NE(frame, nullptr);
  EXPECT_EQ(text->glyphData(), glyphData);
  EXPECT_EQ(text->glyphRuns, glyphRuns);
  EXPECT_EQ(text->glyphData()->textBlob, nullptr);
  EXPECT_EQ(font->renderCache, nullptr);
  EXPECT_EQ(frame->instances[0]->actors.authorFonts.size(), 1u);
  EXPECT_EQ(text->text, "abc");
  EXPECT_TRUE(document->liveScenes.empty());
      // clang-format on
  )
}

PAGX_TEST(PAGXSVGSessionTest, StrictDuplicateChannelsKeepEveryOrderedWrite) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  auto* first = MakeSessionAnimation(document.get(), "first", "layer", "x", 0, 100);
  auto* second = MakeSessionAnimation(document.get(), "second", "layer", "x", 100, 200);
  second->duration = 20;
  second->frameRate = 10;
  document->layers = {layer};
  document->animations = {first, second};
  document->applyLayout();
  pagx::SVGExportOptions options;
  options.animation.selection = pagx::SVGAnimationSelection::All;
  options.animation.policy = pagx::SVGAnimationPolicy::Strict;
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get(), options);
  ASSERT_NE(session, nullptr);
  ASSERT_FALSE(session->animationPlan()->rejected());
  const auto* writes = session->animationPlan()->BindingsFor("root", layer);
  ASSERT_NE(writes, nullptr);
  ASSERT_EQ(writes->size(), 2u);
  EXPECT_EQ((*writes)[0].driverOrdinal, 0u);
  EXPECT_EQ((*writes)[1].driverOrdinal, 1u);
  const int64_t times[] = {0, 1, 499999, 500000, 999999, 1000000, 1000001, 2000000};
  for (auto time : times) {
    auto frame = session->PrepareFrame(time);
    ASSERT_NE(frame, nullptr);
    auto* expected =
        static_cast<pagx::TypedChannel<float>*>(second->objects.front()->channels.front());
    EXPECT_FLOAT_EQ(frame->LookupLayer("root", layer)->runtimeLayer->position().x,
                    std::get<float>(expected->evaluateAt(time, second->frameRate)));
  }
}

PAGX_TEST(PAGXSVGSessionTest, OrderedMixMatchesSharedActualApplyAndKeepsFrozenFrames) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  auto* matrix = document->makeNode<pagx::TypedChannel<pagx::Matrix>>();
  matrix->name = "matrix";
  matrix->keyframes = {
      {0,
       pagx::Matrix::Translate(10, 20) * pagx::Matrix::Rotate(20) * pagx::Matrix::Scale(2, 3),
       pagx::KeyframeInterpolationType::Linear,
       {},
       {}},
      {10,
       pagx::Matrix::Translate(30, 40) * pagx::Matrix::Rotate(60) * pagx::Matrix::Scale(4, 5),
       pagx::KeyframeInterpolationType::Linear,
       {},
       {}}};
  auto* first = document->makeNode<pagx::Animation>("matrix");
  first->duration = 10;
  first->frameRate = 10;
  auto* object = document->makeNode<pagx::AnimationObject>();
  object->target = "layer";
  object->channels = {matrix};
  first->objects = {object};
  auto* translation = MakeSessionAnimation(document.get(), "translation", "layer", "x", 0, 100);
  auto* anchor = MakeSessionAnimation(document.get(), "anchor", "layer", "anchor.x", 0, 10);
  document->layers = {layer};
  document->animations = {first, translation, anchor};
  document->applyLayout();
  pagx::SVGExportOptions options;
  options.animation.selection = pagx::SVGAnimationSelection::All;
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get(), options);
  ASSERT_NE(session, nullptr);
  auto frozen = session->PrepareFrame(250000, 0.5f);
  ASSERT_NE(frozen, nullptr);
  auto frozenMatrix = frozen->LookupLayer("root", layer)->runtimeLayer->matrix3D();
  const int64_t times[] = {0, 1, 250000, 499999, 500000, 999999, 1000000};
  for (auto time : times) {
    auto expectedActors = pagx::LayerBuilder::BuildForRuntime(document.get(), true);
    for (auto* animation : {first, translation, anchor}) {
      ASSERT_TRUE(pagx::ApplyAnimationToBinding(animation, &expectedActors.binding, document.get(),
                                                time, 0, 0.5f));
    }
    auto expected = expectedActors.binding.get<tgfx::Layer>(layer);
    ASSERT_NE(expected, nullptr);
    auto frame = session->PrepareFrame(time, 0.5f);
    ASSERT_NE(frame, nullptr);
    const auto& actual = frame->LookupLayer("root", layer)->runtimeLayer->matrix3D();
    for (int row = 0; row < 4; ++row) {
      for (int column = 0; column < 4; ++column) {
        EXPECT_FLOAT_EQ(actual.getRowColumn(row, column),
                        expected->matrix3D().getRowColumn(row, column));
        EXPECT_FLOAT_EQ(
            frozen->LookupLayer("root", layer)->runtimeLayer->matrix3D().getRowColumn(row, column),
            frozenMatrix.getRowColumn(row, column));
      }
    }
    EXPECT_EQ(layer->x, 0);
    EXPECT_EQ(layer->anchor.x, 0);
  }
}

PAGX_TEST(PAGXSVGSessionTest, SourceDriverSelectionIgnoresOrdinaryLayerTimelines) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  auto* first = MakeSessionAnimation(document.get(), "first", "layer", "x", 0, 100);
  auto* second = MakeSessionAnimation(document.get(), "second", "layer", "y", 0, 100);
  AddSessionTimeline(layer, "second", -5, false);
  document->layers = {layer};
  document->animations = {first, second};
  pagx::SVGAnimationOptions options;
  options.selection = pagx::SVGAnimationSelection::Named;
  options.animationId = "second";
  std::vector<pagx::SVGAnimationDriver> drivers;
  ASSERT_TRUE(pagx::SVGAnimationPlan::SelectRootDrivers(document.get(), nullptr, options, nullptr,
                                                        &drivers));
  ASSERT_EQ(drivers.size(), 1u);
  EXPECT_EQ(drivers.front().animation, second);
  EXPECT_EQ(drivers.front().runtimeBinding, nullptr);
  EXPECT_EQ(drivers.front().timeline, nullptr);
  EXPECT_EQ(drivers.front().offsetUs, 0);
  EXPECT_TRUE(drivers.front().playing);
}

PAGX_TEST(PAGXSVGSessionTest, NoiseNoOpRequiresWholeDomainAndActualMode) {
  auto document = pagx::PAGXDocument::Make(100, 100);
  auto* layer = MakeSessionLayer(document.get(), "layer");
  auto* noise = document->makeNode<pagx::NoiseFilter>("noise");
  noise->density = 0;
  auto* animation = MakeSessionAnimation(document.get(), "noiseAnim", "noise", "size", 2, 4);
  layer->filters = {noise};
  document->layers = {layer};
  document->animations = {animation};
  document->applyLayout();
  auto session = pagx::SVGDocumentSceneRuntime::Make(document.get());
  ASSERT_NE(session, nullptr);
  EXPECT_TRUE(session->animationPlan()->empty());
  ASSERT_NE(session->PrepareFrame(500000), nullptr);
  session.reset();
  noise->density = 1;
  noise->opacity = 0;
  noise->mode = pagx::NoiseMode::Mono;
  auto active = pagx::SVGAnimationPlan::Build(document.get(), nullptr);
  ASSERT_NE(active, nullptr);
  EXPECT_FALSE(active->rejected());
  EXPECT_TRUE(active->hasDeferredCandidates());
  auto activeSvg = pagx::SVGExporter::ToSVG(*document);
  EXPECT_TRUE(activeSvg.empty());
  auto* density = document->makeNode<pagx::TypedChannel<float>>();
  density->name = "density";
  density->keyframes = {{0, 0, pagx::KeyframeInterpolationType::Bezier, {0, -4}, {}},
                        {10, 0, pagx::KeyframeInterpolationType::Linear, {}, {1, 4}}};
  animation->objects.front()->channels.push_back(density);
  auto inactive = pagx::SVGAnimationPlan::Build(document.get(), nullptr);
  ASSERT_NE(inactive, nullptr);
  EXPECT_FALSE(inactive->rejected());
  EXPECT_TRUE(inactive->empty());
}

}  // namespace pag
